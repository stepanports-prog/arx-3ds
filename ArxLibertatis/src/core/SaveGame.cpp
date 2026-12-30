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

#include "io/SaveBlock.h"
#include "platform/SaveTiming.h"
#include "core/SaveGame.h"

#include <sstream>
#include <iomanip>
#include <algorithm>

#include "Configure.h"

#include "core/Config.h"
#include "io/fs/Filesystem.h"
#include "io/fs/SystemPaths.h"
#include "io/log/Logger.h"
#include "io/resource/PakReader.h"
#include "scene/ChangeLevel.h"

const fs::path SAVEGAME_NAME = "gsave.sav";

namespace {

const fs::path SAVEGAME_DIR = "save";
const fs::path SAVEGAME_THUMBNAIL = "gsave.bmp";
constexpr const std::string_view QUICKSAVE_ID = "ARX_QUICK_ARX";
//! Internal name of the autosave slot, shown localised in the save lists (SaveSlotWidget)
constexpr const std::string_view AUTOSAVE_ID = "ARX_AUTO_3DS";

enum SaveGameChange {
	SaveGameRemoved,
	SaveGameUnchanged,
	SaveGameChanged
};

int saveTimeCompare(const SaveGame & a, const SaveGame & b) {
	return (a.stime > b.stime);
}

} // anonymous namespace

SaveGameList savegames;

void SaveGameList::update(bool verbose) {
	
	LogDebug("SaveGameList::update()");
	
	size_t old_count = savelist.size();
	std::vector<SaveGameChange> found(old_count, SaveGameRemoved);
	
	bool new_saves = false;
	
	size_t max_name_length = 0;
	
	fs::path savedir = fs::getUserDir() / SAVEGAME_DIR;
	
	if(verbose) {
		LogInfo << "Using save game dir " << savedir;
	}
	
	#if ARX_HAVE_3DS
	size_t entryCount = 0;
	size_t readCount = 0;
	#endif
	
	for(fs::directory_iterator it(savedir); !it.end(); ++it) {
		
		#if ARX_HAVE_3DS
		entryCount++;
		#endif
		
		fs::path dirname = it.name();
		fs::path path = savedir / dirname / SAVEGAME_NAME;
		
		fs::recover_file(path);
		if(fs::exists(fs::path(path.string() + ".replace-backup"))) {
			// Complete an interrupted swap only after the installed archive has passed table validation.
			SaveBlock recovered(path);
			if(!recovered.open()) continue;
		}
		std::time_t stime = fs::last_write_time(path);
		if(stime == 0) {
			LogDebug("Ignoring directory without " << SAVEGAME_NAME << ": " << path);
			continue;
		}
		
		size_t index = size_t(-1);
		for(size_t i = 0; i < old_count; i++) {
			if(savelist[i].savefile == path) {
				index = i;
			}
		}
		if(index != size_t(-1) && savelist[index].stime == stime) {
			found[index] = SaveGameUnchanged;
			continue;
		}
		
		std::string name;
		float version;
		AreaId area;
		GameplayMode mode;
		if(!ARX_CHANGELEVEL_GetInfo(path, name, version, area, mode)) {
			LogWarning << "Unable to get save file info for " << path;
			continue;
		}
		
		#if ARX_HAVE_3DS
		readCount++;
		#endif
		
		new_saves = true;
		
		if(index == size_t(-1)) {
			// Make another save game slot at the end
			index = savelist.size();
			savelist.resize(savelist.size() + 1);
		} else {
			found[index] = SaveGameChanged;
		}
		
		SaveGame * save = &savelist[index];
		
		save->name = std::move(name);
		save->area = area;
		save->gameplayMode = mode;
		save->stime = stime;
		save->savefile = path;
		
		save->quicksave = (save->name == QUICKSAVE_ID || save->name == "ARX_QUICK_ARX1");
		save->autosave = (save->name == AUTOSAVE_ID);
		
		fs::path thumbnail = path.parent() / SAVEGAME_THUMBNAIL;
		if(fs::exists(thumbnail)) {
			// Resource paths must be lowercase (for now), but filesystem paths can be
			// mixed case and case sensitive, so we can't just convert the save dirname
			// to lowercase and expect to not get collisions.
			// Instead, choose a unique number.
			res::path thumbnail_res;
			size_t i = 0;
			do {
				std::ostringstream oss;
				oss << "thumbnail" << i << SAVEGAME_THUMBNAIL.ext();
				thumbnail_res = res::path("save") / oss.str();
				i++;
			} while(g_resources->getFile(thumbnail_res));
			g_resources->addFiles(thumbnail, thumbnail_res);
			save->thumbnail = thumbnail_res.remove_ext();
		} else {
			save->thumbnail.clear();
		}
		
		size_t length = (save->quicksave || save->autosave) ? 9 : std::min(save->name.length(), size_t(50));
		max_name_length = std::max(length, max_name_length);
		
	}
	
	size_t o = 0;
	for(size_t i = 0; i < savelist.size(); i++) {
		
		// print new savegames
		if(verbose || i >= old_count || found[i] == SaveGameChanged) {
			
			std::ostringstream oss;
			if(savelist[i].quicksave) {
				oss << "(quicksave)" << std::setw(max_name_length - 8) << ' ';
			} else if(savelist[i].autosave) {
				oss << "(autosave) " << std::setw(max_name_length - 8) << ' ';
			} else if(savelist[i].name.length() <= 50)  {
				oss << "\"" << savelist[i].name << "\""
				    << std::setw(max_name_length - savelist[i].name.length() + 1) << ' ';
			} else {
				oss << "\"" << savelist[i].name.substr(0, 49) << "\"…"
				    << std::setw(max_name_length - 50 + 1) << ' ';
			}
			
			const char * lead = """Found save ";
			if(verbose) {
				if(i + 1 == savelist.size()) {
					lead = " └─ ";
				} else {
					lead = " ├─ ";
				}
			}
			
			const std::tm & t = *localtime(&savelist[i].stime);
			
			LogInfo << lead << oss.str() << "  "
			        << std::setfill('0') << (t.tm_year + 1900) << "-"
			        << std::setw(2) << (t.tm_mon + 1) << "-"
			        << std::setw(2) << t.tm_mday << "  "
			        << std::setfill(' ') << std::setw(2) << t.tm_hour << ":"
			        << std::setfill('0') << std::setw(2) << t.tm_min;
			
		}
		
		if(i >= old_count || found[i] != SaveGameRemoved) {
			if(o != i) {
				savelist[o] = savelist[i];
			}
			o++;
		} else {
			// Clean obsolete mounts
			g_resources->removeFile(savelist[i].thumbnail);
			g_resources->removeDirectory(savelist[i].thumbnail.parent());
		}
	}
	savelist.resize(o);
	
	if(new_saves) {
		std::sort(savelist.begin(), savelist.end(), saveTimeCompare);
	}
	
	#if ARX_HAVE_3DS
	// One line per update, so that the log on the SD card shows whether the save slots were seen and read
	LogInfo << "Save game list: " << entryCount << " entries in " << savedir << ", " << readCount
	        << " new or changed saves read, " << savelist.size() << " listed";
	#endif
	
	LogDebug("Found " << savelist.size() << " savegames");
}

void SaveGameList::remove(SavegameHandle handle) {
	
	const SaveGame & save = savelist[handle.handleData()];
	
	fs::remove(save.savefile);
	fs::path savedir = save.savefile.parent();
	fs::remove(savedir / SAVEGAME_THUMBNAIL);
	fs::remove_directory(savedir);
	
	update();
}

bool SaveGameList::save(std::string_view name, SavegameHandle overwrite, const Image & thumbnail) {
	
	if(name == AUTOSAVE_ID) {
		LogWarning << "The name " << name << " is reserved for the autosave";
		return false;
	}
	
	return write(name, overwrite, thumbnail);
}

bool SaveGameList::write(std::string_view name, SavegameHandle overwrite, const Image & thumbnail) {
	saveTiming::Session saveMeasurement;
	
	fs::path savefile;
	if(overwrite != SavegameHandle()) {
		savefile = savelist[size_t(overwrite.handleData())].savefile;
	} else {
		size_t index = 0;
		do {
			std::ostringstream oss;
			oss << "save" << std::setfill('0') << std::setw(4) << index++;
			savefile = fs::getUserDir() / SAVEGAME_DIR / oss.str();
		} while(fs::exists(savefile));
		
		if(!fs::create_directories(savefile)) {
			LogWarning << "Failed to create save directory";
		}
		
		savefile /= SAVEGAME_NAME;
	}
	
	if(!ARX_CHANGELEVEL_Save(name, savefile)) {
		return false;
	}
	
	#if ARX_HAVE_3DS
	// The 3DS renderer takes no snapshots (CtrRenderer::getSnapshot): whatever image is passed is not of this
	// save, and writing it only failed with a warning on every save. The save has no thumbnail, as before.
	ARX_UNUSED(thumbnail);
	#else
	if(thumbnail.isValid() && !thumbnail.save(savefile.parent() / SAVEGAME_THUMBNAIL)) {
		LogWarning << "Failed to save screenshot to " << (savefile.parent() / SAVEGAME_THUMBNAIL);
	}
	#endif
	
	#if ARX_HAVE_3DS
	if(overwrite != SavegameHandle()) {
		// The time of an overwritten save can come back unchanged (Azahar has no file times, FAT counts in
		// 2 s steps), and update() would then keep the old name and thumbnail: have it read the slot again.
		savelist[size_t(overwrite.handleData())].stime = 0;
	}
	#endif
	
	{
		saveTiming::Scope measure(saveTiming::MenuRefresh);
		update();
	}
	saveMeasurement.success();
	return true;
}

bool SaveGameList::quicksave(const Image & thumbnail) {
	
	SavegameHandle overwrite = SavegameHandle();
	std::time_t time = std::numeric_limits<std::time_t>::max();
	
	size_t nfound = 0;
	
	// Find the oldest quicksave.
	for(size_t i = 0; i != size(); ++i) {
		if(savelist[i].quicksave) {
			nfound++;
			if(savelist[i].stime < time) {
				overwrite = SavegameHandle(long(i));
				time = savelist[i].stime;
			}
		}
	}
	
	// Create a new quicksave slot if there aren't enough already.
	if(nfound < size_t(config.misc.quicksaveSlots)) {
		overwrite = SavegameHandle();
	}
	
	return write(QUICKSAVE_ID, overwrite, thumbnail);
}

bool SaveGameList::autosave(const Image & thumbnail) {
	
	// The slot is reused; should there be more than one (copied in by hand), the oldest one is overwritten
	SavegameHandle overwrite = SavegameHandle();
	std::time_t time = std::numeric_limits<std::time_t>::max();
	for(size_t i = 0; i != size(); ++i) {
		if(savelist[i].autosave && savelist[i].stime < time) {
			overwrite = SavegameHandle(long(i));
			time = savelist[i].stime;
		}
	}
	
	return write(AUTOSAVE_ID, overwrite, thumbnail);
}

SavegameHandle SaveGameList::quickload() {
	
	if(savelist.empty()) {
		return SavegameHandle();
	}
	
	// update() already sorts the savegame list so we can just return the first one.
	
	return SavegameHandle(0);
}
