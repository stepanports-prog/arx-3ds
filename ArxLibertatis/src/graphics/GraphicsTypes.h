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

#ifndef ARX_GRAPHICS_GRAPHICSTYPES_H
#define ARX_GRAPHICS_GRAPHICSTYPES_H

#include <cmath>
#include <memory>
#include <vector>

#include <boost/array.hpp>

#include "Configure.h"

#include "animation/Skeleton.h"
#include "audio/AudioTypes.h"
#include "graphics/BaseGraphicsTypes.h"
#include "graphics/Color.h"
#include "graphics/Vertex.h"

#include "io/resource/ResourcePath.h"

#include "math/Vector.h"
#include "math/Angle.h"

#include "physics/Physics.h"

#include "platform/Platform.h"

#include "util/Flags.h"
#include "util/HandleContainer.h"


struct EERIE_3DOBJ;
class TextureContainer;
class Entity;
struct EERIE_LIGHT;

enum PolyTypeFlag {
	POLY_NO_SHADOW    = 1 << 0,
	POLY_DOUBLESIDED  = 1 << 1,
	POLY_TRANS        = 1 << 2,
	POLY_WATER        = 1 << 3,
	POLY_GLOW         = 1 << 4,
	POLY_IGNORE       = 1 << 5,
	POLY_QUAD         = 1 << 6,
	POLY_TILED        = 1 << 7,
	POLY_METAL        = 1 << 8,
	POLY_HIDE         = 1 << 9,
	POLY_STONE        = 1 << 10,
	POLY_WOOD         = 1 << 11,
	POLY_GRAVEL       = 1 << 12,
	POLY_EARTH        = 1 << 13,
	POLY_NOCOL        = 1 << 14,
	POLY_LAVA         = 1 << 15,
	POLY_CLIMB        = 1 << 16,
	POLY_FALL         = 1 << 17,
	POLY_NOPATH       = 1 << 18,
	POLY_NODRAW       = 1 << 19,
	POLY_PRECISE_PATH = 1 << 20,
	POLY_NO_CLIMB     = 1 << 21,
	POLY_ANGULAR      = 1 << 22,
	POLY_ANGULAR_IDX0 = 1 << 23,
	POLY_ANGULAR_IDX1 = 1 << 24,
	POLY_ANGULAR_IDX2 = 1 << 25,
	POLY_ANGULAR_IDX3 = 1 << 26,
	POLY_LATE_MIP     = 1 << 27
};
DECLARE_FLAGS(PolyTypeFlag, PolyType)
DECLARE_FLAGS_OPERATORS(PolyType)

/*!
 * Compact scene polygons (3DS): the scene polygons are the largest part of the heap during play
 * (level2 73791 polygons, 264 -> 152 bytes each). Normals are packed, the center is computed from the vertices
 * and the UV coordinates are kept out of EERIEPOLY: they are only needed to build the room vertex buffers and for
 * water and lava (see TileData).
 */
#ifndef ARX_COMPACT_SCENE_POLY
#define ARX_COMPACT_SCENE_POLY ARX_HAVE_3DS
#endif

#if ARX_COMPACT_SCENE_POLY

//! A normal with 10 bits per component (signed, in [-1, 1], error up to about 1/1022 per component)
class PackedNormal {
	
	u32 m_bits = 0;
	
	static u32 encode(float value) noexcept {
		float clamped = (value >= -1.f) ? ((value <= 1.f) ? value : 1.f) : -1.f; // NaN -> -1
		return u32(s32(std::lround(clamped * 511.f))) & 0x3ffu;
	}
	
	static float decode(u32 bits) noexcept {
		return float(s32(bits << 22) >> 22) * (1.f / 511.f);
	}
	
public:
	
	constexpr PackedNormal() arx_noexcept_default
	
	explicit PackedNormal(const Vec3f & normal) noexcept
		: m_bits(encode(normal.x) | (encode(normal.y) << 10) | (encode(normal.z) << 20))
	{ }
	
	[[nodiscard]] Vec3f toVec3() const noexcept {
		return Vec3f(decode(m_bits), decode(m_bits >> 10), decode(m_bits >> 20));
	}
	
};

#endif

//! A scene polygon vertex
struct EERIEPOLYVertex {
	
	Vec3f p = Vec3f(0.f);
	//! Light baked into the level (LLF), or the transparency for POLY_TRANS (see ComputePortalVertexBuffer)
	ColorRGBA color;
	#if !ARX_COMPACT_SCENE_POLY
	Vec2f uv = Vec2f(0.f); //!< Read with TileData::polygonUv() or polygonUvs() in all builds
	#endif
	
	constexpr EERIEPOLYVertex() arx_noexcept_default
	
};

struct EERIEPOLY {
	
	PolyType type;
	Vec3f min = Vec3f(0.f);
	Vec3f max = Vec3f(0.f);
	Vec3f norm = Vec3f(0.f);
	EERIEPOLYVertex v[4];
	TextureContainer * tex = nullptr;
	float transval = 0.f;
	float area = 0.f;
	//! Distance from center() to the farthest vertex
	float radius = 0.f;
	RoomHandle room = RoomHandle(0);
	unsigned short uslInd[4] = { 0, 0, 0, 0 };
	
	#if ARX_COMPACT_SCENE_POLY
	
	PackedNormal packedNorm2;
	PackedNormal packedNrml[4];
	
	//! Average of the vertices, computed as when it was stored (same order of operations: same value)
	[[nodiscard]] Vec3f center() const noexcept {
		Vec3f sum = Vec3f(0.f);
		sum += v[0].p;
		sum += v[1].p;
		sum += v[2].p;
		if(type & POLY_QUAD) {
			sum += v[3].p;
			return sum * (1.f / 4.f);
		}
		return sum * (1.f / 3.f);
	}
	void setCenter(const Vec3f & center) noexcept { ARX_UNUSED(center); }
	
	//! Normal of the second triangle of a quad
	[[nodiscard]] Vec3f norm2() const noexcept { return packedNorm2.toVec3(); }
	//! Normal of a vertex (for lighting)
	[[nodiscard]] Vec3f nrml(size_t i) const noexcept { return packedNrml[i].toVec3(); }
	void setNormals(const Vec3f & second, const Vec3f vertices[4]) noexcept {
		packedNorm2 = PackedNormal(second);
		for(size_t i = 0; i < 4; i++) {
			packedNrml[i] = PackedNormal(vertices[i]);
		}
	}
	
	#else
	
	Vec3f storedCenter = Vec3f(0.f);
	Vec3f fullNorm2 = Vec3f(0.f);
	Vec3f fullNrml[4] = { Vec3f(0.f), Vec3f(0.f), Vec3f(0.f), Vec3f(0.f) };
	
	//! Average of the vertices
	[[nodiscard]] const Vec3f & center() const noexcept { return storedCenter; }
	void setCenter(const Vec3f & center) noexcept { storedCenter = center; }
	
	//! Normal of the second triangle of a quad
	[[nodiscard]] const Vec3f & norm2() const noexcept { return fullNorm2; }
	//! Normal of a vertex (for lighting)
	[[nodiscard]] const Vec3f & nrml(size_t i) const noexcept { return fullNrml[i]; }
	void setNormals(const Vec3f & second, const Vec3f vertices[4]) noexcept {
		fullNorm2 = second;
		for(size_t i = 0; i < 4; i++) {
			fullNrml[i] = vertices[i];
		}
	}
	
	#endif
	
	constexpr EERIEPOLY() arx_noexcept_default
	
};

#define IOPOLYVERT 3
struct EERIE_FACE {
	
	PolyType facetype;
	MaterialId material = MaterialId(0);
	VertexId vid[IOPOLYVERT] = { VertexId(0), VertexId(0), VertexId(0) };
	float u[IOPOLYVERT] = { 0.f, 0.f, 0.f };
	float v[IOPOLYVERT] = { 0.f, 0.f, 0.f };
	
	float transval = 0.f;
	Vec3f norm = Vec3f(0.f);
	
	constexpr EERIE_FACE() arx_noexcept_default
	
};

struct EERIE_ACTIONLIST {
	
	std::string name;
	VertexId idx;
	
};

struct EERIE_LINKED {
	
	VertexGroupId lgroup;
	VertexId lidx;
	VertexId lidx2;
	EERIE_3DOBJ * obj = nullptr;
	Entity * io = nullptr;
	
};

struct EERIE_SELECTIONS {
	
	std::string name;
	std::vector<VertexId> selected;
	
};

struct EERIE_FASTACCESS {
	
	VertexId view_attach;
	VertexId primary_attach;
	VertexId left_attach;
	VertexId weapon_attach;
	VertexId fire;
	VertexId head_group_origin;
	VertexGroupId head_group;
	VertexSelectionId sel_head;
	VertexSelectionId sel_chest;
	VertexSelectionId sel_leggings;
	
};

struct EERIE_3DOBJ {
	
	res::path file;
	VertexId origin = VertexId(0);
	util::HandleVector<VertexId, Vec3f> vertexlocal;
	util::HandleVector<VertexId, EERIE_VERTEX> vertexlist;
	util::HandleVector<VertexId, EERIE_VERTEX> vertexWorldPositions;
	util::HandleVector<VertexId, Vec4f> vertexClipPositions;
	util::HandleVector<VertexId, ColorRGBA> vertexColors;
	
	std::vector<EERIE_FACE> facelist;
	util::HandleVector<VertexGroupId, VertexGroup> grouplist;
	std::vector<EERIE_ACTIONLIST> actionlist;
	util::HandleVector<VertexSelectionId, EERIE_SELECTIONS> selections;
	util::HandleVector<MaterialId, TextureContainer *> materials;
	
	util::HandleVector<MaterialId, res::path> originalMaterials;
	std::vector<EERIE_LINKED> linked;
	
	std::unique_ptr<PHYSICS_BOX_DATA> pbox;
	EERIE_FASTACCESS fastaccess;
	
	std::unique_ptr<Skeleton> m_skeleton;
	util::HandleVector<VertexGroupId, std::vector<VertexId>> m_boneVertices;
	
	//! The UpdateInter pass that last skinned the mesh (0: none): only that pass's skinning may be kept for the next
	//! one (3DS adaptive quality, see UpdateInter)
	u32 skinnedPass = 0;
	
	//! UpdateInter kept the last skinning in this frame (3DS adaptive quality): the vertices did not move, and
	//! Cedric_ApplyLighting keeps the colours of the vertices it lit last time (reset by the render that uses it)
	bool skinReused = false;
	//! Per vertex, the Cedric_ApplyLighting call of this mesh that last lit it (see lightPass)
	std::vector<u32> vertexLitPass;
	//! The last full Cedric_ApplyLighting call of this mesh (0: none), and the skinning (skinnedPass) it lit
	u32 lightPass = 0;
	u32 lightSkinnedPass = 0;
	
};

struct Plane {
	
	Vec3f normal = Vec3f(0.f);
	float offset = 0.f; // dist to origin
	
	constexpr Plane() arx_noexcept_default
	
};

struct EERIE_FRUSTRUM {
	
	Plane plane[4];
	
};

#endif // ARX_GRAPHICS_GRAPHICSTYPES_H
