/*
 * Copyright 2018-2022 Arx Libertatis Team (see the AUTHORS file)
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

#include "scene/Tiles.h"

#include <algorithm>
#include <functional>

#include "graphics/data/Mesh.h"
#include "io/log/Logger.h"


TileData * g_tiles = nullptr;

u32 g_tilePolygonGeneration = 1;

#if ARX_COMPACT_SCENE_POLY
// 264 bytes per polygon on the 3DS before the compact layout, 152 with it
static_assert(sizeof(EERIEPOLY::tex) != 4 || sizeof(EERIEPOLY) <= 152, "compact scene polygons grew");
#endif

static void nextPolygonGeneration() {
	g_tilePolygonGeneration++;
	if(g_tilePolygonGeneration == 0) {
		g_tilePolygonGeneration = 1;
	}
}

bool TileData::isNearActiveTile(Vec3f pos, float extend) noexcept {
	
	for(auto neighbor : g_tiles->tilesAround(pos, extend)) {
		if(neighbor.active()) {
			return true;
		}
	}
	
	return false;
}

void TileData::clear() {
	
	nextPolygonGeneration();
	
	size_t lightBytes = 0;
	for(auto tile : tiles()) {
		tile.data() = BackgroundTileData();
		lightBytes += tile.lights().capacity() * sizeof(EERIE_LIGHT *);
		std::vector<EERIE_LIGHT *>().swap(tile.lights());
		tile.lightsGeneration() = 0;
	}
	m_activeTiles.reset();
	if(lightBytes) LogInfo << "Level memory cleanup: tile light lists " << lightBytes << " bytes";
	
	#if ARX_COMPACT_SCENE_POLY
	std::vector<std::array<Vec2f, 4>>().swap(m_loadUvs);
	std::vector<u32>().swap(m_loadUvStart);
	std::vector<std::pair<const EERIEPOLY *, std::array<Vec2f, 4>>>().swap(m_fluidUvs);
	#endif
	
}

void TileData::reservePolygonUvs(size_t count) {
	#if ARX_COMPACT_SCENE_POLY
	m_loadUvs.reserve(count);
	#else
	ARX_UNUSED(count);
	#endif
}

void TileData::setPolygonUvs(Vec2s tile, size_t polygon, const Vec2f uvs[4]) {
	
	#if ARX_COMPACT_SCENE_POLY
	
	arx_assert(isTileValid(tile));
	size_t index = size_t(tile.x) * size_t(MAX_BKGZ) + size_t(tile.y);
	if(m_loadUvStart.empty()) {
		m_loadUvStart.resize(size_t(MAX_BKGX) * size_t(MAX_BKGZ), 0);
	}
	if(polygon == 0) {
		m_loadUvStart[index] = u32(m_loadUvs.size());
	}
	arx_assert(m_loadUvStart[index] + polygon == m_loadUvs.size());
	m_loadUvs.push_back({ uvs[0], uvs[1], uvs[2], uvs[3] });
	
	#else
	
	EERIEPOLY & ep = get(tile).polygons()[polygon];
	for(size_t i = 0; i < 4; i++) {
		ep.v[i].uv = uvs[i];
	}
	
	#endif
	
}

Vec2f TileData::polygonUv(Vec2s tile, size_t polygon, size_t vertex) const {
	
	#if ARX_COMPACT_SCENE_POLY
	
	arx_assert(isTileValid(tile) && vertex < 4);
	if(!m_loadUvStart.empty()) {
		size_t index = size_t(m_loadUvStart[size_t(tile.x) * size_t(MAX_BKGZ) + size_t(tile.y)]) + polygon;
		arx_assert(index < m_loadUvs.size());
		return m_loadUvs[index][vertex];
	}
	
	#endif
	
	return polygonUvs(get(tile).polygons()[polygon])[vertex];
}

std::array<Vec2f, 4> TileData::polygonUvs(const EERIEPOLY & ep) const {
	
	#if ARX_COMPACT_SCENE_POLY
	
	auto it = std::lower_bound(m_fluidUvs.begin(), m_fluidUvs.end(), &ep, [](const auto & entry, const EERIEPOLY * key) {
		return std::less<const EERIEPOLY *>()(entry.first, key);
	});
	if(it != m_fluidUvs.end() && it->first == &ep) {
		return it->second;
	}
	return { Vec2f(0.f), Vec2f(0.f), Vec2f(0.f), Vec2f(0.f) };
	
	#else
	
	return { ep.v[0].uv, ep.v[1].uv, ep.v[2].uv, ep.v[3].uv };
	
	#endif
	
}

bool TileData::hasAllPolygonUvs() const noexcept {
	#if ARX_COMPACT_SCENE_POLY
	return !m_loadUvStart.empty();
	#else
	return true;
	#endif
}

void TileData::releasePolygonUvs() {
	
	#if ARX_COMPACT_SCENE_POLY
	
	if(m_loadUvStart.empty()) {
		return;
	}
	
	m_fluidUvs.clear();
	for(auto tile : tiles()) {
		const std::vector<EERIEPOLY> & polygons = tile.polygons();
		for(size_t i = 0; i < polygons.size(); i++) {
			if(polygons[i].type & (POLY_WATER | POLY_LAVA)) {
				m_fluidUvs.emplace_back(&polygons[i], m_loadUvs[m_loadUvStart[size_t(tile.x) * size_t(MAX_BKGZ)
				                                                               + size_t(tile.y)] + i]);
			}
		}
	}
	std::sort(m_fluidUvs.begin(), m_fluidUvs.end(), [](const auto & a, const auto & b) {
		return std::less<const EERIEPOLY *>()(a.first, b.first);
	});
	m_fluidUvs.shrink_to_fit();
	
	LogInfo << "Scene: kept the UVs of " << m_fluidUvs.size() << " water and lava polygons out of "
	        << m_loadUvs.size();
	
	std::vector<std::array<Vec2f, 4>>().swap(m_loadUvs);
	std::vector<u32>().swap(m_loadUvStart);
	
	#endif
	
}

static bool PointInBBox(const Vec3f & point, const Rectf & bb) {
	return (point.x <= bb.right && point.x >= bb.left && point.z <= bb.bottom && point.z >= bb.top);
}

void TileData::computeIntersectingPolygons() {
	
	nextPolygonGeneration();
	
	size_t references = 0;
	size_t slack = 0;
	
	for(auto tile : tiles()) {
		
		std::vector<EERIEPOLY *> & polygons = tile.data().polyin;
		polygons.clear();
		
		Rectf bb = tile.bounds();
		bb.left -= 10.f;
		bb.top -= 10.f;
		bb.right += 10.f;
		bb.bottom += 10.f;
		Vec2f bbcenter = tile.center();
		
		for(auto neighbour : tilesAround(tile, 2)) {
			for(EERIEPOLY & ep2 : neighbour.polygons()) {
				
				const Vec3f center = ep2.center(); // computed with ARX_COMPACT_SCENE_POLY
				if(fartherThan(bbcenter, getXZ(center), 120.f)) {
					continue;
				}
				
				bool insert = PointInBBox(center, bb);
				size_t nbvert = (ep2.type & POLY_QUAD) ? 4 : 3;
				for(size_t k = 0; !insert && k < nbvert; k++) {
					insert = PointInBBox(ep2.v[k].p, bb) || PointInBBox((ep2.v[k].p + center) * 0.5f, bb);
				}
				
				if(insert && std::find(polygons.begin(), polygons.end(), &ep2) == polygons.end()) {
					polygons.push_back(&ep2);
				}
				
			}
		}
		
		tile.maxY() = -std::numeric_limits<float>::max();
		for(EERIEPOLY * ep : polygons) {
			tile.maxY() = std::max(tile.maxY(), ep->max.y);
		}
		
		// Built once per level: drop the growth slack of push_back
		references += polygons.size();
		slack += (polygons.capacity() - polygons.size()) * sizeof(polygons[0]);
		polygons.shrink_to_fit();
		
	}
	
	LogInfo << "Scene: " << references << " polygon references in tiles, " << (slack / 1024)
	        << " KiB of growth slack freed";

}

size_t TileData::countVertices() {
	
	size_t count = 0;
	
	for(auto tile : tiles()) {
		for(const EERIEPOLY & ep : tile.polygons()) {
			count += (ep.type & POLY_QUAD) ? 4 : 3;
		}
	}
	
	return count;
}
