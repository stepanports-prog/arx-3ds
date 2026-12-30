/*
 * Copyright 2016-2022 Arx Libertatis Team (see the AUTHORS file)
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

#include "graphics/effects/LightFlare.h"

#include "core/Core.h"
#include "core/GameTime.h"
#include "game/Player.h"
#include "graphics/Draw.h"
#include "graphics/GlobalFog.h"
#include "graphics/Raycast.h"
#include "graphics/Renderer.h"
#include "graphics/effects/Fade.h"
#include "gui/CinematicBorder.h"
#include "platform/profiler/Profiler.h"
#include "scene/Interactive.h"
#include "scene/Light.h"
#include "scene/Tiles.h"

static TextureContainer * tflare = nullptr;

#ifndef ARX_CPU_SELFCHECK
// 1: run the original code next to the CPU savings and log mismatches (see ParticleEffects.cpp)
#define ARX_CPU_SELFCHECK 0
#endif

#if ARX_CPU_SELFCHECK

#include <chrono>
#include <cstring>

#include "game/EntityManager.h"
#include "io/log/Logger.h"

static u64 g_flareRaycastSelfChecks = 0;
static u64 g_flareRaycastSelfCheckMismatches = 0;
static u64 g_flareRaycastSelfCheckCandidates = 0;
static u64 g_flareRaycastSelfCheckEntities = 0;
static u64 g_flareRaycastSelfCheckGathers = 0;
static std::chrono::steady_clock::time_point g_flareRaycastSelfCheckReportTime;

static void reportFlareRaycastSelfCheck() {
	
	auto now = std::chrono::steady_clock::now();
	if(now - g_flareRaycastSelfCheckReportTime < std::chrono::seconds(10)) {
		return;
	}
	g_flareRaycastSelfCheckReportTime = now;
	
	LogInfo << "CPU self-check flare raycastEntities: " << g_flareRaycastSelfChecks << " checks, "
	        << g_flareRaycastSelfCheckMismatches << " mismatches; " << g_flareRaycastSelfCheckGathers
	        << " gathers, " << g_flareRaycastSelfCheckCandidates << " candidates of "
	        << g_flareRaycastSelfCheckEntities << " entities";
	
	g_flareRaycastSelfCheckGathers = 0;
	g_flareRaycastSelfCheckCandidates = 0;
	g_flareRaycastSelfCheckEntities = 0;
}

#endif // ARX_CPU_SELFCHECK

//! The entities raycastEntities tests for the flares, gathered for the first ray of each updateLightFlares
static std::vector<Entity *> g_flareRaycastCandidates;
static bool g_flareRaycastCandidatesGathered = false;

/*!
 * raycastEntities for a flare: nothing changes the entities during updateLightFlares, so the entities passing
 * the tests that do not depend on the ray are the same for all its rays
 */
static bool isFlareHiddenByEntity(const Vec3f & start, const Vec3f & end, PolyType ignored, RaycastFlags flags) {
	
	if(!g_flareRaycastCandidatesGathered) {
		getRaycastEntityCandidates(g_flareRaycastCandidates, flags);
		g_flareRaycastCandidatesGathered = true;
		#if ARX_CPU_SELFCHECK
		g_flareRaycastSelfCheckGathers++;
		g_flareRaycastSelfCheckCandidates += g_flareRaycastCandidates.size();
		g_flareRaycastSelfCheckEntities += entities.size();
		#endif
	}
	
	EntityRaycastResult result = raycastEntities(g_flareRaycastCandidates, start, end, ignored, flags);
	
	#if ARX_CPU_SELFCHECK
	EntityRaycastResult original = raycastEntities(start, end, ignored, flags);
	g_flareRaycastSelfChecks++;
	if(result.entity != original.entity || result.face != original.face
	   || std::memcmp(&result.pos, &original.pos, sizeof(Vec3f)) != 0) {
		g_flareRaycastSelfCheckMismatches++;
		LogWarning << "CPU self-check: flare raycastEntities differs from the original";
	}
	#endif
	
	return bool(result);
}

void initLightFlares() {
	tflare = TextureContainer::LoadUI("graph/particles/flare");
}

void updateLightFlares() {
	
	RaycastDebugClear();
	
	ARX_PROFILE_FUNC();
	
	#if ARX_CPU_SELFCHECK
	reportFlareRaycastSelfCheck();
	#endif
	
	g_flareRaycastCandidatesGathered = false;
	
	float temp_increase = toMsf(g_platformTime.lastFrameDuration()) * 0.004f;
	
	Vec4f zFar = g_preparedCamera.m_viewToScreen * Vec4f(0.f, 0.f, g_camera->cdepth * fZFogEnd, 1.f);
	float fZFar = zFar.z / zFar.w;
	
	#if ARX_HAVE_3DS
	// Adaptive quality under load (decisions/0033-town-perf.md): the flares beyond the far NPC distance look for what
	// hides them (two raycasts) only in one frame out of ctrFarAnimPeriod, by their index; in between they keep fading
	// the way they did. The fade takes several frames, so the flare follows a frame or two later.
	static u32 s_flarePass = 0;
	s_flarePass++;
	const u32 farPeriod = ctrFarAnimPeriod();
	const float farDistance2 = square(ctrFarAnimDistance());
	[[maybe_unused]] u32 raycastsSkipped = 0;
	#endif

	for(size_t i = 0; i < g_culledDynamicLightsCount; i++) {
		EERIE_LIGHT * el = g_culledDynamicLights[i];
		
		if(!g_tiles->isInActiveTile(el->pos)) {
			el->m_isVisible = false;
			continue;
		}
		
		if(!(el->extras & EXTRAS_FLARE)) {
			continue;
		}
		
		Vec4f p = worldToClipSpace(el->pos);
		Vec3f pos2d = Vec3f(p) / p.w;
		
		el->m_flareFader -= temp_increase;
		
		if(p.w > 0.f && pos2d.x > 0.f && pos2d.x < g_size.width()
		   && pos2d.y > (cinematicBorder.CINEMA_DECAL * g_sizeRatio.y)
		   && pos2d.y < (g_size.height() - (cinematicBorder.CINEMA_DECAL * g_sizeRatio.y))) {
			
			Vec3f lightpos = el->pos + glm::normalize(g_camera->m_pos - el->pos) * 20.f;
			PolyType ignored = POLY_HIDE | POLY_TRANS | POLY_NODRAW;
			RaycastFlags flags = RaycastAnyHit;
			bool reuse = false;
			#if ARX_HAVE_3DS
			// The light's slot keys the frames, not its index in the culled list, which shifts as lights come and go
			const u32 key = u32(reinterpret_cast<uintptr_t>(el) / sizeof(EERIE_LIGHT));
			reuse = farPeriod > 1 && pos2d.z <= fZFar && (s_flarePass + key) % farPeriod != 0
			        && arx::distance2(el->pos, g_camera->m_pos) > farDistance2;
			if(reuse) {
				raycastsSkipped++;
			}
			#endif
			const bool hidden = reuse ? el->m_flareHidden
			                          : (pos2d.z > fZFar
			                             || raycastScene(g_camera->m_pos, lightpos, ignored, flags)
			                             || isFlareHiddenByEntity(g_camera->m_pos, lightpos, ignored, flags));
			el->m_flareHidden = hidden;
			if(hidden) {
				el->m_flareFader -= temp_increase * 2.f;
			} else {
				el->m_flareFader += temp_increase * 2.f;
			}
		}
		
		el->m_flareFader = glm::clamp(el->m_flareFader, 0.f, .8f);
		
	}
	
	#if ARX_HAVE_3DS
	ARX_PROFILE_COUNT("far flare raycasts skipped", raycastsSkipped);
	#endif
	
}

void renderLightFlares() {
	
	ARX_PROFILE_FUNC();
	
	if(g_debugToggles[6]) {
		RaycastDebugDraw();
	}
	
	GRenderer->SetFogColor(Color());
	UseRenderState state(render3D().blend(BlendOne, BlendOne).depthWrite(false).depthTest(false));
	
	for(size_t i = 0; i < g_culledDynamicLightsCount; i++) {
		const EERIE_LIGHT & el = *g_culledDynamicLights[i];
		
		if(!el.m_exists || !el.m_isVisible || !(el.extras & EXTRAS_FLARE) || el.m_flareFader <= 0.f) {
			continue;
		}
		
		float v = el.m_flareFader;
		
		if(FADEDIR) {
			v *= 1.f - LAST_FADEVALUE;
		}
		
		float size = -el.ex_flaresize;
		if(el.extras & EXTRAS_FIXFLARESIZE) {
			// This is only used for one light in the whole game and makes it's flare gigantic when up close
			// TODO Is this part of some puzze or a bug / obsolete workaround?
			size = el.ex_flaresize;
		}
		
		EERIEDrawSprite(el.pos, size, tflare, Color(el.rgb * v), EE_RT(el.pos).z);
		
	}
	
}
