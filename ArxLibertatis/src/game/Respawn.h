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

#ifndef ARX_GAME_RESPAWN_H
#define ARX_GAME_RESPAWN_H

class Entity;

/*!
 * Dual screen (owner decisions 20.10, decisions/0029-respawn.md): the common hostile creatures come back some game
 * minutes after their death, only on entering the level and at least 15 metres from its entry point.
 *
 * Common: an NPC of the level (not spawned by a script nor summoned) of a hostile kind (a list: rats, spiders, ratmen,
 * undead, demons, golems, and goblins, trolls, snake women, liches which come back as enemies of the player), whose
 * instance script is none or trivial (looks, stats, loot, movement only), with no QUEST command, not invulnerable,
 * not a shop. The first death brings back two (the double next to the point), each then comes back alone; with the
 * level of the player and the difficulty up to 1-5 per point (extras, one per return, some at places the player
 * walked by), extras limited to 40 on a level; all overdue records are attempted on entry. The new ones are new instances of the class (like the SPAWN NPC script
 * command), on a free floor (never in a wall or a prop), stronger and worth more with the level of the player and
 * the difficulty, sometimes a stronger relative (rat -> ratman, spiderling -> spider -> giant spider, goblin -> lord,
 * zombie -> mummy; owner 21.10). The corpse goes away when it comes back, with what is left on it or dropped by it.
 *
 * The pending returns live in the global script variable "$respawn_3ds" (saved and loaded with the other globals,
 * cleared on a new game; old saves have none). The times are on the game clock, which runs on over the level changes
 * and is in the saves. Off on the desktop layout and with [game] respawn_3ds=false.
 */

//! Forget what is cached of the savegame variables and of the level, when the gameplay mode changes
void resetRespawnCaches();

//! From ARX_DAMAGES_ForceDeath: remembers the death of a common creature
void respawnOnDeath(Entity & npc);

//! Per frame: scaling and placement checks; overdue creatures return only in the entry batch.
void respawnUpdate();

//! Drop a generated goblin's drawn torch when entering combat or drawing/replacing its weapon.
void respawnDropCombatTorch(Entity & npc);
//! A living NPC holds this torch on its hand attachment: fuel is paused until it is released.
bool npcHoldsInfiniteTorch(const Entity & torch);

//! Dual screen: keep one corpse in a cluster, turn nearby ordinary corpses into loot containers.
void corpseBagsUpdate();

//! After a real level transition, once the player has reached the entry point (not on loading a save).
void respawnOnLevelEntered();

/*!
 * The strength factor k the scaling of the respawn gave this NPC (life, damage, armor; decisions/0029-respawn.md):
 * a came-back one, or an original of the level raised to the level of the player (its local variable @arx3ds_k, saved
 * with it); 0 if it has none. For the label and the bestiary.
 */
[[nodiscard]] float respawnStrengthOf(const Entity & npc);

//! Apply NPC XP scaling and difficulty to the scripted reward for staking a zombie.
long respawnStakeExperience(const Entity & npc, long base);

//! Remember harvesting a potion plant placed in the world (also the plants grown back by this system).
void plantOnHarvest(Entity & plant);
//! Called after loading a level, including a saved game: regrow plants overdue by one game hour.
void plantsOnLevelLoaded();

//! Latest queued game-time deadline across areas belonging to this book map; -1 none, -2 disabled.
long long respawnLatestMapDeadline(long mapLevel);

#endif // ARX_GAME_RESPAWN_H
