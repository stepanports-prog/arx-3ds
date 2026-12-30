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

#ifndef ARX_PLATFORM_CTR_CTRSYSTEM_H
#define ARX_PLATFORM_CTR_CTRSYSTEM_H

#include <stdbool.h>
#include <stddef.h>

/*
 * Thin C interface to libctru and citro3d for the C++ platform code.
 * The libctru headers are kept in CtrSystem.c: they define names (such as Thread)
 * that clash with the engine's own classes when both are in one unity build.
 */

#ifdef __cplusplus
extern "C" {
#endif

//! Initialize the graphics services and citro3d. Returns false on failure.
bool ctrSystemInit(void);
//! Create a missing SD DSP firmware dump from installed HOME Menu before audio initialization.
//! Failure is non-fatal; existing dumps are never modified.
bool ctrEnsureDspFirmware(void);
//! Set the priority of the calling thread (libctru: 0 is the highest, 0x3F the lowest, main thread 0x30)
void ctrSetCurrentThreadPriority(int priority);
//! Release the graphics services.
void ctrSystemExit(void);
//! Let APT handle the HOME button, sleep and power events. False once the system asks the application to quit
//! (HOME menu "close", power off); the answer is latched, and from then on no frame is begun or drawn: the GPU
//! may already belong to the HOME menu, and a submitted frame would never finish.
bool ctrSystemRunning(void);

//! One line "arx: <event>" in sdmc:/arx-debug.txt, written through to the SD card before returning (a hang
//! after it still leaves the line). For the few start and exit events and the "load:" stage lines of the start
//! and level load timing (CtrLoadTrace.h) only, not for per-frame tracing.
void ctrTraceEvent(const char * event);
//! Keep one engine log message of level Warning or above (level 'W', 'E' or 'C') in a ring of the last ones, for
//! ctrCrashReport: arx.log is only flushed once a frame, so the message that comes before an abort() never gets there.
//! Called by the logger with its mutex held.
void ctrLogRecord(char level, const char * file, int line, const char * text, unsigned int length);
//! The cause of a crash in sdmc:/arx-debug.txt, once per process ("arx: crash:" lines): the reason and the caller,
//! the last load stage, the ring of log messages, the backtrace of the throw (otherwise the code addresses on the
//! main thread's stack), the exception being handled.
//! Uses no heap until the exception's type is demangled, the last line. Called by the abort(), std::terminate() and
//! assert() hooks.
void ctrCrashReport(const char * reason, const void * caller);
//! CtrCrash.cpp: install the std::terminate() handler, which calls ctrCrashReport
void ctrCrashInstall(void);
//! CtrCrash.cpp: "arx: crash:" lines with the type and what() of the exception being handled, if any
void ctrCrashDescribeException(void);
//! CtrCrash.cpp: where the exception being handled was thrown, from the unwind tables at the throw (the link wraps
//! __cxa_throw): return addresses, innermost first, as hex words in buffer. Returns how many, 0 if unknown.
unsigned int ctrCrashThrowTrace(char * buffer, unsigned int size);
//! Frames ended so far (submitted to the GPU by ctrEndFrame)
unsigned int ctrFrameCount(void);
//! Wall time of one engine frame on the main thread, in microseconds: input and game logic, rendering on the
//! CPU, presenting (ctrEndFrame: the last batch, the right eye in stereo, the submit). The waits for the GPU and
//! VBlank are in the phase of the frame's first clear or draw (see ctrBeginFrame), usually rendering, and the summary
//! line has them on their own as gpu wait; a frame started early (ctrTryEnsureFrame) waited for nothing. Averaged
//! into the frame summary line.
void ctrNoteFrameTimes(unsigned int updateUs, unsigned int renderUs, unsigned int presentUs);
//! Time one call of the renderer turning engine vertices into draws (CtrRenderer's submits): ctrSubmitBegin before
//! it, ctrSubmitEnd after it with what ctrSubmitBegin gave. Summed into the frame summary line ("render cpu: submit");
//! the flushes and the frame start inside its ctrGpuDraw calls are reported on their own and taken out. The same
//! two system ticks time it as a scope of the frame profile under tag (*profiled true).
unsigned long long ctrSubmitBegin(bool * profiled);
void ctrSubmitEnd(const char * tag, unsigned long long startTicks, bool profiled);
//! Frame profile (platform/profiler/Profiler.h: ARX_PROFILE, ARX_PROFILE_FUNC, ARX_PROFILE_COUNT): per tag, the self
//! and inclusive time of the main thread's scopes and the counters, printed after each frame summary line as
//! "phases" (the tags with the most self time, ms per frame) and "counts" lines, then cleared. On by default.
//! Tags are static strings, told apart by address. The "phases" line estimates the profile's own cost (overhead:
//! the scopes times two system ticks, measured once when it is enabled).
void ctrSetFrameProfileEnabled(bool enabled);
//! Read by the scopes before they call in: false makes a scope cost one check
extern bool g_ctrFrameProfileEnabled;
//! Open a scope: its start tick, or 0 if it is not profiled (another thread than the main one, nesting too deep);
//! a scope that got 0 must not call ctrProfileScopeEnd.
unsigned long long ctrProfileScopeBegin(void);
//! Close the scope opened last, started at startTicks (from ctrProfileScopeBegin)
void ctrProfileScopeEnd(const char * tag, unsigned long long startTicks);
//! Add n to a counter of the frame profile (main thread only, others are ignored); its calls are counted too
void ctrProfileCount(const char * tag, unsigned int n);
//! One pass of the engine's sound update thread, called from that thread: its wall time in microseconds, the part
//! of it spent waiting for the audio lock and the part spent reading and decoding sample data, and the live sources
//! after it.
void ctrNoteSoundUpdate(unsigned int us, unsigned int lockWaitUs, unsigned int ioUs, unsigned int sources);
//! A per-frame listener or source position update of the main thread found the audio lock taken and did not wait.
void ctrNoteSoundLockBusy(void);

//! Read the buttons and the touch screen for this frame.
void ctrScanInput(void);
//! True while the touch screen is pressed; x and y are in bottom screen pixels (0..320, 0..240).
bool ctrTouchState(int * x, int * y);

//! Button bits, same values as libctru's KEY_* (hid.h)
enum CtrButton {
	CTR_BTN_A = 1u << 0, CTR_BTN_B = 1u << 1, CTR_BTN_SELECT = 1u << 2, CTR_BTN_START = 1u << 3,
	CTR_BTN_DRIGHT = 1u << 4, CTR_BTN_DLEFT = 1u << 5, CTR_BTN_DUP = 1u << 6, CTR_BTN_DDOWN = 1u << 7,
	CTR_BTN_R = 1u << 8, CTR_BTN_L = 1u << 9, CTR_BTN_X = 1u << 10, CTR_BTN_Y = 1u << 11,
	CTR_BTN_ZL = 1u << 14, CTR_BTN_ZR = 1u << 15
};
//! Buttons held / pressed this frame / released this frame (after ctrScanInput)
unsigned int ctrButtonsHeld(void);
unsigned int ctrButtonsDown(void);
unsigned int ctrButtonsUp(void);
//! Circle Pad position, about -156..156 on each axis (y up)
void ctrCirclePad(int * x, int * y);
//! C-Stick position (New 3DS), about -146..146 on each axis (y up); zeros on an Old 3DS
void ctrCStick(int * x, int * y);
/*!
 * Switch the gyroscope on or off. It draws power, so it is only on while the game uses it; repeated calls with the
 * same state do nothing. Switched off by ctrSystemExit.
 */
void ctrGyroSetEnabled(bool enabled);
/*!
 * Angular rate of the console in degrees per second (after ctrScanInput), right-hand rule, in the axes of the
 * console's bottom half as Citra/Azahar define them (core/frontend/input.h, MotionDevice): x towards LEFT of the
 * D-Pad, y out of the touch screen, z towards UP of the D-Pad.
 * False while the gyroscope is off, during the first samples after switching it on, or without a fresh sample.
 */
bool ctrGyroRate(float * x, float * y, float * z);

//! Create the render targets: top screen 400x240 (left and right eye) and 800x240 (wide mode, only if allowed by
//! ctrSetWideEnabled at this point), bottom screen 320x240.
bool ctrRenderInit(void);
//! Clear the given screen to a colour in citro3d's 0xRRGGBBAA order. 0 = top, 1 = bottom. May start the frame
//! (see ctrBeginFrame). Colour and depth (0) of the whole screen, before every draw of the frame, whenever it is
//! called: the clear is only recorded, the last one per screen wins, and ctrEndFrame issues it as one GX fill if the
//! frame drew on that screen (a screen not drawn on keeps its last picture anyway).
void ctrClearScreen(int screen, unsigned int color);

//! Blend factors and depth state for a batch (values mirror the PICA factors, mapped by the renderer)
enum CtrBlendFactor {
	CTR_BLEND_ZERO, CTR_BLEND_ONE, CTR_BLEND_SRC_COLOR, CTR_BLEND_ONE_MINUS_SRC_COLOR, CTR_BLEND_SRC_ALPHA,
	CTR_BLEND_ONE_MINUS_SRC_ALPHA, CTR_BLEND_DST_COLOR, CTR_BLEND_ONE_MINUS_DST_COLOR, CTR_BLEND_DST_ALPHA,
	CTR_BLEND_ONE_MINUS_DST_ALPHA, CTR_BLEND_SRC_ALPHA_SATURATE
};
typedef struct CtrDrawState {
	//! 1: fragments closer than the depth buffer pass (GPU_GEQUAL on the stored depth -z_clip, linear in view space,
	//! 1 = near, 0 = far)
	int depthTest;
	int depthWrite;
	int blendSrc;    //!< CtrBlendFactor
	int blendDst;    //!< CtrBlendFactor
	int alphaTest;   //!< 1: alpha cutout, fragments with alpha <= 0.5 are discarded
	//! Stereo 3D of the top screen: how much the target screen's clip x changes per world unit of camera
	//! offset (|projection x scale| times viewport width / screen width). 0 = no parallax.
	float stereoScale;
	//! 1: depth clear (ctrGpuClearDepth): every fragment passes and writes its depth, no colour is written;
	//! the other depth and alpha fields are ignored
	int depthClear;
	//! Fragments outside this rectangle of the target screen are dropped (the engine's viewport and scissor, which
	//! GL clips to): screen pixels, x right, y down, right and bottom exclusive. An empty rectangle (all 0, as in a
	//! zero-initialized state) clips nothing, so a caller whose clip comes out empty must skip the draw instead.
	//! The same rectangle is used for both eyes.
	int clipLeft, clipTop, clipRight, clipBottom;
	//! Hardware fog (RenderState::fog): 1 = the fragment colour is blended towards fogColor by the stored depth,
	//! linearly from untouched at depth fogStart to fully fogColor at depth fogEnd (depth units of the W-buffer:
	//! 1 = near plane, 0 = far plane, so fogStart > fogEnd). 0 = no fog; the other fog fields must then be 0 so
	//! that they do not split batches.
	int fog;
	float fogStart;
	float fogEnd;
	unsigned int fogColor; //!< 0xRRGGBB
	//! Texture addressing outside 0..1 (CtrTexWrap): the engine tiles world textures (TextureStage::WrapRepeat, its
	//! default, GL_REPEAT in the GL renderer) and clamps the UI ones. Applied to the texture when it is bound.
	int wrap;
	//! Texture combiner of a textured draw, as TextureStage::TextureOp (0 disable, 1 select the texture, 2 modulate,
	//! 3 modulate 2x, 4 modulate 4x) for the colour and for the alpha; the GL renderer's defaults are 2 and 1
	int colorOp;
	int alphaOp;
	//! Shadow contrast 0..255: mix(c, c*c, darkness/255), RGB only, before fog/blending.
	int darkness;
} CtrDrawState;
//! Texture wrap modes for CtrDrawState::wrap, in TextureStage::WrapMode order
enum CtrTexWrap { CTR_WRAP_REPEAT, CTR_WRAP_MIRROR, CTR_WRAP_CLAMP };
//! State for the following ctrGpuDraw calls; a change ends the current batch.
void ctrGpuSetDrawState(const CtrDrawState * state);
//! Set the depth of a rectangle of a screen (0 = top, 1 = bottom) to z, in order with this frame's draws (a GX
//! fill would run before them): drawn as two triangles, replayed for the right eye like any top screen batch.
//! The rectangle is in the screen's clip space (-1..1, x right, y up); z in citro3d's range (near -1 .. far 0),
//! stored as -z (W-buffer, w = 1).
//! The state set by ctrGpuSetDrawState is kept.
void ctrGpuClearDepth(int screen, float left, float top, float right, float bottom, float z);

/*
 * Vertex layouts the GPU reads in place from the engine's vertex buffers, in linear memory (ctrLinearAlloc).
 * Colours are 4 bytes r, g, b, a in memory (ColorRGBA); the shaders scale them by 1/255.
 */
enum CtrVertexFormat {
	CTR_VTX_WORLD24, //!< SMY_VERTEX: position (3 floats), colour, uv (2 floats); 24 bytes, world shader and `mvp`
	CTR_VTX_WORLD40, //!< SMY_VERTEX3: as WORLD24, then two more uv sets that are not read; 40 bytes
	CTR_VTX_TL28     //!< TexturedVertex: x, y, z, w (4 floats), colour, uv; 28 bytes, textured shader, `map` and `depth`
};
enum CtrPrimitive { CTR_PRIM_TRIANGLES, CTR_PRIM_STRIP, CTR_PRIM_FAN };
//! One draw for ctrGpuDraw
typedef struct CtrDraw {
	int screen;            //!< 0 = top, 1 = bottom
	int format;            //!< CtrVertexFormat
	int primitive;         //!< CtrPrimitive
	//! Vertex 0 of the draw (indexed) or of the buffer (arrays), in linear memory that keeps its content until the
	//! end of the frame (the GPU reads it after ctrEndFrame, and the right eye replays it)
	const void * vertices;
	int first;             //!< arrays: first vertex drawn
	int count;             //!< arrays: vertices drawn
	//! Indices relative to `vertices`, or NULL to draw count vertices from first. Copied into this frame's pool.
	const unsigned short * indices;
	int nindices;
	void * tex;            //!< texture (ctrTexCreate) or NULL
	//! Uniforms: world formats: the matrix (16 floats, row-major: projection, view, screen mapping, depth offset and
	//! tilt folded together); TL28: map = (ax, bx, ay, by), then depth = (Q - 1, Q * n + e, e, perspective 1 / 0),
	//! the rest 0 (see textured.v.pica)
	float uniforms[16];
} CtrDraw;
//! Queue a draw with the state of ctrGpuSetDrawState. Consecutive draws with the same buffer, format, texture, state
//! and uniforms and adjacent vertex or index ranges become one GPU draw. Returns the frame tag of the draw (1 + the
//! number of the frame, see ctrFrameCount), 0 if it was dropped (outside a frame, pool full).
unsigned int ctrGpuDraw(const CtrDraw * draw);
//! Memory of this frame's pool (linear, 16-byte aligned), valid until the next frame starts: for vertices the engine
//! keeps in its own memory. May start the frame (see ctrBeginFrame). NULL outside a frame or if the pool is full.
void * ctrGpuPoolAlloc(unsigned int bytes);
/*!
 * Linear memory a vertex buffer leaves free for textures (ctrLinearAlloc's keepFree). Textures are created on demand
 * while a level is loaded: the menu's background (1 MiB) and font pages when START opens the menu, the next level's
 * loading picture (0.5 to 1 MiB) before the old level is released, and they need contiguous blocks
 * (linearSpaceFree counts every hole). CTR_LINEAR_RESERVE (6 MiB: about 3 MiB of such textures, twice over for
 * fragmentation) is for the second block of a Dynamic buffer, which only saves waits for the GPU, and for the spare
 * blocks of orphaning of large buffers (the ring of pre-transformed vertices, 896 KiB). Spare blocks are needed for
 * correctness, not speed: if one cannot be allocated, the buffer moves to the heap and draws copy their vertices
 * into the frame's pool, retaining the old linear blocks until their queued draws finish.
 * CTR_LINEAR_RESERVE_MIN (2 MiB: one 1 MiB picture with room around it) is for a buffer's own block, which otherwise
 * lives in the heap and copies every draw into the frame's pool (1.5 MiB, draws past it are dropped), and for the spare
 * blocks of buffers up to 256 KiB (the water and lava buffer): the lowest linear free measured after a level load
 * (level 15 in stereo, 4.8 MB) stays above it, not above CTR_LINEAR_RESERVE.
 */
#define CTR_LINEAR_RESERVE ((size_t)6 << 20)
#define CTR_LINEAR_RESERVE_MIN ((size_t)2 << 20)
//! Linear memory for data the GPU reads in place (vertex buffers), 16-byte aligned: NULL if fewer than keepFree bytes
//! of linear memory would stay free after it (counted in the frame summary), or on failure
void * ctrLinearAlloc(unsigned int bytes, size_t keepFree);
//! Free linear memory in bytes (libctru's linearSpaceFree: the total, not the largest block)
size_t ctrLinearFreeBytes(void);
//! Free memory from ctrLinearAlloc whose GPU reads have the frame tag drawnTag (0 = never drawn): at once if the GPU is
//! done with that frame, otherwise when the next frame starts (after its wait for the GPU)
void ctrLinearFreeAfterGpu(void * memory, unsigned int drawnTag);
/*!
 * Give back the linear memory the vertex buffers can do without (defined with CtrVertexBuffer, CtrRenderer.cpp): their
 * spare blocks and the second blocks of Dynamic buffers, except the blocks this frame draws from. Called when a
 * texture does not fit (ctrTexCreate) and when a level change starts (LoadLevelScreen with a new level). The memory is
 * free at once where the GPU is done with it, otherwise at the next frame start.
 */
void ctrLinearTrim(void);
//! Before the CPU writes memory the GPU reads in place and the last frame drew from: outside a frame, start the frame
//! announced by ctrBeginFrame, which waits for the GPU to finish the previous one (as ctrTexUpload does). Nothing
//! inside a frame: its draws only run after ctrEndFrame.
void ctrWaitGpuIdle(void);
//! Start the frame announced by ctrBeginFrame if that costs nothing: true inside a frame (started now or before),
//! false if no frame is announced (or after an exit request), if the GPU still runs the previous frame, or if the
//! previous frame started less than one VBlank ago (its start, at the first clear or draw, then waits for the next
//! VBlank, which paces frames faster than the screens). Never waits and, when false, changes nothing. True means
//! the GPU is done with every frame submitted, so memory they read may be written at once.
bool ctrTryEnsureFrame(void);
//! Frame tag of draws queued now: 1 + the current frame's number inside a frame, 0 outside one
unsigned int ctrGpuFrameTag(void);

//! Load the textured shader and set up the GPU state. Returns false on failure.
bool ctrGpuInit(void);
//! Texel formats of a texture, 16 or 8 bits: half or a quarter of the linear memory of RGBA8. The grey ones take the
//! luminance from the red channel.
enum CtrTexFormat {
	CTR_TEX_RGB565,   //!< opaque colour, 5/6/5 bits
	CTR_TEX_RGBA4,    //!< colour and alpha, 4 bits each
	CTR_TEX_RGBA5551, //!< colour 5 bits each, alpha 1 bit (set for alpha >= 128): for alpha that is only 0 or 255
	CTR_TEX_LA8,      //!< luminance and alpha, 8 bits each: intensity textures (L = A = I)
	CTR_TEX_LA4,      //!< 8 bits: luminance and alpha, 4 bits each (what RGBA4 keeps of a grey texture)
	CTR_TEX_L8,       //!< 8 bits: opaque luminance, read as R = G = B = L, A = 1
	CTR_TEX_A8        //!< 8 bits: alpha alone, read as R = G = B = 0: for draws whose colour ignores the texture
};
/*!
 * Create a texture of the given power-of-two size and format, with up to levels mip levels (1: none; they stop at
 * 8x8). Returns NULL on failure (the renderer then draws with
 * the vertex colour alone; a line in sdmc:/arx-debug.txt at most every 2 s, the count in the frame summary). The
 * texels go in linear memory; when it is short, the vertex buffers give back what they can do without
 * (ctrLinearTrim) and, between frames, the memory the GPU may still read is freed once it is done; then VRAM.
 */
void * ctrTexCreate(int width, int height, enum CtrTexFormat format, int levels);
//! Return `existing` if it already has this size, format and mipmapping, otherwise free it and create a new texture.
void * ctrTexCreateOrReuse(void * existing, int width, int height, enum CtrTexFormat format, int levels);
/*!
 * Upload RGBA8 pixels (rows of width*4 bytes, top row first); they are converted to the texture's format (rounded
 * to the nearest level). Between frames, if the last frame drew with the texture, the next frame starts first and
 * so waits for the GPU (see ctrBeginFrame). A texture in VRAM is tiled into the heap and copied by the GPU before the
 * draws of the next frames, or of this one if it has drawn nothing yet (through the frame's pool, 256 KiB per frame);
 * its draws are dropped until the first upload is there. An upload while the last one is still being copied continues that copy where it stopped: the draws see old
 * and new texels for a frame or two, never none. Returns false if the texels could not be kept (the heap is short):
 * the caller destroys the texture, whose content would be undefined. A texture created with mip levels (levels > 1 in
 * ctrTexCreate: down to 8x8, trilinear filtering) gets them made from the pixels, a 2x2 mean per level, in place:
 * rgba is the caller's scratch and is overwritten.
 */
bool ctrTexUpload(void * tex, unsigned char * rgba, int width, int height);
//! Free a texture from ctrTexCreate. NULL is ignored. If a frame the GPU has not finished drew with it (this one, or
//! the last one between frames), it is freed when the next frame starts: the frame's batches, the right eye's
//! records included, and the GPU keep reading it until then.
void ctrTexDestroy(void * tex);
//! One line in sdmc:/arx-debug.txt with the texture memory by format (as in the "memory" line) and the linear memory
//! free, after `when` (a level cleared or loaded)
void ctrTexFormatLog(const char * when);

//! Stereo 3D of the frame announced by the last ctrBeginFrame (valid from that call on, through the engine's update
//! that precedes the frame's first draw): the largest sideways shift of an eye's image of the top screen, in
//! normalized device units of the viewport per unit of the projection's x scale (|P[0][0]|), over all depths. 0 in
//! mono. The scene culling widens its frustum by it, so that neither eye misses geometry at the left and right edges
//! of the view.
float ctrStereoMaxImageShift(void);
//! Stereo 3D of the same frame: the largest sideways shift of an eye's image of one point relative to the image of
//! another, both no nearer than `nearest` along the view axis, in the same units (x over depth in view space). The
//! off-axis part is common to all depths and cancels. 0 in mono. The scene culling widens the frustum of each room
//! portal by it: through a doorway an eye sees a little more of the room behind than the camera between them.
float ctrStereoRelativeImageShift(float nearest);

//! Announce the next frame; draws and clears outside a frame are dropped. Cheap: reads the 3D slider (above 0 the top
//! screen is drawn in stereo for this frame, decisions/0010-stereo-3d.md, unless the adaptive stereo has brought the
//! depth to 0, see ctrSetAdaptiveStereoEnabled; at 0 it is in the wide mode if the console
//! has it and it is enabled (ctrSetWideEnabled), not sooner than 0.5 s after the last stereo frame, and mono
//! otherwise) and waits for nothing. The frame starts with its first clear or draw (ctrClearScreen, ctrGpuDraw,
//! ctrGpuPoolAlloc, ctrGpuClearDepth, ctrWaitGpuIdle): that call waits for the GPU to finish the previous frame,
//! and, if the previous frame started less than one VBlank before, for the next VBlank too. The engine's update in
//! between runs while the GPU draws. Or it starts earlier, during that update, at a write to a vertex buffer the
//! previous frame drew from (in a level, first the rooms') that finds the GPU done (ctrTryEnsureFrame): then
//! citro3d's frame CPU time (C3D_GetProcessingTime, "c3d cpu" in the summary line) includes the rest of the update.
//! Does nothing once ctrSystemRunning() has returned false, and no frame starts after that.
void ctrBeginFrame(void);
//! Finish the frame (in stereo: replay the top screen batches for the right eye; then the frame's screen clears, one
//! GX fill per screen drawn on, see ctrClearScreen) and submit it; the screens swap when the GPU is done with it, at
//! the next VBlank. Waits only in the rare case the previous frame's swap is still to be presented. A frame announced
//! by ctrBeginFrame that never started (no clear, no draw, no early start) is dropped, and a started one that drew
//! nothing presents nothing: the screens keep the last frame. Does nothing outside a frame.
void ctrEndFrame(void);

//! Allow the wide mode of the top screen (default: not allowed). Takes effect at the start: ctrRenderInit creates the
//! 800x240 target the mode needs (1500 KiB of VRAM) only if it is allowed then. A later call can turn the mode off
//! from the next frame on, but not on. In that mode the screen shows 800x240 pixels, each half as wide as usual: the
//! engine still draws a 400x240 screen, the GPU rasterizes it at twice the horizontal resolution. Not on an Old 2DS,
//! and never together with stereo 3D (3D slider above 0).
void ctrSetWideEnabled(bool enabled);
//! True if the top screen of the current frame (between frames: of the last one) is in the wide mode.
bool ctrIsWideFrame(void);

//! Copy the completed top-screen display into a small upright RGB image for menu art.
bool ctrCopyTopScreenRGB(unsigned char * rgb, unsigned int width, unsigned int height);

//! Adaptive stereo 3D (default: on; the config's adaptive_stereo_3ds, set before the window is created). The 3D slider
//! stays the most depth there is; in a level the depth used is the slider times a factor k (0..1). The smoothed frame
//! rate below 25 fps for a second fades k to 0, and then the right eye is not drawn at all (the GPU time it saves).
//! k fades back to 1 for a probe of 3 s once the smoothed mono frame rate has held 30 fps for 5 s and k has been 0 for
//! at least a backoff (5 s). A probe that falls below 25 fps ends it and doubles the backoff, up to 60 s; a passed one
//! keeps stereo and brings the backoff back to 5 s, and so do another room (ctrAdaptiveStereoNoteRoom) and a minute
//! past the backoff without a probe. Fades take 0.5 s. At 0 the 3D slider keeps the wide mode, at k = 0 the top screen
//! is mono. The frame summary line has the factor, the backoff, the probes and, for diagnosis only, the right eye's
//! price measured at the last switch off.
void ctrSetAdaptiveStereoEnabled(bool enabled);
//! Whether the engine draws a level (not a menu, a cinematic or a loading screen): the adaptive stereo only acts then,
//! elsewhere the 3D slider is applied as it is and k is left alone. Read by the next ctrBeginFrame, which fixes the
//! depth of the frame it announces.
void ctrSetAdaptiveStereoActive(bool active);
//! Entering a level (new game, loaded save, level change): k = 1, the measurements and the backoff start anew.
void ctrAdaptiveStereoReset(void);
//! The room the camera is in while a level is drawn: the level's room number, -1 outside the rooms. Entering another
//! room (another load) brings the backoff of the adaptive stereo and of the adaptive quality back to 5 s; -1 is not a
//! change.
void ctrAdaptiveStereoNoteRoom(int room);

//! Adaptive quality (default: on; the config's adaptive_quality_3ds, set before the window is created): the load
//! regulator after the adaptive stereo, active when the adaptive stereo would be (ctrSetAdaptiveStereoActive) but with
//! any 3D slider. Its factor s (ctrRenderDepthScale) goes down from 1 by 0.1 a second while the smoothed frame rate
//! stays below 22 fps for more than a second, to 0.5, then by 0.05 a second only below 15 fps, to 0.3 at the most
//! (decisions/0033-town-perf.md), and only once the right eye is off (or fixed by the
//! player); it comes back in steps of 0.1 by probes of 3 s once 26 fps have held for 3 s (below 0.5: steps of 0.05
//! once 22 fps have held), with the backoff of the adaptive stereo (5 to 60 s, back to 5 s after 20 s at 26 fps), and
//! beyond 1 up to 1.3 at 40 fps (back to 1 below 30 fps); the stereo comes back only after
//! it. Below 1 the engine draws with the camera depth times s, caps the particles (ctrParticleCap), skins far NPCs at a
//! reduced rate (ctrFarAnimPeriod, ctrFarAnimDistance) and works out the map dots less often (ctrMiniMapDotPeriod); the
//! game (treat zone, NPC level of detail) keeps the depth unscaled. The frame summary line has s, the backoff, the
//! probes, the particle cap with the particles refused and the far NPC skinnings skipped per frame; the line after it
//! the regulator's step (0 to 9) and what it gives up.
void ctrSetAdaptiveQualityEnabled(bool enabled);
//! Entering a level (new game, loaded save, level change): s = 1, the measurements and the backoff start anew.
void ctrAdaptiveQualityReset(void);
//! The factor of the camera depth the engine draws with, fixed for the frame announced by the last ctrBeginFrame:
//! 1 (always when the adaptive quality is off), down to 0.3 on heavy scenes, up to 1.3 with a large surplus (40 fps
//! held 10 s, the stereo fully on or not wanted): then the fog is farther than the level's own.
float ctrRenderDepthScale(void);
//! The regulator's step of the frame summary's next line: 0 at s >= 1, one per .1 down to s = .5 (5), then one per
//! .05 (9 at .3); the respawns add no extra creatures from step 6 (decisions/0029-respawn.md).
unsigned int ctrAdaptiveQualityStep(void);
//! The most particles to keep alive out of `most` (all of them at s = 1, linear down to 600 at s = 0.5, then to 300 at
//! s = 0.3).
unsigned int ctrParticleCap(unsigned int most);
//! A particle not created for the cap (counted for the frame summary line).
void ctrNoteParticleRefused(void);
//! How often far NPCs are skinned (their animation time still runs every frame): 1 (every frame) at s = 1, every
//! other frame below, every third frame at the deepest steps (s <= 0.375: 35 and 30 %).
unsigned int ctrFarAnimPeriod(void);
//! From how far from the camera an NPC is a far one for ctrFarAnimPeriod: 1500 times s.
float ctrFarAnimDistance(void);
//! How often the dots of the minimap and of the book map are worked out anew (they are drawn from the last list
//! in between, the player arrow every frame): 1 at s = 1, 2 down to s = 0.7, 3 down to 0.5, 4 below.
unsigned int ctrMiniMapDotPeriod(void);
//! The walls may flicker with the fires again (else they take the steady light, g_steadyWallLight): only at full
//! quality with 30 fps held for 10 s; once off, not on again for 60 s. Called once a frame (ARX_SCENE_Update).
bool ctrWallFlickerAllowed(void);
//! The config's steady_wall_light_3ds (default on), set before the window is created.
void ctrSetSteadyWallLightEnabled(bool enabled);
//! The walls take the steady light this frame: enabled and no wall flicker allowed.
bool ctrSteadyWallLight(void);
//! One pass over the animated entities: how many far NPCs kept an earlier pass's skinning (frame summary line).
void ctrNoteFarAnimSkipped(unsigned int entities);

#ifdef __cplusplus
}
#endif

#endif // ARX_PLATFORM_CTR_CTRSYSTEM_H
