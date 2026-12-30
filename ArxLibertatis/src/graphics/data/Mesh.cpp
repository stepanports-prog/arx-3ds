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
// Copyright (c) 1999 ARKANE Studios SA. All rights reserved

#include "graphics/data/Mesh.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <exception>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <boost/scoped_array.hpp>

#include "ai/Anchors.h"
#include "ai/PathFinder.h"
#include "ai/PathFinderManager.h"

#include "animation/Animation.h"
#include "animation/AnimationRender.h"

#include "core/Config.h"
#include "core/Core.h"
#include "core/GameTime.h"

#include "game/EntityManager.h"
#include "game/NPC.h"
#include "game/Player.h"

#include "gui/LoadLevelScreen.h"

#include "graphics/Draw.h"
#include "graphics/Math.h"
#include "graphics/VertexBuffer.h"
#include "graphics/data/TextureContainer.h"
#include "graphics/data/FastSceneFormat.h"
#include "graphics/particle/ParticleEffects.h"
#include "graphics/texture/Texture.h"
#if ARX_HAVE_3DS
#include "graphics/ctr/CtrTexture.h"
#endif

#include "io/resource/ResourcePath.h"
#include "io/fs/FileStream.h"
#include "io/resource/PakReader.h"
#include "io/fs/Filesystem.h"
#include "io/Blast.h"
#include "io/ChunkedBuffer.h"
#include "io/log/Logger.h"

#include "platform/LoadTrace.h"
#include "platform/profiler/Profiler.h"

#include "scene/Interactive.h"
#include "scene/LevelPrefetch.h"
#include "scene/Light.h"
#include "scene/Rooms.h"
#include "scene/Scene.h"
#include "scene/Tiles.h"

#include "util/AlignedCopy.h"
#include "util/Cast.h"
#include "util/Range.h"
#include "util/String.h"

static bool IntersectLinePlane(const Vec3f & l1, const Vec3f & l2, const EERIEPOLY & ep, Vec3f * intersect) {
	
	Vec3f v = l2 - l1;
	
	float d = glm::dot(v, ep.norm);
	
	if(d != 0.0f) {
		Vec3f v1 = ep.center() - l2;
		d = glm::dot(v1, ep.norm) / d;
		
		*intersect = (v * d) + l2;
		
		return true;
	}

	return false;
}

static bool RayIn3DPolyNoCull(const Vec3f & start, const Vec3f & end, const EERIEPOLY & epp) {
	
	Vec3f dir = end - start;
	
	Vec3f hit;
	if(arx::intersectLineTriangle(start, dir, epp.v[0].p, epp.v[1].p, epp.v[2].p, hit)) {
		if(hit.x >= 0.f && hit.x <= 1.f) {
			return true;
		}
	}
	
	if((epp.type & POLY_QUAD)) {
		if(arx::intersectLineTriangle(start, dir, epp.v[1].p, epp.v[3].p, epp.v[2].p, hit)) {
			if(hit.x >= 0.f && hit.x <= 1.f) {
				return true;
			}
		}
	}
	
	return false;
}

bool RayCollidingPoly(const Vec3f & orgn, const Vec3f & dest, const EERIEPOLY & ep, Vec3f * hit)
{
	if(IntersectLinePlane(orgn, dest, ep, hit)) {
		if(RayIn3DPolyNoCull(orgn, dest, ep))
			return true;
	}

	return false;
}

long MakeTopObjString(Entity * entity, std::string & dest) {
	
	if(!entity) {
		return -1;
	}
	
	EERIE_3D_BBOX box;
	box.reset();
	for(const EERIE_VERTEX & vertex : entity->obj->vertexWorldPositions) {
		box.add(vertex.v);
	}
	box.min.y -= 5.f;
	box.max.y -= 5.f;
	
	dest = "";
	
	for(const Entity & other : entities.inScene(IO_NPC | IO_ITEM)) {
		if(&other != entity) {
			if(other.pos.x > box.min.x && other.pos.x < box.max.x && other.pos.z > box.min.z && other.pos.z < box.max.z) {
				float offset = (&other == entities.player() ? 10.f : 0.f);
				if(glm::abs(other.pos.y - offset - box.min.y) < 40.f + offset) {
					if(!dest.empty()) {
						dest += ' ';
					}
					dest += other.idString();
				}
			}
		}
	}
	
	if(dest.empty()) {
		dest = "none";
	}
	
	return -1;
}


EERIEPOLY * CheckInPoly(const Vec3f & poss, float * needY) {
	
	auto tile = g_tiles->getTile(poss);
	
	if(tile.y <= 0 || tile.y >= g_tiles->m_size.y - 1 || tile.x <= 0 || tile.x >= g_tiles->m_size.x - 1) {
		return nullptr;
	}
	
	float rx = poss.x - float(tile.x) * g_backgroundTileSize.x;
	float rz = poss.z - float(tile.y) * g_backgroundTileSize.y;
	
	Vec2s min = tile;
	Vec2s max = tile;
	
	if(rz < -40.f) {
		min.y = util::to<s16>(tile.y - 1);
		max.y = util::to<s16>(tile.y - 1);
	} else if(rz < 40.f) {
		min.y = util::to<s16>(tile.y - 1);
		max.y = util::to<s16>(tile.y);
	} else if(rz > 60.f) {
		min.y = util::to<s16>(tile.y);
		max.y = util::to<s16>(tile.y + 1);
	}
	
	if(rx < -40.f) {
		min.x = util::to<s16>(tile.x - 1);
		max.x = util::to<s16>(tile.x - 1);
	} else if(rx < 40.f) {
		min.x = util::to<s16>(tile.x - 1);
		max.x = util::to<s16>(tile.x);
	} else if(rx > 60.f) {
		min.x = util::to<s16>(tile.x);
		max.x = util::to<s16>(tile.x + 1);
	}
	
	EERIEPOLY * found = nullptr;
	float foundY = 0.f;
	
	// TODO why is tile.intersectingPolygons() not enough?
	for(auto neighbour : g_tiles->tilesIn(min, max + Vec2s(1))) {
		for(EERIEPOLY & polygon : neighbour.intersectingPolygons()) {
			if(poss.x >= polygon.min.x && poss.x <= polygon.max.x
			   && poss.z >= polygon.min.z && poss.z <= polygon.max.z
			   && !(polygon.type & (POLY_WATER | POLY_TRANS | POLY_NOCOL))
			   && polygon.max.y >= poss.y && &polygon != found
			   && PointIn2DPolyXZ(&polygon, poss.x, poss.z)
			   && GetTruePolyY(&polygon, poss, &rz)
			   && rz >= poss.y && (!found || rz <= foundY)) {
				found = &polygon;
				foundY = rz;
			}
		}
	}
	
	if(needY) {
		*needY = foundY;
	}
	
	return found;
}

EERIEPOLY * CheckTopPoly(const Vec3f & pos) {
	
	auto tile = g_tiles->getTile(pos);
	if(!tile) {
		return nullptr;
	}
	
	EERIEPOLY * found = nullptr;
	for(EERIEPOLY & polygon : tile.intersectingPolygons()) {
		
		if((!(polygon.type & (POLY_WATER | POLY_TRANS | POLY_NOCOL)))
		   && (polygon.min.y < pos.y)
		   && (pos.x >= polygon.min.x) && (pos.x <= polygon.max.x)
		   && (pos.z >= polygon.min.z) && (pos.z <= polygon.max.z)
		   && (PointIn2DPolyXZ(&polygon, pos.x, pos.z))) {
			
			if((glm::abs(polygon.max.y - polygon.min.y) > 50.f) && (pos.y - polygon.center().y < 60.f)) {
				continue;
			}
			
			if(polygon.tex != nullptr) {
				if(found == nullptr || polygon.min.y > found->min.y) {
					found = &polygon;
				}
			}
		}
		
	}
	
	return found;
}

bool IsAnyPolyThere(float x, float z) {
	
	auto tile = g_tiles->getTile(Vec3f(x, 0.f, z));
	if(!tile) {
		return false;
	}
	
	for(const EERIEPOLY & polygon : tile.intersectingPolygons()) {
		if(PointIn2DPolyXZ(&polygon, x, z)) {
			return true;
		}
	}
	
	return false;
}

EERIEPOLY * GetMinPoly(const Vec3f & pos) {
	
	auto tile = g_tiles->getTile(pos);
	if(!tile) {
		return nullptr;
	}
	
	EERIEPOLY * found = nullptr;
	float foundy = 0.0f;
	
	for(EERIEPOLY & polygon : tile.intersectingPolygons()) {
		
		if(polygon.type & (POLY_WATER | POLY_TRANS | POLY_NOCOL)) {
			continue;
		}
		
		if(PointIn2DPolyXZ(&polygon, pos.x, pos.z)) {
			float ret;
			if(GetTruePolyY(&polygon, pos, &ret)) {
				if(!found || ret > foundy) {
					found = &polygon;
					foundy = ret;
				}
			}
		}
		
	}
	
	return found;
}

EERIEPOLY * GetMaxPoly(const Vec3f & pos) {
	
	auto tile = g_tiles->getTile(pos);
	if(!tile) {
		return nullptr;
	}
	
	EERIEPOLY * found = nullptr;
	float foundy = 0.0f;
	
	for(EERIEPOLY & polygon : tile.intersectingPolygons()) {
		
		if(polygon.type & (POLY_WATER | POLY_TRANS | POLY_NOCOL)) {
			continue;
		}
		
		if(PointIn2DPolyXZ(&polygon, pos.x, pos.z)) {
			float ret;
			if(GetTruePolyY(&polygon, pos, &ret)) {
				if(!found || ret < foundy) {
					found = &polygon;
					foundy = ret;
				}
			}
		}
		
	}
	
	return found;
}

EERIEPOLY * EEIsUnderWater(const Vec3f & pos) {
	
	auto tile = g_tiles->getTile(pos);
	if(!tile) {
		return nullptr;
	}
	
	EERIEPOLY * found = nullptr;
	
	for(EERIEPOLY & polygon : tile.intersectingPolygons()) {
		if(polygon.type & POLY_WATER) {
			if(polygon.max.y < pos.y && PointIn2DPolyXZ(&polygon, pos.x, pos.z)) {
				if(!found || polygon.max.y < found->max.y) {
					found = &polygon;
				}
			}
		}
	}
	
	return found;
}

bool GetTruePolyY(const EERIEPOLY * ep, const Vec3f & pos, float * ret) {
	
	Vec3f n = glm::cross(ep->v[1].p - ep->v[0].p, ep->v[2].p - ep->v[0].p);
	if(n.y == 0.f) {
		return false;
	}
	
	float y = glm::dot(ep->v[0].p - toXZ(pos), n) / n.y;
	
	// Perhaps we can remove the clamp... (need to test)
	*ret = glm::clamp(y, ep->min.y, ep->max.y);
	
	return true;
}

// TODO copy-paste PortalPoly
bool GetTruePolyY(const RoomPortal & portal, const Vec3f & pos, float * ret) {
	
	Vec3f n = glm::cross(portal.p[1] - portal.p[0], portal.p[2] - portal.p[0]);
	if(n.y == 0.f) {
		return false;
	}
	
	float y = glm::dot(portal.p[0] - toXZ(pos), n) / n.y;
	
	// Perhaps we can remove the clamp... (need to test)
	*ret = glm::clamp(y, portal.minY, portal.maxY);
	
	return true;
}

Vec3f EE_RT(const Vec3f & in) {
	return Vec3f(g_preparedCamera.m_worldToView * Vec4f(in, 1.0f));
}

Vec4f worldToClipSpace(const Vec3f & in) {
	return g_preparedCamera.m_worldToScreen * Vec4f(in, 1.0f);
}

void worldToClipSpace(const Vec3f & in, TexturedVertex & out) {
	Vec4f p = worldToClipSpace(in);
	out.p = Vec3f(p);
	out.w = p.w;
}

long EERIEDrawnPolys = 0;

float PtIn2DPolyProj(const std::vector<Vec4f> & verts, const EERIE_FACE & ef, float x, float z) {
	
	Vec3f p[3];
	for(size_t i = 0; i < 3; i++) {
		if(verts[size_t(ef.vid[i])].w <= 0.f) {
			return 0.f;
		}
		p[i] = Vec3f(verts[size_t(ef.vid[i])]) / verts[size_t(ef.vid[i])].w;
	}
	
	bool c = false;
	
	for(size_t i = 0, j = 2; i < 3; j = i++) {
		if(((p[i].y <= z && z < p[j].y) || (p[j].y <= z && z < p[i].y))
		   && x < (p[j].x - p[i].x) * (z - p[i].y) / (p[j].y - p[i].y) + p[i].x) {
			c = !c;
		}
	}
	
	return c ? p[0].z : 0.f;
}

static int PointIn2DPolyXZ(const Vec3f (&verts)[4], bool isQuad, float x, float z) {
	
	int i, j, c = 0, d = 0;
	
	for(i = 0, j = 2; i < 3; j = i++) {
		if(((verts[i].z <= z && z < verts[j].z) || (verts[j].z <= z && z < verts[i].z))
		   && x < (verts[j].x - verts[i].x) * (z - verts[i].z) / (verts[j].z - verts[i].z) + verts[i].x) {
			c = !c;
		}
	}
	
	if(isQuad) {
		for(i = 1, j = 3; i < 4; j = i++) {
			if(((verts[i].z <= z && z < verts[j].z) || (verts[j].z <= z && z < verts[i].z))
			   && x < (verts[j].x - verts[i].x) * (z - verts[i].z) / (verts[j].z - verts[i].z) + verts[i].x) {
				d = !d;
			}
		}
	}
	
	return c + d;
}

int PointIn2DPolyXZ(const EERIEPOLY * ep, float x, float z) {
	Vec3f p[4] = { ep->v[0].p, ep->v[1].p, ep->v[2].p, ep->v[3].p };
	return PointIn2DPolyXZ(p, (ep->type & POLY_QUAD) != 0, x, z);
}

int PointIn2DPolyXZ(const RoomPortal & portal, float x, float z) {
	return PointIn2DPolyXZ(portal.p, true, x, z);
}

void UpdateIORoom(Entity * io) {
	
	if(RoomHandle room = ARX_PORTALS_GetRoomNumForPosition(io->pos - Vec3f(0.f, 60.f, 0.f),
	                                                       RoomPositionXZOffset)) {
		io->room = room;
	}
	
	io->requestRoomUpdate = false;
	
}

std::vector<ROOM_DIST_DATA> g_roomDistance;

void FreeRoomDistance() {
	const size_t bytes = g_roomDistance.capacity() * sizeof(ROOM_DIST_DATA);
	std::vector<ROOM_DIST_DATA>().swap(g_roomDistance);
	if(bytes) LogInfo << "Level memory cleanup: room distance matrix " << bytes << " bytes";
}

static void SetRoomDistance(size_t i, size_t j, float val,
                            const Vec3f & p1, const Vec3f & p2) {
	
	size_t index = i + j * g_rooms->rooms.size();
	arx_assert(index < g_roomDistance.size());
	
	g_roomDistance[index].startpos = p1;
	g_roomDistance[index].endpos = p2;
	g_roomDistance[index].distance = val;
	
}

float SP_GetRoomDist(const Vec3f & pos, const Vec3f & c_pos, RoomHandle startRoom, RoomHandle endRoom) {
	
	float dst = fdist(pos, c_pos);
	if(dst < 150.f) {
		return dst;
	}
	
	if(!g_rooms || g_roomDistance.empty()) {
		return dst;
	}
	
	if(!startRoom || !endRoom) {
		return dst;
	}
	
	arx_assume(size_t(startRoom) < g_rooms->rooms.size());
	arx_assume(size_t(endRoom) < g_rooms->rooms.size());
	
	const ROOM_DIST_DATA & dist = g_roomDistance[size_t(endRoom) + size_t(startRoom) * g_rooms->rooms.size()];
	if(dist.distance <= 0.f) {
		return dst;
	}
	
	return fdist(c_pos, dist.startpos) + dist.distance + fdist(dist.endpos, pos);
}

void EERIE_PORTAL_Release() {
	
	ARX_SCENE_DiscardRoomVertexWrites();
	delete g_rooms;
	g_rooms = nullptr;
	
}

void Draw3DObject(EERIE_3DOBJ * eobj, const Anglef & angle, const Vec3f & pos,
                  const Vec3f & scale, const Color4f & coll, RenderMaterial mat) {
	
	if(!eobj) {
		return;
	}
	
	TexturedVertex vert_list[3];
	
	glm::mat4 rotation = toRotationMatrix(angle);
	
	arx_assume(eobj->vertexWorldPositions.size() == eobj->vertexlist.size());
	arx_assume(eobj->vertexClipPositions.size() == eobj->vertexlist.size());
	
	for(VertexId vertex : eobj->vertexlist.handles()) {
		Vec3f scaled = eobj->vertexlist[vertex].v * scale;
		Vec3f rotated = Vec3f(rotation * Vec4f(scaled, 1.f)) + pos;
		eobj->vertexWorldPositions[vertex].v = rotated;
		eobj->vertexClipPositions[vertex] = worldToClipSpace(rotated);
	}
	
	for(const EERIE_FACE & face : eobj->facelist) {
		
		for(size_t j = 0; j < 3; j++) {
			vert_list[j].p = Vec3f(eobj->vertexClipPositions[face.vid[j]]);
			vert_list[j].w = eobj->vertexClipPositions[face.vid[j]].w;
		}
		
		vert_list[0].uv.x = face.u[0];
		vert_list[0].uv.y = face.v[0];
		vert_list[1].uv.x = face.u[1];
		vert_list[1].uv.y = face.v[1];
		vert_list[2].uv.x = face.u[2];
		vert_list[2].uv.y = face.v[2];
		vert_list[0].color = vert_list[1].color = vert_list[2].color = coll.toRGBA();
		
		if(face.facetype == 0 || !eobj->materials[face.material]) {
			mat.resetTexture();
		} else {
			mat.setTexture(eobj->materials[face.material]);
		}
		
		mat.setCulling(!(face.facetype & POLY_DOUBLESIDED));
		
		g_renderBatcher.add(mat, vert_list);
		
	}
	
}

struct file_truncated_exception : public std::exception { };

/*!
 * Read n structures from the scene data.
 * The result stays valid until the next reader.release(): structures used after that are copied (fts_copy).
 */
template <typename T>
const T * fts_read(ChunkedBuffer::Reader & reader, size_t n = 1) {
	
	// Same as sizeof(T) * n > remaining, without the overflow of the product
	if(n > reader.remaining() / sizeof(T)) {
		LogDebug(sizeof(T) << " * " << n << " > " << reader.remaining());
		throw file_truncated_exception();
	}
	
	return reinterpret_cast<const T *>(reader.read(sizeof(T) * n));
}

//! Aligned copy of a structure read from the scene data, for structures used after reader.release()
template <typename T>
util::AlignedCopy<T> fts_copy(ChunkedBuffer::Reader & reader) {
	size_t pos = 0;
	return util::AlignedCopy<T>(reinterpret_cast<const char *>(fts_read<T>(reader)), pos);
}


static bool loadFastScene(const res::path & file, ChunkedBuffer::Reader & reader, Vec3f & trans);

#if ARX_HAVE_3DS

/*!
 * Input of blast() read from a file handle in pieces, so that the compressed data is never in memory whole.
 * 256 KiB per read: about 20 reads for a 5 MiB scene, the buffer only lives during the decompression.
 */
struct FtsBlastInput {
	
	PakFileHandle & handle;
	std::vector<char> buffer;
	
	explicit FtsBlastInput(PakFileHandle & fileHandle) : handle(fileHandle), buffer(256 * 1024) { }
	
};

static size_t ftsBlastIn(void * param, const unsigned char ** buf) {
	FtsBlastInput * input = static_cast<FtsBlastInput *>(param);
	*buf = reinterpret_cast<const unsigned char *>(input->buffer.data());
	return input->handle.read(input->buffer.data(), input->buffer.size());
}

/*!
 * Chunks of the decompressed scene data: 64 KiB still fit in a fragmented heap, and the 11-14 MiB of the
 * largest levels make about 220 of them.
 */
static constexpr size_t FTS_CHUNK_SIZE = 64 * 1024;

//! Output of blast() appended to the scene data in chunks
static int ftsBlastOut(void * param, unsigned char * buf, size_t len) {
	static_cast<ChunkedBuffer *>(param)->append(reinterpret_cast<const char *>(buf), len);
	return 0;
}

/*!
 * Read the scene data of an FTS file like FastSceneLoad() does elsewhere, but decompress it straight from
 * the archive: the compressed copy (4-7 MiB) never sits in the heap next to the decompressed data, which
 * may not fit any more after a level change has fragmented the heap. The decompressed data goes into
 * chunks (no contiguous block of its size), and loadFastScene() frees the chunks it has parsed.
 * \param storage holds the data on the rare paths that read the whole file, scene then points into it
 * \return false on errors, otherwise scene holds the scene data
 */
static bool readFastScene(const res::path & file, std::string & storage, ChunkedBuffer & scene) {
	
	std::unique_ptr<PakFileHandle> handle = g_resources->open(file);
	if(!handle) {
		LogError << "FTS: could not read " << file;
		return false;
	}
	
	// Read the file header
	UNIQUE_HEADER uh;
	if(handle->read(&uh, sizeof(UNIQUE_HEADER)) != sizeof(UNIQUE_HEADER)) {
		LogError << "Truncated FTS file " << file;
		return false;
	}
	if(uh.version != FTS_VERSION) {
		LogError << "FTS version mismatch: got " << uh.version << ", expected "
		         << FTS_VERSION << " in " << file;
		return false;
	}
	
	// Skip .scn file list and initialize the scene data
	size_t skip = sizeof(UNIQUE_HEADER3) * uh.count;
	int fileSize = handle->seek(SeekEnd, 0);
	if(fileSize < 0 || size_t(fileSize) - sizeof(UNIQUE_HEADER) < skip
	   || handle->seek(SeekSet, int(sizeof(UNIQUE_HEADER) + skip)) < 0) {
		LogError << "Truncated FTS file " << file;
		return false;
	}
	
	size_t uncompressedSize = uh.uncompressedsize;
	
	progressBarAdvance();
	LoadLevelScreen();
	
	PakFile::ArchiveLocation location = g_resources->getFile(file)->archiveLocation();
	if(!uncompressedSize || (location.archive && location.size != size_t(fileSize))) {
		
		// Uncompressed scene data, or an archive entry compressed as a whole, whose handle would inflate
		// it from the start for every piece: read the whole file as elsewhere
		std::string whole = g_resources->read(file);
		if(whole.size() < sizeof(UNIQUE_HEADER) + skip) {
			LogError << "Truncated FTS file " << file;
			return false;
		}
		if(!uncompressedSize) {
			storage = std::move(whole);
			scene.assignExternal(storage.data() + sizeof(UNIQUE_HEADER) + skip,
			                     storage.size() - sizeof(UNIQUE_HEADER) - skip);
			return true;
		}
		storage = blast(std::string_view(whole).substr(sizeof(UNIQUE_HEADER) + skip), uncompressedSize);
		scene.assignExternal(storage.data(), storage.size());
		
	} else {
		
		scene.clear();
		FtsBlastInput in(*handle);
		if(BlastResult error = blast(ftsBlastIn, &in, ftsBlastOut, &scene)) {
			LogError << "blast error " << int(error) << " in " << file;
			scene.clear();
		}
		
	}
	
	if(scene.empty()) {
		LogError << "Error decompressing scene data in " << file;
		return false;
	}
	if(scene.size() != uncompressedSize) {
		LogWarning << "Unexpected decompressed FTS size: " << scene.size()
		           << " != " << uncompressedSize << " in " << file;
	}
	
	return true;
}

#endif // ARX_HAVE_3DS

bool FastSceneLoad(const res::path & partial_path, Vec3f & trans) try {
	
	res::path file = "game" / partial_path / "fast.fts";
	
	#if ARX_HAVE_3DS
	
	LogDebug("Loading " << file);
	std::string buffer;
	ChunkedBuffer scene(FTS_CHUNK_SIZE);
	if(!readFastScene(file, buffer, scene)) {
		return false;
	}
	
	#else
	
	// Load the whole file
	LogDebug("Loading " << file);
	std::string buffer = g_resources->read(file);
	if(buffer.empty()) {
		LogError << "FTS: could not read " << file;
		return false;
	}
	
	const char * data = buffer.data();
	const char * end = buffer.data() + buffer.size();
	
	size_t uncompressedSize = 0;
	{
		// Read the file header
		if(size_t(end - data) < sizeof(UNIQUE_HEADER)) {
			LogError << "Truncated FTS file " << file;
			return false;
		}
		const UNIQUE_HEADER & uh = *reinterpret_cast<const UNIQUE_HEADER *>(data);
		data += sizeof(UNIQUE_HEADER);
		if(uh.version != FTS_VERSION) {
			LogError << "FTS version mismatch: got " << uh.version << ", expected "
			         << FTS_VERSION << " in " << file;
			return false;
		}
		
		// Skip .scn file list and initialize the scene data
		if(size_t(end - data) < sizeof(UNIQUE_HEADER3) * uh.count) {
			LogError << "Truncated FTS file " << file;
			return false;
		}
		data += sizeof(UNIQUE_HEADER3) * uh.count;
		
		uncompressedSize = uh.uncompressedsize;
	}
	
	progressBarAdvance();
	LoadLevelScreen();
	
	if(uncompressedSize) {
		buffer = blast(std::string_view(data, end - data), uncompressedSize);
		if(buffer.empty()) {
			LogError << "Error decompressing scene data in " << file;
			return false;
		}
		if(buffer.size() != uncompressedSize) {
			LogWarning << "Unexpected decompressed FTS size: " << buffer.size()
			           << " != " << uncompressedSize << " in " << file;
		}
		data = buffer.data();
		end = buffer.data() + buffer.size();
	}
	
	// The whole scene data as a single chunk, no copy
	ChunkedBuffer scene;
	scene.assignExternal(data, size_t(end - data));
	#endif
	ARX_LOAD_TRACE_STAGE("level: fts read");
	
	progressBarAdvance(3.f);
	LoadLevelScreen();
	
	arx_assert(g_tiles);
	EERIE_PORTAL_Release();
	AnchorData_ClearAll();
	g_tiles->clear();
	FreeRoomDistance();
	
	progressBarAdvance();
	LoadLevelScreen();
	
	try {
		ChunkedBuffer::Reader reader(scene);
		return loadFastScene(file, reader, trans);
	} catch(const file_truncated_exception &) {
		LogError << "Truncated compressed data in FTS file " << file;
		return false;
	} catch(const std::exception & e) {
		LogError << "Error loading FTS file " << file << ": " << e.what();
		return false;
	}
	
} catch(const std::bad_alloc &) {
	LogError << "Not enough memory to load scene " << partial_path;
	return false;
}


/*
 * reader.release() frees the scene data parsed so far (the chunks behind the read position on the 3DS), so
 * it is called where no result of an earlier fts_read() is used any more: at the start of each iteration of
 * the tile, anchor, portal and room loops, for each row of room distances and before preparing the loaded
 * data. The scene header is used throughout and therefore copied.
 */
static bool loadFastScene(const res::path & file, ChunkedBuffer::Reader & reader, Vec3f & trans) {
	
	// Read the scene header
	const util::AlignedCopy<FAST_SCENE_HEADER> fsh = fts_copy<FAST_SCENE_HEADER>(reader);
	if(fsh->version != FTS_VERSION) {
		LogError << "FTS: version mismatch: got " << fsh->version << ", expected "
		         << FTS_VERSION << " in " << file;
		return false;
	}
	if(fsh->sizex != g_tiles->m_size.x || fsh->sizez != g_tiles->m_size.y) {
		LogError << "FTS: size mismatch in FAST_SCENE_HEADER";
		return false;
	}
	trans = fsh->Mscenepos.toVec3();
	
	// Load textures
	typedef std::map<s32, TextureContainer *> TextureContainerMap;
	TextureContainerMap textures;
	// Only used until the textures are loaded, before the first release()
	const FAST_TEXTURE_CONTAINER * ftc;
	ftc = fts_read<FAST_TEXTURE_CONTAINER>(reader, fsh->nb_textures);
	#if ARX_HAVE_3DS
	{
		std::vector<res::path> textureNames;
		textureNames.reserve(fsh->nb_textures > 0 ? size_t(fsh->nb_textures) : 0);
		for(long k = 0; k < fsh->nb_textures; k++) {
			textureNames.push_back(res::path::load(util::loadString(ftc[k].fic)).remove_ext());
		}
		prefetchSceneTextures(textureNames);
		// The room vertex buffers, created after the textures: up to 4 vertices of 24 bytes per polygon
		ctrBeginSceneTextures(size_t(std::max(fsh->nb_polys, s32(0))) * 4 * 24);
	}
	#endif
	for(long k = 0; k < fsh->nb_textures; k++) {
		res::path texture = res::path::load(util::loadString(ftc[k].fic)).remove_ext();
		// Only used through the UV coordinates of the scene polygons: may be stored smaller (3DS)
		TextureContainer::TCFlags flags = TextureContainer::Level;
		if(file != "game/graph/levels/menu/fast.fts") {
			flags |= TextureContainer::Reducible;
		}
		TextureContainer * tmpTC = TextureContainer::Load(texture, flags);
		if(tmpTC) {
			textures[ftc[k].tc] = tmpTC;
		}
	}
	#if ARX_HAVE_3DS
	ctrEndSceneTextures();
	#endif
	ARX_LOAD_TRACE_STAGE("level: fts textures");
	progressBarAdvance(4.f);
	LoadLevelScreen();
	
	// TODO Most tiles are empty, adjust ACTIVEBKG->m_size accordingly
	
	g_tiles->resetActiveTiles();
	g_tiles->reservePolygonUvs(size_t(std::max(fsh->nb_polys, s32(0))));
	
	// Load cells with polygons and anchors
	LogDebug("FTS: loading " << fsh->sizex << " x " << fsh->sizez
	         << " cells ...");
	for(Vec2s tile : util::gridYX(Vec2s(0), Vec2s(fsh->sizex, fsh->sizez))) {
		
		reader.release();
		
		const FAST_SCENE_INFO * fsi = fts_read<FAST_SCENE_INFO>(reader);
		
		std::vector<EERIEPOLY> & polydata = g_tiles->get(tile).polygons();
		
		polydata.resize(fsi->nbpoly);
		for(EERIEPOLY & polygon : polydata) {
			
			const FAST_EERIEPOLY * ep = fts_read<FAST_EERIEPOLY>(reader);
			
			if(ep->room >= fsh->nb_rooms + 1) {
				throw std::runtime_error("face room index out of bounds");
			}
			polygon.room = ep->room < 0 ? RoomHandle() : RoomHandle(ep->room);
			polygon.area = ep->area;
			polygon.norm = ep->norm.toVec3();
			{
				Vec3f nrml[4];
				for(size_t l = 0; l < 4; l++) {
					nrml[l] = ep->nrml[l].toVec3();
				}
				polygon.setNormals(ep->norm2.toVec3(), nrml);
			}
			
			if(ep->tex != 0) {
				TextureContainerMap::const_iterator cit = textures.find(ep->tex);
				polygon.tex = (cit != textures.end()) ? cit->second : nullptr;
			} else {
				polygon.tex = nullptr;
			}
			
			polygon.transval = ep->transval;
			polygon.type = PolyType::load(ep->type);
			
			{
				Vec2f uvs[4];
				for(size_t kk = 0; kk < 4; kk++) {
					polygon.v[kk].color = Color::white.toRGBA();
					polygon.v[kk].p = Vec3f(ep->v[kk].ssx, ep->v[kk].sy, ep->v[kk].ssz);
					uvs[kk] = Vec2f(ep->v[kk].stu, ep->v[kk].stv);
				}
				g_tiles->setPolygonUvs(tile, size_t(&polygon - polydata.data()), uvs);
			}
			
			size_t to = (ep->type & POLY_QUAD) ? 4 : 3;
			float div = 1.f / float(to);
			
			Vec3f center = Vec3f(0.f);
			polygon.min = Vec3f(0.f);
			polygon.max = Vec3f(0.f);
			for(size_t h = 0; h < to; h++) {
				center += polygon.v[h].p;
				if(h != 0) {
					polygon.max = glm::max(polygon.max, polygon.v[h].p);
					polygon.min = glm::min(polygon.min, polygon.v[h].p);
				} else {
					polygon.min = polygon.max = polygon.v[0].p;
				}
			}
			center *= div;
			polygon.setCenter(center);
			arx_assert(polygon.center() == center);
			
			float dist = 0.f;
			for(size_t h = 0; h < to; h++) {
				float d = glm::distance(polygon.v[h].p, center);
				dist = std::max(dist, d);
			}
			polygon.radius = dist;
			
			for(auto & index : polygon.uslInd) {
				index = 0;
			}
			
		}
		
		if(fsi->nbianchors > 0) {
			fts_read<s32>(reader, fsi->nbianchors);
		}
		
	}
	progressBarAdvance(4.f);
	LoadLevelScreen();
	
	
	// Load anchor links
	LogDebug("FTS: loading " << fsh->nb_anchors << " anchors ...");
	g_anchors.resize(fsh->nb_anchors);
	for(ANCHOR_DATA & anchor : g_anchors) {
		
		reader.release();
		
		const FAST_ANCHOR_DATA * fad = fts_read<FAST_ANCHOR_DATA>(reader);
		
		anchor.blocked = (fad->flags & FastAnchorFlagBlocked) != 0;
		anchor.pos = fad->pos.toVec3();
		anchor.height = fad->height;
		anchor.radius = fad->radius;
		
		anchor.linked.resize(fad->nb_linked);
		if(fad->nb_linked > 0) {
			const s32 * links = fts_read<s32>(reader, fad->nb_linked);
			std::copy(links, links + fad->nb_linked, anchor.linked.begin());
		}
		
	}
	progressBarAdvance();
	LoadLevelScreen();
	
	arx_assert(fsh->nb_rooms > 0);
	
	// Load rooms and portals
	EERIE_PORTAL_Release();
	
	g_rooms = new RoomData;
	g_rooms->rooms.resize(fsh->nb_rooms + 1);
	g_rooms->portals.resize(fsh->nb_portals);
	
	LogDebug("FTS: loading " << g_rooms->portals.size() << " portals ...");
	for(PortalHandle portalIndex : g_rooms->portals.handles()) {
		RoomPortal & portal = g_rooms->portals[portalIndex];
		
		reader.release();
		
		const EERIE_SAVE_PORTALS * epo = fts_read<EERIE_SAVE_PORTALS>(reader);
		
		if(epo->room_1 < 0 || size_t(epo->room_1) >= g_rooms->rooms.size() ||
		   epo->room_2 < 0 || size_t(epo->room_2) >= g_rooms->rooms.size()) {
			throw std::runtime_error("portal room index out of bounds");
		}
		if(epo->poly.type != 64 && epo->poly.type != 0) {
			throw std::runtime_error("invalid portal polygon type");
		}
		portal.room0 = RoomHandle(epo->room_1);
		portal.room1 = RoomHandle(epo->room_2);
		portal.useportal = epo->useportal;
		for(size_t j = 0; j < 4; j++) {
			portal.p[j] = epo->poly.v[j].pos.toVec3();
		}
		portal.bounds.radius = epo->poly.v[0].rhw;
		
		if(epo->poly.type == 0) {
			// Make sure all portal polys have 4 vertices
			// This is required to fix two polys in the original gamedata
			LogDebug("Adding position for non quad portal poly");
			portal.p[3] = glm::mix(portal.p[1], portal.p[2], 0.5f);
		}
		
		portal.plane = createNormalizedPlane(portal.p[0], portal.p[1], portal.p[2]);
		
		portal.bounds.origin = portal.p[0];
		portal.maxY = portal.minY = portal.p[0].y;
		for(long i = 1; i < 4; i++) {
			portal.bounds.origin += portal.p[i];
			portal.minY = std::min(portal.minY, portal.p[i].y);
			portal.maxY = std::max(portal.maxY, portal.p[i].y);
		}
		portal.bounds.origin /= 4.f;
		
		for(RoomHandle room : { portal.room0, portal.room1 }) {
			g_rooms->rooms[room].portals.push_back(portalIndex);
		}
		
	}
	
	LogDebug("FTS: loading " << g_rooms->rooms.size() << " rooms ...");
	for(Room & room : g_rooms->rooms) {
		
		reader.release();
		
		const EERIE_SAVE_ROOM_DATA * erd = fts_read<EERIE_SAVE_ROOM_DATA>(reader);
		
		LogDebug(" - room: " << erd->nb_polys << " polygons");
		
		// Portal room associations stored in the .fts files are incomplete so we have to fill in the
		// missing ones anyway and doing so without duplicates is easier when starting from scratch
		(void)fts_read<s32>(reader, erd->nb_portals);
		
		room.epdata.resize(erd->nb_polys);
		const FAST_EP_DATA * ed = fts_read<FAST_EP_DATA>(reader, erd->nb_polys);
		std::copy(ed, ed + erd->nb_polys, room.epdata.begin());
		
	}
	
	
	// Load distances between rooms
	FreeRoomDistance();
	if(g_rooms) {
		g_roomDistance.resize(g_rooms->rooms.size() * g_rooms->rooms.size());
		LogDebug("FTS: loading " << g_roomDistance.size() << " room distances ...");
		for(size_t n = 0; n < g_rooms->rooms.size(); n++) {
			reader.release();
			for(size_t m = 0; m < g_rooms->rooms.size(); m++) {
				const ROOM_DIST_DATA_SAVE * rdds;
				rdds = fts_read<ROOM_DIST_DATA_SAVE>(reader);
				SetRoomDistance(m, n, rdds->distance, rdds->startpos.toVec3(), rdds->endpos.toVec3());
			}
		}
	}
	progressBarAdvance();
	LoadLevelScreen();
	
	
	// Prepare the loaded data
	
	// Nothing read before is used any more: free the scene data before the geometry is built
	reader.release();
	
	LogDebug("FTS: preparing scene data ...");
	
	g_tiles->computeIntersectingPolygons();
	ARX_LOAD_TRACE_STAGE("level: fts geometry");
	// The largest part of the heap during play (3DS level2 ~67 MiB used): one EERIEPOLY per scene polygon
	LogInfo << "Scene: " << fsh->nb_polys << " polygons, " << (size_t(std::max(fsh->nb_polys, s32(0))) * sizeof(EERIEPOLY) / 1024)
	        << " KiB of heap (" << sizeof(EERIEPOLY) << " bytes each)";
	progressBarAdvance(3.f);
	LoadLevelScreen();
	
	EERIE_PATHFINDER_Create();
	progressBarAdvance();
	LoadLevelScreen();
	
	ComputePortalVertexBuffer();
	g_tiles->releasePolygonUvs();
	ARX_LOAD_TRACE_STAGE("level: fts pathfinder+portal vb");
	progressBarAdvance();
	LoadLevelScreen();
	
	
	if(reader.remaining() != 0) {
		LogWarning << "FTS: ignoring " << reader.remaining() << " bytes at the end of "
		           << file;
	}
	LogDebug("FTS: done loading");
	
	return true;
}

void EERIE_PORTAL_ReleaseOnlyVertexBuffer() {
	
	if(!g_rooms) {
		return;
	}
	
	if(g_rooms->rooms.empty()) {
		return;
	}
	
	LogDebug("Destroying scene VBOs");
	
	// Rebuilt with other vertex offsets: the pending writes of the culling no longer fit them
	ARX_SCENE_DiscardRoomVertexWrites();
	
	for(Room & room : g_rooms->rooms) {
		room.pVertexBuffer.reset();
		room.indexBuffer.clear();
		room.ppTextureContainer.clear();
		room.polygonTiles.clear();
		room.polygonTiles.shrink_to_fit();
		room.polygonChunks.clear();
		room.polygonChunks.shrink_to_fit();
		room.polygonSpheres.clear();
		room.polygonSpheres.shrink_to_fit();
	}
	
}

namespace {

struct SINFO_TEXTURE_VERTEX {
	
	int opaque;
	int multiplicative;
	int additive;
	int blended;
	int subtractive;
	
	SINFO_TEXTURE_VERTEX()
		: opaque(0)
		, multiplicative(0)
		, additive(0)
		, blended(0)
		, subtractive(0)
	{}
};

} // anonymous namespace

struct HasAlphaChannel {
	
	bool operator()(TextureContainer * texture) {
		return !texture || !texture->m_pTexture || !texture->m_pTexture->hasAlpha();
	}
	
};

/*!
 * The room culling tests the bounding sphere (center c, radius r = EERIEPOLY::radius) of each polygon against planes with unit
 * normals: dist(c) + r. For a sphere (C, R) with R >= |c - C| + r, dist(c) <= dist(C) + |c - C|, so
 * dist(c) + r <= dist(C) + R and a sphere outside a plane means that the polygon sphere is outside too.
 * The factor and the 0.1 margin cover the float rounding of the distances at level coordinates (absolute error
 * about 0.01 at 20000) and of the unit normals. A negative r counts as 0: a larger sphere only rejects less.
 */
static float roomCullingRadius(const Vec3f & center, const EERIEPOLY & polygon) {
	return (glm::distance(polygon.center(), center) + std::max(polygon.radius, 0.f)) * 1.001f + 0.1f;
}

static bool isRoomCullingHidden(const EERIEPOLY & polygon) {
	return !polygon.tex || (polygon.type & (POLY_IGNORE | POLY_NODRAW | POLY_HIDE));
}

static const EERIEPOLY & getRoomPolygon(const EP_DATA & epd) {
	return g_tiles->get(epd.tile).polygons()[size_t(epd.idx)];
}

//! Set Room::polygonTiles and Room::polygonChunks from the epdata of a room and the tile polygons
static void computeRoomPolygonChunks(Room & room) {
	
	room.polygonTiles.clear();
	room.polygonChunks.clear();
	
	std::vector<bool> seen(size_t(MAX_BKGX) * size_t(MAX_BKGZ), false);
	for(const EP_DATA & epd : room.epdata) {
		arx_assert(TileData::isTileValid(epd.tile));
		size_t index = size_t(epd.tile.x) * size_t(MAX_BKGZ) + size_t(epd.tile.y);
		if(!seen[index]) {
			seen[index] = true;
			room.polygonTiles.push_back(epd.tile);
		}
	}
	room.polygonTiles.shrink_to_fit();
	
	// Consecutive entries while the box around their polygon spheres stays small
	const float maxChunkRadius = 300.f;
	const size_t maxChunkEntries = 255;
	
	size_t first = 0;
	while(first < room.epdata.size()) {
		
		Vec3f min(0.f);
		Vec3f max(0.f);
		Vec3f sum(0.f);
		size_t drawable = 0;
		bool finite = true;
		size_t end = first;
		for(; end < room.epdata.size() && end - first < maxChunkEntries; end++) {
			const EERIEPOLY & polygon = getRoomPolygon(room.epdata[end]);
			if(isRoomCullingHidden(polygon)) {
				continue;
			}
			Vec3f newMin = polygon.center() - Vec3f(polygon.radius);
			Vec3f newMax = polygon.center() + Vec3f(polygon.radius);
			if(drawable) {
				newMin = glm::min(newMin, min);
				newMax = glm::max(newMax, max);
				if(glm::distance(newMin, newMax) > 2.f * maxChunkRadius) {
					break;
				}
			}
			min = newMin;
			max = newMax;
			sum += polygon.center();
			drawable++;
			finite = finite && std::isfinite(polygon.center().x) && std::isfinite(polygon.center().y)
			         && std::isfinite(polygon.center().z) && std::isfinite(polygon.radius);
		}
		
		RoomPolygonChunk chunk;
		chunk.count = u16(end - first);
		if(!drawable) {
			chunk.bounds = Sphere(Vec3f(0.f), -1.f);
		} else {
			Vec3f center = sum / float(drawable);
			finite = finite && std::isfinite(center.x) && std::isfinite(center.y) && std::isfinite(center.z);
			float radius = 0.f;
			for(size_t i = first; finite && i < end; i++) {
				const EERIEPOLY & polygon = getRoomPolygon(room.epdata[i]);
				if(!isRoomCullingHidden(polygon)) {
					radius = std::max(radius, roomCullingRadius(center, polygon));
				}
			}
			if(finite && std::isfinite(radius)) {
				chunk.bounds = Sphere(center, radius);
			} else {
				// Never rejected as a whole
				chunk.bounds = Sphere(Vec3f(0.f), std::numeric_limits<float>::infinity());
			}
		}
		room.polygonChunks.push_back(chunk);
		
		first = end;
	}
	
	room.polygonChunks.shrink_to_fit();
	
}

//! Set Room::polygonSpheres from the epdata of a room, its chunks and the tile polygons
static void computeRoomPolygonSpheres(Room & room) {
	
	room.polygonSpheres.clear();
	room.polygonSpheres.reserve(room.epdata.size());
	
	size_t entry = 0;
	for(const RoomPolygonChunk & chunk : room.polygonChunks) {
		
		const bool bounded = chunk.bounds.radius >= 0.f && std::isfinite(chunk.bounds.radius);
		
		for(size_t end = entry + chunk.count; entry < end; entry++) {
			
			const EERIEPOLY & polygon = getRoomPolygon(room.epdata[entry]);
			
			RoomPolygonSphere sphere;
			if(isRoomCullingHidden(polygon)) {
				sphere.radius = RoomPolygonSphere::hidden;
			} else if(bounded) {
				Vec3f offset = glm::round((polygon.center() - chunk.bounds.origin) / RoomPolygonSphere::unit);
				if(glm::abs(offset.x) <= 32767.f && glm::abs(offset.y) <= 32767.f && glm::abs(offset.z) <= 32767.f) {
					s16 x = s16(offset.x);
					s16 y = s16(offset.y);
					s16 z = s16(offset.z);
					// The same computation as in the culling
					Vec3f center = chunk.bounds.origin + Vec3f(x, y, z) * RoomPolygonSphere::unit;
					float radius = std::ceil(roomCullingRadius(center, polygon) / RoomPolygonSphere::unit);
					if(radius >= 0.f && radius < float(RoomPolygonSphere::unbounded)) {
						sphere.offset[0] = x;
						sphere.offset[1] = y;
						sphere.offset[2] = z;
						sphere.radius = u16(radius);
					}
				}
			}
			room.polygonSpheres.push_back(sphere);
			
		}
		
	}
	
}

void ComputePortalVertexBuffer() {
	
	if(!g_rooms) {
		return;
	}
	
	EERIE_PORTAL_ReleaseOnlyVertexBuffer();
	
	if(!g_tiles->hasAllPolygonUvs()) {
		// ARX_COMPACT_SCENE_POLY after TileData::releasePolygonUvs(): only water and lava keep their UVs
		LogError << "Rebuilding the room vertex buffers without the UV coordinates of the scene";
	}
	
	LogDebug("Creating scene VBOs");
	
	if(g_rooms->rooms.size() > 255) {
		LogError << "Too many rooms: " << g_rooms->rooms.size();
		return;
	}
	
	{
		// Culling data for ARX_PORTALS_Frustrum_RenderRoomTCullSoft(), the per-entry spheres only if all fits in 1 MiB
		size_t size = 0;
		for(Room & room : g_rooms->rooms) {
			computeRoomPolygonChunks(room);
			size += room.polygonTiles.size() * sizeof(Vec2s) + room.polygonChunks.size() * sizeof(RoomPolygonChunk)
			        + room.epdata.size() * sizeof(RoomPolygonSphere);
		}
		if(size <= 1024 * 1024) {
			for(Room & room : g_rooms->rooms) {
				computeRoomPolygonSpheres(room);
			}
		} else {
			LogDebug("Room culling without per-entry spheres: " << size << " bytes");
		}
	}
	
	typedef std::unordered_map<TextureContainer *,  SINFO_TEXTURE_VERTEX> TextureMap;
	TextureMap infos;
	
	for(RoomHandle roomIndex : g_rooms->rooms.handles()) {
		
		Room * room = &g_rooms->rooms[roomIndex];
		
		// Skip empty rooms
		if(room->epdata.empty()) {
			continue;
		}
		
		infos.clear();
		
		// Count vertices / indices for each texture and blend types
		int vertexCount = 0, indexCount = 0, ignored = 0, hidden = 0, notex = 0;
		for(const EP_DATA & epd : room->epdata) {
			EERIEPOLY & poly = g_tiles->get(epd.tile).polygons()[epd.idx];
			
			if(poly.type & POLY_IGNORE) {
				ignored++;
				continue;
			}
			
			if(poly.type & POLY_HIDE) {
				hidden++;
				continue;
			}
			
			if(!poly.tex) {
				notex++;
				continue;
			}
			
			poly.tex->m_roomBatches.resize(g_rooms->rooms.size());
			
			SINFO_TEXTURE_VERTEX & info = infos[poly.tex];
			
			int nvertices = (poly.type & POLY_QUAD) ? 4 : 3;
			int nindices  = (poly.type & POLY_QUAD) ? 6 : 3;
			
			if(poly.type & POLY_TRANS) {
				
				float trans = poly.transval;
				
				if(poly.transval >= 2.f) { // multiplicative
					info.multiplicative += nindices;
					trans = trans * 0.5f + 0.5f;
				} else if(poly.transval >= 1.f) { // additive
					info.additive += nindices;
					trans -= 1.f;
				} else if(poly.transval > 0.f) { // normal trans
					info.blended += nindices;
					trans = 1.f - trans;
				} else { // subtractive
					info.subtractive += nindices;
					trans = 1.f - trans;
				}
				
				poly.v[3].color = poly.v[2].color = poly.v[1].color = poly.v[0].color = Color::gray(trans).toRGB();
				
			} else {
				info.opaque += nindices;
			}
			
			vertexCount += nvertices;
			indexCount += nindices;
		}
		
		
		if(!vertexCount) {
			LogWarning << "No visible vertices in room " << roomIndex << ": "
			           << ignored << " ignored, " << hidden << " hidden, "
			           << notex << " untextured";
			continue;
		}
		
		
		// Allocate the index buffer for this room
		room->indexBuffer.resize(indexCount);
		
		// Allocate the vertex buffer for this room
		// TODO should be static, but is updated for dynamic lighting
		room->pVertexBuffer = GRenderer->createVertexBuffer(vertexCount, Renderer::Dynamic);
		
		
		// Now fill the buffers
		
		SMY_VERTEX * vertex = room->pVertexBuffer->lock(NoOverwrite);
		
		u32 startIndex = 0;
		u32 startIndexCull = 0;
		
		size_t ntextures = infos.size();
		
		LogDebug(" - room " << roomIndex << ": " << ntextures << " textures, "
		         << vertexCount << " vertices, " << indexCount << " indices");
		
		// Allocate space to list all textures for this room
		room->ppTextureContainer.reserve(room->ppTextureContainer.size() + ntextures);
		
		for(const auto & entry : infos) {
			
			TextureContainer * texture = entry.first;
			const SINFO_TEXTURE_VERTEX & info = entry.second;
			
			u16 index = 0;
			
			// Upload all vertices for this texture and remember the indices
			for(const EP_DATA & epd : room->epdata) {
				EERIEPOLY & poly = g_tiles->get(epd.tile).polygons()[epd.idx];
				
				if((poly.type & POLY_IGNORE) || (poly.type & POLY_HIDE) || !poly.tex) {
					continue;
				}
				
				if(poly.tex != texture) {
					continue;
				}
				
				vertex->p.x = poly.v[0].p.x;
				vertex->p.y = poly.v[0].p.y;
				vertex->p.z = poly.v[0].p.z;
				vertex->color = poly.v[0].color;
				vertex->uv = g_tiles->polygonUv(epd.tile, epd.idx, 0) + texture->hd;
				vertex++;
				poly.uslInd[0] = index++;
				
				vertex->p.x = poly.v[1].p.x;
				vertex->p.y = poly.v[1].p.y;
				vertex->p.z = poly.v[1].p.z;
				vertex->color = poly.v[1].color;
				vertex->uv = g_tiles->polygonUv(epd.tile, epd.idx, 1) + texture->hd;
				vertex++;
				poly.uslInd[1] = index++;
				
				vertex->p.x = poly.v[2].p.x;
				vertex->p.y = poly.v[2].p.y;
				vertex->p.z = poly.v[2].p.z;
				vertex->color = poly.v[2].color;
				vertex->uv = g_tiles->polygonUv(epd.tile, epd.idx, 2) + texture->hd;
				vertex++;
				poly.uslInd[2] = index++;
				
				if(poly.type & POLY_QUAD) {
					vertex->p.x = poly.v[3].p.x;
					vertex->p.y = poly.v[3].p.y;
					vertex->p.z = poly.v[3].p.z;
					vertex->color = poly.v[3].color;
					vertex->uv = g_tiles->polygonUv(epd.tile, epd.idx, 3) + texture->hd;
					vertex++;
					poly.uslInd[3] = index++;
				}
			}
			
			// Record that the texture is used for this room
			room->ppTextureContainer.push_back(texture);
			
			// Save the
			
			SMY_ARXMAT & m = texture->m_roomBatches[roomIndex];
			
			m.vertexOffset = startIndex;
			m.vertexCount = index;
			
			m.indexOffsets[BatchBucket_Opaque]         =  startIndexCull;
			m.indexOffsets[BatchBucket_Blended]        = (startIndexCull += info.opaque);
			m.indexOffsets[BatchBucket_Multiplicative] = (startIndexCull += info.blended);
			m.indexOffsets[BatchBucket_Additive]       = (startIndexCull += info.multiplicative);
			m.indexOffsets[BatchBucket_Subtractive]    = (startIndexCull += info.additive);
			                                             (startIndexCull += info.subtractive);
			
			m.indexCounts[BatchBucket_Opaque] = 0;
			m.indexCounts[BatchBucket_Blended] = 0;
			m.indexCounts[BatchBucket_Multiplicative] = 0;
			m.indexCounts[BatchBucket_Additive] = 0;
			m.indexCounts[BatchBucket_Subtractive] = 0;
			
			if(   info.opaque > 65535
			   || info.blended > 65535
			   || info.multiplicative > 65535
			   || info.additive > 65535
			   || info.subtractive > 65535
			) {
				LogWarning << "Too many indices for texture " << texture->m_texName
				           << " in room " << roomIndex;
			}
			
			startIndex += index;
		}
		
		room->pVertexBuffer->unlock();
		
		std::partition(room->ppTextureContainer.begin(), room->ppTextureContainer.end(), HasAlphaChannel());
		
	}
	
}
