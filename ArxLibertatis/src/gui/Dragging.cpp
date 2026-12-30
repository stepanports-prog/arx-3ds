/*
 * Copyright 2013-2022 Arx Libertatis Team (see the AUTHORS file)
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

#include "gui/Dragging.h"

#include "core/Core.h"
#include "core/GameTime.h"
#include "game/Camera.h"
#include "game/Entity.h"
#include "game/EntityManager.h"
#include "game/Inventory.h"
#include "game/Respawn.h"
#include "game/Item.h"
#include "game/Player.h"
#include "graphics/Math.h"
#include "gui/Hud.h"
#include "gui/Interface.h"
#include "gui/book/Book.h"
#include "gui/hud/PlayerInventory.h"
#include "gui/hud/SecondaryInventory.h"
#include "input/Input.h"
#include "math/Angle.h"
#include "math/GtxFunctions.h"
#include "math/RandomVector.h"
#include "math/Vector.h"
#include "physics/Collisions.h"
#include "physics/Physics.h"
#include "platform/Platform.h"
#include "platform/profiler/Profiler.h"
#include "scene/GameSound.h"
#include "scene/Interactive.h"

EntityDragStatus g_dragStatus = EntityDragStatus_Invalid;
Entity * g_draggedEntity = nullptr;
InventoryPos g_draggedItemPreviousPosition;
Vec2f g_draggedIconOffset;
static Vec2f g_draggedObjectOffset;
static float g_dragStartAngle = 0;
static Camera * g_dragStartCamera = nullptr;
//! Frame on which setDraggedEntityOnRelease() took the entity into hand: the release of that frame drops nothing
static PlatformInstant g_draggedOnReleaseFrame = 0;
//! Frame on which requestDraggedEntityDrop() asked for a drop
static PlatformInstant g_dropRequestFrame = 0;

void setDraggedEntity(Entity * entity) {
	
	if(entity != g_draggedEntity) {
		g_dragStartCamera = g_camera;
		g_dragStartAngle = g_camera->angle.getYaw();
	}
	
	if(entity) {
		if(entity != g_draggedEntity) {
			plantOnHarvest(*entity);
		}
		g_draggedItemPreviousPosition = locateInInventories(entity);
		entity->setOwner(nullptr);
		if(entity->obj && entity->show == SHOW_FLAG_IN_SCENE && (entity->gameFlags & GFLAG_ISINTREATZONE)
		   && !(entity->gameFlags & (GFLAG_INVISIBILITY | GFLAG_MEGAHIDE))) {
			EERIE_3D_BBOX bbox;
			for(const EERIE_VERTEX & vertex : entity->obj->vertexlist) {
				bbox.add(vertex.v);
			}
			Vec3f center = bbox.min + (bbox.max - bbox.min) * Vec3f(0.5f);
			Anglef angle = entity->angle;
			angle.setYaw(270.f - angle.getYaw());
			center = toQuaternion(angle) * center;
			center.y = 0.f;
			Vec4f p = worldToClipSpace(entity->pos + center);
			if(p.w > 0.f) {
				Vec2f pos = Vec2f(p) / p.w + Vec2f(sceneViewportRect().topLeft());
				if(sceneViewportRect().contains(Rect::Vec2(pos))) {
					g_draggedIconOffset = Vec2f(0.f);
					g_draggedObjectOffset = pos - Vec2f(DANAEMouse);
				}
			}
		}
		entity->show = g_draggedItemPreviousPosition ? SHOW_FLAG_ON_PLAYER : SHOW_FLAG_IN_SCENE;
	} else {
		g_draggedItemPreviousPosition = InventoryPos();
		g_draggedIconOffset = Vec2f(0.f);
		g_draggedObjectOffset = Vec2f(0.f);
	}
	
	g_draggedEntity = entity;
	
	if(entity && entity->obj && entity->obj->pbox) {
		entity->obj->pbox->active = 0;
	}

}

void setDraggedEntityOnRelease(Entity * entity) {
	setDraggedEntity(entity);
	g_draggedOnReleaseFrame = g_platformTime.frameStart();
}

void requestDraggedEntityDrop() {
	g_dropRequestFrame = g_platformTime.frameStart();
}

EntityDragResult findSpotForDraggedEntity(Vec3f origin, Vec3f dir, Entity * entity, Sphere limit) {
	
	EntityDragResult result;
	result.foundSpot = false;
	result.foundCollision = false;
	
	EERIE_3D_BBOX bbox;
	for(const EERIE_VERTEX & vertex : entity->obj->vertexlist) {
		bbox.add(vertex.v);
	}
	
	result.offset = bbox.min + (bbox.max - bbox.min) * Vec3f(0.5f);
	result.height = std::max(bbox.max.y - bbox.min.y, 30.f);
	
	float maxdist = 0.f;
	for(const EERIE_VERTEX & vertex : entity->obj->vertexlist) {
		maxdist = std::max(maxdist, glm::distance(getXZ(result.offset), getXZ(vertex.v)) - 4.f);
	}
	
	if(entity->obj->pbox) {
		Vec2f tmpVert(entity->obj->pbox->vert[0].initpos.x, entity->obj->pbox->vert[0].initpos.z);
		for(size_t i = 1; i < entity->obj->pbox->vert.size(); i++) {
			const PhysicsParticle & physVert = entity->obj->pbox->vert[i];
			maxdist = std::max(maxdist, glm::distance(tmpVert, getXZ(physVert.initpos)) + 14.f);
		}
	}
	
	Cylinder cyl(origin + Vec3f(0.f, bbox.max.y, 0.f), glm::clamp(maxdist, 20.f, 150.f), -result.height);
	
	float inc = 10.f;
	cyl.origin += dir * inc;
	
	if(!limit.contains(cyl.origin)) {
		float t;
		if(!arx::intersectRaySphere(cyl.origin, dir, limit.origin, limit.radius, t)) {
			t = glm::dot(dir, player.pos - cyl.origin);
		}
		if(t >= 0.f) {
			cyl.origin += dir * (t + 0.1f);
		}
	}
	
	while(true) {
		
		float offsetY = CheckAnythingInCylinder(cyl, entity,
		                                        CFLAG_JUST_TEST | CFLAG_COLLIDE_NOCOL | CFLAG_NO_NPC_COLLIDE);
		
		if(offsetY < 0.f) {
			
			result.foundCollision = true;
			
			if(inc / 2.f < 0.1f) {
				break;
			}
			
			// Decrease step distance by half and step back
			inc /= 2.f;
			cyl.origin -= dir * inc;
			
		} else {
			
			result.foundSpot = true;
			result.pos = cyl.origin;
			result.offsetY = offsetY;
			
			if(!limit.contains(result.pos)) {
				break;
			}
			
			// Step forward
			cyl.origin += dir * inc;
			
		}
		
	}
	
	if(result.foundCollision && !limit.contains(result.pos)) {
		result.foundCollision = false;
	}
	
	Anglef angle = entity->angle;
	angle.setYaw(270.f - angle.getYaw());
	result.offset = toQuaternion(angle) * result.offset;
	
	return result;
}

//! Dual screen: a touch let the entity go where it cannot be thrown: back into the bag (where it was if it came from
//! there), else it stays in hand
static void returnDraggedEntityToBag(Entity * entity) {
	
	if(!(entity->ioflags & IO_ITEM)) {
		return;
	}
	
	InventoryPos previous = g_draggedItemPreviousPosition;
	if(previous.container != entities.player()) {
		previous = InventoryPos();
	}
	
	if(entities.player()->inventory->insert(entity, previous)) {
		ARX_SOUND_PlayInterface(g_snd.INVSTD);
	}
}

void updateDraggedEntity() {
	
	Entity * entity = g_draggedEntity;
	
	if(!entity || BLOCK_PLAYER_CONTROLS || !PLAYER_INTERFACE_SHOW) {
		return;
	}
	
	ARX_PROFILE_FUNC();
	
	arx_assert(!locateInInventories(entity));
	
	// The release that took the entity into hand (setDraggedEntityOnRelease) does not drop it, B drops it
	// (requestDraggedEntityDrop)
	const PlatformInstant frame = g_platformTime.frameStart();
	bool drop = (eeMouseUp1() && frame != g_draggedOnReleaseFrame) || frame == g_dropRequestFrame;

	// The icon offset is in canvas units, the world drop needs window pixels
	Vec2f windowIconOffset = g_dualScreenLayout ? g_draggedIconOffset * 0.5f : g_draggedIconOffset;
	Vec2f mouse = Vec2f(DANAEMouse) + windowIconOffset;
	
	g_dragStatus = EntityDragStatus_OverHud;
	entity->show = SHOW_FLAG_ON_PLAYER;
	
	Vec2s uiMousePos = Vec2s(Vec2f(uiMouse()) + g_draggedIconOffset);
	if(g_secondaryInventoryHud.containsPos(uiMousePos)) {
		if(drop) {
			g_secondaryInventoryHud.dropEntity();
		}
		return;
	}
	if(g_playerInventoryHud.containsPos(uiMousePos)) {
		if(drop) {
			g_playerInventoryHud.dropEntity();
		}
		return;
	}
	if(ARX_INTERFACE_MouseInBook()) {
		if(drop && g_playerBook.currentPage() == BOOKMODE_STATS && (entity->gameFlags & GFLAG_INTERACTIVITY)) {
			SendIOScriptEvent(entities.player(), entity, SM_INVENTORYUSE);
			COMBINE = nullptr;
		}
		return;
	}
	if(drop && (entity->ioflags & IO_GOLD)) {
		ARX_PLAYER_AddGold(entity);
		return;
	}
	
	// Dual-screen: the bottom screen is UI only. While a finger drags the entity it stays in hand (no preview in the
	// world), so does it while the shown frame of the button cursor carries it over the inventories. Without a finger the A/R buttons and B
	// drop it at the 3D pointer (the crosshair in mouselook). Owner decision (19.10): a finger that lifts it outside the
	// bag and the open inventory throws it out, in front of the player under the crosshair; lifted on a HUD icon or
	// gauge it goes back into the bag instead, so that a tap meant for the HUD throws nothing away.
	const bool touchDrop = g_dualScreenLayout && drop && leftClickFromTouch() && uiMouse().x >= 0;
	if(touchDrop && (g_hudRoot.isDualTouchTarget(Vec2f(uiMouse()))
	                 || g_secondaryInventoryHud.isDualTouchTarget(Vec2f(uiMouse())))) {
		returnDraggedEntityToBag(entity);
		return;
	}
	if(g_dualScreenLayout && !touchDrop && (uiMouse().x >= 0 || !sceneViewportRect().contains(Vec2i(DANAEMouse))
	                                         || (isDualButtonCursorActive() && g_dualInventoryCursor.isShown()))) {
		g_dragStatus = EntityDragStatus_OverHud;
		return;
	}
	if(g_dualScreenLayout && g_touchPointer) {
		// Without a finger the entity in hand is shown in the world under the crosshair, as dragged with the mouse on
		// the PC, and B or A/R put it there; the icon offset of a drag on the bottom screen does not shift it. A mouse
		// (--dual-screen on the PC) keeps moving it as upstream.
		mouse = Vec2f(sceneViewportRect().center());
	}
	
	if(!entity->obj) {
		// Cannot place noncorporeal entity into the world
		g_dragStatus = EntityDragStatus_Invalid;
		if(touchDrop) {
			returnDraggedEntityToBag(entity);
		}
		return;
	}
	
	if(g_camera == g_dragStartCamera && g_camera->angle.getYaw() != g_dragStartAngle) {
		float deltaYaw = g_camera->angle.getYaw() - g_dragStartAngle;
		Anglef angle = entity->angle;
		angle.setYaw(270.f - angle.getYaw());
		angle = toAngle(glm::quat(glm::vec3(0.f, glm::radians(-deltaYaw), 0.f)) * toQuaternion(angle));
		angle.setYaw(270.f - angle.getYaw());
		entity->angle = angle;
	}
	g_dragStartCamera = g_camera;
	g_dragStartAngle = g_camera->angle.getYaw();
	
	Vec3f origin = g_camera->m_pos;
	Vec3f dest = screenToWorldSpace(mouse + g_draggedObjectOffset, 1000.f);
	
	if(g_camera == &g_playerCamera) {
		// Use stable camera position so the dragged entity does not move around with the player head animation
		dest = dest - origin + g_playerCameraStablePos;
		origin = g_playerCameraStablePos;
	}
	
	Vec3f dir = glm::normalize(dest - origin);
	
	// Only allow dropping entities near the player
	Sphere limit(player.pos, 300.f);
	
	EntityDragResult result = findSpotForDraggedEntity(origin, dir, entity, limit);
	if(!result.foundSpot) {
		// No space to drop the entity
		g_dragStatus = EntityDragStatus_Invalid;
		if(touchDrop) {
			// The finger has let go, nothing would hold the entity any more: back into the bag
			returnDraggedEntityToBag(entity);
		}
		return;
	}
	
	Vec3f pos = result.pos;
	
	// Snap entities to the ground up to a threshold
	float threshold = std::min(result.height, 12.0f);
	if(result.offsetY <= threshold) {
		pos += Vec3f(0.f, result.offsetY, 0.f);
	} else {
		pos += Vec3f(0.f, threshold - std::min(result.offsetY - threshold, threshold), 0.f);
	}
	
	ARX_INTERACTIVE_Teleport(entity, pos - toXZ(result.offset), true);
	
	if(!result.foundCollision || pos.y < player.pos.y) {
		// Throw item if there is no collision withthin the maximum distance
		g_dragStatus = EntityDragStatus_Throw;
	} else if(glm::abs(result.offsetY) > result.height) {
		arx_assert(!locateInInventories(entity));
		entity->show = SHOW_FLAG_IN_SCENE;
		g_dragStatus = EntityDragStatus_Drop;
	} else {
		arx_assert(!locateInInventories(entity));
		entity->show = SHOW_FLAG_IN_SCENE;
		g_dragStatus = EntityDragStatus_OnGround;
	}
	
	if(!drop) {
		return;
	}
	
	ARX_PLAYER_Remove_Invisibility();
	entity->soundtime = 0;
	entity->soundcount = 0;
	arx_assert(!locateInInventories(entity));
	entity->show = SHOW_FLAG_IN_SCENE;
	entity->obj->pbox->active = 0;
	entity->gameFlags &= ~GFLAG_NOCOMPUTATION;
	setDraggedEntity(nullptr);
	
	if((entity->ioflags & IO_ITEM) && entity->_itemdata->count > 1) {
		
		EERIE_3D_BBOX bbox;
		for(const EERIE_VERTEX & vertex : entity->obj->vertexlist) {
			bbox.add(vertex.v);
		}
		Vec3f delta = (bbox.max - bbox.min) * std::pow(float(entity->_itemdata->count), 1.f / 3.f);
		
		while(entity->_itemdata->count > 1) {
			Entity * unstackedEntity = CloneIOItem(entity);
			unstackedEntity->scriptload = 1;
			unstackedEntity->_itemdata->count = 1;
			unstackedEntity->pos = entity->pos;
			unstackedEntity->angle = entity->angle;
			arx_assert(!locateInInventories(unstackedEntity));
			unstackedEntity->show = SHOW_FLAG_IN_SCENE;
			if(g_dragStatus == EntityDragStatus_Throw) {
				Vec3f start = player.pos + Vec3f(0.f, 80.f, 0.f) - toXZ(result.offset);
				Vec3f direction = glm::normalize(unstackedEntity->pos - start + arx::randomVec(-1.f, 1.f) * delta);
				unstackedEntity->pos = start;
				EERIE_PHYSICS_BOX_Launch(unstackedEntity->obj, unstackedEntity->pos, unstackedEntity->angle, direction);
			} else if(glm::abs(result.offsetY) > threshold) {
				EERIE_PHYSICS_BOX_Launch(unstackedEntity->obj, unstackedEntity->pos, unstackedEntity->angle, Vec3f(0.f, 0.1f, 0.f));
			}
			entity->_itemdata->count--;
		}
		
	}
	
	if(g_dragStatus == EntityDragStatus_Throw) {
		
		Vec3f start = player.pos + Vec3f(0.f, 80.f, 0.f) - toXZ(result.offset);
		Vec3f direction = glm::normalize(entity->pos - start);
		entity->pos = start;
		EERIE_PHYSICS_BOX_Launch(entity->obj, entity->pos, entity->angle, direction);
		ARX_SOUND_PlaySFX(g_snd.WHOOSH, &entity->pos);
		
	} else if(glm::abs(result.offsetY) > threshold) {
		
		EERIE_PHYSICS_BOX_Launch(entity->obj, entity->pos, entity->angle, Vec3f(0.f, 0.1f, 0.f));
		ARX_SOUND_PlaySFX(g_snd.WHOOSH, &entity->pos);
		
	} else {
		
		ARX_SOUND_PlayInterface(g_snd.INVSTD);
		
	}
	
}
