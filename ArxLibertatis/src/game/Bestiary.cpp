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

#include "game/Bestiary.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string_view>
#include <utility>

#include <boost/algorithm/string/predicate.hpp>

#include "animation/Animation.h"
#include "core/Core.h"
#include "core/PortGameplay.h"
#include "core/GameTime.h"
#include "core/Localisation.h"
#include "game/Camera.h"
#include "game/Entity.h"
#include "game/EntityManager.h"
#include "game/NPC.h"
#include "graphics/BaseGraphicsTypes.h"
#include "io/log/Logger.h"
#include "physics/Collisions.h"
#include "scene/Scene.h"
#include "script/Script.h"
#include "util/String.h"


/*
 * The entries are kept in one global text variable of the scripts: the globals go into every save ("globals" in the
 * save file, ChangeLevel.cpp) and come back on load, a new game clears them, no script of the game uses this name.
 * Entries are separated by ';', their fields by ',': name, class, wait animation, then the lowest experience, life,
 * armor, resist magic, resist poison and damage, kills, marks (bit 0 immortal, bit 1 quest, bit 2 the marks were
 * computed by this build: earlier builds OR-ed a wider quest test or wrote 0, their marks are computed again), then the
 * highest life, damage, experience, armor, resist magic and resist poison (added one after the other: a missing highest
 * value is the lowest one), the instance numbers of the NPCs recorded on the card joined by '.' (led by '*' when the card
 * also has NPCs of an earlier build not listed), the tweaks of its picture ("type:param1:param2" joined by '|', "?"
 * not known), the mesh when not the one of the class (USEMESH). Earlier builds read the fields they know and write the record back without the later ones. The save
 * lowercases text variables on load (loadScriptVariables), so everything is stored lowercase: the keys, class and
 * animation paths already are.
 */
static constexpr std::string_view BestiaryVariable = "$bestiary_3ds";

//! NPCs farther than this are not recorded by sight (they still are when fought)
static constexpr float BestiarySightDistance = 1000.f;

static std::vector<BestiaryEntry> g_bestiary;
//! The variable text g_bestiary was read from or written to: another text (a load, a new game) is read again
static std::string g_bestiaryText;

static std::string sanitizeField(std::string_view value) {
	std::string result = util::toLowercase(value);
	std::replace(result.begin(), result.end(), ',', '_');
	std::replace(result.begin(), result.end(), ';', '_');
	return result;
}

static std::vector<std::string_view> splitText(std::string_view text, char separator) {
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

static long parseLong(std::string_view value) {
	return std::strtol(std::string(value).c_str(), nullptr, 10);
}

static BestiaryEntry * findEntry(const BestiaryEntry & probe);

//! Adds what the NPCs of another record of the same card add: the ranges, kills; a mark stays only if both have it
static void mergeInto(BestiaryEntry & card, const BestiaryEntry & other) {
	card.xp.add(other.xp);
	card.life.add(other.life);
	card.armor.add(other.armor);
	card.resistMagic.add(other.resistMagic);
	card.resistPoison.add(other.resistPoison);
	card.damage.add(other.damage);
	card.kills += other.kills;
	card.immortal = card.immortal && other.immortal && card.kills == 0;
	card.quest = card.quest && other.quest;
	card.marksKnown = card.marksKnown && other.marksKnown;
	for(long id : other.contributors) {
		if(std::find(card.contributors.begin(), card.contributors.end(), id) == card.contributors.end()) {
			card.contributors.push_back(id);
		}
	}
	card.contributorsComplete = card.contributorsComplete && other.contributorsComplete;
	if(!card.tweaksKnown && other.tweaksKnown) {
		card.mesh = other.mesh;
		card.tweaks = other.tweaks;
		card.tweaksKnown = true;
	}
}

static BestiaryEntry snapshotEntity(const Entity & npc);
static bool isBestiaryCandidate(const Entity & entity);
static bool sameCard(const BestiaryEntry & a, const BestiaryEntry & b);

/*!
 * Marks of a record of an earlier build, from the NPCs of its card in the loaded level (all of them must have the mark,
 * none killed for immortal). With none loaded the card shows no marks until an NPC of it is recorded.
 */
static bool resolveMarks(BestiaryEntry & card) {
	
	bool found = false;
	bool immortal = card.kills == 0;
	bool quest = true;
	for(const Entity & entity : entities) {
		if(!isBestiaryCandidate(entity)) {
			continue;
		}
		const BestiaryEntry snapshot = snapshotEntity(entity);
		if(!sameCard(card, snapshot)) {
			continue;
		}
		found = true;
		immortal = immortal && snapshot.immortal;
		quest = quest && snapshot.quest;
	}
	
	card.marksKnown = found;
	card.immortal = found && immortal;
	card.quest = found && quest;
	return found;
}

static bool isInstanceRenamed(const Entity & npc) {
	return npc.over_script.data.find("setname") != std::string::npos;
}

static bool isSinglePoint(const BestiaryEntry & card) {
	for(const BestiaryRange * range : { &card.xp, &card.life, &card.armor, &card.resistMagic, &card.resistPoison,
	                                    &card.damage }) {
		if(range->min != range->max) {
			return false;
		}
	}
	return true;
}

/*!
 * The NPCs of the loaded level on the cards of earlier builds (no list of their NPCs) join the list of the card. A card
 * of an earlier build that none of them is on, recorded from one NPC only (every range one value), goes away when an
 * NPC of the loaded level renamed by its own script (SETNAME in the instance script: Kultar in the jail of level 1 is "A
 * man." until he gives his name) has exactly those stats and already has the card of its new name: the card was made
 * under the name before the renaming. Its kills go to the card of the new name.
 */
static bool resolveContributors() {
	
	bool changed = false;
	for(size_t i = 0; i < g_bestiary.size();) {
		
		BestiaryEntry & card = g_bestiary[i];
		if(card.contributorsComplete) {
			i++;
			continue;
		}
		
		const Entity * renamed = nullptr;
		BestiaryEntry * renamedCard = nullptr;
		for(const Entity & entity : entities) {
			if(!isBestiaryCandidate(entity)) {
				continue;
			}
			const BestiaryEntry snapshot = snapshotEntity(entity);
			if(snapshot.classPath != card.classPath) {
				continue;
			}
			const long id = long(entity.instance());
			if(sameCard(card, snapshot)) {
				if(std::find(card.contributors.begin(), card.contributors.end(), id) == card.contributors.end()) {
					card.contributors.push_back(id);
					changed = true;
				}
			} else if(!renamed && isInstanceRenamed(entity) && isSinglePoint(card)
			          && card.xp.min == snapshot.xp.min && card.life.min == snapshot.life.min
			          && card.armor.min == snapshot.armor.min && card.resistMagic.min == snapshot.resistMagic.min
			          && card.resistPoison.min == snapshot.resistPoison.min && card.damage.min == snapshot.damage.min) {
				BestiaryEntry * other = findEntry(snapshot);
				if(other && other != &card) {
					renamed = &entity;
					renamedCard = other;
				}
			}
		}
		
		if(card.contributors.empty() && renamed) {
			LogInfo << "Bestiary: dropping " << card.name << ", recorded from " << renamed->idString()
			        << " before it was renamed " << renamedCard->name;
			renamedCard->kills += card.kills;
			renamedCard->immortal = renamedCard->immortal && renamedCard->kills == 0;
			g_bestiary.erase(g_bestiary.begin() + std::ptrdiff_t(i));
			changed = true;
			continue;
		}
		
		i++;
	}
	
	return changed;
}

static void storeBestiary();

static void syncBestiary() {

	std::string_view text = GETVarValueText(svar, BestiaryVariable);
	if(text == g_bestiaryText) {
		return;
	}

	g_bestiaryText = text;
	g_bestiary.clear();
	if(text.empty()) {
		return;
	}

	for(std::string_view record : splitText(text, ';')) {
		std::vector<std::string_view> fields = splitText(record, ',');
		if(fields.size() < 10 || fields[0].empty()) {
			if(!record.empty()) {
				LogWarning << "Bestiary: ignoring the malformed entry \"" << record << '"';
			}
			continue;
		}
		BestiaryEntry entry;
		entry.name = fields[0];
		entry.classPath = fields[1];
		entry.idleAnim = fields[2];
		entry.xp.set(parseLong(fields[3]));
		entry.life.set(parseLong(fields[4]));
		entry.armor.set(parseLong(fields[5]));
		entry.resistMagic.set(parseLong(fields[6]));
		entry.resistPoison.set(parseLong(fields[7]));
		entry.damage.set(parseLong(fields[8]));
		entry.kills = parseLong(fields[9]);
		// The later fields: the marks, then the highest values (missing: none, one value)
		const long marks = fields.size() > 10 ? parseLong(fields[10]) : 0;
		entry.immortal = (marks & 1) != 0;
		entry.quest = (marks & 2) != 0;
		entry.marksKnown = (marks & 4) != 0;
		BestiaryRange * const highest[] = { &entry.life, &entry.damage, &entry.xp, &entry.armor, &entry.resistMagic,
		                                    &entry.resistPoison };
		for(size_t i = 0; i < std::size(highest) && 11 + i < fields.size(); i++) {
			highest[i]->max = std::max(highest[i]->min, parseLong(fields[11 + i]));
		}
		// The NPCs of the card and the tweaks of its picture: not known for the records of earlier builds
		entry.contributorsComplete = fields.size() > 17 && (fields[17].empty() || fields[17][0] != '*');
		if(fields.size() > 17) {
			std::string_view ids = fields[17];
			if(!ids.empty() && ids[0] == '*') {
				ids.remove_prefix(1);
			}
			for(std::string_view id : splitText(ids, '.')) {
				if(!id.empty()) {
					entry.contributors.push_back(parseLong(id));
				}
			}
		}
		entry.tweaksKnown = fields.size() > 19 && fields[18] != "?";
		if(entry.tweaksKnown) {
			entry.tweaks = fields[18];
			entry.mesh = fields[19];
		}
		// Records of one card written by earlier builds (one per set of stats) are merged into one with the ranges
		if(BestiaryEntry * same = findEntry(entry)) {
			mergeInto(*same, entry);
			continue;
		}
		g_bestiary.push_back(std::move(entry));
	}

	bool resolved = false;
	for(BestiaryEntry & entry : g_bestiary) {
		if(!entry.marksKnown) {
			resolved = resolveMarks(entry) || resolved;
		}
	}
	resolved = resolveContributors() || resolved;
	if(resolved) {
		storeBestiary();
	}

}

static void storeBestiary() {

	std::string text;
	for(const BestiaryEntry & entry : g_bestiary) {
		if(!text.empty()) {
			text += ';';
		}
		text += entry.name;
		text += ',';
		text += entry.classPath;
		text += ',';
		text += entry.idleAnim;
		for(long value : { entry.xp.min, entry.life.min, entry.armor.min, entry.resistMagic.min, entry.resistPoison.min,
		                   entry.damage.min, entry.kills,
		                   long(entry.immortal ? 1 : 0) | long(entry.quest ? 2 : 0) | long(entry.marksKnown ? 4 : 0),
		                   entry.life.max, entry.damage.max, entry.xp.max, entry.armor.max, entry.resistMagic.max,
		                   entry.resistPoison.max }) {
			text += ',';
			text += std::to_string(value);
		}
		text += ',';
		if(!entry.contributorsComplete) {
			text += '*';
		}
		for(size_t i = 0; i < entry.contributors.size(); i++) {
			if(i != 0) {
				text += '.';
			}
			text += std::to_string(entry.contributors[i]);
		}
		text += ',';
		text += entry.tweaksKnown ? std::string_view(entry.tweaks) : std::string_view("?");
		text += ',';
		text += entry.mesh;
	}

	g_bestiaryText = text;
	SETVarValueText(svar, BestiaryVariable, std::move(text));

}

void resetBestiaryCache() {
	g_bestiary.clear();
	g_bestiaryText.clear();
}

const std::vector<BestiaryEntry> & bestiaryEntries() {
	syncBestiary();
	return g_bestiary;
}

//! The name the game shows for this localisation key (the key itself if it has no text)
static std::string shownName(std::string_view key) {
	std::string name(getLocalised(key, key));
	if(name.empty()) {
		name = key;
	}
	return name;
}

std::string bestiaryDisplayName(const BestiaryEntry & entry) {
	
	// The cards of other classes with the same shown name are numbered in the order they were met: "Guard", "Guard (2)"
	const std::string name = shownName(entry.name);
	size_t number = 0;
	size_t count = 0;
	for(const BestiaryEntry & other : g_bestiary) {
		if(other.name == entry.name || shownName(other.name) == name) {
			count++;
			if(&other == &entry) {
				number = count;
			}
		}
	}
	
	return number > 1 ? name + " (" + std::to_string(number) + ")" : name;
}

//! Which NPCs go into the bestiary (owner: all of them, people and animals too): not the player nor service entities
static bool isBestiaryCandidate(const Entity & entity) {
	
	if(!portGameplay() || !(entity.ioflags & IO_NPC) || !entity._npcdata || entity == *entities.player()) {
		return false;
	}
	
	return !(entity.ioflags & (IO_CAMERA | IO_MARKER));
}

static bool isScriptSpace(char c) {
	return std::isspace(static_cast<unsigned char>(c)) != 0;
}

/*!
 * Whether the script (the lowercase text of loadScript) adds a quest or gives a quest item. The QUEST command adds any
 * text to the quest book: the jail warder and other goblins of level 1 add the tutorial hints ([system_tutorial_4_new],
 * [tutorial_stealth]...) and one goblin its description, that are no quests. Polsius, the goblin in the jail cell of
 * level 1, gives no quest entry but the signed form (quest_item/signed_form). In the game data this is about 20
 * instance scripts and no class script.
 */
static bool hasQuestCommand(const EERIE_SCRIPT & script) {
	
	const std::string & text = script.data;
	
	for(size_t pos = text.find("quest"); pos != std::string::npos; pos = text.find("quest", pos + 5)) {
		if((pos != 0 && !isScriptSpace(text[pos - 1]) && text[pos - 1] != '{')
		   || pos + 5 >= text.size() || !isScriptSpace(text[pos + 5])) {
			continue;
		}
		size_t key = pos + 5;
		while(key < text.size() && isScriptSpace(text[key])) {
			key++;
		}
		if(key >= text.size() || text[key] != '[') {
			continue;
		}
		const std::string_view entry = std::string_view(text).substr(key + 1, text.find(']', key) - key - 1);
		if(!boost::starts_with(entry, "tutorial") && !boost::starts_with(entry, "system_tutorial")
		   && !boost::starts_with(entry, "description_")) {
			return true;
		}
	}
	
	for(size_t pos = text.find("playeradd"); pos != std::string::npos; pos = text.find("playeradd", pos + 9)) {
		const size_t end = text.find('\n', pos);
		if(std::string_view(text).substr(pos, end == std::string::npos ? std::string::npos : end - pos).find("quest_item")
		   != std::string_view::npos) {
			return true;
		}
	}
	
	return false;
}

bool hasQuestScript(const Entity & entity) {
	return hasQuestCommand(entity.script) || hasQuestCommand(entity.over_script);
}

//! The card this NPC would get: the name the game shows (its localisation key, the class name if none), its class and stats
static BestiaryEntry snapshotEntity(const Entity & npc) {
	
	const IO_NPCDATA & data = *npc._npcdata;
	BestiaryEntry entry;
	entry.name = sanitizeField(npc.locname.empty() ? std::string_view(npc.className()) : std::string_view(npc.locname));
	entry.classPath = sanitizeField(npc.classPath().string());
	if(const ANIM_HANDLE * wait = npc.anims[ANIM_WAIT]) {
		entry.idleAnim = sanitizeField(wait->path.string());
	}
	entry.xp.set(data.xpvalue);
	entry.life.set(std::lround(data.lifePool.max));
	entry.armor.set(std::lround(data.armor_class));
	entry.resistMagic.set(long(data.resist_magic));
	entry.resistPoison.set(long(data.resist_poison));
	entry.damage.set(std::lround(data.damages));
	entry.immortal = (npc.ioflags & IO_INVULNERABILITY) != 0;
	entry.quest = hasQuestScript(npc);
	entry.contributors.push_back(long(npc.instance()));
	// The mesh of USEMESH (in "on load" of the instance scripts: goblin lords, priests, women, mummies...), unless it is
	// the one of the class, and the other tweaks in the order they were done
	if(!npc.usemesh.empty() && npc.usemesh != npc.classPath() + ".teo") {
		entry.mesh = sanitizeField(npc.usemesh.string());
	}
	for(const TWEAK_INFO & tweak : npc.tweaks) {
		if(tweak.type == TWEAK_TYPE_ICON || tweak.type == TWEAK_TYPE_MESH) {
			continue;
		}
		if(!entry.tweaks.empty()) {
			entry.tweaks += '|';
		}
		entry.tweaks += std::to_string(u32(tweak.type));
		for(const res::path * param : { &tweak.param1, &tweak.param2 }) {
			std::string value = sanitizeField(param->string());
			std::replace(value.begin(), value.end(), '|', '_');
			std::replace(value.begin(), value.end(), ':', '_');
			entry.tweaks += ':';
			entry.tweaks += value;
		}
	}
	
	return entry;
}

std::vector<TWEAK_INFO> bestiaryTweaks(const BestiaryEntry & entry) {
	
	std::vector<TWEAK_INFO> tweaks;
	if(entry.tweaks.empty()) {
		return tweaks;
	}
	
	for(std::string_view item : splitText(entry.tweaks, '|')) {
		const std::vector<std::string_view> parts = splitText(item, ':');
		if(parts.size() != 3) {
			continue;
		}
		TWEAK_INFO & tweak = tweaks.emplace_back();
		tweak.type = TweakType::load(TweakType::Type(parseLong(parts[0])));
		tweak.param1 = res::path::load(std::string(parts[1]));
		tweak.param2 = res::path::load(std::string(parts[2]));
	}
	
	return tweaks;
}

//! Whether two records are one card: same class, and same name key or another key the game shows with the same text
static bool sameLook(const BestiaryEntry & a, const BestiaryEntry & b) {
	return a.mesh == b.mesh || !a.tweaksKnown || !b.tweaksKnown;
}

static bool sameCard(const BestiaryEntry & a, const BestiaryEntry & b) {
	return a.classPath == b.classPath && sameLook(a, b) && (a.name == b.name || shownName(a.name) == shownName(b.name));
}

//! The card of this class, mesh and name (same key, or another key the game shows with the same text), if any; a card
//! of an earlier build (mesh not known) only if none has the mesh
static BestiaryEntry * findEntry(const BestiaryEntry & probe) {
	
	std::string shown;
	BestiaryEntry * unknownLook = nullptr;
	for(BestiaryEntry & entry : g_bestiary) {
		if(entry.classPath != probe.classPath || !sameLook(entry, probe)) {
			continue;
		}
		if(!entry.tweaksKnown && probe.tweaksKnown) {
			if(!unknownLook && (entry.name == probe.name || shownName(entry.name) == shownName(probe.name))) {
				unknownLook = &entry;
			}
			continue;
		}
		if(entry.name == probe.name) {
			return &entry;
		}
		if(shown.empty()) {
			shown = shownName(probe.name);
		}
		if(shownName(entry.name) == shown) {
			return &entry;
		}
	}
	
	return unknownLook;
}

//! Whether the NPC adds nothing to its card: its stats are within the ranges, it has the marks the card has
static bool coveredBy(const BestiaryEntry & card, const BestiaryEntry & snapshot) {
	return card.xp.contains(snapshot.xp) && card.life.contains(snapshot.life) && card.armor.contains(snapshot.armor)
	       && card.resistMagic.contains(snapshot.resistMagic) && card.resistPoison.contains(snapshot.resistPoison)
	       && card.damage.contains(snapshot.damage) && card.marksKnown
	       && (!card.immortal || snapshot.immortal) && (!card.quest || snapshot.quest);
}

static bool hasContributor(const BestiaryEntry & card, long id) {
	return std::find(card.contributors.begin(), card.contributors.end(), id) != card.contributors.end();
}

static BestiaryEntry * recordEntity(Entity & npc, bool hurtByPlayer) {
	
	if(!isBestiaryCandidate(npc)) {
		return nullptr;
	}
	
	syncBestiary();
	
	BestiaryEntry entry = snapshotEntity(npc);
	if(hurtByPlayer) {
		entry.immortal = false;
	}
	
	// An NPC recorded under another name of its class (renamed by its script since) leaves that card; a card left with
	// no NPC goes away, its kills go with the NPC
	const long id = long(npc.instance());
	bool changed = false;
	long movedKills = 0;
	for(size_t i = 0; i < g_bestiary.size();) {
		BestiaryEntry & card = g_bestiary[i];
		if(card.classPath == entry.classPath && !sameCard(card, entry) && hasContributor(card, id)) {
			card.contributors.erase(std::find(card.contributors.begin(), card.contributors.end(), id));
			changed = true;
			if(card.contributors.empty() && card.contributorsComplete) {
				LogInfo << "Bestiary: " << npc.idString() << " renamed from " << card.name << " to " << entry.name;
				movedKills += card.kills;
				g_bestiary.erase(g_bestiary.begin() + std::ptrdiff_t(i));
				continue;
			}
		}
		i++;
	}
	
	if(BestiaryEntry * known = findEntry(entry)) {
		// The stats widen the ranges of the card; a mark stays only while every NPC recorded on the card has it (a
		// quest goblin does not mark the card of the ordinary ones), marks of an earlier build are taken from this NPC
		known->kills += movedKills;
		if(!known->marksKnown) {
			known->immortal = entry.immortal && known->kills == 0;
			known->quest = entry.quest;
			known->marksKnown = true;
			mergeInto(*known, entry);
			changed = true;
		} else if(!coveredBy(*known, entry) || !hasContributor(*known, id) || !known->tweaksKnown || movedKills != 0) {
			mergeInto(*known, entry); // a snapshot has no kills
			changed = true;
		}
		if(changed) {
			storeBestiary();
		}
		return known;
	}
	
	LogInfo << "Bestiary: met " << entry.name << " (" << npc.idString() << ", life " << entry.life.min << ", armor "
	        << entry.armor.min << ')';
	
	entry.kills = movedKills;
	entry.immortal = entry.immortal && movedKills == 0;
	g_bestiary.push_back(std::move(entry));
	storeBestiary();
	
	return &g_bestiary.back();
}

void bestiaryEncounter(Entity & npc, bool hurtByPlayer) {
	recordEntity(npc, hurtByPlayer);
}

void bestiaryKilled(Entity & npc) {
	if(BestiaryEntry * entry = recordEntity(npc, true)) {
		entry->kills++;
		storeBestiary();
	}
}

void bestiaryUpdate() {

	if(!portGameplay() || !g_camera) {
		return;
	}

	// A few times a second is enough to notice a creature coming into view
	static PlatformInstant lastCheck = 0;
	const PlatformInstant now = g_platformTime.frameStart();
	if(now - lastCheck < 250ms && now >= lastCheck) {
		return;
	}
	lastCheck = now;

	syncBestiary();

	for(Entity & entity : entities) {

		if(!isBestiaryCandidate(entity) || !(entity.gameFlags & GFLAG_ISINTREATZONE)
		   || entity.show != SHOW_FLAG_IN_SCENE || entity.invisibility > 0.9f) {
			continue;
		}

		if(fartherThan(entity.pos, player.pos, BestiarySightDistance)) {
			continue;
		}

		// A known card is looked at again only for what this NPC would add to it: stats out of its ranges, a mark it lacks,
		const BestiaryEntry snapshot = snapshotEntity(entity);
		// or the NPC is not on its list yet (renamed since it was recorded under another name), or the tweaks of the
		// picture are not known
		if(const BestiaryEntry * known = findEntry(snapshot)) {
			if(coveredBy(*known, snapshot) && known->tweaksKnown && hasContributor(*known, long(entity.instance()))) {
				continue;
			}
		}

		// In the view of the camera (frustum and portals), with no wall between the eye and the middle of the body
		const float height = std::abs(entity.physics.cyl.height);
		Sphere sphere;
		sphere.origin = entity.pos + Vec3f(0.f, -height * 0.5f, 0.f);
		sphere.radius = std::max(entity.physics.cyl.radius, height * 0.5f);
		if(!VisibleSphere(sphere)) {
			continue;
		}
		Vec3f hit;
		if(!IO_Visible(g_camera->m_pos, sphere.origin, &hit)) {
			continue;
		}

		recordEntity(entity, false);

	}

}
