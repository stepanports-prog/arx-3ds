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


#ifndef ARX_GAME_LOOTCOOKING_H
#define ARX_GAME_LOOTCOOKING_H

class Entity;

/*!
 * Dual screen: raw food in the inventory of a burning corpse starts cooking (decisions/0030-fire-cooks-loot.md)
 *
 * Sends the COOK event of the cooking zones (COOK_ZONE markers) to the raw chicken, fish, ribs, bread and pies it carries:
 * their own scripts turn them into the cooked class with REPLACEME after a few seconds.
 */
void cookLootOfBurnedNpc(Entity & npc);

/*!
 * Called by REPLACEME before the replaced item is destroyed: a stack cooked by cookLootOfBurnedNpc is cooked whole
 *
 * REPLACEME alone replaces one item of a stack (the destruction takes one off the count), which is right for
 * drinking a potion of a stack but would leave a burned NPC with one cooked piece and the rest raw.
 */
void moveCookedStack(Entity & raw, Entity & cooked);

void spiderDeathLoot(Entity & npc);

#endif // ARX_GAME_LOOTCOOKING_H
