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

#ifndef ARX_GAME_PLAYER_H
#define ARX_GAME_PLAYER_H

#include <array>
#include <stddef.h>
#include <string>
#include <string_view>
#include <vector>

#include "core/PortGameplay.h"
#include "game/Entity.h"
#include "game/Spells.h"
#include "game/GameTypes.h"
#include "gui/book/Necklace.h"
#include "math/Types.h"
#include "util/Flags.h"

struct EERIE_3DOBJ;
class TextureContainer;

struct ARX_INTERFACE_MEMORIZE_SPELL {
	bool bSpell;
	GameInstant lTimeCreation;
	Rune iSpellSymbols[6];
	
	ARX_INTERFACE_MEMORIZE_SPELL()
		: bSpell(false)
		, lTimeCreation(0)
	{
		for(size_t i = 0; i < std::size(iSpellSymbols); i++) {
			iSpellSymbols[i] = RUNE_NONE;
		}
	}
};

enum PlayerInterfaceFlag {
	INTER_PLAYERBOOK   = 1 << 0,
	INTER_INVENTORY    = 1 << 1,
	INTER_INVENTORYALL = 1 << 2,
	INTER_MINIBOOK     = 1 << 3,
	INTER_MINIBACK     = 1 << 4,
	INTER_LIFE_MANA    = 1 << 5,
	INTER_COMBATMODE   = 1 << 6,
	INTER_NOTE         = 1 << 7, // TODO remove
	INTER_STEAL        = 1 << 8,
	INTER_NO_STRIKE    = 1 << 9
};
DECLARE_FLAGS(PlayerInterfaceFlag, PlayerInterfaceFlags)
DECLARE_FLAGS_OPERATORS(PlayerInterfaceFlags)

enum PlayerMovementFlag {
	PLAYER_MOVE_WALK_FORWARD  = 1 << 0,
	PLAYER_MOVE_WALK_BACKWARD = 1 << 1,
	PLAYER_MOVE_STRAFE_LEFT   = 1 << 2,
	PLAYER_MOVE_STRAFE_RIGHT  = 1 << 3,
	PLAYER_MOVE_JUMP          = 1 << 4,
	PLAYER_MOVE_STEALTH       = 1 << 5,
	PLAYER_ROTATE             = 1 << 6,
	PLAYER_CROUCH             = 1 << 7,
	PLAYER_LEAN_LEFT          = 1 << 8,
	PLAYER_LEAN_RIGHT         = 1 << 9
};
DECLARE_FLAGS(PlayerMovementFlag, PlayerMovement)
DECLARE_FLAGS_OPERATORS(PlayerMovement)

enum PlayerFlag {
	PLAYERFLAGS_NO_MANA_DRAIN   = 1 << 0,
	PLAYERFLAGS_INVULNERABILITY = 1 << 1
};
DECLARE_FLAGS(PlayerFlag, PlayerFlags)
DECLARE_FLAGS_OPERATORS(PlayerFlags)

enum RuneFlag {
	FLAG_AAM         = 1 << RUNE_AAM,
	FLAG_CETRIUS     = 1 << RUNE_CETRIUS,
	FLAG_COMUNICATUM = 1 << RUNE_COMUNICATUM,
	FLAG_COSUM       = 1 << RUNE_COSUM,
	FLAG_FOLGORA     = 1 << RUNE_FOLGORA,
	FLAG_FRIDD       = 1 << RUNE_FRIDD,
	FLAG_KAOM        = 1 << RUNE_KAOM,
	FLAG_MEGA        = 1 << RUNE_MEGA,
	FLAG_MORTE       = 1 << RUNE_MORTE,
	FLAG_MOVIS       = 1 << RUNE_MOVIS,
	FLAG_NHI         = 1 << RUNE_NHI,
	FLAG_RHAA        = 1 << RUNE_RHAA,
	FLAG_SPACIUM     = 1 << RUNE_SPACIUM,
	FLAG_STREGUM     = 1 << RUNE_STREGUM,
	FLAG_TAAR        = 1 << RUNE_TAAR,
	FLAG_TEMPUS      = 1 << RUNE_TEMPUS,
	FLAG_TERA        = 1 << RUNE_TERA,
	FLAG_VISTA       = 1 << RUNE_VISTA,
	FLAG_VITAE       = 1 << RUNE_VITAE,
	FLAG_YOK         = 1 << RUNE_YOK
};
DECLARE_FLAGS(RuneFlag, RuneFlags)
DECLARE_FLAGS_OPERATORS(RuneFlags)

enum JumpPhase {
	NotJumping = 0,
	JumpStart = 1,
	JumpAscending = 2,
	JumpDescending = 4,
	JumpEnd = 5
};

struct PlayerAttribute {
	float strength;
	float dexterity;
	float constitution;
	float mind;
	
	PlayerAttribute()
		: strength(0)
		, dexterity(0)
		, constitution(0)
		, mind(0)
	{}
	
	void add(const PlayerAttribute & other) {
		strength += other.strength;
		dexterity += other.dexterity;
		constitution += other.constitution;
		mind += other.mind;
	}
};

struct PlayerSkill {
	float stealth;
	float mecanism;
	float intuition;
	
	float etheralLink;
	float objectKnowledge;
	float casting;
	
	float projectile;
	float closeCombat;
	float defense;
	
	PlayerSkill()
		: stealth(0)
		, mecanism(0)
		, intuition(0)
		, etheralLink(0)
		, objectKnowledge(0)
		, casting(0)
		, projectile(0)
		, closeCombat(0)
		, defense(0)
	{}
	
	void add(const PlayerSkill & other) {
		stealth += other.stealth;
		mecanism += other.mecanism;
		intuition += other.intuition;
		
		etheralLink += other.etheralLink;
		objectKnowledge += other.objectKnowledge;
		casting += other.casting;
		
		projectile += other.projectile;
		closeCombat += other.closeCombat;
		defense += other.defense;
	}
};

struct PlayerMisc {
	float armorClass;
	float resistMagic;
	float resistPoison;
	float criticalHit;
	float damages;
	
	PlayerMisc()
		: armorClass(0)
		, resistMagic(0)
		, resistPoison(0)
		, criticalHit(0)
		, damages(0)
	{}
	
	void add(const PlayerMisc & other) {
		armorClass += other.armorClass;
		resistMagic += other.resistMagic;
		resistPoison += other.resistPoison;
		criticalHit += other.criticalHit;
		damages += other.damages;
	}
};

struct ARXCHARACTER {
	
	// TODO a lot of these fields are duplicated from the player Entity
	
	Vec3f pos;
	Anglef angle;
	IO_PHYSICS physics;
	
	AnimLayer bookAnimation[MAX_ANIM_LAYERS];
	
	long m_strikeDirection;
	AnimationDuration m_weaponBlocked;
	
	// Jump Sub-data
	PlatformInstant jumpstarttime;
	float jumplastposition;
	JumpPhase jumpphase;
	
	bool climbing;
	
	bool m_paralysed;
	
	// Updated by spells
	bool levitate;
	bool m_telekinesis;
	bool m_improve;
	
	Anglef desiredangle;
	Vec3f size;
	
	bool falling;
	short doingmagic;
	PlayerInterfaceFlags Interface;
	
	PlayerMovement m_currentMovement;
	PlayerMovement m_lastMovement;
	bool onfirmground;
	
	Color3f m_torchColor;
	Entity * torch;
	
	std::array<EntityHandle, 12> equiped;
	// Session history uses IDs: entity handles may be reused after an item is destroyed.
	std::vector<std::string> weaponHistory;
	
	// Modifier Values (Items, curses, etc...)
	PlayerAttribute m_attributeMod;
	PlayerSkill m_skillMod;
	PlayerMisc m_miscMod;
	
	// Full Frame values (including items)
	PlayerAttribute m_attributeFull;
	PlayerSkill m_skillFull;
	PlayerMisc m_miscFull;
	
	float m_bowAimRatio;
	Anglef m_bowAimRotation;
	
	float m_strikeAimRatio;
	PlatformDuration Full_AimTime;
	
	float Full_life;
	
	// true (naked) Player Values
	PlayerAttribute m_attribute;
	PlayerSkill m_skill;
	
	PlatformDuration m_aimTime;
	
	ResourcePool lifePool;
	float m_lifeMaxWithoutMods;
	
	ResourcePool manaPool;
	float m_manaMaxWithoutMods;
	
	// Player Old Values
	PlayerSkill m_skillOld;
	
	unsigned char Attribute_Redistribute;
	unsigned short Skill_Redistribute;
	
	short level;
	
	long xp;
	unsigned char skin;
	
	RuneFlags rune_flags;
	
	std::array<TextureContainer *, 5> heads;
	float poison;
	float hunger;
	PlayerFlags playerflags;
	long gold;
	ARX_INTERFACE_MEMORIZE_SPELL SpellToMemorize;

	float TRAP_DETECT;
	float TRAP_SECRET;
	
	long m_cheatPnuxActive;
	
	GameDuration DeadTime;
	
	audio::SourcedSample magic_ambient;
	audio::SourcedSample magic_draw;
	audio::SourcedSample torch_loop;
	
	ARXCHARACTER()
		: pos(0.f)
		, m_strikeDirection(0)
		, m_weaponBlocked(AnimationDuration::ofRaw(-1)) // FIXME inband signaling
		, jumpstarttime(0)
		, jumplastposition(0.f)
		, jumpphase(NotJumping)
		, climbing(false)
		, m_paralysed(false)
		, levitate(false)
		, m_telekinesis(false)
		, m_improve(false)
		, size(0.f)
		, falling(false)
		, doingmagic(0)
		, onfirmground(false)
		, torch(nullptr)
		, m_bowAimRatio(0.f)
		, m_strikeAimRatio(0.f)
		, Full_AimTime(0)
		, Full_life(0)
		, m_aimTime(0)
		, m_lifeMaxWithoutMods(0.f)
		, m_manaMaxWithoutMods(0.f)
		, Attribute_Redistribute(0)
		, Skill_Redistribute(0)
		, level(0)
		, xp(0)
		, skin(0)
		, poison(0)
		, hunger(0)
		, gold(0)
		, TRAP_DETECT(0)
		, TRAP_SECRET(0)
		, m_cheatPnuxActive(0)
		, DeadTime(0)
	{
		heads.fill(nullptr);
	}
	
	[[nodiscard]] bool hasRune(Rune rune) const noexcept {
		return (rune_flags & RuneFlag(1 << rune)) != 0;
	}
	[[nodiscard]] bool hasAllRunes(const std::array<Rune, 6> & runes) const noexcept;
	
	[[nodiscard]] static float baseRadius() { return 52.f; }
	[[nodiscard]] static float baseHeight() { return -170.f; }
	[[nodiscard]] static float crouchHeight() { return -120.f; }
	[[nodiscard]] static float levitateHeight() { return -220.f; }
	
	[[nodiscard]] static Vec3f baseOffset() { return Vec3f(0.f, baseHeight(), 0.f); }
	
	[[nodiscard]] Vec3f basePosition() const {
		return Vec3f(pos.x, pos.y - baseHeight(), pos.z);
	}
	
	[[nodiscard]] Cylinder baseCylinder() const {
		return Cylinder(basePosition(), baseRadius(), baseHeight());
	}
	
	[[nodiscard]] bool isAiming() const { return m_aimTime > 0; }
	
	[[nodiscard]] float spellLevel() const {
		return glm::clamp((m_skillFull.casting + m_attributeFull.mind) * 0.1f, 1.0f, 10.0f);
	}
	
	/*!
	 * The power of the player's spells (decisions/0021-difficulty-levels.md, "2026-10-21"): +0.5 % for every full
	 * casting point above 50, at most +25 % at 100; the spell level itself stays capped at 10
	 */
	[[nodiscard]] float archeryMasteryChance() const {
		if(!portGameplay()) return 0.f;
		return glm::clamp(m_skillFull.projectile - 50.f, 0.f, 50.f) * 0.005f;
	}

	//! Every player arrow, the second of a double shot too, rolls it on its own (decisions/0021, 26.10): 0 % at full
	//! projectile 50 up to 100 % at 100
	[[nodiscard]] float arrowPierceChance() const {
		if(!portGameplay()) return 0.f;
		return glm::clamp(m_skillFull.projectile - 50.f, 0.f, 50.f) * 0.02f;
	}

	//! Armour piercing of the player's arrows (decisions/0021, 26.10): 0 at full projectile 50 up to 1 at 100. The
	//! target's armour class, which makes hits harmless, falls by this share (none left at 100), its absorption by half
	//! of it (halved at 100)
	[[nodiscard]] float arrowArmorPiercing() const {
		if(!portGameplay()) return 0.f;
		return glm::clamp(m_skillFull.projectile - 50.f, 0.f, 50.f) * 0.02f;
	}

	[[nodiscard]] float arrowRecoveryChance() const {
		if(!portGameplay()) return 0.f;
		return glm::clamp(m_skillFull.projectile - 50.f, 0.f, 50.f) * 0.015f;
	}

	/*!
	 * How fast the bowstring is drawn (decisions/0021-difficulty-levels.md, "26.10.2026"): the draw animations and the
	 * time to full power, x1 at full projectile 50 up to x2 at 100
	 */
	[[nodiscard]] float bowDrawSpeedMultiplier() const {
		if(!portGameplay()) return 1.f;
		return 1.f + glm::clamp(m_skillFull.projectile - 50.f, 0.f, 50.f) * 0.02f;
	}

	[[nodiscard]] float meleeMasteryBonus() const {
		if(!portGameplay()) return 0.f;
		return glm::clamp(m_skillFull.closeCombat - 50.f, 0.f, 50.f) * 0.005f;
	}

	[[nodiscard]] float spellPowerMultiplier() const {
		if(!portGameplay()) return 1.f;
		return 1.f + glm::clamp(m_skillFull.casting - 50.f, 0.f, 50.f) * 0.005f;
	}
	
};

extern float CURRENT_PLAYER_COLOR;

extern ARXCHARACTER player;
extern ANIM_HANDLE * herowaitbook;
extern ANIM_HANDLE * herowait_2h;
extern std::vector<std::string> g_playerQuestLogEntries;
extern std::vector<std::string> g_playerKeyring;

extern bool BLOCK_PLAYER_CONTROLS;
extern bool USE_PLAYERCOLLISIONS;
extern bool WILLRETURNTOCOMBATMODE;
extern PlatformInstant LAST_JUMP_ENDTIME;

void ARX_PLAYER_MakeSpHero();
void ARX_PLAYER_LoadHeroAnimsAndMesh();
void ARX_PLAYER_InitPlayer();
void ARX_PLAYER_BecomesDead();
void ARX_PLAYER_ClickedOnTorch(Entity * io);
void ARX_PLAYER_RectifyPosition();
void ARX_PLAYER_Frame_Update();
void ARX_PLAYER_Manage_Movement();
void ARX_PLAYER_Manage_Death();
void ARX_PLAYER_Quest_Add(std::string_view quest);
void ARX_PLAYER_Quest_Init();
Vec3f ARX_PLAYER_FrontPos();
void ARX_PLAYER_ComputePlayerFullStats();
//! What hunger takes from the attributes on the hard difficulties, as of the last ARX_PLAYER_ComputePlayerFullStats
const PlayerAttribute & ARX_PLAYER_HungerAttributePenalty();
void ARX_PLAYER_MakeFreshHero();
void ARX_PLAYER_QuickGeneration();
void ARX_PLAYER_MakeAverageHero();
void ARX_PLAYER_Modify_XP(long val);
void ARX_PLAYER_FrameCheck(PlatformDuration delta);
void ARX_PLAYER_Poison(float val);
void ARX_PLAYER_Manage_Visual();
void ARX_PLAYER_Remove_Invisibility();
void ARX_Player_Rune_Add(RuneFlag rune);
void ARX_Player_Rune_Remove(RuneFlag rune);
void ARX_PLAYER_AddGold(long value);
void ARX_PLAYER_AddGold(Entity * gold);
void ARX_PLAYER_AddBag();
bool ARX_PLAYER_CanStealItem(Entity * item);

void ARX_KEYRING_Init();
void ARX_KEYRING_Add(std::string_view key);

void ARX_PLAYER_Reset_Fall();
void ARX_PLAYER_KillTorch();
void ARX_PLAYER_PutPlayerInNormalStance();
void ARX_PLAYER_Start_New_Quest();
void ARX_PLAYER_Rune_Add_All();
 
void ARX_PLAYER_Restore_Skin();
float GetPlayerStealth();

void ARX_GAME_Reset();
long GetXPforLevel(short level);

//! Experience within the current level, shared by the character book and HUD.
float ARX_PLAYER_ExperienceProgress();

//! Enforce dual-screen base caps, refunding excess whole points once (also on loading/saving).
void ARX_PLAYER_NormalizeProgression();
//! Spend one point only if both the base and final stat have room below their cap.
bool ARX_PLAYER_IncreaseAttribute(float & value);
bool ARX_PLAYER_IncreaseSkill(float & value);

//! Progression limits (decisions/0021-difficulty-levels.md, "progression"): the last level, and the most the points
//! spent in the book can raise a base attribute or skill. Dual screen also caps the full values including bonuses.
const short PlayerMaxLevel = 20;
const short PlayerMaxLevelOriginal = 10; //!< Without the additions of the port
//! The last level of the current gameplay mode
short ARX_PLAYER_MaxLevel();
const float PlayerMaxBaseAttribute = 20.f;
const float PlayerMaxBaseSkill = 100.f;

/*!
 * Skill effect caps (decisions/0021-difficulty-levels.md, "2026-10-21"): the skills grow to 200 and more with the
 * attribute and equipment shares on desktop; dual screen caps full skills at 200. Effect caps also apply.
 */
const float PlayerMaxDefenseAbsorb = 75.f;    //!< % of a melee or projectile hit absorbed by defense
const float PlayerMaxTradeBonus = 0.5f;       //!< intuition: the buy discount and the sell bonus
const float PlayerMaxCriticalChance = 75.f;   //!< % per hit, melee and bow
const float PlayerMaxDamageSkill = 100.f;     //!< full close combat / projectile counted for damage
const float PlayerMaxLockpickChance = 95.f;   //!< % of the lockpick script (fix_inter/_common/lockpick.asl)
const float PlayerMaxScriptSkill = 100.f;     //!< ^player_skill_* as the scripts see it (they expect 0..100)

//! % of the damage of a hit on the player that defense absorbs
//! Stealth's actual forward crouch speed increase, relative to the unmodified animation.
float ARX_PLAYER_CrouchSpeedBonus();

float ARX_PLAYER_DefenseAbsorb();
//! The intuition price bonus: buying costs (1 - bonus), selling pays (1 + bonus)
float ARX_PLAYER_TradeBonus();
//! Guaranteed sneak damage: x1.5 through stealth 50, rising to x2 at 100.
float ARX_PLAYER_BackstabMultiplier();
//! Alive NPC neither seeing the player nor engaged in combat.
bool ARX_PLAYER_CanBackstab(const Entity & target);
/*!
 * The player moves stealthily: the stealth mode (Shift on the PC), or at all times with the full stealth (base, the
 * attributes' share and the equipment) at its maximum of 100 — then without crouching and at normal speed.
 */
bool ARX_PLAYER_IsSneaking();
bool ARX_PLAYER_IsInFightMode();
void ARX_PLAYER_Invulnerability(long flag);

void ForcePlayerLookAtIO(Entity * io);

void ARX_SPSound();

#endif // ARX_GAME_PLAYER_H
