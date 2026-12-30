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
// Copyright (c) 1999-2001 ARKANE Studios SA. All rights reserved

#include "game/ArrowEffects.h"
#include "gui/Notification.h"
#include "game/Inventory.h"
#include "game/Respawn.h"

#include <algorithm>
#include <vector>
#include <utility>

#include "ai/Paths.h"

#include "core/Application.h"
#include "core/Config.h"
#include "core/Core.h"
#include "core/PortGameplay.h"

#include "game/EntityManager.h"
#include "game/Item.h"
#include "game/NotesBook.h"
#include "game/Player.h"

#include "gui/Dragging.h"
#include "gui/Interface.h"

#include "graphics/GraphicsTypes.h"
#include "graphics/Math.h"

#include "input/Input.h"

#include "io/log/Logger.h"

#include "math/Angle.h"
#include "math/Vector.h"

#include "physics/Physics.h"

#include "platform/Platform.h"

#include "scene/Light.h"
#include "scene/Interactive.h"
#include "scene/GameSound.h"

#include "script/Script.h"


Entity * ioSteal = nullptr;

#ifdef ARX_DEBUG
Inventory::~Inventory() {
	
	for(auto slot : slots()) {
		arx_assert(slot.entity == nullptr);
		arx_assert(slot.show == false);
	}
	
}
#endif

void Inventory::setBags(size_t newBagCount) {
	
	#ifdef ARX_DEBUG
	for(size_t bag = newBagCount; bag < bags(); bag++) {
		for(auto slot : slotsInBag(bag)) {
			arx_assert(slot.entity == nullptr);
			arx_assert(slot.show == false);
		}
	}
	#endif
	
	m_bags = newBagCount;
	m_slots.resize(slotCount());
	
}

Vec2s Inventory::getInventorySize(const Entity & item) noexcept {
	return item.m_inventorySize;
}

/*!
 * Declares an IO as entering into player Inventory
 * Sends appropriate INVENTORYIN Event to player AND concerned io.
 */
static void ARX_INVENTORY_Declare_InventoryIn(Entity * io, Entity * container) {
	
	arx_assert(io);
	
	if(io->ignition > 0) {
		
		lightHandleDestroy(io->ignit_light);
		
		ARX_SOUND_Stop(io->ignit_sound);
		io->ignit_sound = audio::SourcedSample();
		
		io->ignition = 0;
	}
	
	SendIOScriptEvent(io, container, SM_INVENTORYIN);
	if(container == entities.player()) {
		// Items only receive the event when they are put in the player inventory because scripts expect that
		SendIOScriptEvent(entities.player(), io, SM_INVENTORYIN);
	}
	
}

//! Puts an IO in front of the player
void PutInFrontOfPlayer(Entity * io) {
	
	if(!io) {
		return;
	}
	
	if((io->ioflags & IO_ITEM) && io->_itemdata->count > 1) {
		while(io->_itemdata->count > 1) {
			Entity * unstackedEntity = CloneIOItem(io);
			unstackedEntity->scriptload = 1;
			unstackedEntity->_itemdata->count = 1;
			unstackedEntity->pos = io->pos;
			unstackedEntity->angle = io->angle;
			PutInFrontOfPlayer(unstackedEntity);
			io->_itemdata->count--;
		}
	}
	
	if(g_draggedEntity == io) {
		setDraggedEntity(nullptr);
	}
	
	io->setOwner(nullptr);
	
	io->angle = Anglef();
	io->show = SHOW_FLAG_IN_SCENE;
	
	Sphere limit(player.pos + Vec3f(0.f, 20.f, 0.f), 80);
	Vec3f dir = angleToVectorXZ(player.angle.getYaw());
	EntityDragResult result = findSpotForDraggedEntity(limit.origin, dir, io, limit);
	
	if(!result.foundSpot) {
		ARX_INTERACTIVE_Teleport(io, player.pos, true);
		return;
	}
	
	ARX_INTERACTIVE_Teleport(io, result.pos - toXZ(result.offset), true);
	
	if(io->obj && io->obj->pbox) {
		Vec3f vector = Vec3f(0.f, 100.f, 0.f);
		io->soundtime = 0;
		io->soundcount = 0;
		EERIE_PHYSICS_BOX_Launch(io->obj, io->pos, io->angle, vector);
	}
	
}

std::ostream & operator<<(std::ostream & strm, InventoryPos p) {
	return strm << '(' << (p.container ? std::string_view(p.container->idString()) : "none")
	            << ", " << p.bag << ", " << p.x << ", " << p.y << ')';
}

bool Inventory::insertGold(Entity * item) {
	
	if(&m_owner == entities.player() && item && (item->ioflags & IO_GOLD)) {
		ARX_PLAYER_AddGold(item);
		return true;
	}
	
	return false;
}

bool Inventory::insertIntoStackAt(Entity & item, Vec3s pos, bool identify) {
	
	arx_assume(pos.x >= 0 && pos.y >= 0 && pos.z >= 0);
	if(size_t(pos.z) >= bags()) {
		return false;
	}
	
	arx_assert(item.ioflags & IO_ITEM);
	
	if(pos.x + item.m_inventorySize.x > width() || pos.y + item.m_inventorySize.y > height()) {
		return false;
	}
	
	Entity * oldItem = get(pos).entity;
	if(!oldItem) {
		return false;
	}
	
	if(identify) {
		ARX_INVENTORY_IdentifyIO(oldItem);
	}
	
	if(item == *oldItem) {
		return true;
	}
	
	// Don't allow stacking non-interactive items
	// While non-interactive items can't be picked up, they can be made non-interactive while being dragged.
	if(!(item.gameFlags & GFLAG_INTERACTIVITY) || !(oldItem->gameFlags & GFLAG_INTERACTIVITY)) {
		return false;
	}
	
	if(owner() == entities.player()) {
		plantOnHarvest(item);
	}
	return combineItemStacks(oldItem, &item);
}

InventoryPos Inventory::insertIntoStack(Entity & item) {
	
	arx_assert(item.ioflags & IO_ITEM);
	
	if(item.m_inventorySize.x > width() || item.m_inventorySize.y > height()) {
		return { };
	}
	
	for(auto slot : slotsInOrder(item.m_inventorySize)) {
		if(slot.show && insertIntoStackAt(item, slot)) {
			return slot;
		}
	}
	
	return { };
}

bool Inventory::insertIntoNewSlotAt(Entity & item, Vec3s pos) {
	
	arx_assume(pos.x >= 0 && pos.y >= 0 && pos.z >= 0);
	if(size_t(pos.z) >= bags()) {
		return false;
	}
	
	arx_assert(item.ioflags & IO_ITEM);
	
	if(pos.x + item.m_inventorySize.x > width() || pos.y + item.m_inventorySize.y > height()) {
		return false;
	}
	
	// Check if the whole area required by this item is empty
	for(auto slot : slotsForItem(pos, item)) {
		if(slot.entity) {
			return false;
		}
	}
	
	if(g_draggedEntity == &item) {
		setDraggedEntity(nullptr);
	}
	
	if(owner() == entities.player()) {
		plantOnHarvest(item);
	}
	removeFromInventories(&item);
	
	LogDebug(" - " << '(' << m_owner.idString() << ", " << pos.z << ", " << pos.x << ", " << pos.y << ')'
	         << " := " << item.idString()
	         << " [" << item._itemdata->count << '/' << item._itemdata->playerstacksize << "]: "
	         << int(item.m_inventorySize.x) << 'x' << int(item.m_inventorySize.y));
	
	// Insert the item at the found position
	for(auto slot : slotsForItem(pos, item)) {
		slot.entity = &item;
		slot.show = false;
	}
	set(pos).show = true;
	item._itemdata->m_inventoryPos = pos;
	
	item.setOwner(&m_owner);
	
	return true;
}

InventoryPos Inventory::insertIntoNewSlot(Entity & item) {
	
	arx_assert(item.ioflags & IO_ITEM);
	
	if(item.m_inventorySize.x > width() || item.m_inventorySize.y > height()) {
		return { };
	}
	
	for(auto slot : slotsInOrder(item.m_inventorySize)) {
		if(!slot.entity && insertIntoNewSlotAt(item, slot)) {
			return slot;
		}
	}
	
	return { };
}

InventoryPos Inventory::insertImpl(Entity & item, InventoryPos pos) {
	
	arx_assert(item.ioflags & IO_ITEM);
	
	if(pos.container == owner() && insertIntoStackAt(item, pos)) {
		return pos;
	}
	
	if(InventoryPos newPos = insertIntoStack(item)) {
		return newPos;
	}
	
	if(pos.container == owner() && insertIntoNewSlotAt(item, pos)) {
		return pos;
	}
	
	return insertIntoNewSlot(item);
}

InventoryPos Inventory::insertAtImpl(Entity & item, s16 bag, Vec2f pos, InventoryPos fallback) {
	
	Vec2s start(pos + Vec2f(1.f / 3));
	Vec2s size = item.m_inventorySize;
	if(pos.x - float(start.x) > 1.f / 3) {
		size.x++;
	}
	if(pos.y - float(start.y) > 1.f / 3) {
		size.y++;
	}
	if(start.x < 0) {
		size.x += start.x;
		start.x = 0;
	}
	if(start.y < 0) {
		size.y += start.y;
		start.y = 0;
	}
	start = glm::min(start, Vec2s(width() - 1, height() - 1));
	size = glm::clamp(size, Vec2s(1), Vec2s(width(), height()) - start);
	
	for(auto slot : slotsInArea<util::GridDiagonalIterator>(Vec3s(start, bag), size)) {
		if(insertIntoStackAt(item, slot, true)) {
			return slot;
		}
	}
	
	for(auto slot : slotsInArea<util::GridDiagonalIterator>(Vec3s(start, bag), size)) {
		if(insertIntoNewSlotAt(item, slot)) {
			return slot;
		}
	}
	
	Vec2f diff(glm::clamp(pos, Vec2f(0.f), Vec2f(width() - 1, height() - 1)) - Vec2f(start));
	Vec2s neighbor(diff.x < 0 ? start.x - 1 : start.x + 1, diff.y < 0 ? start.y - 1 : start.y + 1);
	neighbor = glm::clamp(neighbor, Vec2s(0), Vec2s(width() - 1, height() - 1));
	for(int i = 0; i < 3; i++) {
		bool xfirst = glm::abs(diff.x) > glm::abs(diff.y);
		s16 x = (xfirst ? (i == 1) : (i == 0)) ? start.x : neighbor.x;
		s16 y = (xfirst ? (i == 0) : (i == 1)) ? start.y : neighbor.y;
		auto slot = get(Vec3s(x, y, bag));
		if(insertIntoStackAt(item, slot, true)) {
			return slot;
		}
		if(insertIntoNewSlotAt(item, slot)) {
			return slot;
		}
	}
	
	return insertImpl(item, fallback);
}

static bool storePlayerCollectionItem(Entity * item, Entity * container) {
	if(!portGameplay() || container != entities.player() || !item
	   || !(item->ioflags & IO_ITEM) || (item->ioflags & IO_MOVABLE)
	   || IsInPlayerInventory(item)) return false;
	// Snapshot before scripts: adding a key can replace the keyring and destroy the key.
	std::vector<EntityHandle> collections;
	for(auto slot : container->inventory->slots()) {
		if(slot.entity && slot.show && slot.entity != item
		   && (isNotesBook(slot.entity) || slot.entity->className().find("keyring") == 0)) {
			collections.push_back(slot.entity->index());
		}
	}
	for(EntityHandle handle : collections) {
		Entity * collection = entities.get(handle);
		if(!collection) continue;
		if(isNotesBook(collection)) {
			// Preserve pickup quest events as well as the original sheet and its scripts.
			const EntityHandle sheet = item->index();
			if(notesBookStoreSheet(*collection, *item)) {
				if(entities.get(sheet) == item) ARX_INVENTORY_Declare_InventoryIn(item, container);
				return true;
			}
		} else if(item->className().find("key") != std::string_view::npos
		          && item->className().find("keyring") == std::string_view::npos
		          && item->className().find("dissident_key") == std::string_view::npos) {
			const std::string id = item->idString();
			ARX_INVENTORY_Declare_InventoryIn(item, container);
			item = entities.getById(id);
			if(!item) return true;
			collection = entities.get(handle);
			if(!collection) return false;
			SendIOScriptEvent(item, collection, SM_COMBINE, ScriptParameters(id));
			return !entities.getById(id);
		}
	}
	return false;
}

bool Inventory::insert(Entity * item, InventoryPos pos) {
	if(storePlayerCollectionItem(item, owner())) return true;

	
	if(insertGold(item)) {
		return true;
	}
	
	if(item && (item->ioflags & IO_ITEM) && !(item->ioflags & IO_MOVABLE)) {
		if(InventoryPos newPos = insertImpl(*item, pos)) {
			ARX_INVENTORY_Declare_InventoryIn(get(newPos).entity, owner());
			return true;
		}
	}
	
	return false;
}

bool Inventory::insertAt(Entity * item, s16 bag, Vec2f pos, InventoryPos fallback) {
	if(storePlayerCollectionItem(item, owner())) return true;

	
	if(insertGold(item)) {
		return true;
	}
	
	if(item && (item->ioflags & IO_ITEM) && !(item->ioflags & IO_MOVABLE)) {
		if(InventoryPos newPos = insertAtImpl(*item, bag, pos, fallback)) {
			ARX_SOUND_PlayInterface(g_snd.INVSTD);
			ARX_INVENTORY_Declare_InventoryIn(get(newPos).entity, owner());
			return true;
		}
	}
	
	return false;
}

bool Inventory::moveAllTo(Inventory & target) {
	if(&target == this || target.width() < width() || target.height() < height() || target.bags() < bags()) {
		return false;
	}
	for(auto slot : target.slots()) {
		if(slot.entity) return false;
	}
	for(auto slot : slotsInGrid()) {
		if(slot.entity && slot.show) {
			Entity * item = slot.entity;
			item->setOwner(nullptr);
			const bool inserted = target.insertIntoNewSlotAt(*item, slot);
			arx_assert(inserted);
			ARX_UNUSED(inserted);
			item->show = SHOW_FLAG_IN_INVENTORY;
		}
	}
	return true;
}

bool Inventory::insertAtNoEvent(Entity * item, InventoryPos pos) {
	
	if(insertGold(item)) {
		return true;
	}
	
	if(!item || !(item->ioflags & IO_ITEM) || (item->ioflags & IO_MOVABLE)) {
		return false;
	}
	
	if(insertIntoNewSlotAt(*item, pos)) {
		return true;
	}
	
	return insertImpl(*item, pos);
}

void Inventory::remove(Entity & item) {
	
	arx_assert(item.ioflags & IO_ITEM);
	arx_assert(item.owner() == owner());
	
	Vec3s pos = item._itemdata->m_inventoryPos;
	arx_assert(pos.x >= 0 && pos.y >= 0 && pos.z >= 0);
	arx_assert(pos.x + item.m_inventorySize.x <= width());
	arx_assert(pos.y + item.m_inventorySize.y <= height());
	arx_assert(get(pos).show == true);
	arx_assert(item.show == SHOW_FLAG_LINKED || item.show == SHOW_FLAG_IN_INVENTORY);
	
	LogDebug(" - " << '(' << m_owner.idString() << ", " << pos.z << ", " << pos.x << ", " << pos.y << ')'
	         << " remove " << item.idString()
	         << " [" << item._itemdata->count << '/' << item._itemdata->playerstacksize << "]: "
	         << int(item.m_inventorySize.x) << 'x' << int(item.m_inventorySize.y));
	
	set(pos).show = false;
	for(auto slot : slotsForItem(pos, item)) {
		arx_assert(slot.entity == &item);
		arx_assert(slot.show == false);
		slot.entity = nullptr;
	}
	
	item._itemdata->m_inventoryPos = Vec3s(-1);
	
	item.updateOwner();
	
}

namespace {

//! Compare items by their size and name
struct ItemSizeComaparator {
	bool operator()(const Entity * a, const Entity * b) const {
		int sizea = a->m_inventorySize.x * a->m_inventorySize.y * a->m_inventorySize.y;
		int sizeb = b->m_inventorySize.x * b->m_inventorySize.y * b->m_inventorySize.y;
		if(sizea != sizeb) {
			return (sizea > sizeb);
		}
		int locname = a->locname.compare(b->locname);
		if(locname != 0) {
			return (locname < 0);
		}
		int name = a->idString().compare(b->idString());
		if(name != 0) {
			return (name < 0);
		}
		if(a->_itemdata->count != b->_itemdata->count) {
			return (a->_itemdata->count > b->_itemdata->count);
		}
		return (a < b);
	}
};

} // anonymous namespace

void Inventory::stackDuplicates() {
	// Read slots afresh after every merge: combineItemStacks may destroy its source entity.
	size_t targetIndex = 0;
	for(auto targetSlot : slotsInGrid()) {
		Entity * target = targetSlot.entity;
		const size_t currentTarget = targetIndex++;
		if(!target || !targetSlot.show || !(target->gameFlags & GFLAG_INTERACTIVITY)) continue;
		size_t sourceIndex = 0;
		for(auto sourceSlot : slotsInGrid()) {
			if(sourceIndex++ <= currentTarget) continue;
			Entity * source = sourceSlot.entity;
			if(!source || !sourceSlot.show || source == target || !(source->gameFlags & GFLAG_INTERACTIVITY)) continue;
			combineItemStacks(target, source);
		}
	}
}

//! Sort the inventory and stack duplicate items
void Inventory::optimize() {
	
	LogDebug("collecting items");
	
	// Collect all inventory items
	std::vector<Entity *> items;
	std::vector<Vec3s> positions;
	for(auto slot : slotsInGrid()) {
		if(slot.entity && slot.show) {
			items.push_back(slot.entity);
			positions.push_back(slot);
			remove(*slot.entity);
		}
		arx_assert(!slot.entity && !slot.show);
	}
	
	// Sort the items by their size and name
	std::sort(items.begin(), items.end(), ItemSizeComaparator());
	
	LogDebug("sorting");
	#ifdef ARX_DEBUG
	for(const Entity * item : items) {
		LogDebug(" - " << item->idString() << ": "
		         << int(item->m_inventorySize.x) << 'x' << int(item->m_inventorySize.y));
	}
	#endif
	
	LogDebug("putting back items");
	
	// Now put the items back into the inventory
	std::vector<Entity *> remaining;
	for(Entity * item : items) {
		if(!remaining.empty() || !insertImpl(*item)) {
			remaining.push_back(item);
		}
	}
	
	// If we failed to insert any items, put all items back at their original positions
	// Note that some items might have already been merged
	if(!remaining.empty()) {
		LogWarning << "Failed to optimize " << m_owner.idString() << " inventory";
		
		for(auto slot : slots()) {
			if(slot.entity && slot.show) {
				remaining.push_back(slot.entity);
				remove(*slot.entity);
			}
			arx_assert(!slot.entity && !slot.show);
		}
		
		for(Entity * item : remaining) {
			Vec3s pos;
			for(size_t i = 0; i < items.size(); i++) {
				if(items[i] == item) {
					pos = positions[i];
					break;
				}
			}
			if(!insertImpl(*item, { owner(), pos })) {
				LogWarning << "Could not restory original position of " << item->idString() << " in "
				           << m_owner.idString() << " inventory";
				PutInFrontOfPlayer(item);
			}
		}
		
	}
	
}

/*!
 * \brief Cleans Player inventory
 */
void CleanInventory() {
	
	if(!entities.player()) {
		return;
	}
	
	for(auto slot : entities.player()->inventory->slots()) {
		if(slot.entity) {
			entities.player()->inventory->remove(*slot.entity);
		}
		arx_assert(!slot.entity && !slot.show);
	}
	
}

void optimizeInventory(Entity * container) {
	
	arx_assert(container && container->inventory);
	
	container->inventory->optimize();
	
}

bool giveToPlayer(Entity * item) {
	ARX_INVENTORY_IdentifyIO(item);
	if(entities.player()->inventory->insert(item)) {
		return true;
	} else {
		PutInFrontOfPlayer(item);
		return false;
	}
}

bool giveToPlayer(Entity * item, InventoryPos pos) {
	ARX_INVENTORY_IdentifyIO(item);
	if(entities.player()->inventory->insert(item, pos)) {
		return true;
	} else {
		PutInFrontOfPlayer(item);
		return false;
	}
}

InventoryPos removeFromInventories(Entity * item) {
	
	if(!item || !(item->ioflags & IO_ITEM)) {
		return { };
	}
	
	InventoryPos pos = locateInInventories(item);
	if(!pos) {
		return { };
	}
	
	arx_assert(pos.container && pos.container->inventory);
	
	pos.container->inventory->remove(*item);
	
	return pos;
}

InventoryPos locateInInventories(const Entity * item) {
	
	if(!item || !(item->ioflags & IO_ITEM) || item->_itemdata->m_inventoryPos.z < 0) {
		return { };
	}
	
	arx_assume(item->owner());
	
	return { item->owner(), item->_itemdata->m_inventoryPos };
}

bool insertIntoInventory(Entity * item, InventoryPos pos) {
	
	if(pos.container && pos.container->inventory) {
		if(pos.container->inventory->insert(item, pos)) {
			return true;
		}
	}
	
	return false;
}

bool insertIntoInventoryAt(Entity * item, Entity * container, InventoryPos::index_type bag, Vec2f pos,
                           InventoryPos previous) {
	
	arx_assert(container && container->inventory);
	
	InventoryPos fallback;
	if(previous.container == container) {
		fallback = previous;
	}
	
	return container->inventory->insertAt(item, bag, pos, fallback);
}

bool insertIntoInventoryAtNoEvent(Entity * item, InventoryPos pos) {
	
	if(pos.container) {
		arx_assert(pos.container->inventory);
		return pos.container->inventory->insertAtNoEvent(item, pos);
	}
	
	return false;
}

/*!
 * \brief Gets real world position for an IO (can be used for non items)
 * (even in an inventory or being dragged)
 *
 * Put the position in "pos". returns true if position was found
 * or false if object is invalid, or position not defined.
 */
Vec3f GetItemWorldPosition(const Entity * io) {
	
	arx_assert(io);
	
	if(g_draggedEntity == io) {
		// Set position to approximate center of player.
		// This is done even if the entity is being dragged in the world in order to avoid triggering
		// any events until the entity is dropped.
		return player.pos + Vec3f(0.f, 80.f, 0.f);
	}

	// Not in scene ?
	if(io->show != SHOW_FLAG_IN_SCENE) {
		
		if(IsEquipedByPlayer(io)) {
			return player.pos + Vec3f(0.f, 80.f, 0.f);
		}
		
		InventoryPos pos = locateInInventories(io);
		if(pos) {
			if(pos.container == entities.player()) {
				return player.pos + Vec3f(0.f, 80.f, 0.f);
			} else {
				return pos.container->pos;
			}
		}
		
	}
	
	return io->pos;
}

/*!
 * \brief Gets real world position for an IO to spawn a sound
 */
Vec3f GetItemWorldPositionSound(const Entity * io) {
	
	arx_assert(io);
	
	if(g_draggedEntity == io) {
		return ARX_PLAYER_FrontPos();
	}
	
	if(io->show != SHOW_FLAG_IN_SCENE) {
		
		if(IsEquipedByPlayer(io)) {
			return ARX_PLAYER_FrontPos();
		}
		
		InventoryPos pos = locateInInventories(io);
		if(pos) {
			if(pos.container == entities.player()) {
				return ARX_PLAYER_FrontPos();
			} else {
				return pos.container->pos;
			}
		}
		
	}
	
	return io->pos;
}

bool IsInPlayerInventory(Entity * io) {
	// Dragged stacks are still considered to be in the player inventory because cooking scripts
	// are not designed to handle them in the scene.
	// Maybe this should also be the case for individual items being dragged but AF 1.21 did not do that.
	// Containers inside the bag (the notes book) are an addition of the port: what they hold is the player's too
	bool nested = false;
	if(portGameplay()) {
		const Entity * owner = io ? io->owner() : nullptr;
		while(owner && owner != entities.player()) {
			owner = owner->owner();
		}
		nested = (owner == entities.player());
	}
	return nested || locateInInventories(io).container == entities.player()
	       || (io && g_draggedEntity == io && (io->ioflags & IO_ITEM) && io->_itemdata->count > 1);
}

Entity * getInventoryItemWithLowestDurability(std::string_view className, float minDurability) {
	
	Entity * item = nullptr;
	
	for(auto slot : entities.player()->inventory->slotsInOrder()) {
		if(slot.entity && slot.show && slot.entity->className() == className
		   && slot.entity->durability >= minDurability
		   && (!item || slot.entity->durability < item->durability)) {
			item = slot.entity;
		}
	}
	
	return item;
}

namespace {
constexpr std::string_view PlayerQuiverSelection = "$arx3ds_quiver";
constexpr std::string_view PlayerQuiverEffect = "#arx3ds_quiver_effect";

long playerQuiverEffect(const Entity & quiver) {
	const ArrowTreatment coating = arrowCoating(quiver).type;
	if(coating == ArrowTreatment::Fire) return 1;
	if(coating == ArrowTreatment::Blood) return 2;
	return quiver.poisonous > 0 && quiver.poisonous_count != 0 ? 3 : 0;
}

void rememberPlayerQuiver(const Entity * quiver, bool lockPlain = false) {
	const long effect = quiver ? playerQuiverEffect(*quiver) : 0;
	const std::string id = quiver && (effect != 0 || lockPlain) ? quiver->idString() : std::string();
	if(GETVarValueText(svar, PlayerQuiverSelection) != id) SETVarValueText(svar, PlayerQuiverSelection, std::string(id));
	if(GETVarValueLong(svar, PlayerQuiverEffect) != effect) SETVarValueLong(svar, PlayerQuiverEffect, effect);
}
}

bool selectPlayerQuiver(Entity & quiver) {
	if(!g_dualScreenLayout || quiver.className() != "arrows" || quiver.durability < 1.f
	   || !IsInPlayerInventory(&quiver)) return false;
	rememberPlayerQuiver(&quiver, true);
	ARX_SOUND_PlayInterface(g_snd.INVSTD);
	notification_add("system_arrow_selected");
	return true;
}

Entity * getPlayerQuiverToShoot() {
	if(!entities.player() || !entities.player()->inventory) return nullptr;
	const std::string_view selected = GETVarValueText(svar, PlayerQuiverSelection);
	const long effect = GETVarValueLong(svar, PlayerQuiverEffect);
	for(auto slot : entities.player()->inventory->slotsInOrder()) {
		Entity * quiver = slot.entity;
		if(quiver && slot.show && quiver->className() == "arrows" && quiver->durability >= 1.f
		   && quiver->idString() == selected && playerQuiverEffect(*quiver) == effect) return quiver;
	}
	
	// The original order, unless a quiver was chosen by hand above
	if(!portGameplay()) return getInventoryItemWithLowestDurability("arrows", 1.f);
	
	Entity * prepared = nullptr;
	for(auto slot : entities.player()->inventory->slotsInOrder()) {
		if(slot.entity && slot.show && slot.entity->durability >= 1.f
		   && arrowCoating(*slot.entity).type != ArrowTreatment::None
		   && (!prepared || slot.entity->durability < prepared->durability)) prepared = slot.entity;
	}
	if(prepared) {
		rememberPlayerQuiver(prepared);
		return prepared;
	}
	Entity * poisoned = nullptr;
	for(auto slot : entities.player()->inventory->slotsInOrder()) {
		Entity * quiver = slot.entity;
		if(quiver && slot.show && quiver->className() == "arrows" && quiver->durability >= 1.f
		   && quiver->poisonous > 0.f && quiver->poisonous_count != 0
		   && (!poisoned || quiver->poisonous > poisoned->poisonous
		       || (quiver->poisonous == poisoned->poisonous && quiver->durability < poisoned->durability))) {
			poisoned = quiver;
		}
	}
	
	Entity * result = poisoned ? poisoned : getInventoryItemWithLowestDurability("arrows", 1.f);
	rememberPlayerQuiver(result);
	return result;
}

bool useInventoryItemWithLowestDurability(std::string_view className, float minDurability) {

	Entity * item = nullptr;
	for(auto slot : entities.player()->inventory->slotsInOrder()) {
		Entity * candidate = slot.entity;
		if(candidate && slot.show && candidate->className() == className
		   && (candidate->gameFlags & GFLAG_INTERACTIVITY) && candidate->durability >= minDurability
		   && (!item || candidate->durability < item->durability)) item = candidate;
	}
	if(!item) {
		return false;
	}

	SendIOScriptEvent(entities.player(), item, SM_INVENTORYUSE);

	return true;
}

void ARX_INVENTORY_IdentifyIO(Entity * _pIO) {
	if(_pIO && (_pIO->ioflags & IO_ITEM) && _pIO->_itemdata->equipitem) {
		if(player.m_skillFull.objectKnowledge + player.m_attributeFull.mind
		   >= _pIO->_itemdata->equipitem->elements[IO_EQUIPITEM_ELEMENT_Identify_Value].value) {
			SendIOScriptEvent(entities.player(), _pIO, SM_IDENTIFY);
		}
	}
}

void ARX_INVENTORY_IdentifyAll() {
	
	for(auto slot : entities.player()->inventory->slots()) {
		if(slot.entity && slot.show) {
			ARX_INVENTORY_IdentifyIO(slot.entity);
		}
	}
	
}

// Dual layout: all matching items stack to 99 except weapons, armour and rings.
// Gold and arrows retain their own representation; quivers combine their durability below.
static constexpr short DualStackSize = 99;
static constexpr float DualQuiverArrows = 999.f;

short itemStackSize(const Entity & item) {
	
	const short size = item._itemdata->playerstacksize;
	if(portGameplay() && (item.className() == "notes_book" || item.inventory)) {
		return 1;
	}
	const ItemType equipment = OBJECT_TYPE_WEAPON | OBJECT_TYPE_DAGGER | OBJECT_TYPE_1H | OBJECT_TYPE_2H
	                                | OBJECT_TYPE_BOW | OBJECT_TYPE_SHIELD | OBJECT_TYPE_ARMOR
	                                | OBJECT_TYPE_HELMET | OBJECT_TYPE_LEGGINGS | OBJECT_TYPE_RING;
	if(!portGameplay() || (item.type_flags & equipment) || (item.ioflags & IO_GOLD)
	   || item.className() == "arrow" || item.classPath().string().find("/weapons/") != std::string::npos
	   || item.classPath().string().find("/armor/") != std::string::npos) {
		return size;
	}
	
	return DualStackSize;
}

static bool isQuiver(const Entity & item) {
	return item.className() == "arrows";
}

//! Dual layout: the arrows of source go into the quiver target, up to DualQuiverArrows; the rest stays in source
static bool combineQuivers(Entity * target, Entity * source) {
	
	if(target->poisonous != source->poisonous || target->poisonous_count != source->poisonous_count
	   || target->durability >= DualQuiverArrows) {
		return false;
	}
	
	const float arrows = std::min(source->durability, DualQuiverArrows - target->durability);
	if(!mergeArrowCoatings(*target, *source, int(arrows))) return false;
	// The maximum stays: the price follows durability / maximum (ARX_INTERACTIVE_GetPrice), so it grows with the arrows
	target->durability += arrows;
	source->durability -= arrows;
	
	if(source->durability > 0.f) {
		return false;
	}
	
	source->destroy();
	return true;
}

bool insertSingleArrow(Inventory & inventory, short poisonous) {
	
	poisonous = std::max<short>(poisonous, 0);
	
	if(portGameplay()) {
		// No new entity (its mesh and script are loaded) when an existing quiver takes the arrow.
		// A poisoned arrow joins a quiver of the same poison and brings its poisoned shot along.
		for(auto slot : inventory.slots()) {
			Entity * quiver = slot.entity;
			if(!slot.show || !quiver || !isQuiver(*quiver) || !(quiver->gameFlags & GFLAG_INTERACTIVITY)) {
				continue;
			}
			const bool samePoison = (poisonous > 0)
			                        ? quiver->poisonous == poisonous && quiver->poisonous_count > 0
			                        : quiver->poisonous == 0 && quiver->poisonous_count == 0;
			if(samePoison && arrowCoating(*quiver).type == ArrowTreatment::None && quiver->durability > 0.f && quiver->durability + 1.f <= DualQuiverArrows) {
				quiver->durability += 1.f;
				if(poisonous > 0) {
					quiver->poisonous_count++;
				}
				return true;
			}
		}
	}
	
	Entity * arrow = AddItem("graph/obj3d/interactive/items/weapons/arrows/arrows");
	if(!arrow) {
		return false;
	}
	arrow->scriptload = 1;
	SendInitScriptEvent(arrow);
	arrow->durability = 1.f;
	arrow->max_durability = 100.f;
	arrow->poisonous = poisonous;
	arrow->poisonous_count = (poisonous > 0) ? 1 : 0;
	if(inventory.insert(arrow)) {
		return true;
	}
	
	delete arrow;
	return false;
}

void moveAlchemyStack(Entity & ingredient, Entity & result) {
	if(!portGameplay() || !(ingredient.ioflags & IO_ITEM) || !(result.ioflags & IO_ITEM)
	   || !IsInPlayerInventory(&ingredient)) {
		return;
	}
	// Keep script skill checks, sounds and the distillation timer. Only a completed recipe transfers its count.
	static constexpr std::pair<std::string_view, std::string_view> recipes[] = {
		{ "fern", "powder_fern" },
		{ "medicinal_herb", "powder_antidote" },
		{ "waterlily", "powder_water_lily" },
		{ "snow_drop", "powder_snow_drop" },
		{ "morning_glory", "powder_morning_glory" },
		{ "potion2beblue", "potion_mana" },
		{ "potion2begreen", "potion_green" },
		{ "potion2beorange", "potion_life" },
		{ "potion2bepurple", "potion_purple" },
		{ "potion2bewhite", "potion_invisible" },
	};
	for(const auto & [from, to] : recipes) {
		if(ingredient.className() == from && result.className() == to) {
			if(from.substr(0, 9) == "potion2be") {
				// Distil exactly one dose; REPLACEME removes just one from the remaining stack.
				const float chance = glm::clamp(player.m_skillFull.objectKnowledge - 50.f, 0.f, 50.f) * 0.005f;
				result._itemdata->count = Random::getf() < chance ? 2 : 1;
			} else {
				result._itemdata->count = ingredient._itemdata->count;
				ingredient._itemdata->count = 1;
			}
			return;
		}
	}
}

//! Stacked objects must retain their enchantments, charges and script state.
static bool sameStackProperties(const Entity & a, const Entity & b) {
	if(a.poisonous != b.poisonous || a.poisonous_count != b.poisonous_count
	   || a._itemdata->price != b._itemdata->price) {
		return false;
	}
	const std::string_view name = a.className();
	const bool gemstone = name == "diamond" || name == "ruby" || name == "emerald" || name == "gem";
	const bool randomSize = gemstone || name == "food_fish" || name == "morning_glory";
	auto cosmetic = [&](const SCRIPT_VAR & var) {
		// Loot provenance affects corpse cleanup, not the properties of an inventory item.
		return var.name == "\xA3" "arx3ds_corpse"
		       || (randomSize && (var.name == "\xA7" "scale" || var.name == "\xA7" "rnd"));
	};
	auto stateCount = [&](const Entity & entity) {
		return std::count_if(entity.m_variables.begin(), entity.m_variables.end(), [&](const SCRIPT_VAR & var) {
			return !cosmetic(var);
		});
	};
	if(stateCount(a) != stateCount(b)) {
		return false;
	}
	for(const SCRIPT_VAR & var : a.m_variables) {
		if(cosmetic(var)) {
			continue;
		}
		const SCRIPT_VAR * other = GetVarAddress(b.m_variables, var.name);
		if(!other || var.ival != other->ival || var.fval != other->fval || var.text != other->text) {
			return false;
		}
	}
	const IO_EQUIPITEM * x = a._itemdata->equipitem;
	const IO_EQUIPITEM * y = b._itemdata->equipitem;
	if(bool(x) != bool(y)) {
		return false;
	}
	if(x) {
		for(size_t i = 0; i < IO_EQUIPITEM_ELEMENT_Number; i++) {
			if(x->elements[i].value != y->elements[i].value || x->elements[i].flags != y->elements[i].flags
			   || x->elements[i].special != y->elements[i].special) {
				return false;
			}
		}
	}
	return true;
}

bool combineItemStacks(Entity * target, Entity * source) {
	
	arx_assert(target && (target->ioflags & IO_ITEM) && (target->gameFlags & GFLAG_INTERACTIVITY));
	arx_assert(source && (source->ioflags & IO_ITEM) && (source->gameFlags & GFLAG_INTERACTIVITY));
	arx_assert(source != target);
	
	if(portGameplay() && isQuiver(*target) && isQuiver(*source)) {
		return combineQuivers(target, source);
	}
	
	const short size = itemStackSize(*target);
	
	// Cannot merge into full stacks
	if(target->_itemdata->count >= size) {
		return false;
	}
	
	// A known potion also identifies another bottle of the exact same potion class.
	if(portGameplay() && source->classPath() == target->classPath()
	   && source->className().substr(0, 7) == "potion_"
	   && (source->locname != "description_potion" || target->locname != "description_potion")) {
		SendIOScriptEvent(entities.player(), source, SM_IDENTIFY);
		SendIOScriptEvent(entities.player(), target, SM_IDENTIFY);
	}

	// Cannot merge stacks of different items or non-stackeable items
	if(size <= 1 || !IsSameObject(source, target)
	   || (portGameplay() && !(target->ioflags & IO_GOLD) && !sameStackProperties(*source, *target))) {
		return false;
	}
	
	// Gold stacks use price instead of count
	if((target->ioflags & IO_GOLD) && (source->ioflags & IO_GOLD)) {
		target->_itemdata->price += source->_itemdata->price;
		source->destroy();
		return true;
	}
	
	// Get the number of items to add to the stack
	short int remainingSpace = size - target->_itemdata->count;
	short int count = std::min(source->_itemdata->count, remainingSpace);
	
	LogDebug(target->idString() << " [" << target->_itemdata->count << '/'
	         << target->_itemdata->playerstacksize << "] += "
	         << source->idString() << " x" << count << '/' << source->_itemdata->count);
	
	target->scale = target->scale * float(target->_itemdata->count) + source->scale * float(count);
	
	target->_itemdata->count += count, source->_itemdata->count -= count;
	
	target->scale /= float(target->_itemdata->count);
	
	if(source->_itemdata->count != 0) {
		// We inserted some of the items into the stack, but there was not enough
		// space for all of them.
		return false;
	}
	
	// Delete the old item
	source->destroy();
	return true;
}
