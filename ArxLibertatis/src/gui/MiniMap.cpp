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

#include "gui/MiniMap.h"
#include "gui/CombatHudLayout.h"

#include <cmath>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <limits>
#include <sstream>
#include <string_view>
#include <utility>

#include "core/Core.h"
#include "core/PortGameplay.h"
#include "core/Localisation.h"

#include "ai/Paths.h"
#include "game/Bestiary.h"
#include "game/EntityManager.h"
#include "game/Inventory.h"
#include "game/Levels.h"
#include "game/NPC.h"
#include "game/Player.h"
#include "script/Script.h"

#include "gui/Text.h"
#include "gui/Interface.h"

#include "graphics/Draw.h"
#include "graphics/font/Font.h"
#include "gui/Cursor.h"
#include "graphics/Math.h"
#include "graphics/data/TextureContainer.h"
#include "graphics/texture/TextureStage.h"
#include "graphics/texture/Texture.h"

#include "io/log/Logger.h"
#include "io/resource/PakReader.h"

#include "platform/profiler/Profiler.h"

#include "scene/Interactive.h"
#include "scene/SaveFormat.h"
#include "scene/Tiles.h"

#include "util/Cast.h"
#include "util/Range.h"


MiniMap g_miniMap; // TODO: remove this

static constexpr Vec2f g_mapMod(float(MAX_BKGX) / MINIMAP_MAX_X, float(MAX_BKGZ) / MINIMAP_MAX_Z);
static constexpr Vec2f g_worldToMapScale = 0.01f / g_mapMod / Vec2f(MINIMAP_MAX_X, MINIMAP_MAX_Z);

void MiniMap::validatePlayerPos(AreaId currentArea, bool blockPlayerControls, ARX_INTERFACE_BOOK_MODE bookMode) {
	
	if(m_currentArea != currentArea) {
		
		m_currentArea = currentArea;
		
		// Another level: its entities and zones may reuse the addresses the caches of the dots are keyed by
		m_dotClasses.clear();
		m_zoneClasses.clear();
		m_dots.clear();
		m_dotsValid = false;
		
		if(m_currentArea && size_t(m_currentArea) < m_miniOffset.size()) {
			float minX = std::numeric_limits<float>::max();
			float maxZ = std::numeric_limits<float>::min();
			for(auto tile : m_activeBkg->tiles()) {
				for(const EERIEPOLY & ep : tile.polygons()) {
					minX = std::min(minX, ep.min.x);
					maxZ = std::max(maxZ, ep.max.z);
				}
			}
			m_worldToMapOffset = Vec2f(-minX, maxZ) * g_worldToMapScale +
			                     m_miniOffset[m_currentArea] * (1.f / 250.f + Vec2f(1.f, -2.f) * g_worldToMapScale);
		} else {
			m_worldToMapOffset = Vec2f(0.f);
		}
		
	}
	
	if(!blockPlayerControls) {
		
		float req;
		if((m_player->Interface & INTER_PLAYERBOOK) &&
		   !(m_player->Interface & INTER_COMBATMODE) &&
		   bookMode == BOOKMODE_MINIMAP) {
			req = 20.f;
		} else {
			req = 80.f;
		}
		
		if(fartherThan(m_playerLastPos, getXZ(m_player->pos), req)) {
			m_playerLastPos = getXZ(m_player->pos);
			revealPlayerPos(getMapLevelForArea(m_currentArea));
		}
		
	}
	
}

void MiniMap::loadOffsets() {
	
	std::string iniMiniOffsets = "graph/levels/mini_offsets.ini";
	
	PakFile * file = g_resources->getFile(iniMiniOffsets.c_str());
	if(!file) {
		LogError << "Missing " << iniMiniOffsets;
		return;
	}
	
	std::istringstream iss(file->read());
	
	std::string dummy;
	
	for(u32 area = 0; area < 29; area++) { // Why 29?
		iss >> dummy >> m_miniOffset[AreaId(area)].x >> m_miniOffset[AreaId(area)].y;
		if(iss.fail()) {
			LogError << "Error parsing line " << area << " of mini_offsets.ini";
		}
		iss.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
	}
	
	m_miniOffset[AreaId(0)] = Vec2f(0, -0.5);
	m_miniOffset[AreaId(1)] = Vec2f(0, 0);
	m_miniOffset[AreaId(14)] = Vec2f(130, 0);
	m_miniOffset[AreaId(15)] = Vec2f(31, -3.5);
	
}

void MiniMap::reveal() {
	
	m_revealedGeneration++;
	
	for(MiniMapData & level : m_levels) {
		for(Vec2i tile : util::grid(Vec2i(0), Vec2i(MINIMAP_MAX_X, MINIMAP_MAX_Z))) {
			level.m_revealed[tile.x][tile.y] = 255;
		}
	}
	
}

void MiniMap::firstInit(ARXCHARACTER * pl, EntityManager * entityMng) {
	
	m_pTexDetect = nullptr;
	m_mapMarkerTexCont = nullptr;
	
	m_player = pl;
	m_playerLastPos = Vec2f(-999999.f);
	
	m_entities = entityMng;
	m_activeBkg = nullptr;
	
	
	resetLevels();
	
	m_miniOffset.fill(Vec2f(0.f));
	
	loadOffsets();
}

void MiniMap::resetLevels() {
	
	m_revealedGeneration++;
	
	for(MiniMapData & level : m_levels) {
		level.m_texContainer = nullptr;
		level.m_texLoadFailed = false;
		// Sets the whole array to 0
		memset(level.m_revealed, 0, sizeof(level.m_revealed));
	}
	
}

void MiniMap::reset() {
	
	// These caches are keyed by the old entities/geometry even when the same area is loaded again.
	releaseMapBuffers();
	std::vector<DotClass>().swap(m_dotClasses);
	std::vector<ZoneClass>().swap(m_zoneClasses);
	std::vector<DetectedDot>().swap(m_dots);
	std::vector<TexturedVertex>().swap(m_dotVertices);
	m_dotsValid = false;
	m_dotsFrame = m_dotsCollected = 0;
	m_dotsAge = 0;
	m_currentArea = { };
	m_playerLastPos = Vec2f(-999999.f);
	
	purgeTexContainer();
	resetLevels();
}

void MiniMap::purgeTexContainer() {
	
	for(MiniMapData & level : m_levels) {
		delete level.m_texContainer;
		level.m_texContainer = nullptr;
		level.m_texLoadFailed = false;
	}
	
}

void MiniMap::purgeTexContainerExcept(MapLevel keep) {
	
	for(MapLevel level : m_levels.handles()) {
		if(level != keep) {
			delete m_levels[level].m_texContainer;
			m_levels[level].m_texContainer = nullptr;
			m_levels[level].m_texLoadFailed = false;
		}
	}
	
}

static constexpr Vec2f g_playerMiniMapSize(200.f, 160.f);

static bool sameFloatBits(float a, float b) {
	u32 x;
	u32 y;
	std::memcpy(&x, &a, sizeof(x));
	std::memcpy(&y, &b, sizeof(y));
	return x == y;
}

// Dual screen: zoom of the big map above the bag relative to the corner map of the same size, and how much
// further the player reveals the map (see showPlayerMiniMapInArea and revealPlayerPos)
// 19.10, owner: "масштаб в 2 раза дальше, чтобы больше было видно коридоров и помещений" — back to the zoom of the
// corner map, the area stays the same, twice the level fits in it
static constexpr float DualBigMiniMapZoom = 1.f;
static constexpr float DualRevealRadiusFactor = 2.f;
//! Intuition above this reveals nonempty containers and secret fixtures on the map.
static constexpr float DualContainerDetectSkill = 50.f;
static constexpr Color DualQuestDotColor = Color::rgb(0.75f, 0.25f, 1.f);
static constexpr Color DualPortalDotColor = Color::rgb(0.2f, 1.f, 0.3f);

//! How far the minimap detects entities, and where their dots start to fade
struct DetectRange {
	float radius;
	float fadeStart;
	float height;
};

//! Dual screen (owner decision 20.10): the range grows with the ethereal link — 800 + 12 per point up to 2000, the
//! height tolerance 250 + 2 per point up to 450, fading over the last quarter; elsewhere the original 800 / 250
static DetectRange detectRange() {
	if(!portGameplay()) {
		return { 800.f, 600.f, 250.f };
	}
	const float skill = std::max(player.m_skillFull.etheralLink, 0.f);
	const float radius = std::min(800.f + 12.f * skill, 2000.f);
	return { radius, radius * 0.75f, std::min(250.f + 2.f * skill, 450.f) };
}

void MiniMap::showPlayerMiniMap(MapLevel level) {
	
	ARX_PROFILE_FUNC();
	
	float scale = minSizeRatio();
	const Vec2f minimapSizeScaled = g_playerMiniMapSize * scale;
	const Rect miniMapRect(Vec2i(g_size.right - s32(minimapSizeScaled.x), s32(-10 * scale)),
	                       s32(minimapSizeScaled.x),
	                       s32(minimapSizeScaled.y));
	
	drawPlayerMiniMap(level, miniMapRect, scale, 20.f);
	
}

void MiniMap::showPlayerMiniMapInArea(MapLevel level, const Rectf & area, bool combat) {
	
	ARX_PROFILE_FUNC();
	
	// The whole minimap is scaled up: map zoom, player arrow and faded border
	const float scale = std::min(area.width() / g_playerMiniMapSize.x, area.height() / g_playerMiniMapSize.y);
	if(scale <= 0.f) {
		return;
	}
	const Vec2f size = g_playerMiniMapSize * scale;
	const Rect miniMapRect(Vec2i(area.center() - size * 0.5f), s32(size.x), s32(size.y));

	// The big map is zoomed in twice as much as the corner map would be at this size and drawn brighter: the owner
	// found the explored area around the player too small to read ("карту увеличь, она маленькая")
	drawPlayerMiniMap(level, miniMapRect, scale * DualBigMiniMapZoom * combatHud::mapZoom(combat) * std::pow(1.4f, float(m_zoomStep)), 20.f * scale, 0.85f);

	m_zoomMinus = Rectf(Vec2f(8.f, 8.f), 36.f, 36.f);
	m_zoomPlus = Rectf(Vec2f(48.f, 8.f), 36.f, 36.f);
	m_zoomDrawn = g_platformTime.frameStart();
	for(int i = 0; i < 2; i++) {
		const Rectf & button = i ? m_zoomPlus : m_zoomMinus;
		const bool enabled = i ? m_zoomStep < 2 : m_zoomStep > -2;
		const bool hovered = zoomTouchTarget(Vec2f(uiMouse())) && button.contains(Vec2f(uiMouse()));
		const std::string_view label = i ? "+" : "−";
		const auto size = hFontMainMenu->getTextSize(label);
		const Vec2i pos = Vec2i(button.center()) - Vec2i(size.width() / 2, size.height() / 2);
		const Color ink = !enabled ? Color(125, 110, 85) : hovered ? Color(255, 230, 165) : Color(230, 185, 100);
		// One touch-screen pixel of dark edging and a doubled stroke keep the game font readable on paper.
		for(Vec2i offset : {Vec2i(-2, 0), Vec2i(4, 0), Vec2i(0, -2), Vec2i(0, 2), Vec2i(2, -2), Vec2i(2, 2)}) {
			hFontMainMenu->draw(pos + offset, label, Color(65, 40, 20));
		}
		hFontMainMenu->draw(pos, label, ink);
		hFontMainMenu->draw(pos + Vec2i(2, 0), label, ink);
		if(enabled && hovered) {
			cursorSetInteraction();
		}
	}

}

void MiniMap::drawPlayerMiniMap(MapLevel level, const Rect & rect, float scale, float fadeBorder, float alpha) {
	
	const float miniMapZoom = 300.f * scale; // zoom of the minimap
	const float playerSize = 4.f * scale; // red arrow size
	
	Vec2f start(0.f);
	Vec2f playerPos(0.f);
	if(level == getMapLevelForArea(m_currentArea)) {
		start = Vec2f(rect.center()) - worldToMapPos(m_player->pos, miniMapZoom);
		// The map and its dots move with the player by whole steps of two canvas pixels (one pixel of the touch
		// screen): a walking player does not build the background vertices again every frame (drawBackground)
		start = glm::round(start * 0.5f) * 2.f;
		playerPos = Vec2f(rect.center());
	}
	
	drawBackground(level, rect, start, miniMapZoom, fadeBorder, !g_dualScreenLayout,
	               g_dualScreenLayout ? 1.f : alpha);
	
	// Draw the player (red arrow)
	if(level == getMapLevelForArea(m_currentArea)) {
		drawPlayer(playerSize, playerPos, !g_dualScreenLayout);
		drawDetectedEntities(start, miniMapZoom);
	}
	
}

void MiniMap::showBookMiniMap(MapLevel level, Rect rect, float scale) {
	
	float zoom = 900.f * scale;
	
	Vec2f start(0.f);
	Vec2f playerPos(0.f);
	if(level == getMapLevelForArea(m_currentArea)) {
		start = Vec2f(rect.center()) - worldToMapPos(m_player->pos, zoom);
		playerPos = Vec2f(rect.center());
	}
	
	drawBackground(level, rect, start, zoom, 20.f * scale);
	
	if(level == getMapLevelForArea(m_currentArea)) {
		drawPlayer(6.f * scale, playerPos, false);
		drawDetectedEntities(start, zoom);
	}
	
}

void MiniMap::showBookEntireMap(MapLevel level, Rect rect, float scale) {
	
	float zoom = 250.f * scale;
	
	Vec2f start(rect.topLeft());
	
	Vec2f playerPos(0.f, 0.f);
	
	if(level == getMapLevelForArea(m_currentArea)) {
		playerPos = worldToMapPos(m_player->pos, zoom);
		playerPos += start;
	}
	
	drawBackground(level, rect, start, zoom);
	
	if(level == getMapLevelForArea(m_currentArea)) {
		drawPlayer(3.f * scale, playerPos, false);
		drawDetectedEntities(start, zoom);
	}
	
	UseRenderState state(render2D());
	
	std::array<TexturedVertex, 4> verts;
	for(TexturedVertex & vertex : verts) {
		vertex.color = Color::white.toRGB();
		vertex.w = 1;
		vertex.p.z = 0.00001f;
	}
	
	Vec2f casePos(zoom / MINIMAP_MAX_X, zoom / MINIMAP_MAX_Z);
	
	for(MapMarkerData & marker : m_mapMarkers) {
		
		if(marker.m_level != level) {
			continue;
		}
		
		Vec2f pos = marker.m_pos * 8.f * m_activeBkg->m_mul * casePos + start;
		float size = 5.f * scale;
		verts[0].color = Color::red.toRGB();
		verts[1].color = Color::red.toRGB();
		verts[2].color = Color::red.toRGB();
		verts[3].color = Color::red.toRGB();
		verts[0].p.x = (pos.x - size);
		verts[0].p.y = (pos.y - size);
		verts[1].p.x = (pos.x + size);
		verts[1].p.y = (pos.y - size);
		verts[2].p.x = (pos.x + size);
		verts[2].p.y = (pos.y + size);
		verts[3].p.x = (pos.x - size);
		verts[3].p.y = (pos.y + size);
		verts[0].uv = Vec2f(0.f);
		verts[1].uv = Vec2f(1.f, 0.f);
		verts[2].uv = Vec2f(1.f);
		verts[3].uv = Vec2f(0.f, 1.f);
		
		const Rect mouseTestRect(
			s32(verts[0].p.x),
			s32(verts[0].p.y),
			s32(verts[2].p.x),
			s32(verts[2].p.y)
		);
		
		if(mouseTestRect.contains(Vec2i(uiMouse()))) {
			if(!marker.m_text.empty()) {
				
				Rect bRect(Vec2i(rect.left, rect.bottom), s32(205 * scale), s32(63 * scale));
				
				long lLengthDraw = ARX_UNICODE_ForceFormattingInRect(hFontInGameNote, marker.m_text, bRect);
				
				ARX_UNICODE_DrawTextInRect(hFontInGameNote, Vec2f(bRect.topLeft()), float(bRect.right),
				                           marker.m_text.substr(0, lLengthDraw), Color());
				
			}
		}
		
		if(m_mapMarkerTexCont == nullptr) {
			m_mapMarkerTexCont = TextureContainer::Load("graph/interface/icons/mapmarker");
		}
		
		GRenderer->SetTexture(0, m_mapMarkerTexCont);
		
		EERIEDRAWPRIM(Renderer::TriangleFan, verts.data(), 4);
		
	}
	
}

void MiniMap::revealPlayerPos(MapLevel level) {
	
	if(size_t(level) >= m_levels.size()) {
		return;
	}
	
	float zoom = 250.f;
	// Port additions: the player reveals twice the radius, so the big map above the bag shows more than a dot at
	// the start of a level (owner's request for a bigger map; the revealed cells are saved with the game)
	float maxDistance = portGameplay() ? 6.0f * DualRevealRadiusFactor : 6.0f;
	Vec2f start(140.f, 120.f);
	Vec2f cas(zoom / MINIMAP_MAX_X, zoom / MINIMAP_MAX_Z);
	
	Vec2f playerPos = worldToMapPos(m_player->pos, zoom);
	Vec2i playerCell = Vec2i(playerPos.x / cas.x, playerPos.y / cas.y);
	
	if(   playerCell.x < 0
	   || playerCell.x >= s32(MINIMAP_MAX_X)
	   || playerCell.y < 0
	   || playerCell.y >= s32(MINIMAP_MAX_Z)
	   ) {
		return;
	}
	
	playerPos += start;
	
	Vec2i startCell = playerCell - Vec2i(s32(glm::ceil(maxDistance / cas.x)));
	Vec2i endCell = playerCell + Vec2i(s32(glm::ceil(maxDistance / cas.y)));

	Vec2i maxCell = Vec2i(MINIMAP_MAX_X - 1, MINIMAP_MAX_Z - 1);
	
	startCell = glm::clamp(startCell, Vec2i(0), maxCell);
	endCell = glm::clamp(endCell, Vec2i(0), maxCell);
	
	for(Vec2i tile : util::grid(startCell, endCell + Vec2i(1))) {
		
		Vec2f pos = start + Vec2f(tile) * cas;
		
		float d = fdist(Vec2f(pos.x + cas.x * 0.5f, pos.y), playerPos);
		if(d >= maxDistance) {
			continue;
		}
		
		float revealPercent = (maxDistance - d) * (1.f / maxDistance);
		revealPercent = std::clamp(revealPercent * 2.0f, 0.0f, 1.0f);
		
		int r = int(revealPercent * 255.f);
		
		int ucLevel = std::max(r, int(m_levels[level].m_revealed[tile.x][tile.y]));
		if(ucLevel != int(m_levels[level].m_revealed[tile.x][tile.y])) {
			m_levels[level].m_revealed[tile.x][tile.y] = util::to<unsigned char>(ucLevel);
			m_revealedGeneration++;
		}
		
	}
	
}

Vec2f MiniMap::worldToMapPos(Vec3f pos, float zoom) {
	return (Vec2f(pos.x, -pos.z) * g_worldToMapScale + m_worldToMapOffset) * zoom;
}

bool MiniMap::loadMapTexture(MapLevel level) {
	if(size_t(level) >= m_levels.size()) {
		return false;
	}
	if(!m_levels[level].m_texContainer && !m_levels[level].m_texLoadFailed) {
		res::path levelMap = "graph/levels/level" + std::to_string(u32(level)) + "/map";
		m_levels[level].m_texContainer = TextureContainer::Load(levelMap, TextureContainer::NoColorKey);
		m_levels[level].m_texLoadFailed = (m_levels[level].m_texContainer == nullptr);
	}
	return m_levels[level].m_texContainer != nullptr;
}

void MiniMap::drawBackground(MapLevel level, Rect boundaries, Vec2f start, float zoom,
                            float fadeBorder, bool invColor, float alpha) {
	
	ARX_PROFILE_FUNC();
	
	if(size_t(level) >= m_levels.size()) {
		return;
	}
	
	if(!loadMapTexture(level)) {
		return;
	}
	GRenderer->SetTexture(0, m_levels[level].m_texContainer);
	
	Vec2f d(0.f);
	if(m_levels[level].m_texContainer) {
		d = 0.04f / Vec2f(m_levels[level].m_texContainer->m_pTexture->getStoredSize());
	}
	Vec2f v2 = 100.f * d * g_mapMod;
	
	// The vertices only depend on these: while the player stands still they are not built again
	MapVerticesKey key;
	key.valid = true;
	key.level = level;
	key.boundaries = boundaries;
	key.start = start;
	key.zoom = zoom;
	key.fadeBorder = fadeBorder;
	key.alpha = alpha;
	key.texelSize = d;
	key.revealedGeneration = m_revealedGeneration;
	auto sameKey = [&key](const MapVerticesKey & other) {
		return other.valid && other.level == key.level
		       && other.boundaries == key.boundaries
		       && sameFloatBits(other.start.x, key.start.x)
		       && sameFloatBits(other.start.y, key.start.y)
		       && sameFloatBits(other.zoom, key.zoom)
		       && sameFloatBits(other.fadeBorder, key.fadeBorder)
		       && sameFloatBits(other.alpha, key.alpha)
		       && sameFloatBits(other.texelSize.x, key.texelSize.x)
		       && sameFloatBits(other.texelSize.y, key.texelSize.y)
		       && other.revealedGeneration == key.revealedGeneration;
	};
	// The slot with these vertices, or else the one least recently used (rebuilt)
	MapVerticesSlot * slot = nullptr;
	for(MapVerticesSlot & candidate : m_mapSlots) {
		if(sameKey(candidate.key)) {
			slot = &candidate;
			break;
		}
	}
	const bool reuseVertices = (slot != nullptr);
	if(!slot) {
		slot = &m_mapSlots[0];
		for(MapVerticesSlot & candidate : m_mapSlots) {
			if(candidate.lastUsed < slot->lastUsed) {
				slot = &candidate;
			}
		}
		slot->key = key;
		slot->vertices.clear();
	}
	slot->lastUsed = ++m_mapSlotClock;
	std::vector<TexturedVertex> & mapVertices = slot->vertices;
	
	Vec2f cas(zoom / MINIMAP_MAX_X, zoom / MINIMAP_MAX_Z);
	
	float fadeDiv = 0.f;
	Rect fadeBounds = boundaries;
	if(fadeBorder > 0.f) {
		fadeDiv = 1.f / fadeBorder;
		fadeBounds.left += s32(fadeBorder);
		fadeBounds.right -= s32(fadeBorder);
		fadeBounds.top += s32(fadeBorder);
		fadeBounds.bottom -= s32(fadeBorder);
	}
	
	RenderState desiredState = render2D();
	if(invColor) {
		desiredState.setBlend(BlendOne, BlendInvSrcColor);
	} else {
		desiredState.setBlend(BlendZero, BlendInvSrcColor);
	}
	UseRenderState state(desiredState);
	UseTextureState textureState(TextureStage::FilterLinear, TextureStage::WrapClamp);
	
	if(!reuseVertices) {
		
		for(Vec2i tile : util::grid(Vec2i(-2), Vec2i(MINIMAP_MAX_X, MINIMAP_MAX_X) + Vec2i(2))) {
			
			Vec2f v4 = Vec2f(tile) * g_backgroundTileSize * g_mapMod * d;
			
			Vec2f pos = start + Vec2f(tile) * cas;
			
			if((pos.x < boundaries.left)
			   || (pos.x > boundaries.right)
			   || (pos.y < boundaries.top)
			   || (pos.y > boundaries.bottom)) {
				continue; // out of bounds
			}
			
			std::array<TexturedVertex, 4> verts;
			
			verts[3].p.x = verts[0].p.x = pos.x;
			verts[1].p.y = verts[0].p.y = pos.y;
			verts[2].p.x = verts[1].p.x = pos.x + cas.x;
			verts[3].p.y = verts[2].p.y = pos.y + cas.y;
			
			verts[3].uv.x = verts[0].uv.x = v4.x;
			verts[1].uv.y = verts[0].uv.y = v4.y;
			verts[2].uv.x = verts[1].uv.x = v4.x + v2.x;
			verts[3].uv.y = verts[2].uv.y = v4.y + v2.y;
			
			float v;
			float oo = 0.f;
			
			for(size_t vert = 0; vert < 4; vert++) {
				verts[vert].color = Color::white.toRGB();
				verts[vert].w = 1;
				verts[vert].p.z = 0.00001f;

				// Array offset according to "vert"
				int iOffset = 0;
				int jOffset = 0;
				
				if(vert == 1 || vert == 2)
					iOffset = 1;
				if(vert == 2 || vert == 3)
					jOffset = 1;
				
				if(tile.x + iOffset < 0 || tile.x + iOffset >= int(MINIMAP_MAX_X)
				   || tile.y + jOffset < 0 || tile.y + jOffset >= int(MINIMAP_MAX_Z)) {
					v = 0;
				} else {
					int minx = std::min(int(tile.x) + iOffset, int(MINIMAP_MAX_X) - iOffset);
					int minz = std::min(int(tile.y) + jOffset, int(MINIMAP_MAX_Z) - jOffset);
					v = float(m_levels[level].m_revealed[minx][minz]) * (1.0f / 255);
				}
				
				if(fadeBorder > 0.f) {
					
					float _px = verts[vert].p.x - fadeBounds.left;
					
					if(_px < 0.f) {
						v = 0.f;
					} else if(_px < fadeBorder) {
						v *= _px * fadeDiv;
					}
					
					_px = fadeBounds.right - verts[vert].p.x;
					
					if(_px < 0.f) {
						v = 0.f;
					} else if(_px < fadeBorder) {
						v *= _px * fadeDiv;
					}
					
					_px = verts[vert].p.y - fadeBounds.top;
					
					if(_px < 0.f) {
						v = 0.f;
					} else if(_px < fadeBorder) {
						v *= _px * fadeDiv;
					}
					
					_px = fadeBounds.bottom - verts[vert].p.y;
					
					if(_px < 0.f) {
						v = 0.f;
					} else if(_px < fadeBorder) {
						v *= _px * fadeDiv;
					}
				}
				
				verts[vert].color = Color::gray(v * alpha).toRGB();
				
				oo += v;
			}
			
			if(oo > 0.f) {
				mapVertices.push_back(verts[0]);
				mapVertices.push_back(verts[1]);
				mapVertices.push_back(verts[2]);
				mapVertices.push_back(verts[0]);
				mapVertices.push_back(verts[2]);
				mapVertices.push_back(verts[3]);
			}
			
		}
		
		// Into the slot's buffer, grown in steps of 1024 vertices
		slot->bufferCount = 0;
		if(!mapVertices.empty()) {
			if(!slot->buffer || slot->buffer->capacity() < mapVertices.size()) {
				slot->buffer.reset();
				const size_t capacity = (mapVertices.size() + 1023) / 1024 * 1024;
				slot->buffer = GRenderer->createVertexBufferTL(capacity, Renderer::Static);
			}
			if(slot->buffer) {
				slot->buffer->setData(mapVertices.data(), mapVertices.size());
				slot->bufferCount = mapVertices.size();
			}
		}
		
	}
	
	if(slot->bufferCount > 0) {
		slot->buffer->draw(Renderer::TriangleList, slot->bufferCount);
	} else if(!mapVertices.empty()) {
		EERIEDRAWPRIM(Renderer::TriangleList, mapVertices.data(), mapVertices.size());
	}
	
}

void MiniMap::releaseMapBuffers() {
	size_t cpuBytes = 0, bufferBytes = 0;
	for(MapVerticesSlot & slot : m_mapSlots) {
		cpuBytes += slot.vertices.capacity() * sizeof(TexturedVertex);
		if(slot.buffer) bufferBytes += slot.buffer->capacity() * sizeof(TexturedVertex);
		slot.buffer.reset();
		std::vector<TexturedVertex>().swap(slot.vertices);
		slot.bufferCount = 0;
		slot.key.valid = false;
		slot.lastUsed = 0;
	}
	m_mapSlotClock = 0;
	if(cpuBytes || bufferBytes) {
		LogInfo << "Level memory cleanup: minimap vertices " << cpuBytes << " bytes, render buffers "
		        << bufferBytes << " bytes";
	}
}

void MiniMap::drawPlayer(float playerSize, Vec2f playerPos, bool alphaBlending) {
	
	GRenderer->SetAntialiasing(true);
	
	std::array<TexturedVertex, 4> verts;
	for(TexturedVertex & vertex : verts) {
		vertex.color = Color::red.toRGB();
		vertex.w = 1;
		vertex.p.z = 0.00001f;
	}
	
	Vec2f r1(0.f, -playerSize * 1.8f);
	Vec2f r2(-playerSize * 0.5f, playerSize);
	Vec2f r3(playerSize * 0.5f, playerSize);
	
	float angle = glm::radians(m_player->angle.getYaw());
	float ca = std::cos(angle);
	float sa = std::sin(angle);
	
	verts[0].p.x = (playerPos.x + r2.x * ca + r2.y * sa);
	verts[0].p.y = (playerPos.y + r2.y * ca - r2.x * sa);
	verts[1].p.x = (playerPos.x + r1.x * ca + r1.y * sa);
	verts[1].p.y = (playerPos.y + r1.y * ca - r1.x * sa);
	verts[2].p.x = (playerPos.x + r3.x * ca + r3.y * sa);
	verts[2].p.y = (playerPos.y + r3.y * ca - r3.x * sa);
	
	GRenderer->ResetTexture(0);
	
	UseRenderState state(alphaBlending ? render2D().blend(BlendOne, BlendInvSrcColor) : render2D());
	
	EERIEDRAWPRIM(Renderer::TriangleFan, verts.data());
	
	GRenderer->SetAntialiasing(false);
	
}

void MiniMap::addDot(const Vec3f & pos, Color color) {
	m_dots.push_back({ pos, color });
}

void MiniMap::emitDotVertices(const Rectf & rect, Color color) {
	
	// The quad of EERIEDrawBitmap (CreateBitmap) as two triangles
	Rectf r = rect;
	r.move(-.5f, -.5f);
	const Vec2f uv = m_pTexDetect ? m_pTexDetect->uv : Vec2f(0.f);
	const ColorRGBA col = color.toRGBA();
	const TexturedVertex v0(Vec3f(r.topLeft(), 0.f), 1.f, col, Vec2f(0.f, 0.f));
	const TexturedVertex v1(Vec3f(r.topRight(), 0.f), 1.f, col, Vec2f(uv.x, 0.f));
	const TexturedVertex v2(Vec3f(r.bottomRight(), 0.f), 1.f, col, Vec2f(uv.x, uv.y));
	const TexturedVertex v3(Vec3f(r.bottomLeft(), 0.f), 1.f, col, Vec2f(0.f, uv.y));
	m_dotVertices.push_back(v0);
	m_dotVertices.push_back(v1);
	m_dotVertices.push_back(v2);
	m_dotVertices.push_back(v0);
	m_dotVertices.push_back(v2);
	m_dotVertices.push_back(v3);
	
}

void MiniMap::drawDetectedEntities(Vec2f start, float zoom) {
	
	ARX_PROFILE_FUNC();
	
	if(!m_pTexDetect) {
		m_pTexDetect = TextureContainer::Load("graph/particles/flare");
	}
	
	// The dots are worked out anew every frame, or under load (adaptive quality, decisions/0033-town-perf.md) every
	// ctrMiniMapDotPeriod frames: in between the last list is drawn at the current map position (the player arrow and
	// the map move every frame, the dots of moving NPCs follow in steps). Two maps in one frame (the book) share it.
	const PlatformInstant frame = g_platformTime.frameStart();
	if(frame != m_dotsFrame) {
		m_dotsFrame = frame;
		m_dotsAge++;
		u32 period = 1;
		#if ARX_HAVE_3DS
		period = ctrMiniMapDotPeriod();
		#endif
		// A list from long ago (the map or book closed in between) is never shown again
		if(!m_dotsValid || m_dotsAge >= period || frame - m_dotsCollected > PlatformDuration(500ms)) {
			m_dots.clear();
			collectDetectedDots();
			m_dotsValid = true;
			m_dotsAge = 0;
			m_dotsCollected = frame;
		}
	}
	
	m_dotVertices.clear();
	const float size = 5.f * zoom / 250.f;
	for(const DetectedDot & dot : m_dots) {
		Vec2f fp = start + worldToMapPos(dot.pos + Vec3f(-100.f, 0.f, 200.f), zoom);
		emitDotVertices(Rectf(fp, size, size), dot.color);
	}
	
	if(!m_dotVertices.empty()) {
		UseRenderState state(render2D().blendAdditive());
		GRenderer->SetTexture(0, m_pTexDetect);
		EERIEDRAWPRIM(Renderer::TriangleList, m_dotVertices.data(), m_dotVertices.size());
	}
	
}

bool MiniMap::isAuraEnemy(const Entity & npc, bool includePersistentHostility) {
	if(!(npc.ioflags & IO_NPC) || npc == *entities.player() || npc.show != SHOW_FLAG_IN_SCENE
	   || npc._npcdata->lifePool.current <= 0.f || (npc.gameFlags & GFLAG_MEGAHIDE)) {
		return false;
	}
	// Auras sense enemies at eight metres regardless of the player's detection skill or the NPC's fDetect.
	if(fdist(getXZ(player.pos), getXZ(npc.pos)) > 800.f
	   || glm::abs(entities.player()->pos.y - npc.pos.y) > 250.f) {
		return false;
	}
	const bool fightsPlayer = (npc._npcdata->behavior & BEHAVIOUR_FIGHT) && npc.targetinfo == EntityHandle_Player;
	// A hit can switch a hostile NPC to LOOK_FOR or FLEE, dropping BEHAVIOUR_FIGHT.
	// Keep its status visible while the script still considers the player an enemy.
	if(includePersistentHostility && GETVarValueLong(npc.m_variables, "\xA7" "enemy") == 1) {
		return true;
	}
	// Ratman tricks temporarily use FRIENDLY to steer movement; they remain hostile aura targets.
	const bool hostileRatmanTrick = npc.className() == "ratman_base"
	    && GETVarValueLong(npc.m_variables, "\xA7" "enemy") == 1
	    && GETVarValueLong(npc.m_variables, "\xA7" "teleportmode") != 0;
	return fightsPlayer || hostileRatmanTrick || (!dotClass(npc).questScript && isEnemy(&npc));
}

bool MiniMap::hasNearbyEnemy() {
	for(const Entity & npc : entities.inScene(IO_NPC)) {
		if(isAuraEnemy(npc)) {
			return true;
		}
	}
	return false;
}

void MiniMap::collectDetectedDots() {
	
	const EntityManager & ents = *m_entities;
	const DetectRange range = detectRange();
	for(Entity & npc : entities.inScene(IO_NPC)) {
		
		if(npc == *entities.player()) {
			continue; // only NPCs can be detected
		}
		
		if(npc._npcdata->lifePool.current < 0.f) {
			continue; // don't show dead NPCs
		}
		
		if((npc.gameFlags & GFLAG_MEGAHIDE)) {
			continue; // don't show hidden NPCs
		}
		
		if(npc._npcdata->fDetect < 0) {
			continue; // don't show undetectable NPCs
		}
		
		if(player.m_skillFull.etheralLink < npc._npcdata->fDetect) {
			continue; // the player doesn't have enough skill to detect this NPC
		}
		
		float d = fdist(getXZ(m_player->pos), getXZ(npc.pos));
		if(d > range.radius || glm::abs(ents.player()->pos.y - npc.pos.y) > range.height) {
			continue; // the NPC is too far away to be detected
		}
		
		float col = 1.f;
		
		if(d > range.fadeStart) {
			col = 1.f - (d - range.fadeStart) * (1.0f / (range.radius - range.fadeStart));
		}
		
		// Dual screen (owner decision 20.10): quest NPCs (hasQuestScript: real quests, not tutorial hints) are purple, the other NPCs that are no
		// threat (not isEnemy: not fighting or friendly — traders, townsfolk, animals) blue, the enemies red as before.
		// One that fights the player right now (fighting with the player as its target) is red all the same.
		Color color = Color::red;
		if(portGameplay()) {
			const bool fightsPlayer = (npc._npcdata->behavior & BEHAVIOUR_FIGHT) && npc.targetinfo == EntityHandle_Player;
			if(!fightsPlayer && dotClass(npc).questScript) {
				color = DualQuestDotColor;
			} else if(!fightsPlayer && !isEnemy(&npc)) {
				color = Color::rgb(0.2f, 0.4f, 1.f);
			}
		}
		addDot(npc.pos, color * col);
	}
	
	// Dots of items, containers and level exits belong to the additions, the original map has the NPCs only
	if(portGameplay()) {
		{
			ARX_PROFILE(MiniMap items);
			collectDetectedItems();
		}
		{
			ARX_PROFILE(MiniMap portals);
			collectDetectedPortals();
		}
	}
	
}

//! A quest item: its class is in items/quest_item/ (item scripts are not looked at: the quest test of NPC scripts
//! marked the weapons of corpses and other ordinary items, owner's report 20.10)
static bool isQuestItem(const Entity & entity) {
	return (entity.ioflags & IO_ITEM) && entity.classPath().string().find("/items/quest_item/") != std::string::npos;
}

static bool holdsSomething(const Entity & entity) {
	if(entity.inventory) {
		for(auto slot : entity.inventory->slots()) {
			if(slot.entity) {
				return true;
			}
		}
	}
	return false;
}

void MiniMap::collectDetectedItems() {
	
	// Dual screen (owner decisions 20.10), in the range of the NPCs: quest items lying in the world are purple and the
	// other items lying in the world white (those the player carries are not in the scene); with intuition above 50
	// the chests, barrels and crates that still hold something are yellow — corpses (NPCs) and empty containers are
	// left out
	const bool showContainers = player.m_skillFull.intuition > DualContainerDetectSkill;
	const DetectRange range = detectRange();
	const Vec2f playerXZ = getXZ(m_player->pos);
	const float playerY = entities.player()->pos.y;
	for(Entity & entity : entities.inScene(IO_ITEM | IO_FIX)) {
		
		if((entity.gameFlags & GFLAG_MEGAHIDE)) {
			continue;
		}
		
		// The range first: a town has hundreds of props and items, most of them far away
		if(glm::abs(playerY - entity.pos.y) > range.height) {
			continue;
		}
		float d = fdist(playerXZ, getXZ(entity.pos));
		if(d > range.radius) {
			continue;
		}
		
		Color color;
		if(dotClass(entity).questItem) {
			color = DualQuestDotColor;
		} else if(showContainers && (holdsSomething(entity)
		          || ((entity.ioflags & IO_FIX) && entity.secretvalue >= 0))) {
			color = Color::yellow;
		} else if((entity.ioflags & IO_ITEM) && !(entity.ioflags & (IO_MOVABLE | IO_FIX))
		          && (entity.gameFlags & GFLAG_INTERACTIVITY)) {
			// Only what can go into the inventory: buckets, piles and other movable props are left out (owner 20.10)
			color = Color::white;
		} else {
			continue;
		}
		
		float col = 1.f;
		if(d > range.fadeStart) {
			col = 1.f - (d - range.fadeStart) * (1.0f / (range.radius - range.fadeStart));
		}
		
		addDot(entity.pos, color * col);
	}
	
}

//! The (lowercase) script text has a TELEPORT command; with level, one with the -l flag (to another level)
static bool hasTeleport(std::string_view text, bool level) {
	constexpr std::string_view command = "teleport -";
	for(size_t pos = text.find(command); pos != std::string_view::npos; pos = text.find(command, pos + 1)) {
		if(pos != 0 && !std::isspace(static_cast<unsigned char>(text[pos - 1])) && text[pos - 1] != '{') {
			continue;
		}
		if(!level) {
			return true;
		}
		for(size_t i = pos + command.size(); i < text.size() && std::isalpha(static_cast<unsigned char>(text[i])); i++) {
			if(text[i] == 'l') {
				return true;
			}
		}
	}
	return false;
}

//! The controller script teleports the player to another level when its zone is entered (TELEPORT -l in the zone
//! handler)
static bool hasLevelChangeZoneHandler(std::string_view text) { // loadScript lowercases the text
	constexpr std::string_view handler = "on controlledzone_enter";
	size_t begin = text.find(handler);
	if(begin == std::string_view::npos) {
		return false;
	}
	begin += handler.size();
	const size_t end = std::min(text.find("\non ", begin), text.size()); // up to the next handler
	return hasTeleport(text.substr(begin, end - begin), true);
}

const MiniMap::DotClass & MiniMap::dotClass(const Entity & entity) {
	
	const size_t index = size_t(entity.index());
	if(index >= m_dotClasses.size()) {
		m_dotClasses.resize(index + 1);
	}
	
	DotClass & entry = m_dotClasses[index];
	if(entry.entity == &entity && entry.classPath == entity.classPath().string()
	   && entry.script == entity.script.data.data() && entry.scriptSize == entity.script.data.size()
	   && entry.overScript == entity.over_script.data.data()
	   && entry.overScriptSize == entity.over_script.data.size()) {
		return entry;
	}
	
	entry.entity = &entity;
	entry.classPath = entity.classPath().string();
	entry.script = entity.script.data.data();
	entry.scriptSize = entity.script.data.size();
	entry.overScript = entity.over_script.data.data();
	entry.overScriptSize = entity.over_script.data.size();
	entry.questScript = (entity.ioflags & IO_NPC) && hasQuestScript(entity);
	entry.questItem = isQuestItem(entity);
	const std::string & className = entity.className();
	entry.teleporter = (className.find("portal") != std::string::npos || className.find("teleport") != std::string::npos)
	                   && (hasTeleport(entity.script.data, false) || hasTeleport(entity.over_script.data, false));
	
	return entry;
}

void MiniMap::collectDetectedPortals() {
	
	// Dual screen (owner decision 20.10): active level transitions and magic portals are green, seen without any skill
	// in the range of the other dots — the zones whose controller teleports the player to another level on entering,
	// and the shown teleporter entities (class with "portal" or "teleport" whose script teleports)
	const DetectRange range = detectRange();
	
	auto drawDot = [&](const Vec3f & pos) {
		float d = fdist(getXZ(m_player->pos), getXZ(pos));
		if(d > range.radius || glm::abs(entities.player()->pos.y - pos.y) > range.height) {
			return;
		}
		float col = 1.f;
		if(d > range.fadeStart) {
			col = 1.f - (d - range.fadeStart) * (1.0f / (range.radius - range.fadeStart));
		}
		addDot(pos, DualPortalDotColor * col);
	};
	
	if(m_zoneClasses.size() != g_zones.size()) {
		m_zoneClasses.assign(g_zones.size(), ZoneClass());
	}
	for(size_t i = 0; i < g_zones.size(); i++) {
		const Zone & zone = g_zones[i];
		if(zone.controled.empty() || zone.pathways.empty()) {
			continue;
		}
		const Entity * controller = entities.getById(zone.controled);
		if(!controller || (controller->gameFlags & GFLAG_MEGAHIDE)) {
			continue; // a megahidden controller gets no script events
		}
		ZoneClass & entry = m_zoneClasses[i];
		if(entry.controller != controller || entry.script != controller->script.data.data()
		   || entry.scriptSize != controller->script.data.size()) {
			entry.controller = controller;
			entry.script = controller->script.data.data();
			entry.scriptSize = controller->script.data.size();
			entry.levelChange = hasLevelChangeZoneHandler(controller->script.data);
		}
		if(entry.levelChange) {
			drawDot(Vec3f((zone.bbmin.x + zone.bbmax.x) * 0.5f, zone.pos.y, (zone.bbmin.z + zone.bbmax.z) * 0.5f));
		}
	}
	
	for(Entity & entity : entities.inScene(IO_FIX | IO_ITEM)) {
		if((entity.gameFlags & (GFLAG_MEGAHIDE | GFLAG_INVISIBILITY))) {
			continue;
		}
		if(dotClass(entity).teleporter) {
			drawDot(entity.pos);
		}
	}
	
}

void MiniMap::clearMarkerTexCont() {
	m_mapMarkerTexCont = nullptr;
}

void MiniMap::load(const SavedMiniMap * saved, size_t size) {
	m_revealedGeneration++;
	std::copy(saved, saved + size, m_levels.begin());
}

void MiniMap::save(SavedMiniMap * toSave, size_t size) {
	std::copy(m_levels.begin(), m_levels.begin() + size, toSave);
}

void MiniMap::mapMarkerInit(size_t reserveSize) {
	m_mapMarkers.clear();
	
	if(reserveSize > 0)
		m_mapMarkers.reserve(reserveSize);
}

int MiniMap::mapMarkerGetID(std::string_view name) {
	
	for(size_t i = 0; i < m_mapMarkers.size(); i++) {
		if(m_mapMarkers[i].m_name == name) {
			return i;
		}
	}
	
	return -1;
}

void MiniMap::mapMarkerAdd(const Vec2f & pos, MapLevel level, std::string && name) {
	
	int num = mapMarkerGetID(name);
	
	if(num >= 0) {
		// Already exists, update it
		m_mapMarkers[num].m_level = level;
		m_mapMarkers[num].m_pos.x = pos.x;
		m_mapMarkers[num].m_pos.y = pos.y;
		return;
	}
	
	// Else, create one
	MapMarkerData newMMD;
	newMMD.m_level = level;
	newMMD.m_pos.x = pos.x;
	newMMD.m_pos.y = pos.y;
	newMMD.m_name = std::move(name);
	newMMD.m_text = getLocalised(newMMD.m_name);
	m_mapMarkers.push_back(newMMD);
}

void MiniMap::mapMarkerRemove(std::string_view name) {
	
	int num = mapMarkerGetID(name);
	
	if(num < 0) {
		return; // Doesn't exist
	}
	
	m_mapMarkers.erase(m_mapMarkers.begin() + num);
}

size_t MiniMap::mapMarkerCount() {
	return m_mapMarkers.size();
}

MiniMap::MapMarkerData MiniMap::mapMarkerGet(size_t id) {
	
	arx_assert(id < m_mapMarkers.size());
	return m_mapMarkers[id];
}

void MiniMap::setActiveBackground(TileData * activeBkg) {
	m_activeBkg = activeBkg;
}


bool MiniMap::zoomTouchTarget(Vec2f pos) const {
	return g_dualScreenLayout && (player.Interface & (INTER_INVENTORY | INTER_COMBATMODE))
	       && !(player.Interface & INTER_PLAYERBOOK) && !g_note.isOpen()
	       && g_platformTime.frameStart() - m_zoomDrawn < PlatformDuration(100ms)
	       && (m_zoomMinus.contains(pos) || m_zoomPlus.contains(pos));
}

void MiniMap::clickZoom(Vec2f pos) {
	if(zoomTouchTarget(pos)) {
		m_zoomStep = std::clamp(m_zoomStep + (m_zoomPlus.contains(pos) ? 1 : -1), -2, 2);
	}
}
