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

#ifndef ARX_SCENE_ROOMS_H
#define ARX_SCENE_ROOMS_H

#include <memory>
#include <vector>

#include <boost/container/small_vector.hpp>

#include "graphics/BaseGraphicsTypes.h"
#include "graphics/GraphicsTypes.h"
#include "math/Types.h"
#include "platform/Platform.h"
#include "util/HandleContainer.h"


struct RoomPortal {
	
	Vec3f p[4] = { Vec3f(0.f), Vec3f(0.f), Vec3f(0.f), Vec3f(0.f) };
	Plane plane;
	Sphere bounds;
	float minY = 0.f;
	float maxY = 0.f;
	
	RoomHandle room0 = RoomHandle(0); // facing normal
	RoomHandle room1 = RoomHandle(0);
	
	short useportal = 0;
	
	constexpr RoomPortal() arx_noexcept_default
	
};

struct EP_DATA {
	
	Vec2s tile = Vec2s(0);
	short idx = 0;
	
	constexpr EP_DATA() arx_noexcept_default
	
};

/*!
 * Consecutive Room::epdata entries with a sphere around the polygons that the room culling may draw (textured, not
 * POLY_IGNORE / POLY_NODRAW / POLY_HIDE): it contains each of their bounding spheres (EERIEPOLY::center,
 * EERIEPOLY::radius) with a margin for rounding, so a plane test that rejects it rejects each of those polygons too.
 * The chunks of a room cover its epdata in order (built with the vertex buffer by ComputePortalVertexBuffer).
 */
struct RoomPolygonChunk {
	
	//! Negative radius if the chunk has no polygon that may be drawn, infinite if no finite bound was found
	Sphere bounds;
	
	//! Number of epdata entries in the chunk (at least 1)
	u16 count = 0;
	
	constexpr RoomPolygonChunk() arx_noexcept_default
	
};

/*!
 * A sphere around the bounding sphere of the polygon of one Room::epdata entry, in the same way as for
 * RoomPolygonChunk: center = chunk center + offset * unit, radius = radius * unit.
 */
struct RoomPolygonSphere {
	
	static constexpr float unit = 0.125f;
	//! radius value of an entry that the room culling never draws (untextured or hidden polygon)
	static constexpr u16 hidden = 0xffff;
	//! radius value of an entry without a bound (only the exact test of the polygon applies)
	static constexpr u16 unbounded = 0xfffe;
	
	s16 offset[3] = { 0, 0, 0 };
	u16 radius = unbounded;
	
	constexpr RoomPolygonSphere() arx_noexcept_default
	
};

struct Room {
	
	std::vector<PortalHandle> portals;
	std::vector<EP_DATA> epdata;
	std::vector<unsigned short> indexBuffer;
	std::unique_ptr<VertexBuffer<SMY_VERTEX>> pVertexBuffer;
	std::vector<TextureContainer *> ppTextureContainer;
	// The culling data below is set whenever pVertexBuffer is
	//! The tiles of epdata, each once, in the order of their first entry
	std::vector<Vec2s> polygonTiles;
	std::vector<RoomPolygonChunk> polygonChunks;
	//! One per epdata entry, or none if the level has too many entries
	std::vector<RoomPolygonSphere> polygonSpheres;
	
};

struct RoomData {
	
	typedef boost::container::small_vector<EERIE_FRUSTRUM, 8> Frustums;
	
	util::HandleVector<RoomHandle, Room> rooms;
	util::HandleVector<PortalHandle, RoomPortal> portals;
	
	util::HandleVector<RoomHandle, Frustums> frustums;
	std::vector<RoomHandle> visibleRooms;
	
	//! Rooms whose batch index counts may have been filled since ARX_PORTALS_InitDrawnRooms() last cleared them
	std::vector<RoomHandle> indexedRooms;
	
};

extern RoomData * g_rooms;

#endif // ARX_SCENE_ROOMS_H
