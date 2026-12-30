/*
 * Copyright 2026 the Arx Libertatis 3DS port authors
 *
 * This file is part of Arx Libertatis.
 *
 * Arx Libertatis is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Arx Libertatis is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Arx Libertatis.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef ARX_GRAPHICS_CTR_CTRVERTEXBUFFER_H
#define ARX_GRAPHICS_CTR_CTRVERTEXBUFFER_H

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

#include "graphics/VertexBuffer.h"
#include "graphics/Vertex.h"
#include "platform/ctr/CtrSystem.h"

// Self-check switch of the unity build (0 by default, -DARX_CPU_SELFCHECK=1 turns it on everywhere): here it also
// compares the two blocks of a double-buffered vertex buffer at each switch (CtrVertexBuffer::switchBlock)
#ifndef ARX_CPU_SELFCHECK
#define ARX_CPU_SELFCHECK 0
#endif

/*!
 * Draw vertices the GPU reads in place (defined in CtrRenderer.cpp): count vertices from `first` of `vertices`, or the
 * indices (relative to `vertices`, copied into the frame's pool) with count the size of the range they use. Returns
 * the frame tag of the draw (ctrGpuDraw), 0 if nothing was queued.
 */
unsigned int ctrSubmitVertices(CtrVertexFormat format, Renderer::Primitive primitive, const void * vertices,
                               size_t first, size_t count, const unsigned short * indices, size_t nindices);

//! Counters of the frame profile (CtrRenderer.cpp): a write that continued in the other block of a double-buffered
//! buffer instead of waiting for the GPU, with the vertices it copied into that block (CtrVertexBuffer::switchBlock)
void ctrNoteVertexBufferSwitch(size_t copiedVertices);
//! Counter of the frame profile: a write outside a frame that waited for the GPU (started the frame early)
void ctrNoteVertexBufferWait();

#if ARX_CPU_SELFCHECK
/*!
 * Self-check of a switch to the other block (CtrRenderer.cpp, totals in the trace every 10 s): the vertices of the
 * buffer, and how many of them differ between the two blocks in position (everything but the colour and the texture
 * coordinates), texture coordinates and colour before the other block is brought up to date (what changed since the
 * last switch, for information) and after (must all be 0: a write the copy missed).
 */
void ctrVertexBufferSelfCheck(size_t vertices, const size_t staleBefore[3], const size_t mismatchAfter[3]);
#endif

//! The GPU layout of each engine vertex type (CtrSystem.h)
template <class Vertex>
struct CtrVertexFormatOf;
template <>
struct CtrVertexFormatOf<TexturedVertex> { static constexpr CtrVertexFormat value = CTR_VTX_TL28; };
template <>
struct CtrVertexFormatOf<SMY_VERTEX> { static constexpr CtrVertexFormat value = CTR_VTX_WORLD24; };
template <>
struct CtrVertexFormatOf<SMY_VERTEX3> { static constexpr CtrVertexFormat value = CTR_VTX_WORLD40; };
static_assert(sizeof(TexturedVertex) == 28 && sizeof(SMY_VERTEX) == 24 && sizeof(SMY_VERTEX3) == 40,
              "vertex layouts of CtrVertexFormat");

/*!
 * Every live CtrVertexBuffer, whatever its vertex type, for ctrLinearTrim (CtrRenderer.cpp): the linear memory blocks
 * a buffer can do without go back when a texture does not fit and when a level change starts. Buffers are created,
 * used and destroyed on the main thread only, like everything that draws.
 */
class CtrLinearBlocks {

public:

	CtrLinearBlocks(const CtrLinearBlocks &) = delete;
	CtrLinearBlocks & operator=(const CtrLinearBlocks &) = delete;

	//! Every buffer gives back its spare blocks and second block (CtrVertexBuffer::trimBlocks)
	static void trimAll() {
		for(CtrLinearBlocks * buffer = s_first; buffer; buffer = buffer->m_next) {
			buffer->trimBlocks();
		}
	}

protected:

	CtrLinearBlocks() : m_previous(nullptr), m_next(s_first) {
		if(m_next) {
			m_next->m_previous = this;
		}
		s_first = this;
	}

	~CtrLinearBlocks() {
		(m_previous ? m_previous->m_next : s_first) = m_next;
		if(m_next) {
			m_next->m_previous = m_previous;
		}
	}

	virtual void trimBlocks() = 0;

private:

	CtrLinearBlocks * m_previous;
	CtrLinearBlocks * m_next;
	static inline CtrLinearBlocks * s_first = nullptr;

};

/*!
 * Vertex buffer the GPU reads in place: the vertices are in linear memory, the engine writes them there (lock,
 * setData) and the draws point the GPU at them, with no copy and no conversion (colours as bytes, positions as the
 * engine stores them; textured.v.pica and world.v.pica do the rest).
 *
 * The GPU reads a frame's draws after ctrEndFrame, and may still be reading the last frame while the engine runs its
 * next update. So a write first waits for the GPU if the last frame drew from the buffer (ctrWaitGpuIdle, which only
 * waits outside a frame), and a write that would change vertices this frame has already drawn (GL's DiscardBuffer
 * after a draw: the water and lava buffer reset when full, the ring of pre-transformed vertices wrapping twice in one
 * frame) continues in another block of linear memory, like a GL driver orphaning the buffer. Writes flagged
 * NoOverwrite are trusted not to touch what was drawn.
 *
 * A write that finds the GPU done with the last frame starts the next frame there and then (ctrTryEnsureFrame, which
 * never waits) and goes in place. Otherwise a Renderer::Dynamic buffer (the rooms, rewritten in the engine's update,
 * usually before the frame starts) does not wait either: it has two blocks and the write continues in the one the GPU
 * is done with (switchBlock).
 *
 * Should linear memory run out at creation or when orphaning, the vertices stay in the heap and each draw copies
 * its range into the frame's pool. Earlier draws keep their old linear blocks until the GPU finishes with them.
 */
template <class Vertex>
class CtrVertexBuffer final : public VertexBuffer<Vertex>, private CtrLinearBlocks {

public:

	CtrVertexBuffer(size_t capacity, Renderer::BufferUsage usage)
		: VertexBuffer<Vertex>(capacity)
		, m_usage(usage)
		, m_data(allocate(capacity, CTR_LINEAR_RESERVE_MIN))
		, m_linear(m_data != nullptr)
		, m_other{ nullptr, 0 }
		, m_otherRetryFrame(0)
		, m_drawnTag(0)
		, m_rangeTag(0)
		, m_rangeBegin(0)
		, m_rangeEnd(0)
	{
		if(!m_linear) {
			ctrTraceEvent("vertex buffer not in linear memory, its draws copy their vertices");
			m_heap.resize(capacity);
			m_data = m_heap.data();
		}
	}

	~CtrVertexBuffer() override {
		if(m_linear) {
			ctrLinearFreeAfterGpu(m_data, m_drawnTag);
		}
		if(m_other.data) {
			ctrLinearFreeAfterGpu(m_other.data, m_other.drawnTag);
		}
		for(const Block & block : m_spare) {
			ctrLinearFreeAfterGpu(block.data, block.drawnTag);
		}
	}

	void setData(const Vertex * vertices, size_t count, size_t offset = 0, BufferFlags flags = 0) override {
		if(!vertices || count == 0 || offset >= this->capacity()) {
			return;
		}
		size_t n = std::min(count, this->capacity() - offset);
		if(!m_spare.empty()) {
			releaseSpare(m_linear ? SpareIdleFrames : 0);
		}
		beforeWrite(offset, n, flags);
		std::copy(vertices, vertices + n, m_data + offset);
		if(m_other.data) {
			markChanged(offset, n);
		}
	}

	Vertex * lock(BufferFlags flags = 0, size_t offset = 0, size_t count = size_t(-1)) override {
		offset = std::min(offset, this->capacity());
		count = std::min(count, this->capacity() - offset);
		if(!m_spare.empty()) {
			releaseSpare(m_linear ? SpareIdleFrames : 0);
		}
		beforeWrite(offset, count, flags);
		if(m_other.data && !(flags & NoOverwrite)) {
			// Outside the Dynamic contract (see switchBlock): the whole range may change
			markChanged(offset, count);
		}
		return m_data + offset;
	}

	// Nothing to do: the end of the frame flushes the CPU's data cache over all linear memory (C3D_FrameEnd)
	void unlock() override { }

	void draw(Renderer::Primitive primitive, size_t count, size_t offset = 0) const override {
		if(offset < this->capacity() && count > 0) {
			submit(primitive, offset, std::min(count, this->capacity() - offset), nullptr, 0);
		}
	}

	// The indices are relative to offset (glDrawRangeElementsBaseVertex in the GL renderer), count is the size of the
	// range they use
	void drawIndexed(Renderer::Primitive primitive, size_t count, size_t offset, const unsigned short * indices,
	                 size_t nbindices) const override {
		if(offset < this->capacity() && count > 0 && indices && nbindices > 0) {
			submit(primitive, offset, std::min(count, this->capacity() - offset), indices, nbindices);
		}
	}

private:

	//! Linear memory blocks this buffer used before (orphaned), with the frame tag of their last draw
	struct Block {
		Vertex * data;
		unsigned int drawnTag;
	};

	//! Linear blocks at most, the current one included: beyond, writes continue in the heap
	static constexpr size_t MaxBlocks = 4;
	//! Frames before a Dynamic buffer that did not get its second block tries again (about 10 s at 30 fps)
	static constexpr unsigned int OtherRetryFrames = 300;
	//! Frames a spare block may go undrawn before it is freed (4 s at 30 fps): one heavy frame does not keep it
	static constexpr unsigned int SpareIdleFrames = 120;
	//! Buffers up to this size (the water and lava buffer: 4000 vertices, 156 KiB) take their spare blocks down to
	//! CTR_LINEAR_RESERVE_MIN: CTR_LINEAR_RESERVE is above what heavy levels leave free, and without a spare block a
	//! rewrite after a draw in the same frame changes what that draw shows
	static constexpr size_t SmallSpareBytes = size_t(256) << 10;

	/*
	 * A block of linear memory, NULL if fewer than keepFree bytes would stay free after it (see CTR_LINEAR_RESERVE):
	 * CTR_LINEAR_RESERVE_MIN for the buffer's own block (otherwise in the heap) and the spare blocks of small buffers,
	 * CTR_LINEAR_RESERVE for the spare blocks of large ones and the second block of a Dynamic buffer
	 */
	static Vertex * allocate(size_t capacity, size_t keepFree) {
		Vertex * data = static_cast<Vertex *>(ctrLinearAlloc(unsigned(capacity * sizeof(Vertex)), keepFree));
		if(data) {
			std::uninitialized_fill_n(data, capacity, Vertex());
		}
		return data;
	}

	/*
	 * Free the spare blocks last drawn idleFrames frames ago or earlier (with 0: every spare block this frame does not
	 * draw from; ctrLinearFreeAfterGpu defers the ones the GPU may still read). The blocks drawn in this frame stay:
	 * a write that orphans the buffer again this frame (ADR 0016) still finds them.
	 */
	void releaseSpare(unsigned int idleFrames) {
		const unsigned int frames = ctrFrameCount();
		auto idle = [frames, idleFrames](const Block & block) {
			// A block drawn in this frame has the tag frames + 1
			return block.drawnTag + idleFrames <= frames;
		};
		for(const Block & block : m_spare) {
			if(idle(block)) {
				ctrLinearFreeAfterGpu(block.data, block.drawnTag);
			}
		}
		m_spare.erase(std::remove_if(m_spare.begin(), m_spare.end(), idle), m_spare.end());
	}

	// CtrLinearBlocks (ctrLinearTrim): the spare blocks this frame does not draw from, and the second block of a
	// Dynamic buffer (switches happen outside frames, so this frame never draws from it): the buffer waits for the GPU
	// again until switchBlock allocates it anew, OtherRetryFrames frames later
	void trimBlocks() override {
		releaseSpare(0);
		if(m_other.data) {
			ctrLinearFreeAfterGpu(m_other.data, m_other.drawnTag);
			m_other.data = nullptr;
			m_other.drawnTag = 0;
			m_changed.clear();
			m_changed.shrink_to_fit();
			m_otherRetryFrame = ctrFrameCount() + OtherRetryFrames;
		}
	}

	void beforeWrite(size_t offset, size_t count, BufferFlags flags) {
		if(!m_linear) {
			return;
		}
		if(m_drawnTag != 0 && m_drawnTag == ctrFrameCount() && ctrGpuFrameTag() == 0) {
			// The last frame drew from it and this one has not started: the GPU may still be reading it. Inside a
			// frame there is nothing to wait for (its start waited for the last frame).
			// If the GPU is already done, the frame starts now: its C3D_FrameBegin found the GX queue of the last
			// frame, the only one that could still read m_data, finished, so the write goes in place, with no copy
			// and no wait (for a buffer that is not Dynamic, what ctrWaitGpuIdle would do, without blocking).
			// m_changed is left as it is and keeps growing (setData and locks without NoOverwrite mark their range,
			// the draws of the frame the vertices they read): the next switch copies everything written since the
			// two blocks were last equal, so m_changed still covers every difference between them.
			if(!ctrTryEnsureFrame() && !switchBlock()) {
				ctrWaitGpuIdle();
				ctrNoteVertexBufferWait();
			}
		}
		if(m_rangeTag != 0 && m_rangeTag == ctrGpuFrameTag()) {
			if(flags & DiscardBuffer) {
				// A discard restarts the buffer from the top (the circular buffer wrapping around): the writes that
				// follow it are NoOverwrite and unchecked, and could reach what this frame has already drawn from
				// this block, so always continue in another block, whatever this write overlaps.
				orphan(true);
			} else if(!(flags & NoOverwrite) && offset < m_rangeEnd && m_rangeBegin < offset + count) {
				orphan(false);
			}
		}
	}

	// Continue in a block the GPU does not read in this frame. Called inside a frame, which has waited for the GPU to
	// finish the earlier ones: only the blocks drawn in this frame are still needed.
	void orphan(bool discard) {
		const unsigned int tag = ctrGpuFrameTag();
		Block next = { nullptr, 0 };
		for(auto it = m_spare.begin(); it != m_spare.end(); ++it) {
			if(it->drawnTag != tag) {
				next = *it;
				m_spare.erase(it);
				break;
			}
		}
		if(!next.data && m_spare.size() + 1 < MaxBlocks) {
			const bool small = this->capacity() * sizeof(Vertex) <= SmallSpareBytes;
			next.data = allocate(this->capacity(), small ? CTR_LINEAR_RESERVE_MIN : CTR_LINEAR_RESERVE);
		}
		if(!next.data) {
			// The command list (and the stereo replay) already references m_data. Rewriting it would change
			// those draws even though the GPU has not started them yet. Use the same immutable draw copies
			// as a buffer created without linear memory; keep the old block alive for its queued draws.
			m_heap.resize(this->capacity());
			if(!discard) {
				std::copy(m_data, m_data + this->capacity(), m_heap.data());
			}
			m_spare.push_back(Block{ m_data, m_drawnTag });
			m_data = m_heap.data();
			m_linear = false;
			m_drawnTag = 0;
			m_rangeTag = 0;
			if(m_other.data) {
				ctrLinearFreeAfterGpu(m_other.data, m_other.drawnTag);
				m_other = { nullptr, 0 };
				m_changed.clear();
			}
			ctrTraceEvent("vertex buffer: no spare linear block, using immutable copies from the heap");
			return;
		}
		if(!discard) {
			std::copy(m_data, m_data + this->capacity(), next.data);
		} else if(m_other.data) {
			// The new block's content has nothing to do with the old one: copy it all at the next switch
			markChanged(0, this->capacity());
		}
		m_spare.push_back(Block{ m_data, m_drawnTag });
		m_data = next.data;
		m_drawnTag = next.drawnTag;
		m_rangeTag = 0;
	}

	/*
	 * Double buffering of a Renderer::Dynamic buffer, for a write outside a frame while the GPU may still read m_data
	 * (the frame submitted last drew from it, and the next one could not start at once, see beforeWrite): rather than
	 * wait for the GPU, continue in the other block, which the GPU is done with. Frame tags: outside a frame,
	 * ctrFrameCount() frames have been submitted and the GPU may still run the last one (tag ctrFrameCount()), but
	 * that frame began with C3D_FrameBegin, which waited for the GX queue of all the earlier ones: a block last drawn
	 * with a smaller tag (or never) is free. The other block was replaced by m_data at the last switch, outside a
	 * frame, so it was last drawn at least one frame before m_data was: it is free (checked anyway). Switches only
	 * happen outside a frame, so all the draws of a frame read one block.
	 *
	 * The other block is brought up to date before the write, so the buffer holds exactly what one block would and
	 * every draw reads the same vertices:
	 *  - at the first switch it is allocated and m_data is copied into it whole (reading m_data while the GPU reads it
	 *    is safe);
	 *  - afterwards only the vertices marked in m_changed are copied: everything that may have been written to m_data
	 *    since the two blocks were last equal. setData and a lock without NoOverwrite mark their range; a lock flagged
	 *    NoOverwrite is trusted to write only vertices that draws from the same block then read (the Dynamic contract:
	 *    flushRoomVertexWrites, at the start of ARX_SCENE_Render and so usually inside the frame, writes the colours,
	 *    and water and lava texture coordinates, of the polygons the culling added to the frame's index lists, before
	 *    ARX_SCENE_Render draws those lists), and submit marks
	 *    every vertex a draw reads. That covers more than what was written (polygons drawn but not rewritten, such as
	 *    the POLY_TRANS ones or those the infravision path cannot light, are copied unchanged), never less.
	 * The second block is only allocated while at least CTR_LINEAR_RESERVE bytes of linear memory stay free after it
	 * (textures come from there too), and goes back when a texture needs the memory (trimBlocks); otherwise, or if the
	 * allocation fails, writes wait for the GPU as before, and the buffer tries again OtherRetryFrames frames later.
	 * Returns false if it did not switch.
	 */
	bool switchBlock() {
		if(m_usage != Renderer::Dynamic) {
			return false;
		}
		const size_t n = this->capacity();
		size_t copied = n;
		#if ARX_CPU_SELFCHECK
		size_t staleBefore[3] = { 0, 0, 0 };
		#endif
		if(!m_other.data) {
			const unsigned int frames = ctrFrameCount();
			if(frames < m_otherRetryFrame) {
				return false;
			}
			m_other.data = static_cast<Vertex *>(ctrLinearAlloc(unsigned(n * sizeof(Vertex)), CTR_LINEAR_RESERVE));
			if(!m_other.data) {
				m_otherRetryFrame = frames + OtherRetryFrames;
				static bool logged = false;
				if(!logged) {
					logged = true;
					ctrTraceEvent("vertex buffer: no second block (linear memory below the reserve), writes wait for "
					              "the GPU");
				}
				return false;
			}
			std::uninitialized_copy(m_data, m_data + n, m_other.data);
			m_other.drawnTag = 0;
			m_changed.assign((n + 31) / 32, 0);
		} else {
			if(m_other.drawnTag >= ctrFrameCount()) {
				return false;
			}
			#if ARX_CPU_SELFCHECK
			compareBlocks(staleBefore);
			#endif
			copied = copyChanged();
		}
		#if ARX_CPU_SELFCHECK
		size_t mismatchAfter[3];
		compareBlocks(mismatchAfter);
		ctrVertexBufferSelfCheck(n, staleBefore, mismatchAfter);
		#endif
		std::swap(m_data, m_other.data);
		std::swap(m_drawnTag, m_other.drawnTag);
		m_rangeTag = 0;
		ctrNoteVertexBufferSwitch(copied);
		return true;
	}

	//! Copy the vertices marked in m_changed from m_data into the other block, clear the marks; returns how many
	size_t copyChanged() {
		const size_t n = this->capacity();
		size_t copied = 0;
		for(size_t word = 0; word < m_changed.size(); word++) {
			std::uint32_t bits = m_changed[word];
			if(!bits) {
				continue;
			}
			m_changed[word] = 0;
			// Each run of marked vertices in this word
			while(bits) {
				const unsigned int begin = unsigned(__builtin_ctz(bits));
				const std::uint32_t after = ~(bits >> begin);
				const unsigned int length = after ? unsigned(__builtin_ctz(after)) : 32u - begin;
				const size_t first = word * 32 + begin;
				const size_t end = std::min(first + length, n);
				std::copy(m_data + first, m_data + end, m_other.data + first);
				copied += end - first;
				bits = (begin + length >= 32) ? 0 : bits & ~(((std::uint32_t(1) << length) - 1) << begin);
			}
		}
		return copied;
	}

	void markChanged(size_t vertex) const {
		m_changed[vertex >> 5] |= std::uint32_t(1) << (vertex & 31);
	}

	void markChanged(size_t first, size_t count) const {
		const size_t end = first + std::min(count, this->capacity() - std::min(first, this->capacity()));
		for(size_t vertex = first; vertex < end;) {
			if((vertex & 31) == 0 && end - vertex >= 32) {
				m_changed[vertex >> 5] = ~std::uint32_t(0);
				vertex += 32;
			} else {
				markChanged(vertex);
				vertex++;
			}
		}
	}

	#if ARX_CPU_SELFCHECK
	// Vertices that differ between the two blocks (bytes): in position (everything but the colour and the texture
	// coordinates), texture coordinates and colour
	void compareBlocks(size_t diff[3]) const {
		diff[0] = diff[1] = diff[2] = 0;
		for(size_t i = 0; i < this->capacity(); i++) {
			Vertex a = m_data[i];
			const Vertex & b = m_other.data[i];
			const bool uv = std::memcmp(&a.uv, &b.uv, sizeof(a.uv)) != 0;
			const bool color = std::memcmp(&a.color, &b.color, sizeof(a.color)) != 0;
			std::memcpy(&a.uv, &b.uv, sizeof(a.uv));
			a.color = b.color;
			diff[0] += (std::memcmp(&a, &b, sizeof(Vertex)) != 0) ? 1 : 0;
			diff[1] += uv ? 1 : 0;
			diff[2] += color ? 1 : 0;
		}
	}
	#endif

	void submit(Renderer::Primitive primitive, size_t offset, size_t count, const unsigned short * indices,
	            size_t nindices) const {
		if(m_other.data) {
			// What this draw reads, for the next switch (even if the draw is dropped: the engine may have written it)
			if(indices) {
				for(size_t i = 0; i < nindices; i++) {
					const size_t vertex = offset + indices[i];
					if(vertex < this->capacity()) {
						markChanged(vertex);
					}
				}
			} else {
				markChanged(offset, count);
			}
		}
		const Vertex * vertices = m_data;
		size_t first = offset;
		if(indices) {
			vertices = m_data + offset;
			first = 0;
		}
		if(!m_linear) {
			Vertex * copy = static_cast<Vertex *>(ctrGpuPoolAlloc(unsigned(count * sizeof(Vertex))));
			if(!copy) {
				return;
			}
			std::copy(m_data + offset, m_data + offset + count, copy);
			vertices = copy;
			first = 0;
		}
		unsigned int tag = ctrSubmitVertices(CtrVertexFormatOf<Vertex>::value, primitive, vertices, first, count,
		                                     indices, nindices);
		if(tag == 0 || !m_linear) {
			return;
		}
		m_drawnTag = tag;
		if(m_rangeTag != tag) {
			m_rangeTag = tag;
			m_rangeBegin = offset;
			m_rangeEnd = offset + count;
		} else {
			m_rangeBegin = std::min(m_rangeBegin, offset);
			m_rangeEnd = std::max(m_rangeEnd, offset + count);
		}
	}

	Renderer::BufferUsage m_usage;
	Vertex * m_data;
	bool m_linear;
	std::vector<Vertex> m_heap;
	std::vector<Block> m_spare;
	//! The other block of a double-buffered Dynamic buffer (switchBlock), null until the first switch
	Block m_other;
	//! While there is no other block: ctrFrameCount() from which switchBlock may try to allocate it again
	unsigned int m_otherRetryFrame;
	//! One bit per vertex, while there is another block: may differ between m_data and the other block
	mutable std::vector<std::uint32_t> m_changed;
	//! Frame tag (ctrGpuDraw) of the last draw from m_data, 0 if none
	mutable unsigned int m_drawnTag;
	//! The vertices drawn from m_data in the frame of m_rangeTag (begin and end of their span)
	mutable unsigned int m_rangeTag;
	mutable size_t m_rangeBegin;
	mutable size_t m_rangeEnd;

};

#endif // ARX_GRAPHICS_CTR_CTRVERTEXBUFFER_H
