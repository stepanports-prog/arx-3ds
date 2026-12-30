/*
 * Copyright 2011-2022 Arx Libertatis Team (see the AUTHORS file)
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
/* Based on:
===========================================================================
ARX FATALIS GPL Source Code
Copyright (C) 1999-2010 Arkane Studios SA, a ZeniMax Media company.

This file is part of the Arx Fatalis GPL Source Code ('Arx Fatalis Source Code'). 

Arx Fatalis Source Code is free software: you can redistribute it and/or modify it under the terms of the GNU General Public 
License as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version.

Arx Fatalis Source Code is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied 
warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License along with Arx Fatalis Source Code.  If not, see 
<http://www.gnu.org/licenses/>.

In addition, the Arx Fatalis Source Code is also subject to certain additional terms. You should have received a copy of these 
additional terms immediately following the terms and conditions of the GNU General Public License which accompanied the Arx 
Fatalis Source Code. If not, please request a copy in writing from Arkane Studios at the address below.

If you have questions concerning this license or the applicable additional terms, you may contact in writing Arkane Studios, c/o 
ZeniMax Media Inc., Suite 120, Rockville, Maryland 20850 USA.
===========================================================================
*/

#include "cinematic/CinematicTexture.h"

#include <stddef.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <boost/algorithm/string/predicate.hpp>

#include "Configure.h"

#if ARX_HAVE_3DS
#include <malloc.h>
#endif

#include "graphics/Math.h"
#include "graphics/Renderer.h"
#include "graphics/image/Image.h"
#include "graphics/image/stb_image.h"
#include "graphics/texture/Texture.h"
#include "io/log/Logger.h"
#include "io/resource/ResourcePath.h"
#include "io/resource/PakReader.h"

#include "platform/LoadTrace.h"
#include "platform/Platform.h"
#if ARX_HAVE_3DS
#include "platform/ctr/CtrLoadTrace.h"
#include "platform/ctr/CtrSystem.h"
#endif

#include "util/Cast.h"


static const Vec2i cinMaxSize = Vec2i(256, 256);

CinematicBitmap::~CinematicBitmap()
{
	grid.FreeGrille();
}

namespace {

#if ARX_HAVE_3DS

//! Heap in use and the most of it during the current cinematic load (sampled where the decoding holds the most)
struct CinematicHeapTrace {
	size_t before = 0;
	size_t peak = 0;
};

CinematicHeapTrace g_cinematicHeap;

size_t cinematicHeapUsed() {
	return size_t(mallinfo().uordblks);
}

void cinematicNoteHeap() {
	g_cinematicHeap.peak = std::max(g_cinematicHeap.peak, cinematicHeapUsed());
}

#else

void cinematicNoteHeap() { }

#endif

int ceilDiv(int value, int divisor) {
	return (value + divisor - 1) / divisor;
}

//! Texels of one tile of the bitmap (source pixels start .. start + count) in a texture downscaled by factor
int tileTexels(int start, int count, int factor) {
	return ceilDiv(start + count, factor) - start / factor;
}

/*!
 * Box filter of factor x factor pixels while a TGA file streams in (PakFile::readChunks): the decoder keeps one row
 * of the file and one of sums, and the image it makes is the downscaled one. The cinematic bitmaps are uncompressed
 * 16-bit TGA files of up to 4.7 million pixels (planéte.tga, end_game.cin); decoding them whole took the stored
 * bytes, the file, the decoded image and its copy at once (8 bytes per pixel, 38 MB for that one).
 * Only uncompressed true-colour files whose rows go left to right: anything else is unsupported() and decoded
 * whole by decodeWholeBitmap. The colours are those of stb_image (5-bit channels as c << 3 | c >> 2, no alpha in 16 bits).
 */
class DownscalingTgaReader {
	
public:
	
	explicit DownscalingTgaReader(int factor)
		: m_factor(factor)
	{ }
	
	//! PakFile::ChunkSink: false once the image is complete or the file cannot be decoded
	bool feed(const char * data, size_t size);
	
	bool done() const { return m_state == Done; }
	bool unsupported() const { return m_state == Unsupported; }
	
	Vec2i sourceSize() const { return m_size; }
	Image & image() { return m_image; }
	
private:
	
	enum State { Header, Skip, Pixels, Done, Unsupported };
	
	bool parseHeader();
	void decodeRow();
	
	int m_factor;
	State m_state = Header;
	unsigned char m_header[18] = { };
	size_t m_headerBytes = 0;
	size_t m_skip = 0;
	Vec2i m_size = Vec2i(0);
	size_t m_bytesPerPixel = 0;
	bool m_bottomUp = true;
	size_t m_channels = 0;
	std::vector<unsigned char> m_row;
	size_t m_rowBytes = 0;
	int m_rowsRead = 0;
	std::vector<u32> m_sums;
	int m_sumRows = 0;
	Image m_image;
	
};

bool DownscalingTgaReader::parseHeader() {
	
	const unsigned char * h = m_header;
	const size_t idLength = h[0];
	const int colorMapType = h[1];
	const int imageType = h[2];
	m_size = Vec2i(h[12] | (h[13] << 8), h[14] | (h[15] << 8));
	const int bitsPerPixel = h[16];
	const int descriptor = h[17];
	
	if(colorMapType != 0 || imageType != 2 || (descriptor & 0x10) || m_size.x <= 0 || m_size.y <= 0) {
		return false;
	}
	switch(bitsPerPixel) {
		case 16: m_bytesPerPixel = 2, m_channels = 3; break;
		case 24: m_bytesPerPixel = 3, m_channels = 3; break;
		case 32: m_bytesPerPixel = 4, m_channels = 4; break;
		default: return false;
	}
	m_bottomUp = !(descriptor & 0x20);
	m_skip = idLength;
	m_rowBytes = size_t(m_size.x) * m_bytesPerPixel;
	m_row.reserve(m_rowBytes);
	
	const Vec2i out(ceilDiv(m_size.x, m_factor), ceilDiv(m_size.y, m_factor));
	m_sums.assign(size_t(out.x) * m_channels, 0);
	m_image.create(size_t(out.x), size_t(out.y), m_channels == 4 ? Image::Format_R8G8B8A8 : Image::Format_R8G8B8);
	
	return true;
}

void DownscalingTgaReader::decodeRow() {
	
	// Nested in the inflate scope of PakFile::readChunks, which calls the decoder while it decompresses
	ARX_LOAD_TRACE_SCOPE(decodeTrace, CTR_LOAD_IMAGE_DECODE, size_t(m_size.x));
	
	const unsigned char * p = m_row.data();
	u32 * sum = m_sums.data();
	for(int x = 0; x < m_size.x; x += m_factor, sum += m_channels) {
		const int end = std::min(x + m_factor, int(m_size.x));
		if(m_bytesPerPixel == 2) {
			for(int i = x; i < end; i++, p += 2) {
				const u32 v = u32(p[0]) | (u32(p[1]) << 8);
				const u32 r = (v >> 10) & 31u, g = (v >> 5) & 31u, b = v & 31u;
				sum[0] += (r << 3) | (r >> 2);
				sum[1] += (g << 3) | (g >> 2);
				sum[2] += (b << 3) | (b >> 2);
			}
		} else {
			// BGR(A) in the file
			for(int i = x; i < end; i++, p += m_bytesPerPixel) {
				sum[0] += p[2];
				sum[1] += p[1];
				sum[2] += p[0];
				if(m_channels == 4) {
					sum[3] += p[3];
				}
			}
		}
	}
	u32 * sums = m_sums.data();
	m_sumRows++;
	
	// Row of the image from the top
	const int y = m_bottomUp ? m_size.y - 1 - m_rowsRead : m_rowsRead;
	m_rowsRead++;
	
	const bool groupDone = m_bottomUp ? (y % m_factor == 0) : (y % m_factor == m_factor - 1 || y == m_size.y - 1);
	if(!groupDone) {
		return;
	}
	
	const size_t width = m_image.getWidth();
	unsigned char * dst = m_image.getData() + size_t(y / m_factor) * width * m_channels;
	for(size_t x = 0; x < width; x++) {
		const u32 columns = u32(std::min(m_factor, int(m_size.x) - int(x) * m_factor));
		const u32 count = columns * u32(m_sumRows);
		for(size_t c = 0; c < m_channels; c++, dst++) {
			u32 & total = sums[x * m_channels + c];
			*dst = static_cast<unsigned char>((total + count / 2) / count);
			total = 0;
		}
	}
	m_sumRows = 0;
}

bool DownscalingTgaReader::feed(const char * data, size_t size) {
	
	const unsigned char * in = reinterpret_cast<const unsigned char *>(data);
	
	while(size > 0) {
		switch(m_state) {
			
			case Header: {
				size_t count = std::min(size, sizeof(m_header) - m_headerBytes);
				std::memcpy(m_header + m_headerBytes, in, count);
				m_headerBytes += count, in += count, size -= count;
				if(m_headerBytes == sizeof(m_header)) {
					m_state = parseHeader() ? Skip : Unsupported;
				}
				break;
			}
			
			case Skip: {
				size_t count = std::min(size, m_skip);
				m_skip -= count, in += count, size -= count;
				if(m_skip == 0) {
					m_state = Pixels;
				}
				break;
			}
			
			case Pixels: {
				size_t count = std::min(size, m_rowBytes - m_row.size());
				m_row.insert(m_row.end(), in, in + count);
				in += count, size -= count;
				if(m_row.size() == m_rowBytes) {
					decodeRow();
					m_row.clear();
					if(m_rowsRead == m_size.y) {
						m_state = Done;
						cinematicNoteHeap(); // the image, the rows and the chunk of the file
					}
				}
				break;
			}
			
			case Done:
			case Unsupported:
				return false;
			
		}
	}
	
	return m_state != Done && m_state != Unsupported;
}

//! Box filter of factor x factor pixels, for bitmaps that are not decoded while they stream in
void downscalePixels(const unsigned char * src, Vec2i size, Image::Format format, Image & small, int factor) {
	
	const size_t channels = Image::getNumChannels(format);
	const size_t srcW = size_t(size.x);
	const size_t srcH = size_t(size.y);
	const size_t f = size_t(factor);
	small.create(size_t(ceilDiv(size.x, factor)), size_t(ceilDiv(size.y, factor)), format);
	cinematicNoteHeap();
	
	unsigned char * dst = small.getData();
	for(size_t y = 0; y < small.getHeight(); y++) {
		const size_t rows = std::min(f, srcH - y * f);
		for(size_t x = 0; x < small.getWidth(); x++) {
			const size_t columns = std::min(f, srcW - x * f);
			for(size_t c = 0; c < channels; c++) {
				u32 sum = 0;
				for(size_t sy = 0; sy < rows; sy++) {
					const unsigned char * p = src + ((y * f + sy) * srcW + x * f) * channels + c;
					for(size_t sx = 0; sx < columns; sx++, p += channels) {
						sum += *p;
					}
				}
				const u32 count = u32(rows * columns);
				*dst++ = static_cast<unsigned char>((sum + count / 2) / count);
			}
		}
	}
	
}

/*!
 * Bitmaps the streaming TGA decoder does not read (another format, a TGA it does not support or could not read to
 * the end): decoded whole by stb_image and downscaled from its pixels. Image::load held the file, the pixels of
 * stb_image and their copy at once, and then the copy and the downscaled image; here the file and the pixels, then
 * the pixels and the downscaled image (the file is freed first, the pixels are not copied).
 * The downscale factor does not lower that peak (the pixels are full size): on the 3DS a bitmap whose pixels and
 * downscaled image do not fit the largest free block is left out rather than run the heap out. The bitmaps of the
 * game are all uncompressed TGA files the streaming decoder reads; this is for other data.
 */
bool decodeWholeBitmap(const PakFile & file, const res::path & filename, int factor, Image & image, Vec2i & size) {
	
	std::string buffer = file.read();
	if(buffer.empty()) {
		return false;
	}
	cinematicNoteHeap();
	
	const stbi::stbi_uc * raw = reinterpret_cast<const stbi::stbi_uc *>(buffer.data());
	int width = 0, height = 0, bpp = 0, fmt = 0;
	if(!stbi::stbi_info_from_memory(raw, int(buffer.size()), &width, &height, &bpp, &fmt)) {
		LogError << "Could not read cinematic bitmap " << filename;
		return false;
	}
	// As Image::load: 16-bit TGA files as RGB
	const int requiredBpp = (fmt == stbi::STBI_tga && bpp == 2) ? 3 : 0;
	
	#if ARX_HAVE_3DS
	const size_t pixels = size_t(width) * size_t(height);
	const size_t downscaledPixels = size_t(ceilDiv(width, factor)) * size_t(ceilDiv(height, factor));
	const size_t needed = (pixels + downscaledPixels) * 4;
	const size_t largestFree = size_t(ctrLargestFreeKiB()) * 1024;
	if(needed > largestFree) {
		LogError << "Not enough memory to decode cinematic bitmap " << filename << " (" << width << 'x' << height
		         << ", " << (needed / 1024) << " KiB, largest free " << (largestFree / 1024) << " KiB)";
		return false;
	}
	#endif
	
	struct StbiFree {
		void operator()(stbi::stbi_uc * pixels) const { stbi::stbi_image_free(pixels); }
	};
	std::unique_ptr<stbi::stbi_uc, StbiFree> decoded(
		stbi::stbi_load_from_memory(raw, int(buffer.size()), &width, &height, &bpp, requiredBpp));
	cinematicNoteHeap();
	std::string().swap(buffer);
	if(!decoded) {
		LogError << "Could not decode cinematic bitmap " << filename;
		return false;
	}
	
	Image::Format format = Image::Format_Unknown;
	switch(requiredBpp ? requiredBpp : bpp) {
		case stbi::STBI_grey:       format = Image::Format_L8; break;
		case stbi::STBI_grey_alpha: format = Image::Format_L8A8; break;
		case stbi::STBI_rgb:        format = Image::Format_R8G8B8; break;
		case stbi::STBI_rgb_alpha:  format = Image::Format_R8G8B8A8; break;
		default: return false;
	}
	
	size = Vec2i(width, height);
	downscalePixels(decoded.get(), size, format, image, factor);
	
	return true;
}

#if ARX_HAVE_3DS

//! Size of the texture CtrTexture makes for these texels: a power of two of at least 8
int gpuTextureSize(int texels) {
	int size = 8;
	while(size < texels) {
		size *= 2;
	}
	return size;
}

//! Bytes of the GPU textures of a bitmap cut into tiles and downscaled by factor, at 16 bits per texel
size_t cinematicTextureBytes(Vec2i size, int factor) {
	size_t bytes = 0;
	for(int y = 0; y < size.y; y += cinMaxSize.y) {
		const int h = gpuTextureSize(tileTexels(y, std::min(cinMaxSize.y, size.y - y), factor));
		for(int x = 0; x < size.x; x += cinMaxSize.x) {
			const int w = gpuTextureSize(tileTexels(x, std::min(cinMaxSize.x, size.x - x), factor));
			bytes += size_t(w) * size_t(h) * 2;
		}
	}
	return bytes;
}

#endif // ARX_HAVE_3DS

} // anonymous namespace

res::path findCinematicBitmap(const res::path & path) {
	
	if(path.basename().empty()) {
		return { };
	}
	
	res::path filename = path;
	if(g_resources->getFile(filename.set_ext(".bmp"))) {
		return filename;
	}
	if(g_resources->getFile(filename.set_ext("tga"))) {
		return filename;
	}
	
	return { };
}

Vec2i cinematicBitmapSize(const res::path & filename) {
	
	PakFile * file = g_resources->getFile(filename);
	if(!file) {
		return Vec2i(0);
	}
	
	// The header is enough for stb_image: the file is not read past its first chunk
	const size_t headSize = 64 * 1024;
	std::string head;
	(void)file->readChunks([&head](const char * data, size_t size) {
		head.append(data, std::min(size, headSize - head.size()));
		return head.size() < headSize;
	});
	
	int width = 0, height = 0, bpp = 0, fmt = 0;
	const stbi::stbi_uc * raw = reinterpret_cast<const stbi::stbi_uc *>(head.data());
	if(!stbi::stbi_info_from_memory(raw, int(head.size()), &width, &height, &bpp, &fmt)) {
		return Vec2i(0);
	}
	
	return Vec2i(width, height);
}

int cinematicDownscaleFactor(const std::vector<Vec2i> & sizes) {
	
	#if ARX_HAVE_3DS
	
	/*
	 * The top screen is 400x240 and the bitmaps were made for 640x480 (1100x820 pixels, panned and zoomed): at half
	 * size a texel is about a pixel of the screen, and the box filter keeps them from shimmering (the textures have
	 * no mipmaps). The textures of a cinematic stay in linear memory while it plays and the heap holds the
	 * downscaled bitmap while it is decoded: both budgets depend on what is free, which during the game is little
	 * (level12: 5.3 MB linear, the heap 50 MB of ~80 used when ylside.cin failed). The heap budget is that of the
	 * streaming TGA decoder; a bitmap decoded whole holds its full size pixels whatever the factor, and
	 * decodeWholeBitmap checks them against the largest free block itself.
	 */
	const size_t MiB = 1024 * 1024;
	const size_t linearBudget = glm::clamp(ctrLinearFreeBytes() / 4, 1 * MiB, 4 * MiB);
	const size_t heapBudget = glm::clamp(size_t(ctrLargestFreeKiB()) * 1024 / 4, 1 * MiB, 8 * MiB);
	
	int factor = 2;
	for(; factor < 16; factor *= 2) {
		size_t textures = 0;
		size_t largest = 0;
		for(Vec2i size : sizes) {
			textures += cinematicTextureBytes(size, factor);
			largest = std::max(largest, size_t(ceilDiv(size.x, factor)) * size_t(ceilDiv(size.y, factor)) * 4);
		}
		if(textures <= linearBudget && largest <= heapBudget) {
			break;
		}
	}
	
	return factor;
	
	#else
	
	ARX_UNUSED(sizes);
	return 1;
	
	#endif
}

std::unique_ptr<CinematicBitmap> CreateCinematicBitmap(const res::path & filename, int scale, int downscale) {
	
	LogDebug("loading cinematic texture " << filename);
	
	PakFile * file = filename.empty() ? nullptr : g_resources->getFile(filename);
	if(!file) {
		return { };
	}
	
	const int factor = std::max(downscale, 1);
	
	// Decoded downscaled while the file streams in; other formats whole and downscaled after
	Vec2i size(0);
	DownscalingTgaReader tga(factor);
	Image downscaled;
	const Image * bitmap = nullptr;
	const bool isTga = boost::iequals(filename.ext(), ".tga");
	if(isTga) {
		(void)file->readChunks([&tga](const char * data, size_t count) { return tga.feed(data, count); });
	}
	if(tga.done()) {
		size = tga.sourceSize();
		bitmap = &tga.image();
	} else {
		if(isTga && !tga.unsupported()) {
			// Cut short or not read: stb_image decodes what there is, as before the streaming decoder, so that the
			// bitmap keeps its place among those of the cinematic
			LogWarning << "Could not stream cinematic bitmap " << filename << ", decoding it whole";
		}
		tga.image().reset();
		if(!decodeWholeBitmap(*file, filename, factor, downscaled, size)) {
			return { };
		}
		bitmap = &downscaled;
	}
	const Image & cinematicImage = *bitmap;
	
	std::unique_ptr<CinematicBitmap> bi = std::make_unique<CinematicBitmap>();
	
	Vec2i nb = size / cinMaxSize;
	
	if(size.x % cinMaxSize.x)
		nb.x++;

	if(size.y % cinMaxSize.y)
		nb.y++;
	
	// The grid is in pixels of the bitmap file at any downscale factor: the keyframes position it in them
	bi->m_size = size;
	bi->m_count = nb;
	
	bi->grid.AllocGrille(bi->m_count, Vec2f(bi->m_size), Vec2f(((bi->m_size.x > cinMaxSize.x) ? cinMaxSize.x : bi->m_size.x), ((bi->m_size.y > cinMaxSize.y) ? cinMaxSize.y : bi->m_size.y)), scale);

	int h = bi->m_size.y;

	while(nb.y) {

		int h2;

		if((h - cinMaxSize.y) < 0)
			h2 = h;
		else
			h2 = cinMaxSize.y;

		int w = bi->m_size.x;
		int nbxx = nb.x;

		while(nbxx) {
			int w2 = (w - cinMaxSize.x) < 0 ? w : cinMaxSize.x;
			
			// The texels of this tile in the downscaled image
			Vec2i bitmappos = Vec2i(bi->m_size.x - w, bi->m_size.y - h);
			Vec2i texpos = Vec2i(bitmappos.x / factor, bitmappos.y / factor);
			Vec2i texsize = Vec2i(tileTexels(bitmappos.x, w2, factor), tileTexels(bitmappos.y, h2, factor));
			
			Texture * tex = GRenderer->createTexture();
			tex->create(size_t(texsize.x), size_t(texsize.y), cinematicImage.getFormat());
			tex->getImage().copy(cinematicImage, 0, 0, size_t(texpos.x), size_t(texpos.y), size_t(texsize.x), size_t(texsize.y));
			cinematicNoteHeap();
			tex->upload();
			#if ARX_HAVE_3DS
			// The GPU texture has the texels and nothing uploads it again (no lost device on the 3DS): the copy in the
			// heap went on for as long as the cinematic was loaded (3 bytes per pixel, 19.7 MB for the introduction)
			tex->getImage().reset();
			#endif
			
			{
			Vec2i depc = Vec2i((bi->m_count.x - nbxx) * scale, (bi->m_count.y - nb.y) * scale);
			Vec2i tc = Vec2i(scale, scale);
			Vec2i bitmapw = Vec2i(w2, h2);
			
			bi->grid.AddQuadUVs(depc, tc, bitmappos, bitmapw, tex);
			}

			w -= cinMaxSize.x;

			nbxx--;
		}

		h -= cinMaxSize.y;
		nb.y--;
	}

	bi->grid.m_scale = scale;

	bi->grid.ReajustUV();

	return bi;
}

#if ARX_HAVE_3DS

void cinematicHeapTraceBegin() {
	g_cinematicHeap.before = cinematicHeapUsed();
	g_cinematicHeap.peak = g_cinematicHeap.before;
}

void cinematicHeapTraceEnd(const res::path & file, size_t bitmaps, size_t pixels, int factor, size_t linearBefore) {
	cinematicNoteHeap();
	char line[384];
	std::snprintf(line, sizeof(line), "cinematic %s: %u bitmaps, %u pixels downscaled %dx, heap used %u KiB before, "
	              "%u most, %u after, linear free %u KiB before, %u after", file.string().c_str(), unsigned(bitmaps),
	              unsigned(pixels), factor, unsigned(g_cinematicHeap.before / 1024), unsigned(g_cinematicHeap.peak / 1024),
	              unsigned(cinematicHeapUsed() / 1024), unsigned(linearBefore / 1024),
	              unsigned(ctrLinearFreeBytes() / 1024));
	ctrTraceEvent(line);
}

#endif

bool CinematicGrid::AllocGrille(Vec2i nb, Vec2f t, Vec2f d, int scale) {
	
	m_scale = scale;
	Vec2i oldnb = nb + Vec2i(1);
	nb *= scale;
	Vec2f oldd = d;
	d /= float(scale);
	
	m_nbvertexs = size_t(nb.x + 1) * size_t(nb.y + 1);
	m_vertexs.reserve(m_nbvertexs);
	
	m_count = nb;
	t *= .5f;
	Vec2f dep = -t;
	
	float olddyy = oldd.y;

	while(oldnb.y--) {
		nb.y = scale;

		if(!oldnb.y)
			nb.y = 1;

		while(nb.y--) {
			float olddxx = oldd.x;
			float depxx = dep.x;
			float dxx = d.x;
			int oldnbxx = oldnb.x;

			while(oldnbxx--) {
				nb.x = scale;
				
				if(!oldnbxx) {
					nb.x = 1;
				}
				
				while(nb.x--) {
					m_vertexs.emplace_back(depxx, dep.y);
					depxx += dxx;
				}

				olddxx += oldd.x;

				if(olddxx > (t.x * 2.f)) {
					dxx = t.x - depxx;
					dxx /= float(scale);
				}
				
			}

			dep.y += d.y;
		}
		
			olddyy += oldd.y;

			if(olddyy > (t.y * 2.f)) {
				d.y = t.y - dep.y;
				d.y /= float(scale);
			}
		
	}

	return true;
}

void CinematicGrid::FreeGrille() {
	
	m_vertexs.clear();
	m_uvs.clear();
	m_inds.clear();
	
	for(const C_INDEXED & mat : m_mats) {
		delete mat.tex;
	}
	
	m_mats.clear();
}

void CinematicGrid::AddQuadUVs(Vec2i depc, Vec2i tc, Vec2i bitmappos, Vec2i bitmapw, Texture * tex) {
	size_t matIdx = AddMaterial(tex);
	m_mats[matIdx].bitmapdep = bitmappos;
	m_mats[matIdx].bitmap = bitmapw;
	m_mats[matIdx].nbvertexs = (tc.x + 1) * (tc.y + 1);
	
	float v = 0.f;
	float du = 0.999999f / float(tc.x);
	float dv = 0.999999f / float(tc.y);
	tc.y++;
	tc.x++;
	int tcyy = tc.y;
	int depcyy = depc.y;

	while(tcyy--) {
		float u = 0.f;
		int depcxx = depc.x;
		int tcxx = tc.x;

		while(tcxx--) {
			int i0, i1, i2, i3;
			GetIndNumCube(depcxx, depcyy, &i0, &i1, &i2, &i3);
			C_UV cuv;
			cuv.indvertex = i0;
			cuv.uv.x = u;
			cuv.uv.y = v;
			m_uvs.push_back(cuv);
			depcxx++;
			u += du;
		}

		depcyy++;
		v += dv;
	}

	tc.x--;
	tc.y--;

	while(tc.y--) {
		int depcxx = depc.x;
		int tcxx = tc.x;

		while(tcxx--) {
			int i0, i1, i2, i3;
			GetIndNumCube(depcxx, depc.y, &i0, &i1, &i2, &i3);

			AddPoly(matIdx, i0, i1, i2);
			AddPoly(matIdx, i1, i2, i3);
			depcxx++;
		}

		depc.y++;
	}
}

void CinematicGrid::ReajustUV() {
	
	C_UV * uvs = m_uvs.data();
	
	for(const C_INDEXED & mat : m_mats) {
		
		Texture * tex = mat.tex;
		if(!tex) {
			return;
		}
		
		Vec2i size = tex->getStoredSize();
		// The texels of the tile: its pixels in the bitmap file divided by the downscale factor
		Vec2i texels = tex->getSize();
		
		if(size != texels) {
			Vec2f scale = Vec2f(0.999999f) * Vec2f(texels) / Vec2f(size);
			int nb2 = mat.nbvertexs;
			while(nb2--) {
				uvs->uv *= scale;
				uvs++;
			}
		} else {
			uvs += mat.nbvertexs;
		}
		
	}
	
}

void CinematicGrid::GetIndNumCube(int cx, int cy, int * i1, int * i2, int * i3, int * i4) const {
	*i1 = cy * (m_count.x + 1) + cx;
	*i2 = *i1 + 1;
	*i3 = *i1 + (m_count.x + 1);
	*i4 = *i3 + 1;
}

size_t CinematicGrid::AddMaterial(Texture * tex) {
	
	size_t matIdx = m_mats.size();
	m_mats.resize(matIdx + 1);
	
	int deb = (matIdx == 0) ? 0 : m_mats[matIdx - 1].startind + m_mats[matIdx - 1].nbind;
	
	m_mats[matIdx].tex = tex;
	m_mats[matIdx].startind = deb;
	m_mats[matIdx].nbind = 0;

	return matIdx;
}

void CinematicGrid::AddPoly(size_t matIdx, int i0, int i1, int i2) {
	
	C_IND ind;
	ind.i1 = util::to<unsigned short>(i0);
	ind.i2 = util::to<unsigned short>(i1);
	ind.i3 = util::to<unsigned short>(i2);
	m_inds.push_back(ind);
	
	m_mats[matIdx].nbind += 3;
}
