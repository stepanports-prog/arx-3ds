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

#ifndef ARX_GAME_BESTIARY_H
#define ARX_GAME_BESTIARY_H

#include <algorithm>
#include <string>
#include <vector>

#include "graphics/data/MeshManipulation.h"

class Entity;

/*!
 * Dual screen (owner decision 20.10, decisions/0028-bestiary.md): the NPCs the player has met, people and animals
 * too, for the bestiary page of the book. One card per name the game shows for the NPC (its localisation key, the class
 * name if it has none) and class: NPCs that differ only in their stats (random life of the goblins, the strengthened
 * respawned ones) share a card, and each stat is kept as the range over all its NPCs met ("10-14"). Another class with
 * the same shown name makes another card ("Guard (2)"). The stats are kept so that the page shows them when no such
 * NPC is on the level.
 *
 * The list lives in the global script variable "$bestiary_3ds" (saved and loaded with the other globals, cleared on a
 * new game; old saves have none: an empty bestiary). Nothing is recorded on the desktop layout.
 */
struct BestiaryRange {
	
	long min = 0;
	long max = 0;
	
	void set(long value) {
		min = max = value;
	}
	
	void add(const BestiaryRange & other) {
		min = std::min(min, other.min);
		max = std::max(max, other.max);
	}
	
	[[nodiscard]] bool contains(const BestiaryRange & other) const {
		return other.min >= min && other.max <= max;
	}
	
};

//! One card per name the game shows, class and mesh (USEMESH, when not the one of the class)
struct BestiaryEntry {
	
	std::string name;           //!< Localisation key of the name shown to the player, or the class name
	std::string classPath;      //!< Class of the NPC (without ".teo"), for its model
	std::string idleAnim;       //!< Its wait animation, empty if it had none
	BestiaryRange xp;           //!< Experience for a kill before the difficulty
	BestiaryRange life;         //!< Maximum life
	BestiaryRange armor;        //!< Armor class
	BestiaryRange resistMagic;
	BestiaryRange resistPoison;
	BestiaryRange damage;       //!< Damage of its blows (npcdata), 0 if not set
	long kills = 0;             //!< How many the player has killed
	//! Every NPC recorded on the card was invulnerable (IO_INVULNERABILITY) and none was hurt or killed by the player
	bool immortal = false;
	//! Every NPC recorded on the card is a quest NPC (hasQuestScript)
	bool quest = false;
	//! The marks were computed by this build; false for records of earlier builds until an NPC of the card is found
	bool marksKnown = true;
	//! Instance numbers of the NPCs (of the class) recorded on the card: an NPC renamed by its script moves to the card
	//! of its new name, a card left with none is removed
	std::vector<long> contributors;
	//! Every NPC recorded on the card is in contributors (false: a record of an earlier build, never removed)
	bool contributorsComplete = true;
	//! The mesh of the NPCs when not the one of the class (USEMESH: the big goblins, "goblin lords", are goblin_base
	//! with the goblin_lord mesh), part of the key of the card
	std::string mesh;
	//! The mesh and skin tweaks of the first NPC recorded (TWEAK) for the picture: "type:param1:param2|..."
	std::string tweaks;
	//! mesh and tweaks were recorded (false: a record of an earlier build, it takes those of the next NPC recorded on it
	//! and is the card of the NPCs of its name and class whatever their mesh until then)
	bool tweaksKnown = true;
	
};

//! Forgets the list read from the variables, for a change of the gameplay mode
void resetBestiaryCache();

//! The entries in the order they were met
const std::vector<BestiaryEntry> & bestiaryEntries();

//! The tweaks of the picture of the card, in the order the scripts did them
[[nodiscard]] std::vector<TWEAK_INFO> bestiaryTweaks(const BestiaryEntry & entry);

//! The name of the entry as the game shows it to the player
std::string bestiaryDisplayName(const BestiaryEntry & entry);

//! Per frame (after ARX_SCENE_Update): records the NPCs that are in view closer than about 1000 units
void bestiaryUpdate();

//! Records an NPC met in a fight: hit by the player (hurt proves it mortal) or hitting him
void bestiaryEncounter(Entity & npc, bool hurtByPlayer);

//! Records an NPC killed by the player and counts the kill
void bestiaryKilled(Entity & npc);

/*!
 * A quest entity (the purple dots of the minimap and the quest mark of the bestiary): its scripts add a quest of the quest book (QUEST with a key that is
 * not a tutorial hint or a description) or give the player a quest item (INVENTORY PLAYERADD of an items/quest_item/)
 */
[[nodiscard]] bool hasQuestScript(const Entity & entity);

#endif // ARX_GAME_BESTIARY_H
