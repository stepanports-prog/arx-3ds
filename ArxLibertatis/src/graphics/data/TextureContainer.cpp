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
// Code: Cyril Meynier
//       Sébastien Scieux (JPEG & PNG)
//
// Copyright (c) 1999 ARKANE Studios SA. All rights reserved

#include "graphics/data/TextureContainer.h"

#include <stddef.h>
#include <algorithm>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "graphics/Renderer.h"
#include "graphics/texture/Texture.h"

#include "gui/Menu.h"

#include "io/resource/ResourcePath.h"
#include "io/resource/PakReader.h"
#include "io/log/Logger.h"
#include "io/fs/FilePath.h"
#include "io/fs/Filesystem.h"

#include "platform/LoadTrace.h"
#include "platform/Platform.h"

#include "scene/Object.h"

long GLOBAL_EERIETEXTUREFLAG_LOADSCENE_RELEASE = 0;

/*-----------------------------------------------------------------------------*/
// Local list of textures
//-----------------------------------------------------------------------------

static TextureContainer * g_ptcTextureList = nullptr;

TextureContainer * GetTextureList() {
	return g_ptcTextureList;
}

TextureContainer::TextureContainer(res::path strName, TCFlags flags)
	: TextureHalo(nullptr)
	, m_texName(std::move(strName))
	, m_size(0)
	, m_dwFlags(flags)
	, userflags(0)
	, m_pTexture(nullptr)
	, uv(0.f)
	, hd(0.f)
	, m_pNext(nullptr)
	, systemflags(0)
	, m_evicted(false)
{
	
	arx_assert_msg(!strName.has_ext("bmp") && !strName.has_ext("tga"),
	               "bad texture name: \"%s\"", strName.string().c_str());
	
	// Add the texture to the head of the global texture list
	if(!(flags & NoInsert)) {
		m_pNext = g_ptcTextureList;
		g_ptcTextureList = this;
	}
	
}

static size_t g_evictedTextureCount = 0;

TextureContainer::~TextureContainer() {
	
	if(m_evicted) {
		arx_assert(g_evictedTextureCount > 0);
		g_evictedTextureCount--;
	}
	
	delete m_pTexture;
	delete TextureHalo;
		
	// Remove the texture container from the global list
	if(g_ptcTextureList == this) {
		g_ptcTextureList = m_pNext;
	} else {
		for(TextureContainer * ptc = g_ptcTextureList; ptc; ptc = ptc->m_pNext) {
			if(ptc->m_pNext == this) {
				ptc->m_pNext = m_pNext;
			}
		}
	}
	
}

res::path TextureContainer::findFile(const res::path & name) {
	
	res::path tempPath = name;
	bool foundPath = g_resources->getFile(tempPath.append(".png")) != nullptr;
	foundPath = foundPath || g_resources->getFile(tempPath.set_ext("jpg"));
	foundPath = foundPath || g_resources->getFile(tempPath.set_ext("jpeg"));
	foundPath = foundPath || g_resources->getFile(tempPath.set_ext("bmp"));
	foundPath = foundPath || g_resources->getFile(tempPath.set_ext("tga"));
	
	return foundPath ? tempPath : res::path();
}

bool TextureContainer::LoadFile(const res::path & strPathname) {
	
	res::path tempPath = findFile(strPathname);
	if(tempPath.empty()) {
		LogError << strPathname << " not found";
		return false;
	}
	
	delete m_pTexture, m_pTexture = nullptr;
	m_pTexture = GRenderer->createTexture();
	if(!m_pTexture) {
		return false;
	}
	
	Texture::TextureFlags flags = 0;
	
	if(!(m_dwFlags & NoColorKey) && tempPath.ext() == ".bmp") {
		flags |= Texture::ApplyColorKey;
	}
	
	if(!(m_dwFlags & NoMipmap)) {
		#if ARX_HAVE_3DS
		// Mip levels cost a third more of the scarce linear memory: only for the level's textures (scene and
		// entities), seen from afar; the textures loaded at the start (the player, spells, particles) go without
		if(systemflags & Level)
		#endif
		flags |= Texture::HasMipmaps;
	}
	
	if(m_dwFlags & Intensity) {
		flags |= Texture::Intensity;
	}
	
	if(m_dwFlags & Reducible) {
		flags |= Texture::Reducible;
	}
	
	if(m_dwFlags & HalfSize) {
		flags |= Texture::HalfSize;
	}
	
	if(!m_pTexture->create(tempPath, flags)) {
		LogError << "Error creating texture " << tempPath;
		return false;
	}
	
	m_size = m_pTexture->getSize();
	
	Vec2f storedSize = Vec2f(m_pTexture->getStoredSize());
	uv = Vec2f(m_size) / storedSize;
	hd = Vec2f(.5f, .5f) / storedSize;
	
	return true;
}

TextureContainer * TextureContainer::Load(const res::path & name, TCFlags flags) {
	
	// Check first to see if the texture is already loaded
	TextureContainer * newTexture = Find(name);
	if(newTexture) {
		// TODO don't we need to check the texture's systemflags?
		return newTexture;
	}
	
	// Allocate and add the texture to the linked list of textures;
	newTexture = new TextureContainer(name, flags);
	if(!newTexture) {
		return nullptr;
	}
	
	newTexture->systemflags = flags;
	
	if(GLOBAL_EERIETEXTUREFLAG_LOADSCENE_RELEASE == -1) {
		newTexture->systemflags &= ~Level;
	}
	
	// Create a bitmap and load the texture file into it,
	if(!newTexture->LoadFile(name)) {
		delete newTexture;
		return nullptr;
	}
	
	MakeUserFlag(newTexture);
	
	return newTexture;
}

TextureContainer * TextureContainer::LoadUI(const res::path & strName, TCFlags flags) {
	return Load(strName, flags | TextureContainer::NoMipmap);
}

bool TextureContainer::CreateHalo() {
	
	Image srcImage;
	if(!srcImage.load(m_pTexture->getFileName())) {
		return false;
	}
	
	// Allocate and add the texture to the linked list of textures;
	res::path haloName = m_texName.string();
	haloName.append("_halo");
	TextureHalo = new TextureContainer(haloName, NoMipmap | NoColorKey);
	
	TextureHalo->m_pTexture = GRenderer->createTexture();
	
	Image im;
	
	size_t width = size_t(m_size.x) + HALO_RADIUS * 2;
	size_t height = size_t(m_size.y) + HALO_RADIUS * 2;
	im.create(width, height, srcImage.getFormat());
	
	// Center the image, offset by radius to contain the edges of the blur
	im.clear();
	im.copy(srcImage, HALO_RADIUS, HALO_RADIUS);
	
	// Convert image to grayscale, and turn it to black & white
	im.toGrayscale(Image::Format_L8);
	im.applyThreshold(0, ~0);

	// Blur the image
	im.blur(HALO_RADIUS);

	// Increase the gamma of the blur outline
	im.applyGamma(10.0f);
	
	TextureHalo->m_pTexture->create(im, 0);
	
	TextureHalo->m_size = TextureHalo->m_pTexture->getSize();
	
	Vec2i storedSize = TextureHalo->m_pTexture->getStoredSize();
	TextureHalo->uv = Vec2f(
		float(TextureHalo->m_size.x) / storedSize.x,
		float(TextureHalo->m_size.y) / storedSize.y
	);
	TextureHalo->hd = Vec2f(.5f / storedSize.x, .5f / storedSize.y);
	
	return true;
}

TextureContainer * TextureContainer::Find(const res::path & strTextureName) {
	
	ARX_LOAD_TRACE_SCOPE(trace, CTR_LOAD_TEX_FIND, 1);
	
	TextureContainer * ptcTexture = g_ptcTextureList;
	
	while(ptcTexture) {
		
		if(strTextureName == ptcTexture->m_texName) {
			return ptcTexture;
		}
		
		ptcTexture = ptcTexture->m_pNext;
	}
	
	return nullptr;
}

bool TextureContainer::LevelTexturesEvictable() {
	// The menus draw no scene; ArxGame::render restores the evicted textures before the scene is drawn again
	return ARXmenu.mode() != Mode_InGame;
}

bool TextureContainer::HasEvictedTextures() {
	return g_evictedTextureCount > 0;
}

//! GPU memory of a texture as stored: 2 bytes per texel (16-bit formats), close enough for the 8-bit ones, and a
//! third more with mip levels
static size_t storedTextureBytes(const Texture & texture) {
	const Vec2i size = texture.getStoredSize();
	const size_t bytes = (size.x > 0 ? size_t(size.x) : 0) * (size.y > 0 ? size_t(size.y) : 0) * 2;
	return texture.hasMipmaps() ? bytes * 4 / 3 : bytes;
}

bool TextureContainer::EvictLevelTextures(size_t bytes) {
	
	std::vector<TextureContainer *> candidates;
	for(TextureContainer * tc = g_ptcTextureList; tc; tc = tc->m_pNext) {
		if((tc->systemflags & Level) && (tc->m_dwFlags & Reducible) && !tc->m_evicted && tc->m_pTexture
		   && !tc->m_pTexture->getFileName().empty()) {
			candidates.push_back(tc);
		}
	}
	
	// Largest first: the fewest files to load again, and the largest holes
	std::sort(candidates.begin(), candidates.end(), [](const TextureContainer * a, const TextureContainer * b) {
		return storedTextureBytes(*a->m_pTexture) > storedTextureBytes(*b->m_pTexture);
	});
	
	size_t freed = 0;
	size_t count = 0;
	for(TextureContainer * tc : candidates) {
		if(freed >= bytes) {
			break;
		}
		freed += storedTextureBytes(*tc->m_pTexture);
		// Loaded again at this size: the room vertex buffers hold its half-texel offset (hd)
		tc->m_pTexture->setReloadSize(tc->m_size);
		tc->m_pTexture->destroy();
		tc->m_evicted = true;
		g_evictedTextureCount++;
		count++;
	}
	
	if(count > 0) {
		LogInfo << "Evicted " << count << " scene textures (~" << (freed / 1024) << " KiB) to make room for "
		        << (bytes / 1024) << " KiB";
	}
	
	return count > 0;
}

size_t TextureContainer::RestoreEvictedTextures(size_t budget) {
	
	// After a restore found no memory: wait a while before reading files again
	static unsigned int s_retryWait = 0;
	if(s_retryWait > 0) {
		s_retryWait--;
		return 0;
	}
	
	size_t done = 0;
	size_t count = 0;
	for(TextureContainer * tc = g_ptcTextureList; tc && g_evictedTextureCount > 0 && done < budget; tc = tc->m_pNext) {
		if(!tc->m_evicted) {
			continue;
		}
		const Vec2i size = tc->m_size;
		if(!tc->m_pTexture->restore() || !tc->m_pTexture->isUploaded()) {
			// Still no memory (the next frames may free some): stays evicted, tried again later
			tc->m_pTexture->destroy();
			s_retryWait = 30;
			static unsigned int s_warnings = 0;
			if(s_warnings++ < 8) {
				LogWarning << "Could not restore texture " << tc->m_pTexture->getFileName() << ", retrying later";
			}
			break;
		}
		tc->m_evicted = false;
		g_evictedTextureCount--;
		count++;
		done += storedTextureBytes(*tc->m_pTexture);
		if(tc->m_pTexture->getSize() != size) {
			// The UVs of the room vertex buffers would be off by the difference of half a texel
			LogWarning << "Texture " << tc->m_pTexture->getFileName() << " restored at " << tc->m_pTexture->getSize().x
			           << "x" << tc->m_pTexture->getSize().y << " instead of " << size.x << "x" << size.y;
		}
		tc->m_size = tc->m_pTexture->getSize();
		Vec2f storedSize = Vec2f(tc->m_pTexture->getStoredSize());
		tc->uv = Vec2f(tc->m_size) / storedSize;
		tc->hd = Vec2f(.5f, .5f) / storedSize;
	}
	
	if(count > 0) {
		LogInfo << "Restored " << count << " evicted scene textures (~" << (done / 1024) << " KiB), "
		        << g_evictedTextureCount << " left";
	}
	
	return count;
}

void TextureContainer::ReleaseBatches() {
	size_t bytes = 0;
	for(TextureContainer * tc = g_ptcTextureList; tc; tc = tc->m_pNext) {
		bytes += tc->m_roomBatches.capacity() * sizeof(SMY_ARXMAT);
		decltype(tc->m_roomBatches)().swap(tc->m_roomBatches);
		for(auto & batch : tc->m_modelBatch) {
			bytes += batch.capacity() * sizeof(TexturedVertex);
			std::vector<TexturedVertex>().swap(batch);
		}
	}
	LogInfo << "Level memory cleanup: texture geometry batches " << bytes << " bytes";
}

void TextureContainer::DeleteAll(TCFlags flag) {
	
	TextureContainer * pCurrentTexture = g_ptcTextureList;
	TextureContainer * pNextTexture = nullptr;
	
	while(pCurrentTexture) {
		pNextTexture = pCurrentTexture->m_pNext;
		if(pCurrentTexture->systemflags & flag) {
			delete pCurrentTexture;
		}
		pCurrentTexture = pNextTexture;
	}
	
}
