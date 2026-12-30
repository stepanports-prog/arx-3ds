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


#include "game/LootCooking.h"

#include <algorithm>
#include <string_view>
#include <vector>

#include "core/Core.h"
#include "core/PortGameplay.h"
#include "game/Entity.h"
#include "game/Inventory.h"
#include "game/Item.h"
#include "game/NPC.h"
#include "io/log/Logger.h"
#include "script/Script.h"
#include "script/ScriptEvent.h"
#include "scene/Interactive.h"
#include "math/Random.h"
#include <memory>

//! Local long variable set on a raw item sent COOK by cookLootOfBurnedNpc (saved with the item, read by REPLACEME)
static constexpr std::string_view CookedStackVariable = "\xA7" "loot_cooked_3ds";

//! Raw food with an ON COOK script: meat, fish, bread and pies.
static bool isRawFood(const Entity & item) {
	std::string_view name = item.className();
	return name == "food_chicken_uncooked" || name == "food_fish" || name == "ribs" || name == "ribs_mini"
	       || name == "bread_uncooked" || name == "pie_uncooked" || name == "applepie_uncooked"
	       || name == "applepie_uncooked_wine";
}

void cookLootOfBurnedNpc(Entity & npc) {
	
	if(!portGameplay() || !npc.inventory) {
		return;
	}
	
	// Collected first: an item larger than one slot is seen in each of them
	std::vector<Entity *> raw;
	for(auto slot : npc.inventory->slots()) {
		Entity * item = slot.entity;
		if(item && (item->ioflags & IO_ITEM) && isRawFood(*item)
		   && GETVarValueLong(item->m_variables, CookedStackVariable) == 0
		   && std::find(raw.begin(), raw.end(), item) == raw.end()) {
			raw.push_back(item);
		}
	}
	
	for(Entity * item : raw) {
		LogInfo << "Cooking " << item->idString() << " x" << item->_itemdata->count
		        << " carried by " << npc.idString() << " in a burning corpse";
		SETVarValueLong(item->m_variables, CookedStackVariable, 1);
		SendIOScriptEvent(&npc, item, ScriptEventName::parse("cook"));
	}
	
}

void moveCookedStack(Entity & raw, Entity & cooked) {
	
	if(!(raw.ioflags & IO_ITEM) || !(cooked.ioflags & IO_ITEM) || raw._itemdata->count <= 1
	   || GETVarValueLong(raw.m_variables, CookedStackVariable) == 0) {
		return;
	}
	
	// The whole stack: the cooked classes stack as much as the raw ones (PLAYERSTACKSIZE 10), and with a count
	// of one left the raw item is destroyed instead of losing one
	cooked._itemdata->count = raw._itemdata->count;
	raw._itemdata->count = 1;
	
}

void spiderDeathLoot(Entity & npc) {
	if(!portGameplay() || npc.className() != "spider_base") return;
	// The original spider DIE script disables interaction; a lootable body must remain selectable.
	npc.gameFlags |= GFLAG_INTERACTIVITY;
	if(!npc.inventory) npc.inventory = std::make_unique<Inventory>(&npc, Vec2s(3, 11));
	constexpr std::string_view rolled = "\xA7" "spider_loot_rolled";
	if(GETVarValueLong(npc.m_variables, rolled)) return;
	SETVarValueLong(npc.m_variables, rolled, 1);
	const bool scaled = GETVarValueFloat(npc.m_variables, "@arx3ds_k") > 0.f;
	const long xp = scaled ? GETVarValueLong(npc.m_variables, "\xA7" "arx3ds_xp0") : npc._npcdata->xpvalue;
	const bool large = GETVarValueText(npc.m_variables, "\xA3" "type") == "spider_nasty" || xp > 60;
	if(Random::getf() >= (large ? 0.75f : 0.25f)) return;
	if(Entity * poison = AddItem("graph/obj3d/interactive/items/magic/potion_green/potion_green")) {
		poison->scriptload = 1;
		SendInitScriptEvent(poison);
		if(!npc.inventory->insert(poison)) delete poison;
	}
}
