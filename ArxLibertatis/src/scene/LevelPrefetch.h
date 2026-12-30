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

#ifndef ARX_SCENE_LEVELPREFETCH_H
#define ARX_SCENE_LEVELPREFETCH_H

#include <stddef.h>
#include <string_view>
#include <vector>

#include "Configure.h"

#include "graphics/BaseGraphicsTypes.h"
#include "io/resource/ResourcePath.h"

class SaveBlock;
struct DANAE_LS_INTER;

/*!
 * \file
 * Read-ahead of the files that the stages of a level load are about to read, so that PakReader::prefetch()
 * can merge them into few archive reads. Only on the 3DS, where every read from the SD card costs
 * milliseconds regardless of its size; elsewhere these functions do nothing.
 *
 * The lists follow the rules of the loaders they anticipate. Files they guess wrong are only read for
 * nothing: whatever is not consumed is dropped by the next prefetch or by PakReader::clearPrefetch().
 */

#if ARX_HAVE_3DS

//! Prefetch the image files of the scene (FTS) textures that are not loaded yet, before loading them
void prefetchSceneTextures(const std::vector<res::path> & textureNames);

/*!
 * Prefetch what LoadInter_Ex() reads for the entities of a level file: class and instance scripts, meshes
 * and inventory icons.
 */
void prefetchLevelEntities(const DANAE_LS_INTER * inters, size_t count);

/*!
 * Prefetch the animations (loadanim) and the items (inventory add, setweapon) that the scripts of all
 * entities load when ARX_SCRIPT_ResetAll() sends them the init events - found by scanning the whole
 * script text, not only the init handlers.
 */
void prefetchScriptResources();

/*!
 * Prefetch what ARX_CHANGELEVEL_PopAllIO() and then ARX_CHANGELEVEL_Pop_Player() read to restore the saved
 * entities of a level and the items of the player: first their save blocks (SaveBlock::prefetch()), then -
 * from the headers of those blocks - what LoadInter_Ex() reads for them and the animations they had loaded.
 * \param save the save block of the current game
 * \param levelIndex the index of the level in the save block (ARX_CHANGELEVEL_INDEX and the entity list)
 * \param area the level being loaded
 */
void prefetchSavedEntities(SaveBlock & save, std::string_view levelIndex, AreaId area);

/*!
 * Prefetch only what ARX_CHANGELEVEL_Pop_Player() reads to restore the items of the player (their save blocks,
 * then what LoadInter_Ex() reads for them) and the animations of the player: for the first visit of a level,
 * where ARX_CHANGELEVEL_PopAllIO() and so prefetchSavedEntities() do not run.
 * \param save the save block of the current game
 */
void prefetchSavedPlayer(SaveBlock & save);

#else

inline void prefetchSceneTextures(const std::vector<res::path> & /* textureNames */) { }
inline void prefetchLevelEntities(const DANAE_LS_INTER * /* inters */, size_t /* count */) { }
inline void prefetchScriptResources() { }
inline void prefetchSavedEntities(SaveBlock & /* save */, std::string_view /* levelIndex */, AreaId /* area */) { }
inline void prefetchSavedPlayer(SaveBlock & /* save */) { }

#endif

#endif // ARX_SCENE_LEVELPREFETCH_H
