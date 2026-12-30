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

#ifndef ARX_GRAPHICS_CTR_CTRRENDERER_H
#define ARX_GRAPHICS_CTR_CTRRENDERER_H

#include "graphics/Renderer.h"
#include "math/Rectangle.h"
#include "platform/ctr/CtrSystem.h"

/*!
 * Renderer for the Nintendo 3DS (citro3d / PICA200).
 *
 * The engine's vertex buffers live in linear memory and the GPU reads them in
 * place (CtrVertexBuffer.h); the shaders map them to each screen.
 */
class CtrRenderer final : public Renderer {

public:

	CtrRenderer();
	~CtrRenderer() override;

	void initialize() override;
	void beforeResize(bool wasOrIsFullscreen) override;
	void afterResize() override;

	void SetViewMatrix(const glm::mat4x4 & matView) override;
	void SetProjectionMatrix(const glm::mat4x4 & matProj) override;

	void ReleaseAllTextures() override;
	void RestoreAllTextures() override;
	void reloadColorKeyTextures() override;

	[[nodiscard]] Texture * createTexture() override;

	void SetViewport(const Rect & viewport) override;
	void setLogical2DSize(Vec2i size) override;
	void SetScissor(const Rect & rect) override;

	void Clear(BufferFlags bufferFlags, Color clearColor = Color(), float clearDepth = 1.f,
	           size_t nrects = 0, Rect * rect = 0) override;

	void SetFogColor(Color color) override;
	void SetFogParams(float fogStart, float fogEnd) override;

	void SetAntialiasing(bool enable) override;
	void SetFillMode(FillMode mode) override;

	[[nodiscard]] float getMaxSupportedAnisotropy() const override;
	void setMaxAnisotropy(float value) override;

	[[nodiscard]] AlphaCutoutAntialising getMaxSupportedAlphaCutoutAntialiasing() const override;

	[[nodiscard]] std::unique_ptr<VertexBuffer<TexturedVertex>> createVertexBufferTL(size_t capacity,
	                                                                                 BufferUsage usage) override;
	[[nodiscard]] std::unique_ptr<VertexBuffer<SMY_VERTEX>> createVertexBuffer(size_t capacity,
	                                                                           BufferUsage usage) override;
	[[nodiscard]] std::unique_ptr<VertexBuffer<SMY_VERTEX3>> createVertexBuffer3(size_t capacity,
	                                                                             BufferUsage usage) override;

	void drawIndexed(Primitive primitive, const TexturedVertex * vertices, size_t nvertices,
	                 unsigned short * indices, size_t nindices) override;

	bool getSnapshot(Image & image) override;
	bool getSnapshot(Image & image, size_t width, size_t height) override;
	
	/*!
	 * Draw TexturedVertex data in linear memory (window pixels times w, or logical UI units when set), read in place:
	 * count vertices from first, or the indices (relative to vertices, may be null). textured.v.pica maps them into
	 * the clip space of each screen the viewport covers. Returns the frame tag of the draw, 0 if none was queued.
	 */
	unsigned int submitTextured(Primitive primitive, const void * vertices, size_t first, size_t count,
	                            const unsigned short * indices, size_t nindices);
	
	//! Draw world geometry (object space, SMY_VERTEX or SMY_VERTEX3 in linear memory, read in place): transformed on
	//! the GPU with the view and projection matrices. Arguments and result as submitTextured.
	unsigned int submitWorld(CtrVertexFormat format, Primitive primitive, const void * vertices, size_t first,
	                         size_t count, const unsigned short * indices, size_t nindices);

private:

	//! submitTextured without the submit timer
	unsigned int drawTextured(Primitive primitive, const void * vertices, size_t first, size_t count,
	                          const unsigned short * indices, size_t nindices);
	
	//! World matrix of the screen: tilt * screen mapping * projection * view, row-major, without the depth offset
	const float * worldMatrix(int screen);
	
	//! A depth-only clear of one screen not drawn yet (see Clear): the rectangle in that screen's clip space, the depth
	struct DepthClear {
		int screen;
		float left;
		float top;
		float right;
		float bottom;
		float z;
	};
	
	//! Depth-only clear of a rectangle in window pixels (x 0..400 the top screen, 400..720 the bottom one) on each
	//! screen it covers: queued, drawn by drawDepthClears
	void queueDepthClear(const Rect & rect, float z);
	//! Draw the queued depth clears of a screen (-1: all), oldest first, before a draw on it that tests or writes depth
	void drawDepthClears(int screen);
	//! Forget the queued depth clears of a frame that has ended
	void dropEndedDepthClears();

	glm::mat4x4 m_viewMatrix;
	glm::mat4x4 m_projectionMatrix;
	Rect m_viewport;
	Rect m_scissor;
	Vec2i m_logical2DSize;
	Color m_fogColor;
	float m_fogStart;
	float m_fogEnd;
	bool m_antialiasing;
	FillMode m_fillMode;
	//! worldMatrix cache: valid for m_worldMatrixScreen until the view, the projection or the viewport change
	float m_worldMatrix[16];
	int m_worldMatrixScreen;
	bool m_worldMatrixValid;
	//! Depth-only clears not drawn yet, in the order of the engine's Clear calls, all of the frame of m_depthClearTag
	static constexpr size_t MaxDepthClears = 8;
	DepthClear m_depthClears[MaxDepthClears];
	size_t m_depthClearCount;
	unsigned int m_depthClearTag;

};

#endif // ARX_GRAPHICS_CTR_CTRRENDERER_H
