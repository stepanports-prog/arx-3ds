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

#include "scene/LoadLevel.h"

#include "scene/ChangeLevel.h"

#include <stddef.h>
#include <algorithm>
#include <cstdio>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <utility>
#include <vector>

#include <boost/algorithm/string/predicate.hpp>

#include "ai/PathFinderManager.h"
#include "ai/Paths.h"
#include "animation/Animation.h"

#include "core/Application.h"
#include "core/GameTime.h"
#include "core/Config.h"
#include "core/Core.h"

#include "game/EntityManager.h"
#include "game/Levels.h"
#include "game/Player.h"

#include "gui/LoadLevelScreen.h"
#include "gui/MiniMap.h"
#include "gui/Interface.h"
#include "gui/MenuScene.h"

#include "graphics/Math.h"
#include "graphics/RenderBatcher.h"
#include "graphics/data/FTL.h"
#include "graphics/data/TextureContainer.h"
#include "graphics/effects/Fade.h"
#include "graphics/effects/Fog.h"
#include "graphics/particle/ParticleEffects.h"

#include "io/resource/ResourcePath.h"
#include "io/resource/PakReader.h"
#include "io/Blast.h"
#include "io/ChunkedBuffer.h"
#include "io/log/Logger.h"

#include "physics/CollisionShapes.h"

#include "platform/LoadTrace.h"
#if ARX_HAVE_3DS
#include "platform/ctr/CtrSystem.h"
#endif

#include "scene/Object.h"
#include "scene/GameSound.h"
#include "scene/Interactive.h"
#include "scene/LevelFormat.h"
#include "scene/LevelPrefetch.h"
#include "scene/Light.h"
#include "scene/Tiles.h"

#include "util/Range.h"
#include "util/String.h"


extern bool bGCroucheToggle;

res::path getLevelEntityClassPath(const DANAE_LS_INTER & dli) {
	
	std::string pathstr = util::toLowercase(util::loadString(dli.name));
	
	size_t graphPos = pathstr.find("graph");
	if(graphPos != std::string::npos) {
		pathstr = pathstr.substr(graphPos);
	}
	
	return res::path::load(pathstr).remove_ext();
}

Entity * LoadInter_Ex(const res::path & classPath, EntityInstance instance,
                      const Vec3f & pos, const Anglef & angle) {
	
	if(Entity * entity = entities.getById(EntityId(classPath, instance))) {
		return entity;
	}
	
	arx_assert(instance != 0);
	
	Entity * io = AddInteractive(classPath, instance, NO_MESH | NO_ON_LOAD);
	if(!io) {
		return nullptr;
	}
	
	RestoreInitialIOStatusOfIO(io);
	ARX_INTERACTIVE_HideGore(io);
	
	io->lastpos = io->initpos = io->pos = pos;
	io->move = Vec3f(0.f);
	io->initangle = io->angle = angle;
	
	if(PakDirectory * dir = g_resources->getDirectory(io->instancePath())) {
		loadScript(io->over_script, dir->getFile(io->className() + ".asl"));
	}
	
	if(SendIOScriptEvent(nullptr, io, SM_LOAD) == ACCEPT && io->obj == nullptr) {
		bool pbox = (io->ioflags & IO_ITEM) == IO_ITEM;
		io->obj = loadObject(io->classPath() + ".teo", pbox).release();
		if(io->ioflags & IO_NPC) {
			EERIE_COLLISION_Cylinder_Create(io);
		}
	}
	
	return io;
}

struct ToColorBGRA {
	template <typename T>
	ColorBGRA operator()(const T & bgra) const {
		return ColorBGRA(bgra);
	}
};

static std::vector<ColorBGRA> g_levelLighting;

static void loadLights(const char * dat, size_t & pos, size_t count, const Vec3f & trans = Vec3f(0.f)) {
	
	EERIE_LIGHT_GlobalInit();
	g_staticLights.reserve(count);
	
	for(size_t i = 0; i < count; i++) {
		
		const DANAE_LS_LIGHT * dlight = reinterpret_cast<const DANAE_LS_LIGHT *>(dat + pos);
		pos += sizeof(DANAE_LS_LIGHT);
		
		EERIE_LIGHT & light = g_staticLights.emplace_back();
		
		light.m_exists = true;
		light.m_isVisible = true;
		light.fallend = dlight->fallend;
		light.fallstart = dlight->fallstart;
		light.falldiffmul = 1.f / (light.fallend - light.fallstart);
		light.intensity = dlight->intensity;
		
		light.pos = dlight->pos.toVec3() + trans;
		
		light.rgb = dlight->rgb;
		
		light.extras = ExtrasType::load(dlight->extras);
		
		light.ex_flicker = dlight->ex_flicker;
		light.ex_radius = dlight->ex_radius;
		light.ex_frequency = dlight->ex_frequency;
		light.ex_size = dlight->ex_size;
		light.ex_speed = dlight->ex_speed;
		light.ex_flaresize = dlight->ex_flaresize;
		
		light.m_ignitionStatus = !(light.extras & EXTRAS_STARTEXTINGUISHED);
		
		if((light.extras & EXTRAS_SPAWNFIRE) && !(light.extras & EXTRAS_FLARE)) {
			light.extras |= EXTRAS_FLARE;
			if(light.extras & EXTRAS_FIREPLACE) {
				light.ex_flaresize = 95.f;
			} else {
				light.ex_flaresize = 80.f;
			}
		}
		
		light.m_ignitionLightHandle = { };
		light.sample = { };
		
	}
	
}

static void loadLighting(const char * dat, size_t & pos, bool compact, bool skip = false) {
	
	const DANAE_LS_LIGHTINGHEADER * dll = reinterpret_cast<const DANAE_LS_LIGHTINGHEADER *>(dat + pos);
	pos += sizeof(DANAE_LS_LIGHTINGHEADER);
	
	size_t count = dll->nb_values;
	
	if(!skip) {
		g_levelLighting.resize(count);
	}
	
	if(compact) {
		if(!skip) {
			const u32 * begin = reinterpret_cast<const u32 *>(dat + pos);
			std::transform(begin, begin + count, g_levelLighting.begin(), ToColorBGRA());
		}
		pos += sizeof(u32) * count;
	} else {
		if(!skip) {
			const DANAE_LS_VLIGHTING * begin = reinterpret_cast<const DANAE_LS_VLIGHTING *>(dat + pos);
			std::transform(begin, begin + count, g_levelLighting.begin(), ToColorBGRA());
		}
		pos += sizeof(DANAE_LS_VLIGHTING) * count;
	}
	
}

//! Stored bytes of the LLF file read 4 KiB at a time: aligned with the chunks, no read crosses one
struct LlfBlastInput {
	
	static constexpr size_t ReadSize = 4096;
	
	ChunkedBuffer::Reader reader;
	
	explicit LlfBlastInput(ChunkedBuffer & stored) : reader(stored) { }
	
};

static size_t llfBlastIn(void * param, const unsigned char ** buf) {
	LlfBlastInput * input = static_cast<LlfBlastInput *>(param);
	// blast() is done with the previous piece: free the chunks before it
	input->reader.release();
	size_t count = std::min(input->reader.remaining(), LlfBlastInput::ReadSize);
	*buf = reinterpret_cast<const unsigned char *>(input->reader.read(count));
	return count;
}

static int llfBlastOut(void * param, unsigned char * buf, size_t len) {
	static_cast<ChunkedBuffer *>(param)->append(reinterpret_cast<const char *>(buf), len);
	return 0;
}

/*!
 * Read the LLF lighting file in chunks: neither its stored bytes nor the decompressed data are ever one block,
 * and the stored chunks are freed while they are decompressed. Before, the stored copy, the decompressed one and
 * its doubling while it grew were all in the heap at once (3DS: std::bad_alloc on the change to level13, with
 * the heap full after the entities).
 * \return false if the file could not be read or decompressed, otherwise data holds the decompressed bytes
 */
static bool readLevelLighting(const PakFile & file, bool compressed, ChunkedBuffer & data) {
	
	data.clear();
	
	auto append = [](ChunkedBuffer & buffer) {
		return [&buffer](const char * bytes, size_t size) {
			buffer.append(bytes, size);
			return true;
		};
	};
	
	if(!compressed) {
		return file.readChunks(append(data)) && !data.empty();
	}
	
	ChunkedBuffer stored;
	if(!file.readChunks(append(stored)) || stored.empty()) {
		return false;
	}
	
	BlastResult error;
	{
		LlfBlastInput in(stored);
		error = blast(llfBlastIn, &in, llfBlastOut, &data);
	}
	stored.clear();
	
	if(error) {
		LogError << "blast error " << int(error) << " in the lighting file";
		data.clear();
		return false;
	}
	
	return !data.empty();
}

/*!
 * Load the lights and the vertex lighting of an LLF file from its decompressed data, freeing the parsed chunks
 * on the way. The vertex colours (up to 1.2 MiB on the largest levels) are converted a piece at a time.
 */
static bool loadLevelLighting(ChunkedBuffer & data, bool compact, const Vec3f & trans) {
	
	ChunkedBuffer::Reader reader(data);
	
	const DANAE_LLF_HEADER * llh = reinterpret_cast<const DANAE_LLF_HEADER *>(reader.read(sizeof(DANAE_LLF_HEADER)));
	if(!llh || llh->nb_lights < 0) {
		return false;
	}
	const size_t lightCount = size_t(llh->nb_lights);
	
	progressBarAdvance(4.f);
	LoadLevelScreen();
	
	if(lightCount > reader.remaining() / sizeof(DANAE_LS_LIGHT)) {
		return false;
	}
	const char * lights = reader.read(sizeof(DANAE_LS_LIGHT) * lightCount);
	if(!lights) {
		return false;
	}
	size_t pos = 0;
	loadLights(lights, pos, lightCount, trans);
	reader.release();
	
	progressBarAdvance(2.f);
	LoadLevelScreen();
	
	const DANAE_LS_LIGHTINGHEADER * dll
		= reinterpret_cast<const DANAE_LS_LIGHTINGHEADER *>(reader.read(sizeof(DANAE_LS_LIGHTINGHEADER)));
	if(!dll || dll->nb_values < 0) {
		return false;
	}
	const size_t count = size_t(dll->nb_values);
	const size_t valueSize = compact ? sizeof(u32) : sizeof(DANAE_LS_VLIGHTING);
	if(reader.remaining() / valueSize < count) {
		return false;
	}
	
	g_levelLighting.resize(count);
	
	constexpr size_t piece = 4096;
	for(size_t done = 0; done < count; ) {
		size_t n = std::min(piece, count - done);
		const char * values = reader.read(n * valueSize);
		arx_assert(values);
		if(compact) {
			const u32 * begin = reinterpret_cast<const u32 *>(values);
			std::transform(begin, begin + n, g_levelLighting.begin() + done, ToColorBGRA());
		} else {
			const DANAE_LS_VLIGHTING * begin = reinterpret_cast<const DANAE_LS_VLIGHTING *>(values);
			std::transform(begin, begin + n, g_levelLighting.begin() + done, ToColorBGRA());
		}
		reader.release();
		done += n;
	}
	
	return true;
}

bool DanaeLoadLevel(AreaId area, bool loadEntities, bool menuScene) {
	
	ARX_LOAD_TRACE_STAGE("level: begin");
	
	arx_assume(area);
	
	g_currentArea = area;
	
	const std::string levelId = std::to_string(u32(area));
	const res::path file = menuScene ? res::path("graph/levels/menu/level15.dlf")
	                               : res::path("graph/levels/level" + levelId + "/level" + levelId + ".dlf");
	
	LogInfo << "Loading level " << file;
	
	res::path lightingFileName = res::path(file).set_ext("llf");
	
	LogDebug("fic2 " << lightingFileName);
	LogDebug("fileDlf " << file);
	
	std::string buffer = g_resources->read(file);
	if(buffer.empty()) {
		LogError << "Unable to find " << file;
		return false;
	}
	
	g_requestLevelInit = true;
	
	PakFile * lightingFile = g_resources->getFile(lightingFileName);
	
	progressBarAdvance();
	LoadLevelScreen();
	
	DANAE_LS_HEADER dlh;
	memcpy(&dlh, buffer.data(), sizeof(DANAE_LS_HEADER));
	size_t pos = sizeof(DANAE_LS_HEADER);
	
	LogDebug("dlh.version " << dlh.version << " header size " << sizeof(DANAE_LS_HEADER));
	
	if(dlh.version > DLH_CURRENT_VERSION) {
		LogError << "Unexpected level file version: " << dlh.version << " for " << file;
		return false;
	}
	
	// using compression
	if(dlh.version >= 1.44f) {
		buffer = blast(std::string_view(buffer).substr(pos));
		if(buffer.empty()) {
			LogError << "Could not decompress level file " << file;
			return false;
		}
		pos = 0;
	}
	ARX_LOAD_TRACE_STAGE("level: dlf read");
	
	const char * dat = buffer.data();
	
	player.desiredangle = player.angle = dlh.angle_edit;
	
	if(strcmp(dlh.ident, "DANAE_FILE") != 0) {
		LogError << "Not a valid file " << file << ": \"" << util::loadString(dlh.ident) << '"';
		return false;
	}
	
	LogDebug("Loading Scene");
	
	Vec3f trans(0.f);
	
	// Loading Scene
	if(dlh.nb_scn > 0) {
		
		const DANAE_LS_SCENE * dls = reinterpret_cast<const DANAE_LS_SCENE *>(dat + pos);
		pos += sizeof(DANAE_LS_SCENE);
		
		res::path scene = res::path::load(util::loadString(dls->name));
		
		if(FastSceneLoad(scene, trans)) {
			LogDebug("done loading scene");
		} else {
			LogError << "Fast loading scene failed";
			return false;
		}
		
		g_tiles->computeIntersectingPolygons();
		LastLoadedScene = scene;
	}
	ARX_LOAD_TRACE_STAGE("level: scene done");
	
	player.pos = dlh.pos_edit.toVec3() + trans;
	
	float increment = 0;
	if(dlh.nb_inter > 0) {
		increment = 60.f / float(dlh.nb_inter);
	} else {
		progressBarAdvance(60);
		LoadLevelScreen();
	}
	
	if(loadEntities && dlh.nb_inter > 0) {
		prefetchLevelEntities(reinterpret_cast<const DANAE_LS_INTER *>(dat + pos), size_t(dlh.nb_inter));
	}
	
	for(s32 i = 0 ; i < dlh.nb_inter ; i++) {
		
		progressBarAdvance(increment);
		LoadLevelScreen();
		
		const DANAE_LS_INTER * dli = reinterpret_cast<const DANAE_LS_INTER *>(dat + pos);
		pos += sizeof(DANAE_LS_INTER);
		
		if(loadEntities) {
			res::path classPath = getLevelEntityClassPath(*dli);
			LoadInter_Ex(classPath, dli->ident, dli->pos.toVec3() + trans, dli->angle);
		}
		
	}
	ARX_LOAD_TRACE_STAGE("level: entities");
	
	if(dlh.lighting) {
		loadLighting(dat, pos, dlh.version > 1.001f, lightingFile != nullptr);
	}
	
	progressBarAdvance();
	LoadLevelScreen();
	
	size_t nb_lights = (dlh.version < 1.003f) ? 0 : size_t(dlh.nb_lights);
	
	if(!lightingFile) {
		loadLights(dat, pos, nb_lights);
	} else {
		pos += sizeof(DANAE_LS_LIGHT) * nb_lights;
	}
	
	LogDebug("Loading FOGS");
	ARX_FOGS_Clear();
	
	for(s32 i = 0; i < dlh.nb_fogs; i++) {
		
		const DANAE_LS_FOG * dlf = reinterpret_cast<const DANAE_LS_FOG *>(dat + pos);
		pos += sizeof(DANAE_LS_FOG);
		
		FogHandle fogIndex = ARX_FOGS_GetFree();
		FOG_DEF * fd = &g_fogs[fogIndex];
		fd->rgb = dlf->rgb;
		fd->angle = dlf->angle;
		fd->pos = dlf->pos.toVec3() + trans;
		fd->blend = dlf->blend;
		fd->frequency = dlf->frequency;
		fd->rotatespeed = dlf->rotatespeed;
		fd->sizeDelta = dlf->scale;
		fd->size = dlf->size;
		fd->directional = (dlf->special & 1) != 0;
		fd->speed = dlf->speed;
		fd->duration = std::chrono::milliseconds(dlf->tolive);
		GameDuration max = std::chrono::duration<s32, std::micro>::max() / 4;
		if(arx_unlikely(fd->duration > max)) {
			LogWarning << "Excessive duration for fog #" << i;
			fd->duration = max;
		}
		Vec3f out = VRotateY(Vec3f(1.f, 0.f, 0.f), MAKEANGLE(fd->angle.getYaw()));
		fd->move = VRotateX(out, MAKEANGLE(fd->angle.getPitch()));
	}
	
	progressBarAdvance(2.f);
	LoadLevelScreen();
	
	// Skip nodes
	pos += (dlh.version < 1.001f) ? 0 : dlh.nb_nodes * (204 + dlh.nb_nodeslinks * 64);
	
	LogDebug("Loading Paths");
	ARX_PATH_ReleaseAllPath();
	
	g_zones.clear();
	g_paths.clear();
	
	for(s32 i = 0; i < dlh.nb_paths; i++) {
		
		const DANAE_LS_PATH * dlp = reinterpret_cast<const DANAE_LS_PATH *>(dat + pos);
		pos += sizeof(DANAE_LS_PATH);
		
		Vec3f ppos = dlp->pos.toVec3() + trans;
		
		std::string name = util::toLowercase(util::loadString(dlp->name));
		
		s32 height = dlp->height;
		if(height == 0 && name == "level11_sewer1") {
			// TODO patch assets instead
			height = -1;
		}
		
		if(height != 0) {
			
			Zone & zone = g_zones.emplace_back(std::move(name), ppos);
			
			zone.flags = ZoneFlags::load(dlp->flags); // TODO save/load flags
			zone.height = height;
			if(zone.flags & PATH_AMBIANCE) {
				zone.ambiance = res::path::load(util::loadString(dlp->ambiance));
				zone.amb_max_vol = (dlp->amb_max_vol <= 1.f ? 100.f : dlp->amb_max_vol);
			}
			if(zone.flags & PATH_FARCLIP) {
				zone.farclip = dlp->farclip;
			}
			if(zone.flags & PATH_RGB) {
				zone.rgb = dlp->rgb;
			}
			
			zone.pathways.resize(dlp->nb_pathways);
			for(s32 j = 0; j < dlp->nb_pathways; j++) {
				const DANAE_LS_PATHWAYS * dlpw = reinterpret_cast<const DANAE_LS_PATHWAYS *>(dat + pos);
				pos += sizeof(DANAE_LS_PATHWAYS);
				zone.pathways[j] = dlpw->rpos.toVec3();
			}
			
		} else {
			
			Path & path = g_paths.emplace_back(std::move(name), ppos);
			
			path.pathways.resize(dlp->nb_pathways);
			for(s32 j = 0; j < dlp->nb_pathways; j++) {
				const DANAE_LS_PATHWAYS * dlpw = reinterpret_cast<const DANAE_LS_PATHWAYS *>(dat + pos);
				pos += sizeof(DANAE_LS_PATHWAYS);
				path.pathways[j].flag = PathwayType(dlpw->flag); // TODO save/load enum
				path.pathways[j].rpos = dlpw->rpos.toVec3();
				path.pathways[j]._time = std::chrono::milliseconds(dlpw->time);
			}
			if(!path.pathways.empty()) {
				path.pathways[0].rpos = Vec3f(0.f);
				path.pathways[0]._time = 0;
			}
			
		}
		
	}
	
	ARX_PATH_ComputeAllBoundingBoxes();
	progressBarAdvance(5.f);
	LoadLevelScreen();
	
	ARX_UNUSED(pos);
	arx_assert(pos <= buffer.size());
	
	
	// Now load a separate LLF lighting file
	
	// The level file is parsed: free it before the lighting file is read
	std::string().swap(buffer);
	
	ARX_LOAD_TRACE_STAGE("level: dlf paths zones fog");
	
	ChunkedBuffer lighting;
	if(lightingFile) {
		LogDebug("Loading LLF Info");
		// Compressed from version 1.44
		if(!readLevelLighting(*lightingFile, dlh.version >= 1.44f, lighting)) {
			LogError << "Could not read the lighting file " << lightingFileName;
		}
	}
	
	if(lighting.empty()) {
		USE_PLAYERCOLLISIONS = true;
		LogInfo << "Done loading level";
		ARX_LOAD_TRACE_STAGE("level: lighting");
		return true;
	}
	
	if(!loadLevelLighting(lighting, dlh.version > 1.001f, trans)) {
		LogError << "Truncated lighting file " << lightingFileName;
	}
	lighting.clear();
	
	progressBarAdvance();
	LoadLevelScreen();
	
	USE_PLAYERCOLLISIONS = true;
	
	LogInfo << "Done loading level";
	
	ARX_LOAD_TRACE_STAGE("level: lighting");
	
	return true;
	
}

void DanaeClearLevel() {
	ARX_CHANGELEVEL_DiscardPlayerState();
	ARX_LOAD_TRACE_STAGE("clear: before reset");
	menuSceneForgetLevel();
	
	#if ARX_HAVE_3DS
	g_resources->clearPrefetch();
	#endif
	
	g_playerBook.forcePage(BOOKMODE_STATS);
	// The bestiary model draws with textures of the level (FTL), freed below: drop it whatever the page was
	// (a level change or a load closes the book without onClosePage)
	g_playerBook.bestiary.releaseModel();
	g_miniMap.reset();
	ARX_LOAD_TRACE_STAGE("clear: minimap");
	
	fadeReset();
	LAST_JUMP_ENDTIME = 0;
	ARX_GAME_Reset();
	g_renderBatcher.reset();
	ARX_LOAD_TRACE_STAGE("clear: game state, sound and effects");
	FlyingOverIO = nullptr;
	
	TREATZONE_Clear();
	
	EERIE_PATHFINDER_Release();
	
	arx_assert(g_tiles);
	EERIE_PORTAL_Release();
	AnchorData_ClearAll();
	g_tiles->clear();
	FreeRoomDistance();
	ARX_LOAD_TRACE_STAGE("clear: geometry");
	
	EERIE_LIGHT_GlobalInit();
	ARX_FOGS_Clear();
	
	culledStaticLightsReset();
	
	UnlinkAllLinkedObjects();
	
	entities.clear();
	// Destruction only unlocks animations. Free them before the next scene starts allocating.
	EERIE_ANIMMANAGER_PurgeUnused();
	ARX_LOAD_TRACE_STAGE("level: entities and unused animations cleared");
	
	TextureContainer::ReleaseBatches();
	TextureContainer::DeleteAll(TextureContainer::Level);
	ARX_LOAD_TRACE_STAGE("clear: textures and geometry batches");
	g_miniMap.clearMarkerTexCont();
	
	// The vertex lighting of the level (up to 1.2 MiB): the next level loads its own, and it should not have
	// to find a block for its copy while this one is still there
	std::vector<ColorBGRA>().swap(g_levelLighting);
	
	bGCroucheToggle = false;
	
	resetDynLights();
	
	TREATZONE_Clear();
	
	g_currentArea = { };
	EERIE_ANIMMANAGER_LogMemory();
	ARX_LOAD_TRACE_STAGE("clear: complete");
	
	#if ARX_HAVE_3DS
	// Textures the last frame drew with are freed at the next frame start: the line counts them as waiting for the GPU
	ctrTexFormatLog("DanaeClearLevel");
	#endif
	
}

void RestoreLastLoadedLightning() {
	
	if(g_levelLighting.empty()) {
		return;
	}
	
	if(g_levelLighting.size() != g_tiles->countVertices()) {
		g_levelLighting.clear();
		return;
	}
	
	size_t i = 0;
	for(auto tile : g_tiles->tiles<util::GridYXIterator>()) {
		for(EERIEPOLY & ep : tile.polygons()) {
			size_t nbvert = (ep.type & POLY_QUAD) ? 4 : 3;
			for(size_t k = 0; k < nbvert; k++) {
				if(i >= g_levelLighting.size()) {
					g_levelLighting.clear();
					return;
				}
				ep.v[k].color = Color::fromBGRA(g_levelLighting[i++]).toRGB();
			}
		}
	}
	
}
