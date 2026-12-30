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

#include "game/magic/Precast.h"

#include <algorithm>

#include "cinematic/CinematicController.h"
#include "core/GameTime.h"
#include "core/Config.h"
#include "core/PortGameplay.h"
#include "core/Localisation.h"
#include "game/EntityManager.h"
#include "game/Player.h"
#include "game/Spells.h"
#include "game/magic/RuneDraw.h"
#include "game/magic/SpellData.h"
#include "gui/Menu.h"
#include "gui/Interface.h"
#include "gui/Notification.h"
#include "gui/Speech.h"
#include "scene/GameSound.h"

const size_t MAX_PRECAST = 3;

GameInstant LAST_PRECAST_TIME = 0;

util::HandleVector<PrecastHandle, PRECAST_STRUCT> g_precast;

namespace {

struct RecastSpell {
	SpellType typ = SPELL_NONE;
	SpellcastFlags flags;
	GameDuration duration;
};

// The last spell the player cast, and the recast whose runes are drawn (typ SPELL_NONE: none)
RecastSpell g_lastSpell;
RecastSpell g_recast;
size_t g_recastRune = 0;
GameInstant g_recastRuneEnd = 0;
// Stable slots used by Config::consoleBuffSet. Do not reorder.
constexpr SpellType g_buffSetTypes[] = { SPELL_HARM, SPELL_LIFE_DRAIN, SPELL_MANA_DRAIN,
    SPELL_ARMOR, SPELL_FIRE_PROTECTION, SPELL_COLD_PROTECTION, SPELL_BLESS };
int g_restoreBuffSet = 0;
size_t g_restoreBuffSlot = 0;
bool g_recastFromBuffSet = false;

} // anonymous namespace

void ARX_SPELLS_Precast_Reset() {
	LAST_PRECAST_TIME = 0;
	g_precast.clear();
	ARX_SPELLS_Precast_CancelRecast();
}

void ARX_SPELLS_Precast_ForgetLast() {
	g_lastSpell = RecastSpell();
}

void ARX_SPELLS_Precast_Add(SpellType typ, long _level, SpellcastFlags flags, GameDuration duration) {
	
	if(g_precast.size() >= MAX_PRECAST) {
		g_precast.erase(g_precast.begin());
	}
	
	if(typ == SPELL_NONE) {
		return;
	}
	
	PRECAST_STRUCT & precast = g_precast.emplace_back();
	precast.typ = typ;
	precast.level = _level;
	precast.launch_time = 0;
	precast.flags = flags;
	precast.duration = duration;
	
}

void ARX_SPELLS_Precast_Launch(PrecastHandle handle) {
	
	if(g_restoreBuffSet || !handle || size_t(handle) >= g_precast.size()) {
		return;
	}
	
	GameDuration elapsed = g_gameTime.now() - LAST_PRECAST_TIME;
	if(elapsed < 1s) {
		return;
	}
	
	PRECAST_STRUCT & precast = g_precast[handle];
	
	if(precast.typ == SPELL_NONE) {
		return;
	}
	
	// Calculate the player's magic level
	float playerSpellLevel = player.spellLevel();
	
	float cost = ARX_SPELLS_GetManaCost(precast.typ, playerSpellLevel);
	
	if((precast.flags & SPELLCAST_FLAG_NOMANA) || player.manaPool.current >= cost) {
		LAST_PRECAST_TIME = g_gameTime.now();
		if(precast.launch_time == 0) {
			precast.launch_time = g_gameTime.now();
			ARX_SOUND_PlaySFX(g_snd.SPELL_CREATE_FIELD);
		}
	} else {
		ARX_SOUND_PlaySFX(g_snd.MAGIC_FIZZLE);
		notification_add("player_cantcast");
		ARX_SPEECH_AddSpeech(*entities.player(), "player_cantcast", ANIM_TALK_NEUTRAL);
	}
	
}

// The duration of a rune drawn by an NPC caster (ARX_SPELLS_UpdateSymbolDraw), at the level of the player clamped as
// for a caster entity (ARX_SPELLS_Launch): 940 ms at level 1 down to 400 ms at level 10, times the speed of the player
static GameDuration recastRuneDuration() {
	const Entity & io = *entities.player();
	float level = glm::clamp(player.spellLevel(), 1.f, 10.f);
	float speedFactor = std::max(io.speed_modif + io.basespeed, 0.01f);
	return std::chrono::duration<float, std::milli>((1000.f - level * 60.f) * speedFactor);
}

static void drawNextRecastRune() {
	Rune rune = spellicons[g_recast.typ].symbols[g_recastRune];
	GameDuration duration = recastRuneDuration();
	ARX_SPELLS_RequestPlayerWorldSymbolDraw(rune, duration);
	// The sound of the rune as when the player draws it (SpellRecognition)
	ARX_SOUND_PlaySFX(g_snd.SYMB[rune]);
	g_recastRuneEnd = g_gameTime.now() + duration;
}

void ARX_SPELLS_Precast_SetLast(SpellType typ, SpellcastFlags flags, GameDuration duration) {
	g_lastSpell.typ = typ;
	g_lastSpell.flags = flags & ~(SPELLCAST_FLAG_PRECAST | SPELLCAST_FLAG_LAUNCHPRECAST);
	g_lastSpell.duration = duration;
}

bool ARX_SPELLS_Precast_IsRecasting() {
	return g_recast.typ != SPELL_NONE;
}

static void clearRecastDraw() {
	if(g_recast.typ != SPELL_NONE) {
		ARX_SPELLS_ClearPlayerWorldSymbolDraw();
	}
	g_recast = RecastSpell();
	g_recastRune = 0;
	g_recastRuneEnd = 0;
	g_recastFromBuffSet = false;
}

void ARX_SPELLS_Precast_CancelRecast() {
	clearRecastDraw();
	g_restoreBuffSet = 0;
	g_restoreBuffSlot = 0;
}

bool ARX_SPELLS_Precast_CanManageBuffSet() {
	// Also true in the original mode: the spell button of the console has to work there (CtrInputBackend). Only the
	// buff set itself is an addition of the port, see Remember/RestoreBuffSet.
	return entities.player() && player.lifePool.current > 0.f
	    && !BLOCK_PLAYER_CONTROLS && !(player.Interface & INTER_PLAYERBOOK)
	    && !isInCinematic() && ARXmenu.mode() == Mode_InGame;
}

void ARX_SPELLS_Precast_RememberBuffSet() {
	if(!portGameplay() || !ARX_SPELLS_Precast_CanManageBuffSet()) return;
	int mask = 0;
	for(size_t i = 0; i < std::size(g_buffSetTypes); ++i) {
		if(spells.getSpellByCaster(EntityHandle_Player, g_buffSetTypes[i])) {
			mask |= 1 << i;
		}
	}
	config.consoleBuffSet = mask;
	config.save();
	notification_add(std::string(getLocalised(mask ? "system_buff_set_saved" : "system_buff_set_empty_saved")));
}

void ARX_SPELLS_Precast_RestoreBuffSet() {
	if(!portGameplay() || !ARX_SPELLS_Precast_CanManageBuffSet() || ARX_SPELLS_Precast_IsRecasting()
	   || g_restoreBuffSet) return;
	if(!config.consoleBuffSet) {
		notification_add(std::string(getLocalised("system_buff_set_empty")));
		return;
	}
	// Do not collide with a prepared spell already in its casting animation.
	if(std::any_of(g_precast.begin(), g_precast.end(), [](const PRECAST_STRUCT & spell) {
		return spell.launch_time > 0;
	})) return;
	g_restoreBuffSet = config.consoleBuffSet;
	g_restoreBuffSlot = 0;
}

static void updateBuffSet() {
	if(!g_restoreBuffSet) return;
	if(!ARX_SPELLS_Precast_CanManageBuffSet()) {
		ARX_SPELLS_Precast_CancelRecast();
		return;
	}
	if(ARX_SPELLS_Precast_IsRecasting()) return;
	// Finish one casting animation before drawing the next spell's runes.
	const Entity & io = *entities.player();
	if(io.anims[ANIM_CAST] && io.animlayer[1].cur_anim == io.anims[ANIM_CAST]
	   && !(io.animlayer[1].flags & EA_ANIMEND)) return;
	while(g_restoreBuffSlot < std::size(g_buffSetTypes)) {
		size_t slot = g_restoreBuffSlot++;
		SpellType type = g_buffSetTypes[slot];
		if(!(g_restoreBuffSet & (1 << slot)) || spells.getSpellByCaster(EntityHandle_Player, type)) continue;
		g_recast = RecastSpell();
		g_recast.typ = type;
		g_recast.duration = GameDuration::ofRaw(-1);
		g_recastFromBuffSet = true;
		g_recastRune = 0;
		drawNextRecastRune();
		return;
	}
	g_restoreBuffSet = 0;
	notification_add(std::string(getLocalised("system_buff_set_restored")));
}

void ARX_SPELLS_Precast_RecastLast() {
	
	if(g_restoreBuffSet || ARX_SPELLS_Precast_IsRecasting() || g_lastSpell.typ == SPELL_NONE || !g_precast.empty()) {
		return;
	}
	
	if(spellicons[g_lastSpell.typ].symbols[0] == RUNE_NONE) {
		return;
	}
	
	g_recast = g_lastSpell;
	g_recastRune = 0;
	drawNextRecastRune();
	
}

// The runes of the recast one after another; after the last, the spell is cast
static void updateRecast() {
	
	if(!ARX_SPELLS_Precast_IsRecasting()) {
		return;
	}
	
	if(player.lifePool.current <= 0.f || BLOCK_PLAYER_CONTROLS || (player.Interface & INTER_PLAYERBOOK)
	   || isInCinematic() || ARXmenu.mode() != Mode_InGame) {
		ARX_SPELLS_Precast_CancelRecast();
		return;
	}
	
	if(g_gameTime.now() < g_recastRuneEnd) {
		return;
	}
	
	g_recastRune++;
	if(g_recastRune < spellicons[g_recast.typ].symbols.size()
	   && spellicons[g_recast.typ].symbols[g_recastRune] != RUNE_NONE) {
		drawNextRecastRune();
		return;
	}
	
	// The last rune drawn: the spell is cast at once, as when the player draws its runes (ARX_SPELLS_AnalyseSPELL:
	// level -1 is the level of the player, ARX_SPELLS_ManageMagic: the cast animation), not through the precast queue.
	// As there, the only mana check is the one of ARX_SPELLS_Launch, with its reaction ("player_cantcast").
	RecastSpell spell = g_recast;
	bool fromBuffSet = g_recastFromBuffSet;
	clearRecastDraw();
	// Another action may have applied this buff while its runes were being drawn.
	if(fromBuffSet && spells.getSpellByCaster(EntityHandle_Player, spell.typ)) return;
	Entity & io = *entities.player();
	bool launched = ARX_SPELLS_Launch(spell.typ, io, spell.flags, -1, nullptr, spell.duration);
	if(fromBuffSet && !launched) {
		g_restoreBuffSet = 0;
		notification_add(std::string(getLocalised("system_buff_set_stopped")));
	}
	if(launched && !(player.Interface & INTER_COMBATMODE) && io.anims[ANIM_CAST]) {
		changeAnimation(&io, 1, io.anims[ANIM_CAST]);
	}
	
}

void ARX_SPELLS_Precast_Check() {
	
	updateRecast();
	updateBuffSet();
	
	for(PRECAST_STRUCT & precast : g_precast) {
		
		if(precast.launch_time <= 0 || g_gameTime.now() < precast.launch_time) {
			continue;
		}
		
		AnimLayer & layer1 = entities.player()->animlayer[1];
		if(player.Interface & INTER_COMBATMODE) {
			WILLRETURNTOCOMBATMODE = true;
			ARX_INTERFACE_setCombatMode(COMBAT_MODE_OFF);
			ResetAnim(layer1);
			layer1.flags &= ~EA_LOOP;
		}
		
		if(!layer1.cur_anim || layer1.cur_anim != entities.player()->anims[ANIM_CAST]) {
			changeAnimation(entities.player(), 1, entities.player()->anims[ANIM_CAST]);
			continue;
		}
		
		if(layer1.ctime + 550ms > layer1.currentAltAnim()->anim_time) {
			ARX_SPELLS_Launch(precast.typ, *entities.player(), precast.flags | SPELLCAST_FLAG_LAUNCHPRECAST,
			                  precast.level, nullptr, precast.duration);
			precast.typ = SPELL_NONE;
		}
		
	}
	
	g_precast.erase(std::remove_if(g_precast.begin(), g_precast.end(), [](const PRECAST_STRUCT & precast) {
		return precast.typ == SPELL_NONE;
	}), g_precast.end());
	
}
