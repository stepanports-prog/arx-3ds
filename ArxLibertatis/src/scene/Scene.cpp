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
//
// Copyright (c) 1999-2000 ARKANE Studios SA. All rights reserved

/*
 * ARX_CPU_SELFCHECK = 1 (enable with -DARX_CPU_SELFCHECK=1 in CXXFLAGS: in the unity build the first guarded
 * default wins) also checks the room culling of
 * ARX_PORTALS_Frustrum_RenderRoomTCullSoft() (polygon chunks and spheres, tile activation, index count clearing)
 * against the per-polygon loop it replaced, for the real view and for synthetic ones: mismatches are logged as
 * warnings, totals every 10 s. Same for the fluid texture coordinates of RenderWater() and RenderLava() and the
 * fluid uv scroll of the room culling, bit for bit against the per-vertex and per-polygon computation they replaced.
 */
#ifndef ARX_CPU_SELFCHECK
#define ARX_CPU_SELFCHECK 0
#endif

#if ARX_CPU_SELFCHECK && defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "scene/Scene.h"

#include <cmath>
#include <cstdio>
#include <array>
#include <memory>
#include <utility>
#include <vector>

#if ARX_CPU_SELFCHECK
#include <algorithm>
#include <chrono>
#include <cstring>
#include <limits>
#include <sstream>
#endif

#include "Configure.h"

#include "ai/Paths.h"

#include "animation/AnimationRender.h"

#include "core/Application.h"
#include "core/ArxGame.h"
#include "core/GameTime.h"
#include "core/Core.h"

#include "game/EntityManager.h"
#include "game/Inventory.h"
#include "game/Player.h"
#include "game/Spells.h"
#include "game/spell/Cheat.h"
#include "game/spell/FlyingEye.h"

#include "gui/Cursor.h"
#include "gui/Dragging.h"
#include "gui/Interface.h"
#include "gui/MenuScene.h"
#include "gui/hud/PlayerInventory.h"
#include "gui/hud/SecondaryInventory.h"

#include "graphics/Draw.h"
#include "graphics/DrawLine.h"
#include "graphics/GlobalFog.h"
#include "graphics/Math.h"
#include "graphics/Raycast.h"
#include "graphics/VertexBuffer.h"
#include "graphics/data/TextureContainer.h"
#include "graphics/effects/BlobShadow.h"
#include "graphics/effects/Decal.h"
#include "graphics/effects/Halo.h"
#include "graphics/particle/ParticleEffects.h"
#include "graphics/texture/Texture.h"
#include "graphics/texture/TextureStage.h"

#include "input/Input.h"

#include "io/log/Logger.h"

#include "scene/Interactive.h"
#include "scene/Light.h"
#include "scene/Rooms.h"
#include "scene/Tiles.h"

#include "physics/Projectile.h"

#if ARX_HAVE_3DS
#include "platform/ctr/CtrSystem.h"
#endif
#include "platform/profiler/Profiler.h"

#include "util/Range.h"


extern bool EXTERNALVIEW; // *sigh*

float WATEREFFECT = 0.f;

CircularVertexBuffer<SMY_VERTEX3> * pDynamicVertexBuffer;

namespace {

struct DynamicVertexBuffer {
	
private:
	
	SMY_VERTEX3 * vertices;
	size_t start;
	
public:
	
	size_t nbindices;
	std::vector<unsigned short> indices;
	size_t offset;
	
	DynamicVertexBuffer()
		: vertices(nullptr)
		, start(0)
		, nbindices(0)
		, offset(0)
	{ }
	
	void lock(size_t count) {
		
		arx_assert(!vertices);
		
		if(indices.empty()) {
			indices.resize(4 * pDynamicVertexBuffer->m_buffer->capacity());
			start = 0;
		}
		
		BufferFlags flags = (pDynamicVertexBuffer->pos == 0) ? DiscardBuffer : NoOverwrite | DiscardRange;
		
		vertices =  pDynamicVertexBuffer->m_buffer->lock(flags, pDynamicVertexBuffer->pos, count);
		offset = 0;
	}
	
	SMY_VERTEX3 * append(size_t nbvertices) {
		
		arx_assert(vertices);
		
		if(pDynamicVertexBuffer->pos + nbvertices > pDynamicVertexBuffer->m_buffer->capacity()) {
			return nullptr;
		}
		
		SMY_VERTEX3 * pos = vertices + offset;
		
		pDynamicVertexBuffer->pos += nbvertices, offset += nbvertices;
		
		return pos;
	}
	
	void unlock() {
		arx_assert(vertices);
		pDynamicVertexBuffer->m_buffer->unlock(), vertices = nullptr;
	}
	
	void draw(Renderer::Primitive primitive) {
		arx_assert(!vertices);
		pDynamicVertexBuffer->m_buffer->drawIndexed(primitive, pDynamicVertexBuffer->pos - start, start,
		                                      indices.data(), nbindices);
	}
	
	void done() {
		arx_assert(!vertices);
		start = pDynamicVertexBuffer->pos;
		nbindices = 0;
	}
	
	void reset() {
		arx_assert(!vertices);
		start = pDynamicVertexBuffer->pos = 0;
		nbindices = 0;
	}
	
} dynamicVertices;

} // anonymous namespace

Plane efpPlaneNear;
static EERIE_FRUSTRUM g_screenFrustum;

static std::vector<EERIEPOLY *> vPolyWater;
static std::vector<EERIEPOLY *> vPolyLava;

Vec2f getWaterFxUvOffset(float watereffect, const Vec3f & odtv) {
	return Vec2f(std::sin(watereffect + odtv.x), std::cos(watereffect + odtv.z));
}

static void ManageWater_VertexBuffer(EERIEPOLY * ep, float uvScroll, SMY_VERTEX * vertices) {
	
	size_t count = (ep->type & POLY_QUAD) ? 4 : 3;
	const std::array<Vec2f, 4> uvs = g_tiles->polygonUvs(*ep);
	for(size_t i = 0; i < count; i++) {
		Vec2f uv = uvs[i];
		uv += getWaterFxUvOffset(WATEREFFECT, ep->v[i].p) * (0.35f * 0.05f);
		if(ep->type & POLY_FALL) {
			uv.y -= uvScroll;
		}
		vertices[ep->uslInd[i]].uv = uv;
	}
	
}

static void ManageLava_VertexBuffer(EERIEPOLY * ep, float uvScroll, SMY_VERTEX * vertices) {
	
	size_t count = (ep->type & POLY_QUAD) ? 4 : 3;
	const std::array<Vec2f, 4> uvs = g_tiles->polygonUvs(*ep);
	for(size_t i = 0; i < count; i++) {
		Vec2f uv = uvs[i];
		uv += getWaterFxUvOffset(WATEREFFECT, ep->v[i].p) * (0.35f * 0.05f);
		// The lava glow (sin(WATEREFFECT + p.x + p.z) * 0.03) scaled EERIEPOLY::color here, after the culling had
		// copied it and before the next ApplyTileLights overwrote it: it never reached the screen and is gone
		if(ep->type & POLY_FALL) {
			uv.y -= uvScroll;
		}
		vertices[ep->uslInd[i]].uv = uv;
	}
	
}

bool IsSphereInFrustrum(const Vec3f & point, const EERIE_FRUSTRUM & frustrum, float radius = 0.f);

static bool FrustrumsClipSphere(const RoomData::Frustums & frustums, const Sphere & sphere) {
	
	float dists = distanceToPoint(efpPlaneNear, sphere.origin);
	
	if(dists + sphere.radius <= 0) {
		return true;
	}
	
	for(const EERIE_FRUSTRUM & frustum : frustums) {
		if(IsSphereInFrustrum(sphere.origin, frustum, sphere.radius)) {
			return false;
		}
	}
	
	return true;
}

bool VisibleSphere(const Sphere & sphere) {
	
	ARX_PROFILE_FUNC();
	
	if(fartherThan(sphere.origin, g_camera->m_pos, g_camera->cdepth * 0.5f + sphere.radius)) {
		return false;
	}
	
	if(!IsSphereInFrustrum(sphere.origin, g_screenFrustum, sphere.radius)) {
		return false;
	}
	
	if(RoomHandle room = ARX_PORTALS_GetRoomNumForPosition(sphere.origin)) {
		arx_assert(g_rooms);
		if(FrustrumsClipSphere(g_rooms->frustums[room], sphere)) {
			return false;
		}
	}
	
	return true;
}

static bool IsBBoxInFrustrum(const EERIE_3D_BBOX & bbox, const EERIE_FRUSTRUM & frustum) {
	
	const std::array<Vec3f, 8> corners = {
		bbox.min,
		Vec3f(bbox.max.x, bbox.min.y, bbox.min.z),
		Vec3f(bbox.min.x, bbox.max.y, bbox.min.z),
		Vec3f(bbox.max.x, bbox.max.y, bbox.min.z),
		Vec3f(bbox.min.x, bbox.min.y, bbox.max.z),
		Vec3f(bbox.max.x, bbox.min.y, bbox.max.z),
		Vec3f(bbox.min.x, bbox.max.y, bbox.max.z),
		bbox.max
	};
	
	for(const Plane & plane : frustum.plane) {
		bool intersect = false;
		for(Vec3f corner : corners) {
			if(distanceToPoint(plane, corner) >= 0.f) {
				intersect = true;
				break;
			}
		}
		if(!intersect) {
			return false;
		}
	}
	
	return true;
}

static bool FrustrumsClipBBox3D(const RoomData::Frustums & frustums, const EERIE_3D_BBOX & bbox) {
	
	for(const EERIE_FRUSTRUM & frustum : frustums) {
		if(IsBBoxInFrustrum(bbox, frustum)) {
			return false;
		}
	}
	
	return true;
}

// USAGE/FUNCTION
//   io can be nullptr if io is valid io->bbox3D contains 3D world-bbox
//   bboxmin & bboxmax ARE in fact 2D-screen BBOXes using only (x,y).
// RETURN:
//   return true if IO cannot be seen, false if visible
// TODO:
//   Implement all Portal Methods
//   Return a reduced clipbox which can be used for polys clipping in the case of partial visibility
bool ARX_SCENE_PORTAL_ClipIO(Entity * io, const Vec3f & position) {
	
	ARX_PROFILE_FUNC();
	
	if(io == entities.player()) {
		return false;
	}
	
	if(io && (io->ioflags & IO_FORCEDRAW)) {
		return false;
	}
	
	Sphere sphere;
	if(io) {
		sphere.origin = (io->bbox3D.min + io->bbox3D.max) / 2.f;
		sphere.radius = glm::distance(sphere.origin, io->bbox3D.min) + 10.f;
		if(!IsSphereInFrustrum(sphere.origin, g_screenFrustum, sphere.radius) ||
		   !IsBBoxInFrustrum(io->bbox3D, g_screenFrustum)) {
			io->bbox2D.min = Vec2f(-1.f, -1.f);
			io->bbox2D.max = Vec2f(-1.f, -1.f);
			return true;
		}
	}
	
	if(!g_rooms) {
		return false;
	}
	
	Vec3f posi = position + Vec3f(0, -60, 0); // -20 ?
	
	RoomHandle room;
	if(io) {
		if(io->requestRoomUpdate) {
			UpdateIORoom(io);
		}
		room = io->room;
	} else {
		room = ARX_PORTALS_GetRoomNumForPosition(posi);
	}
	if(!room) {
		posi.y = position.y - 120;
		room = ARX_PORTALS_GetRoomNumForPosition(posi);
	}
	if(!room) {
		return false;
	}
	
	arx_assume(size_t(room) < g_rooms->frustums.size());
	
	const RoomData::Frustums & frustums = g_rooms->frustums[room];
	if(frustums.empty()) {
		if(io) {
			io->bbox2D.min = Vec2f(-1.f, -1.f);
			io->bbox2D.max = Vec2f(-1.f, -1.f);
		}
		return true;
	}
	
	if(io) {
		// TODO also use the portals from intermediate rooms for clipping
		if(FrustrumsClipSphere(frustums, sphere) || FrustrumsClipBBox3D(frustums, io->bbox3D)) {
			io->bbox2D.min = Vec2f(-1.f, -1.f);
			io->bbox2D.max = Vec2f(-1.f, -1.f);
			return true;
		}
	}
	
	return false;
}

static bool isInCameraFrustum(Vec3f pos, float radius = 0.f) {
	
	float dist = distanceToPoint(efpPlaneNear, pos);
	if(dist + radius < 0.f) {
		return false;
	}
	// Only for the scripts' on screen test (getEntityVisibility): the depth for the game, not the one drawn with
	if(dist - radius - 10.f > ARX_GLOBALMODS_GameplayDepth() * fZFogEnd) {
		return false;
	}
	
	return IsSphereInFrustrum(pos, g_screenFrustum, radius);
}

static bool isPointVisible(Vec3f pos, const Entity * owner = nullptr) {
	
	arx_assert(g_camera);
	
	if(!isInCameraFrustum(pos)) {
		return false;
	}
	
	PolyType transparent = POLY_WATER | POLY_TRANS;
	RaycastFlags flags = 0;
	if(g_camera == &g_playerCamera) {
		flags |= RaycastIgnorePlayer;
	}
	
	RaycastResult sceneHit = raycastScene(g_camera->m_pos, pos, transparent, flags | RaycastAnyHit);
	if(sceneHit && fartherThan(sceneHit.pos, pos, 1.f)) {
		return false;
	}
	
	EntityRaycastResult hit = raycastEntities(g_camera->m_pos, pos, transparent, flags);
	if(hit && hit.entity != owner) {
		return false;
	}
	
	return true;
}

static bool isOccludedByPortals(Entity & entity, float dist2, RoomHandle currentRoom, RoomHandle cameraRoom) {
	
	arx_assume(currentRoom && size_t(currentRoom) < g_rooms->rooms.size());
	
	Sphere sphere;
	sphere.origin = (entity.bbox3D.min + entity.bbox3D.max) / 2.f;
	sphere.radius = glm::distance(sphere.origin, entity.bbox3D.min);
	
	if(FrustrumsClipSphere(g_rooms->frustums[currentRoom], sphere) ||
	   FrustrumsClipBBox3D(g_rooms->frustums[currentRoom], entity.bbox3D)) {
		return true;
	}
	
	const Room & room = g_rooms->rooms[currentRoom];
	for(PortalHandle portalIndex : room.portals) {
		
		arx_assume(portalIndex && size_t(portalIndex) < g_rooms->portals.size());
		const RoomPortal & portal = g_rooms->portals[portalIndex];
		if(portal.useportal != 1) {
			continue;
		}
		
		RoomHandle nextRoom = (portal.room0 == currentRoom) ? portal.room1 : portal.room0;
		if(nextRoom == cameraRoom) {
			return false;
		}
		
		float nextDist2 = arx::distance2(portal.bounds.origin, g_camera->m_pos);
		if(nextDist2 < dist2 && !isOccludedByPortals(entity, nextDist2, nextRoom, cameraRoom)) {
			return false;
		}
		
	}
	
	return true;
}

static bool isPointInViewCenter(Vec3f pos) {
	Vec3f cameraDirection = angleToVector(g_camera->angle);
	Vec3f direction = glm::normalize(pos - g_camera->m_pos);
	return (glm::dot(direction, cameraDirection) > glm::cos(glm::radians(70.f / 2.f)));
}

EntityVisibility getEntityVisibility(Entity & entity, bool cullingOnly) {
	
	ARX_PROFILE_FUNC();
	
	switch(entity.show) {
		case SHOW_FLAG_IN_SCENE:     break;
		case SHOW_FLAG_LINKED:       break;
		case SHOW_FLAG_IN_INVENTORY: break;
		case SHOW_FLAG_HIDDEN:       return EntityInactive;
		case SHOW_FLAG_TELEPORTING:  return EntityVisibilityUnknown;
		case SHOW_FLAG_MEGAHIDE:     return EntityInactive;
		case SHOW_FLAG_ON_PLAYER:    break;
	}
	
	// Special handling for items in inventories
	if(InventoryPos slot = locateInInventories(&entity)) {
		if(g_playerInventoryHud.isSlotVisible(slot) || g_secondaryInventoryHud.isSlotVisible(slot)) {
			return EntityInFocus;
		} else {
			return EntityInactive;
		}
	}
	if((player.Interface & INTER_PLAYERBOOK) && IsEquipedByPlayer(&entity)) {
		return EntityInFocus;
	}
	if(&entity == g_draggedEntity) {
		return EntityInFocus;
	}
	if(entity.ioflags & IO_ICONIC) {
		return EntityInactive;
	}
	
	arx_assert(g_camera);
	arx_assert(g_tiles);
	
	// Point entities do not have a bounding box so need special treatment
	// On the other hand, a perfect occlusion test works with a single raycast.
	if(!entity.obj || (entity.ioflags & (IO_CAMERA | IO_MARKER))) {
		if(!g_tiles->isInActiveTile(entity.pos)) {
			return EntityInactive;
		}
		if(!isInCameraFrustum(entity.pos)) {
			return EntityNotInView;
		}
		if(!isPointVisible(entity.pos, &entity)) {
			return EntityFullyOccluded;
		}
		return isPointInViewCenter(entity.pos) ? EntityInFocus : EntityVisible;
	}
	
	// Linked entities do not have a valid position and never have the GFLAG_ISINTREATZONE game flag
	Entity * parent = &entity;
	if(entity.show == SHOW_FLAG_LINKED || entity.show == SHOW_FLAG_ON_PLAYER) {
		for(Entity & other : entities.inScene(~(IO_CAMERA | IO_MARKER))) {
			if(other != entity && other.obj) {
				for(const EERIE_LINKED & link : other.obj->linked) {
					if(link.io == &entity) {
						if(&other == entities.player() && !EXTERNALVIEW &&
						   link.lidx == entities.player()->obj->fastaccess.weapon_attach) {
							return EntityInactive;
						}
						parent = &other;
						break;
					}
				}
			}
			if(parent != &entity) {
				break;
			}
		}
	}
	
	// Coarse culling based on inactive rooms / tiles
	if(!(parent->gameFlags & GFLAG_ISINTREATZONE)) {
		return EntityInactive;
	}
	if(!g_tiles->isNearActiveTile(parent->pos)) {
		return EntityInactive;
	}
	
	// Frustum culling and portal occlusion
	Vec3f center = (entity.bbox3D.min + entity.bbox3D.max) / 2.f;
	if(g_camera != &g_playerCamera || &entity != entities.player()) {
		if(!isInCameraFrustum(center, glm::distance(center, entity.bbox3D.min))) {
			return EntityNotInView;
		}
		if(!IsBBoxInFrustrum(entity.bbox3D, g_screenFrustum)) {
			return EntityNotInView;
		}
		if(g_rooms && USE_PLAYERCOLLISIONS) {
			if(RoomHandle room = ARX_PORTALS_GetRoomNumForPosition(g_camera->m_pos, RoomPositionForCamera)) {
				arx_assume(size_t(room) < g_rooms->frustums.size());
				RoomHandle room2 = entity.room;
				if(!room2) {
					room2 = ARX_PORTALS_GetRoomNumForPosition(parent->pos - Vec3f(0.f, 120.f, 0.f));
				}
				if(room2 && room2 != room) {
					arx_assume(size_t(room2) < g_rooms->frustums.size());
					if(isOccludedByPortals(entity, arx::distance2(parent->pos, g_camera->m_pos), room2, room)) {
						return EntityFullyOccluded;
					}
				}
			}
		}
	}
	
	if(cullingOnly) {
		return EntityVisibilityUnknown;
	}
	
	// For full visibility use the head (or center if there is no head)
	Vec3f target = center;
	if(entity.obj->fastaccess.head_group_origin) {
		target = entity.obj->vertexWorldPositions[entity.obj->fastaccess.head_group_origin].v;
	}
	if(isPointVisible(target, &entity)) {
		return isPointInViewCenter(target) ? EntityInFocus : EntityVisible;
	}
	
	// If the head/center is not visible test all other groups
	for(const VertexGroup & group : entity.obj->grouplist) {
		if(group.origin != entity.obj->fastaccess.head_group_origin &&
		   isPointVisible(entity.obj->vertexWorldPositions[group.origin].v, &entity)) {
			if(!entity.obj->fastaccess.head_group_origin &&
			   isPointInViewCenter(entity.obj->vertexWorldPositions[group.origin].v)) {
				return EntityInFocus;
			}
			return EntityVisible;
		}
	}
	
	// For objects without 2 or fewer groups (i.e. non-NPCs), also test extreme vertices
	if(entity.obj->grouplist.size() <= 2) {
		Vec3f minX(std::numeric_limits<float>::max());
		Vec3f maxX(-std::numeric_limits<float>::max());
		Vec3f minY(std::numeric_limits<float>::max());
		Vec3f maxY(-std::numeric_limits<float>::max());
		Vec3f minZ(std::numeric_limits<float>::max());
		Vec3f maxZ(-std::numeric_limits<float>::max());
		for(const EERIE_VERTEX & vertex : entity.obj->vertexWorldPositions) {
			if(vertex.v.x < minX.x) {
				minX = vertex.v;
			}
			if(vertex.v.x > maxX.x) {
				maxX = vertex.v;
			}
			if(vertex.v.y < minY.y) {
				minY = vertex.v;
			}
			if(vertex.v.y > maxY.y) {
				maxY = vertex.v;
			}
			if(vertex.v.z < minZ.z) {
				minZ = vertex.v;
			}
			if(vertex.v.z > maxZ.z) {
				maxZ = vertex.v;
			}
		}
		if(isPointVisible(minY, &entity)) {
			return isPointInViewCenter(center) ? EntityInFocus : EntityVisible;
		}
		if(isPointVisible(maxY, &entity)) {
			return isPointInViewCenter(center) ? EntityInFocus : EntityVisible;
		}
		if(isPointVisible(minX, &entity)) {
			return isPointInViewCenter(center) ? EntityInFocus : EntityVisible;
		}
		if(isPointVisible(maxX, &entity)) {
			return isPointInViewCenter(center) ? EntityInFocus : EntityVisible;
		}
		if(isPointVisible(minZ, &entity)) {
			return isPointInViewCenter(center) ? EntityInFocus : EntityVisible;
		}
		if(isPointVisible(maxZ, &entity)) {
			return isPointInViewCenter(center) ? EntityInFocus : EntityVisible;
		}
	}
	
	// Not culled but we also found not visible vertex, give up
	return EntityVisibilityUnknown;
}

static EERIEPOLY * ARX_PORTALS_GetRoomNumForPosition2(const Vec3f & pos, bool xzOffset) {
	
	EERIEPOLY * ep = CheckInPoly(pos);
	if(ep && ep->room) {
		return ep;
	}
	
	// Security... ?
	ep = GetMinPoly(pos);
	if(ep && ep->room) {
		return ep;
	}
	
	if(xzOffset) {
		
		float off = 20.f;
		
		ep = CheckInPoly(pos + Vec3f(-off, -off, 0.f));
		if(ep && ep->room) {
			return ep;
		}
		
		ep = CheckInPoly(pos + Vec3f(-off, -20, -off));
		if(ep && ep->room) {
			return ep;
		}
		
		ep = CheckInPoly(pos + Vec3f(-off, -20, off));
		if(ep && ep->room) {
			return ep;
		}
		
		ep = CheckInPoly(pos + Vec3f(off, -20, 0.f));
		if(ep && ep->room) {
			return ep;
		}
		
		ep = CheckInPoly(pos + Vec3f(off, -20, off));
		if(ep && ep->room) {
			return ep;
		}
		
		ep = CheckInPoly(pos + Vec3f(off, -20, -off));
		if(ep && ep->room) {
			return ep;
		}
		
	}
	
	return nullptr;
}

static EERIEPOLY * ARX_PORTALS_GetRoomNumForCamera(const Vec3f & pos, const Vec3f & direction) {
	
	{
		EERIEPOLY * ep = CheckInPoly(pos);
		if(ep && ep->room) {
			return ep;
		}
	}
	
	{
		EERIEPOLY * ep = GetMinPoly(pos);
		if(ep && ep->room) {
			return ep;
		}
	}
	
	float dist = 0.f;
	while(dist <= 20.f) {
		
		Vec3f tmpPos = pos;
		tmpPos += direction * dist;
		
		EERIEPOLY * ep = CheckInPoly(tmpPos);
		
		if(ep && ep->room) {
			return ep;
		}
		
		dist += 5.f;
	}
	
	return nullptr;
}

// flag==1 for player
RoomHandle ARX_PORTALS_GetRoomNumForPosition(const Vec3f & pos, RoomPositionMode mode) {
	
	ARX_PROFILE_FUNC();
	
	RoomHandle result;
	float height = 0.f;
	
	if(mode == RoomPositionForCamera) {
		Vec3f direction = angleToVectorXZ_180offset(g_camera->angle.getYaw());
		EERIEPOLY * face = ARX_PORTALS_GetRoomNumForCamera(g_camera->m_pos, direction);
		if(face) {
			result = face->room;
			height = face->center().y;
		}
	} else {
		EERIEPOLY * face = ARX_PORTALS_GetRoomNumForPosition2(pos, mode == RoomPositionXZOffset);
		if(face) {
			result = face->room;
			height = face->center().y;
		}
	}
	
	if(result) {
		
		arx_assert(size_t(result) < g_rooms->rooms.size());
		
		RoomHandle nearest;
		float nearest_dist = 99999.f;
		
		for(const Room & room : g_rooms->rooms) {
			for(PortalHandle portalIndex : room.portals) {
				arx_assume(portalIndex && size_t(portalIndex) < g_rooms->portals.size());
				const RoomPortal & portal = g_rooms->portals[portalIndex];
				if(PointIn2DPolyXZ(portal, pos.x, pos.z)) {
					float yy;
					if(GetTruePolyY(portal, pos, &yy)) {
						if(height > yy) {
							if(yy >= pos.y && yy - pos.y < nearest_dist) {
								if(portal.plane.normal.y > 0) {
									nearest = portal.room1;
								} else {
									nearest = portal.room0;
								}
								nearest_dist = yy - pos.y;
							}
						}
					}
				}
			}
		}
		
		if(nearest) {
			arx_assert(size_t(nearest) < g_rooms->rooms.size());
			result = nearest;
		}
		
	}
	
	return result;
}

static void ARX_PORTALS_Frustrum_ClearIndexCount(RoomHandle room) {
	
	for(TextureContainer & material : util::dereference(g_rooms->rooms[room].ppTextureContainer)) {
		SMY_ARXMAT & roomMat = material.m_roomBatches[room];
		roomMat.indexCounts[BatchBucket_Opaque] = 0;
		roomMat.indexCounts[BatchBucket_Blended] = 0;
		roomMat.indexCounts[BatchBucket_Multiplicative] = 0;
		roomMat.indexCounts[BatchBucket_Additive] = 0;
		roomMat.indexCounts[BatchBucket_Subtractive] = 0;
	}
	
}

#if ARX_CPU_SELFCHECK
static void cullSelfCheckClearedIndexCounts();
#endif

static void ARX_PORTALS_InitDrawnRooms() {
	
	ARX_PROFILE_FUNC();
	
	arx_assert(g_rooms);
	
	for(RoomPortal & portal : g_rooms->portals) {
		portal.useportal = 0;
	}
	
	// Only ARX_PORTALS_Frustrum_RenderRoomTCullSoft() fills index counts (and lists the room in indexedRooms),
	// ComputePortalVertexBuffer() sets them to 0: the counts of all other rooms are 0 already
	for(RoomHandle room : g_rooms->indexedRooms) {
		arx_assert(size_t(room) < g_rooms->rooms.size());
		ARX_PORTALS_Frustrum_ClearIndexCount(room);
	}
	g_rooms->indexedRooms.clear();
	
	#if ARX_CPU_SELFCHECK
	cullSelfCheckClearedIndexCounts();
	#endif
	
	g_rooms->frustums.resize(g_rooms->rooms.size());
	for(RoomData::Frustums & frustums : g_rooms->frustums) {
		frustums.clear();
	}
	
	g_rooms->visibleRooms.clear();
	
	vPolyWater.clear();
	vPolyLava.clear();
	
	if(pDynamicVertexBuffer) {
		pDynamicVertexBuffer->m_buffer->setData(nullptr, 0, 0, DiscardBuffer);
		dynamicVertices.reset();
	}
	
}

bool IsSphereInFrustrum(const Vec3f & point, const EERIE_FRUSTRUM & frustrum, float radius) {
	
	float dists[4];
	dists[0] = distanceToPoint(frustrum.plane[0], point);
	dists[1] = distanceToPoint(frustrum.plane[1], point);
	dists[2] = distanceToPoint(frustrum.plane[2], point);
	dists[3] = distanceToPoint(frustrum.plane[3], point);
	
	return (dists[0] + radius > 0 && dists[1] + radius > 0 && dists[2] + radius > 0 && dists[3] + radius > 0);
}

//! Whether a sphere (such as EERIEPOLY::center(), EERIEPOLY::radius) is outside of all frustums
static bool isSphereOutsideFrustums(const RoomData::Frustums & frustums, const Vec3f & center, float radius) {
	
	for(const EERIE_FRUSTRUM & frustum : frustums) {
		if(IsSphereInFrustrum(center, frustum, radius)) {
			return false;
		}
	}
	
	return true;
}

/*!
 * Whether the room culling rejects each polygon of a chunk: it has no polygon that may be drawn, or its sphere
 * (which contains theirs, see RoomPolygonChunk) fails the frustum or near plane test.
 */
static bool isRoomPolygonChunkCulled(const RoomPolygonChunk & chunk, const RoomData::Frustums & frustums,
                                     const Plane & nearPlane) {
	
	if(chunk.bounds.radius < 0.f) {
		return true;
	}
	
	if(isSphereOutsideFrustums(frustums, chunk.bounds.origin, chunk.bounds.radius)) {
		return true;
	}
	
	return chunk.bounds.radius < -distanceToPoint(nearPlane, chunk.bounds.origin);
}

/*!
 * Whether the room culling rejects the polygon of an entry: it is never drawn, or the sphere around its bounding
 * sphere (see RoomPolygonSphere) fails the frustum or near plane test. Otherwise only the polygon can tell.
 */
static bool isRoomPolygonSphereCulled(const RoomPolygonSphere & sphere, const Vec3f & chunkCenter,
                                      const RoomData::Frustums & frustums, const Plane & nearPlane) {
	
	if(sphere.radius >= RoomPolygonSphere::unbounded) {
		return sphere.radius == RoomPolygonSphere::hidden;
	}
	
	Vec3f center = chunkCenter + Vec3f(sphere.offset[0], sphere.offset[1], sphere.offset[2]) * RoomPolygonSphere::unit;
	float radius = float(sphere.radius) * RoomPolygonSphere::unit;
	
	if(isSphereOutsideFrustums(frustums, center, radius)) {
		return true;
	}
	
	return radius < -distanceToPoint(nearPlane, center);
}

#if ARX_CPU_SELFCHECK

namespace {

//! An index emission of the room culling: epdata entry and batch bucket
typedef std::pair<size_t, int> CullSelfCheckEmit;

struct CullSelfCheckStats {
	u64 calls = 0;
	u64 entries = 0;
	u64 chunks = 0;
	u64 skipped = 0;
	u64 tested = 0;
	u64 read = 0;
	u64 emitted = 0;
	u64 activations = 0;
	u64 mismatches = 0;
	u64 dataMismatches = 0;
	u64 clearChecks = 0;
	u64 clearMismatches = 0;
	u64 syntheticViews = 0;
	u64 syntheticEntries = 0;
	u64 syntheticChunks = 0;
	u64 syntheticSkipped = 0;
	u64 syntheticTested = 0;
	u64 syntheticRead = 0;
	u64 syntheticEmitted = 0;
	u64 syntheticMismatches = 0;
};

CullSelfCheckStats g_cullSelfCheckStats;
u64 g_cullSelfCheckWarnings = 0;
std::chrono::steady_clock::time_point g_cullSelfCheckLastReport = std::chrono::steady_clock::now();
const RoomData * g_cullSelfCheckLevel = nullptr;
u32 g_cullSelfCheckLevelGeneration = 0;

std::vector<CullSelfCheckEmit> g_cullSelfCheckEmitted;
std::vector<CullSelfCheckEmit> g_cullSelfCheckExpected;
std::vector<Vec2s> g_cullSelfCheckActivated;
std::vector<Vec2s> g_cullSelfCheckExpectedActivated;

bool cullSelfCheckWarn() {
	return g_cullSelfCheckWarnings++ < 50;
}

/*!
 * The per-entry logic of the old loop of ARX_PORTALS_Frustrum_RenderRoomTCullSoft() (without its side effects),
 * reading the polygon: the bucket of the emitted indices, or -1 if the polygon is not drawn
 */
int cullSelfCheckOldEntry(const EP_DATA & epd, const RoomData::Frustums & frustums, const Plane & nearPlane,
                          const Vec3f & camPos) {
	
	auto tile = g_tiles->get(epd.tile);
	
	EERIEPOLY * ep = &tile.polygons()[epd.idx];
	if(!ep->tex) {
		return -1;
	}
	
	if(ep->type & (POLY_IGNORE | POLY_NODRAW | POLY_HIDE)) {
		return -1;
	}
	
	const Vec3f center = ep->center(); // computed with ARX_COMPACT_SCENE_POLY
	if(isSphereOutsideFrustums(frustums, center, ep->radius)) {
		return -1;
	}
	
	if(ep->radius < -distanceToPoint(nearPlane, center)) {
		return -1;
	}
	
	Vec3f nrm = ep->v[2].p - camPos;
	int to = (ep->type & POLY_QUAD) ? 4 : 3;
	
	if(!(ep->type & POLY_DOUBLESIDED) && glm::dot(ep->norm , nrm) > 0.f) {
		if(to == 3 || glm::dot(ep->norm2(), nrm) > 0.f) {
			return -1;
		}
	}
	
	BatchBucket transparencyType;
	
	if(ep->type & POLY_TRANS) {
		if(ep->transval >= 2.f) {
			transparencyType = BatchBucket_Multiplicative;
		} else if(ep->transval >= 1.f) {
			transparencyType = BatchBucket_Additive;
		} else if(ep->transval > 0.f) {
			transparencyType = BatchBucket_Blended;
		} else {
			transparencyType = BatchBucket_Subtractive;
		}
	} else {
		transparencyType = BatchBucket_Opaque;
	}
	
	return int(transparencyType);
}

//! The old loop: emissions for all entries in order
void cullSelfCheckReference(const Room & room, const RoomData::Frustums & frustums, const Plane & nearPlane,
                            const Vec3f & camPos, std::vector<CullSelfCheckEmit> & result) {
	
	result.clear();
	
	for(size_t i = 0; i < room.epdata.size(); i++) {
		int bucket = cullSelfCheckOldEntry(room.epdata[i], frustums, nearPlane, camPos);
		if(bucket >= 0) {
			result.emplace_back(i, bucket);
		}
	}
	
}

//! The old activation sequence: entries whose tile was inactive, from the active tiles before the call
void cullSelfCheckReferenceActivation(const Room & room, std::vector<Vec2s> & result) {
	
	result.clear();
	
	std::vector<bool> activated(size_t(MAX_BKGX) * size_t(MAX_BKGZ), false);
	
	for(const EP_DATA & epd : room.epdata) {
		auto tile = g_tiles->get(epd.tile);
		if(tile.active() || activated[size_t(tile.x) * size_t(MAX_BKGZ) + size_t(tile.y)]) {
			continue;
		}
		result.push_back(epd.tile);
		for(auto neighbour : g_tiles->tilesAround(tile, 1)) {
			activated[size_t(neighbour.x) * size_t(MAX_BKGZ) + size_t(neighbour.y)] = true;
		}
	}
	
}

//! The new culling (chunks and spheres, then the old per-entry logic) for any view
void cullSelfCheckNew(const Room & room, const RoomData::Frustums & frustums, const Plane & nearPlane,
                      const Vec3f & camPos, bool useSpheres, std::vector<CullSelfCheckEmit> & result,
                      u64 & skipped, u64 & tested, u64 & read) {
	
	result.clear();
	
	const RoomPolygonSphere * spheres = (useSpheres && !room.polygonSpheres.empty()) ? room.polygonSpheres.data()
	                                                                                  : nullptr;
	
	size_t entry = 0;
	for(const RoomPolygonChunk & chunk : room.polygonChunks) {
		const size_t end = entry + chunk.count;
		if(isRoomPolygonChunkCulled(chunk, frustums, nearPlane)) {
			entry = end;
			skipped++;
			continue;
		}
		tested += chunk.count;
		for(; entry < end; entry++) {
			if(spheres && isRoomPolygonSphereCulled(spheres[entry], chunk.bounds.origin, frustums, nearPlane)) {
				continue;
			}
			read++;
			int bucket = cullSelfCheckOldEntry(room.epdata[entry], frustums, nearPlane, camPos);
			if(bucket >= 0) {
				result.emplace_back(entry, bucket);
			}
		}
	}
	
	if(entry != room.epdata.size() && cullSelfCheckWarn()) {
		LogWarning << "Room culling self-check: chunks cover " << entry << " of " << room.epdata.size() << " entries";
	}
	
}

template <typename T, typename Describe>
bool cullSelfCheckCompare(RoomHandle roomIndex, const std::vector<T> & actual, const std::vector<T> & expected,
                          const char * what, Describe describe) {
	
	if(actual == expected) {
		return true;
	}
	
	if(cullSelfCheckWarn()) {
		size_t i = 0;
		while(i < actual.size() && i < expected.size() && actual[i] == expected[i]) {
			i++;
		}
		std::ostringstream oss;
		oss << "Room culling self-check mismatch (" << what << "): room " << roomIndex << ", position " << i << ": ";
		if(i < actual.size()) {
			describe(oss, actual[i]);
		} else {
			oss << "end";
		}
		oss << " instead of ";
		if(i < expected.size()) {
			describe(oss, expected[i]);
		} else {
			oss << "end";
		}
		oss << " (" << actual.size() << " vs " << expected.size() << " items)";
		LogWarning << oss.str();
	}
	
	return false;
}

void cullSelfCheckDescribeEmit(std::ostream & os, const CullSelfCheckEmit & emit) {
	os << "entry " << emit.first << " bucket " << emit.second;
}

void cullSelfCheckDescribeTile(std::ostream & os, const Vec2s & tile) {
	os << "tile " << tile.x << "," << tile.y;
}

void cullSelfCheckDataMismatch(RoomHandle roomIndex, size_t entry, const char * what) {
	g_cullSelfCheckStats.dataMismatches++;
	if(cullSelfCheckWarn()) {
		LogWarning << "Room culling self-check: room " << roomIndex << " entry " << entry << ": " << what;
	}
}

//! The culling data must match the epdata and the polygons (containment checked in double precision)
void cullSelfCheckRoomData(RoomHandle roomIndex, const Room & room) {
	
	std::vector<Vec2s> tiles;
	std::vector<bool> seen(size_t(MAX_BKGX) * size_t(MAX_BKGZ), false);
	for(const EP_DATA & epd : room.epdata) {
		size_t index = size_t(epd.tile.x) * size_t(MAX_BKGZ) + size_t(epd.tile.y);
		if(!seen[index]) {
			seen[index] = true;
			tiles.push_back(epd.tile);
		}
	}
	if(tiles != room.polygonTiles) {
		cullSelfCheckDataMismatch(roomIndex, 0, "tile list differs");
	}
	
	if(!room.polygonSpheres.empty() && room.polygonSpheres.size() != room.epdata.size()) {
		cullSelfCheckDataMismatch(roomIndex, 0, "sphere count differs");
		return;
	}
	
	auto contains = [](const Vec3f & center, double radius, const EERIEPOLY & ep) {
		double dx = double(ep.center().x) - double(center.x);
		double dy = double(ep.center().y) - double(center.y);
		double dz = double(ep.center().z) - double(center.z);
		return radius >= std::sqrt(dx * dx + dy * dy + dz * dz) + double(ep.radius) + 0.05;
	};
	
	size_t entry = 0;
	for(const RoomPolygonChunk & chunk : room.polygonChunks) {
		if(chunk.count == 0) {
			cullSelfCheckDataMismatch(roomIndex, entry, "empty chunk");
		}
		for(size_t end = entry + chunk.count; entry < end && entry < room.epdata.size(); entry++) {
			const EP_DATA & epd = room.epdata[entry];
			const EERIEPOLY & ep = g_tiles->get(epd.tile).polygons()[epd.idx];
			bool hidden = !ep.tex || (ep.type & (POLY_IGNORE | POLY_NODRAW | POLY_HIDE));
			if(!hidden && !(chunk.bounds.radius == std::numeric_limits<float>::infinity()
			                || contains(chunk.bounds.origin, double(chunk.bounds.radius), ep))) {
				cullSelfCheckDataMismatch(roomIndex, entry, "polygon outside of the chunk sphere");
			}
			if(room.polygonSpheres.empty()) {
				continue;
			}
			const RoomPolygonSphere & sphere = room.polygonSpheres[entry];
			if(hidden != (sphere.radius == RoomPolygonSphere::hidden)) {
				cullSelfCheckDataMismatch(roomIndex, entry, "hidden flag differs");
			} else if(!hidden && sphere.radius != RoomPolygonSphere::unbounded) {
				Vec3f center = chunk.bounds.origin
				               + Vec3f(sphere.offset[0], sphere.offset[1], sphere.offset[2]) * RoomPolygonSphere::unit;
				if(!contains(center, double(sphere.radius) * double(RoomPolygonSphere::unit), ep)) {
					cullSelfCheckDataMismatch(roomIndex, entry, "polygon outside of its sphere");
				}
			}
		}
	}
	if(entry != room.epdata.size()) {
		cullSelfCheckDataMismatch(roomIndex, entry, "chunks do not cover the entries");
	}
	
}

void cullSelfCheckLevelStats() {
	
	if(g_cullSelfCheckLevel == g_rooms && g_cullSelfCheckLevelGeneration == g_tilePolygonGeneration) {
		return;
	}
	g_cullSelfCheckLevel = g_rooms;
	g_cullSelfCheckLevelGeneration = g_tilePolygonGeneration;
	
	size_t rooms = 0;
	size_t entries = 0;
	size_t tileRuns = 0;
	size_t chunks = 0;
	size_t emptyChunks = 0;
	size_t unbounded = 0;
	size_t tiles = 0;
	size_t tileBytes = 0;
	size_t chunkBytes = 0;
	size_t sphereBytes = 0;
	size_t maxRoomBytes = 0;
	for(RoomHandle roomIndex : g_rooms->rooms.handles()) {
		const Room & room = g_rooms->rooms[roomIndex];
		if(room.epdata.empty()) {
			continue;
		}
		rooms++;
		entries += room.epdata.size();
		for(size_t i = 0; i < room.epdata.size(); i++) {
			if(i == 0 || room.epdata[i].tile != room.epdata[i - 1].tile) {
				tileRuns++;
			}
		}
		chunks += room.polygonChunks.size();
		tiles += room.polygonTiles.size();
		for(const RoomPolygonChunk & chunk : room.polygonChunks) {
			if(chunk.bounds.radius < 0.f) {
				emptyChunks++;
			}
		}
		for(const RoomPolygonSphere & sphere : room.polygonSpheres) {
			if(sphere.radius == RoomPolygonSphere::unbounded) {
				unbounded++;
			}
		}
		size_t roomTileBytes = room.polygonTiles.capacity() * sizeof(Vec2s);
		size_t roomChunkBytes = room.polygonChunks.capacity() * sizeof(RoomPolygonChunk);
		size_t roomSphereBytes = room.polygonSpheres.capacity() * sizeof(RoomPolygonSphere);
		tileBytes += roomTileBytes;
		chunkBytes += roomChunkBytes;
		sphereBytes += roomSphereBytes;
		maxRoomBytes = std::max(maxRoomBytes, roomTileBytes + roomChunkBytes + roomSphereBytes);
		cullSelfCheckRoomData(roomIndex, room);
	}
	
	LogInfo << "Room culling self-check level: " << rooms << " rooms, " << entries << " entries in "
	        << tileRuns << " tile runs, " << tiles << " room tiles, " << chunks << " chunks (" << emptyChunks
	        << " without drawable polygons), " << unbounded << " unbounded spheres; memory: tiles " << tileBytes
	        << " B + chunks " << chunkBytes << " B + spheres " << sphereBytes << " B = "
	        << (tileBytes + chunkBytes + sphereBytes) << " B (" << sizeof(Vec2s) << " + "
	        << sizeof(RoomPolygonChunk) << " + " << sizeof(RoomPolygonSphere) << " B each), max per room "
	        << maxRoomBytes << " B";
	
}

void cullSelfCheckSynthetic(RoomHandle roomIndex, const Room & room, const RoomData::Frustums & frustums,
                            const Vec3f & camPos) {
	
	const u64 frame = g_cullSelfCheckStats.calls;
	
	for(int view = 0; view < 14; view++) {
		
		// Rotate the real view around the camera (yaw in steps of 30 degrees, some pitch), move it and narrow it
		float yaw = glm::radians(30.f * float(view % 12) + float(frame % 7) * 3.f);
		float pitch = glm::radians(float(int((frame + u64(view)) % 3) - 1) * 25.f);
		float cy = std::cos(yaw);
		float sy = std::sin(yaw);
		float cp = std::cos(pitch);
		float sp = std::sin(pitch);
		auto rotate = [&](const Vec3f & v) {
			Vec3f p(v.x, v.y * cp - v.z * sp, v.y * sp + v.z * cp);
			return Vec3f(p.x * cy + p.z * sy, p.y, p.z * cy - p.x * sy);
		};
		float distance = float((frame / 5 + u64(view)) % 4) * 400.f;
		float direction = float(frame % 17) * 0.37f + float(view);
		Vec3f shift(std::cos(direction) * distance, float(int(frame % 5) - 2) * 80.f, std::sin(direction) * distance);
		float inset = float((frame + u64(view)) % 3) * 150.f;
		float nearInset = float(view % 2) * 300.f;
		auto transform = [&](const Plane & plane, float planeInset) {
			Plane result;
			result.normal = rotate(plane.normal);
			result.offset = plane.offset + glm::dot(plane.normal, camPos) - glm::dot(result.normal, camPos)
			                - glm::dot(result.normal, shift) - planeInset;
			return result;
		};
		
		RoomData::Frustums synthetic;
		for(const EERIE_FRUSTRUM & frustum : frustums) {
			EERIE_FRUSTRUM transformed;
			for(size_t i = 0; i < std::size(frustum.plane); i++) {
				transformed.plane[i] = transform(frustum.plane[i], inset);
			}
			synthetic.push_back(transformed);
		}
		if(view >= 12) {
			// A second frustum: the same view turned by 90 degrees
			std::swap(cy, sy);
			cy = -cy;
			for(const EERIE_FRUSTRUM & frustum : frustums) {
				EERIE_FRUSTRUM transformed;
				for(size_t i = 0; i < std::size(frustum.plane); i++) {
					transformed.plane[i] = transform(frustum.plane[i], inset);
				}
				synthetic.push_back(transformed);
			}
		}
		Plane nearPlane = transform(efpPlaneNear, nearInset);
		Vec3f syntheticCamPos = camPos + shift;
		
		cullSelfCheckReference(room, synthetic, nearPlane, syntheticCamPos, g_cullSelfCheckExpected);
		
		for(int useSpheres = 0; useSpheres < 2; useSpheres++) {
			u64 skipped = 0;
			u64 tested = 0;
			u64 read = 0;
			cullSelfCheckNew(room, synthetic, nearPlane, syntheticCamPos, useSpheres != 0, g_cullSelfCheckEmitted,
			                 skipped, tested, read);
			CullSelfCheckStats & stats = g_cullSelfCheckStats;
			stats.syntheticViews++;
			stats.syntheticEntries += room.epdata.size();
			stats.syntheticChunks += room.polygonChunks.size();
			stats.syntheticSkipped += skipped;
			stats.syntheticTested += tested;
			stats.syntheticRead += read;
			stats.syntheticEmitted += g_cullSelfCheckEmitted.size();
			if(!cullSelfCheckCompare(roomIndex, g_cullSelfCheckEmitted, g_cullSelfCheckExpected,
			                         useSpheres ? "synthetic view" : "synthetic view without spheres",
			                         cullSelfCheckDescribeEmit)) {
				stats.syntheticMismatches++;
			}
		}
		
	}
	
}

//! Before the room culling: the reference results, from the state before the call
void cullSelfCheckBegin(const Room & room, const RoomData::Frustums & frustums, const Vec3f & camPos) {
	
	cullSelfCheckLevelStats();
	
	cullSelfCheckReference(room, frustums, efpPlaneNear, camPos, g_cullSelfCheckExpected);
	cullSelfCheckReferenceActivation(room, g_cullSelfCheckExpectedActivated);
	
	g_cullSelfCheckEmitted.clear();
	g_cullSelfCheckActivated.clear();
	
}

//! After the room culling: compare, test synthetic views and report
void cullSelfCheckEnd(RoomHandle roomIndex, const Room & room, const RoomData::Frustums & frustums,
                      const Vec3f & camPos, u64 skipped, u64 tested, u64 read) {
	
	CullSelfCheckStats & stats = g_cullSelfCheckStats;
	stats.calls++;
	stats.entries += room.epdata.size();
	stats.chunks += room.polygonChunks.size();
	stats.skipped += skipped;
	stats.tested += tested;
	stats.read += read;
	stats.emitted += g_cullSelfCheckEmitted.size();
	stats.activations += g_cullSelfCheckActivated.size();
	
	if(!cullSelfCheckCompare(roomIndex, g_cullSelfCheckEmitted, g_cullSelfCheckExpected, "real view",
	                         cullSelfCheckDescribeEmit)) {
		stats.mismatches++;
	}
	if(!cullSelfCheckCompare(roomIndex, g_cullSelfCheckActivated, g_cullSelfCheckExpectedActivated, "activation",
	                         cullSelfCheckDescribeTile)) {
		stats.mismatches++;
	}
	
	cullSelfCheckSynthetic(roomIndex, room, frustums, camPos);
	
	std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
	if(now - g_cullSelfCheckLastReport >= std::chrono::seconds(10)) {
		g_cullSelfCheckLastReport = now;
		LogInfo << "Room culling self-check: " << stats.calls << " calls, " << stats.entries << " entries, "
		        << stats.chunks << " chunks, " << stats.skipped << " skipped, " << stats.tested << " entries tested, "
		        << stats.read << " polygons read, " << stats.emitted << " emitted, " << stats.activations
		        << " activations, " << stats.mismatches << " mismatches, " << stats.dataMismatches
		        << " data mismatches, " << stats.clearMismatches << " uncleared rooms in " << stats.clearChecks
		        << " clears; synthetic: " << stats.syntheticViews << " views, " << stats.syntheticEntries
		        << " entries, " << stats.syntheticChunks << " chunks, " << stats.syntheticSkipped << " skipped, "
		        << stats.syntheticTested << " entries tested, " << stats.syntheticRead << " polygons read, "
		        << stats.syntheticEmitted << " emitted, " << stats.syntheticMismatches << " mismatches";
	}
	
}

} // anonymous namespace

//! After ARX_PORTALS_InitDrawnRooms() cleared the filled rooms, all index counts must be 0
static void cullSelfCheckClearedIndexCounts() {
	
	g_cullSelfCheckStats.clearChecks++;
	
	for(RoomHandle roomIndex : g_rooms->rooms.handles()) {
		for(const TextureContainer & material : util::dereference(g_rooms->rooms[roomIndex].ppTextureContainer)) {
			const SMY_ARXMAT & roomMat = material.m_roomBatches[roomIndex];
			if(roomMat.indexCounts[BatchBucket_Opaque] || roomMat.indexCounts[BatchBucket_Blended]
			   || roomMat.indexCounts[BatchBucket_Multiplicative] || roomMat.indexCounts[BatchBucket_Additive]
			   || roomMat.indexCounts[BatchBucket_Subtractive]) {
				g_cullSelfCheckStats.clearMismatches++;
				if(cullSelfCheckWarn()) {
					LogWarning << "Room culling self-check: room " << roomIndex << " index counts not cleared";
				}
				break;
			}
		}
	}
	
}

#endif // ARX_CPU_SELFCHECK

static EERIE_FRUSTRUM createFrustum(const Vec3f & pos, const RoomPortal & portal, bool cull) {
	
	EERIE_FRUSTRUM frustrum;
	
	if(cull) {
		frustrum.plane[0] = createNormalizedPlane(pos, portal.p[0], portal.p[1]);
		frustrum.plane[1] = createNormalizedPlane(pos, portal.p[3], portal.p[2]);
		frustrum.plane[2] = createNormalizedPlane(pos, portal.p[1], portal.p[3]);
		frustrum.plane[3] = createNormalizedPlane(pos, portal.p[2], portal.p[0]);
	} else {
		frustrum.plane[0] = createNormalizedPlane(pos, portal.p[1], portal.p[0]);
		frustrum.plane[1] = createNormalizedPlane(pos, portal.p[2], portal.p[3]);
		frustrum.plane[2] = createNormalizedPlane(pos, portal.p[3], portal.p[1]);
		frustrum.plane[3] = createNormalizedPlane(pos, portal.p[0], portal.p[2]);
	}
	
	return frustrum;
}

#if ARX_HAVE_3DS
/*
 * Stereo 3D of the top screen (decisions/0010-stereo-3d.md): each eye's image moves sideways by an amount that depends
 * on depth, so through a doorway an eye sees a strip of the room behind that the camera's portal frustum leaves out.
 * In view space a plane of the frustum (through the camera) keeps the points with a*x + b*y + c*z > 0, that is
 * a*(x/z) + b*(y/z) + c > 0 in the image. A point an eye sees inside the portal sits, in the camera's image, at most
 * ctrStereoRelativeImageShift() of the nearest portal corner away from a point inside the portal, along x/z only.
 * Adding |a| times that to c keeps such points: the plane turns about the camera, outward for every depth in front
 * of it (the frustum only grows there). |a| is 0 for a plane through a horizontal edge.
 */
static void widenFrustumForStereo(EERIE_FRUSTRUM & frustum, const RoomPortal & portal, const Vec3f & camPos) {

	const glm::mat4x4 & worldToView = g_preparedCamera.m_worldToView;
	const Vec3f right(worldToView[0][0], worldToView[1][0], worldToView[2][0]);
	const Vec3f forward(worldToView[0][2], worldToView[1][2], worldToView[2][2]);

	float nearest = glm::dot(portal.p[0] - camPos, forward);
	for(const Vec3f & corner : portal.p) {
		nearest = glm::min(nearest, glm::dot(corner - camPos, forward));
	}

	const float shift = ctrStereoRelativeImageShift(nearest);
	if(shift <= 0.f) {
		return;
	}

	for(Plane & plane : frustum.plane) {
		const float widen = std::abs(glm::dot(plane.normal, right)) * shift;
		plane.normal += forward * widen;
		plane.offset -= widen * glm::dot(forward, camPos);
		normalizePlane(plane);
	}

}
#endif

static void CreateScreenFrustrum() {

	ARX_PROFILE_FUNC();
	
	glm::mat4x4 worldToClip = g_preparedCamera.m_viewToClip * g_preparedCamera.m_worldToView;
	
	#if ARX_HAVE_3DS
	// Stereo 3D of the top screen (decisions/0010-stereo-3d.md): the renderer shifts each eye's image sideways by up
	// to this much (NDC of the viewport), so geometry just outside the camera's view shows in one eye at the left or
	// right edge. Scaling the clip x down widens the left and right planes by that margin. 0 in mono.
	const float stereoMargin = std::abs(g_preparedCamera.m_viewToClip[0][0]) * ctrStereoMaxImageShift();
	if(stereoMargin > 0.f) {
		for(int column = 0; column < 4; column++) {
			worldToClip[column][0] /= 1.f + stereoMargin;
		}
	}
	#endif
	
	{
		Plane & plane = g_screenFrustum.plane[0];
		plane.normal.x = worldToClip[0][3] - worldToClip[0][0];
		plane.normal.y = worldToClip[1][3] - worldToClip[1][0];
		plane.normal.z = worldToClip[2][3] - worldToClip[2][0];
		plane.offset   = worldToClip[3][3] - worldToClip[3][0];
		normalizePlane(plane);
	}
	
	{
		Plane & plane = g_screenFrustum.plane[1];
		plane.normal.x = worldToClip[0][3] + worldToClip[0][0];
		plane.normal.y = worldToClip[1][3] + worldToClip[1][0];
		plane.normal.z = worldToClip[2][3] + worldToClip[2][0];
		plane.offset   = worldToClip[3][3] + worldToClip[3][0];
		normalizePlane(plane);
	}
	
	{
		Plane & plane = g_screenFrustum.plane[2];
		plane.normal.x = worldToClip[0][3] - worldToClip[0][1];
		plane.normal.y = worldToClip[1][3] - worldToClip[1][1];
		plane.normal.z = worldToClip[2][3] - worldToClip[2][1];
		plane.offset   = worldToClip[3][3] - worldToClip[3][1];
		normalizePlane(plane);
	}
	
	{
		Plane & plane = g_screenFrustum.plane[3];
		plane.normal.x = worldToClip[0][3] + worldToClip[0][1];
		plane.normal.y = worldToClip[1][3] + worldToClip[1][1];
		plane.normal.z = worldToClip[2][3] + worldToClip[2][1];
		plane.offset   = worldToClip[3][3] + worldToClip[3][1];
		normalizePlane(plane);
	}
	
	{
		Plane & plane = efpPlaneNear;
		plane.normal.x = worldToClip[0][3] + worldToClip[0][2];
		plane.normal.y = worldToClip[1][3] + worldToClip[1][2];
		plane.normal.z = worldToClip[2][3] + worldToClip[2][2];
		plane.offset   = worldToClip[3][3] + worldToClip[3][2];
		normalizePlane(plane);
	}
	
}

void RoomDrawRelease() {
	if(g_rooms) {
		g_rooms->visibleRooms.clear();
		g_rooms->frustums.clear();
	}
}

static void RenderWaterBatch() {
	
	if(!dynamicVertices.nbindices) {
		return;
	}
	
	GRenderer->GetTextureStage(1)->setColorOp(TextureStage::OpModulate4X);
	GRenderer->GetTextureStage(1)->setAlphaOp(TextureStage::OpDisable);
	
	GRenderer->GetTextureStage(2)->setColorOp(TextureStage::OpModulate);
	GRenderer->GetTextureStage(2)->setAlphaOp(TextureStage::OpDisable);
	
	dynamicVertices.draw(Renderer::TriangleList);
	
	GRenderer->GetTextureStage(1)->setColorOp(TextureStage::OpDisable);
	GRenderer->GetTextureStage(2)->setColorOp(TextureStage::OpDisable);
	
}

/*
 * The phase of the texture displacement of a fluid (FluidTextureDisplacement) used to be computed for each vertex
 * and layer. It only depends on the game time, which does not change within a frame (GameTime::now() returns what
 * GameTime::update() stored), and on the period of the fluid, the same for all its layers, so RenderWater() and
 * RenderLava() compute it once per call: the same expression of the same inputs, the same bits for each vertex.
 */
static float FluidTextureOffset(GameInstant time, GameDuration duration) {
	return timeWaveSaw(time, duration) * 2.f * glm::pi<float>();
}

/*
 * The expressions are unchanged. Forced inline so that the constants of each layer are visible to the compiler, which
 * then only does what is exact: a division by 32 becomes a multiplication by 1/32 (the same correctly rounded value of
 * the same real number), a multiplication by a sign of 1 or -1 nothing or a negation (sine and cosine of the finite
 * arguments here are never NaN). Any other divisor stays a division, x * (1 / c) can differ from x / c by 1 ulp.
 */
static arx_force_inline Vec2f FluidTextureDisplacement(const Vec3f & p, float offset,
                                                      float divVar1, float divVar2,
                                                      float divVar4, float addVar1,
                                                      float addVar2, Vec2f sign) {
	
	float u = (p.x + addVar1) / divVar1 + sign.x * glm::sin((p.x + addVar2) / divVar2 + offset) / divVar4;
	float v = (p.z + addVar1) / divVar1 + sign.y * glm::cos((p.z + addVar2) / divVar2 + offset) / divVar4;
	
	return Vec2f(u, v);
}

static float CalculateWaterOffset(GameInstant time) {
	GameDuration duration = 2s * glm::pi<float>();
	return FluidTextureOffset(time, duration);
}

static Vec2f CalculateWaterDisplacement(EERIEPOLY * ep, float offset, int vertIndex, int step) {
	
	const Vec3f & p = ep->v[vertIndex].p;
	
	switch(step) {
	case 0: {
		return FluidTextureDisplacement(p, offset, 1000, 200, 32, 0.f, 0.f, Vec2f(1.f, 1.f));
	}
	case 1: {
		return FluidTextureDisplacement(p, offset, 1000, 200, 28, 30.f, 30, Vec2f(1.f, -1.f));
	}
	case 2: {
		return FluidTextureDisplacement(p, offset, 1000, 200, 40, 60.f, 60, Vec2f(-1.f, -1.f));
	}
	default:
		return Vec2f(0.f);
	}
}

static float CalculateLavaOffset(GameInstant time) {
	GameDuration duration = 4s * glm::pi<float>();
	return FluidTextureOffset(time, duration);
}

static Vec2f CalculateLavaDisplacement(EERIEPOLY * ep, float offset, int vertIndex, int step) {
	
	const Vec3f & p = ep->v[vertIndex].p;
	
	switch(step) {
	case 0: {
		return FluidTextureDisplacement(p, offset, 1000, 200, 20, 0.f, 0.f, Vec2f(1.f, 1.f));
	}
	case 1: {
		return FluidTextureDisplacement(p, offset, 1000, 100, 10, 0.f, 0.f, Vec2f(1.f, 1.f));
	}
	case 2: {
		return FluidTextureDisplacement(p, offset, 600, 160, 11, 0.f, 0.f, Vec2f(1.f, 1.f));
	}
	default:
		return Vec2f(0.f);
	}
}

#if ARX_HAVE_3DS
/*
 * Only the first texture coordinate set of the fluid vertices: the 3DS renderer draws SMY_VERTEX3 with the world
 * shader, which reads uv[0] alone (the vertex loader skips uv[1] and uv[2] as padding, CtrSystem.c), with texture
 * stage 0 only, and nothing else reads the dynamic vertex buffer. uv[1] and uv[2] are left as they are: positions,
 * colours, uv[0], indices and batches, all the GPU gets, are unchanged.
 */
const int FTVU_STEP_COUNT = 1;
#else
const int FTVU_STEP_COUNT = 3; // For fTv and fTu calculations
#endif

#if ARX_CPU_SELFCHECK

namespace {

struct FluidSelfCheckStats {
	u64 waterVertices = 0;
	u64 lavaVertices = 0;
	u64 uvSets = 0;
	u64 uvMismatches = 0;
	u64 waterPolys = 0;
	u64 lavaPolys = 0;
	u64 scrollMismatches = 0;
	u64 fallVertices = 0;
	u64 fallPolys = 0;
};

FluidSelfCheckStats g_fluidSelfCheckStats;
u64 g_fluidSelfCheckWarnings = 0;
std::chrono::steady_clock::time_point g_fluidSelfCheckLastReport = std::chrono::steady_clock::now();

// The per-vertex and per-layer computation RenderWater() and RenderLava() replaced, verbatim

Vec2f fluidSelfCheckOldDisplacement(const Vec3f & p, GameInstant time,
                                    float divVar1, float divVar2, GameDuration duration,
                                    float divVar4, float addVar1,
                                    float addVar2, Vec2f sign) {
	
	float offset = timeWaveSaw(time, duration) * 2.f * glm::pi<float>();
	
	float u = (p.x + addVar1) / divVar1 + sign.x * glm::sin((p.x + addVar2) / divVar2 + offset) / divVar4;
	float v = (p.z + addVar1) / divVar1 + sign.y * glm::cos((p.z + addVar2) / divVar2 + offset) / divVar4;
	
	return Vec2f(u, v);
}

Vec2f fluidSelfCheckOldWater(EERIEPOLY * ep, GameInstant time, int vertIndex, int step) {
	
	const Vec3f & p = ep->v[vertIndex].p;
	GameDuration duration = 2s * glm::pi<float>();
	
	switch(step) {
	case 0: {
		return fluidSelfCheckOldDisplacement(p, time, 1000, 200, duration, 32, 0.f, 0.f, Vec2f(1.f, 1.f));
	}
	case 1: {
		return fluidSelfCheckOldDisplacement(p, time, 1000, 200, duration, 28, 30.f, 30, Vec2f(1.f, -1.f));
	}
	case 2: {
		return fluidSelfCheckOldDisplacement(p, time, 1000, 200, duration, 40, 60.f, 60, Vec2f(-1.f, -1.f));
	}
	default:
		return Vec2f(0.f);
	}
}

Vec2f fluidSelfCheckOldLava(EERIEPOLY * ep, GameInstant time, int vertIndex, int step) {
	
	const Vec3f & p = ep->v[vertIndex].p;
	GameDuration duration = 4s * glm::pi<float>();
	
	switch(step) {
	case 0: {
		return fluidSelfCheckOldDisplacement(p, time, 1000, 200, duration, 20, 0.f, 0.f, Vec2f(1.f, 1.f));
	}
	case 1: {
		return fluidSelfCheckOldDisplacement(p, time, 1000, 100, duration, 10, 0.f, 0.f, Vec2f(1.f, 1.f));
	}
	case 2: {
		return fluidSelfCheckOldDisplacement(p, time, 600, 160, duration, 11, 0.f, 0.f, Vec2f(1.f, 1.f));
	}
	default:
		return Vec2f(0.f);
	}
}

void fluidSelfCheckUv(const char * fluid, const EERIEPOLY * ep, int vertIndex, int step, Vec2f actual,
                      Vec2f expected) {
	
	g_fluidSelfCheckStats.uvSets++;
	if(std::memcmp(&actual, &expected, sizeof(actual)) == 0) {
		return;
	}
	
	g_fluidSelfCheckStats.uvMismatches++;
	if(g_fluidSelfCheckWarnings++ < 50) {
		const Vec3f & p = ep->v[vertIndex].p;
		std::ostringstream oss;
		oss.precision(std::numeric_limits<float>::max_digits10);
		oss << "Fluid self-check mismatch (" << fluid << "): uv[" << step << "] of the vertex at " << p.x << ", "
		    << p.y << ", " << p.z << " is " << actual.x << ", " << actual.y << " instead of " << expected.x << ", "
		    << expected.y;
		LogWarning << oss.str();
	}
	
}

//! A texture coordinate set RenderWater() wrote for a vertex, against the old per-vertex and per-layer computation
void fluidSelfCheckWater(EERIEPOLY * ep, int vertIndex, int step, Vec2f uv) {
	
	Vec2f expected = fluidSelfCheckOldWater(ep, g_gameTime.now(), vertIndex, step);
	if(ep->type & POLY_FALL) {
		expected.y += timeWaveSaw(g_gameTime.now(), 4s);
	}
	
	if(step == 0) {
		g_fluidSelfCheckStats.waterVertices++;
		if(ep->type & POLY_FALL) {
			g_fluidSelfCheckStats.fallVertices++;
		}
	}
	fluidSelfCheckUv("water", ep, vertIndex, step, uv, expected);
	
}

//! A texture coordinate set RenderLava() wrote for a vertex, against the old per-vertex and per-layer computation
void fluidSelfCheckLava(EERIEPOLY * ep, int vertIndex, int step, Vec2f uv) {
	
	Vec2f expected = fluidSelfCheckOldLava(ep, g_gameTime.now(), vertIndex, step);
	
	if(step == 0) {
		g_fluidSelfCheckStats.lavaVertices++;
	}
	fluidSelfCheckUv("lava", ep, vertIndex, step, uv, expected);
	
}

//! The uv scroll of ARX_PORTALS_Frustrum_RenderRoomTCullSoft(), against the old per-polygon computation
void fluidSelfCheckScroll(const char * fluid, u64 & polys, const EERIEPOLY * ep, float scroll, float expected) {

	polys++;
	if(ep->type & POLY_FALL) {
		g_fluidSelfCheckStats.fallPolys++;
	}
	if(std::memcmp(&scroll, &expected, sizeof(scroll)) == 0) {
		return;
	}
	
	g_fluidSelfCheckStats.scrollMismatches++;
	if(g_fluidSelfCheckWarnings++ < 50) {
		std::ostringstream oss;
		oss.precision(std::numeric_limits<float>::max_digits10);
		oss << "Fluid self-check mismatch (" << fluid << " uv scroll): " << scroll << " instead of " << expected;
		LogWarning << oss.str();
	}
	
}

void fluidSelfCheckReport() {
	
	std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
	if(now - g_fluidSelfCheckLastReport < std::chrono::seconds(10)) {
		return;
	}
	g_fluidSelfCheckLastReport = now;
	
	const FluidSelfCheckStats & stats = g_fluidSelfCheckStats;
	LogInfo << "Fluid self-check: " << stats.waterVertices << " water vertices (" << stats.fallVertices
	        << " on falls), " << stats.lavaVertices << " lava vertices, " << stats.uvSets << " uv sets ("
	        << FTVU_STEP_COUNT << " per vertex), " << stats.uvMismatches << " mismatches; uv scroll: "
	        << stats.waterPolys << " water and " << stats.lavaPolys << " lava polygons (" << stats.fallPolys
	        << " falls), " << stats.scrollMismatches << " mismatches";
	
}

} // anonymous namespace

#endif // ARX_CPU_SELFCHECK

static void RenderWater() {
	
	ARX_PROFILE_FUNC();
	
	ARX_PROFILE_COUNT("water polys", vPolyWater.size());
	
	#if ARX_CPU_SELFCHECK
	fluidSelfCheckReport();
	#endif
	
	if(vPolyWater.empty()) {
		return;
	}
	
	size_t iNbIndice = 0;
	int iNb = vPolyWater.size();
	
	dynamicVertices.lock(iNb * 4);
	
	UseRenderState state(render3D().depthWrite(false).cull().depthOffset(8).blend(BlendDstColor, BlendOne));
	
	GRenderer->SetTexture(0, enviro);
	GRenderer->SetTexture(1, enviro);
	GRenderer->SetTexture(2, enviro);
	
	unsigned short * indices = dynamicVertices.indices.data();
	
	// Both used to be computed for each vertex and layer, from the game time, which is the same for the whole frame
	// (see FluidTextureOffset): the same bits
	const float waveOffset = CalculateWaterOffset(g_gameTime.now());
	const float fallScroll = timeWaveSaw(g_gameTime.now(), 4s);
	
	while(iNb--) {
		EERIEPOLY * ep = vPolyWater[iNb];
		
		unsigned short iNbVertex = (ep->type & POLY_QUAD) ? 4 : 3;
		SMY_VERTEX3 * pVertex = dynamicVertices.append(iNbVertex);
		
		if(!pVertex) {
			dynamicVertices.unlock();
			RenderWaterBatch();
			dynamicVertices.reset();
			dynamicVertices.lock((iNb + 1) * 4);
			iNbIndice = 0;
			indices = dynamicVertices.indices.data();
			pVertex = dynamicVertices.append(iNbVertex);
		}
		
		for(int j = 0; j < iNbVertex; ++j) {
			
			pVertex->p = ep->v[j].p;
			pVertex->color = Color::gray(0.314f).toRGBA();
			
			for(int i = 0; i < FTVU_STEP_COUNT; ++i) {
				Vec2f uv = CalculateWaterDisplacement(ep, waveOffset, j, i);
				if(ep->type & POLY_FALL) {
					uv.y += fallScroll;
				}
				#if ARX_CPU_SELFCHECK
				fluidSelfCheckWater(ep, j, i, uv);
				#endif
				pVertex->uv[i] = uv;
			}
			pVertex++;
			
			if(j == 2) {
				*indices++ = iNbIndice++;
				*indices++ = iNbIndice++;
				*indices++ = iNbIndice++;
				dynamicVertices.nbindices += 3;
			}
			
		}
		
		if(iNbVertex == 4) {
			*indices++ = iNbIndice++;
			*indices++ = iNbIndice - 2;
			*indices++ = iNbIndice - 3;
			dynamicVertices.nbindices += 3;
		}
		
	}
	
	dynamicVertices.unlock();
	RenderWaterBatch();
	dynamicVertices.done();
	
	vPolyWater.clear();
	
}

static void RenderLavaBatch() {
	
	if(!dynamicVertices.nbindices) {
		return;
	}
	
	RenderState baseState = render3D().depthWrite(false).cull().depthOffset(8);
	
	GRenderer->GetTextureStage(0)->setColorOp(TextureStage::OpModulate2X);
	
	GRenderer->GetTextureStage(1)->setColorOp(TextureStage::OpModulate4X);
	GRenderer->GetTextureStage(1)->setAlphaOp(TextureStage::OpDisable);
	
	GRenderer->GetTextureStage(2)->setColorOp(TextureStage::OpModulate);
	GRenderer->GetTextureStage(2)->setAlphaOp(TextureStage::OpDisable);
	
	{
		UseRenderState state(baseState.blend(BlendDstColor, BlendOne));
		dynamicVertices.draw(Renderer::TriangleList);
	}
	
	GRenderer->GetTextureStage(0)->setColorOp(TextureStage::OpModulate);
	
	{
		UseRenderState state(baseState.blend(BlendZero, BlendInvSrcColor));
		dynamicVertices.draw(Renderer::TriangleList);
	}
	
	GRenderer->GetTextureStage(1)->setColorOp(TextureStage::OpDisable);
	GRenderer->GetTextureStage(2)->setColorOp(TextureStage::OpDisable);
	
}

static void RenderLava() {
	
	ARX_PROFILE_FUNC();
	
	ARX_PROFILE_COUNT("lava polys", vPolyLava.size());
	
	if(vPolyLava.empty()) {
		return;
	}
	
	size_t iNbIndice = 0;
	int iNb = vPolyLava.size();
	
	dynamicVertices.lock(iNb * 4);
	
	GRenderer->SetTexture(0, enviro);
	GRenderer->SetTexture(1, enviro);
	GRenderer->SetTexture(2, enviro);
	
	unsigned short * indices = dynamicVertices.indices.data();
	
	// Used to be computed for each vertex and layer, from the game time, which is the same for the whole frame (see
	// FluidTextureOffset): the same bits
	const float waveOffset = CalculateLavaOffset(g_gameTime.now());
	
	while(iNb--) {
		EERIEPOLY * ep = vPolyLava[iNb];
		
		unsigned short iNbVertex = (ep->type & POLY_QUAD) ? 4 : 3;
		SMY_VERTEX3 * pVertex = dynamicVertices.append(iNbVertex);
		
		if(!pVertex) {
			dynamicVertices.unlock();
			RenderLavaBatch();
			dynamicVertices.reset();
			dynamicVertices.lock((iNb + 1) * 4);
			iNbIndice = 0;
			indices = dynamicVertices.indices.data();
			pVertex = dynamicVertices.append(iNbVertex);
		}
		
		for(int j = 0; j < iNbVertex; ++j) {
			pVertex->p = ep->v[j].p;
			pVertex->color = Color::gray(0.4f).toRGBA();
			for(int i = 0; i < FTVU_STEP_COUNT; ++i) {
				Vec2f uv = CalculateLavaDisplacement(ep, waveOffset, j, i);
				#if ARX_CPU_SELFCHECK
				fluidSelfCheckLava(ep, j, i, uv);
				#endif
				pVertex->uv[i] = uv;
			}
			pVertex++;
			if(j == 2) {
				*indices++ = iNbIndice++;
				*indices++ = iNbIndice++;
				*indices++ = iNbIndice++;
				dynamicVertices.nbindices += 3;
			}
		}
		if(iNbVertex == 4) {
			*indices++ = iNbIndice++;
			*indices++ = iNbIndice - 2;
			*indices++ = iNbIndice - 3;
			dynamicVertices.nbindices += 3;
		}
	}
	
	dynamicVertices.unlock();
	RenderLavaBatch();
	dynamicVertices.done();
	
	vPolyLava.clear();
}

/*!
 * The vertex writes of the room culling (colours, water and lava uvs), done later in the frame by
 * flushRoomVertexWrites(). The culling runs in the engine's update, while the GPU may still draw the last frame from
 * the same room vertex buffers: on the 3DS the first write then waits for the GPU unless the buffer has a second block,
 * which heavy levels have no linear memory for (vb reserve refusals; 15-16 ms per frame in the town of level 11,
 * owner's trace 20.10). Done at the start of ARX_SCENE_Render instead, the rest of the update (entities, particles)
 * runs meanwhile and the frame waits less, or not at all. The colours are computed in the culling as before
 * (ApplyTileLights into PendingPolyWrite::colors), only the copy moves.
 */
namespace {

enum RoomVertexWrite : u8 {
	RoomVertexWriteNone = 0,
	RoomVertexWriteColor = 1 << 0, //!< copy PendingPolyWrite::colors
	RoomVertexWriteWhite = 1 << 1, //!< glowing polygon: white
	RoomVertexWriteLava = 1 << 2, //!< ManageLava_VertexBuffer
	RoomVertexWriteWater = 1 << 3, //!< ManageWater_VertexBuffer
};

//! The colours are copied at the culling, while the polygon is in the cache: the flush reads only these records
//! (and the polygon for water and lava): reading every polygon again cost 3-4 ms per frame on the console (hw-2245)
struct PendingPolyWrite {
	EERIEPOLY * ep;
	u32 vertexOffset;
	unsigned short indices[4];
	ColorRGBA colors[4];
	u8 count;
	u8 writes;
};

struct PendingRoomWrites {
	RoomHandle room;
	size_t begin;
	size_t end;
};

std::vector<PendingPolyWrite> g_pendingPolyWrites;
std::vector<PendingRoomWrites> g_pendingRoomWrites;
float g_pendingLavaScroll = 0.f;
float g_pendingWaterScroll = 0.f;

} // anonymous namespace

static void discardRoomVertexWrites() {
	g_pendingPolyWrites.clear();
	g_pendingRoomWrites.clear();
}

#if ARX_HAVE_3DS
static void discardRoomFogFlags();
#endif

static void flushRoomVertexWrites() {
	
	ARX_PROFILE_FUNC();
	
	if(!g_rooms) {
		discardRoomVertexWrites();
		return;
	}
	
	for(const PendingRoomWrites & pending : g_pendingRoomWrites) {
		
		Room & room = g_rooms->rooms[pending.room];
		if(!room.pVertexBuffer || pending.begin == pending.end) {
			continue;
		}
		SMY_VERTEX * pMyVertex = room.pVertexBuffer->lock(NoOverwrite);
		
		for(size_t i = pending.begin; i < pending.end; i++) {
			
			const PendingPolyWrite & write = g_pendingPolyWrites[i];
			SMY_VERTEX * vertices = &pMyVertex[write.vertexOffset];
			
			if(write.writes & (RoomVertexWriteWhite | RoomVertexWriteColor)) {
				for(u8 k = 0; k < write.count; k++) {
					vertices[write.indices[k]].color = write.colors[k];
				}
			}
			
			if(write.writes & RoomVertexWriteLava) {
				ManageLava_VertexBuffer(write.ep, g_pendingLavaScroll, vertices);
			} else if(write.writes & RoomVertexWriteWater) {
				ManageWater_VertexBuffer(write.ep, g_pendingWaterScroll, vertices);
			}
			
		}
		
		room.pVertexBuffer->unlock();
		
	}
	
	discardRoomVertexWrites();
}

/*!
 * Steady wall light (g_steadyWallLight, decisions/0033-town-perf.md): per room and epdata entry, the
 * tileSteadyLightKey the colours in the room vertex buffer were computed with (0: none kept). While the key of the
 * polygon's tile stays the same, the culling neither lights the polygon again nor writes its colours: the vertex buffer
 * still holds them (the second block of a Dynamic buffer gets them with the vertices drawn, see CtrVertexBuffer).
 * Built when a room is first culled, dropped with the rooms and when written colours were not flushed.
 */
static std::vector<std::vector<u32>> g_roomLightKeys;

static u32 * roomLightKeys(RoomHandle roomIndex, const Room & room) {
	if(g_roomLightKeys.size() < g_rooms->rooms.size()) {
		g_roomLightKeys.resize(g_rooms->rooms.size());
	}
	std::vector<u32> & keys = g_roomLightKeys[size_t(roomIndex)];
	if(keys.size() != room.epdata.size()) {
		keys.assign(room.epdata.size(), 0u);
	}
	return keys.data();
}

//! tileSteadyLightKey once per tile and frame
static std::vector<u32> g_tileLightKeys;
static std::vector<u16> g_tileLightKeysFrame;
static u16 g_lightKeysFrame = 0;

static u32 tileLightKeyThisFrame(Vec2s index) {
	const size_t i = size_t(index.x) * size_t(MAX_BKGZ) + size_t(index.y);
	if(g_tileLightKeys.empty()) {
		g_tileLightKeys.assign(size_t(MAX_BKGX) * size_t(MAX_BKGZ), 0u);
		g_tileLightKeysFrame.assign(size_t(MAX_BKGX) * size_t(MAX_BKGZ), 0);
	}
	if(g_tileLightKeysFrame[i] != g_lightKeysFrame) {
		g_tileLightKeysFrame[i] = g_lightKeysFrame;
		g_tileLightKeys[i] = tileSteadyLightKey(index);
	}
	return g_tileLightKeys[i];
}

static void nextLightKeysFrame() {
	g_lightKeysFrame++;
	if(g_lightKeysFrame == 0) { // wrapped: a stored frame could match again
		std::fill(g_tileLightKeysFrame.begin(), g_tileLightKeysFrame.end(), u16(0));
		g_lightKeysFrame = 1;
	}
}

void ARX_SCENE_DiscardRoomVertexWrites() {
	size_t bytes = g_pendingPolyWrites.capacity() * sizeof(PendingPolyWrite)
	             + g_pendingRoomWrites.capacity() * sizeof(PendingRoomWrites);
	std::vector<PendingPolyWrite>().swap(g_pendingPolyWrites);
	std::vector<PendingRoomWrites>().swap(g_pendingRoomWrites);
	std::vector<std::vector<u32>>().swap(g_roomLightKeys);
	std::vector<u32>().swap(g_tileLightKeys);
	std::vector<u16>().swap(g_tileLightKeysFrame);
	g_lightKeysFrame = 0;
	if(bytes) LogInfo << "Level memory cleanup: pending room writes " << bytes << " bytes";
	#if ARX_HAVE_3DS
	discardRoomFogFlags(); // the rooms are freed or rebuilt
	#endif
}

#if ARX_HAVE_3DS

/*!
 * Which polygons of a room the culling may leave out past the end of the fog without reading them (see
 * ARX_PORTALS_Frustrum_RenderRoomTCullSoft): all but the blended transparent ones (transval between 0 and 1, which the
 * black fog of the transparent passes makes darken what is behind them) and water and lava (drawn again by their own
 * passes). Per epdata entry and per polygon chunk (a chunk keeps its polygons if any entry must stay), built when the
 * room is first culled: the polygon kinds do not change while the level is loaded.
 */
struct RoomFogFlags {
	std::vector<u8> keepEntry;
	std::vector<u8> keepChunk;
};

static std::vector<RoomFogFlags> g_roomFogFlags;

static void discardRoomFogFlags() {
	std::vector<RoomFogFlags>().swap(g_roomFogFlags);
}

static const RoomFogFlags & roomFogFlags(RoomHandle roomIndex, const Room & room) {
	
	if(g_roomFogFlags.size() < g_rooms->rooms.size()) {
		g_roomFogFlags.resize(g_rooms->rooms.size());
	}
	
	RoomFogFlags & flags = g_roomFogFlags[size_t(roomIndex)];
	if(flags.keepEntry.size() == room.epdata.size() && flags.keepChunk.size() == room.polygonChunks.size()) {
		return flags;
	}
	
	flags.keepEntry.assign(room.epdata.size(), 0);
	for(size_t entry = 0; entry < room.epdata.size(); entry++) {
		const EP_DATA & epd = room.epdata[entry];
		const EERIEPOLY & ep = g_tiles->get(epd.tile).polygons()[epd.idx];
		const bool blended = (ep.type & POLY_TRANS) && ep.transval > 0.f && ep.transval < 1.f;
		flags.keepEntry[entry] = u8(blended || (ep.type & (POLY_WATER | POLY_LAVA)));
	}
	
	flags.keepChunk.assign(room.polygonChunks.size(), 0);
	size_t entry = 0;
	for(size_t i = 0; i < room.polygonChunks.size(); i++) {
		for(size_t end = entry + room.polygonChunks[i].count; entry < end && entry < room.epdata.size(); entry++) {
			flags.keepChunk[i] |= flags.keepEntry[entry];
		}
	}
	
	return flags;
}

#endif

static void ARX_PORTALS_Frustrum_RenderRoomTCullSoft(RoomHandle roomIndex, const Vec3f & camPos) {
	
	ARX_PROFILE_FUNC();
	
	const RoomData::Frustums & frustums = g_rooms->frustums[roomIndex];
	if(frustums.empty()) {
		return;
	}
	
	Room & room = g_rooms->rooms[roomIndex];
	if(!room.pVertexBuffer) {
		// No need to spam this for every frame as there will already be an
		// earlier warning
		LogDebug("no vertex data for room " << roomIndex);
		return;
	}
	
	arx_assert(room.polygonSpheres.empty() || room.polygonSpheres.size() == room.epdata.size());
	
	#if ARX_CPU_SELFCHECK
	cullSelfCheckBegin(room, frustums, camPos);
	#endif
	
	// The vertex writes go to g_pendingPolyWrites (see flushRoomVertexWrites)
	PendingRoomWrites & pendingRoom = g_pendingRoomWrites.emplace_back();
	pendingRoom.room = roomIndex;
	pendingRoom.begin = g_pendingPolyWrites.size();
	
	g_rooms->indexedRooms.push_back(roomIndex);
	
	// The per-entry loop did this for every entry in order: it only did something for the first entry of a tile,
	// as tilesAround() includes the tile (nothing makes a tile inactive during the frame). The light lists of the
	// tiles (ComputeTileLights) do not depend on the culling below, which only reads them (ApplyTileLights).
	for(Vec2s index : room.polygonTiles) {
		auto tile = g_tiles->get(index);
		if(!tile.active()) {
			#if ARX_CPU_SELFCHECK
			g_cullSelfCheckActivated.push_back(index);
			#endif
			for(auto neighbour : g_tiles->tilesAround(tile, 1)) {
				if(!neighbour.active()) {
					neighbour.setActive();
					ComputeTileLights(neighbour);
				}
			}
		}
	}
	
	[[maybe_unused]] size_t testedPolys = 0;
	[[maybe_unused]] size_t readPolys = 0;
	[[maybe_unused]] size_t skippedChunks = 0;
	[[maybe_unused]] size_t drawnPolys = 0;
	
	const RoomPolygonSphere * spheres = room.polygonSpheres.empty() ? nullptr : room.polygonSpheres.data();
	const RoomPolygonChunk * chunk = room.polygonChunks.data();
	[[maybe_unused]] const RoomPolygonChunk * chunksEnd = chunk + room.polygonChunks.size();
	Vec3f chunkCenter(0.f);
	size_t chunkEnd = 0;
	
	// The uv scroll of the lava and water falls used to be computed for each of their polygons, from the game time,
	// which is the same for the whole frame (GameTime::now() returns what GameTime::update() stored): the same bits
	const float lavaScroll = timeWaveSaw(g_gameTime.now(), 12s);
	const float waterScroll = timeWaveSaw(g_gameTime.now(), 1s);
	g_pendingLavaScroll = lavaScroll;
	g_pendingWaterScroll = waterScroll;
	
	#if ARX_HAVE_3DS
	// Polygons wholly beyond the end of the fog are drawn in the fog colour, which the frame is cleared with: the
	// opaque ones (and the additive kinds, which add the black fog of the transparent passes) are left out, unlit and
	// undrawn. The rooms are found up to 1.1 times the fog end (ARX_PORTALS_Frustrum_ComputeRoom) and a big room
	// reaches farther, most so under load (decisions/0033-town-perf.md). The fog is linear in view depth, which is at
	// least the distance to the near plane; with a margin for the fog table. Not with infravision (no fog then).
	const float fogCullDistance = player.m_improve ? std::numeric_limits<float>::infinity()
	                                               : fZFogEnd * g_camera->cdepth * 1.02f + 10.f;
	const RoomFogFlags & fogFlags = roomFogFlags(roomIndex, room);
	[[maybe_unused]] size_t fogCulled = 0;
	#endif
	
	u32 * lightKeys = roomLightKeys(roomIndex, room);
	[[maybe_unused]] size_t lightKept = 0;
	
	for(size_t entry = 0; entry < room.epdata.size(); entry++) {
		
		if(entry == chunkEnd) {
			arx_assert(chunk != chunksEnd && chunk->count > 0);
			chunkEnd = entry + chunk->count;
			// Only if the tests below reject each entry of the chunk
			if(isRoomPolygonChunkCulled(*chunk, frustums, efpPlaneNear)) {
				skippedChunks++;
				chunk++;
				entry = chunkEnd - 1;
				continue;
			}
			#if ARX_HAVE_3DS
			if(!fogFlags.keepChunk[size_t(chunk - room.polygonChunks.data())]
			   && distanceToPoint(efpPlaneNear, chunk->bounds.origin) - chunk->bounds.radius > fogCullDistance) {
				fogCulled += chunk->count;
				chunk++;
				entry = chunkEnd - 1;
				continue;
			}
			#endif
			testedPolys += chunk->count;
			chunkCenter = chunk->bounds.origin;
			chunk++;
		}
		
		// Only if the tests below reject the entry, without reading the polygon
		if(spheres && isRoomPolygonSphereCulled(spheres[entry], chunkCenter, frustums, efpPlaneNear)) {
			continue;
		}
		
		#if ARX_HAVE_3DS
		if(!fogFlags.keepEntry[entry] && spheres && spheres[entry].radius < RoomPolygonSphere::unbounded) {
			const RoomPolygonSphere & sphere = spheres[entry];
			Vec3f center = chunkCenter
			               + Vec3f(sphere.offset[0], sphere.offset[1], sphere.offset[2]) * RoomPolygonSphere::unit;
			float radius = float(sphere.radius) * RoomPolygonSphere::unit;
			if(distanceToPoint(efpPlaneNear, center) - radius > fogCullDistance) {
				fogCulled++;
				continue;
			}
		}
		#endif
		
		readPolys++;
		
		const EP_DATA & epd = room.epdata[entry];
		auto tile = g_tiles->get(epd.tile);
		
		EERIEPOLY * ep = &tile.polygons()[epd.idx];
		if(!ep->tex) {
			continue;
		}
		
		if(ep->type & (POLY_IGNORE | POLY_NODRAW | POLY_HIDE)) {
			continue;
		}
		
		const Vec3f center = ep->center(); // computed with ARX_COMPACT_SCENE_POLY
		if(isSphereOutsideFrustums(frustums, center, ep->radius)) {
			continue;
		}
		
		if(ep->radius < -distanceToPoint(efpPlaneNear, center)) {
			continue;
		}
		
		Vec3f nrm = ep->v[2].p - camPos;
		int to = (ep->type & POLY_QUAD) ? 4 : 3;
		
		if(!(ep->type & POLY_DOUBLESIDED) && glm::dot(ep->norm , nrm) > 0.f) {
			if(to == 3 || glm::dot(ep->norm2(), nrm) > 0.f) {
				continue;
			}
		}
		
		drawnPolys++;
		
		BatchBucket transparencyType;
		
		if(ep->type & POLY_TRANS) {
			if(ep->transval >= 2.f) {
				transparencyType = BatchBucket_Multiplicative;
			} else if(ep->transval >= 1.f) {
				transparencyType = BatchBucket_Additive;
			} else if(ep->transval > 0.f) {
				transparencyType = BatchBucket_Blended;
			} else {
				transparencyType = BatchBucket_Subtractive;
			}
		} else {
			transparencyType = BatchBucket_Opaque;
		}
		
		SMY_ARXMAT & roomMat = ep->tex->m_roomBatches[roomIndex];
		
		#if ARX_CPU_SELFCHECK
		g_cullSelfCheckEmitted.emplace_back(entry, int(transparencyType));
		#endif
		
		u32 & indexCount = roomMat.indexCounts[transparencyType];
		unsigned short * indices = room.indexBuffer.data() + roomMat.indexOffsets[transparencyType] + indexCount;
		
		*indices++ = ep->uslInd[0];
		*indices++ = ep->uslInd[1];
		*indices++ = ep->uslInd[2];
		indexCount += 3;
		
		if(to == 4) {
			*indices++ = ep->uslInd[3];
			*indices++ = ep->uslInd[2];
			*indices++ = ep->uslInd[1];
			indexCount += 3;
		}
		
		u8 writes = RoomVertexWriteNone;
		ColorRGBA colors[4] = { };
		
		if(!player.m_improve) { // Normal View...
			
			if(ep->type & POLY_GLOW) {
				writes |= RoomVertexWriteWhite;
			} else  if(!(ep->type & POLY_TRANS)) {
				const u32 key = tileLightKeyThisFrame(epd.tile);
				if(key != 0 && lightKeys[entry] == key) {
					lightKept++; // the vertex buffer has these colours already
				} else {
					ApplyTileLights(ep, epd.tile, colors);
					writes |= RoomVertexWriteColor;
					lightKeys[entry] = key;
				}
			}
			
		} else if(!(ep->type & POLY_TRANS)) { // Improve Vision Activated
			
			ApplyTileLights(ep, epd.tile, colors);
			bool valid = true;
			for(int k = 0; k < to; k++) {
				
				float lr = Color4f::fromRGBA(colors[k]).r;
				
				Vec4f p = worldToClipSpace(ep->v[1].p);
				if(p.w <= 0.f || p.z <= 0.f) {
					valid = false;
					break;
				}
				
				float dd = 1.f / p.w;
				dd = glm::clamp(dd, 0.f, 1.f);
				const Vec3f norm = ep->nrml(k);
				float fb = ((1.f - dd) * 6.f + glm::abs(norm.x) + glm::abs(norm.y)) * 0.125f;
				float fr = ((0.6f - dd) * 6.f + glm::abs(norm.z) + glm::abs(norm.y)) * 0.125f;
				if(fr < 0.f) {
					fr = 0.f;
				} else {
					fr = std::max(lr, fr);
				}
				
				colors[k] = Color3f(fr, 0.12f, fb).toRGB();
				
			}
			
			if(!valid) {
				continue;
			}
			writes |= RoomVertexWriteColor;
			lightKeys[entry] = 0;
			
		}
		
		if(ep->type & POLY_LAVA) {
			#if ARX_CPU_SELFCHECK
			fluidSelfCheckScroll("lava", g_fluidSelfCheckStats.lavaPolys, ep, lavaScroll,
			                     timeWaveSaw(g_gameTime.now(), 12s));
			#endif
			writes |= RoomVertexWriteLava;
			vPolyLava.push_back(ep);
		} else if(ep->type & POLY_WATER) {
			#if ARX_CPU_SELFCHECK
			fluidSelfCheckScroll("water", g_fluidSelfCheckStats.waterPolys, ep, waterScroll,
			                     timeWaveSaw(g_gameTime.now(), 1s));
			#endif
			writes |= RoomVertexWriteWater;
			vPolyWater.push_back(ep);
		}
		
		if(writes != RoomVertexWriteNone) {
			PendingPolyWrite & write = g_pendingPolyWrites.emplace_back();
			write.ep = ep;
			write.vertexOffset = u32(roomMat.vertexOffset);
			write.count = u8(to);
			write.writes = writes;
			for(int k = 0; k < to; k++) {
				write.indices[k] = ep->uslInd[k];
				write.colors[k] = (writes & RoomVertexWriteWhite) ? Color::white.toRGBA() : colors[k];
			}
		}
		
	}
	
	g_pendingRoomWrites[g_pendingRoomWrites.size() - 1].end = g_pendingPolyWrites.size();
	
	arx_assert(chunk == chunksEnd);
	
	ARX_PROFILE_COUNT("RoomTCullSoft polys", testedPolys);
	ARX_PROFILE_COUNT("RoomTCullSoft polys read", readPolys);
	ARX_PROFILE_COUNT("RoomTCullSoft runs", room.polygonChunks.size());
	ARX_PROFILE_COUNT("RoomTCullSoft runs skipped", skippedChunks);
	ARX_PROFILE_COUNT("RoomTCullSoft drawn", drawnPolys);
	ARX_PROFILE_COUNT("wall light kept", lightKept);
	#if ARX_HAVE_3DS
	ARX_PROFILE_COUNT("RoomTCullSoft beyond fog", fogCulled);
	#endif
	
	#if ARX_CPU_SELFCHECK
	cullSelfCheckEnd(roomIndex, room, frustums, camPos, skippedChunks, testedPolys, readPolys);
	#endif
	
}

static void BackgroundRenderOpaque(RoomHandle roomIndex) {
	
	ARX_PROFILE_FUNC();
	
	Room & room = g_rooms->rooms[roomIndex];
	
	for(TextureContainer & material : util::dereference(room.ppTextureContainer)) {
		
		const SMY_ARXMAT & roomMat = material.m_roomBatches[roomIndex];
		if(!roomMat.indexCounts[BatchBucket_Opaque]) {
			continue;
		}
		
		GRenderer->SetTexture(0, &material);
		
		RenderState baseState = render3D();
		baseState.setAlphaCutout(material.m_pTexture && material.m_pTexture->hasAlpha());
		UseRenderState state(baseState);
		
		if(material.userflags & POLY_METAL) {
			GRenderer->GetTextureStage(0)->setColorOp(TextureStage::OpModulate2X);
		} else {
			GRenderer->GetTextureStage(0)->setColorOp(TextureStage::OpModulate);
		}
		
		room.pVertexBuffer->drawIndexed(Renderer::TriangleList, roomMat.vertexCount, roomMat.vertexOffset,
		                                room.indexBuffer.data() + roomMat.indexOffsets[BatchBucket_Opaque],
		                                roomMat.indexCounts[BatchBucket_Opaque]);
		
		EERIEDrawnPolys += roomMat.indexCounts[BatchBucket_Opaque];
		
	}
	
	GRenderer->GetTextureStage(0)->setColorOp(TextureStage::OpModulate);
	
}

static constexpr std::array<BatchBucket, 4> transRenderOrder = {
	BatchBucket_Blended,
	BatchBucket_Multiplicative,
	BatchBucket_Additive,
	BatchBucket_Subtractive
};

static void BackgroundRenderTransparent(RoomHandle roomIndex) {
	
	ARX_PROFILE_FUNC();
	
	Room & room = g_rooms->rooms[roomIndex];
	
	for(TextureContainer & material : util::dereference(room.ppTextureContainer)) {
		
		SMY_ARXMAT & roomMat = material.m_roomBatches[roomIndex];
		bool empty = std::all_of(transRenderOrder.begin(), transRenderOrder.end(), [&](BatchBucket transType) {
			return !roomMat.indexCounts[transType];
		});
		if(empty) {
			continue;
		}
		
		GRenderer->SetTexture(0, &material);
		
		RenderState baseState = render3D().depthWrite(false).depthOffset(2);
		baseState.setAlphaCutout(material.m_pTexture && material.m_pTexture->hasAlpha());
		
		for(BatchBucket transType : transRenderOrder) {
			
			if(!roomMat.indexCounts[transType]) {
				continue;
			}
			
			RenderState desiredState = baseState;
			switch(transType) {
				case BatchBucket_Blended: {
					desiredState.setBlend(BlendSrcColor, BlendDstColor);
					break;
				}
				case BatchBucket_Multiplicative: {
					desiredState.setBlend(BlendOne, BlendOne);
					break;
				}
				case BatchBucket_Additive: {
					desiredState.setBlend(BlendOne, BlendOne);
					break;
				}
				case BatchBucket_Subtractive: {
					desiredState.setDepthOffset(8);
					desiredState.setBlend(BlendZero, BlendInvSrcColor);
					break;
				}
				case BatchBucket_Opaque: {
					// This should currently not happen
					arx_unreachable();
				}
			}
			
			UseRenderState state(desiredState);
			room.pVertexBuffer->drawIndexed(Renderer::TriangleList, roomMat.vertexCount, roomMat.vertexOffset,
			                                room.indexBuffer.data() + roomMat.indexOffsets[transType],
			                                roomMat.indexCounts[transType]);
			
			EERIEDrawnPolys += roomMat.indexCounts[transType];
			
		}
		
	}
	
}

static void ARX_PORTALS_Frustrum_ComputeRoom(RoomHandle roomIndex,
                                             const EERIE_FRUSTRUM & frustrum,
                                             const Vec3f & camPos, float camDepth) {
	
	ARX_PROFILE_FUNC();
	
	arx_assume(roomIndex && size_t(roomIndex) < g_rooms->rooms.size());
	
	if(g_rooms->frustums[roomIndex].empty()) {
		g_rooms->visibleRooms.push_back(roomIndex);
	}
	
	g_rooms->frustums[roomIndex].push_back(frustrum);
	
	float fClippZFar = camDepth * fZFogEnd * 1.1f;
	
	// Now Checks For room Portals !!!
	for(PortalHandle portalIndex : g_rooms->rooms[roomIndex].portals) {
		
		arx_assume(portalIndex && size_t(portalIndex) < g_rooms->portals.size());
		RoomPortal & portal = g_rooms->portals[portalIndex];
		if(portal.useportal) {
			continue;
		}
		
		unsigned char ucVisibilityNear = 0;
		unsigned char ucVisibilityFar = 0;
		for(Vec3f corner : portal.p) {
			float fDist0 = distanceToPoint(efpPlaneNear, corner);
			if(fDist0 < 0.f) {
				ucVisibilityNear++;
			}
			if(fDist0 > fClippZFar) {
				ucVisibilityFar++;
			}
		}
		if(ucVisibilityFar ==  std::size(portal.p) || ucVisibilityNear == std::size(portal.p)) {
			portal.useportal = 2;
			continue;
		}
		
		Vec3f pos = portal.bounds.origin - camPos;
		float fRes = glm::dot(pos, portal.plane.normal);
		
		if(!IsSphereInFrustrum(portal.bounds.origin, frustrum, portal.bounds.radius)) {
			continue;
		}
		// TODO Ideally we would also check portal frustums from intermediate rooms
		// like in isOccludedByPortals() but those may be incomplete at this point.
		if(!IsSphereInFrustrum(portal.bounds.origin, g_screenFrustum, portal.bounds.radius)) {
			continue;
		}
		
		bool Cull = !(fRes < 0.f);
		
		EERIE_FRUSTRUM fd = createFrustum(camPos, portal, Cull);
		#if ARX_HAVE_3DS
		widenFrustumForStereo(fd, portal, camPos);
		#endif
		
		RoomHandle roomToCompute;
		if(portal.room0 == roomIndex && !Cull) {
			roomToCompute = portal.room1;
		} else if(portal.room1 == roomIndex && Cull) {
			roomToCompute = portal.room0;
		}
		
		if(roomToCompute) {
			portal.useportal = 1;
			ARX_PORTALS_Frustrum_ComputeRoom(roomToCompute, fd, camPos, camDepth);
		}
		
	}
	
}

#if ARX_HAVE_3DS
// The camera's room found by the last ARX_SCENE_Update
static RoomHandle g_sceneCameraRoom;

RoomHandle ARX_SCENE_GetCameraRoom() {
	return g_sceneCameraRoom;
}
#endif

void ARX_SCENE_Update() {
	
	CreateScreenFrustrum();
	
	#if ARX_HAVE_3DS
	g_sceneCameraRoom = RoomHandle();
	#endif
	
	if(!g_rooms) {
		return;
	}
	
	ARX_PROFILE_FUNC();
	
	#if ARX_HAVE_3DS
	// Steady wall light (owner decision 2026-10-21): unless switched off, or the frame rate has a large surplus
	g_steadyWallLight = !menuSceneActive() && ctrSteadyWallLight();
	#endif
	
	WATEREFFECT = timeWaveSaw(g_gameTime.now(), 12566370us) * 2.f * glm::pi<float>();
	
	const Vec3f camPos = g_camera->m_pos;
	const float camDepth = g_camera->cdepth;

	TreatBackgroundDynlights();
	PrecalcDynamicLighting(camPos, camDepth);
	
	g_tiles->resetActiveTiles();
	
	if(!g_pendingPolyWrites.empty()) {
		// A frame culled but not drawn (none should be): the kept colours were not all written
		g_roomLightKeys.clear();
	}
	discardRoomVertexWrites();
	nextLightKeysFrame();
	ARX_PORTALS_InitDrawnRooms();
	
	if(!USE_PLAYERCOLLISIONS) {
		for(RoomHandle room : g_rooms->rooms.handles()) {
			g_rooms->visibleRooms.push_back(room);
			g_rooms->frustums[room].push_back(g_screenFrustum);
		}
	} else if(RoomHandle room = ARX_PORTALS_GetRoomNumForPosition(camPos, RoomPositionForCamera)) {
		#if ARX_HAVE_3DS
		g_sceneCameraRoom = room;
		#endif
		ARX_PORTALS_Frustrum_ComputeRoom(room, g_screenFrustum, camPos, camDepth);
	}
	
	for(RoomHandle room : g_rooms->visibleRooms) {
		ARX_PORTALS_Frustrum_RenderRoomTCullSoft(room, camPos);
	}
	
	ARX_THROWN_OBJECT_Manage(g_gameTime.lastFrameDuration());
	
	updateDraggedEntity();
	
	UpdateInter();
}

void ARX_SCENE_Render() {
	
	ARX_PROFILE_FUNC();
	
	if(uw_mode) {
		GRenderer->GetTextureStage(0)->setMipMapLODBias(10.f);
	}
	
	flushRoomVertexWrites();
	
	if(g_rooms) {
		for(RoomHandle room : g_rooms->visibleRooms) {
			BackgroundRenderOpaque(room);
		}
	}
	
	if(!player.m_improve) {
		ARXDRAW_DrawInterShadows();
	}
	
	ARX_THROWN_OBJECT_Render();
	
	GRenderer->GetTextureStage(0)->setMipMapLODBias(-0.6f);
	
	RenderInter();
	// Carried shields have now transformed: draw their stuck arrows from the current frame.
	ARX_THROWN_OBJECT_Render(true);
	
	GRenderer->GetTextureStage(0)->setMipMapLODBias(-0.3f);
	
	PopAllTriangleListOpaque();
	
	// *Now* draw the player
	if(entities.player()->animlayer[0].cur_anim) {
		float invisibility = std::min(0.9f, entities.player()->invisibility);
		AnimatedEntityRender(entities.player(), invisibility);
		if(!EXTERNALVIEW) {
			// In first person mode, always render the player over other objects
			// in order to avoid clipping the player and weapon with walls.
			PopAllTriangleListOpaque(render3D().depthTest(false), /*clear=*/false);
		}
		PopAllTriangleListOpaque();
	}
	
	eyeball.render();
	
	PolyBoomDraw();
	
	PopAllTriangleListTransparency();
	
	GRenderer->SetFogColor(Color());
	
	if(g_rooms) {
		for(RoomHandle room : g_rooms->visibleRooms) {
			BackgroundRenderTransparent(room);
		}
	}
	
	RenderWater();
	RenderLava();
	
	GRenderer->SetFogColor(g_fogColor);
	GRenderer->GetTextureStage(0)->setColorOp(TextureStage::OpModulate);
	
	Halo_Render();
	
}

