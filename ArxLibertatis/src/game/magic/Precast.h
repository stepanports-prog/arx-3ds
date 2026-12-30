/*
 * Copyright 2014-2022 Arx Libertatis Team (see the AUTHORS file)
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

#ifndef ARX_GAME_MAGIC_PRECAST_H
#define ARX_GAME_MAGIC_PRECAST_H

#include <string>

#include "game/GameTypes.h"
#include "game/magic/Spell.h"
#include "util/HandleContainer.h"


struct PRECAST_STRUCT {
	SpellType typ;
	long level;
	GameInstant launch_time;
	SpellcastFlags flags;
	GameDuration duration;
};

extern util::HandleVector<PrecastHandle, PRECAST_STRUCT> g_precast;

void ARX_SPELLS_Precast_Reset();

void ARX_SPELLS_Precast_Add(SpellType typ, long _level, SpellcastFlags flags, GameDuration duration);
void ARX_SPELLS_Precast_Launch(PrecastHandle handle);
void ARX_SPELLS_Precast_Check();

/*!
 * Console (dual-screen layout): the spell the player cast last (by runes, from the precast queue or on a target),
 * repeated by ZR when no spell is prepared. Kept across level changes (ARX_SPELLS_Precast_Reset leaves it), forgotten
 * when a save is loaded or a new game starts (ARX_SPELLS_Precast_ForgetLast).
 * Called by ARX_SPELLS_Launch for the spells the player really cast (not those without mana or rune checks).
 */
void ARX_SPELLS_Precast_SetLast(SpellType typ, SpellcastFlags flags, GameDuration duration);
void ARX_SPELLS_Precast_ForgetLast();

/*!
 * Console recast (ZR with no prepared spell): the runes of the last spell are drawn one after another in the air in
 * front of the player, as the NPC casters draw theirs; after the last rune the spell is cast at once through
 * ARX_SPELLS_Launch, as a spell whose runes the player drew (its mana check and "not enough mana" reaction), not put
 * into the precast queue. Does nothing while the runes of a recast are drawn.
 */
void ARX_SPELLS_Precast_RecastLast();
bool ARX_SPELLS_Precast_IsRecasting();
//! Stops the runes of a recast without casting (menu, book, death, cinematic)
void ARX_SPELLS_Precast_CancelRecast();

//! Fixed 3DS buff-set gestures; the stored set also includes armed, dormant buffs.
bool ARX_SPELLS_Precast_CanManageBuffSet();
void ARX_SPELLS_Precast_RememberBuffSet();
void ARX_SPELLS_Precast_RestoreBuffSet();

#endif // ARX_GAME_MAGIC_PRECAST_H
