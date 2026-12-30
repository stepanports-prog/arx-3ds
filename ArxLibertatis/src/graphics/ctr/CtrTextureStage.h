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

#ifndef ARX_GRAPHICS_CTR_CTRTEXTURESTAGE_H
#define ARX_GRAPHICS_CTR_CTRTEXTURESTAGE_H

#include "graphics/texture/TextureStage.h"

/*!
 * Texture unit for the 3DS renderer. Keeps the bound texture and the blend state;
 * the PICA200 texture environment is set up when the drawing path is implemented.
 */
class CtrTextureStage final : public TextureStage {
	
public:
	
	explicit CtrTextureStage(unsigned int stage);
	
	Texture * getTexture() const override;
	void setTexture(Texture * pTexture) override;
	void resetTexture() override;
	
	void setColorOp(TextureOp textureOp) override;
	void setAlphaOp(TextureOp textureOp) override;
	TextureOp getColorOp() const { return m_colorOp; }
	TextureOp getAlphaOp() const { return m_alphaOp; }
	
	void setMipMapLODBias(float bias) override;
	
private:
	
	Texture * m_texture;
	TextureOp m_colorOp;
	TextureOp m_alphaOp;
	float m_mipMapLODBias;
	
};

#endif // ARX_GRAPHICS_CTR_CTRTEXTURESTAGE_H
