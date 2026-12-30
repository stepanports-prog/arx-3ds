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

#ifndef ARX_IO_CHUNKEDBUFFER_H
#define ARX_IO_CHUNKEDBUFFER_H

#include <stddef.h>
#include <memory>
#include <vector>

/*!
 * Data kept in chunks of a fixed size instead of one contiguous block, for a file that is parsed once from
 * start to end and whose parsed part can be freed on the way.
 *
 * On the 3DS newlib's malloc only takes memory from the system with sbrk, so the decompressed scene data of
 * the largest levels (11-14 MiB) needed a free contiguous block of that size, which the heap no longer had
 * after a few level changes, with plenty of free memory in smaller pieces (std::bad_alloc on a level change).
 *
 * Memory given to assignExternal() is used as a single chunk, without a copy, and never released.
 * The buffer must not change while a Reader exists.
 */
class ChunkedBuffer {
	
public:
	
	static constexpr size_t DefaultChunkSize = 64 * 1024;
	
	class Reader;
	
	explicit ChunkedBuffer(size_t chunkSize = DefaultChunkSize) noexcept;
	
	ChunkedBuffer(const ChunkedBuffer &) = delete;
	ChunkedBuffer & operator=(const ChunkedBuffer &) = delete;
	
	//! Append size bytes, filling the last chunk and allocating new ones of the chunk size as needed
	void append(const char * data, size_t size);
	
	/*!
	 * Replace the contents with size bytes at data as a single chunk, without copying them.
	 * The memory is not owned: it must outlive the buffer and its readers.
	 */
	void assignExternal(const char * data, size_t size);
	
	//! Free all chunks
	void clear() noexcept;
	
	[[nodiscard]] size_t size() const noexcept { return m_size; }
	[[nodiscard]] bool empty() const noexcept { return m_size == 0; }
	
private:
	
	struct Chunk {
		std::unique_ptr<char[]> memory; //!< null for external memory and for released chunks
		const char * data;              //!< null for released chunks
		size_t size;                    //!< bytes used
		size_t capacity;                //!< bytes allocated, size for external memory
	};
	
	size_t m_chunkSize;
	std::vector<Chunk> m_chunks;
	size_t m_size;
	
};

/*!
 * Sequential reads from a ChunkedBuffer.
 *
 * A read that lies inside one chunk returns a pointer into the chunk, without a copy. A read that crosses
 * the end of a chunk is copied into a separate block of its own, so earlier results stay valid.
 * Results stay valid until the next call to release().
 */
class ChunkedBuffer::Reader {
	
public:
	
	explicit Reader(ChunkedBuffer & buffer) noexcept;
	
	Reader(const Reader &) = delete;
	Reader & operator=(const Reader &) = delete;
	
	/*!
	 * Read size bytes and advance past them.
	 * \return nullptr if fewer than size bytes remain (the position does not change)
	 */
	[[nodiscard]] const char * read(size_t size);
	
	//! Bytes after the current position
	[[nodiscard]] size_t remaining() const noexcept { return m_buffer.m_size - m_position; }
	
	/*!
	 * Free the chunks that lie entirely before the current position and the copies made for reads that
	 * crossed chunk boundaries: all results of earlier reads become invalid.
	 * Memory given to assignExternal() is never freed.
	 */
	void release() noexcept;
	
private:
	
	//! Move from the end of a chunk to the start of the next one, if there is one
	void skipFinishedChunks() noexcept;
	
	ChunkedBuffer & m_buffer;
	size_t m_chunk;    //!< chunk of the current position
	size_t m_offset;   //!< current position in that chunk
	size_t m_position; //!< bytes read so far
	size_t m_released; //!< chunks before this one have been released
	std::vector<std::unique_ptr<char[]>> m_joined; //!< copies of reads that crossed a chunk boundary
	
};

#endif // ARX_IO_CHUNKEDBUFFER_H
