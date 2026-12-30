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

#include "graphics/ctr/CtrTextureStage.h"

CtrTextureStage::CtrTextureStage(unsigned int stage)
	: TextureStage(stage)
	, m_texture(nullptr)
	, m_colorOp(OpModulate)
	// The GL renderer's defaults for stage 0: the alpha comes from the texture alone (GLTextureStage)
	, m_alphaOp(OpSelectArg1)
	, m_mipMapLODBias(0.f)
{ }

Texture * CtrTextureStage::getTexture() const {
	return m_texture;
}

void CtrTextureStage::setTexture(Texture * pTexture) {
	m_texture = pTexture;
}

void CtrTextureStage::resetTexture() {
	m_texture = nullptr;
}

void CtrTextureStage::setColorOp(TextureOp textureOp) {
	m_colorOp = textureOp;
}

void CtrTextureStage::setAlphaOp(TextureOp textureOp) {
	m_alphaOp = textureOp;
}

void CtrTextureStage::setMipMapLODBias(float bias) {
	m_mipMapLODBias = bias;
}
