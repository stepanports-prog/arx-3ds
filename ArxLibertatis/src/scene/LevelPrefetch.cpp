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

#include "scene/LevelPrefetch.h"

#if ARX_HAVE_3DS

#include <algorithm>
#include <cctype>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include <boost/algorithm/string/predicate.hpp>

#include "animation/Animation.h"
#include "game/Entity.h"
#include "game/EntityId.h"
#include "game/EntityManager.h"
#include "graphics/data/TextureContainer.h"
#include "io/SaveBlock.h"
#include "io/resource/PakReader.h"
#include "scene/LevelFormat.h"
#include "scene/LoadLevel.h"
#include "scene/SaveFormat.h"
#include "script/Script.h"
#include "util/AlignedCopy.h"
#include "util/String.h"

namespace {

const char * const PREFETCH_DEFAULT_ICON = "graph/interface/misc/default[icon]";

//! The files that a stage of the level load is about to read, in the order it reads them
class PrefetchList {
	
	std::vector<res::path> m_files;
	std::map<res::path, bool> m_textures; //!< Textures are loaded once by name: whether each one has a file
	std::set<res::path> m_animations; //!< Animations are loaded once by path
	
	//! Add what the command at words[i] of a script line reads, \return the index of its last word
	size_t addScriptCommand(const std::vector<std::string_view> & words, size_t i, bool npc);
	
public:
	
	//! Add the image file of a texture unless it is loaded already, \return false if there is no such texture
	bool addTexture(const res::path & name);
	
	//! Add an animation file and its alternatives like EERIE_ANIMMANAGER_Load_NoWarning() reads them
	void addAnimation(const res::path & path);
	
	/*!
	 * Add what AddInteractive() reads for a new entity of a class: script, mesh and inventory icon.
	 * \return the class path of the new entity (AddItem() renames gold coins), empty if none is created
	 */
	res::path addInteractive(const res::path & classPath);
	
	//! Add what LoadInter_Ex() reads for an entity placed in a level file
	void addLevelEntity(const res::path & classPath, EntityInstance instance);
	
	/*!
	 * Add what ARX_CHANGELEVEL_Pop_IO() reads for an entity from its save block: what LoadInter_Ex() reads
	 * and the animations of the entity.
	 * \param area the level the entity must be saved in to be loaded, none for the items of the player
	 */
	void addSavedEntity(std::string_view block, EntityInstance instance, AreaId area);
	
	//! Add what the loadanim, inventory add and setweapon commands in a script read
	void addScript(std::string_view script, bool npc);
	
	void prefetch() const {
		g_resources->prefetch(m_files);
	}
	
};

bool PrefetchList::addTexture(const res::path & name) {
	
	if(auto it = m_textures.find(name); it != m_textures.end()) {
		return it->second;
	}
	
	if(TextureContainer::Find(name)) {
		m_textures.emplace(name, true);
		return true;
	}
	
	res::path file = TextureContainer::findFile(name);
	bool found = !file.empty();
	m_textures.emplace(name, found);
	if(found) {
		m_files.push_back(std::move(file));
	}
	
	return found;
}

void PrefetchList::addAnimation(const res::path & path) {
	
	if(!m_animations.insert(path).second || EERIE_ANIMMANAGER_IsLoaded(path) || !g_resources->getFile(path)) {
		return;
	}
	
	m_files.push_back(path);
	
	// Then <name>2.tea, <name>3.tea, ... until one is missing
	for(size_t index = 2; ; index++) {
		res::path altpath = path;
		altpath.append_basename(std::to_string(index));
		if(!g_resources->getFile(altpath)) {
			break;
		}
		m_files.push_back(std::move(altpath));
	}
}

res::path PrefetchList::addInteractive(const res::path & classPath) {
	
	// The same tests in the same order as AddInteractive()
	std::string_view classString = classPath.string();
	bool item = boost::contains(classString, "items");
	bool npc = !item && boost::contains(classString, "npc");
	bool fix = !item && !npc && boost::contains(classString, "fix");
	if(!item && !npc && !fix && !boost::contains(classString, "camera") && !boost::contains(classString, "marker")) {
		return res::path();
	}
	
	// AddItem() turns gold coins into the gold_coin class (shared mesh and icon), movable items get no icon
	res::path path = classPath;
	bool gold = false;
	bool movable = false;
	if(item) {
		if(boost::starts_with(path.filename(), "gold_coin")) {
			path.up() /= "gold_coin";
			gold = true;
		}
		if(boost::contains(path.string(), "movable")) {
			gold = false;
			movable = true;
		}
	}
	
	// Nothing is created without any of these; the mesh is read by ARX_FTL_Load()
	res::path script = path + ".asl";
	res::path object = path + ".teo";
	res::path mesh = (res::path("game") / object).set_ext("ftl");
	if(!g_resources->getFile(mesh) && !g_resources->getFile(object) && !g_resources->getFile(script)) {
		return res::path();
	}
	
	m_files.push_back(script);
	
	// Gold coins share a mesh, cameras and markers use a built-in one
	if((item && !gold) || npc || fix) {
		m_files.push_back(mesh);
	}
	
	// Items have their own icon or else the default one, fixed entities always the default one
	if(item && !gold && !movable) {
		if(!addTexture(path + "[icon]")) {
			addTexture(PREFETCH_DEFAULT_ICON);
		}
	} else if(fix) {
		addTexture(PREFETCH_DEFAULT_ICON);
	}
	
	return path;
}

void PrefetchList::addLevelEntity(const res::path & classPath, EntityInstance instance) {
	
	if(entities.getById(EntityId(classPath, instance))) {
		// LoadInter_Ex() keeps the existing entity
		return;
	}
	
	res::path path = addInteractive(classPath);
	if(path.empty()) {
		return;
	}
	
	// The instance script that LoadInter_Ex() loads from Entity::instancePath() if there is one
	res::path overScript = path.parent() / EntityId(path, instance).string() / (std::string(path.filename()) + ".asl");
	if(g_resources->getFile(overScript)) {
		m_files.push_back(std::move(overScript));
	}
}

void PrefetchList::addSavedEntity(std::string_view block, EntityInstance instance, AreaId area) {
	
	if(block.size() < sizeof(ARX_CHANGELEVEL_IO_SAVE)) {
		return;
	}
	
	// Too large for the stack
	size_t pos = 0;
	const auto ioSave = std::make_unique<const util::AlignedCopy<ARX_CHANGELEVEL_IO_SAVE>>(block.data(), pos);
	const ARX_CHANGELEVEL_IO_SAVE & ais = **ioSave;
	
	// The saved entities that ARX_CHANGELEVEL_Pop_IO() does not create
	if(ais.version != ARX_GAMESAVE_VERSION || (ais.ioflags & IO_NOSAVE)
	   || ais.show == SAVED_SHOW_FLAG_DESTROYED || ais.show == SAVED_SHOW_FLAG_KILLED
	   || (area && AreaId(ais.level) != area)) {
		return;
	}
	
	// The class path, cut down to graph/... for the absolute paths of old saves like ARX_CHANGELEVEL_Pop_IO()
	std::string path(util::loadString(ais.filename));
	if((!path.empty() && path[0] == '\\')
	   || (path.length() >= 3 && std::isalpha(static_cast<unsigned char>(path[0])) && path[1] == ':'
	       && path[2] == '\\')) {
		util::makeLowercase(path);
		size_t graphPos = path.find("graph");
		if(graphPos != std::string::npos) {
			path = path.substr(graphPos);
		}
	}
	addLevelEntity(res::path::load(path).remove_ext(), instance);
	
	// The saved animations, missing ones replaced by those of the same name for NPCs or fixed entities
	const char * fallbackDir = (ais.ioflags & IO_NPC) ? "graph/obj3d/anims/npc" : "graph/obj3d/anims/fix_inter";
	for(const auto & anim : ais.anims) {
		if(anim[0] == '\0') {
			continue;
		}
		res::path animPath = res::path::load(util::loadString(anim));
		if(!EERIE_ANIMMANAGER_IsLoaded(animPath) && !g_resources->getFile(animPath)) {
			animPath = res::path(fallbackDir) / animPath.filename();
		}
		addAnimation(animPath);
	}
}

bool isScriptWhitespace(char c) {
	// As in script::Context
	return static_cast<unsigned char>(c) <= 32 || c == '(' || c == ')';
}

/*!
 * Split one line of a script into words like script::Context::getWord() does, without expanding
 * variables: "quoted" words, // comments until the end of the line.
 */
void splitScriptLine(std::string_view line, std::vector<std::string_view> & words) {
	
	words.clear();
	
	size_t pos = 0;
	while(pos < line.size()) {
		if(isScriptWhitespace(line[pos])) {
			pos++;
		} else if(line[pos] == '"') {
			size_t end = std::min(line.find('"', pos + 1), line.size());
			words.push_back(line.substr(pos + 1, end - pos - 1));
			pos = end + 1;
		} else if(line.compare(pos, 2, "//") == 0) {
			break;
		} else {
			size_t start = pos;
			while(pos < line.size() && !isScriptWhitespace(line[pos]) && line[pos] != '"'
			      && line.compare(pos, 2, "//") != 0) {
				pos++;
			}
			words.push_back(line.substr(start, pos - start));
		}
	}
}

//! A word that is a file name as it stands: no ~variable~ to expand
bool isLiteralWord(std::string_view word) {
	return !word.empty() && word.find('~') == std::string_view::npos;
}

void PrefetchList::addScript(std::string_view script, bool npc) {
	
	std::vector<std::string_view> words;
	
	for(size_t lineStart = 0; lineStart < script.size(); ) {
		size_t lineEnd = std::min(script.find('\n', lineStart), script.size());
		splitScriptLine(script.substr(lineStart, lineEnd - lineStart), words);
		lineStart = lineEnd + 1;
		for(size_t i = 0; i < words.size(); i++) {
			i = addScriptCommand(words, i, npc);
		}
	}
}

size_t PrefetchList::addScriptCommand(const std::vector<std::string_view> & words, size_t i, bool npc) {
	
	std::string_view command = words[i];
	
	size_t arg = i + 1;
	std::string_view flags;
	if(arg < words.size() && !words[arg].empty() && words[arg][0] == '-') {
		flags = words[arg++];
	}
	
	if(boost::iequals(command, "loadanim")) {
		// loadanim [-p] <slot> <file>: the NPC animations for the player and NPCs (LoadAnimCommand)
		if(arg + 1 < words.size() && isLiteralWord(words[arg + 1])) {
			res::path file = res::path::load(words[arg + 1]);
			if(file != "none") {
				bool npcAnimation = npc || flags.find('p') != std::string_view::npos;
				const char * dir = npcAnimation ? "graph/obj3d/anims/npc" : "graph/obj3d/anims/fix_inter";
				addAnimation((dir / file).set_ext("tea"));
			}
		}
		return arg + 1;
	}
	
	if(boost::iequals(command, "inventory") && i + 2 < words.size()) {
		// inventory add|addmulti|playeradd|playeraddmulti <item>, underscores ignored (InventoryCommand)
		std::string subcommand(words[i + 1]);
		subcommand.erase(std::remove(subcommand.begin(), subcommand.end(), '_'), subcommand.end());
		if((boost::iequals(subcommand, "add") || boost::iequals(subcommand, "addmulti")
		    || boost::iequals(subcommand, "playeradd") || boost::iequals(subcommand, "playeraddmulti"))
		   && isLiteralWord(words[i + 2])) {
			addInteractive("graph/obj3d/interactive/items" / res::path::load(words[i + 2]));
		}
		return i + 2;
	}
	
	if(npc && boost::iequals(command, "setweapon")) {
		// setweapon [-h] <item>, NPCs only (Prepare_SetWeapon)
		if(arg < words.size() && isLiteralWord(words[arg])) {
			res::path weapon = res::path::load(words[arg]);
			addInteractive("graph/obj3d/interactive/items/weapons" / weapon / weapon);
		}
		return arg;
	}
	
	return i;
}

} // anonymous namespace

void prefetchSceneTextures(const std::vector<res::path> & textureNames) {
	
	PrefetchList list;
	
	for(const res::path & name : textureNames) {
		list.addTexture(name);
	}
	
	list.prefetch();
}

void prefetchLevelEntities(const DANAE_LS_INTER * inters, size_t count) {
	
	PrefetchList list;
	
	for(size_t i = 0; i < count; i++) {
		list.addLevelEntity(getLevelEntityClassPath(inters[i]), inters[i].ident);
	}
	
	list.prefetch();
}

void prefetchScriptResources() {
	
	PrefetchList list;
	
	for(Entity & entity : entities) {
		
		if(entity.scriptload) {
			// ARX_SCRIPT_ResetAll() sends no init events to these
			continue;
		}
		
		bool npc = &entity == entities.player() || (entity.ioflags & IO_NPC);
		if(entity.script.valid) {
			list.addScript(entity.script.data, npc);
		}
		if(entity.over_script.valid) {
			list.addScript(entity.over_script.data, npc);
		}
	}
	
	list.prefetch();
}

/*!
 * Collect what ARX_CHANGELEVEL_Pop_Player() loads: the animations of the player, and the entities that it
 * restores with convertToValidIO() - the dragged entity, the inventory, the torch and the equipment - added
 * to ids and instances unless they are loaded or listed already. Reads the player block with peek().
 */
static void collectSavedPlayer(SaveBlock & save, std::vector<std::string> & ids,
                               std::vector<EntityInstance> & instances, std::vector<res::path> & playerAnimations) {
	
	std::string block = save.peek("player");
	if(block.size() < sizeof(ARX_CHANGELEVEL_PLAYER)) {
		return;
	}
	
	size_t pos = 0;
	const auto playerSave = std::make_unique<const util::AlignedCopy<ARX_CHANGELEVEL_PLAYER>>(block.data(), pos);
	const ARX_CHANGELEVEL_PLAYER & asp = **playerSave;
	for(const auto & anim : asp.anims) {
		if(anim[0] != '\0') {
			playerAnimations.push_back(res::path::load(util::loadString(anim)));
		}
	}
	auto addItem = [&ids, &instances](const auto & idString) {
		std::string id = util::toLowercase(util::loadString(idString));
		if(id.empty() || id == "none" || id == "player_-001" || entities.getById(id)
		   || std::find(ids.begin(), ids.end(), id) != ids.end()) {
			return;
		}
		instances.push_back(EntityId(id).instance());
		ids.push_back(std::move(id));
	};
	addItem(asp.draggedEntity);
	for(const auto & bag : asp.id_inventory) {
		for(const auto & column : bag) {
			for(const auto & slot : column) {
				addItem(slot);
			}
		}
	}
	addItem(asp.curtorch);
	for(const auto & item : asp.equiped) {
		addItem(item);
	}
}

/*!
 * Prefetch the blocks of the listed entities and of the player, then what loading them reads: the first
 * levelEntities entities are those of the level (only restored in that area), the rest those of the player.
 */
static void prefetchSavedBlocks(SaveBlock & save, const std::vector<std::string> & ids,
                                const std::vector<EntityInstance> & instances, size_t levelEntities, AreaId area,
                                const std::vector<res::path> & playerAnimations) {
	
	std::vector<std::string> blocks = ids;
	blocks.emplace_back("player");
	save.prefetch(blocks);
	
	// Each block is decompressed here and again when it is loaded: much cheaper than another read
	PrefetchList list;
	for(size_t i = 0; i < levelEntities; i++) {
		list.addSavedEntity(save.peek(ids[i]), instances[i], area);
	}
	for(const res::path & animation : playerAnimations) {
		list.addAnimation(animation);
	}
	for(size_t i = levelEntities; i < ids.size(); i++) {
		list.addSavedEntity(save.peek(ids[i]), instances[i], AreaId());
	}
	
	list.prefetch();
}

void prefetchSavedEntities(SaveBlock & save, std::string_view levelIndex, AreaId area) {
	
	// The entities listed in the index of the level that ARX_CHANGELEVEL_PopAllIO() loads, in its order
	std::vector<std::string> ids;
	std::vector<EntityInstance> instances;
	if(levelIndex.size() >= sizeof(ARX_CHANGELEVEL_INDEX)) {
		size_t pos = 0;
		const util::AlignedCopy<ARX_CHANGELEVEL_INDEX> asi(levelIndex.data(), pos);
		size_t count = std::min(size_t(std::max(asi->nb_inter, s32(0))),
		                        (levelIndex.size() - pos) / sizeof(ARX_CHANGELEVEL_IO_INDEX));
		for(size_t i = 0; i < count; i++) {
			const util::AlignedCopy<ARX_CHANGELEVEL_IO_INDEX> entry(levelIndex.data(), pos);
			std::string id = EntityId(res::path::load(util::loadString(entry->filename)).basename(),
			                          entry->ident).string();
			if(!entities.getById(id)) {
				ids.push_back(std::move(id));
				instances.push_back(entry->ident);
			}
		}
	}
	size_t levelEntities = ids.size();
	
	/*
	 * Then the animations of the player and the entities that ARX_CHANGELEVEL_Pop_Player() loads with
	 * convertToValidIO(): the dragged entity, the inventory, the torch and the equipment. The player block
	 * is read before the prefetch so that the blocks of these entities can be prefetched along.
	 */
	std::vector<res::path> playerAnimations;
	collectSavedPlayer(save, ids, instances, playerAnimations);
	
	prefetchSavedBlocks(save, ids, instances, levelEntities, area, playerAnimations);
}

void prefetchSavedPlayer(SaveBlock & save) {
	
	std::vector<std::string> ids;
	std::vector<EntityInstance> instances;
	std::vector<res::path> playerAnimations;
	collectSavedPlayer(save, ids, instances, playerAnimations);
	
	prefetchSavedBlocks(save, ids, instances, 0, AreaId(), playerAnimations);
}

#endif // ARX_HAVE_3DS
