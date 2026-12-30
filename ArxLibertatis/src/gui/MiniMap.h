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
// Copyright (c) 1999-2001 ARKANE Studios SA. All rights reserved

#ifndef ARX_GUI_MINIMAP_H
#define ARX_GUI_MINIMAP_H

#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "game/EntityManager.h"
#include "game/Player.h"
#include "graphics/BaseGraphicsTypes.h"
#include "graphics/VertexBuffer.h"
#include "graphics/data/Mesh.h"
#include "gui/Interface.h"
#include "gui/Text.h"
#include "gui/book/Book.h"
#include "math/Types.h"
#include "platform/Platform.h"
#include "util/HandleContainer.h"


class TextureContainer;
struct SavedMiniMap;
struct TileData;

static const size_t MINIMAP_MAX_X = 50;
static const size_t MINIMAP_MAX_Z = 50;
static const size_t MAX_MINIMAP_LEVELS = 32;

class MiniMap {
	
public:
	
	struct MiniMapData {
		
		TextureContainer * m_texContainer = nullptr;
		//! The map texture could not be loaded (no file, out of memory): not tried again every frame, only after
		//! the next purge
		bool m_texLoadFailed = false;
		
		unsigned char m_revealed[MINIMAP_MAX_X][MINIMAP_MAX_Z];
		
	};
	
	struct MapMarkerData {
		
		Vec2f m_pos = Vec3f(0.f);
		MapLevel m_level;
		std::string m_name;
		std::string m_text;
		
		MapMarkerData() arx_noexcept_default
		
	};
	
	MiniMap()
		: m_entities(nullptr)
		, m_activeBkg(nullptr)
		, m_worldToMapOffset(0.f)
		, m_pTexDetect(nullptr)
		, m_mapMarkerTexCont(nullptr)
		, m_player(nullptr)
		, m_playerLastPos(0.f)
	{ }
	
	void mapMarkerRemove(std::string_view name);
	void mapMarkerAdd(const Vec2f & pos, MapLevel level, std::string && name);
	void mapMarkerInit(size_t reserveSize = 0);
	size_t mapMarkerCount();
	MapMarkerData mapMarkerGet(size_t id);
	
	void firstInit(ARXCHARACTER * pl, EntityManager * entityMng); // This should be a constructor
	void reset();
	void purgeTexContainer();
	//! Load before respawning creatures, while level loading has larger free heap blocks.
	bool loadMapTexture(MapLevel level);
	/*!
	 * The map textures of the other levels (those the book's map page showed): the minimap goes on drawing the map
	 * of this one. Loading it again after the book, during play, took 2-4 MiB blocks of a heap at its limit (hw).
	 */
	void purgeTexContainerExcept(MapLevel keep);
	
	//! Calls revealPlayerPos if the player moved, also sets m_currentArea and m_playerPos
	void validatePlayerPos(AreaId currentArea, bool blockPlayerControls, ARX_INTERFACE_BOOK_MODE bookMode);
	
	//! Shows the top right minimap
	void showPlayerMiniMap(MapLevel level);
	//! Living nearby enemies for auras; status bars also include hostiles searching or fleeing.
	bool isAuraEnemy(const Entity & npc, bool includePersistentHostility = false);
	bool hasNearbyEnemy();
	bool zoomTouchTarget(Vec2f pos) const;
	void clickZoom(Vec2f pos);

private:
	int m_zoomStep = 0;
	Rectf m_zoomMinus;
	Rectf m_zoomPlus;
	PlatformInstant m_zoomDrawn = 0;

public:
	
	//! Dual screen layout: shows the top right minimap scaled up to fit area, centered, aspect ratio kept
	void showPlayerMiniMapInArea(MapLevel level, const Rectf & area, bool combat = false);
	
	//! Shows the zoomed-in minimap in the book
	void showBookMiniMap(MapLevel level, Rect rect, float scale);
	
	//! Shows the entire map in the book
	void showBookEntireMap(MapLevel level, Rect rect, float scale);
	
	//! Reveals entirely all levels
	void reveal();
	
	void clearMarkerTexCont();
	
	void load(const SavedMiniMap * saved, size_t size);
	void save(SavedMiniMap * toSave, size_t size);
	
	void setActiveBackground(TileData * activeBkg);
	
private:
	
	AreaId m_currentArea;
	EntityManager * m_entities;
	TileData * m_activeBkg;
	
	util::HandleArray<AreaId, Vec2f, MAX_MINIMAP_LEVELS> m_miniOffset;
	Vec2f m_worldToMapOffset;
	
	TextureContainer * m_pTexDetect;
	TextureContainer * m_mapMarkerTexCont;
	
	ARXCHARACTER * m_player;
	Vec2f m_playerLastPos;
	
	std::vector<MapMarkerData> m_mapMarkers;
	util::HandleArray<MapLevel, MiniMapData, MAX_MINIMAP_LEVELS> m_levels;
	
	void resetLevels();
	void loadOffsets();
	
	/*!
	* Reveals the direct surroundings of the player
	*/
	void revealPlayerPos(MapLevel level);
	
	/*!
	* Gets the id from the MapMarker's name. Returns -1 when not found.
	*
	* \return MapMarker's id (int).
	*/
	int mapMarkerGetID(std::string_view name);
	
	Vec2f worldToMapPos(Vec3f pos, float zoom);
	void drawBackground(MapLevel level, Rect boundaries, Vec2f start, float zoom,
	                    float fadeBorder = 0.f, bool invColor = false, float alpha = 1.f);
	void drawPlayer(float playerSize, Vec2f playerPos, bool alphaBlending);
	void drawDetectedEntities(Vec2f start, float zoom);
	//! The dots of the detected entities, items and portals, into m_dots
	void collectDetectedDots();
	void collectDetectedItems();
	void collectDetectedPortals();
	//! Draws the player minimap in rect, scale is relative to its 200x160 size
	void drawPlayerMiniMap(MapLevel level, const Rect & rect, float scale, float fadeBorder, float alpha = 0.5f);
	
	//! Incremented on every change of m_levels[].m_revealed
	u32 m_revealedGeneration = 0;
	
	//! Inputs m_mapVertices was built from: drawBackground() reuses the vertices while they are the same
	struct MapVerticesKey {
		
		bool valid = false;
		MapLevel level;
		Rect boundaries;
		Vec2f start = Vec2f(0.f);
		float zoom = 0.f;
		float fadeBorder = 0.f;
		float alpha = 0.f;
		Vec2f texelSize = Vec2f(0.f);
		u32 revealedGeneration = 0;
		
	};
	/*!
	 * The background vertices of a map drawn recently (the big map on the touch screen; the book draws two maps a
	 * frame), kept in a vertex buffer of their own: while the key is the same nothing is built or copied again, the
	 * frame only draws the buffer (decisions/0033-town-perf.md: 2.2 ms a frame on the console before)
	 */
	struct MapVerticesSlot {
		MapVerticesKey key;
		std::vector<TexturedVertex> vertices;
		std::unique_ptr<VertexBuffer<TexturedVertex>> buffer;
		size_t bufferCount = 0;
		u32 lastUsed = 0;
	};
	std::array<MapVerticesSlot, 3> m_mapSlots;
	u32 m_mapSlotClock = 0;
	
public:
	
	//! Frees both CPU and renderer buffers of map backgrounds, on level reset or renderer shutdown
	void releaseMapBuffers();
	
private:

	/*!
	 * Dual screen: what the dots of the detected entities need from the script texts and class paths, which are too
	 * slow to look at every frame for every entity of a town (owner's trace 20.10: the dots took 5-7 ms per frame on
	 * the console). Kept per entity index and computed again when the entity or its script texts change.
	 */
	struct DotClass {
		const Entity * entity = nullptr;
		std::string classPath; //!< with the pointers below: a new entity at the same address with empty scripts
		const char * script = nullptr;
		size_t scriptSize = 0;
		const char * overScript = nullptr;
		size_t overScriptSize = 0;
		bool questScript = false; //!< hasQuestScript, for NPCs
		bool questItem = false; //!< class in items/quest_item/
		bool teleporter = false; //!< a "portal" or "teleport" class whose script teleports
	};
	std::vector<DotClass> m_dotClasses;
	const DotClass & dotClass(const Entity & entity);

	//! Dual screen: whether a zone sends the player to another level, kept per zone for its controller script
	struct ZoneClass {
		const Entity * controller = nullptr;
		const char * script = nullptr;
		size_t scriptSize = 0;
		bool levelChange = false;
	};
	std::vector<ZoneClass> m_zoneClasses;

	//! A detected dot: world position (map offset not applied) and colour with its fade
	struct DetectedDot {
		Vec3f pos;
		Color color;
	};
	std::vector<DetectedDot> m_dots;
	bool m_dotsValid = false;
	//! The frame m_dots was last drawn in, and the frames since they were worked out (see drawDetectedEntities)
	PlatformInstant m_dotsFrame = 0;
	PlatformInstant m_dotsCollected = 0;
	u32 m_dotsAge = 0;
	void addDot(const Vec3f & pos, Color color);
	
	//! The dots of one map, drawn in one call (one draw call per dot before)
	std::vector<TexturedVertex> m_dotVertices;
	void emitDotVertices(const Rectf & rect, Color color);

};

extern MiniMap g_miniMap;

#endif // ARX_GUI_MINIMAP_H
