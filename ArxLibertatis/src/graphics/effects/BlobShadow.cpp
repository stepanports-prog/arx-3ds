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

#include "graphics/effects/BlobShadow.h"

#include <array>
#include <cstring>
#include <vector>

#include <boost/range/adaptor/strided.hpp>

#include "game/Entity.h"
#include "graphics/Draw.h"
#include "game/Camera.h"
#include "game/Player.h"
#include "graphics/GlobalFog.h"
#include "graphics/Math.h"
#include "graphics/Renderer.h"
#include "graphics/particle/ParticleTextures.h"
#include "platform/profiler/Profiler.h"
#include "scene/Interactive.h"
#include "scene/Scene.h"
#include "scene/Tiles.h"

static std::vector<TexturedVertex> g_shadowBatch;

/*!
 * True when the blob strength computed in addShadowBlob() can not be positive whatever polygon is under it.
 * The strength is highest with the polygon right at the blob (no height fade); rounding is monotone, so a lower
 * start value can not give a higher result. The group bound keeps a margin as its multiply-add may be fused.
 */
static bool isShadowBlobInvisible(const Entity & entity, float scale, bool isGroup) {
	
	if(!isGroup) {
		return scale >= 0.f && (0.5f - entity.invisibility) * scale <= 0.f;
	}
	
	if(scale == 0.f) {
		return entity.invisibility >= 0.f;
	}
	
	return scale > 0.f && double(0.8f) * double(scale) * (1.0 + 1e-6) <= double(entity.invisibility);
}

static bool sameBlobPosition(const Vec3f & a, const Vec3f & b) {
	return std::memcmp(&a, &b, sizeof(a)) == 0;
}

static void addShadowBlob(Entity & entity, size_t blob, Vec3f pos, float scale, bool isGroup) {
	
	if(isShadowBlobInvisible(entity, scale, isGroup)) {
		return;
	}
	
	// The level polygons do not change while the level is loaded: the floor is looked up again only when the
	// blob moved (an animated or moving entity) or another level was loaded
	if(entity.blobShadowFloors.size() <= blob) {
		entity.blobShadowFloors.resize(blob + 1);
	}
	BlobShadowFloor & floor = entity.blobShadowFloors[blob];
	if(floor.polygonGeneration != g_tilePolygonGeneration || !sameBlobPosition(floor.pos, pos)) {
		EERIEPOLY * ep = CheckInPoly(pos);
		floor.pos = pos;
		floor.polygonGeneration = g_tilePolygonGeneration;
		floor.found = (ep != nullptr);
		floor.floorY = ep ? ep->min.y : 0.f;
	}
	if(!floor.found) {
		return;
	}
	
	Vec3f in;
	in.y = floor.floorY - 3.f;
	
	float strength = (isGroup ? 0.8f : 0.5f) - glm::abs(pos.y - in.y) * 0.002f;
	strength = isGroup ? (strength * scale - entity.invisibility) : (strength - entity.invisibility) * scale;
	if(strength <= 0.f) {
		return;
	}
	
	float size = (isGroup ? 44.f :  16.f) * scale;
	in.x = pos.x - size * 0.5f;
	in.z = pos.z - size * 0.5f;
	std::array<Vec3f, 4> p = { in, in + Vec3f(size, 0, 0), in + Vec3f(size, 0, size), in + Vec3f(0, 0, size) };
	if(!isGroup && (p[0].z <= 0.f || p[1].z <= 0.f || p[2].z <= 0.f)) {
		return;
	}
	
	ColorRGBA color = Color::gray(strength).toRGB();
	std::array<TexturedVertex, 4> vertices = { {
		{ worldToClipSpace(p[0]), color, Vec2f(0.3f, 0.3f) },
		{ worldToClipSpace(p[1]), color, Vec2f(0.7f, 0.3f) },
		{ worldToClipSpace(p[2]), color, Vec2f(0.7f, 0.7f) },
		{ worldToClipSpace(p[3]), color, Vec2f(0.3f, 0.7f) }
	} };
	
	g_shadowBatch.push_back(vertices[0]);
	g_shadowBatch.push_back(vertices[2]);
	g_shadowBatch.push_back(vertices[1]);
	
	g_shadowBatch.push_back(vertices[0]);
	g_shadowBatch.push_back(vertices[3]);
	g_shadowBatch.push_back(vertices[2]);
	
}

void ARXDRAW_DrawInterShadows() {
	
	ARX_PROFILE_FUNC();
	
	g_shadowBatch.clear();
	
	#if ARX_HAVE_3DS
	// The blobs are drawn with black fog, which they darken nothing with: past the end of the fog they show nothing
	// and are left out. Under load (decisions/0033-town-perf.md) also those of the entities beyond the far NPC
	// distance (a blob of a few pixels there).
	// The fog goes by view depth, at least the distance to the near plane; the margin covers the blobs of the
	// entity's vertex groups around its position
	const float fogEndDistance = fZFogEnd * g_camera->cdepth * 1.02f + 300.f;
	const bool farSkip = ctrFarAnimPeriod() > 1;
	const float far2 = square(ctrFarAnimDistance());
	[[maybe_unused]] u32 skipped = 0;
	#endif
	
	for(const auto & entry : treatio) {
		
		if(entry.show != SHOW_FLAG_IN_SCENE || !entry.io) {
			continue;
		}
		
		Entity & entity = *entry.io;
		if(!entity.obj || (entity.ioflags & IO_JUST_COLLIDE) || (entity.ioflags & IO_NOSHADOW)
		   || (entity.ioflags & IO_GOLD) || entity.show != SHOW_FLAG_IN_SCENE) {
			continue;
		}
		
		if(!g_tiles->isInActiveTile(entity.pos)) {
			continue;
		}
		
		#if ARX_HAVE_3DS
		if(!player.m_improve && (distanceToPoint(efpPlaneNear, entity.pos) > fogEndDistance
		                         || (farSkip && arx::distance2(entity.pos, g_camera->m_pos) > far2))) {
			skipped++;
			continue;
		}
		#endif
		
		size_t blob = 0;
		if(entity.obj->grouplist.size() > 1) {
			for(const VertexGroup & group : entity.obj->grouplist) {
				addShadowBlob(entity, blob++, entity.obj->vertexWorldPositions[group.origin].v,
				              group.m_blobShadowSize, true);
			}
		} else {
			for(const EERIE_VERTEX & vertex : entity.obj->vertexWorldPositions | boost::adaptors::strided(9)) {
				addShadowBlob(entity, blob++, vertex.v, entity.scale, false);
			}
		}
		
	}
	
	#if ARX_HAVE_3DS
	ARX_PROFILE_COUNT("shadows far skipped", skipped);
	#endif
	
	if(!g_shadowBatch.empty()) {
		GRenderer->SetFogColor(Color());
		UseRenderState state(render3D().depthWrite(false).blend(BlendZero, BlendInvSrcColor).depthOffset(1));
		GRenderer->SetTexture(0, g_particleTextures.boom);
		EERIEDRAWPRIM(Renderer::TriangleList, g_shadowBatch.data(), g_shadowBatch.size());
		GRenderer->SetFogColor(g_fogColor);
	}
	
}
