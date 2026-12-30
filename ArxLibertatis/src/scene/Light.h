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
//       Didier Pedreno (update Light Model version 1)
//
// Copyright (c) 1999-2000 ARKANE Studios SA. All rights reserved

#ifndef ARX_SCENE_LIGHT_H
#define ARX_SCENE_LIGHT_H

#include <stddef.h>
#include <limits>
#include <vector>

#include "core/TimeTypes.h"
#include "audio/AudioTypes.h"
#include "game/Damage.h"
#include "graphics/BaseGraphicsTypes.h"
#include "graphics/Color.h"
#include "math/Angle.h"
#include "math/Types.h"
#include "math/Quantizer.h"
#include "platform/Platform.h"
#include "util/Flags.h"
#include "util/HandleContainer.h"
#include "util/HandleType.h"

/*!
 * Enable with -DARX_CPU_SELFCHECK=1 in CXXFLAGS (in the unity build the first guarded default wins) to compare the
 * optimized lighting paths (ApplyLight with the lights pruned per object, ApplyTileLights, the tile light buckets,
 * the UpdateLlights pre-reject) with the reference ones while playing: mismatches are logged as warnings, totals
 * every 10 s.
 */
#ifndef ARX_CPU_SELFCHECK
#define ARX_CPU_SELFCHECK 0
#endif

struct EERIE_LIGHT;
struct EERIEPOLY;
struct SMY_VERTEX;
class Entity;

typedef util::HandleType<struct LightHandleTag, s32> LightHandle;

const size_t g_dynamicLightsMax = 500;

extern EERIE_LIGHT * g_culledDynamicLights[g_dynamicLightsMax];
extern std::vector<EERIE_LIGHT> g_staticLights;
extern util::HandleArray<LightHandle, EERIE_LIGHT, g_dynamicLightsMax> g_dynamicLights;
extern size_t g_culledDynamicLightsCount;

void culledStaticLightsReset();

enum EERIE_TYPES_EXTRAS_MODE
{
	EXTRAS_SEMIDYNAMIC       = 0x00000001,
	EXTRAS_EXTINGUISHABLE    = 0x00000002,
	EXTRAS_STARTEXTINGUISHED = 0x00000004,
	EXTRAS_SPAWNFIRE         = 0x00000008,
	EXTRAS_SPAWNSMOKE        = 0x00000010,
	EXTRAS_OFF               = 0x00000020,
	EXTRAS_COLORLEGACY       = 0x00000040,
	EXTRAS_NOCASTED          = 0x00000080,
	EXTRAS_FIXFLARESIZE      = 0x00000100,
	EXTRAS_FIREPLACE         = 0x00000200,
	EXTRAS_NO_IGNIT          = 0x00000400,
	EXTRAS_FLARE             = 0x00000800
};
DECLARE_FLAGS(EERIE_TYPES_EXTRAS_MODE, ExtrasType)
DECLARE_FLAGS_OPERATORS(ExtrasType)

struct EERIE_LIGHT {
	
	bool m_exists = false;
	bool m_isIgnitionLight = false; // TODO refactor special case
	bool m_isVisible = false;
	ExtrasType extras;
	bool m_ignitionStatus = false; // on/off
	DamageHandle m_damage;
	Vec3f pos = Vec3f(0.f);
	float fallstart = 0.f;
	float fallend = 0.f;
	float falldiffmul = 0.f;
	Color3f rgb255;
	float intensity = 0.f;
	Color3f rgb;
	//! Set by RecalcLight from fallstart, fallend, falldiffmul and rgb255 (see lightRejectDistance2 in Light.cpp)
	float d2Reject = std::numeric_limits<float>::quiet_NaN();
	//! The dynamic light of a lit fire or torch (TreatBackgroundDynlights): its place, fall-off and intensity stay
	//! the same frame after frame, only rgb flickers. With g_steadyWallLight the walls take rgbSteady255 (the colour
	//! without the flicker) and d2RejectSteady instead. False for every other light (GetFreeDynLight).
	bool m_steadyWall = false;
	Color3f rgbSteady255;
	float d2RejectSteady = std::numeric_limits<float>::quiet_NaN();
	
	Rectf m_screenRect;
	
	float m_flareFader = 0.f;
	//! The last raycast of updateLightFlares found the flare hidden (kept for the frames it skips under load)
	bool m_flareHidden = true;
	Color3f ex_flicker;
	float ex_radius = 0.f;
	float ex_frequency = 0.f;
	float ex_size = 0.f;
	float ex_speed = 0.f;
	float ex_flaresize = 0.f;
	LightHandle m_ignitionLightHandle;
	GameInstant creationTime;
	
	// will start to fade before the end of duration...
	GameDuration duration;
	
	audio::SourcedSample sample;
	math::Quantizer m_storedFlameTime;
	
	constexpr EERIE_LIGHT() arx_noexcept_default
	
};

struct ColorMod {
	
	void updateFromEntity(Entity * io, bool inBook = false);
	
	Color3f ambientColor;
	Color3f factor;
	Color3f term;
	
};

void RecalcLight(EERIE_LIGHT * el);

void EERIE_LIGHT_GlobalInit();
void PrecalcIOLighting(const Vec3f & pos, float radius);

const LightHandle torchLightHandle = LightHandle(0);

EERIE_LIGHT * lightHandleGet(LightHandle lightHandle);

LightHandle GetFreeDynLight();

EERIE_LIGHT * dynLightCreate(LightHandle & handle);
EERIE_LIGHT * dynLightCreate();

void lightHandleDestroy(LightHandle & handle);
void endLightDelayed(LightHandle handle, GameDuration delay);

void resetDynLights();

void ClearDynLights();
void PrecalcDynamicLighting(const Vec3f & camPos, float camDepth);


struct ShaderLight {
	
	Vec3f pos = Vec3f(0.f);
	float fallstart = 0.f;
	float fallend = 0.f;
	float falldiffmul = 0.f;
	float intensity = 0.f;
	Color3f rgb;
	Color3f rgb255;
	//! intensity * GLOBAL_LIGHT_FACTOR, set by UpdateLlights
	float intensityFactor = 0.f;
	//! Squared distances from pos at or beyond which ApplyLight adds nothing, NaN = none, set by UpdateLlights
	float d2Reject = std::numeric_limits<float>::quiet_NaN();
	
	constexpr ShaderLight() arx_noexcept_default
	
};

static const size_t llightsSize = 16;

void setMaxLLights(size_t count);
void UpdateLlights(ShaderLight lights[], size_t & lightsCount, Vec3f pos, bool forPlayerColor);

void ComputeTileLights(Vec2s index);
void ClearTileLights();

float GetColorz(const Vec3f & pos);

//! Ambient brightness (0..255) for NPC decisions, excluding their carried torches.
float GetEnvironmentalLight(const Vec3f & pos, const std::vector<LightHandle> & ignored);

//! Stable illumination of a carried NPC torch, including wall occlusion.
float GetCarriedTorchLightAt(const Vec3f & pos, const Vec3f & torchPos);

ColorRGBA ApplyLight(ShaderLight lights[], size_t lightsCount, const Vec3f & position, const Vec3f & normal,
                     const ColorMod & colorMod, float materialDiffuse = 1.f);

/*!
 * Copies to kept, in their order, the lights that can light a position in the box [boxMin, boxMax] with ApplyLight
 * and returns their count: ApplyLight gives the same color for these positions with the kept lights.
 */
size_t pruneLightsForBox(const ShaderLight lights[], size_t lightsCount, const Vec3f & boxMin, const Vec3f & boxMax,
                         ShaderLight kept[]);

#if ARX_CPU_SELFCHECK

enum CpuSelfcheckKind {
	CpuSelfcheck_ApplyLight,   //!< ApplyLight with the pruned lights against the reference with all lights
	CpuSelfcheck_CedricColor,  //!< Colors drawn by Cedric_RenderObject against those of the reference lighting
	CpuSelfcheck_TileLights,   //!< Tile light lists from the buckets against the brute force ones
	CpuSelfcheck_TileColors,   //!< ApplyTileLights vertex colors against the reference
	CpuSelfcheck_TileColorsGetColorz, //!< The same for the tile colors computed by GetColorz
	CpuSelfcheck_Llights,      //!< UpdateLlights with the pre-reject against the reference selection
	CpuSelfcheck_Threshold,    //!< d2Reject against the reference light falloff expressions (at startup)
	CpuSelfcheck_KindCount
};

void cpuSelfcheckRecord(CpuSelfcheckKind kind, bool ok);

//! The ApplyLight of the original code
ColorRGBA ApplyLightReference(const ShaderLight lights[], size_t lightsCount, const Vec3f & position,
                              const Vec3f & normal, const ColorMod & colorMod, float materialDiffuse = 1.f);

//! Compares color, computed by ApplyLight with pruned lights, with ApplyLightReference over all lights
void cpuSelfcheckApplyLight(const ShaderLight lights[], size_t lightsCount, const Vec3f & position,
                            const Vec3f & normal, const ColorMod & colorMod, float materialDiffuse, ColorRGBA color);

#endif // ARX_CPU_SELFCHECK

//! Lit vertex colors of a scene polygon (the light baked into the level plus the tile lights)
void ApplyTileLights(const EERIEPOLY * ep, Vec2s index, ColorRGBA colors[4]);

/*!
 * Steady wall light (3DS, decisions/0033-town-perf.md, owner decision 2026-10-21): ApplyTileLights lights the scene
 * polygons with the steady colour of the fire and torch lights (EERIE_LIGHT::m_steadyWall) instead of the flickering
 * one, so that the lit colours of a polygon only change when its lights do and the room culling can keep them
 * (tileSteadyLightKey). Set for the frame before ARX_SCENE_Update; false on the desktop.
 */
extern bool g_steadyWallLight;

/*!
 * A key of everything ApplyTileLights reads for the polygons of a tile in steady wall light: 0 when the colours can
 * not be kept (steady wall light off, or a light of the tile that is not a steady one: a spell, a torch carried, an
 * entity on fire). Equal keys give equal colours (a 32-bit hash: but for a collision, about 2^-32 per change). Only
 * for the tiles whose lights ComputeTileLights built this frame.
 */
u32 tileSteadyLightKey(Vec2s index);

void TreatBackgroundDynlights();

#endif // ARX_SCENE_LIGHT_H
