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

#include "graphics/ctr/CtrTexture.h"

#include <vector>

#include "graphics/Renderer.h"
#include "graphics/data/TextureContainer.h"
#include "graphics/image/Image.h"
#include "graphics/texture/TextureStage.h"

#include "io/log/Logger.h"

#include "platform/LoadTrace.h"
#include "platform/ctr/CtrSystem.h"

bool CtrTexture::create() {
	m_storedSize = getSize();
	return true;
}

static int ctrNextPowerOfTwo(int v) {
	int p = 8;
	while(p < v) {
		p *= 2;
	}
	return p;
}

/*!
 * While the scene textures of a level load, below this much free linear memory they (Texture::Reducible) are stored
 * at half the size, a quarter of the memory. Textures loaded before that keep their size, so a level that fits looks
 * as before. The scene textures come first in a level load; after them the room vertex buffers, the entities and the
 * player's items take linear memory too (level11: 15 MiB of scene textures, then 6 MiB of buffers and 6 MiB of entity
 * textures, linear free 2 KiB in the game): ctrBeginSceneTextures() adds what the buffers will take to
 * CTR_TEX_REDUCE_BELOW_MIN. 0 outside of the level load: a texture loaded again after an eviction keeps its size
 * (setReloadSize), as the room vertex buffers hold its half-texel offset (TextureContainer::hd). With mip levels
 * (a third more) the level runs into the threshold earlier, and the 14 MiB leave room for those of the entities: a
 * halved texture with mip levels looks better from afar than a full one that shimmers.
 */
static const size_t CTR_TEX_REDUCE_BELOW_MIN = size_t(14) << 20;
static size_t g_texReduceBelow = 0;

void ctrBeginSceneTextures(size_t vertexBufferBytes) {
	g_texReduceBelow = CTR_TEX_REDUCE_BELOW_MIN + vertexBufferBytes;
}

void ctrEndSceneTextures() {
	g_texReduceBelow = 0;
}

//! Rounds of evictions for one texture of the menus: each frees about twice its size
static const int CTR_TEX_EVICT_ROUNDS = 3;

//! Only textures of at least this size in both directions are halved
static const size_t CTR_TEX_REDUCE_MIN_SIZE = 128;

/*!
 * The image at half the size, each texel the mean of 2x2. With alpha the colours are weighted by it (no dark
 * fringes from the black of colour keys), and alpha that was only 0 or 255 stays so (cut out with the alpha test,
 * kept in the 1-bit format).
 */
static Image ctrHalveImage(const Image & src) {
	
	const size_t srcW = src.getWidth();
	const size_t width = srcW / 2;
	const size_t height = src.getHeight() / 2;
	const size_t channels = src.getNumChannels();
	const bool alpha = src.hasAlpha();
	const size_t a = channels - 1; // the alpha channel is the last one in every format with alpha
	const unsigned char * in = src.getData();
	
	bool binaryAlpha = alpha;
	if(alpha) {
		const size_t count = srcW * src.getHeight();
		for(size_t i = 0; i < count && binaryAlpha; i++) {
			unsigned char value = in[i * channels + a];
			binaryAlpha = (value == 0 || value == 255);
		}
	}
	
	Image dst;
	dst.create(width, height, src.getFormat());
	unsigned char * out = dst.getData();
	
	for(size_t y = 0; y < height; y++) {
		const unsigned char * row0 = in + (2 * y) * srcW * channels;
		const unsigned char * row1 = row0 + srcW * channels;
		for(size_t x = 0; x < width; x++, out += channels) {
			const unsigned char * p[4] = {
				row0 + 2 * x * channels, row0 + (2 * x + 1) * channels,
				row1 + 2 * x * channels, row1 + (2 * x + 1) * channels,
			};
			unsigned int alphaSum = 0;
			if(alpha) {
				for(const unsigned char * texel : p) {
					alphaSum += texel[a];
				}
			}
			for(size_t c = 0; c < channels; c++) {
				if(alpha && c == a) {
					out[c] = binaryAlpha ? (alphaSum >= 2 * 255 ? 255 : 0) : (unsigned char)((alphaSum + 2) / 4);
				} else if(alpha && alphaSum > 0) {
					unsigned int sum = 0;
					for(const unsigned char * texel : p) {
						sum += unsigned(texel[c]) * texel[a];
					}
					out[c] = (unsigned char)((sum + alphaSum / 2) / alphaSum);
				} else {
					unsigned int sum = 0;
					for(const unsigned char * texel : p) {
						sum += texel[c];
					}
					out[c] = (unsigned char)((sum + 2) / 4);
				}
			}
		}
	}
	
	return dst;
}

/*
 * The buffer of the RGBA8 expansion in upload() (also the scratch of the mip levels, made in place in it), kept from
 * one upload to the next (they all run on the main thread): a block of its own per texture taken and freed at every
 * load during play fragmented the heap (hw, castle: a 2 MiB one for the map of the level failed with 20 MiB free in
 * pieces, decisions/0005-bringup-bugs.md). Reserved at the first upload (the fonts, at startup) while the heap is still
 * in one piece, for up to 1024x512: the level maps and the title art. 1024x1024 (the menu background, a few textures)
 * take a block of their own for that upload: kept for all of them the buffer held 4 MiB of a heap that is full in
 * play (hw, level2: a save failed with 512 KiB the largest free block).
 */
static const size_t CTR_TEX_PAD_KEPT_BYTES = size_t(1024) * 512 * 4;

static std::vector<unsigned char> & ctrTexPadBuffer() {
	static std::vector<unsigned char> buffer;
	if(buffer.capacity() == 0) {
		buffer.reserve(CTR_TEX_PAD_KEPT_BYTES);
	}
	return buffer;
}

void CtrTexture::upload() {
	
	if(m_image.getWidth() == 0 || m_image.getHeight() == 0) {
		return;
	}
	
	// Art with more pixels than its screen shows (the menu background: 800x600, 2 MiB once padded to 1024x1024, for
	// the 320x240 bottom screen): 400x300, 512 KiB, so that the menu over a level that fills the linear memory finds
	// room for it without evicting scene textures
	if((m_flags & HalfSize) && !getFileName().empty() && m_image.getWidth() >= 16 && m_image.getHeight() >= 16) {
		m_image = ctrHalveImage(m_image);
		m_size = Vec2i(s32(m_image.getWidth()), s32(m_image.getHeight()));
	}
	
	// A scene texture loaded from its file (never kept or written to afterwards: Texture::restore drops the image)
	const bool reducible = (m_flags & Reducible) && !getFileName().empty();
	if(reducible && m_reloadSize != Vec2i(0)) {
		// Loaded again after an eviction: the size it had, which the UVs of the room vertex buffers were made for
		while(size_t(m_reloadSize.x) < m_image.getWidth() && size_t(m_reloadSize.y) < m_image.getHeight()
		      && m_image.getWidth() >= 2 && m_image.getHeight() >= 2) {
			m_image = ctrHalveImage(m_image);
		}
		m_size = Vec2i(s32(m_image.getWidth()), s32(m_image.getHeight()));
	} else if(reducible && m_image.getWidth() >= CTR_TEX_REDUCE_MIN_SIZE
	          && m_image.getHeight() >= CTR_TEX_REDUCE_MIN_SIZE && ctrLinearFreeBytes() < g_texReduceBelow) {
		static unsigned int reduced = 0;
		static size_t savedTexels = 0;
		const size_t before = size_t(ctrNextPowerOfTwo(int(m_image.getWidth())))
		                      * size_t(ctrNextPowerOfTwo(int(m_image.getHeight())));
		m_image = ctrHalveImage(m_image);
		// TextureContainer::LoadFile takes the size from here after create(): the UVs stay the same
		m_size = Vec2i(s32(m_image.getWidth()), s32(m_image.getHeight()));
		savedTexels += before - size_t(ctrNextPowerOfTwo(m_size.x)) * size_t(ctrNextPowerOfTwo(m_size.y));
		reduced++;
		if(reduced == 1 || reduced % 32 == 0) {
			LogInfo << "Scene texture stored at half size, linear free " << (ctrLinearFreeBytes() / 1024)
			        << " KiB: " << getFileName() << " (" << reduced << " so far, ~" << (savedTexels * 2 / 1024)
			        << " KiB saved at 16 bits per texel)";
		}
	}
	
	// The PICA200 needs power-of-two sizes of at least one 8x8 tile
	int width = ctrNextPowerOfTwo(int(m_image.getWidth()));
	int height = ctrNextPowerOfTwo(int(m_image.getHeight()));
	m_storedSize = Vec2i(width, height);
	
	// Load trace (sdmc:/arx-debug.txt): creating the GPU texture and tiling into it, without the RGBA8
	// expansion before, which has its own nested scope
	const size_t texels = size_t(width) * size_t(height);
	ARX_LOAD_TRACE_SCOPE(tileTrace, CTR_LOAD_TEX_TILE, texels);
	
	const Image::Format format = m_image.getFormat();
	// Intensity textures (the blood particles and decals) are GL_INTENSITY in GL: alpha = luminance. They are
	// drawn with blend factors that use the alpha, and opaque they paint black or bright squares.
	const bool intensity = isIntensity() && format == Image::Format_L8;
	
	// Expand to RGBA8 ourselves: m_image must keep its format (the font atlas keeps writing into it) and
	// Image::convertTo does not cover every pair. ctrTexUpload keeps of it what the GPU format holds.
	std::vector<unsigned char> largePad;
	std::vector<unsigned char> & padded = (texels * 4 <= CTR_TEX_PAD_KEPT_BYTES) ? ctrTexPadBuffer() : largePad;
	bool partialAlpha = false; // an alpha other than 0 and 255
	bool grey = true; // R = G = B in every texel
	{
		ARX_LOAD_TRACE_SCOPE(padTrace, CTR_LOAD_TEX_PAD, texels);
		padded.assign(texels * 4, 0);
		const size_t srcW = m_image.getWidth();
		const size_t srcH = m_image.getHeight();
		const size_t bpp = m_image.getNumChannels();
		const unsigned char * src = m_image.getData();
		for(size_t y = 0; y < srcH; y++) {
			unsigned char * dst = padded.data() + y * size_t(width) * 4;
			const unsigned char * p = src + y * srcW * bpp;
			for(size_t x = 0; x < srcW; x++, dst += 4, p += bpp) {
				switch(format) {
					case Image::Format_L8:       dst[0] = dst[1] = dst[2] = p[0]; dst[3] = intensity ? p[0] : 255; break;
					case Image::Format_A8:       dst[0] = dst[1] = dst[2] = 255; dst[3] = p[0]; break;
					case Image::Format_L8A8:     dst[0] = dst[1] = dst[2] = p[0]; dst[3] = p[1]; break;
					case Image::Format_R8G8B8:   dst[0] = p[0]; dst[1] = p[1]; dst[2] = p[2]; dst[3] = 255; break;
					case Image::Format_B8G8R8:   dst[0] = p[2]; dst[1] = p[1]; dst[2] = p[0]; dst[3] = 255; break;
					case Image::Format_R8G8B8A8: dst[0] = p[0]; dst[1] = p[1]; dst[2] = p[2]; dst[3] = p[3]; break;
					case Image::Format_B8G8R8A8: dst[0] = p[2]; dst[1] = p[1]; dst[2] = p[0]; dst[3] = p[3]; break;
					default: dst[0] = dst[1] = dst[2] = 255; dst[3] = 255; break; // unknown: opaque white
				}
				partialAlpha |= (dst[3] != 0 && dst[3] != 255);
				grey &= (dst[0] == dst[1] && dst[1] == dst[2]);
			}
		}
	}
	
	// 16 bits per texel, 8 where nothing is lost. Alpha that is only 0 or 255 (colour keys, cut out with the alpha
	// test) fits in one bit, which leaves 5 bits for each colour instead of 4. Grey texels take one byte: opaque ones
	// as L8 (8 bits of grey where RGB565 kept 5 or 6), with soft alpha as LA4 (the same 4 bits of grey and of alpha
	// as RGBA4). A texture that is uploaded again (the font atlas) keeps its GPU texture as long as the format stays
	// the same.
	CtrTexFormat texFormat = grey ? CTR_TEX_L8 : CTR_TEX_RGB565;
	if(format == Image::Format_A8) {
		// Alpha alone: the font atlas pages (the only A8 textures), whose draws (Font::draw) take the colour from the
		// vertices (colour op disable) and the alpha from the texture. GPU_A8 reads R = G = B = 0: a colour op that
		// uses the texture would draw black, where GL_ALPHA keeps the vertex colour.
		texFormat = CTR_TEX_A8;
	} else if(intensity) {
		texFormat = CTR_TEX_LA8;
	} else if(m_image.hasAlpha()) {
		if(partialAlpha) {
			texFormat = grey ? CTR_TEX_LA4 : CTR_TEX_RGBA4;
		} else {
			texFormat = CTR_TEX_RGBA5551;
		}
	}
	// Mip levels (down to 8x8) for the textures the engine wants them for: on the 3DS those of the level, the scene and
	// the entities (TextureContainer::LoadFile), against the shimmer of distant surfaces; +1/3 of the memory
	const int levels = hasMipmaps() ? 16 : 1;
	m_gpu = ctrTexCreateOrReuse(m_gpu, width, height, texFormat, levels);
	if(!m_gpu && !(m_flags & Reducible) && TextureContainer::LevelTexturesEvictable()) {
		// The menu over a level that fills the linear memory (level11: 357 KiB free, white menu art): the scene is not
		// drawn meanwhile, its textures make room and are loaded again when the game resumes (ArxGame::render)
		const bool oneByte = (texFormat == CTR_TEX_A8 || texFormat == CTR_TEX_L8 || texFormat == CTR_TEX_LA4);
		const size_t bytes = size_t(width) * size_t(height) * (oneByte ? 1 : 2) * (levels > 1 ? 4 : 3) / 3;
		// No memory helps a size the GPU does not take (ctrTexCreate: sides up to 1024)
		const bool supported = (width <= 1024 && height <= 1024);
		// Twice the size a round: the freed textures are scattered, a block this large needs neighbours freed too.
		// A few rounds at most, so that one texture that does not fit for another reason does not evict the level.
		for(int round = 0; supported && !m_gpu && round < CTR_TEX_EVICT_ROUNDS; round++) {
			if(!TextureContainer::EvictLevelTextures(2 * bytes)) {
				break;
			}
			m_gpu = ctrTexCreate(width, height, texFormat, levels);
		}
	}
	if(!m_gpu) {
		return;
	}
	
	if(!ctrTexUpload(m_gpu, padded.data(), width, height)) {
		// No texels (a VRAM texture whose texels the heap could not keep): drawn with the vertex colour, as with no
		// texture
		destroy();
	}

}

void CtrTexture::destroy() {
	if(m_gpu) {
		ctrTexDestroy(m_gpu);
		m_gpu = nullptr;
	}
	// As GLTexture::destroy: no texture stage may keep a texture that is gone. Otherwise the next draw that does not
	// set a texture reads this object after it is freed, and the flush marks the texture it points to as drawn by
	// writing into freed heap memory.
	if(GRenderer) {
		for(size_t i = 0; i < GRenderer->getTextureStageCount(); i++) {
			TextureStage * stage = GRenderer->GetTextureStage(i);
			if(stage && stage->getTexture() == this) {
				stage->resetTexture();
			}
		}
	}
}
