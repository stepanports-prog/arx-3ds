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
// Copyright (c) 1999-2000 ARKANE Studios SA. All rights reserved

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>

#include "scene/Light.h"

#if ARX_CPU_SELFCHECK
#include <cstdio>
#include <cstdlib>
#include <string>
#include "io/log/Logger.h"
#include "platform/Time.h"
#ifdef __clang__
// The desktop check models the ARM11 VFP of the 3DS, which has no fused multiply-add
#pragma clang fp contract(off)
#endif
#endif

#include "core/Application.h"
#include "core/GameTime.h"
#include "core/Core.h"
#include "core/PortGameplay.h"

#include "game/Entity.h"
#include "game/EntityManager.h"
#include "game/Inventory.h"
#include "game/Player.h"

#include "graphics/Math.h"
#include "graphics/Draw.h"
#include "graphics/DrawLine.h"
#include "graphics/Raycast.h"

#include "platform/profiler/Profiler.h"

#include "scene/Object.h"
#include "scene/GameSound.h"
#include "scene/Interactive.h"
#include "scene/Tiles.h"

#include "util/Range.h"

static const float GLOBAL_LIGHT_FACTOR = 0.85f;

static const Color3f defaultAmbient = Color3f(0.09f, 0.09f, 0.09f);
static const int NPC_ITEMS_AMBIENT_VALUE_255 = 35;

std::vector<EERIE_LIGHT> g_staticLights;
util::HandleArray<LightHandle, EERIE_LIGHT, g_dynamicLightsMax> g_dynamicLights;

EERIE_LIGHT * g_culledDynamicLights[g_dynamicLightsMax];
size_t g_culledDynamicLightsCount = 0;

static EERIE_LIGHT * g_culledStaticLights[g_dynamicLightsMax];
size_t g_culledStaticLightsCount = 0;

//! What a tile light list depends on, per culled dynamic light (see ComputeTileLights)
struct TileLightsKey {
	const EERIE_LIGHT * light = nullptr;
	Vec3f pos = Vec3f(0.f);
	float fallend = 0.f;
};
static TileLightsKey g_tileLightsKeys[g_dynamicLightsMax];
static size_t g_tileLightsKeysCount = 0;

//! Changes when the culled dynamic lights differ from those of the previous frame, never 0
static u32 g_tileLightsGeneration = 1;

//! A culled dynamic light in a tile light bucket, with the operands of the fillTileLights distance test
struct TileLightsBucketEntry {
	EERIE_LIGHT * light;
	Vec2f pos; //!< getXZ(light->pos)
	float r2;  //!< (light->fallend + 60.f)², the squared distance closerThan compares with
};

//! Tile light buckets: the culled dynamic lights that can light a tile, by cell of 4×4 tiles
constexpr s16 g_tileLightsCellTiles = 4;
constexpr size_t g_tileLightsCellsX = size_t((MAX_BKGX + g_tileLightsCellTiles - 1) / g_tileLightsCellTiles);
constexpr size_t g_tileLightsCellsZ = size_t((MAX_BKGZ + g_tileLightsCellTiles - 1) / g_tileLightsCellTiles);
constexpr size_t g_tileLightsCells = g_tileLightsCellsX * g_tileLightsCellsZ;
static std::vector<TileLightsBucketEntry> g_tileLightsBucketEntries;
//! The entries of cell x * g_tileLightsCellsZ + z are [start[cell], start[cell + 1]), lights in culled order
static u32 g_tileLightsBucketStart[g_tileLightsCells + 1];
//! The g_tileLightsGeneration the buckets were built for, 0 = none
static u32 g_tileLightsBucketsGeneration = 0;

//! Per frame totals of the lighting profile counts, emitted once by PrecalcDynamicLighting (each count is a call)
static u32 g_profileTileLights = 0;
static u32 g_profileTileLightsVerts = 0;
static u32 g_profileLightsKept = 0;
static u32 g_profileLightsPruned = 0;

static bool sameLightBits(float a, float b) {
	return std::memcmp(&a, &b, sizeof(a)) == 0;
}

static bool sameLightBits(const Vec3f & a, const Vec3f & b) {
	return std::memcmp(&a, &b, sizeof(a)) == 0;
}

void culledStaticLightsReset() {
	g_culledStaticLightsCount = 0;
}

void ColorMod::updateFromEntity(Entity * io, bool inBook) {
	
	factor = Color3f::white;
	term = Color3f::black;
	if(io) {
		factor *= io->special_color;
		term += io->highlightColor;
	}
	
	if(player.m_improve) {
		Color3f infra = (io) ? io->infracolor : Color3f(0.6f, 0.f, 1.f);
		
		factor *= infra;
		
		// Special case for drawing runes in book
		if(inBook) {
			term.r += infra.r * 512.f;
			term.g += infra.g;
			term.b += infra.b * 400.f;
		}
	}
	
	// Ambient light
	ambientColor = defaultAmbient * 255.f;
	if(io && (io->ioflags & (IO_NPC | IO_ITEM)))
		ambientColor = Color3f::gray(NPC_ITEMS_AMBIENT_VALUE_255);
}

/*!
 * The squared distance to a light at or beyond which ApplyLight and ApplyTileLights add exactly nothing
 *
 * For d2 = dot(v, v), v = light.pos - position, both compute distance = ffsqrt(d2) for the falloff, and when
 * distance >= fallend > fallstart: distance <= fallstart is false and p = (fallend - distance) * falldiffmul <= 0
 * with a finite positive falldiffmul, so cosangle = 0 and the light adds rgb255 * 0 (rgb255 * light infra factor * 0),
 * ±0 for a not too large rgb255, which leaves the color bits unchanged (up to the sign of a zero, lost in the
 * conversion to an integer). Skipping such a light gives the same color.
 * ffsqrt(d2) = bits⁻¹(((bits(d2) - 0x3f800000) >> 1) + 0x3f800000) is monotonic for d2 >= 1, and for 1 <= fallend < 2^64:
 *   ffsqrt(d2) >= fallend  <=>  bits(d2) >= 2 * bits(fallend) - 0x3f800000  <=>  d2 >= the float with these bits
 * a finite float >= 1, so d2 < 1, where ffsqrt wraps around, is never rejected; d2 = +inf is (ffsqrt(+inf) = 2^64).
 * For other lights the result is NaN: comparisons with NaN are false, nothing is rejected.
 */
static float lightRejectDistance2(float fallstart, float fallend, float falldiffmul, const Color3f & rgb255) {
	
	const float maxColor = 1048576.f * 1048576.f * 1048576.f * 1048576.f * 1048576.f; // 2^100
	const float maxFallend = 4294967296.f * 4294967296.f; // 2^64
	if(!(fallend > fallstart) || !(fallend >= 1.f) || !(fallend < maxFallend)
	   || !(falldiffmul > 0.f) || !(falldiffmul <= std::numeric_limits<float>::max())
	   || !(std::abs(rgb255.r) < maxColor) || !(std::abs(rgb255.g) < maxColor) || !(std::abs(rgb255.b) < maxColor)) {
		return std::numeric_limits<float>::quiet_NaN();
	}
	
	return reinterpret<f32, u32>(2u * reinterpret<u32, f32>(fallend) - 0x3f800000u);
}

/*!
 * Per normal, the scale of the back face test of ApplyLight and ApplyTileLights
 *
 * With v = light.pos - position, d2 = dot(v, v) and dn = dot(normal, v) computed in float, the test
 *   dn < -2^-40 && dn * dn > lightBackfaceScale(normal) * d2,   lightBackfaceScale(normal) = 2^-28 * dot(normal, normal)
 * gives |dn| > 2^-14 * |normal| * |v| (up to the relative errors, below 3 * 2^-24, of d2 and dot(normal, normal)).
 * dn itself may suffer cancellation: only its absolute error is bounded, by about 3 * 2^-24 * |normal| * |v|
 * (|dn| > 2^-40 keeps the terms out of the subnormal range for |normal| in [2^-10, 2^10]), about 2^-8.4 of the margin,
 * so dot(normal, v) < -(2^-14 - 2^-22) * |normal| * |v| for the exact values. The original
 * cosangle = dot(normal, normalize(v)) is computed with an error below 2^-20 * |normal|, so it is then strictly
 * negative and the light adds nothing (ApplyLight requires cosangle > 0, ApplyTileLights skips cosangle <= 0).
 * NaN for other normals, and NaN or infinite operands, make the test false.
 */
static float lightBackfaceScale(const Vec3f & normal) {
	
	float n2 = glm::dot(normal, normal);
	if(n2 >= (1.f / 1048576.f) && n2 <= 1048576.f) {
		return n2 * (1.f / 268435456.f);
	}
	
	return std::numeric_limits<float>::quiet_NaN();
}

void RecalcLight(EERIE_LIGHT * el) {
	el->rgb255 = el->rgb * 255.f;
	el->falldiffmul = 1.f / (el->fallend - el->fallstart);
	el->d2Reject = lightRejectDistance2(el->fallstart, el->fallend, el->falldiffmul, el->rgb255);
}

#if ARX_CPU_SELFCHECK

static u64 g_cpuSelfcheckChecks[CpuSelfcheck_KindCount] = { };
static u64 g_cpuSelfcheckMismatches[CpuSelfcheck_KindCount] = { };
static u64 g_cpuSelfcheckFrames = 0;
static s64 g_cpuSelfcheckLastReport = 0;

void cpuSelfcheckRecord(CpuSelfcheckKind kind, bool ok) {
	g_cpuSelfcheckChecks[kind]++;
	if(!ok) {
		g_cpuSelfcheckMismatches[kind]++;
	}
}

static std::string cpuSelfcheckHex(u32 value) {
	char buffer[16];
	std::snprintf(buffer, sizeof(buffer), "%08x", unsigned(value));
	return buffer;
}

static std::string cpuSelfcheckHex(float value) {
	return cpuSelfcheckHex(reinterpret<u32, f32>(value));
}

static std::string cpuSelfcheckHex(const Vec3f & value) {
	return cpuSelfcheckHex(value.x) + "," + cpuSelfcheckHex(value.y) + "," + cpuSelfcheckHex(value.z);
}

//! Checks lightRejectDistance2 against the falloff expressions of ApplyLight / ApplyTileLights for random lights
static void cpuSelfcheckThreshold() {
	
	u32 state = 2463534242u;
	auto random = [&state]() {
		state ^= state << 13;
		state ^= state >> 17;
		state ^= state << 5;
		return state;
	};
	auto randomUnit = [&random]() {
		return float(random() >> 8) * (1.f / 16777216.f);
	};
	
	u64 notTight = 0;
	
	for(size_t i = 0; i < 1000000; i++) {
		
		float fallstart;
		float fallend;
		switch(random() % 4) {
			case 0: { // Game-like lights
				fallend = 1.f + randomUnit() * 4000.f;
				fallstart = fallend * randomUnit();
				break;
			}
			case 1: { // Any bits
				fallend = reinterpret<f32, u32>(random());
				fallstart = reinterpret<f32, u32>(random());
				break;
			}
			case 2: { // Any fallend in [1, 2^64)
				fallend = reinterpret<f32, u32>(0x3f800000u + random() % 0x20000000u);
				fallstart = fallend * randomUnit();
				break;
			}
			default: { // Around 1
				fallend = randomUnit() * 4.f;
				fallstart = fallend - randomUnit();
				break;
			}
		}
		float falldiffmul = 1.f / (fallend - fallstart);
		float d2Reject = lightRejectDistance2(fallstart, fallend, falldiffmul, Color3f(255.f, 127.5f, 0.f));
		
		const float infinity = std::numeric_limits<float>::infinity();
		const float candidates[] = {
			d2Reject,
			std::nextafter(d2Reject, 0.f),
			std::nextafter(d2Reject, infinity),
			reinterpret<f32, u32>(random() % 0x7f800001u),
			fallend * fallend,
			std::nextafter(fallend * fallend, 0.f),
			d2Reject * randomUnit() * 2.f,
			infinity,
		};
		
		for(float d2 : candidates) {
			if(!(d2 >= 0.f)) {
				continue;
			}
			bool rejected = (d2 >= d2Reject);
			float distance = ffsqrt(d2);
			bool addsNothing = !(distance <= fallstart) && (fallend - distance) * falldiffmul <= 0.f;
			bool ok = !rejected || addsNothing;
			cpuSelfcheckRecord(CpuSelfcheck_Threshold, ok);
			if(!ok) {
				LogWarning << "d2Reject mismatch: d2 " << cpuSelfcheckHex(d2) << " d2Reject " << cpuSelfcheckHex(d2Reject)
				           << " fallstart " << cpuSelfcheckHex(fallstart) << " fallend " << cpuSelfcheckHex(fallend)
				           << " falldiffmul " << cpuSelfcheckHex(falldiffmul);
			}
			if(!rejected && d2 >= 1.f && !std::isnan(d2Reject) && distance >= fallend) {
				notTight++; // Not an error, only a missed reject
			}
		}
		
	}
	
	LogInfo << "CPU selfcheck: d2Reject checks " << g_cpuSelfcheckChecks[CpuSelfcheck_Threshold] << ", mismatches "
	        << g_cpuSelfcheckMismatches[CpuSelfcheck_Threshold] << ", missed rejects " << notTight;
	
}

//! Set by PrecalcDynamicLighting, cleared by the next UpdateLlights (after the tile lights of the frame)
static bool g_cpuSelfcheckTorchPending = false;

/*!
 * With the environment variable ARX_SELFCHECK_TORCH set, emulates a torch in hand as ManageTorch does: a light at the
 * player with a fall off that changes every frame, between the tile lighting and the entity lighting (so after
 * RecalcLight, as ManageTorch after ARX_SCENE_Update)
 */
static void cpuSelfcheckTorch() {
	
	static const bool enabled = (std::getenv("ARX_SELFCHECK_TORCH") != nullptr);
	if(!enabled || !g_cpuSelfcheckTorchPending) {
		return;
	}
	g_cpuSelfcheckTorchPending = false;
	
	static u32 state = 88675123u;
	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;
	float rr = float(state >> 8) * (1.f / 16777216.f);
	
	EERIE_LIGHT * el = lightHandleGet(torchLightHandle);
	el->pos = player.pos;
	el->intensity = 1.6f;
	el->fallstart = 280.f + rr * 20.f;
	el->fallend = el->fallstart + 280.f;
	el->m_exists = true;
	el->rgb = Color3f(1.f, 0.8f, 0.6f) - Color3f(rr, rr, rr) * Color3f(0.1f, 0.1f, 0.1f);
	el->duration = 0;
	el->extras = 0;
	
}

static void cpuSelfcheckFrame() {
	
	if(g_cpuSelfcheckFrames == 0) {
		cpuSelfcheckThreshold();
	}
	g_cpuSelfcheckFrames++;
	
	s64 now = toMsi(platform::getTime());
	if(now - g_cpuSelfcheckLastReport < 10000) {
		return;
	}
	g_cpuSelfcheckLastReport = now;
	
	const char * names[CpuSelfcheck_KindCount] = {
		"ApplyLight verts", "Cedric drawn colors", "tile light lists", "ApplyTileLights verts",
		"GetColorz ApplyTileLights verts", "UpdateLlights calls", "d2Reject",
	};
	u64 mismatches = 0;
	std::string counts;
	for(size_t kind = 0; kind < CpuSelfcheck_KindCount; kind++) {
		counts += std::string(", ") + names[kind] + " " + std::to_string(g_cpuSelfcheckChecks[kind]) + "/"
		          + std::to_string(g_cpuSelfcheckMismatches[kind]);
		mismatches += g_cpuSelfcheckMismatches[kind];
	}
	LogInfo << "CPU selfcheck (checks/mismatches): frames " << g_cpuSelfcheckFrames << counts << ", total mismatches "
	        << mismatches;
	
}

#endif // ARX_CPU_SELFCHECK

void EERIE_LIGHT_GlobalInit() {
	
	for(EERIE_LIGHT & light : g_staticLights) {
		if(EERIE_LIGHT * dynLight = lightHandleGet(light.m_ignitionLightHandle)) {
			dynLight->m_exists = false;
		}
		if(light.m_damage) {
			DamageRequestEnd(light.m_damage);
			light.m_damage = { };
		}
	}
	
	g_culledStaticLightsCount = 0;
	g_staticLights.clear();
	
}

static void ComputeLight2DPos(EERIE_LIGHT * _pL) {
	
	Vec4f p = worldToClipSpace(_pL->pos);
	if(p.w <= 0.f) {
		return;
	}
	
	Vec3f pos2d = Vec3f(p) / p.w;
	
	if(pos2d.z > 0.f && pos2d.z < 1000.f) {
		float siz = 50;
		float fMaxdist = player.m_telekinesis ? 850 : 300;
		
		float t = siz * (1.0f - 1.0f * p.w / fMaxdist) + 10;

		_pL->m_screenRect = Rectf(pos2d.x - t, pos2d.y - t, pos2d.x + t, pos2d.y + t);
	}
}

void TreatBackgroundDynlights() {
	
	ARX_PROFILE_FUNC();
	
	for(EERIE_LIGHT & light : g_staticLights) {
		
		if(!(light.extras & EXTRAS_SEMIDYNAMIC)) {
			continue;
		}
		
		float fMaxdist = player.m_telekinesis ? 850 : 300;
		
		if(!fartherThan(light.pos, g_camera->m_pos, fMaxdist)) {
			ComputeLight2DPos(&light);
		} else {
			light.m_screenRect = Rectf(1, 0, -1, 0); // Intentionally invalid
		}
		
		if(!light.m_ignitionStatus) {
			
			// Just extinguished
			if(EERIE_LIGHT * dynLight = lightHandleGet(light.m_ignitionLightHandle)) {
				dynLight->m_exists = false;
				light.m_ignitionLightHandle = { };
				for(Entity & marker : entities(IO_MARKER)) {
					if(!fartherThan(light.pos, GetItemWorldPosition(&marker), 300.f)) {
						SendIOScriptEvent(nullptr, &marker, SM_CUSTOM, "douse");
					}
				}
			}
			
		} else {
			
			// Just lit
			if(!lightHandleGet(light.m_ignitionLightHandle)) {
				for(Entity & marker : entities(IO_MARKER)) {
					if(!fartherThan(light.pos, GetItemWorldPosition(&marker), 300.f)) {
						SendIOScriptEvent(nullptr, &marker, SM_CUSTOM, "fire");
					}
				}
				light.m_ignitionLightHandle = GetFreeDynLight();
			}
			
			EERIE_LIGHT * dynamicLight = lightHandleGet(light.m_ignitionLightHandle);
			if(dynamicLight) {
				dynamicLight->pos          = light.pos;
				dynamicLight->fallstart    = light.fallstart;
				dynamicLight->fallend      = light.fallend;
				dynamicLight->m_isIgnitionLight  = true;
				dynamicLight->intensity    = light.intensity;
				dynamicLight->ex_flaresize = light.ex_flaresize;
				dynamicLight->extras       = light.extras;
				dynamicLight->duration     = GameDuration::max();
				
				dynamicLight->rgb = light.rgb - light.rgb * light.ex_flicker * randomColor3f() * 0.5f;
				
				dynamicLight->rgb = componentwise_max(dynamicLight->rgb, Color3f::black);
				RecalcLight(dynamicLight);
				
				// The walls may take the colour without the flicker (g_steadyWallLight)
				dynamicLight->m_steadyWall = true;
				dynamicLight->rgbSteady255 = componentwise_max(light.rgb, Color3f::black) * 255.f;
				dynamicLight->d2RejectSteady = lightRejectDistance2(dynamicLight->fallstart, dynamicLight->fallend,
				                                                    dynamicLight->falldiffmul,
				                                                    dynamicLight->rgbSteady255);
			}
			
		}
		
	}
	
	for(EERIE_LIGHT & light : g_dynamicLights) {
		
		if(!light.m_exists || light.duration == 0 || g_gameTime.now() - light.creationTime < light.duration) {
			continue;
		}
		
		float sub = g_gameTime.lastFrameDuration() / 1s;
		light.rgb.r = std::max(light.rgb.r - sub, 0.f);
		light.rgb.g = std::max(light.rgb.g - sub, 0.f);
		light.rgb.b = std::max(light.rgb.b - sub, 0.f);
		
		if(light.rgb == Color3f::black) {
			light.m_exists = false;
			light.duration = 0;
		}
		
	}
	
}

void PrecalcDynamicLighting(const Vec3f & camPos, float camDepth) {
	
	ARX_PROFILE_FUNC();
	
	// The totals of the previous frame
	ARX_PROFILE_COUNT("ComputeTileLights lights", g_profileTileLights);
	ARX_PROFILE_COUNT("ApplyTileLights verts", g_profileTileLightsVerts);
	ARX_PROFILE_COUNT("ApplyLight lights kept", g_profileLightsKept);
	ARX_PROFILE_COUNT("ApplyLight lights pruned", g_profileLightsPruned);
	g_profileTileLights = 0;
	g_profileTileLightsVerts = 0;
	g_profileLightsKept = 0;
	g_profileLightsPruned = 0;
	
	#if ARX_CPU_SELFCHECK
	// GetColorz is called by the player movement before ARX_SCENE_Update, here also when the player does not move
	if(g_tiles) {
		GetColorz(Vec3f(player.pos.x, player.pos.y + 90, player.pos.z));
	}
	#endif
	
	g_culledDynamicLightsCount = 0;
	
	for(EERIE_LIGHT & light : g_dynamicLights) {
		if(light.m_exists && light.rgb != Color3f::black) {
			light.m_isVisible = closerThan(light.pos, camPos, camDepth + light.fallend);
			if(light.m_isVisible) {
				RecalcLight(&light);
				arx_assert(g_culledDynamicLightsCount < std::size(g_culledDynamicLights));
				g_culledDynamicLights[g_culledDynamicLightsCount++] = &light;
			}
		}
	}
	
	// The tile light lists are kept while the same lights are culled in the same order, at the same positions
	// and with the same fall end (nothing changes these before ARX_SCENE_Update builds the lists)
	bool sameLights = (g_culledDynamicLightsCount == g_tileLightsKeysCount);
	for(size_t i = 0; i < g_culledDynamicLightsCount; i++) {
		const EERIE_LIGHT & light = *g_culledDynamicLights[i];
		TileLightsKey & key = g_tileLightsKeys[i];
		if(key.light != &light || !sameLightBits(key.pos, light.pos) || !sameLightBits(key.fallend, light.fallend)) {
			sameLights = false;
			key.light = &light;
			key.pos = light.pos;
			key.fallend = light.fallend;
		}
	}
	g_tileLightsKeysCount = g_culledDynamicLightsCount;
	if(!sameLights) {
		g_tileLightsGeneration++;
		if(g_tileLightsGeneration == 0) {
			g_tileLightsGeneration = 1;
		}
	}
	
	#if ARX_CPU_SELFCHECK
	cpuSelfcheckFrame();
	g_cpuSelfcheckTorchPending = true;
	#endif
	
}

void PrecalcIOLighting(const Vec3f & pos, float radius) {
	
	ARX_PROFILE_FUNC();
	
	g_culledStaticLightsCount = 0;
	
	for(EERIE_LIGHT & light : g_staticLights) {
		
		arx_assert(light.m_exists);
		
		if(light.m_ignitionStatus && !(light.extras & EXTRAS_SEMIDYNAMIC)
		   && light.pos.x >= pos.x - radius && light.pos.x <= pos.x + radius
		   && light.pos.z >= pos.z - radius && light.pos.z <= pos.z + radius) {
			RecalcLight(&light);
			g_culledStaticLights[g_culledStaticLightsCount] = &light;
			g_culledStaticLightsCount++;
			if(g_culledStaticLightsCount >= g_dynamicLightsMax) {
				g_culledStaticLightsCount--;
			}
		}
		
	}
	
}

static bool lightHandleIsValid(LightHandle lightHandle) {
	return lightHandle && size_t(lightHandle) < g_dynamicLights.size() &&
	       g_dynamicLights[lightHandle].m_exists;
}

EERIE_LIGHT * lightHandleGet(LightHandle lightHandle) {
	if(lightHandleIsValid(lightHandle) || lightHandle == torchLightHandle) {
		return &g_dynamicLights[lightHandle];
	} else {
		return nullptr;
	}
}

void lightHandleDestroy(LightHandle & handle) {
	
	if(EERIE_LIGHT * light = lightHandleGet(handle)) {
		light->m_exists = false;
	}
	
	handle = { };
	
}

void endLightDelayed(LightHandle handle, GameDuration delay) {
	
	if(EERIE_LIGHT * light = lightHandleGet(handle)) {
		light->duration = delay;
		light->creationTime = g_gameTime.now();
	}
	
}

void resetDynLights() {
	for(EERIE_LIGHT & light : g_dynamicLights) {
		light.m_exists = false;
	}
}


LightHandle GetFreeDynLight() {
	
	for(LightHandle handle : g_dynamicLights.handles(1)) {
		EERIE_LIGHT & light = g_dynamicLights[handle];
		if(!light.m_exists) {
			light.m_exists = true;
			light.m_isIgnitionLight = false;
			light.m_steadyWall = false;
			light.intensity = 1.3f;
			light.m_isVisible = true;
			light.creationTime = g_gameTime.now();
			light.duration = 0;
			light.extras = 0;
			light.m_storedFlameTime.reset();
			return handle;
		}
	}
	
	return { };
}

EERIE_LIGHT * dynLightCreate(LightHandle & handle) {
	if(!lightHandleGet(handle)) {
		handle = GetFreeDynLight();
	}
	
	return lightHandleGet(handle);
}

EERIE_LIGHT * dynLightCreate() {
	LightHandle handle = GetFreeDynLight();
	return lightHandleGet(handle);
}

void ClearDynLights() {
	
	for(EERIE_LIGHT & light : g_dynamicLights) {
		light.m_exists = false;
	}
	
	for(EERIE_LIGHT & light : g_staticLights) {
		light.m_ignitionLightHandle = { };
	}
	
	g_culledDynamicLightsCount = 0;
	g_culledStaticLightsCount = 0;
	
}

static size_t MAX_LLIGHTS = llightsSize;

// Inserts Light in the List of Nearest Lights
static void Insertllight(std::array<EERIE_LIGHT *, llightsSize> & llights,
                         std::array<float, llightsSize> & values,
                         EERIE_LIGHT * el,
                         const Vec3f & pos,
                         bool forPlayerColor
) {
	if(!el)
		return;
	
	float dist = glm::distance(el->pos, pos);
	
	if(forPlayerColor) {
		if(el->fallstart <= 10.f || el->fallend <= 100.f) {
			return;
		}
		dist -= el->fallstart;
	}
	
	float threshold = el->fallend + 560.f;
	if(dist > threshold) {
		return;
	}
	
	float val = dist - el->fallend;
	if(val < 0) {
		val = 0;
	}
	
	for(size_t i = 0; i < MAX_LLIGHTS; i++) {
		if(!llights[i]) {
			llights[i] = el;
			values[i] = val;
			return;
		} else if(val <= values[i]) { // Inserts light at the right place
			for(size_t j = MAX_LLIGHTS - 1; j > i; j--) {
				if(llights[j - 1]) {
					llights[j] = llights[j - 1];
					values[j] = values[j - 1];
				}
			}
			llights[i] = el;
			values[i] = val;
			return;
		}
	}
	
}

void setMaxLLights(size_t count) {
	MAX_LLIGHTS = glm::clamp(count, size_t(6), llightsSize);
}

/*!
 * True only when Insertllight(…, &el, pos, false) returns before inserting, i.e. glm::distance(el.pos, pos) > threshold
 *
 * arx::distance2(el.pos, pos) is the dot product glm::distance takes the square root of. For threshold >= 1,
 * d2 > threshold² * (1 + 2^-16) computed in float gives sqrt(d2) > threshold * (1 + 2^-17 - 2^-23), so the rounded
 * square root is above threshold. An infinite or NaN threshold never passes.
 */
static bool lightBeyondInsertThreshold(const EERIE_LIGHT & el, const Vec3f & pos) {
	float threshold = el.fallend + 560.f;
	float d2 = arx::distance2(el.pos, pos);
	return threshold >= 1.f && d2 > threshold * threshold * (1.f + 1.f / 65536.f);
}

static bool lightVisibleAt(const Vec3f & pos, const Vec3f & lightPos) {
	if(!portGameplay()) {
		return true; // The original lights through walls
	}
	RaycastResult obstruction = raycastScene(pos, lightPos, POLY_WATER | POLY_TRANS | POLY_NOCOL);
	// Fixtures can sit a few units inside the wall they are mounted on.
	return !obstruction || !fartherThan(obstruction.pos, lightPos, 8.f);
}

void UpdateLlights(ShaderLight lights[], size_t & lightsCount, const Vec3f pos, bool forPlayerColor) {
	
	ARX_PROFILE_FUNC();
	
	#if ARX_CPU_SELFCHECK
	cpuSelfcheckTorch();
	#endif
	
	std::array<EERIE_LIGHT *, llightsSize> llights;
	llights.fill(nullptr);
	std::array<float, llightsSize> values;
	values.fill(999999999.f);
	
	// The far lights are skipped without the square root of Insertllight (exact, see lightBeyondInsertThreshold)
	for(size_t i = 0; i < g_culledStaticLightsCount; i++) {
		EERIE_LIGHT * el = g_culledStaticLights[i];
		if(forPlayerColor && portGameplay() && el && (fartherThan(pos, el->pos, el->fallend) || !lightVisibleAt(pos, el->pos))) continue;
		if(!forPlayerColor && el && lightBeyondInsertThreshold(*el, pos)) {
			continue;
		}
		Insertllight(llights, values, el, pos, forPlayerColor);
	}

	for(size_t i = 0; i < g_culledDynamicLightsCount; i++) {
		EERIE_LIGHT * el = g_culledDynamicLights[i];
		if(forPlayerColor && portGameplay() && el && (fartherThan(pos, el->pos, el->fallend) || !lightVisibleAt(pos, el->pos))) continue;
		if(!forPlayerColor && el && lightBeyondInsertThreshold(*el, pos)) {
			continue;
		}
		Insertllight(llights, values, el, pos, forPlayerColor);
	}
	
	#if ARX_CPU_SELFCHECK
	if(!forPlayerColor) {
		std::array<EERIE_LIGHT *, llightsSize> referenceLights;
		referenceLights.fill(nullptr);
		std::array<float, llightsSize> referenceValues;
		referenceValues.fill(999999999.f);
		for(size_t i = 0; i < g_culledStaticLightsCount; i++) {
			Insertllight(referenceLights, referenceValues, g_culledStaticLights[i], pos, forPlayerColor);
		}
		for(size_t i = 0; i < g_culledDynamicLightsCount; i++) {
			Insertllight(referenceLights, referenceValues, g_culledDynamicLights[i], pos, forPlayerColor);
		}
		bool ok = (referenceLights == llights)
		          && std::memcmp(referenceValues.data(), values.data(), sizeof(values)) == 0;
		cpuSelfcheckRecord(CpuSelfcheck_Llights, ok);
		if(!ok) {
			LogWarning << "UpdateLlights selection mismatch at " << cpuSelfcheckHex(pos);
		}
	}
	#endif
	
	lightsCount = 0;
	for(size_t i = 0; i < MAX_LLIGHTS; i++) {
		if(llights[i]) {
			EERIE_LIGHT * el = llights[i];
			ShaderLight & sl = lights[i];
			
			sl.pos = el->pos;
			sl.fallstart = el->fallstart;
			sl.fallend = el->fallend;
			sl.falldiffmul = el->falldiffmul;
			sl.intensity = el->intensity;
			sl.rgb = el->rgb;
			sl.rgb255 = el->rgb255;
			sl.intensityFactor = sl.intensity * GLOBAL_LIGHT_FACTOR;
			sl.d2Reject = lightRejectDistance2(sl.fallstart, sl.fallend, sl.falldiffmul, sl.rgb255);
			
			lightsCount = i + 1;
		} else {
			break;
		}
	}
}

static void fillTileLightsBruteForce(Vec2f tileCenter, std::vector<EERIE_LIGHT *> & tileLights) {
	
	for(size_t i = 0; i < g_culledDynamicLightsCount; i++) {
		EERIE_LIGHT * light = g_culledDynamicLights[i];
		if(closerThan(tileCenter, getXZ(light->pos), light->fallend + 60.f)) {
			tileLights.push_back(light);
		}
	}
	
}

//! A tile index from a floored coordinate / tile size, clamped to the tiles
static s16 tileLightsTileIndex(float index, s16 tileCount) {
	return s16(glm::clamp(index, 0.f, float(tileCount - 1)));
}

/*!
 * Builds the tile light buckets for the culled dynamic lights
 *
 * fillTileLights keeps a light for a tile when distance2(tile center, pos) < r2 (closerThan): then, per axis, the
 * exact |center - pos| is below |d| * (1 + 2^-21), d = fallend + 60. The tile centers are at index * size + size / 2,
 * so the tile index is in [floor((pos - |d|) / size) - 1, floor((pos + |d|) / size) + 1], with half a tile of margin.
 * Every cell with a tile in that range gets the light, in culled order: the bucket of the cell of a tile holds all the
 * lights the brute force loop can keep for it, in the same order.
 */
static void buildTileLightsBuckets() {
	
	ARX_PROFILE_FUNC();
	
	struct CellRange {
		size_t x0;
		size_t x1;
		size_t z0;
		size_t z1;
	};
	static CellRange ranges[g_dynamicLightsMax];
	static u32 cursor[g_tileLightsCells];
	
	std::fill(std::begin(g_tileLightsBucketStart), std::end(g_tileLightsBucketStart), 0u);
	
	for(size_t i = 0; i < g_culledDynamicLightsCount; i++) {
		
		const EERIE_LIGHT & light = *g_culledDynamicLights[i];
		CellRange & range = ranges[i];
		range = { 1, 0, 1, 0 };
		
		Vec2f pos = getXZ(light.pos);
		float d = light.fallend + 60.f;
		float r2 = d * d;
		if(!(r2 > 0.f) || !std::isfinite(pos.x) || !std::isfinite(pos.y)) {
			// distance2 < r2 is false for every tile: NaN, distance2 >= 0 >= r2, or infinite distance2
			continue;
		}
		
		float radius = std::abs(d);
		if(radius <= 1e6f) {
			s16 x0 = tileLightsTileIndex(std::floor((pos.x - radius) / g_backgroundTileSize.x) - 1.f, MAX_BKGX);
			s16 x1 = tileLightsTileIndex(std::floor((pos.x + radius) / g_backgroundTileSize.x) + 1.f, MAX_BKGX);
			s16 z0 = tileLightsTileIndex(std::floor((pos.y - radius) / g_backgroundTileSize.y) - 1.f, MAX_BKGZ);
			s16 z1 = tileLightsTileIndex(std::floor((pos.y + radius) / g_backgroundTileSize.y) + 1.f, MAX_BKGZ);
			range = { size_t(x0 / g_tileLightsCellTiles), size_t(x1 / g_tileLightsCellTiles),
			          size_t(z0 / g_tileLightsCellTiles), size_t(z1 / g_tileLightsCellTiles) };
		} else {
			range = { 0, g_tileLightsCellsX - 1, 0, g_tileLightsCellsZ - 1 };
		}
		
		for(size_t x = range.x0; x <= range.x1; x++) {
			for(size_t z = range.z0; z <= range.z1; z++) {
				g_tileLightsBucketStart[x * g_tileLightsCellsZ + z + 1]++;
			}
		}
		
	}
	
	for(size_t cell = 0; cell < g_tileLightsCells; cell++) {
		g_tileLightsBucketStart[cell + 1] += g_tileLightsBucketStart[cell];
		cursor[cell] = g_tileLightsBucketStart[cell];
	}
	
	g_tileLightsBucketEntries.resize(g_tileLightsBucketStart[g_tileLightsCells]);
	
	for(size_t i = 0; i < g_culledDynamicLightsCount; i++) {
		
		const CellRange & range = ranges[i];
		if(range.x0 > range.x1) {
			continue;
		}
		
		EERIE_LIGHT * light = g_culledDynamicLights[i];
		float d = light->fallend + 60.f;
		TileLightsBucketEntry entry = { light, getXZ(light->pos), d * d };
		
		for(size_t x = range.x0; x <= range.x1; x++) {
			for(size_t z = range.z0; z <= range.z1; z++) {
				g_tileLightsBucketEntries[cursor[x * g_tileLightsCellsZ + z]++] = entry;
			}
		}
		
	}
	
	ARX_PROFILE_COUNT("Tile light bucket entries", g_tileLightsBucketEntries.size());
	
}

/*!
 * Builds the light list of a tile: the culled dynamic lights whose fallend + 60 reaches the tile center, in culled order
 *
 * With useBuckets, the candidates come from the tile light buckets, built from the culled lights of
 * g_tileLightsGeneration: only for ComputeTileLights, while the lights are as PrecalcDynamicLighting saw them.
 */
static void fillTileLights(Vec2s index, bool useBuckets) {
	
	auto tile = g_tiles->get(index);
	
	std::vector<EERIE_LIGHT *> & tileLights = tile.lights();
	tileLights.clear();
	
	Vec2f tileCenter = tile.center();
	
	if(useBuckets) {
		
		if(g_tileLightsBucketsGeneration != g_tileLightsGeneration) {
			buildTileLightsBuckets();
			g_tileLightsBucketsGeneration = g_tileLightsGeneration;
		}
		
		size_t cell = size_t(index.x / g_tileLightsCellTiles) * g_tileLightsCellsZ
		              + size_t(index.y / g_tileLightsCellTiles);
		for(u32 i = g_tileLightsBucketStart[cell]; i != g_tileLightsBucketStart[cell + 1]; i++) {
			const TileLightsBucketEntry & entry = g_tileLightsBucketEntries[i];
			// The test of closerThan(tileCenter, getXZ(light->pos), light->fallend + 60.f) with the same operands
			if(arx::distance2(tileCenter, entry.pos) < entry.r2) {
				tileLights.push_back(entry.light);
			}
		}
		
		#if ARX_CPU_SELFCHECK
		static std::vector<EERIE_LIGHT *> referenceLights;
		referenceLights.clear();
		fillTileLightsBruteForce(tileCenter, referenceLights);
		bool ok = (referenceLights == tileLights);
		cpuSelfcheckRecord(CpuSelfcheck_TileLights, ok);
		if(!ok) {
			LogWarning << "Tile lights mismatch for tile " << index.x << "," << index.y << ": " << tileLights.size()
			           << " lights instead of " << referenceLights.size();
		}
		#endif
		
	} else {
		fillTileLightsBruteForce(tileCenter, tileLights);
	}
	
	g_profileTileLights += u32(tileLights.size());
	
}

void ComputeTileLights(Vec2s index) {
	
	auto tile = g_tiles->get(index);
	if(tile.lightsGeneration() == g_tileLightsGeneration) {
		return; // The list was built from the same culled lights
	}
	
	fillTileLights(index, true);
	tile.lightsGeneration() = g_tileLightsGeneration;
	
}

void ClearTileLights() {
	
	for(auto tile : g_tiles->tiles()) {
		tile.lights().clear();
		tile.lightsGeneration() = 0;
	}
	
}

template <bool LightsRecalculated>
static void applyTileLights(const EERIEPOLY * ep, Vec2s index, ColorRGBA colors[4],
                            const std::vector<EERIE_LIGHT *> * filteredLights = nullptr);

float GetEnvironmentalLight(const Vec3f & pos, const std::vector<LightHandle> & ignored) {

	// Read original baked colors, never the dynamically lit tile colors. Sampling an NPC's
	// own torch would otherwise make it alternate between equipping and extinguishing it.
	float ambient = 0.f;
	if(const EERIEPOLY * floor = CheckInPoly(pos)) {
		size_t count = (floor->type & POLY_QUAD) ? 4 : 3;
		for(size_t i = 0; i < count; ++i) {
			Color color = Color::fromRGBA(floor->v[i].color);
			ambient += (float(color.r) + float(color.g) + float(color.b)) / (3.f * float(count));
		}
	}
	float dynamic = 0.f;
	for(LightHandle handle : g_dynamicLights.handles()) {
		const EERIE_LIGHT & light = g_dynamicLights[handle];
		if(!light.m_exists || std::find(ignored.begin(), ignored.end(), handle) != ignored.end()) continue;
		float distance = fdist(pos, light.pos);
		if(distance >= light.fallend) continue;
		float falloff = distance <= light.fallstart ? 1.f
		              : (light.fallend - distance) / (light.fallend - light.fallstart);
		float brightness = (light.rgb.r + light.rgb.g + light.rgb.b) / 3.f;
		float contribution = brightness * light.intensity * GLOBAL_LIGHT_FACTOR * 102.f * falloff;
		if(contribution <= std::max(ambient, dynamic)) continue;
		// A fire behind a wall must not convince the NPC that this corridor is lit.
		if(!lightVisibleAt(pos, light.pos)) continue;
		dynamic = contribution;
	}
	return std::min(255.f, std::max(ambient, dynamic));
}

float GetCarriedTorchLightAt(const Vec3f & pos, const Vec3f & torchPos) {
	// ManageIgnition_2 with ignition=25: intensity 2.5, fallstart 250, fallend 625.
	float distance = fdist(pos, torchPos);
	if(distance >= 625.f || !lightVisibleAt(pos, torchPos)) return 0.f;
	float falloff = distance <= 250.f ? 1.f : (625.f - distance) / 375.f;
	return 0.7f * 2.5f * GLOBAL_LIGHT_FACTOR * 102.f * falloff;
}

float GetColorz(const Vec3f & pos) {

	ShaderLight lights[llightsSize];
	size_t lightsCount;
	UpdateLlights(lights, lightsCount, pos, true);
	
	Color3f ff = Color3f(0.f, 0.f, 0.f);
	
	for(size_t k = 0; k < lightsCount; k++) {
		const ShaderLight & light = lights[k];
		
		float dd = fdist(light.pos, pos);
		
		if(dd < light.fallend) {
			float dc;
			
			if(dd <= light.fallstart) {
				dc = light.intensity * GLOBAL_LIGHT_FACTOR;
			} else {
				float p = ((light.fallend - dd) * light.falldiffmul);
				
				if(p <= 0.f)
					dc = 0.f;
				else
					dc = p * light.intensity * GLOBAL_LIGHT_FACTOR;
			}
			
			dc *= 0.4f * 255.f;
			ff.r = std::max(ff.r, light.rgb.r * dc);
			ff.g = std::max(ff.g, light.rgb.g * dc);
			ff.b = std::max(ff.b, light.rgb.b * dc);
		}
	}
	
	float needy;
	EERIEPOLY * ep = CheckInPoly(pos, &needy);
	if(ep != nullptr) {
		Color3f _ff = Color3f(0.f, 0.f, 0.f);
		
		size_t to = (ep->type & POLY_QUAD) ? 4 : 3;
		float div = 1.f / float(to);
		
		// The light baked into the level outside of the tiles (applyTileLights without lights)
		ColorRGBA colors[4] = { ep->v[0].color, ep->v[1].color, ep->v[2].color, ep->v[3].color };
		if(auto tile = g_tiles->getTile(ep->center())) {
			if(!tile.active()) {
				// Called outside of ARX_SCENE_Update: the lights may have moved since PrecalcDynamicLighting,
				// so the list is built now and not marked as built for the current culled lights
				fillTileLights(tile, false);
				tile.lightsGeneration() = 0;
			}
			// The lights may also have changed since RecalcLight (ManageTorch): d2Reject is recomputed
			std::vector<EERIE_LIGHT *> visibleLights;
			visibleLights.reserve(tile.lights().size());
			for(EERIE_LIGHT * light : tile.lights()) {
				if(lightVisibleAt(pos, light->pos)) visibleLights.push_back(light);
			}
			applyTileLights<false>(ep, tile, colors, &visibleLights);
		}
		
		for(size_t i = 0; i < to; i++) {
			Color col = Color::fromRGBA(colors[i]);
			_ff.r += float(col.r);
			_ff.g += float(col.g);
			_ff.b += float(col.b);
		}
		
		_ff.r *= div;
		_ff.g *= div;
		_ff.b *= div;
		float ratio, ratio2;
		ratio = glm::abs(needy - pos.y) * (1.0f / 300);
		ratio = (1.f - ratio);
		ratio2 = 1.f - ratio;
		ff.r = ff.r * ratio2 + _ff.r * ratio;
		ff.g = ff.g * ratio2 + _ff.g * ratio;
		ff.b = ff.b * ratio2 + _ff.b * ratio;
	}
	
	return (std::min(ff.r, 255.f) + std::min(ff.g, 255.f) + std::min(ff.b, 255.f)) * (1.f / 3);
}

ColorRGBA ApplyLight(ShaderLight lights[], size_t lightsCount, const Vec3f & position,
                     const Vec3f & normal, const ColorMod & colorMod, float materialDiffuse) {
	
	Color3f tempColor = colorMod.ambientColor;
	
	const float backfaceScale = lightBackfaceScale(normal);
	
	// Dynamic lights
	for(size_t l = 0; l != lightsCount; l++) {
		const ShaderLight & light = lights[l];
		
		// Exact early outs for lights that add nothing, see lightRejectDistance2 and lightBackfaceScale
		Vec3f v = light.pos - position; // The vector of glm::normalize and of fdist(position, light.pos)
		float d2 = glm::dot(v, v);
		if(d2 >= light.d2Reject) {
			continue;
		}
		float dn = glm::dot(normal, v);
		if(dn < -(1.f / 1099511627776.f) && dn * dn > backfaceScale * d2) {
			continue;
		}
		
		Vec3f vLight = v * (1.f / std::sqrt(d2)); // glm::normalize(v): v * inversesqrt(dot(v, v))
		
		float cosangle = glm::dot(normal, vLight);
		
		// If light visible
		if(cosangle > 0.f) {
			float distance = ffsqrt(d2); // fdist(position, light.pos)
			
			// Evaluate its intensity depending on the distance Light<->Object
			if(distance <= light.fallstart) {
				cosangle *= light.intensityFactor;
			} else {
				float p = ((light.fallend - distance) * light.falldiffmul);
				
				if(p <= 0.f)
					cosangle = 0.f;
				else
					cosangle *= p * light.intensityFactor;
			}
			
			cosangle *= materialDiffuse;

			tempColor += light.rgb255 * cosangle;
		}
	}

	tempColor *= colorMod.factor;
	tempColor += colorMod.term;

	u8 ir = clipByte255(int(tempColor.r));
	u8 ig = clipByte255(int(tempColor.g));
	u8 ib = clipByte255(int(tempColor.b));

	return Color(ir, ig, ib).toRGBA();
}

/*
 * For a position p in the box and a light at L, per axis the box distance computed here is at most |L - p| computed
 * in float (rounding is monotonic: |L.x - p.x| >= boxMin.x - L.x when L.x < boxMin.x <= p.x), so its squares and
 * their sum (same order as glm::dot) are at most d2 = dot(L - p, L - p) of ApplyLight. The 2^-17 relative margin
 * also covers a fused multiply-add in one of the sums. Then d2 >= boxD2 >= d2Reject and ApplyLight skips the light
 * for every position in the box: removing it from the list gives the same color.
 */
size_t pruneLightsForBox(const ShaderLight lights[], size_t lightsCount, const Vec3f & boxMin, const Vec3f & boxMax,
                         ShaderLight kept[]) {
	
	size_t keptCount = 0;
	
	for(size_t l = 0; l != lightsCount; l++) {
		const ShaderLight & light = lights[l];
		float dx = std::max(std::max(boxMin.x - light.pos.x, light.pos.x - boxMax.x), 0.f);
		float dy = std::max(std::max(boxMin.y - light.pos.y, light.pos.y - boxMax.y), 0.f);
		float dz = std::max(std::max(boxMin.z - light.pos.z, light.pos.z - boxMax.z), 0.f);
		float boxD2 = dx * dx + dy * dy + dz * dz;
		if(boxD2 * (1.f - 1.f / 131072.f) >= light.d2Reject) {
			continue;
		}
		kept[keptCount++] = light;
	}
	
	g_profileLightsKept += u32(keptCount);
	g_profileLightsPruned += u32(lightsCount - keptCount);
	
	return keptCount;
}

#if ARX_CPU_SELFCHECK

ColorRGBA ApplyLightReference(const ShaderLight lights[], size_t lightsCount, const Vec3f & position,
                              const Vec3f & normal, const ColorMod & colorMod, float materialDiffuse) {
	
	Color3f tempColor = colorMod.ambientColor;
	
	// Dynamic lights
	for(size_t l = 0; l != lightsCount; l++) {
		const ShaderLight & light = lights[l];
		
		Vec3f vLight = glm::normalize(light.pos - position);
		
		float cosangle = glm::dot(normal, vLight);
		
		// If light visible
		if(cosangle > 0.f) {
			float distance = fdist(position, light.pos);
			
			// Evaluate its intensity depending on the distance Light<->Object
			if(distance <= light.fallstart) {
				cosangle *= light.intensity * GLOBAL_LIGHT_FACTOR;
			} else {
				float p = ((light.fallend - distance) * light.falldiffmul);
				
				if(p <= 0.f)
					cosangle = 0.f;
				else
					cosangle *= p * (light.intensity * GLOBAL_LIGHT_FACTOR);
			}
			
			cosangle *= materialDiffuse;

			tempColor += light.rgb255 * cosangle;
		}
	}

	tempColor *= colorMod.factor;
	tempColor += colorMod.term;

	u8 ir = clipByte255(int(tempColor.r));
	u8 ig = clipByte255(int(tempColor.g));
	u8 ib = clipByte255(int(tempColor.b));

	return Color(ir, ig, ib).toRGBA();
}

void cpuSelfcheckApplyLight(const ShaderLight lights[], size_t lightsCount, const Vec3f & position,
                            const Vec3f & normal, const ColorMod & colorMod, float materialDiffuse, ColorRGBA color) {
	
	ColorRGBA reference = ApplyLightReference(lights, lightsCount, position, normal, colorMod, materialDiffuse);
	bool ok = (reference == color);
	cpuSelfcheckRecord(CpuSelfcheck_ApplyLight, ok);
	if(!ok) {
		LogWarning << "ApplyLight mismatch: " << cpuSelfcheckHex(color.t) << " instead of " << cpuSelfcheckHex(reference.t)
		           << " at position " << cpuSelfcheckHex(position) << " normal " << cpuSelfcheckHex(normal)
		           << " diffuse " << cpuSelfcheckHex(materialDiffuse);
		for(size_t l = 0; l != lightsCount; l++) {
			const ShaderLight & light = lights[l];
			LogWarning << "  light " << l << ": pos " << cpuSelfcheckHex(light.pos)
			           << " fallstart " << cpuSelfcheckHex(light.fallstart) << " fallend " << cpuSelfcheckHex(light.fallend)
			           << " falldiffmul " << cpuSelfcheckHex(light.falldiffmul)
			           << " intensity " << cpuSelfcheckHex(light.intensity) << " d2Reject " << cpuSelfcheckHex(light.d2Reject);
		}
	}
	
}

static void ApplyTileLightsReference(const EERIEPOLY * ep, Vec2s index, ColorRGBA colors[],
                                     const std::vector<EERIE_LIGHT *> * filteredLights) {
	
	Color3f lightInfraFactor = Color3f::white;
	if(player.m_improve) {
		lightInfraFactor.r = 4.f;
	}
	
	const std::vector<EERIE_LIGHT *> & lights = filteredLights ? *filteredLights : g_tiles->get(index).lights();
	
	size_t nbvert = (ep->type & POLY_QUAD) ? 4 : 3;
	
	for(size_t j = 0; j < nbvert; j++) {
		
		if(lights.empty()) {
			colors[j] = ep->v[j].color;
			continue;
		}
		
		Color3f tempColor;
		Color c = Color::fromRGBA(ep->v[j].color);
		tempColor.r = c.r;
		tempColor.g = c.g;
		tempColor.b = c.b;
		
		const Vec3f & position = ep->v[j].p;
		const Vec3f normal = ep->nrml(j);
		
		for(const EERIE_LIGHT & light : util::dereference(lights)) {
			
			float cosangle = glm::dot(normal, glm::normalize(light.pos - position));
			if(cosangle <= 0.f) {
				continue;
			}
			
			float distance = fdist(light.pos, position);
			if(distance <= light.fallstart) {
				cosangle *= light.intensity * GLOBAL_LIGHT_FACTOR;
			} else {
				float p = (light.fallend - distance) * light.falldiffmul;
				if(p <= 0.f) {
					cosangle = 0.f;
				} else {
					cosangle *= p * (light.intensity * GLOBAL_LIGHT_FACTOR);
				}
			}
			cosangle *= 0.5f;
			
			tempColor += light.rgb255 * lightInfraFactor * cosangle;
			
		}
		
		u8 ir = clipByte255(int(tempColor.r));
		u8 ig = clipByte255(int(tempColor.g));
		u8 ib = clipByte255(int(tempColor.b));
		colors[j] = Color(ir, ig, ib).toRGBA();
		
	}
	
}

#endif // ARX_CPU_SELFCHECK

template <bool LightsRecalculated>
static void applyTileLights(const EERIEPOLY * ep, Vec2s index, ColorRGBA colors[4],
                            const std::vector<EERIE_LIGHT *> * filteredLights) {
	
	Color3f lightInfraFactor = Color3f::white;
	if(player.m_improve) {
		lightInfraFactor.r = 4.f;
	}
	
	const std::vector<EERIE_LIGHT *> & lights = filteredLights ? *filteredLights : g_tiles->get(index).lights();
	
	size_t nbvert = (ep->type & POLY_QUAD) ? 4 : 3;
	
	g_profileTileLightsVerts += u32(nbvert);
	
	for(size_t j = 0; j < nbvert; j++) {
		
		if(lights.empty()) {
			colors[j] = ep->v[j].color;
			continue;
		}
		
		Color3f tempColor;
		Color c = Color::fromRGBA(ep->v[j].color);
		tempColor.r = c.r;
		tempColor.g = c.g;
		tempColor.b = c.b;
		
		const Vec3f & position = ep->v[j].p;
		const Vec3f normal = ep->nrml(j);
		const float backfaceScale = lightBackfaceScale(normal);
		
		for(const EERIE_LIGHT & light : util::dereference(lights)) {
			
			// Exact early outs for lights that add nothing, see lightRejectDistance2 and lightBackfaceScale
			Vec3f v = light.pos - position; // The vector of glm::normalize, fdist(light.pos, position) squares -v
			float d2 = glm::dot(v, v);
			const bool steady = LightsRecalculated && g_steadyWallLight && light.m_steadyWall && !player.m_improve;
			float d2Reject = steady ? light.d2RejectSteady
			                 : LightsRecalculated ? light.d2Reject
			                 : lightRejectDistance2(light.fallstart, light.fallend, light.falldiffmul, light.rgb255);
			if(d2 >= d2Reject) {
				continue;
			}
			float dn = glm::dot(normal, v);
			if(dn < -(1.f / 1099511627776.f) && dn * dn > backfaceScale * d2) {
				continue;
			}
			
			float cosangle = glm::dot(normal, v * (1.f / std::sqrt(d2))); // glm::normalize(v)
			if(cosangle <= 0.f) {
				continue;
			}
			
			float distance = ffsqrt(d2); // fdist(light.pos, position)
			if(distance <= light.fallstart) {
				cosangle *= light.intensity * GLOBAL_LIGHT_FACTOR;
			} else {
				float p = (light.fallend - distance) * light.falldiffmul;
				if(p <= 0.f) {
					cosangle = 0.f;
				} else {
					cosangle *= p * (light.intensity * GLOBAL_LIGHT_FACTOR);
				}
			}
			cosangle *= 0.5f;
			
			tempColor += (steady ? light.rgbSteady255 : light.rgb255) * lightInfraFactor * cosangle;
			
		}
		
		u8 ir = clipByte255(int(tempColor.r));
		u8 ig = clipByte255(int(tempColor.g));
		u8 ib = clipByte255(int(tempColor.b));
		colors[j] = Color(ir, ig, ib).toRGBA();
		
	}
	
	#if ARX_CPU_SELFCHECK
	if(LightsRecalculated && g_steadyWallLight) {
		return; // the reference knows only the flickering colour
	}
	ColorRGBA reference[4];
	ApplyTileLightsReference(ep, index, reference, filteredLights);
	for(size_t j = 0; j < nbvert; j++) {
		bool ok = (reference[j] == colors[j]);
		cpuSelfcheckRecord(LightsRecalculated ? CpuSelfcheck_TileColors : CpuSelfcheck_TileColorsGetColorz, ok);
		if(!ok) {
			LogWarning << "ApplyTileLights mismatch: " << cpuSelfcheckHex(colors[j].t) << " instead of "
			           << cpuSelfcheckHex(reference[j].t) << " at position " << cpuSelfcheckHex(ep->v[j].p)
			           << " normal " << cpuSelfcheckHex(ep->nrml(j)) << (LightsRecalculated ? "" : " (GetColorz)");
		}
	}
	#endif
	
}

bool g_steadyWallLight = false;

u32 tileSteadyLightKey(Vec2s index) {
	
	if(!g_steadyWallLight || player.m_improve) {
		return 0;
	}
	
	// FNV-1a over the bits of what applyTileLights reads of each light, in the order of the list
	u32 hash = 2166136261u;
	auto add = [&hash](float value) {
		u32 bits;
		std::memcpy(&bits, &value, sizeof(bits));
		hash = (hash ^ bits) * 16777619u;
	};
	for(const EERIE_LIGHT * light : g_tiles->get(index).lights()) {
		if(!light->m_steadyWall) {
			return 0;
		}
		add(light->pos.x);
		add(light->pos.y);
		add(light->pos.z);
		add(light->fallstart);
		add(light->fallend);
		add(light->falldiffmul);
		add(light->intensity);
		add(light->rgbSteady255.r);
		add(light->rgbSteady255.g);
		add(light->rgbSteady255.b);
		add(light->d2RejectSteady);
	}
	add(GLOBAL_LIGHT_FACTOR);
	
	return hash != 0 ? hash : 1u;
}

void ApplyTileLights(const EERIEPOLY * ep, Vec2s index, ColorRGBA colors[4]) {
	// Called by ARX_SCENE_Update after PrecalcDynamicLighting: the tile lights are culled dynamic lights, unchanged
	// since RecalcLight set their d2Reject
	applyTileLights<true>(ep, index, colors);
}
