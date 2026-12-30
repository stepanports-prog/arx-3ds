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

#include "game/Respawn.h"
#include "animation/AnimationRender.h"
#include "game/LootCooking.h"
#include "game/Levels.h"

#include "Configure.h"

#include <algorithm>
#include <array>
#include <memory>
#include <new>
#include <cctype>
#include <cmath>
#include <iterator>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ai/Anchors.h"
#include "ai/Paths.h"
#include "animation/Animation.h"
#include "core/Config.h"
#include "core/Core.h"
#include "core/PortGameplay.h"
#include "core/GameTime.h"
#include "game/Damage.h"
#include "game/Entity.h"
#include "game/EntityManager.h"
#include "game/Equipment.h"
#include "game/RespawnEquipmentRules.h"
#include "game/Inventory.h"
#include "game/Item.h"
#include "game/NPC.h"
#include "game/Player.h"
#include "gui/hud/SecondaryInventory.h"
#include "io/log/Logger.h"
#include "graphics/data/Mesh.h"
#include "graphics/data/MeshManipulation.h"
#include "io/resource/PakReader.h"
#include "math/Random.h"
#include "physics/Collisions.h"
#include "scene/Interactive.h"
#include "scene/LinkedObject.h"
#include "scene/Light.h"
#include "scene/Object.h"
#include "scene/Scene.h"
#include "script/Script.h"
#include "script/ScriptEvent.h"
#include "util/String.h"

#if ARX_HAVE_3DS
#include "platform/ctr/CtrSystem.h"
#endif


/*
 * One record per spawn point of the level (the instance the level placed there), in one global text variable of the
 * scripts like the bestiary (game/Bestiary.cpp): the globals go into every save and come back on load, a new game
 * clears them, no script of the game uses this name. Records are separated by ';', their fields by ',': area, the id
 * of the instance of the level (the key), state (0 waits to come back, 1 came back and lives), the id of the entity
 * now (the corpse while waiting, the new instance once back, "none" if neither), class path, x, y, z, pitch, yaw,
 * roll, the game time in ms when it may come back, the slot (0 the first one at the point, 1 its double next to it, 2
 * and up the extras), elite (0/1), the form it came back as ("-" its own, else RespawnUpgrade::form) and whether its
 * place is a roaming one (0/1). Older records lack the last fields: slot 0, not elite, own form, at the point.
 * The save lowercases text variables on load: ids and paths already are.
 */
static constexpr std::string_view RespawnVariable = "$respawn_3ds";

//! A creature comes back only this far from the player at least
static constexpr float RespawnMinPlayerDistance = 1500.f;
//! At most this many came-back creatures live on one level at a time (also the performance guard of the 3DS)
static constexpr size_t RespawnMaxAlivePerLevel = 40;
//! The double of the first return stands at least this far from the point (the next free place of the search)
static constexpr float RespawnDoubleMinDistance = 80.f;
/*
 * The one that comes back is stronger with the level L of the player and the difficulty (owner 21.10), after its init
 * scripts, on top of which the difficulty works as usual: life (maximum and current), damage and armor
 * x k = 1 + d (0.08 L + 0.02 max(0, L - 10)), d = 0.9 / 1 / 1.1 / 1.2 from Easy to Nightmare (respawnStrength);
 * resistances to magic and poison +2 per level up to 90. Experience for the kill x m(L), a logistic curve through
 * x3 at L5, capped at x25 from L11 (respawnExperienceFactor). Kept in its npcdata, which the save keeps, with what
 * was applied in local variables of the entity (applyScaling): @arx3ds_k, @arx3ds_xpm and the base experience and
 * resistances, so that a later raise (the originals of the level, prescaleOriginals) applies only the difference.
 */
static constexpr float RespawnStrengthPerLevel = 0.08f;
static constexpr float RespawnStrengthPerLevelAbove10 = 0.02f;
static constexpr float RespawnStrengthDifficulty[] = { 0.9f, 1.f, 1.1f, 1.2f };
static constexpr float RespawnExperienceMax = 25.f;
static constexpr float RespawnExperienceRange = 43.5f;
static constexpr float RespawnExperienceMidLevel = 10.45f;
static constexpr float RespawnExperienceSpread = 1.85f;
static constexpr int RespawnResistPerLevel = 2;
static constexpr int RespawnResistMax = 90;
//! Ordinary scaled ratmen: effective base 120 XP instead of 400; unique story actors are not scaled.
static constexpr float RespawnRatmanExperience = 0.3f;
//! Common scaled liches: effective base 400 XP instead of 800, including upgraded respawns.
static constexpr float RespawnLichExperience = 0.5f;
/*
 * How many may live per point (owner 21.10): 2 below level 5, 3 from 5, 4 from 10; Easy one less (at least 1),
 * Nightmare one more. The elite ones stay alone. Beyond the first two the extras are added one per return, not at the
 * deep steps of the adaptive quality of the 3DS (RespawnExtrasMaxQualityStep and above).
 */
static constexpr int RespawnExtrasMaxQualityStep = 6;
/*
 * A return comes back as a stronger relative (owner 21.10, after a ratman at level 1 on Nightmare) only from the
 * minimum level of the form (RespawnUpgradeMinLevels; 1 lower on Hard, 2 lower on Nightmare), with n = L - Lmin + 1:
 * p = clamp(0.03 n + d min(1, n / 3), 0, 0.6), d = -0.1 / 0 / +0.1 / +0.2 from Easy to Nightmare
 * (respawnUpgradeChance): the bonus of the difficulty ramps in over the first three levels, p = 0 below Lmin.
 */
static constexpr float RespawnUpgradePerLevel = 0.03f;
static constexpr float RespawnUpgradeDifficulty[] = { -0.1f, 0.f, 0.1f, 0.2f };
static constexpr float RespawnUpgradeMax = 0.6f;
static constexpr float RespawnUpgradeRampLevels = 3.f;
struct RespawnUpgradeMinLevel {
	std::string_view form;
	int level; //!< On Easy and Normal
};
static constexpr RespawnUpgradeMinLevel RespawnUpgradeMinLevels[] = {
	{ "spider", 3 }, { "goblin_lord", 4 }, { "ratman", 6 }, { "spider_nasty", 7 }, { "undead_mummy", 8 },
};
/*
 * The player's trail (owner 21.10): the floor under the player every RespawnVisitInterval, RespawnVisitSpacing apart,
 * RespawnVisitMax per level (g_respawnVisited, not saved), with the anchors of the level the places of the spread and
 * random spawns (findSpreadPlace): a free place within RespawnRoamSearchRadius of one, not next to a marker.
 */
static constexpr PlatformDuration RespawnVisitInterval = 4s;
static constexpr float RespawnVisitSpacing = 250.f;
static constexpr size_t RespawnVisitMax = 96;
static constexpr float RespawnRoamSearchRadius = 120.f;
static constexpr float RespawnRoamMarkerDistance = 150.f;
/*
 * Where it stands (owner: never in a wall, the floor nor a prop): the place is searched in rings of 40 units out to
 * 300 around the point, on a floor at most 60 above or below it, with no wall on the way back; the cylinder of the
 * kind must hold nothing but the floor or a step lower than 20. No place: again in 30 s.
 */
static constexpr float RespawnSearchStep = 40.f;
static constexpr float RespawnSearchRadius = 300.f;
static constexpr float RespawnFloorTolerance = 60.f;
static constexpr float RespawnStepTolerance = 20.f;
//! Lower than this under its place the frame after: fell through the floor
static constexpr float RespawnFallTolerance = 100.f;
static constexpr GameDuration RespawnRetryDelay = 30s;
//! The entity field of a record whose creature is gone without a corpse ("none" is the double not placed yet)
static constexpr std::string_view RespawnGone = "gone";
//! The cylinder when no creature of the point is left to take it from
static constexpr float RespawnDefaultRadius = 40.f;
static constexpr float RespawnDefaultHeight = -170.f;
//! How often the pending returns are looked at (platform time)
static constexpr PlatformDuration RespawnCheckInterval = 1s;

//! How much of its own an instance script may have (instanceScriptAllows)
enum ScriptLevel {
	ScriptTrivial, //!< RespawnTrivialCommands only
	ScriptAmbush,  //!< and its own ambush, no global variable (elite creatures)
	ScriptAmbient, //!< and TELEPORT, REVIVE of itself, global variables read in conditions (rats, spiders)
	ScriptSimple,  //!< anything but what touches the story (RespawnStoryCommands; goblins, trolls)
};

struct RespawnClass {
	std::string_view name;   //!< Class name (directory of graph/obj3d/interactive/npc)
	float minMinutes;        //!< The return comes uniformly between these game minutes after the death
	float maxMinutes;
	//! Starts friendly in its class script: the one that comes back is made an enemy of the player (owner)
	bool makeHostile;
	//! How much of its own an instance script of the kind may have beyond the trivial (ScriptAmbient for the animals,
	//! ScriptSimple for goblins and trolls); ScriptTrivial: nothing
	ScriptLevel own;
	//! Kill experience of the common kind: the default type of the class script (its first SET_XP_VALUE that the
	//! class-only instances get), data.pak
	long commonXp;
};

/*
 * A creature worth more than RespawnEliteFactor times the common experience of its class (owner: the giant spiders,
 * "spider_nasty", 100 against 20) comes back after RespawnEliteMin-RespawnEliteMax minutes and without a double.
 */
static constexpr float RespawnEliteFactor = 3.f;
static constexpr float RespawnEliteMinMinutes = 20.f;
static constexpr float RespawnEliteMaxMinutes = 40.f;

/*
 * The hostile kinds. Rats, spiders, ratmen and undead start as enemies of the player in their class
 * script ("SET §enemy 1" in data.pak). Goblins, trolls, snake women and liches start friendly (§enemy 0, the towns):
 * the one that comes back after the player killed one is an enemy (owner) — it gets the PLAYER_ENEMY event of its
 * class script, as when the player attacks its group. Not the mice: their class script revives them itself 20 s after
 * their death (ON DIE: TIMERres 1 20 REVIVE -i). Not people, dogs, pigs, chickens, frogs. Rats and spiders come back
 * sooner (owner).
 */
static constexpr RespawnClass RespawnClasses[] = {
	{ "rat_base", 3.f, 6.f, false, ScriptAmbient, 12 },
	{ "spider_base", 3.f, 6.f, false, ScriptAmbient, 20 },
	{ "ratman_base", 10.f, 20.f, false, ScriptTrivial, 400 },
	{ "undead_base", 10.f, 20.f, false, ScriptTrivial, 120 },
	{ "goblin_base", 10.f, 20.f, true, ScriptSimple, 40 },
	{ "troll_base", 10.f, 20.f, true, ScriptSimple, 100 },
	{ "snake_woman_base", 10.f, 20.f, true, ScriptTrivial, 400 },
	{ "undead_liche", 10.f, 20.f, true, ScriptTrivial, 800 },
};

/*
 * Never back, whatever their scripts (owner 21.10): the demon and the big worm next to it are creatures of the story.
 * Golems are excluded for balance (owner 29.10): keep the original encounters only.
 * The mice neither: their class script revives them itself 20 s after their death at their place (ON DIE: TIMERres
 * 1 20 REVIVE -i), which our return would double. The ice dragon and Akbaa in all its forms (owner 21.10) neither.
 */
static constexpr std::string_view RespawnNeverClasses[] = {
	"demon", "worm_big", "mice", "dragon_ice", "akbaa_phase1", "akbaa_phase2", "akbaa_tentacle", "golem",
};

//! Never back, nor scaled, nor in the strong pool: the classes above and any dragon or Akbaa class
static bool isNeverClass(std::string_view className) {
	return std::find(std::begin(RespawnNeverClasses), std::end(RespawnNeverClasses), className)
	       != std::end(RespawnNeverClasses)
	       || className.substr(0, 5) == "akbaa" || className.find("dragon") != std::string_view::npos;
}

/*
 * The commands an instance script of a common creature may have (owner: trivial scripts): its looks, stats, loot,
 * name, animation, movement. Anything else (conditions, QUEST, SENDEVENT, SPEAK, TELEPORT, DESTROY, REVIVE, timers,
 * zones, SET of a global) makes it a creature of its own. INVENTORY only with ADD/ADDMULTI, SET only of a local
 * variable (§ number, £ text).
 */
static constexpr std::string_view RespawnTrivialCommands[] = {
	"accept", "refuse", "playanim", "loadanim", "tweak", "setskin", "object_hide", "use_mesh", "usemesh",
	"set_npc_stat", "setname", "setdurability", "setweapon", "herosay", "behavior", "settarget", "setmovemode",
	"physical", "collision", "set_event", "setevent", "setgroup", "setscale", "set_scale",
};

/*
 * What an elite creature's script may have on top (owner: the giant spiders that wait on the roof or hide and jump at
 * the player are common mobs, not quest ones): its own ambush, i.e. conditions, labels, timers, animations, sounds,
 * events to itself. Still not: QUEST, SPEAK, TELEPORT, REVIVE, FORCEDEATH, DESTROY, events to others, global
 * variables (# number, & float, $ text; the system ones like ^#playerdist are fine). The one that comes back has no ambush: only the
 * class script with the £type and mesh of the point (respawnFromTraits).
 */
static constexpr std::string_view RespawnAmbushCommands[] = {
	"if", "else", "goto", "gosub", "return", "forceanim", "play", "setstatus", "inc", "dec", "unset",
};

/*
 * The stronger relatives (owner 21.10): a rat comes back as a ratman, a spiderling as a spider, a spider as a giant
 * spider, a goblin as a goblin lord, a zombie as a mummy (the type switches of the class scripts in data.pak). The
 * upgraded one is plain: the class script with the type and mesh, no instance script of the point.
 */
struct RespawnUpgrade {
	std::string_view fromClass;
	std::string_view fromType;   //!< £type of the point ("" the class default)
	std::string_view form;       //!< Kept in the record
	std::string_view toClass;    //!< Class path of the upgraded one, "" the same class
	std::string_view toType;     //!< Its £type, "" the class default
	std::string_view toMesh;     //!< Its mesh (USEMESH), "" the class one
	float radius;                //!< Its cylinder (PHYSICAL RADIUS/HEIGHT of the class script), 0 that of the point
	float height;
	//! Strong pool only (RespawnStrongPool): levels after the start level of the difficulty from which it may come
	int poolLevel = -1;
	//! Strong pool only: gets the PLAYER_ENEMY event (friendly by class)
	bool playerEnemy = false;
};

static constexpr RespawnUpgrade RespawnUpgrades[] = {
	{ "rat_base", "", "ratman", "graph/obj3d/interactive/npc/ratman_base/ratman_base", "", "", 30.f, -130.f },
	{ "spider_base", "spider_baby", "spider", "", "", "", 40.f, -50.f },
	{ "spider_base", "", "spider_nasty", "", "spider_nasty", "spider_nasty/spider_nasty.teo", 40.f, -50.f },
	{ "spider_base", "spider_base", "spider_nasty", "", "spider_nasty", "spider_nasty/spider_nasty.teo", 40.f, -50.f },
	{ "goblin_base", "", "goblin_lord", "", "goblin_lord", "goblin_lord/goblin_lord.teo", 0.f, 0.f },
	{ "goblin_base", "goblin_base", "goblin_lord", "", "goblin_lord", "goblin_lord/goblin_lord.teo", 0.f, 0.f },
	{ "undead_base", "", "undead_mummy", "", "undead_mummy", "undead_mummy/undead_mummy.teo", 0.f, 0.f },
	{ "undead_base", "undead_base", "undead_mummy", "", "undead_mummy", "undead_mummy/undead_mummy.teo", 0.f, 0.f },
};

/*
 * The strong pool (owner 21.10): from the start level RespawnStrongStart of the difficulty (Easy 13, Normal 12, Hard 11,
 * Nightmare 10), a return of a point (not elite, not peaceful) and a random spawn of a sparse level is with
 * q = RespawnStrongChance x (L - start + 1) (up to RespawnStrongMax) one of these, those allowed at this level
 * (start + poolLevel) alike; else the relative upgrade may come (respawnUpgradeChance):
 * casters of the class scripts (ratmen, snake women, liches: SPELLCAST), Ylsides (human_base with the type
 * human_ylside: hostile, armed and skinned by the class script). The huge summoned rat is excluded (owner 25.10).
 * Plain hostile from their class scripts, no instance script; never the demon, dragons, Akbaa, the worm, the y_mx
 * of the summons (a copy of the woman script) nor named ones.
 */
static constexpr RespawnUpgrade RespawnStrongPool[] = {
	{ "", "", "ratman_mage", "graph/obj3d/interactive/npc/ratman_base/ratman_base", "", "", 30.f, -130.f, 0, false },
	{ "", "", "snake_mage", "graph/obj3d/interactive/npc/snake_woman_base/snake_woman_base", "", "", 30.f, -180.f, 2,
	  true },
	{ "", "", "liche", "graph/obj3d/interactive/npc/undead_liche/undead_liche", "", "", 30.f, -200.f, 3, true },
	{ "", "", "ylside", "graph/obj3d/interactive/npc/human_base/human_base", "human_ylside", "", 30.f, -170.f, 4,
	  false },
};
static constexpr int RespawnStrongStart[] = { 13, 12, 11, 10 };
static constexpr float RespawnStrongChance = 0.04f;
static constexpr float RespawnStrongMax = 0.35f;

/*
 * Sparse levels (owner 21.10): a level with fewer than RespawnSparseThreshold points of hostile common creatures gets
 * up to RespawnSparseExtra[difficulty] x (1 - points / threshold) random spawns of its own kinds (or of the strong
 * pool), each time at a fresh place of the player's trail or of the level's anchors (findSpreadPlace), none in
 * peaceful places. The first one comes RespawnSparseFirstMinutes after the level asks for it.
 */
static constexpr int RespawnSparseThreshold = 16;
static constexpr int RespawnSparseExtra[] = { 1, 3, 5, 8 };
static constexpr float RespawnSparseFirstMinMinutes = 1.f;
static constexpr float RespawnSparseFirstMaxMinutes = 3.f;
//! The key of the records of random spawns (no point of their own)
static constexpr std::string_view RespawnRandomKey = "*random";

/*
 * Spread (owner 21.10): the second and later creatures of a point come at a random place RespawnSpreadMin to
 * RespawnSpreadMax from the point, of the trail or the anchors, chosen anew every time (not kept); none: next to the
 * point as before.
 */
static constexpr float RespawnSpreadMin = 400.f;
static constexpr float RespawnSpreadMax = 1500.f;
//! Places looked at for one spread or random spawn
static constexpr int RespawnSpreadTries = 8;

/*
 * Peaceful places (owner 21.10): no extras beyond the first two of a point, no spread there, no random spawns, no
 * upgrades: the whole human town (level11), and on any level the rooms of the dissidents (level3: the rooms of the
 * props named *dissident* and of the humans whose instance script names the dissidents, not the Ylsides).
 */
static constexpr long RespawnPeacefulLevel = 11;
//! The human castle: no added creatures, including doubles or already queued random spawns.
static constexpr long RespawnCastleLevel = 0;
//! Both the goblin town and troll settlement are on area 2. Only single, death-triggered returns.
static bool noExtraSpawnArea(long area) {
	return area == RespawnCastleLevel || area == 2;
}

//! The record field of a return as the point's own kind
static constexpr std::string_view RespawnNoForm = "-";

struct RespawnRecord {
	long area = 0;
	std::string key;      //!< Id of the instance the level placed at this point
	bool alive = false;   //!< Came back and lives (else waits, with its corpse)
	std::string entity;   //!< Id of the corpse while waiting, of the new instance once back
	std::string classPath;
	Vec3f pos = Vec3f(0.f);
	Anglef angle;
	s64 dueMs = 0;        //!< Game time (g_gameTime, ms) from which it may come back
	int slot = 0;         //!< 0 the first one at the point, 1 its double next to it, 2 and up the extras
	bool elite = false;   //!< Worth much more than its class (RespawnEliteFactor): slower, no double
	std::string form = std::string(RespawnNoForm); //!< The upgrade it came back as (RespawnUpgrade::form), "-" none
	bool roam = false;    //!< Its place is one the player walked by, not next to the point
	bool drop = false;    //!< Not kept (the double found no place)
	int searchRing = 0;   //!< Not saved: the first ring of places to try (after one got stuck)
	PlatformInstant verifyAfter = 0; //!< Not saved: came back in this frame, looked at in the next one
	Vec3f spawnedAt = Vec3f(0.f);    //!< Not saved: where it was put, for that look
};

static std::vector<RespawnRecord> g_respawns;
//! The last thing a check did or what stopped it, for the trace line (respawnTrace)
static std::string g_respawnNote = "none";
//! Some record came back in this frame: verifyReturns in the next one
static bool g_verifyPending = false;
static bool g_respawnOnEntry = false;
static Vec3f g_respawnEntryPosition(0.f);

void respawnOnLevelEntered() {
	g_respawnOnEntry = true;
	g_respawnEntryPosition = player.pos;
}
//! The variable text g_respawns was read from or written to: another text (a load, a new game) is read again
static std::string g_respawnText;
//! The variable was read anew (a load, a new game): the level is studied again (studyArea)
static bool g_respawnReread = false;

//! The floors the player walked on per area (RespawnVisit...), for the roaming places; not saved, filled anew
struct RespawnVisitedArea {
	std::vector<Vec3f> places;
	size_t next = 0; //!< The oldest one, replaced once RespawnVisitMax are there
};
static std::vector<std::pair<long, RespawnVisitedArea>> g_respawnVisited;

static int respawnDifficulty() {
	return std::clamp(int(config.game.difficulty), int(DifficultyEasy), int(DifficultyNightmare));
}

static int respawnPlayerLevel() {
	return std::max(0, int(player.level));
}

//! k of life, damage and armor: 1 + d (0.08 L + 0.02 max(0, L - 10))
static float respawnStrength(int level, int difficulty) {
	const float levels = RespawnStrengthPerLevel * float(level)
	                     + RespawnStrengthPerLevelAbove10 * float(std::max(0, level - 10));
	return 1.f + RespawnStrengthDifficulty[difficulty] * levels;
}

static float respawnLogistic(float x) {
	return 1.f / (1.f + std::exp(-x));
}

/*!
 * m(L) of the kill experience: 1 + 43.5 (s((L - 10.45) / 1.85) - s(-10.45 / 1.85)), s the logistic function; 1 at L0,
 * 3.0 at L5, capped at 25.0 from L11.
 */
static float respawnExperienceFactor(int level) {
	const float atZero = respawnLogistic(-RespawnExperienceMidLevel / RespawnExperienceSpread);
	const float atLevel = respawnLogistic((float(level) - RespawnExperienceMidLevel) / RespawnExperienceSpread);
	return std::min(RespawnExperienceMax, 1.f + RespawnExperienceRange * (atLevel - atZero));
}

//! How many may live per point: 2 below L5, 3 below L10, then 4; Easy one less (at least 1), Nightmare one more
static int respawnPointLimit(int level, int difficulty) {
	int limit = level < 5 ? 2 : (level < 10 ? 3 : 4);
	if(difficulty == DifficultyEasy) {
		limit--;
	} else if(difficulty == DifficultyNightmare) {
		limit++;
	}
	return std::max(1, limit);
}

//! p of an upgrade: clamp(0.03 (L - 3) + d, 0, 0.6)
//! The minimum player level of an upgraded form: 1 lower per difficulty step above Normal
static int upgradeMinLevel(std::string_view form, int difficulty) {
	int minimum = 1000;
	for(const RespawnUpgradeMinLevel & entry : RespawnUpgradeMinLevels) {
		if(entry.form == form) {
			minimum = entry.level;
		}
	}
	return minimum - std::max(0, difficulty - int(DifficultyNormal));
}

static float respawnUpgradeChance(int level, int difficulty, int minimum) {
	if(level < minimum) {
		return 0.f;
	}
	const float levels = float(level - minimum + 1);
	const float chance = RespawnUpgradePerLevel * levels
	                     + RespawnUpgradeDifficulty[difficulty] * std::min(1.f, levels / RespawnUpgradeRampLevels);
	return std::clamp(chance, 0.f, RespawnUpgradeMax);
}

//! No extras beyond the first two per point at the deep steps of the adaptive quality of the 3DS
static bool respawnExtrasAllowed() {
	#if ARX_HAVE_3DS
	return ctrAdaptiveQualityStep() < unsigned(RespawnExtrasMaxQualityStep);
	#else
	return true;
	#endif
}

static std::string_view respawnClassName(const RespawnRecord & record) {
	const std::string_view path = record.classPath;
	const size_t slash = path.rfind('/');
	return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

//! Elite timers: an elite point, or a giant spider it came back as
static bool respawnRecordElite(const RespawnRecord & record) {
	return record.elite || record.form == "spider_nasty";
}

static bool respawnEnabled() {
	return portGameplay() && config.game.respawn;
}

static std::vector<std::string_view> splitRespawnText(std::string_view text, char separator) {
	std::vector<std::string_view> parts;
	size_t start = 0;
	while(start <= text.size()) {
		size_t end = text.find(separator, start);
		if(end == std::string_view::npos) {
			end = text.size();
		}
		parts.push_back(text.substr(start, end - start));
		start = end + 1;
	}
	return parts;
}

static long long parseRespawnInteger(std::string_view value) {
	return std::strtoll(std::string(value).c_str(), nullptr, 10);
}

static float parseRespawnFloat(std::string_view value) {
	return std::strtof(std::string(value).c_str(), nullptr);
}

static std::string formatRespawnFloat(float value) {
	char buffer[32];
	std::snprintf(buffer, sizeof(buffer), "%.2f", double(value));
	return buffer;
}

static void syncRespawns() {

	std::string_view text = GETVarValueText(svar, RespawnVariable);
	if(text == g_respawnText) {
		return;
	}

	g_respawnText = text;
	g_respawns.clear();
	g_verifyPending = false;
	g_respawnReread = true;
	if(text.empty()) {
		g_respawnVisited.clear(); // a new game (or a save from before the feature)
		return;
	}

	for(std::string_view line : splitRespawnText(text, ';')) {
		std::vector<std::string_view> fields = splitRespawnText(line, ',');
		if(fields.size() < 12 || fields[1].empty() || fields[3].empty() || fields[4].empty()) {
			if(!line.empty()) {
				LogWarning << "Respawn: ignoring the malformed record \"" << line << '"';
			}
			continue;
		}
		RespawnRecord & record = g_respawns.emplace_back();
		record.area = long(parseRespawnInteger(fields[0]));
		record.key = fields[1];
		record.alive = parseRespawnInteger(fields[2]) != 0;
		record.entity = fields[3];
		record.classPath = fields[4];
		record.pos = Vec3f(parseRespawnFloat(fields[5]), parseRespawnFloat(fields[6]), parseRespawnFloat(fields[7]));
		record.angle = Anglef(parseRespawnFloat(fields[8]), parseRespawnFloat(fields[9]), parseRespawnFloat(fields[10]));
		record.dueMs = parseRespawnInteger(fields[11]);
		record.slot = fields.size() > 12 ? int(std::clamp(parseRespawnInteger(fields[12]), 0ll, 9ll)) : 0;
		// Field 14, elite, came later: missing means not; fields 15 (form) and 16 (roaming place) later still
		record.elite = fields.size() > 13 && parseRespawnInteger(fields[13]) != 0;
		if(fields.size() > 14 && !fields[14].empty()) {
			record.form = fields[14];
		}
		record.roam = fields.size() > 15 && parseRespawnInteger(fields[15]) != 0;
	}

}

static void storeRespawns() {

	std::string text;
	for(const RespawnRecord & record : g_respawns) {
		if(!text.empty()) {
			text += ';';
		}
		text += std::to_string(record.area);
		text += ',';
		text += record.key;
		text += record.alive ? ",1," : ",0,";
		text += record.entity;
		text += ',';
		text += record.classPath;
		for(float value : { record.pos.x, record.pos.y, record.pos.z,
		                    record.angle.getPitch(), record.angle.getYaw(), record.angle.getRoll() }) {
			text += ',';
			text += formatRespawnFloat(value);
		}
		text += ',';
		text += std::to_string(record.dueMs);
		text += ',';
		text += std::to_string(record.slot);
		text += record.elite ? ",1," : ",0,";
		text += record.form;
		text += record.roam ? ",1" : ",0";
	}

	g_respawnText = text;
	SETVarValueText(svar, RespawnVariable, std::move(text));

}

static const RespawnClass * respawnClass(std::string_view className) {
	for(const RespawnClass & entry : RespawnClasses) {
		if(entry.name == className) {
			return &entry;
		}
	}
	return nullptr;
}

/*!
 * Whether the script gives entries of the quest book (any QUEST command, tutorial hints too), on the lowercase text of
 * loadScript: wider than hasQuestScript of the minimap (game/Bestiary.cpp), so that such NPCs do not respawn.
 */
static bool scriptHasQuestCommand(const EERIE_SCRIPT & script) {
	const std::string & text = script.data;
	for(size_t pos = text.find("quest"); pos != std::string::npos; pos = text.find("quest", pos + 5)) {
		const bool startsWord = pos == 0 || std::isspace(static_cast<unsigned char>(text[pos - 1])) || text[pos - 1] == '{';
		const bool endsWord = pos + 5 < text.size() && std::isspace(static_cast<unsigned char>(text[pos + 5]));
		if(startsWord && endsWord) {
			return true;
		}
	}
	return false;
}

static bool isRespawnSpace(char c) {
	return c == '\0' || std::isspace(static_cast<unsigned char>(c));
}


/*
 * What makes the script of a goblin or a troll one of the story (owner 21.10: «simple» logic — patrols, guard posts,
 * barks, timers, zones, alerting its group — comes back plainly, the rest does not): quests, reviving, the player's
 * inventory, gold and experience, trade, the player's controls, camera and cinematics, level changes, its own name
 * (a named story NPC). With the flag checks of instanceScriptAllows: TELEPORT of the player (-p, -l, -a), DESTROY of
 * another entity, SENDEVENT to another one than itself or its group, and any global variable.
 */
static constexpr std::string_view RespawnStoryCommands[] = {
	"quest", "addxp", "addgold", "setname", "setshop", "shopcategory", "shopmultiply", "settrade",
	"playerinterface", "setplayercontrols", "set_player_controls", "playerlookat", "cinemascope", "worldfade",
	"camerafocal", "cameracontrol", "cameraactivate", "camerasmoothing", "cameratranslatetarget", "endgame",
	"changelevel", "playermanadrain", "setplayertweak", "playerstacksize", "setinteractivity", "cinematic",
	"setcinematic", "playercontrols", "pickup", "giveto", "steal", "setplayercollision", "setstealth", "precast",
};

/*!
 * Whether the instance script only has commands of RespawnTrivialCommands (none: an empty .asl of the level counts as
 * no script). Line by line, without "//" comments: "ON <event>" and braces are skipped, every command of the line
 * counts (the first word, and any later word the script engine knows as a command), labels (">>") make it not.
 * With ambush, the commands of RespawnAmbushCommands, TIMER..., SENDEVENT to SELF and labels may be there too, and
 * no global variable may. Ambient: the same, with TELEPORT and REVIVE (the game moving or reviving this one itself),
 * and global variables may be read (IF #need_zohark == 1) but not set (SET, INC, DEC only of its own variables).
 */
//! An id of a creature ("goblin_base_0050"): the events a goblin sends to its fellows are alerts and chatter
static bool isCreatureId(std::string_view id) {
	for(std::string_view prefix : { "goblin_base_", "troll_base_", "human_base_", "ratman_base_", "undead_base_",
	                                "snake_woman_base_", "spider_base_", "rat_base_" }) {
		if(id.substr(0, prefix.size()) == prefix) {
			return true;
		}
	}
	return false;
}

//! A command that changes a global variable (# number, & float, $ text): the story's state
static bool isGlobalWrite(std::string_view command, std::string_view variable) {
	const bool changes = command == "set" || command == "inc" || command == "dec" || command == "add"
	                     || command == "sub" || command == "mul" || command == "div" || command == "unset";
	return changes && !variable.empty() && (variable[0] == '#' || variable[0] == '&' || variable[0] == '$');
}

//! What the last instanceScriptAllows that said no stopped at, for the log
static std::string g_scriptRejection;

static bool instanceScriptAllows(std::string_view text, ScriptLevel level) {
	
	const bool ambush = level != ScriptTrivial;
	
	size_t lineStart = 0;
	while(lineStart < text.size()) {
		size_t lineEnd = text.find('\n', lineStart);
		if(lineEnd == std::string::npos) {
			lineEnd = text.size();
		}
		std::string_view line(text.data() + lineStart, lineEnd - lineStart);
		lineStart = lineEnd + 1;
		if(size_t comment = line.find("//"); comment != std::string_view::npos) {
			line = line.substr(0, comment);
		}
		
		std::vector<std::string_view> words;
		size_t pos = 0;
		while(pos < line.size()) {
			if(isRespawnSpace(line[pos])) {
				pos++;
				continue;
			}
			if(line[pos] == '{' || line[pos] == '}') {
				words.push_back(line.substr(pos, 1));
				pos++;
				continue;
			}
			size_t end = pos;
			while(end < line.size() && !isRespawnSpace(line[end]) && line[end] != '{' && line[end] != '}') {
				end++;
			}
			words.push_back(line.substr(pos, end - pos));
			pos = end;
		}
		
		// The first word after the start of the line, an event or a brace is a command; later words are arguments
		// unless they name a command of the script engine (several commands on one line)
		bool expectCommand = true;
		for(size_t i = 0; i < words.size(); i++) {
			std::string_view word = words[i];
			if(word == "on") {
				i++;
				expectCommand = true;
				continue;
			}
			if(word == "{" || word == "}") {
				expectCommand = true;
				continue;
			}
			if(level == ScriptAmbush) {
				// No global variable anywhere: # and $ only right after the ^ of a system variable
				for(size_t c = 0; c < word.size(); c++) {
					if((word[c] == '#' || word[c] == '$' || word[c] == '&') && (c == 0 || word[c - 1] != '^')) {
						g_scriptRejection = "global " + std::string(word);
						return false;
					}
				}
			}
			if(word.substr(0, 2) == ">>") {
				if(ambush) {
					expectCommand = true;
					continue;
				}
				g_scriptRejection = "label " + std::string(word);
				return false; // a label: control flow of its own
			}
			const bool isCommand = expectCommand || ScriptEvent::isCommand(word);
			expectCommand = false;
			if(!isCommand) {
				continue;
			}
			std::string_view argument = i + 1 < words.size() ? words[i + 1] : std::string_view();
			const std::string_view target = i + 2 < words.size() ? words[i + 2] : std::string_view();
			// TELEPORT of the player, to another level, with the player's angle: never
			if(word == "teleport" && argument.substr(0, 1) == "-"
			   && argument.find_first_of("pla") != std::string_view::npos) {
				g_scriptRejection = "teleport " + std::string(argument);
				return false;
			}
			if(level == ScriptSimple) {
				bool story = std::find(std::begin(RespawnStoryCommands), std::end(RespawnStoryCommands), word)
				             != std::end(RespawnStoryCommands);
				if(word == "inventory") {
					story = argument.substr(0, 6) == "player";
				} else if(word == "destroy") {
					story = argument != "self" && argument != "me";
				} else if(word == "sendevent") {
					// To itself, its group or the creatures around (alerts, attacks, chatter), not to doors, levers,
					// cameras or cinematics
					story = argument == "cinematic"
					        || (argument.substr(0, 1) != "-" && target != "self" && target != "me"
					            && !isCreatureId(target));
				} else if(word == "quest") {
					story = argument.find("tutorial") == std::string_view::npos;
				} else if(isGlobalWrite(word, argument)) {
					story = true;
				}
				if(story) {
					g_scriptRejection = std::string(word) + " " + std::string(argument);
					return false;
				}
				if(word == "inventory" || word == "set" || word == "setstatus" || word == "setmovemode"
				   || word == "settarget" || word == "behavior") {
					while(i + 1 < words.size() && words[i + 1].substr(0, 1) == "-") {
						i++;
					}
					i++;
				}
				continue;
			}
			bool allowed = false;
			if(word == "inventory") {
				allowed = argument == "add" || argument == "addmulti";
			} else if(word == "set") {
				allowed = !argument.empty() && (argument[0] == '\xA7' || argument[0] == '\xA3');
			} else {
				allowed = std::find(std::begin(RespawnTrivialCommands), std::end(RespawnTrivialCommands), word)
				          != std::end(RespawnTrivialCommands);
				if(!allowed && ambush) {
					allowed = std::find(std::begin(RespawnAmbushCommands), std::end(RespawnAmbushCommands), word)
					          != std::end(RespawnAmbushCommands)
					          || word.substr(0, 5) == "timer"
					          || (word == "sendevent" && !argument.empty() && argument[0] != '-' && target == "self");
				}
				if(!allowed && level == ScriptAmbient) {
					allowed = word == "teleport" || word == "revive";
				}
				// Counters only of its own variables: a global one may be a quest's
				if(allowed && (word == "inc" || word == "dec" || word == "unset")) {
					allowed = !argument.empty() && (argument[0] == '\xA7' || argument[0] == '\xA3' || argument[0] == '@');
				}
			}
			if(!allowed) {
				g_scriptRejection = std::string(word);
				return false;
			}
			// The arguments that are names of the engine's commands too ("setstatus move") are no commands
			if(word == "inventory" || word == "set" || word == "setstatus" || word == "setmovemode" || word == "settarget"
			   || word == "behavior") {
				while(i + 1 < words.size() && words[i + 1].substr(0, 1) == "-") {
					i++;
				}
				i++;
			}
		}
	}
	
	return true;
}

//! A common creature placed by the level: what may come back after its death
static bool isTrivialInstanceScript(const Entity & npc) {
	return !npc.over_script.valid || instanceScriptAllows(npc.over_script.data, ScriptTrivial);
}

//! Worth more than RespawnEliteFactor times the common experience of its class
static bool isEliteCreature(const Entity & npc) {
	const RespawnClass * kind = respawnClass(npc.className());
	if(!kind || !npc._npcdata) {
		return false;
	}
	// An original raised to the level of the player (prescaleOriginals): its experience before that
	const bool scaled = GETVarValueFloat(npc.m_variables, "@arx3ds_k") > 0.f;
	const long xp = scaled ? GETVarValueLong(npc.m_variables, "\xA7" "arx3ds_xp0") : npc._npcdata->xpvalue;
	return float(xp) > RespawnEliteFactor * float(kind->commonXp);
}

/*!
 * Another entity of the level whose script names this NPC in a condition (IF ... goblin_base_0012 ..., ^dist_, its
 * state): its death or existence matters to the story. Events sent to it (alerts, chatter) do not count: after its
 * death they reach nothing, as in the game. Nor do fellow goblins and trolls of simple logic (chatter partners).
 */
static const Entity * storyCheckerOf(const Entity & npc) {
	
	const std::string & id = npc.idString();
	for(const Entity & other : entities) {
		if(&other == &npc) {
			continue;
		}
		// A fellow goblin or troll of simple logic that talks or waits for it: as when the player kills it in the game
		if((other.ioflags & IO_NPC) && respawnClass(other.className())
		   && respawnClass(other.className())->own == ScriptSimple
		   && (!other.over_script.valid || instanceScriptAllows(other.over_script.data, ScriptSimple))) {
			continue;
		}
		for(const EERIE_SCRIPT * script : { &other.script, &other.over_script }) {
			const std::string & text = script->data;
			for(size_t at = text.find(id); at != std::string::npos; at = text.find(id, at + id.size())) {
				const size_t lineStart = text.rfind('\n', at);
				const size_t start = (lineStart == std::string::npos) ? 0 : lineStart + 1;
				std::string_view line(text.data() + start, at - start);
				const size_t code = line.find_first_not_of(" \t");
				if(code != std::string_view::npos && line.substr(code, 2) == "if") {
					return &other;
				}
			}
		}
	}
	
	return nullptr;
}

/*!
 * Why this NPC is no common creature placed by the level (what may come back after its death), nullptr if it is one.
 * The reasons go to the log at every NPC death (respawnOnDeath), so that a creature that does not come back says why.
 */
//! Who names which creature in a condition on the current level (storyCheckerOf for all at once, studyArea)
struct RespawnStoryIndex {
	std::vector<std::pair<std::string, std::string>> checked; //!< The id named, the id of who names it
};

static const char * commonCreatureRejection(const Entity & npc, const RespawnStoryIndex * index = nullptr,
                                            bool scalingOnly = false) {

	if(!(npc.ioflags & IO_NPC) || !npc._npcdata || npc == *entities.player() || npc.instance() <= 0) {
		return "no NPC of the level";
	}

	if(npc.ioflags & (IO_SHOP | IO_INVULNERABILITY | IO_NOSAVE | IO_CAMERA | IO_MARKER)) {
		return "shop, invulnerable or not saved";
	}

	// Spawned by a script (SPAWN NPC, summons): no place of its own in the level
	if(npc.scriptload || npc._npcdata->summoner == EntityHandle_Player) {
		return "spawned by a script or summoned";
	}

	if(isNeverClass(npc.className())) {
		return "never (owner)";
	}
	const RespawnClass * kind = respawnClass(npc.className());
	if(!kind) {
		return "class not in the list";
	}
	// An elite one may have its own ambush (owner: the giant spiders), an animal the game's own moving and reviving of
	// it; the others only a trivial script
	g_scriptRejection.clear();
	// Scaling keeps the original entity and all its scripts. A zombie's awakening or patrol is safe here,
	// but must still exclude it from respawning as a fresh class-only instance.
	const std::string_view type = GETVarValueText(npc.m_variables, "\xA3" "type");
	const bool scaleUndead = scalingOnly && npc.className() == "undead_base"
	                         && (type == "undead_base" || type == "undead_mummy");
	if(!scaleUndead && !isTrivialInstanceScript(npc)
	   && !(isEliteCreature(npc) && instanceScriptAllows(npc.over_script.data, ScriptAmbush))
	   && !(kind->own != ScriptTrivial && instanceScriptAllows(npc.over_script.data, kind->own))) {
		static std::string reason;
		reason = "instance script of its own (" + g_scriptRejection + ")";
		return reason.c_str();
	}

	// A goblin or troll may have tutorial QUEST lines of its own (checked in its script): the one that comes back has none
	if(scriptHasQuestCommand(npc.script) || (scriptHasQuestCommand(npc.over_script) && kind->own != ScriptSimple)) {
		return "QUEST command";
	}
	
	// The story may check this very one: a script of another entity on the level names it in a condition
	if(kind->own == ScriptSimple) {
		std::string checker;
		if(index) {
			for(const auto & [id, by] : index->checked) {
				if(by != npc.idString() && id == npc.idString()) {
					checker = by;
					break;
				}
			}
		} else if(const Entity * by = storyCheckerOf(npc)) {
			checker = by->idString();
		}
		if(!checker.empty()) {
			static std::string reason;
			reason = "checked by " + checker;
			return reason.c_str();
		}
	}

	return nullptr;
}

/*
 * The local variables of an NPC that keep what its scaling applied (saved with the entity): k and the experience
 * factor applied, and its stats before any (experience, resistances), for a later raise to apply the difference only.
 */
static constexpr std::string_view RespawnVarStrength = "@arx3ds_k";
static constexpr std::string_view RespawnVarExperience = "@arx3ds_xpm";
static constexpr std::string_view RespawnVarBaseXp = "\xA7" "arx3ds_xp0";
static constexpr std::string_view RespawnVarBaseResistMagic = "\xA7" "arx3ds_rm0";
static constexpr std::string_view RespawnVarBaseResistPoison = "\xA7" "arx3ds_rp0";

static long scaledExperience(const Entity & npc, long base, float factor) {
	const float species = npc.className() == "ratman_base" ? RespawnRatmanExperience
	                    : npc.className() == "undead_liche" ? RespawnLichExperience : 1.f;
	return std::lround(float(base) * factor * species);
}

// Restores reduced saved rewards from the base XP, without changing combat stats or multiplying twice.
static void refreshScaledExperience(Entity & npc) {
	if(npc._npcdata->summoner == EntityHandle_Player
	   || GETVarValueFloat(npc.m_variables, RespawnVarStrength) <= 0.f) {
		return;
	}
	const long base = GETVarValueLong(npc.m_variables, RespawnVarBaseXp);
	const float saved = GETVarValueFloat(npc.m_variables, RespawnVarExperience);
	if(base >= 0 && saved > 0.f) {
		const float factor = std::min(RespawnExperienceMax,
		                              std::max(saved, respawnExperienceFactor(respawnPlayerLevel())));
		npc._npcdata->xpvalue = scaledExperience(npc, base, factor);
		if(factor != saved) SETVarValueFloat(npc.m_variables, RespawnVarExperience, factor);
	}
}

long respawnStakeExperience(const Entity & npc, long base) {
	if(!portGameplay() || !(npc.ioflags & IO_NPC) || npc.className() != "undead_base"
	   || GETVarValueText(npc.m_variables, "\xA3" "type") != "undead_base"
	   || GETVarValueLong(npc.m_variables, "\xA7" "dead") != 2 || base <= 0) {
		return base;
	}
	if(npc._npcdata->summoner == EntityHandle_Player) {
		return 0;
	}
	// Zombie XP is awarded by ADDXP on staking, not by its zero SET_XP_VALUE.
	const float saved = GETVarValueFloat(npc.m_variables, RespawnVarExperience);
	const float factor = std::max(1.f, std::min(saved, RespawnExperienceMax));
	return difficultyKillExperience(scaledExperience(npc, base, factor));
}

static unsigned char raisedResist(long base, int level) {
	const int resist = RespawnResistPerLevel * level;
	return static_cast<unsigned char>(std::max(int(base), std::min(int(base) + resist, RespawnResistMax)));
}

/*!
 * Raises the NPC to k (life, damage, armor), the experience factor xpm and the resistances of the level: by the ratio
 * to what it has (@arx3ds_k, 1 if never scaled), from its base experience and resistances (kept on the first scaling),
 * combat strength never lower than now, experience capped at RespawnExperienceMax. False if it already has k or more.
 */
static bool applyScaling(Entity & io, float strength, float experience, int level) {
	
	IO_NPCDATA & data = *io._npcdata;
	const float had = GETVarValueFloat(io.m_variables, RespawnVarStrength);
	const float hadStrength = had > 0.f ? had : 1.f;
	if(had > 0.f && strength <= hadStrength + 0.001f) {
		return false;
	}
	if(had <= 0.f) {
		SETVarValueLong(io.m_variables, RespawnVarBaseXp, data.xpvalue);
		SETVarValueLong(io.m_variables, RespawnVarBaseResistMagic, data.resist_magic);
		SETVarValueLong(io.m_variables, RespawnVarBaseResistPoison, data.resist_poison);
	}
	const float ratio = strength / hadStrength;
	data.lifePool.max *= ratio;
	data.lifePool.current = std::min(data.lifePool.current * ratio, data.lifePool.max);
	data.damages *= ratio;
	data.armor_class *= ratio;
	const float hadExperience = GETVarValueFloat(io.m_variables, RespawnVarExperience);
	const float xpFactor = std::min(RespawnExperienceMax, std::max(experience, hadExperience));
	data.xpvalue = scaledExperience(io, GETVarValueLong(io.m_variables, RespawnVarBaseXp), xpFactor);
	data.resist_magic = std::max(data.resist_magic,
	                             raisedResist(GETVarValueLong(io.m_variables, RespawnVarBaseResistMagic), level));
	data.resist_poison = std::max(data.resist_poison,
	                              raisedResist(GETVarValueLong(io.m_variables, RespawnVarBaseResistPoison), level));
	SETVarValueFloat(io.m_variables, RespawnVarStrength, strength);
	SETVarValueFloat(io.m_variables, RespawnVarExperience, xpFactor);
	return true;
}

//! Stronger with the level of the player and the difficulty (respawnStrength, respawnExperienceFactor), after the init
//! scripts set the class stats; at full life
static void strengthen(Entity & io) {
	const int level = respawnPlayerLevel();
	applyScaling(io, respawnStrength(level, respawnDifficulty()), respawnExperienceFactor(level), level);
	io._npcdata->lifePool.current = io._npcdata->lifePool.max;
}

float respawnStrengthOf(const Entity & npc) {
	return GETVarValueFloat(npc.m_variables, RespawnVarStrength);
}

//! What the current level is like for the respawn (studyArea, at every entry into a level)
struct RespawnAreaInfo {
	long area = -1;
	std::vector<RoomHandle> peacefulRooms;          //!< Rooms of the dissidents
	int points = 0;                                  //!< Points of hostile common creatures (originals and records)
	std::vector<std::pair<std::string, int>> kinds;  //!< Their class paths with how many points
	RespawnStoryIndex story;
	std::vector<std::string> notScaled;              //!< Originals that prescaleOriginals turned down
};
static RespawnAreaInfo g_respawnArea;

void resetRespawnCaches() {
	g_respawns.clear();
	g_respawnNote = "none";
	g_verifyPending = false;
	g_respawnOnEntry = false;
	g_respawnText.clear();
	g_respawnReread = false;
	g_respawnVisited.clear();
	g_respawnArea = RespawnAreaInfo();
}

//! The human town, or a room of the dissidents (RespawnPeacefulLevel): no extra hostile spawns there
static bool isPeacefulPlace(long area, const Vec3f & pos) {
	if(area == RespawnPeacefulLevel || noExtraSpawnArea(area)) {
		return true;
	}
	if(g_respawnArea.area != area || g_respawnArea.peacefulRooms.empty()) {
		return false;
	}
	const RoomHandle room = ARX_PORTALS_GetRoomNumForPosition(pos);
	return room && std::find(g_respawnArea.peacefulRooms.begin(), g_respawnArea.peacefulRooms.end(), room)
	               != g_respawnArea.peacefulRooms.end();
}

static constexpr std::string_view RespawnCreaturePrefixes[] = {
	"goblin_base_", "troll_base_", "human_base_", "ratman_base_", "undead_base_", "snake_woman_base_", "spider_base_",
	"rat_base_",
};

/*!
 * storyCheckerOf for the whole level in one pass: the creature ids named in conditions (lines that start with IF) of
 * the scripts of the level, with who names them; a class script is read once, fellow goblins and trolls of simple
 * logic are not checkers (as in storyCheckerOf).
 */
static void indexStory(RespawnStoryIndex & index) {
	
	std::vector<std::string> classesRead;
	for(const Entity & other : entities) {
		if((other.ioflags & IO_NPC) && respawnClass(other.className())
		   && respawnClass(other.className())->own == ScriptSimple
		   && (!other.over_script.valid || instanceScriptAllows(other.over_script.data, ScriptSimple))) {
			continue;
		}
		const std::string className(other.className());
		const bool classRead = std::find(classesRead.begin(), classesRead.end(), className) != classesRead.end();
		if(!classRead) {
			classesRead.push_back(className);
		}
		for(const EERIE_SCRIPT * script : { &other.script, &other.over_script }) {
			if(script == &other.script && classRead) {
				continue;
			}
			std::string_view text = script->data;
			size_t lineStart = 0;
			while(lineStart < text.size()) {
				size_t lineEnd = text.find('\n', lineStart);
				lineEnd = (lineEnd == std::string_view::npos) ? text.size() : lineEnd;
				std::string_view line = text.substr(lineStart, lineEnd - lineStart);
				lineStart = lineEnd + 1;
				const size_t code = line.find_first_not_of(" \t");
				if(code == std::string_view::npos || line.substr(code, 2) != "if") {
					continue;
				}
				for(std::string_view prefix : RespawnCreaturePrefixes) {
					for(size_t at = line.find(prefix); at != std::string_view::npos; at = line.find(prefix, at + 1)) {
						size_t end = at + prefix.size();
						while(end < line.size() && (std::isalnum(static_cast<unsigned char>(line[end])) || line[end] == '_')) {
							end++;
						}
						index.checked.emplace_back(std::string(line.substr(at, end - at)), other.idString());
					}
				}
			}
		}
	}
	
}

//! The count per point for this record: in a peaceful place no more than the first two (owner 21.10)
static int recordLimit(const RespawnRecord & record, int limit) {
	return noExtraSpawnArea(record.area) ? 1
	       : isPeacefulPlace(record.area, record.pos) ? std::min(limit, 2) : limit;
}

//! The quota of random spawns of the current level (RespawnSparse...)
static int sparseQuota(long area, int difficulty) {
	if(g_respawnArea.area != area || area == RespawnPeacefulLevel || noExtraSpawnArea(area)
	   || g_respawnArea.kinds.empty()
	   || g_respawnArea.points >= RespawnSparseThreshold) {
		return 0;
	}
	const float lack = float(RespawnSparseThreshold - g_respawnArea.points) / float(RespawnSparseThreshold);
	return int(std::lround(float(RespawnSparseExtra[difficulty]) * lack));
}

/*!
 * At the entry into a level (and after a load): its rooms of the dissidents, its points of hostile common creatures
 * (originals the respawn would take, alive or dead, and the points of its records) with their kinds, the index of the
 * story checks.
 */
static void studyArea(long area) {
	
	g_respawnArea = RespawnAreaInfo();
	g_respawnArea.area = area;
	indexStory(g_respawnArea.story);
	
	std::vector<std::string> keys;
	auto addPoint = [&keys](const std::string & classPath, const std::string & key) {
		if(std::find(keys.begin(), keys.end(), key) != keys.end()) {
			return;
		}
		keys.push_back(key);
		g_respawnArea.points++;
		for(auto & [path, count] : g_respawnArea.kinds) {
			if(path == classPath) {
				count++;
				return;
			}
		}
		g_respawnArea.kinds.emplace_back(classPath, 1);
	};
	
	for(const Entity & entity : entities) {
		const std::string_view className = entity.className();
		bool dissident = className.find("dissident") != std::string_view::npos;
		if(!dissident && className == "human_base" && entity.over_script.valid
		   && entity.over_script.data.find("dissident") != std::string::npos
		   && GETVarValueText(entity.m_variables, "\xA3" "type") != "human_ylside") {
			dissident = true;
		}
		if(dissident) {
			const RoomHandle room = ARX_PORTALS_GetRoomNumForPosition(entity.pos);
			if(room && std::find(g_respawnArea.peacefulRooms.begin(), g_respawnArea.peacefulRooms.end(), room)
			           == g_respawnArea.peacefulRooms.end()) {
				g_respawnArea.peacefulRooms.push_back(room);
			}
		}
		if((entity.ioflags & IO_NPC) && !entity.scriptload && entity.instance() > 0
		   && !commonCreatureRejection(entity, &g_respawnArea.story)) {
			const RespawnClass * kind = respawnClass(entity.className());
			if(!kind || !kind->makeHostile || GETVarValueLong(entity.m_variables, "\xA7" "enemy") == 1) {
				addPoint(entity.classPath().string(), entity.idString());
			}
		}
	}
	for(const RespawnRecord & record : g_respawns) {
		if(record.area == area && record.slot == 0 && record.key != RespawnRandomKey) {
			addPoint(record.classPath, record.key);
		}
	}
	
	std::string kinds;
	for(const auto & [path, count] : g_respawnArea.kinds) {
		kinds += " " + std::string(res::path::load(path).filename()) + "=" + std::to_string(count);
	}
	std::string rooms;
	for(RoomHandle room : g_respawnArea.peacefulRooms) {
		rooms += " " + std::to_string(size_t(room));
	}
	LogInfo << "Respawn: area " << area << ": " << g_respawnArea.points << " points of hostile common creatures (" << kinds
	        << " ), peaceful " << (area == RespawnPeacefulLevel ? "level" : "rooms" + rooms) << ", random quota "
	        << sparseQuota(area, respawnDifficulty());
	
}

/*!
 * Pre-scaling (owner 21.10): the originals of the level the respawn would take (commonCreatureRejection; no quest,
 * named or unique ones), alive and hostile (the friendly kinds once their §enemy is 1), get the k and experience
 * factor of the level of the player and the difficulty at once (applyScaling: only a raise, by the ratio to the k
 * they have, so never twice), on the entry, after a load, at a level-up, as a fight makes a town goblin hostile.
 */
static void prescaleOriginals(long area) {
	
	if(g_respawnArea.area != area) {
		return;
	}
	const int level = respawnPlayerLevel();
	const float strength = respawnStrength(level, respawnDifficulty());
	const float experience = respawnExperienceFactor(level);
	if(strength <= 1.001f && experience <= 1.001f) {
		return;
	}
	
	for(Entity & entity : entities) {
		if(!(entity.ioflags & IO_NPC) || !entity._npcdata || entity.scriptload || entity.instance() <= 0
		   || entity == *entities.player() || entity.mainevent == SM_DEAD || entity._npcdata->lifePool.current <= 0.f) {
			continue;
		}
		const float had = respawnStrengthOf(entity);
		if(had > 0.f && strength <= had + 0.001f) {
			continue;
		}
		const std::string & id = entity.idString();
		if(std::find(g_respawnArea.notScaled.begin(), g_respawnArea.notScaled.end(), id) != g_respawnArea.notScaled.end()) {
			continue;
		}
		const RespawnClass * kind = respawnClass(entity.className());
		if(!kind) {
			g_respawnArea.notScaled.push_back(id);
			continue;
		}
		if(kind->makeHostile && GETVarValueLong(entity.m_variables, "\xA7" "enemy") != 1) {
			continue; // a town goblin, not hostile (yet)
		}
		if(const char * reason = commonCreatureRejection(entity, &g_respawnArea.story, true)) {
			// Sleeping undead may become vulnerable later in this same visit: retry after awakening.
			if(entity.className() != "undead_base") {
				LogInfo << "Respawn: " << id << " not prescaled: " << reason;
				g_respawnArea.notScaled.push_back(id);
			}
			continue;
		}
		const float lifeBefore = entity._npcdata->lifePool.max;
		if(applyScaling(entity, strength, experience, level)) {
			LogInfo << "Respawn: " << id << " prescaled x" << (had > 0.f ? had : 1.f) << " -> x" << strength
			        << ", life " << lifeBefore << " -> " << entity._npcdata->lifePool.max << ", experience "
			        << entity._npcdata->xpvalue;
		}
	}
	
}

static s64 dueTime(std::string_view className, bool elite) {
	const RespawnClass * entry = respawnClass(className);
	float minutes = entry ? Random::getf(entry->minMinutes, entry->maxMinutes) : 15.f;
	if(elite) {
		minutes = Random::getf(RespawnEliteMinMinutes, RespawnEliteMaxMinutes);
	}
	return toMsi(g_gameTime.now()) + s64(minutes * 60000.f);
}

long long respawnLatestMapDeadline(long mapLevel) {
	if(!respawnEnabled()) return -2;
	syncRespawns();
	s64 latest = -1;
	for(const RespawnRecord & record : g_respawns) {
		if(!record.alive && !record.drop
		   && getMapLevelForArea(AreaId(record.area)) == MapLevel(mapLevel)) {
			latest = std::max(latest, record.dueMs);
		}
	}
	return latest;
}

void respawnOnDeath(Entity & npc) {

	if(!(npc.ioflags & IO_NPC)) {
		return;
	}
	if(!respawnEnabled()) {
		if(portGameplay()) {
			LogInfo << "Respawn: " << npc.idString() << " not queued: [game] respawn_3ds is off";
		}
		return;
	}

	syncRespawns();

	// Remember which corpse owns an unclaimed dropped weapon across save/load.
	for(Entity & dropped : entities) {
		if((dropped.ioflags & IO_ITEM) && dropped.no_collide == npc.index() && !dropped.owner()) {
			SETVarValueText(dropped.m_variables, "\xA3" "arx3ds_corpse", std::string(npc.idString()));
		}
	}

	const std::string & id = npc.idString();

	// A creature that came back dies again: it waits once more at the same point
	const long currentArea = long(g_currentArea.handleData());
	for(size_t i = 0; i < g_respawns.size(); i++) {
		RespawnRecord & record = g_respawns[i];
		if(record.alive && record.area == currentArea && record.entity == id) {
			// An extra beyond the count of now (a lower level or difficulty) is not kept
			if(record.key != RespawnRandomKey && record.slot > 0
			   && record.slot >= recordLimit(record, respawnPointLimit(respawnPlayerLevel(), respawnDifficulty()))) {
				LogInfo << "Respawn: " << id << " died, extra " << record.slot << " of " << record.key << " not kept";
				g_respawns.erase(g_respawns.begin() + std::ptrdiff_t(i));
				storeRespawns();
				return;
			}
			record.alive = false;
			// On the times of the kind of the point (a ratman of a rat point: a rat's), a giant spider on elite ones
			record.dueMs = dueTime(respawnClassName(record), respawnRecordElite(record));
			LogInfo << "Respawn: " << id << " died (" << record.form << "), " << record.key << " slot " << record.slot
			        << " comes back at " << record.dueMs / 1000 << " s";
			storeRespawns();
			return;
		}
	}

	if(const char * reason = commonCreatureRejection(npc)) {
		LogInfo << "Respawn: " << id << " not queued: " << reason;
		return;
	}

	const long area = long(g_currentArea.handleData());
	for(RespawnRecord & record : g_respawns) {
		if(record.area == area && record.key == id && record.slot == 0) {
			// Got up by itself (the undead revive) and died again before its time: the time starts again
			record.entity = id;
			record.dueMs = dueTime(npc.className(), record.elite);
			storeRespawns();
			return;
		}
	}

	// The first death of the one of the level brings back two (owner): the double next to it, each then comes back
	// alone. Not the elite ones: one, later.
	const bool elite = isEliteCreature(npc);
	RespawnRecord & record = g_respawns.emplace_back();
	record.area = area;
	record.key = id;
	record.entity = id;
	record.classPath = npc.classPath().string();
	record.pos = npc.initpos;
	record.angle = npc.initangle;
	record.elite = elite;
	record.dueMs = dueTime(npc.className(), elite);
	const s64 due = record.dueMs;
	const bool withDouble = !elite && !noExtraSpawnArea(area)
	                        && respawnPointLimit(respawnPlayerLevel(), respawnDifficulty()) >= 2;
	if(withDouble) {
		RespawnRecord twin = record;
		twin.entity = "none";
		twin.slot = 1;
		g_respawns.push_back(std::move(twin));
	}

	LogInfo << "Respawn: " << id << " died (experience " << npc._npcdata->xpvalue << (elite ? ", elite" : "")
	        << "), comes back" << (withDouble ? " with a double" : "") << " at " << due / 1000 << " s (now "
	        << toMsi(g_gameTime.now()) / 1000 << " s)";

	storeRespawns();

}

//! Removes the corpse (or a stuck creature) with what is in its inventory (like the DESTROY and INVENTORY DESTROY
//! script commands: Entity::destroy would leave the items orphaned in the entity list and the saves)
static void removeCorpse(Entity & corpse) {

	if(corpse.inventory) {
		g_secondaryInventoryHud.clear(&corpse);
		for(auto slot : corpse.inventory->slots()) {
			if(Entity * item = slot.entity) {
				item->setOwner(nullptr);
				if(item->ioflags & IO_ITEM) {
					item->_itemdata->count = 1;
				}
				ARX_INTERACTIVE_DestroyIOdelayed(item);
				item->show = SHOW_FLAG_MEGAHIDE;
				item->ioflags |= IO_FREEZESCRIPT;
			}
		}
		corpse.inventory.reset();
	}

	/*
	 * What it dropped at its death (owner 20.10: the loot left on it goes with the corpse): the death unlinks the weapon
	 * in its hand into the scene next to the body (IO_UnlinkAllLinkedObjects; not colliding with it: no_collide is the
	 * corpse) with no owner, often at the mesh origin of a body never drawn (near 0, 0, 0). Else every return would
	 * leave one more club on the level ("Found entity club_0084 outside the world" on loads). Not what the player took
	 * (an owner, an inventory). A load forgets no_collide: what dropped before the last load stays. A handle freed by a
	 * removed corpse may go to a new creature: its corpse then also takes the drops of the old one left with that
	 * handle, unclaimed loot all the same.
	 */
	for(Entity & dropped : entities) {
		if(&dropped != &corpse && (dropped.ioflags & IO_ITEM) && (dropped.no_collide == corpse.index()
		       || GETVarValueText(dropped.m_variables, "\xA3" "arx3ds_corpse") == corpse.idString())
		   && dropped.show == SHOW_FLAG_IN_SCENE && !dropped.owner() && !locateInInventories(&dropped)
		   && !isEquippedByPlayer(&dropped)) {
			ARX_INTERACTIVE_DestroyIOdelayed(&dropped);
			dropped.show = SHOW_FLAG_MEGAHIDE;
			dropped.ioflags |= IO_FREEZESCRIPT;
		}
	}
	
	/*
	 * A creature taken away alive (stuck) still holds its weapon: it goes with it, not dropped at the hidden body's
	 * hand by its destruction
	 */
	if((corpse.ioflags & IO_NPC) && corpse._npcdata->weapon) {
		Entity * weapon = corpse._npcdata->weapon;
		if(ValidIOAddress(weapon) && !locateInInventories(weapon) && !isEquippedByPlayer(weapon)
		   && weapon->owner() == &corpse) {
			weapon->setOwner(nullptr); // unlinks it and clears the weapon of the npcdata
			ARX_INTERACTIVE_DestroyIOdelayed(weapon);
			weapon->show = SHOW_FLAG_MEGAHIDE;
			weapon->ioflags |= IO_FREEZESCRIPT;
		}
	}
	
	if(ARX_INTERACTIVE_DestroyIOdelayed(&corpse)) {
		corpse.setOwner(nullptr);
		corpse.show = SHOW_FLAG_MEGAHIDE;
		corpse.ioflags |= IO_FREEZESCRIPT;
	}

}

static constexpr std::string_view CorpseBagVariable = "\xA7" "arx3ds_loot_bag";

static bool isCorpseBag(const Entity & entity) {
	return (entity.ioflags & IO_FIX) && entity.className() == "flour_bag"
	       && GETVarValueLong(entity.m_variables, CorpseBagVariable) == 1;
}

//! A settled body, including story bodies which may be kept as the visible anchor of a cluster.
static bool isSettledCorpse(const Entity & npc) {
	return (npc.ioflags & IO_NPC) && npc._npcdata && &npc != entities.player()
	       && npc._npcdata->lifePool.current <= 0.f && npc.mainevent == SM_DEAD
	       && npc.show == SHOW_FLAG_IN_SCENE && !npc.owner()
	       && toMsi(g_gameTime.now()) - GETVarValueLong(npc.m_variables, "\xA7" "arx3ds_death_ms") >= 2000
	       && (!npc.animlayer[0].cur_anim || (npc.animlayer[0].flags & EA_ANIMEND));
}

//! Do not remove actors used by quests or bodies with their own resurrection/ambush logic.
static bool canPackCorpse(const Entity & npc) {
	if(!isSettledCorpse(npc) || g_secondaryInventoryHud.isOpen(&npc)
	   || npc.className() == "undead_base" || &npc == g_draggedEntity
	   || (npc.ioflags & (IO_SHOP | IO_INVULNERABILITY | IO_NOSAVE))
	   || scriptHasQuestCommand(npc.over_script)) {
		return false;
	}
	// Respawn-created instances have scriptload=1, but were already checked when their point was registered.
	for(const RespawnRecord & record : g_respawns) {
		if(!record.alive && record.area == long(g_currentArea.handleData()) && record.entity == npc.idString()) {
			return true;
		}
	}
	return !commonCreatureRejection(npc);
}

static bool isCorpseDrop(const Entity & item, const Entity & corpse) {
	return (item.ioflags & IO_ITEM) && !(item.ioflags & IO_MOVABLE)
	       && !locateInInventories(&item) && !isEquippedByPlayer(&item) && &item != g_draggedEntity
	       && ((item.owner() == &corpse)
	           || (!item.owner() && item.show == SHOW_FLAG_IN_SCENE
	               && (item.no_collide == corpse.index()
	                   || GETVarValueText(item.m_variables, "\xA3" "arx3ds_corpse") == corpse.idString())));
}

//! Do not move a corpse out from under a living actor, or while the player is examining it.
static bool corpseOccupied(const Entity & corpse) {
	if(glm::distance(getXZ(player.pos), getXZ(corpse.pos)) < 180.f
	   && std::abs(player.pos.y - corpse.pos.y) < 300.f) return true;
	for(const Entity & actor : entities(IO_NPC)) {
		if(&actor == entities.player() || &actor == &corpse || actor._npcdata->lifePool.current <= 0.f
		   || actor.show != SHOW_FLAG_IN_SCENE) continue;
		if(glm::distance(getXZ(actor.pos), getXZ(corpse.pos)) < 120.f
		   && std::abs(actor.pos.y - corpse.pos.y) < 250.f) return true;
	}
	return false;
}

//! Keep one body with up to five adjacent 3-by-11 inventory sections. Plan before transferring loot.
static bool mergeCorpseLoot(Entity & corpse, Entity & anchor) {
	if(&corpse == &anchor || &corpse == entities.player() || &anchor == entities.player()
	   || !isSettledCorpse(anchor) || (!isCorpseBag(corpse) && !canPackCorpse(corpse))
	   || corpseOccupied(corpse) || corpseOccupied(anchor)) return false;
	if(g_secondaryInventoryHud.isOpen(&anchor) || g_secondaryInventoryHud.isOpen(&corpse)) return false;
	if(anchor.inventory) anchor.inventory->stackDuplicates();
	if(corpse.inventory) corpse.inventory->stackDuplicates();
	std::vector<Entity *> items;
	const auto add = [&](Entity * item) {
		if(std::find(items.begin(), items.end(), item) == items.end()) items.push_back(item);
	};
	if(corpse.inventory) {
		for(auto slot : corpse.inventory->slotsInGrid()) if(slot.entity && slot.show) add(slot.entity);
	}
	for(Entity & item : entities) if(isCorpseDrop(item, corpse) || isCorpseDrop(item, anchor)) add(&item);
	const Vec2s oldSize = anchor.inventory ? Vec2s(anchor.inventory->size()) : Vec2s(3, 11);
	if(oldSize.x > 15 || oldSize.y > 11) return false;
	Vec2s size(s16(((std::max(s16(3), oldSize.x) + 2) / 3) * 3), 11);
	bool occupied[15][11] = { };
	if(anchor.inventory) {
		for(auto slot : anchor.inventory->slotsInGrid()) occupied[slot.x][slot.y] = slot.entity != nullptr;
	}
	std::vector<Vec3s> cells;
	cells.reserve(items.size());
	for(Entity * item : items) {
		const Vec2s extent = item->m_inventorySize;
		if(extent.x <= 0 || extent.x > 3 || extent.y <= 0 || extent.y > 11) return false;
		bool placed = false;
		for(s16 section = 0; section < 5 && !placed; section++) {
			for(s16 y = 0; y + extent.y <= 11 && !placed; y++) {
				for(s16 x = section * 3; x + extent.x <= (section + 1) * 3 && !placed; x++) {
					bool free = true;
					for(s16 dx = 0; dx < extent.x; dx++) for(s16 dy = 0; dy < extent.y; dy++) free &= !occupied[x + dx][y + dy];
					if(!free) continue;
					cells.emplace_back(x, y, 0);
					for(s16 dx = 0; dx < extent.x; dx++) for(s16 dy = 0; dy < extent.y; dy++) occupied[x + dx][y + dy] = true;
					size.x = std::max(size.x, s16((section + 1) * 3));
					placed = true;
				}
			}
		}
		if(!placed) return false;
	}
	auto inventory = std::make_unique<Inventory>(&anchor, size);
	std::vector<RespawnRecord *> records;
	for(RespawnRecord & record : g_respawns) {
		if(!record.alive && record.area == long(g_currentArea.handleData()) && record.entity == corpse.idString()) records.push_back(&record);
	}
	ARX_INTERACTIVE_DestroyIOdelayed(&corpse);
	try {
		for(RespawnRecord * record : records) record->entity = anchor.idString();
		if(!records.empty()) storeRespawns();
	} catch(...) {
		for(RespawnRecord * record : records) record->entity = corpse.idString();
		ARX_INTERACTIVE_DestroyIOdelayedRemove(&corpse);
		throw;
	}
	if(anchor.inventory) {
		const bool moved = anchor.inventory->moveAllTo(*inventory);
		arx_assert(moved);
		ARX_UNUSED(moved);
	}
	anchor.inventory = std::move(inventory);
	for(size_t i = 0; i < items.size(); i++) {
		Entity * item = items[i];
		item->setOwner(nullptr);
		const bool inserted = anchor.inventory->insertAtNoEvent(item, InventoryPos(&anchor, cells[i]));
		arx_assert(inserted);
		ARX_UNUSED(inserted);
		item->show = SHOW_FLAG_IN_INVENTORY;
		item->no_collide = EntityHandle();
	}
	// The complete loot is safely transferred; now combine food, coins and other matching items.
	anchor.inventory->stackDuplicates();
	// Keep the receiving body after its death effect; only the emptied donor may be deleted.
	ARX_INTERACTIVE_DestroyIOdelayedRemove(&anchor);
	anchor.sfx_flag &= ~(SFX_TYPE_YLSIDE_DEATH | SFX_TYPE_INCINERATE);
	anchor.show = SHOW_FLAG_IN_SCENE;
	SETVarValueLong(anchor.m_variables, "\xA7" "arx3ds_loot_anchor", 1);
	anchor.gameFlags |= GFLAG_INTERACTIVITY;
	corpse.show = SHOW_FLAG_MEGAHIDE;
	corpse.ioflags |= IO_FREEZESCRIPT;
	return true;
}

static bool packNearbyCorpses() {
	// Legacy save bags are absorbed by a nearby body when the complete contents fit.
	for(Entity & bag : entities(IO_FIX)) {
		if(!isCorpseBag(bag) || bag.show != SHOW_FLAG_IN_SCENE) continue;
		for(Entity & anchor : entities(IO_NPC)) {
			if(isSettledCorpse(anchor) && !fartherThan(anchor.pos, bag.pos, 200.f)
			   && std::abs(anchor.pos.y - bag.pos.y) <= 80.f && mergeCorpseLoot(bag, anchor)) return true;
		}
	}
	// Keep the first body in each neighbourhood. A converted body never becomes an anchor.
	// Convert at most one per second; this also bounds work and allocations in a crowded fight.
	for(Entity & anchor : entities(IO_NPC)) {
		if(!isSettledCorpse(anchor)) continue;
		for(Entity & corpse : entities(IO_NPC)) {
			if(corpse.index().handleData() <= anchor.index().handleData() || !isSettledCorpse(corpse)
			   || fartherThan(anchor.pos, corpse.pos, 200.f)
			   || std::abs(anchor.pos.y - corpse.pos.y) > 80.f) continue;
			if(canPackCorpse(corpse)) {
				if(mergeCorpseLoot(corpse, anchor)) return true;
			} else if(canPackCorpse(anchor)) {
				// The story body stays and receives the ordinary body's loot.
				if(mergeCorpseLoot(anchor, corpse)) return true;
			}
		}
	}
	return false;
}

void corpseBagsUpdate() {
	if(!portGameplay() || player.lifePool.current <= 0.f) return;
	static PlatformInstant lastCheck = 0;
	const PlatformInstant now = g_platformTime.frameStart();
	if(now >= lastCheck && now - lastCheck < 1s) return;
	lastCheck = now;
	try {
		for(Entity & npc : entities(IO_NPC)) {
			if(npc.className() == "spider_base" && npc._npcdata->lifePool.current <= 0.f
			   && npc.show == SHOW_FLAG_IN_SCENE) spiderDeathLoot(npc);
		}
		syncRespawns();
		packNearbyCorpses();
	} catch(const std::bad_alloc &) {
		// This is optional memory relief: allocation failure must leave the original loot intact.
	}
}

//! Fits a creature of this cylinder at the place: nothing in it but the floor or a low step (walls, props, NPCs, the
//! player; the corpse being replaced does not count, it is going)
static bool isFreePlace(const Vec3f & place, float radius, float height, Entity * ignored) {
	const float offset = CheckAnythingInCylinder(Cylinder(place, radius, height), ignored, CFLAG_JUST_TEST);
	return std::abs(offset) < RespawnStepTolerance;
}

/*!
 * A free place for a creature of this cylinder near the point: rings of RespawnSearchStep around it, from the ring
 * firstRing (0 the point itself) to RespawnSearchRadius, each started at a random angle. A place is on a floor
 * (CheckInPoly) less than RespawnFloorTolerance above or below the point, with no wall on the way back to the point
 * (IO_Visible, at the middle of the body), and free (isFreePlace). The y is that of the floor.
 */
static bool findFreePlace(const Vec3f & origin, float radius, float height, int firstRing, Entity * ignored,
                          Vec3f & place, float searchRadius = RespawnSearchRadius) {
	
	const int rings = int(searchRadius / RespawnSearchStep);
	for(int ring = firstRing; ring <= rings; ring++) {
		const float distance = float(ring) * RespawnSearchStep;
		const int count = ring == 0 ? 1 : std::max(6, int(2.f * glm::pi<float>() * distance / RespawnSearchStep));
		const float start = Random::getf(0.f, 360.f);
		for(int i = 0; i < count; i++) {
			Vec3f candidate = origin + angleToVectorXZ(start + 360.f * float(i) / float(count)) * distance;
			float floorY = 0.f;
			if(!CheckInPoly(candidate + Vec3f(0.f, -RespawnFloorTolerance, 0.f), &floorY)
			   || std::abs(floorY - origin.y) > RespawnFloorTolerance) {
				continue;
			}
			candidate.y = floorY;
			if(!fartherThan(candidate, g_respawnEntryPosition, RespawnMinPlayerDistance)) {
				continue;
			}
			Vec3f hit;
			if(ring > 0 && !IO_Visible(origin + Vec3f(0.f, height * 0.5f, 0.f),
			                           candidate + Vec3f(0.f, height * 0.5f, 0.f), &hit)) {
				continue;
			}
			if(!isFreePlace(candidate, radius, height, ignored)) {
				continue;
			}
			place = candidate;
			return true;
		}
	}
	
	return false;
}

//! The value after this text in the script, quoted or a word ("set \xA3type goblin_lord"), empty if it is not there
static std::string_view valueAfter(std::string_view text, std::string_view prefix) {
	const size_t at = text.find(prefix);
	if(at == std::string_view::npos) {
		return { };
	}
	size_t start = at + prefix.size();
	while(start < text.size() && (text[start] == ' ' || text[start] == '\t')) {
		start++;
	}
	if(start < text.size() && text[start] == '"') {
		const size_t end = text.find('"', start + 1);
		return end == std::string_view::npos ? std::string_view() : text.substr(start + 1, end - start - 1);
	}
	size_t end = start;
	while(end < text.size() && !isRespawnSpace(text[end]) && text[end] != '}') {
		end++;
	}
	return text.substr(start, end - start);
}

/*!
 * Runs the init of the new one so that it is of the same type as the one of the level.
 * - A trivial instance script of the point (isTrivialInstanceScript) is loaded for it without its INVENTORY lines
 *   (the loot stays the class one, owner); its LOAD (USEMESH of the giant spiders) and INIT/INITEND run with the class
 *   ones: its £type such as "spider_nasty" or "spider_baby", looks, stats and movement. The save does not keep the
 *   script, only what it set.
 * - The elite ones with an ambush of their own (instanceScriptAllows with ambush) come back plainly: only the class
 *   script, with the mesh (USEMESH) and £type of the point set as their script would, the £type between the class
 *   INIT (which sets the default one) and INITEND (which gives the stats of the type).
 * - No instance script: SendInitScriptEvent as the SPAWN NPC command.
 */
//! The entity of this handle if it is still the one with this id (scripts may have destroyed it, and a new one may
//! have its handle or address)
static Entity * stillThere(EntityHandle handle, std::string_view id) {
	Entity * entity = entities.get(handle);
	return (entity && entity->idString() == id) ? entity : nullptr;
}

/*!
 * Takes the INVENTORY commands out of the script text (the loot stays the class one): the token at a command place
 * (start of a line, after ON <event> or a brace) and its arguments up to the next brace or the next command; the
 * braces, the other commands and words like "inventory2_open" stay.
 */
static void stripInventoryCommands(std::string & text) {
	
	std::string kept;
	kept.reserve(text.size());
	size_t lineStart = 0;
	while(lineStart < text.size()) {
		size_t lineEnd = text.find('\n', lineStart);
		lineEnd = (lineEnd == std::string::npos) ? text.size() : lineEnd + 1;
		std::string_view line(text.data() + lineStart, lineEnd - lineStart);
		lineStart = lineEnd;
		const size_t comment = line.find("//");
		const size_t codeEnd = (comment == std::string_view::npos) ? line.size() : comment;
		
		bool expectCommand = true;
		bool skipping = false;   // inside an INVENTORY command and its arguments
		bool afterOn = false;
		size_t pos = 0;
		while(pos < codeEnd) {
			const char c = line[pos];
			if(isRespawnSpace(c)) {
				if(!skipping || c == '\n' || c == '\r') {
					kept += c;
				}
				pos++;
				continue;
			}
			if(c == '{' || c == '}') {
				skipping = false;
				expectCommand = true;
				kept += c;
				pos++;
				continue;
			}
			size_t end = pos;
			while(end < codeEnd && !isRespawnSpace(line[end]) && line[end] != '{' && line[end] != '}') {
				end++;
			}
			const std::string_view word = line.substr(pos, end - pos);
			if(afterOn) {
				afterOn = false; // the event name
			} else if(word == "on") {
				afterOn = true;
				skipping = false;
			} else if(expectCommand || (skipping && ScriptEvent::isCommand(word) && word != "add" && word != "addmulti")) {
				// A command (the sub-command ADD of INVENTORY is also the ADD command: not a new one there)
				skipping = (word == "inventory");
				expectCommand = false;
			}
			if(!skipping) {
				kept.append(word);
			}
			pos = end;
		}
		kept.append(line.substr(codeEnd));
	}
	text = std::move(kept);
	
}

static Entity * initLikeThePoint(Entity & io, const RespawnRecord & record) {
	
	const EntityHandle handle = io.index();
	const std::string id = io.idString();
	
	const res::path dir = res::path::load(record.classPath).parent() / record.key;
	if(PakDirectory * instanceDir = g_resources->getDirectory(dir)) {
		loadScript(io.over_script, instanceDir->getFile(io.className() + ".asl"));
	}
	if(!io.over_script.valid) {
		SendInitScriptEvent(&io);
		return stillThere(handle, id);
	}
	
	if(!instanceScriptAllows(io.over_script.data, ScriptTrivial)) {
		const std::string type(valueAfter(io.over_script.data, "set \xA3type "));
		std::string mesh(valueAfter(io.over_script.data, "usemesh "));
		if(mesh.empty()) {
			mesh = valueAfter(io.over_script.data, "use_mesh ");
		}
		ReleaseScript(&io.over_script);
		if(!mesh.empty()) {
			ARX_INTERACTIVE_MEMO_TWEAK(&io, TWEAK_TYPE_MESH, res::path::load(mesh), res::path());
			ARX_INTERACTIVE_USEMESH(&io, res::path::load(mesh));
		}
		ScriptEvent::send(&io.script, nullptr, &io, SM_INIT);
		Entity * same = stillThere(handle, id);
		if(!same) {
			return nullptr;
		}
		if(!type.empty()) {
			SETVarValueText(same->m_variables, "\xA3" "type", std::string(type));
		}
		ScriptEvent::send(&same->script, nullptr, same, SM_INITEND);
		return stillThere(handle, id);
	}
	
	stripInventoryCommands(io.over_script.data);
	ARX_SCRIPT_ComputeShortcuts(io.over_script);
	
	ScriptEvent::send(&io.over_script, nullptr, &io, SM_LOAD);
	Entity * same = stillThere(handle, id);
	if(!same) {
		return nullptr;
	}
	SendInitScriptEvent(same);
	return stillThere(handle, id);
	
}

//! The £type the instance script of the point sets in its code (not in "//" comments), "" if none
static std::string pointType(const RespawnRecord & record) {

	const res::path dir = res::path::load(record.classPath).parent() / record.key;
	PakDirectory * instanceDir = g_resources->getDirectory(dir);
	if(!instanceDir) {
		return { };
	}
	EERIE_SCRIPT script;
	loadScript(script, instanceDir->getFile(std::string(respawnClassName(record)) + ".asl"));
	if(!script.valid) {
		return { };
	}
	std::string_view text = script.data;
	size_t lineStart = 0;
	while(lineStart < text.size()) {
		size_t lineEnd = text.find('\n', lineStart);
		lineEnd = (lineEnd == std::string_view::npos) ? text.size() : lineEnd;
		std::string_view line = text.substr(lineStart, lineEnd - lineStart);
		lineStart = lineEnd + 1;
		line = line.substr(0, line.find("//"));
		const std::string_view type = valueAfter(line, "set \xA3type ");
		if(!type.empty()) {
			return std::string(type);
		}
	}
	return { };
}

//! The stronger relative this record may come back as (RespawnUpgrades), nullptr if none
static const RespawnUpgrade * upgradeOf(const RespawnRecord & record) {
	if(record.elite) {
		return nullptr;
	}
	const std::string_view className = respawnClassName(record);
	bool known = false;
	std::string type;
	for(const RespawnUpgrade & upgrade : RespawnUpgrades) {
		if(upgrade.fromClass != className) {
			continue;
		}
		if(!known) {
			type = pointType(record);
			known = true;
		}
		if(upgrade.fromType == type) {
			return &upgrade;
		}
	}
	return nullptr;
}

/*!
 * The init of an upgraded one: the class script only (class defaults, as the plain hostile kind), with the mesh and
 * the £type of the upgrade set as an instance script would, the £type between INIT (which sets the default one) and
 * INITEND (which gives the stats of the type).
 */
static Entity * initAsUpgrade(Entity & io, const RespawnUpgrade & upgrade) {

	const EntityHandle handle = io.index();
	const std::string id = io.idString();

	if(!upgrade.toMesh.empty()) {
		const res::path mesh = res::path::load(upgrade.toMesh);
		ARX_INTERACTIVE_MEMO_TWEAK(&io, TWEAK_TYPE_MESH, mesh, res::path());
		ARX_INTERACTIVE_USEMESH(&io, mesh);
	}
	if(upgrade.toType.empty()) {
		SendInitScriptEvent(&io);
		return stillThere(handle, id);
	}
	ScriptEvent::send(&io.script, nullptr, &io, SM_INIT);
	Entity * same = stillThere(handle, id);
	if(!same) {
		return nullptr;
	}
	SETVarValueText(same->m_variables, "\xA3" "type", std::string(upgrade.toType));
	ScriptEvent::send(&same->script, nullptr, same, SM_INITEND);
	return stillThere(handle, id);
}

//! Records the floor the player stands on now, for the roaming places (RespawnVisit...)
static void noteVisitedPlace(long area) {

	const Vec3f feet = player.basePosition();
	float floorY = 0.f;
	if(!CheckInPoly(feet + Vec3f(0.f, -RespawnFloorTolerance, 0.f), &floorY)
	   || std::abs(floorY - feet.y) > RespawnFloorTolerance) {
		return; // jumping, levitating, falling
	}
	const Vec3f place(feet.x, floorY, feet.z);

	auto it = std::find_if(g_respawnVisited.begin(), g_respawnVisited.end(), [area](const auto & entry) {
		return entry.first == area;
	});
	if(it == g_respawnVisited.end()) {
		g_respawnVisited.emplace_back(area, RespawnVisitedArea());
		it = g_respawnVisited.end() - 1;
	}
	RespawnVisitedArea & visited = it->second;
	for(const Vec3f & known : visited.places) {
		if(!fartherThan(known, place, RespawnVisitSpacing)) {
			return;
		}
	}
	if(visited.places.size() < RespawnVisitMax) {
		visited.places.push_back(place);
	} else {
		visited.places[visited.next] = place;
		visited.next = (visited.next + 1) % RespawnVisitMax;
	}
}

//! A zone of the level that tells an entity who enters it (traps, quest triggers, closed areas)
static bool inScriptedZone(const Vec3f & pos) {
	for(const Zone & zone : g_zones) {
		if(!zone.controled.empty() && zone.controled != "none" && ARX_PATH_IsPosInZone(&zone, pos)) {
			return true;
		}
	}
	return false;
}

static bool nearMarker(const Vec3f & pos) {
	for(const Entity & entity : entities) {
		if((entity.ioflags & IO_MARKER) && !fartherThan(entity.pos, pos, RespawnRoamMarkerDistance)) {
			return true;
		}
	}
	return false;
}

/*!
 * A fresh random place (owner 21.10, not kept) for a spread or random spawn: a floor of the player's trail on this
 * level or a free anchor of its paths, RespawnSpreadMin to RespawnSpreadMax from center if given, far from the player,
 * out of view, not in the player's room, a peaceful place, a scripted zone or next to a marker; a free place within
 * RespawnRoamSearchRadius of it whose way back to it has no wall (findFreePlace).
 */
static bool findSpreadPlace(long area, const Vec3f * center, float radius, float height, Vec3f & place) {
	
	std::vector<Vec3f> candidates;
	auto consider = [&](const Vec3f & pos) {
		if(center) {
			const float distance = glm::distance(pos, *center);
			if(distance < RespawnSpreadMin || distance > RespawnSpreadMax) {
				return;
			}
		}
		if(fartherThan(pos, g_respawnEntryPosition, RespawnMinPlayerDistance)) {
			candidates.push_back(pos);
		}
	};
	for(const auto & [visitedArea, visited] : g_respawnVisited) {
		if(visitedArea == area) {
			for(const Vec3f & pos : visited.places) {
				consider(pos);
			}
		}
	}
	for(const ANCHOR_DATA & anchor : g_anchors) {
		if(!anchor.blocked && !anchor.linked.empty()) {
			consider(anchor.pos);
		}
	}
	if(candidates.empty()) {
		return false;
	}
	
	const RoomHandle playerRoom = ARX_PORTALS_GetRoomNumForPosition(player.pos);
	for(int attempt = 0; attempt < RespawnSpreadTries; attempt++) {
		const Vec3f & candidate = candidates[Random::get(size_t(0), candidates.size() - 1)];
		if(playerRoom && ARX_PORTALS_GetRoomNumForPosition(candidate) == playerRoom) {
			continue;
		}
		if(isPeacefulPlace(area, candidate) || inScriptedZone(candidate) || nearMarker(candidate)) {
			continue;
		}
		Vec3f found;
		if(findFreePlace(candidate, radius, height, 0, nullptr, found, RespawnRoamSearchRadius)
		   && fartherThan(found, g_respawnEntryPosition, RespawnMinPlayerDistance) && !inScriptedZone(found)
		   && !isPeacefulPlace(area, found)) {
			place = found;
			return true;
		}
	}
	
	return false;
}

//! p of the strong pool for an upgrade or a random spawn (RespawnStrong...)
static float respawnStrongChance(int level, int difficulty) {
	const int start = RespawnStrongStart[difficulty];
	if(level < start) {
		return 0.f;
	}
	return std::min(RespawnStrongChance * float(level - start + 1), RespawnStrongMax);
}

//! Spawn exclusions and faction gates, including records from older saves.
static bool respawnClassAllowed(std::string_view classPath) {
	if(classPath == "graph/obj3d/interactive/npc/golem/golem") {
		return false;
	}
	if(classPath == "graph/obj3d/interactive/npc/snake_woman_base/snake_woman_base") {
		return GETVarValueLong(svar, "#snake_enemy") == 1;
	}
	if(classPath == "graph/obj3d/interactive/npc/troll_base/troll_base") {
		return GETVarValueLong(svar, "#troll_enemy") == 1;
	}
	return true;
}

//! One of the strong pool allowed at this level, nullptr if none
static const RespawnUpgrade * pickStrong(int level, int difficulty) {
	std::vector<const RespawnUpgrade *> allowed;
	for(const RespawnUpgrade & strong : RespawnStrongPool) {
		if(level >= RespawnStrongStart[difficulty] + strong.poolLevel && respawnClassAllowed(strong.toClass)) {
			allowed.push_back(&strong);
		}
	}
	return allowed.empty() ? nullptr : allowed[Random::get(size_t(0), allowed.size() - 1)];
}

//! The cylinder of a class: of a creature of it on the level, else the default
static void classCylinder(std::string_view classPath, float & radius, float & height) {
	radius = RespawnDefaultRadius;
	height = RespawnDefaultHeight;
	for(const Entity & entity : entities) {
		if((entity.ioflags & IO_NPC) && entity.classPath().string() == classPath) {
			radius = std::max(entity.physics.cyl.radius, 10.f);
			height = std::min(entity.physics.cyl.height, -50.f);
			return;
		}
	}
}

//! Whether another record holds this id for its creature (alive, or its corpse)
static bool heldByOtherRecord(const RespawnRecord & record, std::string_view id) {
	for(const RespawnRecord & other : g_respawns) {
		if(&other != &record && other.area == record.area && other.entity == id) {
			return true;
		}
	}
	return false;
}

//! The record takes the id of its new creature, before its init scripts run (a death they cause adds to g_respawns)
static void takeId(RespawnRecord & record, const Entity & io) {
	// The new id may be the one a waiting record kept of a creature gone without a corpse: that one has none now
	const std::string & id = io.idString();
	for(RespawnRecord & other : g_respawns) {
		if(&other != &record && other.entity == id) {
			other.entity = RespawnGone;
		}
	}
	record.alive = true;
	record.entity = id;
	record.verifyAfter = g_platformTime.frameStart();
	g_respawnNote = "back " + record.key + " as " + id;
	g_verifyPending = true;
}

//! Ordinary species loot only: no instance quest inventory or unique items.
static void addReturnLoot(Entity & npc, std::string_view path, int gold = 0) {
	if(!npc.inventory) {
		npc.inventory = std::make_unique<Inventory>(&npc, Vec2s(3, 11));
	}
	Entity * item = AddItem("graph/obj3d/interactive/items" / res::path::load(path));
	if(!item) return;
	item->scriptload = 1;
	SendInitScriptEvent(item);
	if(gold > 0) item->_itemdata->price = gold;
	if(!npc.inventory->insert(item)) {
		delete item; // no orphaned loot on the floor if a class filled its inventory
	}
}

static constexpr std::string_view GoblinTorchId = "\xA3" "arx3ds_torch";
static constexpr std::string_view GoblinTorchOwner = "\xA3" "arx3ds_torch_owner";
static constexpr std::string_view GoblinTorchDark = "\xA7" "arx3ds_torch_dark";
static constexpr std::string_view GoblinTorchDrawn = "\xA7" "arx3ds_torch_drawn";

bool npcHoldsInfiniteTorch(const Entity & torch) {
	const Entity * npc = torch.owner();
	if(!portGameplay() || torch.className() != "torch" || !npc || npc == entities.player()
	   || !(npc->ioflags & IO_NPC) || npc->_npcdata->lifePool.current <= 0.f || !npc->obj) return false;
	for(const EERIE_LINKED & link : npc->obj->linked) {
		if(link.io == &torch && (link.lidx == npc->obj->fastaccess.primary_attach
		                       || link.lidx == npc->obj->fastaccess.left_attach)) return true;
	}
	return false;
}

static Entity * goblinTorch(Entity & npc) {
	std::string_view id = GETVarValueText(npc.m_variables, GoblinTorchId);
	Entity * torch = id.empty() ? nullptr : entities.getById(id);
	return torch && torch->className() == "torch"
	       && GETVarValueText(torch->m_variables, GoblinTorchOwner) == npc.idString() ? torch : nullptr;
}

static void giveGoblinTorch(Entity & npc) {
	if(npc.className() != "goblin_base" || !GETVarValueText(npc.m_variables, GoblinTorchId).empty()) return;
	if(!npc.inventory) npc.inventory = std::make_unique<Inventory>(&npc, Vec2s(3, 11));
	Entity * torch = AddItem("graph/obj3d/interactive/items/provisions/torch/torch");
	if(!torch) return;
	torch->scriptload = 1;
	SendInitScriptEvent(torch);
	// Keep this individual torch identifiable even when the class stacks ordinary torches.
	torch->_itemdata->playerstacksize = 1;
	if(!npc.inventory->insert(torch)) { delete torch; return; }
	SETVarValueText(torch->m_variables, GoblinTorchOwner, std::string(npc.idString()));
	SETVarValueText(npc.m_variables, GoblinTorchId, std::string(torch->idString()));
}

void respawnDropCombatTorch(Entity & npc) {
	if(!portGameplay() || npc.className() != "goblin_base") return;
	Entity * torch = goblinTorch(npc);
	if(!torch || torch->owner() != &npc) return;
	if(!isEntityLinked(*torch)) {
		// Recover a drawn torch left in the inventory by an older build or a script.
		if(GETVarValueLong(npc.m_variables, GoblinTorchDrawn) == 0 && torch->ignition <= 0.f) return;
		if(!npc.obj || !torch->obj) return;
		linkEntities(npc, "primary_attach", *torch, "hand_attach");
		if(!isEntityLinked(*torch)) return;
		torch->ignition = std::max(torch->ignition, 25.f);
	}
	SETVarValueLong(npc.m_variables, NpcTorchReleased, 1);
	// Drop only the torch, using the death-drop physics; leave the real weapon equipped.
	dropLinkedEntity(npc, *torch);
	if(isCurrentAnimation(&npc, 1, ANIM_1H_WAIT)) stopAnimation(&npc, 1);
	if(npc._npcdata->weapon && npc._npcdata->weaponinhand == 0) {
		npc._npcdata->weaponinhand = -1;
	}
	// No replacement is created: the saved id still points to the torch on the floor.
}

static void updateGoblinTorches(bool sampleLight) {
	if(!portGameplay() || g_gameTime.isPaused()) return;
	std::vector<LightHandle> ignored;
	std::vector<std::pair<Entity *, Vec3f>> peerTorches;
	if(sampleLight) {
		// Sample carried lights at their owners, including torches drawn earlier in this pass.
		// The renderer may not have positioned a newly attached torch's flame yet.
		for(Entity & item : entities(IO_ITEM)) {
			if(item.owner() && item.owner()->className() == "goblin_base"
			   && !GETVarValueText(item.m_variables, GoblinTorchOwner).empty()) {
				if(item.ignit_light) ignored.push_back(item.ignit_light);
				if(isEntityLinked(item) && item.ignition > 0.f && item.owner()->_npcdata->lifePool.current > 0.f) {
					peerTorches.emplace_back(item.owner(), item.owner()->pos + Vec3f(0.f, -60.f, 0.f));
				}
			}
		}
	}
	for(RespawnRecord & record : g_respawns) {
		if(record.area != long(g_currentArea.handleData()) || !record.alive) continue;
		Entity * npc = entities.getById(record.entity);
		if(!npc || !(npc->ioflags & IO_NPC) || npc->scriptload != 1 || npc->className() != "goblin_base"
		   || npc->_npcdata->lifePool.current <= 0.f) continue;
		if(sampleLight) giveGoblinTorch(*npc); // Also migrate existing generated goblins in saves.
		Entity * torch = goblinTorch(*npc);
		// Older saves can retain the carrying pose after their finite torch burnt away.
		// A released torch is never replaced, even after it has burnt out on the floor.
		if(!torch && sampleLight && GETVarValueLong(npc->m_variables, GoblinTorchDrawn)
		   && !GETVarValueLong(npc->m_variables, NpcTorchReleased)
		   && isCurrentAnimation(npc, 1, ANIM_1H_WAIT) && npc->_npcdata->weaponinhand == 0) {
			SETVarValueText(npc->m_variables, GoblinTorchId, "");
			giveGoblinTorch(*npc);
			torch = goblinTorch(*npc);
		}
		if(!torch) continue;
		if(torch->owner() != npc) continue;
		if(npcHoldsInfiniteTorch(*torch)) {
			if(torch->durability <= 0.f) {
				ARX_INTERACTIVE_DestroyIOdelayedRemove(torch);
				if(torch->max_durability <= 0.f) torch->max_durability = 20.f;
				torch->durability = torch->max_durability;
			}
			torch->ignition = 25.f;
		}
		if(torch->durability <= 0.f) continue; // Never take it back from the floor or the player.
		const bool drawn = isEntityLinked(*torch) || torch->ignition > 0.f
		                   || GETVarValueLong(npc->m_variables, GoblinTorchDrawn) != 0;
		if(drawn) SETVarValueLong(npc->m_variables, GoblinTorchDrawn, 1);
		const bool fighting = (npc->_npcdata->behavior & (BEHAVIOUR_FIGHT | BEHAVIOUR_MAGIC | BEHAVIOUR_DISTANT))
		                      || npc->spellcast_data.castingspell != SPELL_NONE;
		if(fighting || (drawn && npc->_npcdata->weaponinhand != 0)) {
			respawnDropCombatTorch(*npc);
			continue;
		}
		if(npc->show != SHOW_FLAG_IN_SCENE || !(npc->gameFlags & GFLAG_ISINTREATZONE)) {
			continue;
		}
		if(!drawn) {
			if(!sampleLight) continue;
			const Vec3f sample = npc->pos + Vec3f(0.f, -60.f, 0.f);
			float brightness = GetEnvironmentalLight(sample, ignored);
			for(const auto & peer : peerTorches) {
				if(peer.first != npc) brightness = std::max(brightness, GetCarriedTorchLightAt(sample, peer.second));
			}
			const bool dark = brightness < 85.f;
#if !ARX_HAVE_3DS
			static const bool traceTorch = std::getenv("ARX_TRACE_GOBLIN_TORCH") != nullptr;
			if(traceTorch) LogInfo << "Goblin torch: " << npc->idString() << " at " << npc->pos.x << ' '
			                      << npc->pos.y << ' ' << npc->pos.z << " ambient=" << brightness << " dark=" << dark;
#endif
			SETVarValueLong(npc->m_variables, GoblinTorchDark, dark);
			if(!dark) continue;
		}
		if(!npc->obj || !torch->obj || !getNamedVertex(npc->obj, "primary_attach")
		   || !getNamedVertex(torch->obj, "hand_attach")) continue;
		// LOOK_FOR deliberately uses the same carrying pose as an idle/wandering goblin.
		// Keep the actual weapon pointer and stats intact for combat and saving.
		if(!isEntityLinked(*torch)) {
			SetWeapon_Back(npc);
			npc->_npcdata->weaponinhand = 0;
			stopAnimation(npc, 1);
			linkEntities(*npc, "primary_attach", *torch, "hand_attach");
			if(!isEntityLinked(*torch)) continue;
			torch->ignition = 25.f;
			SETVarValueLong(npc->m_variables, GoblinTorchDrawn, 1);
			// Reserve its illumination immediately: nearby goblins in this same update
			// must not all draw their torches before the next render creates the light.
			if(sampleLight) peerTorches.emplace_back(npc, npc->pos + Vec3f(0.f, -60.f, 0.f));
		}
		if(npc->anims[ANIM_1H_WAIT] && !npc->animlayer[1].cur_anim) {
			changeAnimation(npc, 1, ANIM_1H_WAIT, EA_LOOP);
		}
	}
}

static Entity * createReturnWeapon() {
	const int tier = respawnEquipment::weaponTier(respawnPlayerLevel(), Random::get(0, 99));
	const std::string_view name = respawnEquipment::weapons[tier][Random::get(0, 4)];
	Entity * weapon = AddItem("graph/obj3d/interactive/items/weapons" / res::path::load(name) / res::path::load(name));
	if(weapon) {
		weapon->scriptload = 1;
		SendInitScriptEvent(weapon);
	}
	return weapon;
}

static bool equipNpcInventoryShield(Entity & npc) {
	if(!npc.obj || npc._npcdata->lifePool.current <= 0.f) return false;
	if(npc._npcdata->weapon && (npc._npcdata->weapon->type_flags & (OBJECT_TYPE_2H | OBJECT_TYPE_BOW))) return false;
	for(const EERIE_LINKED & link : npc.obj->linked) {
		if(link.io && (link.io->type_flags & OBJECT_TYPE_SHIELD)) {
			// Repair old dual membership: a carried shield must not also be inventory loot.
			removeFromInventories(link.io);
			return true;
		}
	}
	if(!npc.inventory || GETVarValueLong(npc.m_variables, NpcShieldArmInjury)) return false;
	if(!getNamedVertex(npc.obj, "shield_attach")) return false;
	Entity * shield = nullptr;
	for(auto slot : npc.inventory->slots()) {
		Entity * item = slot.entity;
		if(slot.show && item && item->owner() == &npc && item->obj
		   && (item->type_flags & OBJECT_TYPE_SHIELD) && item->durability > 0.f
		   && getNamedVertex(item->obj, "shield_attach")) { shield = item; break; }
	}
	if(!shield) return false;
	const InventoryPos previous = locateInInventories(shield);
	shield->setOwner(nullptr); // Actually remove the item from the inventory before linking it.
	linkEntities(npc, "shield_attach", *shield, "shield_attach");
	if(!isEntityLinked(*shield)) {
		npc.inventory->insert(shield, previous);
		return false;
	}
	return true;
}

static void equipGoblinShield(Entity & npc) {
	static constexpr const char * rolled = "\xA7" "arx3ds_shield_rolled";
	if(npc.className() != "goblin_base" || !npc.obj || npc._npcdata->lifePool.current <= 0.f) return;
	// Existing owned loot is equipped even when the random generation roll was made in an older build.
	if(equipNpcInventoryShield(npc)) { SETVarValueLong(npc.m_variables, rolled, 1); return; }
	if(GETVarValueLong(npc.m_variables, rolled) || GETVarValueLong(npc.m_variables, NpcShieldArmInjury)) return;
	Entity * weapon = npc._npcdata->weapon;
	// No shields with two-handed weapons or bows; never refill a shield dropped after an injury.
	SETVarValueLong(npc.m_variables, rolled, 1);
	if(!weapon || (weapon->type_flags & (OBJECT_TYPE_2H | OBJECT_TYPE_BOW))) return;
	for(const EERIE_LINKED & link : npc.obj->linked) {
		if(link.io && (link.io->type_flags & OBJECT_TYPE_SHIELD)) return;
	}
	const int level = respawnPlayerLevel();
	if(!respawnEquipment::hasShield(level, Random::get(0, 99))) return;
	const std::string_view kind = respawnEquipment::shieldClass(level, Random::get(0, 99));
	Entity * shield = AddItem(res::path::load("graph/obj3d/interactive/items/armor/" + std::string(kind) + "/" + std::string(kind)), -1, IO_IMMEDIATELOAD);
	if(!shield) { SETVarValueLong(npc.m_variables, rolled, 0); return; }
	SendInitScriptEvent(shield);
	shield->scriptload = 1;
	if(!shield->obj) { delete shield; return; }
	linkEntities(npc, "shield_attach", *shield, "shield_attach");
	if(!isEntityLinked(*shield)) delete shield;
}

static void equipExistingGoblinShields() {
	for(const RespawnRecord & record : g_respawns) {
		if(!record.alive || record.area != long(g_currentArea)) continue;
		Entity * npc = entities.getById(record.entity);
		if(npc && (npc->ioflags & IO_NPC) && npc->scriptload == 1) equipGoblinShield(*npc);
	}
}

static void equipReturn(Entity & npc) {
	const std::string_view kind = npc.className();
	giveGoblinTorch(npc);
	const bool armed = kind == "goblin_base" || kind == "troll_base" || kind == "ratman_base"
	                   || kind == "undead_base" || kind == "human_base";
	if(armed && kind != "ratman_base") {
		// Ratmen keep the assassin dagger and blade animations supplied by their own class.
		Entity * weapon = createReturnWeapon();
		if(weapon) {
			const AnimationNumber wait = (weapon->type_flags & OBJECT_TYPE_DAGGER) ? ANIM_DAGGER_WAIT
			                           : (weapon->type_flags & OBJECT_TYPE_2H) ? ANIM_2H_WAIT : ANIM_1H_WAIT;
			if(npc.anims[wait]) {
				delete npc._npcdata->weapon;
				npc._npcdata->weapon = weapon;
				npc._npcdata->weapontype = weapon->type_flags;
				weapon->setOwner(&npc);
				SetWeapon_Back(&npc);
			} else {
				// Trolls and some undead have only their native attack animations. Carry the new
				// weapon as loot while retaining their working native attacks.
				if(!npc.inventory) npc.inventory = std::make_unique<Inventory>(&npc, Vec2s(3, 11));
				if(!npc.inventory->insert(weapon)) delete weapon;
			}
		}

	}
	equipGoblinShield(npc);
	// Class init already supplies rat meat, bones, spider venom etc.; add the everyday possessions
	// that normally live in instance scripts, which respawns deliberately do not copy.
	if(armed || kind == "snake_woman_base" || kind == "undead_liche") {
		const int base = kind == "goblin_base" ? Random::get(2, 12) : Random::get(8, 30);
		addReturnLoot(npc, "jewelry/gold_coin/gold_coin", base);
		if(Random::getf() < 0.5f) {
			std::string_view loot = "magic/potion_mana/potion_mana";
			if(kind == "goblin_base") loot = "provisions/bread_half/bread_half";
			else if(kind == "troll_base") loot = "provisions/food_fish/food_fish";
			else if(kind == "ratman_base") loot = "magic/potion_life/potion_life";
			else if(kind == "undead_base") loot = "jewelry/bracelet/bracelet";
			addReturnLoot(npc, loot);
		}
	}
	if(npc.inventory) {
		for(auto slot : npc.inventory->slots()) {
			if(slot.show && slot.entity && (slot.entity->ioflags & IO_GOLD)) {
				long & amount = slot.entity->_itemdata->price;
				amount = std::max(1L, std::lround(float(amount) * respawnStrengthOf(npc)));
			}
		}
	}

}

//! Only the ordinary weapon classes supplied by the old respawn equipment table, never unique quest weapons.
static void repairReturnWeaponProgression() {
	static constexpr const char * migrated = "\xA7" "arx3ds_weapon_progression_v2";
	const int cap = respawnEquipment::maximumTier(respawnPlayerLevel());
	for(const RespawnRecord & record : g_respawns) {
		if(!record.alive || record.area != long(g_currentArea)) continue;
		Entity * npc = entities.getById(record.entity);
		if(!npc || !(npc->ioflags & IO_NPC) || npc->scriptload != 1 || npc->_npcdata->lifePool.current <= 0.f
		   || GETVarValueLong(npc->m_variables, migrated) != 0) continue;
		std::string_view kind = npc->className();
		if(kind != "goblin_base" && kind != "troll_base" && kind != "undead_base" && kind != "human_base") continue;
		std::vector<Entity *> weapons;
		if(npc->_npcdata->weapon) weapons.push_back(npc->_npcdata->weapon);
		if(npc->inventory) {
			for(auto slot : npc->inventory->slots()) {
				if(slot.show && slot.entity && slot.entity != npc->_npcdata->weapon) weapons.push_back(slot.entity);
			}
		}
		bool complete = true;
		for(Entity * old : weapons) {
			if(old->scriptload != 1 || old->owner() != npc || respawnEquipment::classTier(old->className()) <= cap) continue;
			const std::string previous(old->className());
			Entity * replacement = createReturnWeapon();
			if(!replacement) { complete = false; continue; }
			if(old == npc->_npcdata->weapon) {
				const AnimationNumber wait = (replacement->type_flags & OBJECT_TYPE_DAGGER) ? ANIM_DAGGER_WAIT
				                           : (replacement->type_flags & OBJECT_TYPE_2H) ? ANIM_2H_WAIT : ANIM_1H_WAIT;
				if(!npc->anims[wait]) { delete replacement; complete = false; continue; }
				respawnDropCombatTorch(*npc);
				delete old;
				npc->_npcdata->weapon = replacement;
				npc->_npcdata->weapontype = replacement->type_flags;
				replacement->setOwner(npc);
				SetWeapon_Back(npc);
				stopAnimation(npc, 1);
				npc->_npcdata->weaponinhand = (npc->_npcdata->behavior & BEHAVIOUR_FIGHT) ? -1 : 0;
			} else {
				InventoryPos position = locateInInventories(old);
				old->setOwner(nullptr);
				if(!npc->inventory->insert(replacement, position)) {
					npc->inventory->insert(old, position);
					delete replacement;
					complete = false;
					continue;
				}
				old->destroy();
			}
			LogInfo << "Respawn: weapon progression " << npc->idString() << ' ' << previous
			        << " -> " << replacement->className() << " at player level " << respawnPlayerLevel();
		}
		if(complete) SETVarValueLong(npc->m_variables, migrated, 1);
	}
}

static bool isExtraMageWeapon(const Entity & item) {
	if(!(item.ioflags & IO_ITEM) || item.scriptload != 1) return false;
	static constexpr std::string_view kinds[] = {
		"dagger", "club", "short_sword", "long_sword", "axe", "sabre", "long_sword_jeweld", "dagger_jeweld",
		"axe_2handed", "sword_2handed", "sword_2handed_mithril", "sabre_ylside"
	};
	return std::find(std::begin(kinds), std::end(kinds), item.className()) != std::end(kinds);
}

static void repairMageEquipment() {
	for(const RespawnRecord & record : g_respawns) {
		if(!record.alive || record.area != long(g_currentArea)) continue;
		Entity * npc = entities.getById(record.entity);
		if(!npc || !(npc->ioflags & IO_NPC) || npc->scriptload != 1 || npc->_npcdata->lifePool.current <= 0.f
		   || (npc->className() != "undead_liche" && npc->className() != "snake_woman_base")) continue;
		Entity * weapon = npc->_npcdata->weapon;
		if(weapon && weapon->owner() == npc && isExtraMageWeapon(*weapon)) {
			LogInfo << "Respawn: remove extra mage weapon " << weapon->idString() << " from " << npc->idString();
			weapon->destroy();
		}
		if(npc->inventory) {
			std::vector<Entity *> extras;
			for(auto slot : npc->inventory->slots()) {
				if(slot.show && slot.entity && isExtraMageWeapon(*slot.entity)) extras.push_back(slot.entity);
			}
			for(Entity * extra : extras) {
				LogInfo << "Respawn: remove extra mage weapon " << extra->idString() << " from " << npc->idString();
				extra->destroy();
			}
		}
	}
}

// Existing returns from older builds may have received a second weapon or had their native dagger replaced.
// Only generated weapons on living, recorded returns are repaired; original actors and player loot are untouched.
static void repairRatmanEquipment() {
	for(const RespawnRecord & record : g_respawns) {
		if(!record.alive || record.area != long(g_currentArea)) continue;
		Entity * npc = entities.getById(record.entity);
		if(!npc || !(npc->ioflags & IO_NPC) || npc->className() != "ratman_base"
		   || !npc->scriptload || npc->_npcdata->lifePool.current <= 0.f) continue;
		Entity * weapon = npc->_npcdata->weapon;
		if(weapon && weapon->scriptload == 1 && weapon->className() != "dagger_assassin") {
			npc->gameFlags |= GFLAG_HIDEWEAPON;
			Prepare_SetWeapon(npc, "dagger_assassin");
		}
		if(npc->inventory) {
			std::vector<Entity *> extras;
			for(auto slot : npc->inventory->slots()) {
				Entity * item = slot.entity;
				if(slot.show && item && item->scriptload == 1
				   && (item->type_flags & (OBJECT_TYPE_DAGGER | OBJECT_TYPE_1H | OBJECT_TYPE_2H | OBJECT_TYPE_BOW))) {
					extras.push_back(item);
				}
			}
			for(Entity * extra : extras) delete extra;
		}
	}
}

//! After the init: in the treat zone, scaled, and an enemy of the player for the friendly kinds
static void finishReturn(Entity * io, const RespawnUpgrade * upgrade) {
	
	if(!io) {
		return; // destroyed by its own init: the record waits for its death or disappearance as usual
	}
	TREATZONE_AddIO(io);
	strengthen(*io);
	equipReturn(*io);
	ResetVVPos(io);
	updateNpcCollisionPose(*io);

	/*
	 * The friendly kinds come back as enemies: the PLAYER_ENEMY event of their class script, the one the group gets
	 * when the player attacks one of them. It stays with this one: the handler sets §player_enemy_send 1 before it
	 * attacks, and only with §player_enemy_send 0 does ATTACK_PLAYER pass PLAYER_ENEMY on to the group ("SENDEVENT -g
	 * §friend"), in goblin_base, troll_base, snake_woman_base and undead_liche alike.
	 */
	const RespawnClass * hostileKind = respawnClass(io->className());
	if((hostileKind && hostileKind->makeHostile) || (upgrade && upgrade->playerEnemy)) {
		SendIOScriptEvent(nullptr, io, "player_enemy");
	}
	
}

/*!
 * Brings an overdue creature back during the entry batch if a safe place is available. True if the record changed.
 */
static bool bringBack(RespawnRecord & record, s64 gameNow) {

	// The corpse of this record: an NPC with its id that no other record holds (an id freed by a creature gone without
	// a corpse may have gone to a new one)
	Entity * corpse = entities.getById(record.entity);
	if(corpse == entities.player() || (corpse && !(corpse->ioflags & IO_NPC) && !isCorpseBag(*corpse))
	   || (corpse && heldByOtherRecord(record, record.entity))) {
		corpse = nullptr;
	}
	if(corpse && (corpse->ioflags & IO_NPC) && corpse->mainevent != SM_DEAD
	   && corpse->_npcdata->lifePool.current > 0.f) {
		// Revived by its own script meanwhile (the undead get up again): it is back already
		record.alive = true;
		g_respawnNote = "revived " + record.key;
		return true;
	}

	if(!respawnClassAllowed(record.classPath)) {
		g_respawnNote = "faction neutral";
		return false;
	}

	/*
	 * The cylinder of the kind of the point: the one of the level at the point (alive or dead), else the corpse's if of
	 * the same class (not that of a ratman of a rat point), else a man's
	 */
	float radius = RespawnDefaultRadius;
	float height = RespawnDefaultHeight;
	const Entity * model = entities.getById(record.key);
	if(!model || model == entities.player() || !(model->ioflags & IO_NPC)) {
		model = (corpse && (corpse->ioflags & IO_NPC) && corpse->classPath().string() == record.classPath)
		        ? corpse : nullptr;
	}
	if(model) {
		radius = std::max(model->physics.cyl.radius, 10.f);
		height = std::min(model->physics.cyl.height, -50.f);
	}
	
	/*
	 * A stronger one with p (owner 21.10): of the strong pool with its own chance from the start level of the
	 * difficulty, else the stronger relative if the kind has one; with its own cylinder if it has one. Not in a
	 * peaceful place, not for the elite ones.
	 */
	const int level = respawnPlayerLevel();
	const int difficulty = respawnDifficulty();
	const RespawnUpgrade * upgrade = nullptr;
	if(!record.elite && !isPeacefulPlace(record.area, record.pos)) {
		if(Random::getf() < respawnStrongChance(level, difficulty)) {
			upgrade = pickStrong(level, difficulty);
		}
		if(!upgrade) {
			const RespawnUpgrade * relative = upgradeOf(record);
			if(relative && Random::getf() < respawnUpgradeChance(level, difficulty,
			                                                      upgradeMinLevel(relative->form, difficulty))) {
				upgrade = relative;
			}
		}
	}
	float formRadius = radius;
	float formHeight = height;
	if(upgrade && upgrade->radius > 0.f) {
		formRadius = upgrade->radius;
		formHeight = upgrade->height;
	}
	
	/*
	 * The first one of a point at the point; the others spread (owner 21.10): every time at a fresh random place 400
	 * to 1500 from the point (findSpreadPlace), else 80 units or more from the point (rings as the double before)
	 */
	const bool firstPlacement = record.slot >= 1 && record.entity == "none";
	const int firstRing = record.slot >= 1 ? std::max(int(std::ceil(RespawnDoubleMinDistance / RespawnSearchStep)),
	                                                  record.searchRing)
	                                       : record.searchRing;
	Vec3f place;
	bool spread = record.slot >= 1 && findSpreadPlace(record.area, &record.pos, formRadius, formHeight, place);
	bool found = spread || findFreePlace(record.pos, formRadius, formHeight, firstRing, corpse, place);
	if(!found && upgrade && (formRadius > radius || formHeight < height)) {
		// No room for the bigger one (a ratman where the rats live): its own kind
		LogInfo << "Respawn: no room for a " << upgrade->form << " at " << record.key << ", it comes back as itself";
		upgrade = nullptr;
		spread = record.slot >= 1 && findSpreadPlace(record.area, &record.pos, radius, height, place);
		found = spread || findFreePlace(record.pos, radius, height, firstRing, corpse, place);
	}
	if(!found) {
		found = findSpreadPlace(record.area, nullptr, formRadius, formHeight, place);
	}
	if(!found) {
		if(firstPlacement) {
			LogInfo << "Respawn: no place for the " << (record.slot == 1 ? "double" : "extra") << " of " << record.key
			        << ", not kept";
			record.drop = true;
		} else {
			LogInfo << "Respawn: no free place at " << record.key << ", again in "
			        << toMsi(RespawnRetryDelay) / 1000 << " s";
			record.dueMs = gameNow + toMsi(RespawnRetryDelay);
			record.searchRing = 0;
		}
		g_respawnNote = "no place " + record.key;
		return true;
	}

	const res::path classPath = res::path::load((upgrade && !upgrade->toClass.empty()) ? upgrade->toClass
	                                                                                   : std::string_view(record.classPath));
	Entity * io = AddNPC(classPath, -1, IO_IMMEDIATELOAD);
	if(!io) {
		LogWarning << "Respawn: failed to create npc " << classPath << " for " << record.key << ", again in "
		           << toMsi(RespawnRetryDelay) / 1000 << " s";
		record.dueMs = gameNow + toMsi(RespawnRetryDelay);
		g_respawnNote = "create failed " + record.key;
		return true;
	}

	if(corpse) {
		removeCorpse(*corpse);
	}
	record.roam = spread;

	takeId(record, *io);
	record.form = upgrade ? std::string(upgrade->form) : std::string(RespawnNoForm);
	record.spawnedAt = place;
	LogInfo << "Respawn: " << record.key << " slot " << record.slot << " is back as " << io->idString()
	        << (upgrade ? " upgraded to " : "") << (upgrade ? upgrade->form : std::string_view())
	        << (corpse ? " (corpse removed)" : "") << (spread ? " spread" : "")
	        << " at " << place.x << ' ' << place.y << ' ' << place.z << " ("
	        << int(glm::distance(place, record.pos)) << " from the point)";

	// As the SPAWN NPC script command; at home where the level put the first one, on the floor next to it if taken
	io->scriptload = 1;
	io->pos = io->lastpos = place;
	io->initpos = spread ? place : record.pos;
	io->angle = io->initangle = record.angle;
	io = upgrade ? initAsUpgrade(*io, *upgrade) : initLikeThePoint(*io, record);
	finishReturn(io, upgrade);

	return true;
}

/*!
 * A random spawn of a sparse level (owner 21.10): a kind of the level (as many chances as it has points) or of the
 * strong pool, at a fresh random place of the trail or the anchors (findSpreadPlace), as a plain hostile one of its
 * class. True if the record changed.
 */
static bool bringBackRandom(RespawnRecord & record, s64 gameNow) {
	
	Entity * corpse = entities.getById(record.entity);
	if(corpse == entities.player() || (corpse && !(corpse->ioflags & IO_NPC) && !isCorpseBag(*corpse))
	   || (corpse && heldByOtherRecord(record, record.entity))) {
		corpse = nullptr;
	}
	if(corpse && (corpse->ioflags & IO_NPC) && corpse->mainevent != SM_DEAD
	   && corpse->_npcdata->lifePool.current > 0.f) {
		record.alive = true;
		g_respawnNote = "revived random";
		return true;
	}
	const int level = respawnPlayerLevel();
	const int difficulty = respawnDifficulty();
	const RespawnUpgrade * strong = nullptr;
	if(Random::getf() < respawnStrongChance(level, difficulty)) {
		strong = pickStrong(level, difficulty);
	}
	std::string classPath;
	if(strong) {
		classPath = strong->toClass;
	} else {
		int total = 0;
		for(const auto & kind : g_respawnArea.kinds) {
			if(respawnClassAllowed(kind.first)) total += kind.second;
		}
		int pick = total > 0 ? Random::get(0, total - 1) : -1;
		for(const auto & [path, count] : g_respawnArea.kinds) {
			if(!respawnClassAllowed(path)) continue;
			if(pick >= 0 && pick < count) {
				classPath = path;
				break;
			}
			pick -= count;
		}
	}
	if(classPath.empty()) {
		record.dueMs = gameNow + toMsi(RespawnRetryDelay);
		g_respawnNote = "no kind random";
		return true;
	}
	float radius = 0.f;
	float height = 0.f;
	if(strong) {
		radius = strong->radius;
		height = strong->height;
	} else {
		classCylinder(classPath, radius, height);
	}
	
	Vec3f place;
	if(!findSpreadPlace(record.area, nullptr, radius, height, place)) {
		record.dueMs = gameNow + toMsi(RespawnRetryDelay);
		g_respawnNote = "no place random";
		return true;
	}
	
	Entity * io = AddNPC(res::path::load(classPath), -1, IO_IMMEDIATELOAD);
	if(!io) {
		LogWarning << "Respawn: failed to create npc " << classPath << " for a random spawn";
		record.dueMs = gameNow + toMsi(RespawnRetryDelay);
		return true;
	}
	if(corpse) {
		removeCorpse(*corpse);
	}
	
	takeId(record, *io);
	record.classPath = classPath;
	record.form = strong ? std::string(strong->form) : std::string(RespawnNoForm);
	record.pos = place; // where it is now, for the log; the next one is placed anew
	record.roam = true;
	record.spawnedAt = place;
	LogInfo << "Respawn: random " << record.slot << " is " << io->idString() << (strong ? " strong " : " ")
	        << (strong ? strong->form : std::string_view()) << " at " << place.x << ' ' << place.y << ' ' << place.z
	        << " (" << int(glm::distance(place, player.pos)) << " from the player)";
	
	io->scriptload = 1;
	io->pos = io->lastpos = io->initpos = place;
	io->angle = io->initangle = Anglef(0.f, Random::getf(0.f, 360.f), 0.f);
	if(strong) {
		io = initAsUpgrade(*io, *strong);
	} else {
		const EntityHandle handle = io->index();
		const std::string id = io->idString();
		SendInitScriptEvent(io);
		io = stillThere(handle, id);
	}
	finishReturn(io, strong);
	
	return true;
}

/*!
 * The frame after a return: one that ended up in a wall, a prop or fell through the floor is taken away and comes
 * back at once at the next ring of places (after the last ring, in RespawnRetryDelay at the point again).
 */
static bool verifyReturns(s64 gameNow) {
	
	bool changed = false;
	const PlatformInstant now = g_platformTime.frameStart();
	for(RespawnRecord & record : g_respawns) {
		if(!record.alive || record.verifyAfter == PlatformInstant(0)) {
			continue;
		}
		if(now <= record.verifyAfter) {
			g_verifyPending = true;
			continue;
		}
		record.verifyAfter = PlatformInstant(0);
		Entity * io = entities.getById(record.entity);
		if(!io || !(io->ioflags & IO_NPC) || io->mainevent == SM_DEAD) {
			continue;
		}
		const bool fell = io->pos.y > record.spawnedAt.y + RespawnFallTolerance;
		if(!fell && isFreePlace(io->pos, io->physics.cyl.radius, io->physics.cyl.height, io)) {
			changed = changed || record.searchRing != 0;
			record.searchRing = 0;
			continue;
		}
		LogInfo << "Respawn: " << io->idString() << " is stuck at " << io->pos.x << ' ' << io->pos.y << ' ' << io->pos.z
		        << ", it comes back at another place";
		removeCorpse(*io); // with its class loot, as a corpse
		record.alive = false;
		record.entity = RespawnGone;
		record.searchRing++;
		record.dueMs = gameNow;
		if(record.searchRing > int(RespawnSearchRadius / RespawnSearchStep)) {
			record.searchRing = 0;
			record.dueMs = gameNow + toMsi(RespawnRetryDelay);
		}
		changed = true;
	}
	
	return changed;
}

/*!
 * A new waiting record at the point of g_respawns[index] (the first free slot there, due now, placed later like a
 * double: 80 units or more from the point, or at a roaming place) if the point has fewer than limit and is not elite.
 */
static bool addExtra(size_t index, int limit, s64 gameNow) {
	
	const RespawnRecord & record = g_respawns[index];
	if(record.elite || record.key == RespawnRandomKey) {
		return false;
	}
	limit = recordLimit(record, limit);
	int count = 0;
	unsigned used = 0;
	const RespawnRecord * point = &record;
	for(const RespawnRecord & other : g_respawns) {
		if(other.area == record.area && other.key == record.key && !other.drop) {
			count++;
			used |= 1u << other.slot;
			if(other.slot == 0) {
				point = &other;
			}
		}
	}
	int slot = 1;
	while(used & (1u << slot)) {
		slot++;
	}
	if(count >= limit || slot >= limit) {
		return false;
	}
	
	RespawnRecord extra;
	extra.area = record.area;
	extra.key = record.key;
	extra.entity = "none";
	extra.classPath = record.classPath;
	extra.pos = point->pos;
	extra.angle = point->angle;
	extra.dueMs = gameNow;
	extra.slot = slot;
	LogInfo << "Respawn: extra " << extra.slot << " of " << record.key << " (limit " << limit << ")";
	g_respawns.push_back(std::move(extra));
	return true;
}

/*!
 * Every 10 s in a level: one line with the queue (records, those of this level waiting and alive, the next due one)
 * and the last thing a check did, in sdmc:/arx-debug.txt on the 3DS (next to the frame summary), in the debug log
 * elsewhere.
 */
static void respawnTrace(long area, s64 gameNow) {
	
	static PlatformInstant lastTrace = 0;
	const PlatformInstant now = g_platformTime.frameStart();
	if(now - lastTrace < 10s && now >= lastTrace) {
		return;
	}
	lastTrace = now;
	
	size_t waiting = 0;
	size_t alive = 0;
	s64 nextDue = -1;
	std::string nextKey = "-";
	for(const RespawnRecord & record : g_respawns) {
		if(record.area != area) {
			continue;
		}
		if(record.alive) {
			alive++;
			continue;
		}
		waiting++;
		if(nextDue < 0 || record.dueMs < nextDue) {
			nextDue = record.dueMs;
			nextKey = record.key;
		}
	}
	
	std::string line = "respawn: area " + std::to_string(area) + ", game " + std::to_string(gameNow / 1000) + " s, queue "
	                   + std::to_string(g_respawns.size()) + " (here waiting " + std::to_string(waiting) + ", alive "
	                   + std::to_string(alive) + "), next " + nextKey;
	if(nextDue >= 0) {
		line += " in " + std::to_string((nextDue - gameNow) / 1000) + " s";
	}
	const int level = respawnPlayerLevel();
	const int difficulty = respawnDifficulty();
	auto percent = [level, difficulty](std::string_view form) {
		return int(std::lround(respawnUpgradeChance(level, difficulty, upgradeMinLevel(form, difficulty)) * 100.f));
	};
	char scaling[320];
	std::snprintf(scaling, sizeof(scaling),
	              ", player L%d d%d: limit %d per point%s, upgrade spider %d%% lord %d%% ratman %d%% giant %d%% mummy %d%%"
	              " strong %d%%, xp x%.1f, k x%.2f, points %d, random quota %d",
	              level, difficulty, respawnPointLimit(level, difficulty), respawnExtrasAllowed() ? "" : " (no extras)",
	              percent("spider"), percent("goblin_lord"), percent("ratman"), percent("spider_nasty"),
	              percent("undead_mummy"), int(std::lround(respawnStrongChance(level, difficulty) * 100.f)),
	              double(respawnExperienceFactor(level)), double(respawnStrength(level, difficulty)),
	              g_respawnArea.area == area ? g_respawnArea.points : -1, sparseQuota(area, difficulty));
	line += scaling;
	line += ", last: " + g_respawnNote;
	
	#if ARX_HAVE_3DS
	ctrTraceEvent(line.c_str());
	#else
	LogDebug(line);
	#endif
	
}

//! One-time correction of the starter equipment already stored by older builds.
static void correctStarterBarrelEquipment(Entity & barrel) {
	static constexpr const char * corrected = "\xA7" "arx3ds_starter_equipment_v2";
	if(GETVarValueLong(barrel.m_variables, corrected) != 0) return;
	std::vector<Entity *> removed;
	for(auto slot : barrel.inventory->slots()) {
		Entity * item = slot.entity;
		if(!slot.show || !item || item->scriptload != 1) continue;
		if(item->className() == "bow" && item->locname == "description_bow" && item->_itemdata->price == 250) {
			if(item->max_durability >= 100.f || item->max_durability <= 0.f || item->durability <= 0.f) {
				item->max_durability = 80.f;
				item->durability = item->durability <= 0.f ? 80.f : std::min(item->durability, 80.f);
			}
		} else if(item->className() == "short_sword" && item->locname == "description_short_sword"
			      && item->_itemdata->price == 150 && item->durability == 100.f && item->max_durability == 100.f
			      && GETVarValueLong(barrel.m_variables, "\xA7" "arx3ds_starter_sword") != 0) {
			removed.push_back(item);
		}
	}
	for(Entity * item : removed) item->destroy();
	SETVarValueLong(barrel.m_variables, corrected, 1);
}

// Use the original barrel in the starter room; retain its bread, rope and player-stored loot.
static void setupStarterBarrel() {
	if(!portGameplay() || long(g_currentArea) != 15) return;
	static PlatformInstant checked = 0;
	const PlatformInstant now = g_platformTime.frameStart();
	if(now >= checked && now - checked < 1s) return;
	checked = now;
	Entity * barrel = entities.getById("barrel_0023");
	Entity * plate = entities.getById("plate_clean_0020");
	if(!barrel || barrel->className() != "barrel" || !barrel->inventory) return;

	// Old builds may have left the generated chest either on the plate or at its intended offset.
	std::vector<Entity *> oldChests;
	if(plate) {
		for(Entity & chest : entities) {
			if(chest.className() == "chest_metal" && chest.scriptload == 1 && !chest.owner()
			   && chest.inventory && (glm::distance(chest.pos, plate->pos) < 2.f
			       || glm::distance(chest.pos, plate->pos + Vec3f(208.f, 82.f, -17.f)) < 2.f)) {
				oldChests.push_back(&chest);
			}
		}
	}
	for(Entity * chest : oldChests) {
		std::vector<Entity *> items;
		for(auto slot : chest->inventory->slots()) if(slot.show && slot.entity) items.push_back(slot.entity);
		for(Entity * item : items) {
			if(barrel->inventory->insert(item)) continue;
			// Preserve any player-stored loot too, without retaining the removed chest.
			const s16 width = std::min<s16>(20, barrel->inventory->width() + 3);
			auto expanded = std::make_unique<Inventory>(barrel, Vec2s(width, barrel->inventory->height()));
			if(barrel->inventory->moveAllTo(*expanded)) barrel->inventory = std::move(expanded);
			if(!barrel->inventory->insert(item)) {
				item->setOwner(nullptr);
				item->pos = barrel->pos;
				item->show = SHOW_FLAG_IN_SCENE;
			}
		}
		chest->destroy();
	}

	correctStarterBarrelEquipment(*barrel);

	struct Supply { const char * path; const char * kind; const char * flag; };
	static constexpr Supply supplies[] = {
		{ "magic/rune_aam/rune_aam", "rune_aam", "\xA7" "arx3ds_starter_taar" },
		{ "weapons/bow/bow", "bow", "\xA7" "arx3ds_starter_bow" },
		{ "weapons/arrows/arrows", "arrows", "\xA7" "arx3ds_starter_arrows" },
	};
	for(const Supply & supply : supplies) {
		if(GETVarValueLong(barrel->m_variables, supply.flag)) continue;
		bool present = false;
		for(auto slot : barrel->inventory->slots()) {
			if(slot.show && slot.entity && slot.entity->className() == supply.kind
			   && (slot.entity->className() != "rune_aam"
			       || GETVarValueText(slot.entity->m_variables, "\xA3" "rune_name") == "taar")) {
				present = true;
				break;
			}
		}
		if(!present) {
			Entity * item = AddItem("graph/obj3d/interactive/items" / res::path::load(supply.path));
			if(!item) continue;
			item->scriptload = 1;
			SendInitScriptEvent(item);
			if(item->className() == "rune_aam") {
				SendIOScriptEvent(barrel, item, SM_CUSTOM, "become_taar");
			} else {
				item->durability = item->max_durability = item->className() == "bow" ? 80.f : 100.f;
			}
			if(!barrel->inventory->insert(item)) { delete item; continue; }
		}
		SETVarValueLong(barrel->m_variables, supply.flag, 1);
	}
}

static void setupPortableApparatusShop() {
	if(!portGameplay()) return;
	static PlatformInstant checked = 0;
	const PlatformInstant now = g_platformTime.frameStart();
	if(now >= checked && now - checked < 1s) return;
	checked = now;
	if(long(g_currentArea) == 1 && GETVarValueLong(svar, "#arx3ds_apparatus_armory_removed") == 0) {
		std::vector<Entity *> unclaimed;
		for(Entity & item : entities(IO_ITEM)) {
			if(item.className() == "portable_apparatus" && item.scriptload == 1 && !item.owner()
			   && item.show == SHOW_FLAG_IN_SCENE && closerThan(item.pos, Vec3f(10525.f, 3116.f, 4765.f), 150.f)) {
				unclaimed.push_back(&item);
			}
		}
		for(Entity * item : unclaimed) item->destroy();
		SETVarValueLong(svar, "#arx3ds_apparatus_armory_removed", 1);
	}
	if(long(g_currentArea) != 11) return;
	Entity * shop = entities.getById("chest_metal_0027"); // Maria's tool case.
	static constexpr const char * stocked = "\xA7" "arx3ds_portable_apparatus_stocked";
	if(!shop || shop->className() != "chest_metal" || !shop->inventory || GETVarValueLong(shop->m_variables, stocked)) return;
	for(auto slot : shop->inventory->slots()) {
		if(slot.show && slot.entity && slot.entity->className() == "portable_apparatus") {
			slot.entity->_itemdata->price = 500;
			SETVarValueLong(shop->m_variables, stocked, 1);
			return;
		}
	}
	Entity * apparatus = AddItem("graph/obj3d/interactive/items/tools/portable_apparatus/portable_apparatus");
	if(!apparatus) return;
	apparatus->scriptload = 1;
	SendInitScriptEvent(apparatus);
	apparatus->_itemdata->price = 500;
	if(!shop->inventory->insert(apparatus)) {
		const s16 width = std::min<s16>(20, shop->inventory->width() + 2);
		auto expanded = std::make_unique<Inventory>(shop, Vec2s(width, shop->inventory->height()));
		if(shop->inventory->moveAllTo(*expanded)) shop->inventory = std::move(expanded);
		if(!shop->inventory->insert(apparatus)) { delete apparatus; return; }
	}
	SETVarValueLong(shop->m_variables, stocked, 1);
	LogInfo << "Portable apparatus: stocked " << shop->idString() << " price " << ARX_INTERACTIVE_GetPrice(apparatus, shop);
}

static void pruneUnsafeReturns(long area) {
	// Only creatures created by this system: originals and story actors are never removed.
	bool changed = false;
	for(RespawnRecord & record : g_respawns) {
		if(record.area != area) continue;
		Entity * extra = entities.getById(record.entity);
		const bool neutral = !respawnClassAllowed(record.classPath)
		                     || (extra && !respawnClassAllowed(extra->classPath().string()));
		if(neutral || (noExtraSpawnArea(area) && (record.slot > 0 || record.key == RespawnRandomKey))) {
			if(extra && extra->scriptload == 1 && (extra->ioflags & IO_NPC)) removeCorpse(*extra);
			record.drop = true;
			changed = true;
		}
	}
	if(changed) {
		g_respawns.erase(std::remove_if(g_respawns.begin(), g_respawns.end(), [](const RespawnRecord & record) {
			return record.drop;
		}), g_respawns.end());
		storeRespawns();
	}
}

void respawnUpdate() {
	setupStarterBarrel();
	setupPortableApparatusShop();

	static GameInstant lastTorchSample = 0;
	const GameInstant torchNow = g_gameTime.now();
	bool sampleTorches = torchNow < lastTorchSample || torchNow - lastTorchSample >= 1s;
	if(sampleTorches) lastTorchSample = torchNow;
	updateGoblinTorches(sampleTorches);
	if(portGameplay() && sampleTorches) {
		for(Entity & npc : entities(IO_NPC)) {
			if(npc._npcdata->lifePool.current > 0.f && (npc._npcdata->behavior & BEHAVIOUR_FIGHT)) {
				equipNpcInventoryShield(npc);
			}
		}
	}

	if(!respawnEnabled() || !g_camera || player.lifePool.current <= 0.f) {
		return;
	}

	// The returns of the last check are looked at in the next frame
	if(g_verifyPending) {
		g_verifyPending = false;
		syncRespawns();
		if(verifyReturns(toMsi(g_gameTime.now()))) {
			storeRespawns();
		}
	}

	// Once a second is enough; at once after a level change, so that the overdue ones come back on arrival
	static PlatformInstant lastCheck = 0;
	static long lastArea = -1;
	const long area = long(g_currentArea.handleData());
	const PlatformInstant now = g_platformTime.frameStart();
	if(area == lastArea && now - lastCheck < RespawnCheckInterval && now >= lastCheck) {
		return;
	}
	lastCheck = now;
	lastArea = area;

	syncRespawns();
	for(Entity & npc : entities(IO_NPC)) {
		if(npc._npcdata->lifePool.current > 0.f) refreshScaledExperience(npc);
	}
	pruneUnsafeReturns(area);
	repairRatmanEquipment();
	repairMageEquipment();
	repairReturnWeaponProgression();
	equipExistingGoblinShields();
	if(g_respawnArea.area != area || g_respawnReread) {
		g_respawnReread = false;
		studyArea(area);
	}
	prescaleOriginals(area);

	// The floors the player walks on, for the spread and random places
	static PlatformInstant lastVisit = 0;
	if(now - lastVisit >= RespawnVisitInterval || now < lastVisit) {
		lastVisit = now;
		noteVisitedPlace(area);
	}

	const s64 gameNow = toMsi(g_gameTime.now());
	respawnTrace(area, gameNow);

	if(!g_respawnOnEntry) {
		return;
	}
	g_respawnOnEntry = false;

	size_t alive = 0;
	bool changed = false;
	for(RespawnRecord & record : g_respawns) {
		if(record.area != area || !record.alive) {
			continue;
		}
		if(!entities.getById(record.entity)) {
			// Gone from the level otherwise than by death (destroyed by a script): it waits once more; its id is free
			// for new entities now
			record.alive = false;
			record.entity = RespawnGone;
			record.dueMs = dueTime(respawnClassName(record), respawnRecordElite(record));
			changed = true;
			continue;
		}
		alive++;
	}

	// The random spawns of a sparse level (owner 21.10): one more record at a time up to the quota, those beyond it go
	const int quota = sparseQuota(area, respawnDifficulty());
	{
		unsigned used = 0;
		int count = 0;
		for(RespawnRecord & record : g_respawns) {
			if(record.area != area || record.key != RespawnRandomKey || record.drop) {
				continue;
			}
			if(record.slot >= quota && !record.alive) {
				record.drop = true;
				changed = true;
				continue;
			}
			count++;
			used |= 1u << std::min(record.slot, 31);
		}
		if(count < quota && alive < RespawnMaxAlivePerLevel && respawnExtrasAllowed()) {
			int slot = 0;
			while(used & (1u << slot)) {
				slot++;
			}
			RespawnRecord & random = g_respawns.emplace_back();
			random.area = area;
			random.key = RespawnRandomKey;
			random.entity = "none";
			random.classPath = "-";
			random.slot = slot;
			random.dueMs = gameNow + s64(Random::getf(RespawnSparseFirstMinMinutes, RespawnSparseFirstMaxMinutes) * 60000.f);
			LogInfo << "Respawn: random " << slot << " of area " << area << " (quota " << quota << ") at "
			        << random.dueMs / 1000 << " s";
			changed = true;
		}
	}

	// By index: the init scripts of a new one may kill and so add records (the reference is not used after the call)
	const int limit = respawnPointLimit(respawnPlayerLevel(), respawnDifficulty());
	bool extraAdded = false;
	for(size_t i = 0; i < g_respawns.size(); i++) {
		RespawnRecord & record = g_respawns[i];
		if(record.area != area || record.alive || record.dueMs > gameNow || record.drop) {
			continue;
		}
		if(record.key == RespawnRandomKey) {
			if(bringBackRandom(record, gameNow)) {
				changed = true;
				alive += g_respawns[i].alive ? 1 : 0;
			}
			continue;
		}
		if(record.slot > 0 && record.slot >= recordLimit(record, limit)) {
			// An extra beyond the count of now (a lower level or difficulty, a peaceful place): not kept
			record.drop = true;
			changed = true;
			continue;
		}
		if(bringBack(record, gameNow)) {
			changed = true;
			if(g_respawns[i].alive) {
				alive++;
				// One more at this point, up to the count of the level and difficulty (owner 21.10): one per check
				if(!extraAdded && alive < RespawnMaxAlivePerLevel && respawnExtrasAllowed()) {
					extraAdded = addExtra(i, limit, gameNow);
				}
			}
		}
	}

	const size_t before = g_respawns.size();
	g_respawns.erase(std::remove_if(g_respawns.begin(), g_respawns.end(), [](const RespawnRecord & record) {
		return record.drop;
	}), g_respawns.end());
	changed = changed || g_respawns.size() != before;

	if(changed) {
		storeRespawns();
	}

}


// Potion plants have their own queue, independent of creature respawning and its difficulty setting.
// area,current entity,class path,x,y,z,pitch,yaw,roll,due ms; due=-1 means growing in the world.
static constexpr std::string_view PlantsVariable = "$plants_3ds";

void plantOnHarvest(Entity & plant) {
	if(!portGameplay() || !(plant.ioflags & IO_ITEM) || plant.owner()
	   || plant.show != SHOW_FLAG_IN_SCENE) {
		return;
	}
	const std::string_view name = plant.className();
	if(name != "fern" && name != "medicinal_herb" && name != "waterlily"
	   && name != "snow_drop" && name != "morning_glory") {
		return;
	}
	std::string text(GETVarValueText(svar, PlantsVariable));
	std::string updated;
	bool found = false;
	for(std::string_view line : splitRespawnText(text, ';')) {
		if(line.empty()) {
			continue;
		}
		auto fields = splitRespawnText(line, ',');
		if(fields.size() == 10 && fields[1] == plant.idString()) {
			found = true;
			// Already taken into hand this harvest: an inventory insertion must not restart the timer.
			if(parseRespawnInteger(fields[9]) < 0) {
				line = line.substr(0, line.rfind(','));
				updated += std::string(line) + ',' + std::to_string(toMsi(g_gameTime.now()) + 3600000) + ';';
				continue;
			}
		}
		updated += std::string(line) + ';';
	}
	if(!found) {
		// Script-created loot, plants from shops and player-dropped items are not new growing points.
		if(plant.scriptload || plant.over_script.valid) {
			return;
		}
		updated += std::to_string(long(g_currentArea)) + ',' + plant.idString() + ',' + plant.classPath().string();
		for(float value : { plant.pos.x, plant.pos.y, plant.pos.z,
		                    plant.angle.getPitch(), plant.angle.getYaw(), plant.angle.getRoll() }) {
			updated += ',' + formatRespawnFloat(value);
		}
		updated += ',' + std::to_string(toMsi(g_gameTime.now()) + 3600000) + ';';
	}
	SETVarValueText(svar, PlantsVariable, std::move(updated));
}

void plantsOnLevelLoaded() {
	if(!portGameplay()) {
		return;
	}
	const std::string text(GETVarValueText(svar, PlantsVariable));
	std::string updated;
	for(std::string_view line : splitRespawnText(text, ';')) {
		if(line.empty()) {
			continue;
		}
		auto f = splitRespawnText(line, ',');
		if(f.size() == 10 && parseRespawnInteger(f[0]) == long(g_currentArea)
		   && parseRespawnInteger(f[9]) >= 0 && parseRespawnInteger(f[9]) <= toMsi(g_gameTime.now())) {
			Entity * old = entities.getById(f[1]);
			// Dropped or put back: it is still a world plant, don't duplicate it.
			Entity * grown = old && !old->owner() && old->show == SHOW_FLAG_IN_SCENE ? old : nullptr;
			if(!grown) {
				grown = AddItem(res::path::load(f[2]));
				if(grown) {
					SendInitScriptEvent(grown);
					grown->scriptload = 1;
					grown->pos = Vec3f(parseRespawnFloat(f[3]), parseRespawnFloat(f[4]), parseRespawnFloat(f[5]));
					grown->initpos = grown->pos;
					grown->angle = Anglef(parseRespawnFloat(f[6]), parseRespawnFloat(f[7]), parseRespawnFloat(f[8]));
					grown->show = SHOW_FLAG_IN_SCENE;
				}
			}
			if(grown) {
				updated += std::string(f[0]) + ',' + grown->idString();
				for(size_t i = 2; i < 9; i++) {
					updated += ',' + std::string(f[i]);
				}
				updated += ",-1;";
				continue;
			}
		}
		updated += std::string(line) + ';';
	}
	SETVarValueText(svar, PlantsVariable, std::move(updated));
}

