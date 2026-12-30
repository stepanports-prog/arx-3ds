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

// Self-check switch of the unity build (0 by default, -DARX_CPU_SELFCHECK=1 turns it on everywhere): the
// double-buffered vertex buffers report their checks (CtrVertexBuffer.h)
#ifndef ARX_CPU_SELFCHECK
#define ARX_CPU_SELFCHECK 0
#endif

#include "graphics/ctr/CtrRenderer.h"

#include "graphics/ctr/CtrTexture.h"
#include "graphics/ctr/CtrTextureStage.h"
#include "graphics/ctr/CtrVertexBuffer.h"

#include <algorithm>

#include <cmath>
#if ARX_CPU_SELFCHECK
#include <chrono>
#include <string>
#endif

#include "core/Core.h"
#include "core/Config.h"
#include "platform/ctr/CtrSystem.h"
#include "platform/profiler/Profiler.h"

CtrRenderer::CtrRenderer()
	: m_viewMatrix(1.f)
	, m_projectionMatrix(1.f)
	, m_viewport(0, 0, 720, 240)
	, m_scissor()
	, m_logical2DSize(0, 0)
	, m_fogColor()
	, m_fogStart(0.f)
	, m_fogEnd(1.f)
	, m_antialiasing(false)
	, m_fillMode(FillSolid)
	, m_worldMatrix()
	, m_worldMatrixScreen(0)
	, m_worldMatrixValid(false)
	, m_depthClears()
	, m_depthClearCount(0)
	, m_depthClearTag(0)
{
	m_TextureStages.resize(3);
	for(size_t i = 0; i < m_TextureStages.size(); ++i) {
		m_TextureStages[i] = std::make_unique<CtrTextureStage>(unsigned(i));
	}
}

CtrRenderer::~CtrRenderer() {
	// Tell the listeners (ArxGame::onRendererShutdown releases the textures and vertex buffers through
	// GRenderer) while this object is still a CtrRenderer: the base destructor would do it too, but only
	// after the derived part is gone, and the virtual calls then jump to nowhere (prefetch abort at PC 0
	// when closing the game from the HOME menu). Same order as OpenGLRenderer::shutdown().
	if(isInitialized()) {
		onRendererShutdown();
		m_TextureStages.clear();
	}
}

void CtrRenderer::initialize() { }

void CtrRenderer::beforeResize(bool wasOrIsFullscreen) {
	(void)wasOrIsFullscreen;
}

void CtrRenderer::afterResize() {
	if(!m_initialized) {
		m_initialized = true;
		onRendererInit();
	}
}

void CtrRenderer::SetViewMatrix(const glm::mat4x4 & matView) {
	if(matView != m_viewMatrix) {
		m_viewMatrix = matView;
		m_worldMatrixValid = false;
	}
}

void CtrRenderer::SetProjectionMatrix(const glm::mat4x4 & matProj) {
	if(matProj != m_projectionMatrix) {
		m_projectionMatrix = matProj;
		m_worldMatrixValid = false;
	}
}

void CtrRenderer::ReleaseAllTextures() { }

void CtrRenderer::RestoreAllTextures() { }

void CtrRenderer::reloadColorKeyTextures() { }

Texture * CtrRenderer::createTexture() {
	return new CtrTexture;
}

void CtrRenderer::SetViewport(const Rect & viewport) {
	if(!(viewport == m_viewport)) {
		m_viewport = viewport;
		m_worldMatrixValid = false;
	}
}

void CtrRenderer::setLogical2DSize(Vec2i size) {
	m_logical2DSize = size;
}

void CtrRenderer::SetScissor(const Rect & rect) {
	m_scissor = rect;
}

/*
 * Depth-only clears (Clear with DepthBuffer alone) are quads in draw order (ctrGpuClearDepth). They are queued and
 * drawn right before the next draw on their screen that tests or writes depth, oldest first; those still queued when
 * their frame ends are dropped. The picture is the same: the quad writes depth only (no colour, no stencil), and the
 * depth buffer is only seen by draws that test or write it (fog uses the fragment's own depth, the screens show the
 * colour buffer, and every frame starts with a fill of colour and depth), so moving the quad past draws that do
 * neither changes nothing they draw, and the right eye replays the batches in the same order. A clear with
 * ColorBuffer leaves them queued: it is a GX fill, which runs before all of this frame's draws, while the quads apply
 * where they were issued among them. The gameplay clear after the HUD (ArxGame.cpp), followed by 2D only, is then
 * never drawn: two quads and their render target switches, and the replay for the right eye.
 */
void CtrRenderer::queueDepthClear(const Rect & rect, float z) {
	if(!rect.isValid()) {
		return;
	}
	for(int screen = 0; screen < 2; screen++) {
		const s32 sOx = (screen == 0) ? 0 : 400;
		const s32 sw = (screen == 0) ? 400 : 320;
		const s32 sh = 240;
		const Rect area = rect & Rect(sOx, 0, sOx + sw, sh);
		if(!area.isValid()) {
			continue;
		}
		const DepthClear clear = {
			screen,
			float(area.left - sOx) * 2.f / float(sw) - 1.f, 1.f - float(area.top) * 2.f / float(sh),
			float(area.right - sOx) * 2.f / float(sw) - 1.f, 1.f - float(area.bottom) * 2.f / float(sh), z
		};
		const unsigned int tag = ctrGpuFrameTag();
		if(tag == 0) {
			// Outside a frame: drawn at once, as the first draw it starts the frame
			ctrGpuClearDepth(clear.screen, clear.left, clear.top, clear.right, clear.bottom, clear.z);
			continue;
		}
		if(m_depthClearCount == MaxDepthClears) {
			drawDepthClears(-1);
		}
		m_depthClears[m_depthClearCount++] = clear;
		m_depthClearTag = tag;
	}
}

void CtrRenderer::drawDepthClears(int screen) {
	dropEndedDepthClears();
	size_t kept = 0;
	unsigned int drawn = 0;
	for(size_t i = 0; i < m_depthClearCount; i++) {
		const DepthClear clear = m_depthClears[i];
		if(screen < 0 || clear.screen == screen) {
			ctrGpuClearDepth(clear.screen, clear.left, clear.top, clear.right, clear.bottom, clear.z);
			drawn++;
		} else {
			m_depthClears[kept++] = clear;
		}
	}
	m_depthClearCount = kept;
	if(drawn > 0) {
		ctrProfileCount("depth clears drawn", drawn);
	}
}

void CtrRenderer::dropEndedDepthClears() {
	if(m_depthClearCount > 0 && m_depthClearTag != ctrGpuFrameTag()) {
		ctrProfileCount("depth clears dropped", unsigned(m_depthClearCount));
		m_depthClearCount = 0;
	}
}

void CtrRenderer::Clear(BufferFlags bufferFlags, Color clearColor, float clearDepth, size_t nrects, Rect * rect) {
	ARX_PROFILE(CtrRenderer::Clear);
	
	dropEndedDepthClears();
	
	if(bufferFlags & ColorBuffer) {
		// Whole screens, colour and depth, whatever the rectangles: a GX fill, which runs before this frame's draws
		// citro3d clear colours are 0xRRGGBBAA
		u32 color = (u32(clearColor.r) << 24) | (u32(clearColor.g) << 16) | (u32(clearColor.b) << 8) | 0xFFu;
		ctrClearScreen(0, color);
		ctrClearScreen(1, color);
	} else if(bufferFlags & DepthBuffer) {
		// Depth only, mid-frame (after the HUD, before the book's character): quads in draw order, the given
		// rectangles or the whole window like glClear (decisions/0004-citro3d-renderer.md), drawn lazily
		// (queueDepthClear)
		const float z = glm::clamp(clearDepth, 0.f, 1.f) - 1.f; // depth 0..1 to citro3d's near -1 .. far 0
		if(nrects == 0) {
			queueDepthClear(Rect(0, 0, 720, 240), z);
		}
		for(size_t i = 0; i < nrects; i++) {
			queueDepthClear(rect[i], z);
		}
	}
}

void CtrRenderer::SetFogColor(Color color) {
	m_fogColor = color;
}

void CtrRenderer::SetFogParams(float fogStart, float fogEnd) {
	m_fogStart = fogStart;
	m_fogEnd = fogEnd;
}

void CtrRenderer::SetAntialiasing(bool enable) {
	m_antialiasing = enable;
}

void CtrRenderer::SetFillMode(FillMode mode) {
	m_fillMode = mode;
}

float CtrRenderer::getMaxSupportedAnisotropy() const {
	return 1.f;
}

void CtrRenderer::setMaxAnisotropy(float value) {
	(void)value;
}

Renderer::AlphaCutoutAntialising CtrRenderer::getMaxSupportedAlphaCutoutAntialiasing() const {
	return NoAlphaCutoutAA;
}

std::unique_ptr<VertexBuffer<TexturedVertex>> CtrRenderer::createVertexBufferTL(size_t capacity,
                                                                                BufferUsage usage) {
	return std::make_unique<CtrVertexBuffer<TexturedVertex>>(capacity, usage);
}

std::unique_ptr<VertexBuffer<SMY_VERTEX>> CtrRenderer::createVertexBuffer(size_t capacity, BufferUsage usage) {
	return std::make_unique<CtrVertexBuffer<SMY_VERTEX>>(capacity, usage);
}

std::unique_ptr<VertexBuffer<SMY_VERTEX3>> CtrRenderer::createVertexBuffer3(size_t capacity, BufferUsage usage) {
	return std::make_unique<CtrVertexBuffer<SMY_VERTEX3>>(capacity, usage);
}

// Stereo 3D of the top screen (decisions/0010-stereo-3d.md): change of the top screen's clip x per world unit
// of sideways camera offset, for the projection and the viewport the engine draws with. The world (matrix on
// the GPU) and the vertices the engine projects itself (p = pixels * w) use the same value, so they get the
// same parallax at the same depth.
static float ctrStereoScale(const glm::mat4x4 & projection, const Rect & viewport) {
	return std::abs(projection[0][0]) * float(viewport.width()) / 400.f;
}

//! The texture stage's wrap mode as a CtrTexWrap (the GL renderer: GL_REPEAT, GL_MIRRORED_REPEAT, GL_CLAMP_TO_EDGE)
static int ctrWrap(TextureStage::WrapMode mode) {
	switch(mode) {
		case TextureStage::WrapRepeat: return CTR_WRAP_REPEAT;
		case TextureStage::WrapMirror: return CTR_WRAP_MIRROR;
		case TextureStage::WrapClamp: return CTR_WRAP_CLAMP;
	}
	return CTR_WRAP_REPEAT;
}

// Texture addressing and combiner of a draw, from texture stage 0 (decisions/0004-citro3d-renderer.md). As in the
// GL renderer (GLTexture::apply), a texture that is not a power of two, padded here with transparent black up to
// one, is always clamped: repeating it would blend in the padding at its edges. A draw without a texture keeps the
// defaults, so that fields it does not use do not split batches.
static void ctrTextureState(const TextureStage * stage0, CtrDrawState & state) {
	state.wrap = CTR_WRAP_REPEAT;
	state.colorOp = int(TextureStage::OpModulate);
	state.alphaOp = int(TextureStage::OpSelectArg1);
	const CtrTextureStage * stage = static_cast<const CtrTextureStage *>(stage0);
	const Texture * texture = stage->getTexture();
	if(!texture) {
		return;
	}
	state.wrap = (texture->getSize() != texture->getStoredSize()) ? CTR_WRAP_CLAMP : ctrWrap(stage->getWrapMode());
	state.colorOp = int(stage->getColorOp());
	state.alphaOp = int(stage->getAlphaOp());
}

// Hardware fog of a batch (decisions/0014-w-buffer-fog.md): the engine's linear fog between fogStart and fogEnd
// (view depth, world units) in the units of the stored depth d = Q*n - (Q - 1) * z_view of the W-buffer, Q and
// Q*n from the D3D-style projection (createProjectionMatrix in Camera.cpp): 1 at the near plane, 0 at the far
// one. The vertices the engine projects itself (w = z_view) and the world (matrix on the GPU) share the projection,
// so they get the same fog at the same depth. No fog with an orthographic projection (w = 1: the GL renderer's fog
// coordinate is then below fogStart too) or with an empty range.
static void ctrFogState(const glm::mat4x4 & projection, float fogStart, float fogEnd, Color color, CtrDrawState & state) {
	const float slope = projection[2][2] - 1.f;
	const float nearDepth = -projection[3][2];
	if(!(slope > 0.f) || !(fogEnd > fogStart)) { // also NaN: no fog rather than a LUT rebuilt for every batch
		return;
	}
	state.fog = 1;
	state.fogStart = nearDepth - slope * fogStart;
	state.fogEnd = nearDepth - slope * fogEnd;
	state.fogColor = (unsigned(color.r) << 16) | (unsigned(color.g) << 8) | unsigned(color.b);
}

// Darken the scene's midtones, retaining black and white. The UI and bottom-screen book model stay readable.
static void ctrDarknessState(int screen, CtrDrawState & state) {
	if(screen != 0 || !state.depthTest) {
		return;
	}
	state.darkness = (glm::clamp(config.video.darkness, 0, 10) * 255 + 5) / 10;
	if(state.fog && state.darkness) {
		unsigned int color = 0;
		for(unsigned int shift = 0; shift <= 16; shift += 8) {
			const unsigned int c = (state.fogColor >> shift) & 255u;
			const unsigned int corrected = (c * (255u - state.darkness) + c * c * state.darkness / 255u + 127u) / 255u;
			color |= corrected << shift;
		}
		state.fogColor = color;
	}
}

// What a draw may cover of a screen (0 = top, 1 = bottom), in that screen's pixels: GL clips every draw to its
// viewport, and to the scissor when one is set. The clip space mapping alone only stops at the screen edges, so the
// scene of the top screen (viewport x 40..360) spilled into the side bars, with holes where the engine had culled
// what lies outside the view (decisions/0004-citro3d-renderer.md). False if the draw cannot show on that screen.
static bool ctrScreenClip(const Rect & viewport, const Rect & scissor, int screen, CtrDrawState & state) {
	const s32 sOx = (screen == 0) ? 0 : 400;
	const s32 sw = (screen == 0) ? 400 : 320;
	if(!viewport.isValid()) {
		return false;
	}
	Rect clip = viewport & Rect(sOx, 0, sOx + sw, 240);
	if(scissor.isValid() && clip.isValid()) {
		clip = clip & scissor;
	}
	if(!clip.isValid()) {
		return false;
	}
	state.clipLeft = clip.left - sOx;
	state.clipTop = clip.top;
	state.clipRight = clip.right - sOx;
	state.clipBottom = clip.bottom;
	return true;
}

static int ctrBlend(BlendingFactor f) {
	switch(f) {
		case BlendZero: return CTR_BLEND_ZERO;
		case BlendOne: return CTR_BLEND_ONE;
		case BlendSrcColor: return CTR_BLEND_SRC_COLOR;
		case BlendSrcAlpha: return CTR_BLEND_SRC_ALPHA;
		case BlendInvSrcColor: return CTR_BLEND_ONE_MINUS_SRC_COLOR;
		case BlendInvSrcAlpha: return CTR_BLEND_ONE_MINUS_SRC_ALPHA;
		case BlendSrcAlphaSaturate: return CTR_BLEND_SRC_ALPHA_SATURATE;
		case BlendDstColor: return CTR_BLEND_DST_COLOR;
		case BlendDstAlpha: return CTR_BLEND_DST_ALPHA;
		case BlendInvDstColor: return CTR_BLEND_ONE_MINUS_DST_COLOR;
		case BlendInvDstAlpha: return CTR_BLEND_ONE_MINUS_DST_ALPHA;
	}
	return CTR_BLEND_ONE;
}

// Depth offset of the render state (RenderState::depthOffset, glPolygonOffset(-n, -n) in GL), for layers drawn on
// top of coplanar or nearly coplanar geometry: blob shadows (1), decals (8), transparent room polygons (2, 8). The
// PICA200 has no polygon offset, so the vertices move towards the camera by n * 2^-16 of the stored depth (W-buffer:
// linear in the view depth, 1 = near, 0 = far), a constant shift of about n * 0.1 world units at the level's far
// plane of 6400; 2^-16 is the mantissa resolution of the float24 the vertex shader computes z_clip in
// (decisions/0014-w-buffer-fog.md). Returns the offset in units of the stored depth, 0 for n = 0.
static float ctrDepthOffset(const RenderState & state) {
	return float(state.getDepthOffset()) * (1.f / 65536.f);
}

namespace {

// CPU time of one submit, early returns included, for the "render cpu" part of the frame summary line
// (sdmc:/arx-debug.txt) and as a scope of the frame profile: the same two system ticks for both
class CtrSubmitTimer {
	
public:
	
	explicit CtrSubmitTimer(const char * tag) : m_tag(tag), m_profiled(false), m_start(ctrSubmitBegin(&m_profiled)) { }
	~CtrSubmitTimer() { ctrSubmitEnd(m_tag, m_start, m_profiled); }
	CtrSubmitTimer(const CtrSubmitTimer &) = delete;
	CtrSubmitTimer & operator=(const CtrSubmitTimer &) = delete;
	
private:
	
	const char * m_tag;
	bool m_profiled;
	unsigned long long m_start;
	
};

} // anonymous namespace

// The primitives the GPU draws; lines are not drawn yet
static bool ctrPrimitive(Renderer::Primitive primitive, int & out) {
	switch(primitive) {
		case Renderer::TriangleList: out = CTR_PRIM_TRIANGLES; return true;
		case Renderer::TriangleStrip: out = CTR_PRIM_STRIP; return true;
		case Renderer::TriangleFan: out = CTR_PRIM_FAN; return true;
		default: return false;
	}
}

void CtrRenderer::drawIndexed(Primitive primitive, const TexturedVertex * vertices, size_t nvertices,
                              unsigned short * indices, size_t nindices) {
	CtrSubmitTimer timer("submitTextured");
	if(!vertices || nvertices == 0 || !indices || nindices == 0) {
		return;
	}
	// Vertices in the engine's memory, the GPU cannot read them there: the cinematics' grid, which every draw indexes
	// a small part of. The vertices the indices use, in their order, go into this frame's pool and are drawn as
	// arrays: the same primitives as the indexed draw.
	TexturedVertex * copy = static_cast<TexturedVertex *>(ctrGpuPoolAlloc(unsigned(nindices * sizeof(TexturedVertex))));
	if(!copy) {
		return;
	}
	for(size_t i = 0; i < nindices; i++) {
		if(indices[i] >= nvertices) {
			return;
		}
		copy[i] = vertices[indices[i]];
	}
	drawTextured(primitive, copy, 0, nindices, nullptr, 0);
}

unsigned int CtrRenderer::submitTextured(Primitive primitive, const void * vertices, size_t first, size_t count,
                                         const unsigned short * indices, size_t nindices) {
	CtrSubmitTimer timer("submitTextured");
	return drawTextured(primitive, vertices, first, count, indices, nindices);
}

unsigned int CtrRenderer::drawTextured(Primitive primitive, const void * vertices, size_t first, size_t count,
                                       const unsigned short * indices, size_t nindices) {
	
	int ctrPrim = 0;
	if(!ctrPrimitive(primitive, ctrPrim) || !vertices || count == 0 || (indices && nindices == 0)) {
		return 0;
	}
	
	const CtrTexture * texture = static_cast<const CtrTexture *>(GetTexture(0));
	
	CtrDraw draw = { };
	draw.format = CTR_VTX_TL28;
	draw.primitive = ctrPrim;
	draw.vertices = vertices;
	draw.first = int(first);
	draw.count = int(count);
	draw.indices = indices;
	draw.nindices = int(nindices);
	draw.tex = texture ? texture->gpuHandle() : nullptr;
	
	// Vertices are homogeneous (x, y, z, w): screen pixels times w for 3D, w = 1 for the UI.
	// 2D draws may be in logical UI units, mapped into the current viewport (window pixels).
	float sx = 1.f;
	float sy = 1.f;
	if(m_logical2DSize.x > 0 && m_logical2DSize.y > 0) {
		sx = float(m_viewport.width()) / float(m_logical2DSize.x);
		sy = float(m_viewport.height()) / float(m_logical2DSize.y);
	}
	const float ox = float(m_viewport.left);
	const float oy = float(m_viewport.top);
	// Depth 0..1 (times w) to citro3d's near -w .. far 0, moved closer by the depth offset. The W-buffer stores -z,
	// so z = p.z - w (d = w - p.z, 1 at the near plane) would carry the float32 cancellation of p.z ~ w into the
	// stored depth: the engine projects from world coordinates of ~1e4, the difference is off by ~1e-3, several
	// world units at any distance (decisions/0014-w-buffer-fog.md). For the vertices of a perspective projection
	// (w != 1, the flat 2D criterion of textured.v.pica) the shader rebuilds z from w alone, z = (Q - 1) * w - Q * n,
	// because p.z = Q * w - Q * n for the engine's D3D-style projection; the sprites with a fake w = 1 / (1 - Zpos)
	// land at the near plane either way. Flat 2D (w = 1) keeps its own z: d = 1 - z.
	const float depthOffset = ctrDepthOffset(getRenderState());
	const float depthSlope = m_projectionMatrix[2][2] - 1.f; // Q - 1
	const float depthNear = -m_projectionMatrix[3][2];      // Q * n
	if(depthSlope > 0.f) {
		draw.uniforms[4] = depthSlope;
		draw.uniforms[5] = depthNear + depthOffset;
		draw.uniforms[7] = 1.f;
	}
	draw.uniforms[6] = depthOffset;
	
	CtrDrawState state = { };
	state.depthTest = getRenderState().getDepthTest() ? 1 : 0;
	state.depthWrite = getRenderState().getDepthWrite() ? 1 : 0;
	state.blendSrc = ctrBlend(getRenderState().getBlendSrc());
	state.blendDst = ctrBlend(getRenderState().getBlendDst());
	state.alphaTest = getRenderState().getAlphaCutout() ? 1 : 0;
	ctrTextureState(GetTextureStage(0), state);
	if(getRenderState().getFog()) {
		ctrFogState(m_projectionMatrix, m_fogStart, m_fogEnd, m_fogColor, state);
	}
	
	// Window x 0..400 is the top screen, 400..720 the bottom one. The UI viewport is entirely on the bottom screen,
	// the scene viewport on the top one; a draw whose viewport spans both goes to each, mapped into that screen's
	// clip space: the GPU clips what lies outside the screen, the scissor (ctrScreenClip) the rest of the viewport.
	const bool onlyBottom = m_viewport.left >= 400;
	const bool onlyTop = m_viewport.right <= 400;
	
	unsigned int tag = 0;
	for(int screen = 0; screen < 2; screen++) {
		if((onlyBottom && screen == 0) || (onlyTop && screen == 1)
		   || !ctrScreenClip(m_viewport, m_scissor, screen, state)) {
			continue;
		}
		// Screen rectangle in window pixels and the homogeneous mapping into its clip space:
		// X = x * ax + w * bx, Y = y * ay + w * by
		const float sOx = (screen == 0) ? 0.f : 400.f;
		const float sw = (screen == 0) ? 400.f : 320.f;
		const float sh = 240.f;
		draw.uniforms[0] = sx * 2.f / sw;
		draw.uniforms[1] = (ox - sOx) * 2.f / sw - 1.f;
		draw.uniforms[2] = -sy * 2.f / sh;
		draw.uniforms[3] = 1.f - oy * 2.f / sh;
		draw.screen = screen;
		// Only the top screen is stereo; flat 2D (w = 1) is kept at the screen plane by the shader
		state.stereoScale = (screen == 0) ? ctrStereoScale(m_projectionMatrix, m_viewport) : 0.f;
		if(m_depthClearCount > 0 && (state.depthTest || state.depthWrite)) {
			drawDepthClears(screen);
		}
		CtrDrawState screenState = state;
		ctrDarknessState(screen, screenState);
		ctrGpuSetDrawState(&screenState);
		tag = std::max(tag, ctrGpuDraw(&draw));
	}
	
	return tag;
}

const float * CtrRenderer::worldMatrix(int screen) {
	
	if(m_worldMatrixValid && m_worldMatrixScreen == screen) {
		return m_worldMatrix;
	}
	
	const float sOx = (screen == 0) ? 0.f : 400.f;
	const float sw = (screen == 0) ? 400.f : 320.f;
	const float sh = 240.f;
	const float vw = float(m_viewport.width());
	const float vh = float(m_viewport.height());
	const float ox = float(m_viewport.left);
	const float oy = float(m_viewport.top);
	
	// GL clip space -> this screen's clip space: the viewport rectangle inside the screen, and the engine's
	// D3D-style depth (z/w in 0..1) to citro3d's near -1 .. far 0; the W-buffer stores -z_clip, linear in the
	// view depth. glm is column-major: m[col][row].
	glm::mat4 screenMap(1.f);
	screenMap[0][0] = vw / sw;
	screenMap[3][0] = ((ox - sOx) * 2.f + vw) / sw - 1.f;
	screenMap[1][1] = vh / sh;
	screenMap[3][1] = 1.f - (oy * 2.f + vh) / sh;
	screenMap[2][2] = 1.f;
	screenMap[3][2] = -1.f;
	// The 3DS render targets are rotated: x' = y, y' = -x (as Mtx_OrthoTilt)
	glm::mat4 tilt(0.f);
	tilt[1][0] = 1.f;
	tilt[0][1] = -1.f;
	tilt[2][2] = 1.f;
	tilt[3][3] = 1.f;
	const glm::mat4 m = tilt * screenMap * m_projectionMatrix * m_viewMatrix;
	for(int r = 0; r < 4; r++) {
		for(int c = 0; c < 4; c++) {
			m_worldMatrix[r * 4 + c] = m[c][r];
		}
	}
	m_worldMatrixScreen = screen;
	m_worldMatrixValid = true;
	
	return m_worldMatrix;
}

unsigned int CtrRenderer::submitWorld(CtrVertexFormat format, Primitive primitive, const void * vertices,
                                      size_t first, size_t count, const unsigned short * indices, size_t nindices) {
	
	CtrSubmitTimer timer("submitWorld");
	
	int ctrPrim = 0;
	if(!ctrPrimitive(primitive, ctrPrim) || !vertices || count == 0 || (indices && nindices == 0)) {
		return 0;
	}
	
	// The world goes to the screen that holds the viewport (the scene viewport is on the top screen)
	const int screen = (m_viewport.left >= 400) ? 1 : 0;
	
	CtrDrawState state = { };
	state.depthTest = getRenderState().getDepthTest() ? 1 : 0;
	state.depthWrite = getRenderState().getDepthWrite() ? 1 : 0;
	state.blendSrc = ctrBlend(getRenderState().getBlendSrc());
	state.blendDst = ctrBlend(getRenderState().getBlendDst());
	state.alphaTest = getRenderState().getAlphaCutout() ? 1 : 0;
	ctrTextureState(GetTextureStage(0), state);
	if(getRenderState().getFog()) {
		ctrFogState(m_projectionMatrix, m_fogStart, m_fogEnd, m_fogColor, state);
	}
	ctrDarknessState(screen, state);
	state.stereoScale = (screen == 0) ? ctrStereoScale(m_projectionMatrix, m_viewport) : 0.f;
	if(!ctrScreenClip(m_viewport, m_scissor, screen, state)) {
		return 0;
	}
	
	const CtrTexture * texture = static_cast<const CtrTexture *>(GetTexture(0));
	
	CtrDraw draw = { };
	draw.screen = screen;
	draw.format = format;
	draw.primitive = ctrPrim;
	draw.vertices = vertices;
	draw.first = int(first);
	draw.count = int(count);
	draw.indices = indices;
	draw.nindices = int(nindices);
	draw.tex = texture ? texture->gpuHandle() : nullptr;
	std::copy(worldMatrix(screen), worldMatrix(screen) + 16, draw.uniforms);
	// Constant depth offset (see ctrDepthOffset): z_clip moves by the same amount whatever w (the input has w = 1)
	draw.uniforms[2 * 4 + 3] -= ctrDepthOffset(getRenderState());
	
	if(m_depthClearCount > 0 && (state.depthTest || state.depthWrite)) {
		drawDepthClears(screen);
	}
	ctrGpuSetDrawState(&state);
	return ctrGpuDraw(&draw);
}

bool CtrRenderer::getSnapshot(Image & image) {
	(void)image;
	return false;
}

bool CtrRenderer::getSnapshot(Image & image, size_t width, size_t height) {
	(void)image;
	(void)width;
	(void)height;
	return false;
}

unsigned int ctrSubmitVertices(CtrVertexFormat format, Renderer::Primitive primitive, const void * vertices,
                               size_t first, size_t count, const unsigned short * indices, size_t nindices) {
	if(!GRenderer) {
		return 0;
	}
	CtrRenderer * renderer = static_cast<CtrRenderer *>(GRenderer);
	if(format == CTR_VTX_TL28) {
		return renderer->submitTextured(primitive, vertices, first, count, indices, nindices);
	}
	return renderer->submitWorld(format, primitive, vertices, first, count, indices, nindices);
}

void ctrNoteVertexBufferSwitch(size_t copiedVertices) {
	ctrProfileCount("vb block switches", 1);
	ctrProfileCount("vb block switch copied verts", unsigned(copiedVertices));
}

void ctrNoteVertexBufferWait() {
	ctrProfileCount("vb gpu waits", 1);
}

void ctrLinearTrim() {
	CtrLinearBlocks::trimAll();
}

#if ARX_CPU_SELFCHECK

void ctrVertexBufferSelfCheck(size_t vertices, const size_t staleBefore[3], const size_t mismatchAfter[3]) {
	
	static unsigned long long s_switches = 0;
	static unsigned long long s_vertices = 0;
	static unsigned long long s_before[3] = { 0, 0, 0 };
	static unsigned long long s_after[3] = { 0, 0, 0 };
	static bool s_mismatchLogged = false;
	static std::chrono::steady_clock::time_point s_lastReport = std::chrono::steady_clock::now();
	
	s_switches++;
	s_vertices += vertices;
	for(size_t i = 0; i < 3; i++) {
		s_before[i] += staleBefore[i];
		s_after[i] += mismatchAfter[i];
	}
	
	if(!s_mismatchLogged && (mismatchAfter[0] || mismatchAfter[1] || mismatchAfter[2])) {
		s_mismatchLogged = true;
		const std::string line = "vb selfcheck: MISMATCH after a switch (" + std::to_string(vertices) + " vertices): "
		                         "position " + std::to_string(mismatchAfter[0]) + ", uv "
		                         + std::to_string(mismatchAfter[1]) + ", colour " + std::to_string(mismatchAfter[2]);
		ctrTraceEvent(line.c_str());
	}
	
	const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
	if(now - s_lastReport >= std::chrono::seconds(10)) {
		s_lastReport = now;
		const std::string line = "vb selfcheck: " + std::to_string(s_switches) + " switches, "
		                         + std::to_string(s_vertices) + " vertices; changed since the last switch: position "
		                         + std::to_string(s_before[0]) + ", uv " + std::to_string(s_before[1]) + ", colour "
		                         + std::to_string(s_before[2]) + "; differing after the copy (must be 0): position "
		                         + std::to_string(s_after[0]) + ", uv " + std::to_string(s_after[1]) + ", colour "
		                         + std::to_string(s_after[2]);
		ctrTraceEvent(line.c_str());
	}
	
}

#endif // ARX_CPU_SELFCHECK
