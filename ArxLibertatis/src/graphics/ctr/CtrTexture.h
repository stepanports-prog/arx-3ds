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

#ifndef ARX_GRAPHICS_CTR_CTRTEXTURE_H
#define ARX_GRAPHICS_CTR_CTRTEXTURE_H

#include "graphics/texture/Texture.h"

/*!
 * Texture for the 3DS renderer.
 * The image is converted to RGBA8 and uploaded to the PICA200 tiled layout on upload(), in the smallest format that
 * keeps it: A8 for the font atlas (alpha only, drawn with the vertex colour), L8 for opaque gray images, LA4 for gray
 * images with soft alpha (8 bits per texel); LA8 for intensity textures, RGBA5551 for alpha that is only 0 or 255,
 * RGBA4 for other alpha, RGB565 without (16 bits per texel).
 */
class CtrTexture final : public Texture {

public:

	CtrTexture() : m_gpu(nullptr) { }
	~CtrTexture() override { destroy(); }

	void upload() override;
	void destroy() override;
	
	bool isUploaded() const override { return m_gpu != nullptr; }

	//! The citro3d texture, or nullptr before upload()
	void * gpuHandle() const { return m_gpu; }

protected:

	bool create() override;

private:

	void * m_gpu;

};

/*!
 * Around the loading of the scene textures of a level: while it lasts, scene textures (Texture::Reducible) are stored
 * at half the size once the linear memory left is below 14 MiB plus vertexBufferBytes, what the room vertex buffers
 * created after the textures will take. Outside of it no texture is stored smaller by itself.
 */
void ctrBeginSceneTextures(size_t vertexBufferBytes);
void ctrEndSceneTextures();

#endif // ARX_GRAPHICS_CTR_CTRTEXTURE_H
