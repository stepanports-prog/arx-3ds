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

#include "game/ArrowEffects.h"
#include "physics/Projectile.h"

#include <algorithm>
#include <array>
#include <string>
#include <memory>
#include <string_view>

#include "core/Core.h"
#include "core/GameTime.h"
#include "core/PortGameplay.h"

#include "game/Equipment.h"
#include "game/Inventory.h"
#include "script/ScriptEvent.h"
#include "game/Player.h"
#include "game/NPC.h"
#include "game/EntityManager.h"
#include "game/magic/spells/SpellsLvl06.h"

#include "scene/Interactive.h"
#include "scene/GameSound.h"
#include "scene/Light.h"
#include "scene/LinkedObject.h"
#include "scene/Tiles.h"

#include "animation/AnimationRender.h"

#include "graphics/Raycast.h"
#include "graphics/Renderer.h"
#include "graphics/data/TextureContainer.h"
#include "graphics/particle/ParticleEffects.h"
#include "graphics/particle/Spark.h"
#include "graphics/effects/Decal.h"
#include "graphics/effects/Trail.h"

#include "physics/Collisions.h"
#include "physics/ArrowSweep.h"

#include "platform/Platform.h"
#include "platform/profiler/Profiler.h"

#include "util/Flags.h"
#include "util/Range.h"


enum ProjectileFlag : u8 {
	ATO_UNDERWATER = 1 << 0,
	ATO_FIERY      = 1 << 1
};
DECLARE_FLAGS(ProjectileFlag, ProjectileFlags)
DECLARE_FLAGS_OPERATORS(ProjectileFlags)

struct alignas(16) Projectile {
	
	Vec3f vector = Vec3f(0.f);
	float gravity = 0.f;
	Vec3f initial_position = Vec3f(0.f);
	float damages = 0.f;
	Vec3f position = Vec3f(0.f);
	float poisonous = 0.f;
	ArrowCoating coating;
	float effectPower = 1.f;
	
	glm::quat quat = quat_identity();
	glm::quat rotation = quat_identity();
	
	EERIE_3DOBJ * obj = nullptr;
	std::unique_ptr<Trail> m_trail;
	
	EntityHandle source;
	VertexId attach;
	ProjectileFlags flags;
	bool piercing = false;
	bool recovered = false;
	bool deflected = false;
	//! Stuck arrows follow the shield's transformed triangle, including after it is dropped.
	EntityHandle stuckEquipment;
	std::string stuckEquipmentId;
	std::array<VertexId, 3> stuckVertices;
	Vec3f equipmentOffset = Vec3f(0.f);
	glm::quat equipmentRotation = quat_identity();
	//! A free extra arrow (archery mastery volley): it cannot be taken back from the world
	bool bonus = false;
	std::vector<EntityHandle> piercedTargets;
	GameInstant throwTime;
	//! Scene area of the arrow when it was last drawn stuck in the world, for the player to take it back
	EERIE_2D_BBOX screenBox;
	
	Projectile() noexcept {
		screenBox.reset();
	}
	
};

static std::vector<Projectile> g_projectiles;

//! Player arrows kept stuck in the world (3DS is CPU bound: each one is transformed and drawn every frame)
static constexpr size_t MaxStuckArrows = 32;
//! Distance up to which the player takes back a stuck arrow, as items (InterClick)
static constexpr float StuckArrowReach = 360.f;
//! Extra scene pixels around a stuck arrow: it is too thin to be aimed at exactly with the crosshair
static constexpr float StuckArrowPickMargin = 6.f;

static bool IsPointInField(const Vec3f & pos) {
	
	for(const Spell & spell : spells.ofType(SPELL_CREATE_FIELD)) {
		if(Entity * field = entities.get(static_cast<const CreateFieldSpell &>(spell).m_entity)) {
			Cylinder cyl = Cylinder(pos + Vec3f(0.f, 17.5f, 0.f), 35.f, -35.f);
			if(isCylinderCollidingWithPlatform(cyl, *field)) {
				return true;
			}
		}
	}
	
	return false;
}

void ARX_THROWN_OBJECT_KillAll() {
	g_projectiles.clear();
}

//! A missed arrow of the player stuck in the world, not a free one and not already kept by a target
static bool isTakeableArrow(const Projectile & projectile) {
	return projectile.obj && projectile.vector == Vec3f(0.f) && projectile.source == EntityHandle_Player
	       && !projectile.bonus && !projectile.recovered;
}

static Projectile * getTakeableArrowAt(const Vec2s & pos) {

	// Taking back arrows is an addition of the port
	if(!portGameplay()) {
		return nullptr;
	}

	if(g_dualScreenLayout && !sceneViewportRect().contains(Vec2i(pos))) {
		return nullptr;
	}

	const Vec2f testPos = windowToScene(Vec2f(pos));
	Projectile * found = nullptr;
	float foundDistance = 0.f;
	for(Projectile & projectile : g_projectiles) {
		const EERIE_2D_BBOX & box = projectile.screenBox;
		if(!isTakeableArrow(projectile) || !box.valid()
		   || testPos.x < box.min.x - StuckArrowPickMargin || testPos.x > box.max.x + StuckArrowPickMargin
		   || testPos.y < box.min.y - StuckArrowPickMargin || testPos.y > box.max.y + StuckArrowPickMargin) {
			continue;
		}
		const float distance = fdist(player.pos, projectile.position);
		if((distance <= StuckArrowReach || player.m_telekinesis) && (!found || distance < foundDistance)) {
			found = &projectile;
			foundDistance = distance;
		}
	}

	return found;
}

bool ARX_THROWN_OBJECT_IsArrowAt(const Vec2s & pos) {
	return getTakeableArrowAt(pos) != nullptr;
}

bool ARX_THROWN_OBJECT_TakeArrowAt(const Vec2s & pos) {

	Projectile * projectile = getTakeableArrowAt(pos);
	if(!projectile || !entities.player()->inventory || !insertSingleArrow(*entities.player()->inventory)) {
		// No room in the bag: the arrow stays where it is
		return false;
	}

	ARX_SOUND_PlayInterface(g_snd.INVSTD);
	// Removed with the other finished projectiles by the next ARX_THROWN_OBJECT_Manage
	projectile->obj = nullptr;
	projectile->screenBox.reset();

	return true;
}

glm::quat getProjectileQuatFromVector(Vec3f vector) {
	Anglef angle = vectorToAngle(vector);
	return glm::quat(glm::vec3(glm::radians(-angle.getPitch()), glm::radians(-angle.getYaw()), 0.f));
}

void ARX_THROWN_OBJECT_Throw(EntityHandle source, const Vec3f & position, const Vec3f & vect, float gravity,
                             EERIE_3DOBJ * obj, VertexId attach, const glm::quat & rotation,
                             float damages, float poisonous, ArrowCoating coating) {
	
	arx_assert(obj);
	
	// The free arrows of a volley leave in the same frame from the same point as the paid one
	const GameInstant now = g_gameTime.now();
	const bool bonus = std::any_of(g_projectiles.begin(), g_projectiles.end(), [&](const Projectile & other) {
		return other.source == source && other.throwTime == now && other.initial_position == position;
	});
	
	Projectile & projectile = g_projectiles.emplace_back();
	projectile.bonus = bonus;
	projectile.throwTime = now;
	
	projectile.damages = damages;
	projectile.position = position;
	projectile.initial_position = position;
	projectile.vector = vect;
	projectile.quat = getProjectileQuatFromVector(vect) * rotation;
	projectile.gravity = gravity;
	projectile.source = source;
	projectile.obj = obj;
	projectile.rotation = rotation;
	projectile.attach = attach;
	projectile.poisonous = poisonous;
	projectile.coating = coating;
	projectile.piercing = portGameplay() && source == EntityHandle_Player && Random::getf() < player.arrowPierceChance();
	
	projectile.m_trail = std::make_unique<ArrowTrail>();
	projectile.m_trail->SetNextPosition(projectile.position);
	projectile.m_trail->Update(g_gameTime.lastFrameDuration());
	
	projectile.flags = 0;
	
	if(source == EntityHandle_Player) {
		Entity * tio = entities.get(player.equiped[EQUIP_SLOT_WEAPON]);
		if(tio) {
			if(tio->ioflags & IO_FIERY)
				projectile.flags |= ATO_FIERY;
		}
	}
	
}

static float ARX_THROWN_ComputeDamages(const Projectile & projectile, Entity & target) {
	
	const bool sneakAttack = portGameplay() && projectile.source == EntityHandle_Player && ARX_PLAYER_CanBackstab(target);
	SendIOScriptEvent(entities.player(), &target, SM_AGGRESSION);
	
	float distance = fdist(projectile.position, projectile.initial_position);
	float distance_modifier = 1.f;
	// Original range scaling restored: x0.5 up to 500, x1 at 1000, x2 from 2000.
	const float distance_limit = 1000.f;
	if(distance < distance_limit * 2.f) {
		distance_modifier = distance / distance_limit;
		if(distance_modifier < 0.5f)
			distance_modifier = 0.5f;
	} else {
		distance_modifier = 2.f;
	}
	
	float critical = 1.f;
	// At most 75 % (decisions/0021-difficulty-levels.md, "2026-10-21"), as the melee crit
	const float criticalChance = (player.m_attributeFull.dexterity - 9.f) * 2.f + player.m_skillFull.projectile * 0.2f;
	if(Random::getf(0.f, 100.f) <= (portGameplay() ? std::min(criticalChance, PlayerMaxCriticalChance)
	                                               : criticalChance)) {
		if(SendIOScriptEvent(nullptr, entities.player(), SM_CRITICAL, "bow") != REFUSE) {
			critical = 1.5f;
		}
	}
	
	float backstab = 1.f;
	if(portGameplay()) {
		if(sneakAttack) {
			SendIOScriptEvent(nullptr, entities.player(), SM_BACKSTAB, "bow");
			backstab = ARX_PLAYER_BackstabMultiplier();
		}
	} else if(target._npcdata->npcflags & NPCFLAG_BACKSTAB) {
		if(Random::getf(0.f, 100.f) <= player.m_skillFull.stealth) {
			if(SendIOScriptEvent(nullptr, entities.player(), SM_BACKSTAB, "bow") != REFUSE) {
				backstab = 1.5f;
			}
		}
	}

	float ac, absorb;
	if(&target == entities.player()) {
		ac = player.m_miscFull.armorClass;
		absorb = ARX_PLAYER_DefenseAbsorb();
	} else {
		ac = ARX_INTERACTIVE_GetArmorClass(&target);
		absorb = target._npcdata->absorb;
		if(projectile.source == EntityHandle_Player) {
			// The player's arrows pierce armour with the projectile skill (Player::arrowArmorPiercing)
			const float piercing = player.arrowArmorPiercing();
			ac *= 1.f - piercing;
			absorb *= 1.f - piercing * 0.5f;
		}
	}
	
	std::string_view amat = "flesh";
	if(!target.armormaterial.empty()) {
		amat = target.armormaterial;
	}
	if(&target == entities.player()) {
		Entity * io = entities.get(player.equiped[EQUIP_SLOT_ARMOR]);
		if(io) {
			if(!io->armormaterial.empty()) {
				amat = io->armormaterial;
			}
		}
	}
	
	float power = std::min(projectile.damages * 0.05f, 1.f) * 0.15f + 0.85f;
	ARX_SOUND_PlayCollision(amat, "dagger", power, 1.f, projectile.position, entities.player());
	
	float dmgs = projectile.damages * critical * backstab * (1.f - absorb * 0.01f) * distance_modifier;
	
	if(dmgs <= 0.f || Random::getf(0.f, 100.f) < ac - projectile.damages) {
		return 0.f;
	}
	
	return dmgs;
}

static void CheckExp(const Projectile & projectile) {
	
	if((projectile.flags & ATO_FIERY) && !(projectile.flags & ATO_UNDERWATER)) {
		const Vec3f & pos = projectile.position;
		
		spawnFireHitParticle(pos, 0);
		PolyBoomAddScorch(pos);
		LaunchFireballBoom(pos, 10);
		doSphericDamage(Sphere(pos, 50.f), FieryArrowBaseDamage * projectile.effectPower, DAMAGE_AREA, nullptr,
		                DAMAGE_TYPE_FAKESPELL | DAMAGE_TYPE_FIRE | DAMAGE_TYPE_MAGICAL, entities.player());
		ARX_SOUND_PlaySFX(g_snd.SPELL_FIRE_HIT, &pos);
		spawnAudibleSound(pos, *entities.player());
		
		EERIE_LIGHT * light = dynLightCreate();
		if(light && g_gameTime.lastFrameDuration() > 0) {
			light->intensity = 3.9f;
			light->fallstart = 400.f;
			light->fallend   = 440.f;
			light->rgb = Color3f(1.f, .8f, .6f) - randomColor3f() * Color3f(.2f, .2f, .2f);
			light->pos = pos;
			light->ex_flaresize = 40.f;
			light->duration = 1500ms;
		}
	}
}

static bool arrowEquipmentFrame(const Entity & item, const std::array<VertexId, 3> & vertices,
                                Vec3f & origin, glm::mat3 & basis) {
	if(!item.obj) return false;
	for(VertexId v : vertices) if(!v || size_t(v) >= item.obj->vertexWorldPositions.size()) return false;
	origin = item.obj->vertexWorldPositions[vertices[0]].v;
	Vec3f x = item.obj->vertexWorldPositions[vertices[1]].v - origin;
	Vec3f z = glm::cross(x, item.obj->vertexWorldPositions[vertices[2]].v - origin);
	if(glm::dot(x, x) < 0.0001f || glm::dot(z, z) < 0.0001f) return false;
	x = glm::normalize(x);
	z = glm::normalize(z);
	basis = glm::mat3(x, glm::cross(z, x), z);
	return true;
}

static void updateEquipmentArrow(Projectile & projectile) {
	if(projectile.stuckEquipmentId.empty()) return;
	Entity * item = entities.get(projectile.stuckEquipment);
	Vec3f origin;
	glm::mat3 basis;
	if(!item || item->idString() != projectile.stuckEquipmentId || item->show == SHOW_FLAG_IN_INVENTORY
	   || item->show == SHOW_FLAG_HIDDEN || item->show == SHOW_FLAG_MEGAHIDE
	   || !arrowEquipmentFrame(*item, projectile.stuckVertices, origin, basis)) {
		projectile.stuckEquipmentId.clear(); // Leave the arrow in the world if the shield goes away.
		return;
	}
	projectile.position = origin + basis * projectile.equipmentOffset;
	projectile.quat = glm::quat_cast(basis) * projectile.equipmentRotation;
}

static void stopArrowOnEquipment(Projectile & projectile, const EntityRaycastResult & hit, const Vec3f & tip) {
	if(projectile.coating.type == ArrowTreatment::Fire && !(projectile.flags & ATO_UNDERWATER)
	   && !EEIsUnderWater(hit.pos)) {
		igniteArrowImpact(hit.pos, hit.entity);
		if((hit.entity->type_flags & OBJECT_TYPE_SHIELD) && hit.entity->owner()) {
			Entity * owner = hit.entity->owner();
			dropLinkedEntity(*owner, *hit.entity);
		}
	}
	projectile.coating = {};
	projectile.position += hit.pos - tip;
	projectile.piercing = false;
	projectile.damages = 0.f;
	projectile.poisonous = 0.f;
	projectile.flags &= ~ATO_FIERY; // A blocked arrow cannot explode through its blocker.
	if(projectile.m_trail) projectile.m_trail.reset();
	if(!(hit.entity->type_flags & OBJECT_TYPE_SHIELD)) {
		// A blade deflects the arrow down; it cannot deal another hit on the way to the floor.
		projectile.deflected = true;
		projectile.vector = Vec3f(0.f, 0.15f, 0.f);
		projectile.gravity = 0.0004f;
		playNpcEquipmentBlock(hit);
		return;
	}
	projectile.vector = Vec3f(0.f);
	projectile.gravity = 0.f;
	for(size_t i = 0; i < 3; ++i) projectile.stuckVertices[i] = hit.face->vid[i];
	Vec3f origin;
	glm::mat3 basis;
	if(arrowEquipmentFrame(*hit.entity, projectile.stuckVertices, origin, basis)) {
		projectile.stuckEquipment = hit.entity->index();
		projectile.stuckEquipmentId = hit.entity->idString();
		projectile.equipmentOffset = glm::transpose(basis) * (projectile.position - origin);
		projectile.equipmentRotation = glm::inverse(glm::quat_cast(basis)) * projectile.quat;
	}
	playNpcEquipmentBlock(hit);
}

static void stopArrowOnScene(Projectile & projectile, const Vec3f & original, const Vec3f & tip,
                             const Vec3f & impact, const RaycastResult & wall, bool background) {
	if(projectile.coating.type == ArrowTreatment::Fire && !(projectile.flags & ATO_UNDERWATER)) {
		igniteArrowImpact(impact, nullptr, background ? wall.hit : nullptr);
	}
	projectile.coating = {};
	projectile.position = original + impact - tip;
	ParticleSparkSpawn(impact, background ? 14 : 24);
	CheckExp(projectile);
	if(Entity * source = entities.get(projectile.source)) {
		spawnAudibleSound(impact, *source);
		std::string_view material = "earth";
		if(background && wall.hit && wall.hit->tex && !wall.hit->tex->m_texName.empty()) {
			material = GetMaterialString(wall.hit->tex->m_texName);
		}
		ARX_SOUND_PlayCollision("dagger", material, 1.f, 1.f, impact, source);
	}
	if(background) projectile.vector = Vec3f(0.f);
	else projectile.obj = nullptr;
}

static std::vector<EntityHandle> arrowCollisionCandidates(const Vec3f & from, const Vec3f & to, EntityHandle source) {
	std::vector<EntityHandle> result;
	const Vec3f travel = to - from;
	const float length2 = glm::dot(travel, travel);
	for(Entity & entity : entities.inScene(~(IO_CAMERA | IO_MARKER))) {
		if(entity.index() == source || !entity.obj) continue;
		const float t = length2 > 0.f ? glm::clamp(glm::dot(entity.pos - from, travel) / length2, 0.f, 1.f) : 0.f;
		if(fartherThan(entity.pos, from + travel * t, 550.f)) continue;
		if(entity.ioflags & IO_NPC) updateNpcCollisionPose(entity);
		result.push_back(entity.index());
	}
	return result;
}

static bool arrowSphereTargets(const Sphere & sphere, const std::vector<EntityHandle> & candidates,
                               std::vector<Entity *> & targets) {
	for(EntityHandle handle : candidates) {
		if(Entity * entity = entities.get(handle); entity && CheckEntityInSphere(sphere, *entity)) targets.push_back(entity);
	}
	return !targets.empty();
}

static bool blockFlyingArrow(Projectile & projectile, const Vec3f & original_pos) {
	if(portGameplay() && projectile.source == EntityHandle_Player && !projectile.deflected) {
		const Vec3f travel = projectile.position - original_pos;
		for(const EERIE_ACTIONLIST & action : projectile.obj->actionlist) {
			if(GetHitValue(action.name) < 0.f) continue;
			const Vec3f tip = projectile.obj->vertexWorldPositions[action.idx].v;
			EntityRaycastResult block = traceNpcEquipment(tip, tip + travel, nullptr, &projectile.piercedTargets);
			if(block) { stopArrowOnEquipment(projectile, block, tip + travel); return true; }
		}
	}
	return false;
}

void ARX_THROWN_OBJECT_Render(bool equipmentArrows) {
	
	for(Projectile & projectile : g_projectiles) {
		
		if(equipmentArrows != !projectile.stuckEquipmentId.empty()) continue;
		arx_assert(projectile.obj);
		updateEquipmentArrow(projectile);
		
		TransformInfo t(projectile.position, projectile.quat);
		t.pos = t(projectile.obj->vertexlist[projectile.obj->origin].v
		          - projectile.obj->vertexlist[projectile.attach].v);
		// Object has to be retransformed because arrows share the same object
		DrawEERIEInter_ModelTransform(projectile.obj, t);
		DrawEERIEInter_ViewProjectTransform(projectile.obj);
		DrawEERIEInter_Render(projectile.obj, t, nullptr);

		// The arrows share one object: its screen area is only known right after it is projected for this one
		if(isTakeableArrow(projectile)) {
			projectile.screenBox = UpdateBbox2d(*projectile.obj);
		} else {
			projectile.screenBox.reset();
		}
		
		if(projectile.m_trail) {
			projectile.m_trail->Render();
		}
		
	}
	
}

static void ARX_THROWN_OBJECT_ManageProjectile(Projectile & projectile, ShortGameDuration timeDelta) {
	
	arx_assume(timeDelta >= 0 && timeDelta <= GameTime::MaxFrameDuration);
	
	arx_assert(projectile.obj);
	
	float timeDeltaMs = toMsf(timeDelta);
	updateEquipmentArrow(projectile);
	
	// Is Object Visible & Near ?
	
	if(!g_tiles->isInActiveTile(projectile.position)) {
		// Projectile got outside of the world
		projectile.obj = nullptr;
		return;
	}
	
	if(projectile.vector == Vec3f(0.f)) {
		if(projectile.m_trail) {
			projectile.m_trail->Update(timeDelta);
			if(projectile.m_trail->emtpy()) {
				projectile.m_trail = nullptr;
			}
		}
		return;
	}
	
	TransformInfo t(projectile.position, projectile.quat);
	t.pos = t(projectile.obj->vertexlist[projectile.obj->origin].v
	          - projectile.obj->vertexlist[projectile.attach].v);
	DrawEERIEInter_ModelTransform(projectile.obj, t);
	
	if((projectile.flags & ATO_FIERY) && !(projectile.flags & ATO_UNDERWATER)) {
		EERIE_LIGHT * light = dynLightCreate();
		if(light && g_gameTime.lastFrameDuration() > 0) {
			light->intensity = 1.f;
			light->fallstart = 100.f;
			light->fallend   = 240.f;
			light->rgb = Color3f(1.f, .8f, .6f) - randomColor3f() * Color3f(.2f, .2f, .2f);
			light->pos = projectile.position;
			light->ex_flaresize = 40.f;
			light->extras |= EXTRAS_FLARE;
			light->duration = std::chrono::duration<float, std::milli>(g_framedelay * 0.5f);
		}
		createObjFireParticles(projectile.obj, 6, 2, 180ms);
	}
	
	if(projectile.coating.type != ArrowTreatment::None && !(projectile.flags & ATO_UNDERWATER)) {
		for(const EERIE_ACTIONLIST & action : projectile.obj->actionlist) {
			if(GetHitValue(action.name) >= 0.f) { drawFlyingArrowTip(projectile.obj->vertexWorldPositions[action.idx].v, projectile.coating); break; }
		}
	}
	Vec3f original_pos = projectile.position;
	projectile.position += projectile.vector * timeDeltaMs;
	
	if(projectile.gravity != 0.f) {
		projectile.vector.y += projectile.gravity * timeDeltaMs;
		projectile.quat = getProjectileQuatFromVector(projectile.vector) * projectile.rotation;
	}
	
	const Vec3f travel = projectile.position - original_pos;
	const auto candidates = g_dualScreenLayout ? arrowCollisionCandidates(original_pos, projectile.position, projectile.source)
	                                          : std::vector<EntityHandle>();
	if(blockFlyingArrow(projectile, original_pos)) return;

	if(projectile.coating.type != ArrowTreatment::Fire) {
		igniteLights(Sphere(original_pos, 10.f), false, true);
		igniteEntities(Sphere(original_pos, 10.f), false);
	}
	
	{
		Vec3f wpos = projectile.position;
		wpos.y += 20.f;
		EERIEPOLY * ep = EEIsUnderWater(wpos);
		if(projectile.flags & ATO_UNDERWATER) {
			if(!ep) {
				projectile.flags &= ~ATO_UNDERWATER;
				ARX_SOUND_PlaySFX(g_snd.PLOUF, &projectile.position);
			}
		} else if(ep) {
			projectile.flags |= ATO_UNDERWATER;
			if(projectile.coating.type == ArrowTreatment::Fire) projectile.coating = {};
			ARX_SOUND_PlaySFX(g_snd.PLOUF, &projectile.position);
		}
	}
	
	// Check for collision MUST be done after DRAWING !!!!
	for(EERIE_ACTIONLIST & action : projectile.obj->actionlist) {
		
		float rad = GetHitValue(action.name);
		if(rad == -1.f) {
			continue;
		}
		rad *= .5f;
		
		const Vec3f v0 = projectile.obj->vertexWorldPositions[action.idx].v;
		
		const RaycastResult result = raycastScene(g_dualScreenLayout ? v0 : original_pos,
		                                         g_dualScreenLayout ? v0 + travel : v0,
		                                         POLY_WATER | POLY_TRANS | POLY_NOCOL);
		if((!g_dualScreenLayout && result) || IsPointInField(v0)) {
			stopArrowOnScene(projectile, original_pos, v0, result ? result.pos : v0, result, bool(result));
			return;
		}
		// Visit body contacts before the wall, and never sample through it.
		const Vec3f sweepTravel = g_dualScreenLayout && result ? result.pos - v0 : travel;

		if(projectile.deflected) {
			if(g_dualScreenLayout && result) {
				stopArrowOnScene(projectile, original_pos, v0, result.pos, result, true);
				return;
			}
			continue;
		}

		const size_t steps = g_dualScreenLayout ? arrowSweepSteps(sweepTravel, rad + 3.f) : 12;
		for(size_t k = g_dualScreenLayout ? 0 : 1; k <= steps; k++) {
			float precision = float(k) * 0.5f;
			
			Sphere sphere;
			sphere.origin = g_dualScreenLayout ? arrowSweepPoint(v0, sweepTravel, k, steps)
			                                  : v0 + projectile.vector * precision * 4.5f;
			sphere.radius = rad + 3.f;
			
			if(g_dualScreenLayout && IsPointInField(sphere.origin)) {
				stopArrowOnScene(projectile, original_pos, v0, sphere.origin, result, false);
				return;
			}
			std::vector<Entity *> sphereContent;
			const bool found = g_dualScreenLayout ? arrowSphereTargets(sphere, candidates, sphereContent)
			                                      : CheckEverythingInSphere(sphere, entities.get(projectile.source), nullptr, sphereContent);
			if(!found) {
				continue;
			}
			
			// Belongs to the swept flight: the plain layout keeps the original entity order
			if(g_dualScreenLayout) {
				std::sort(sphereContent.begin(), sphereContent.end(), [&](const Entity * a, const Entity * b) {
					return glm::dot(a->pos - original_pos, projectile.vector) < glm::dot(b->pos - original_pos, projectile.vector);
				});
			}
			bool need_kill = false;
			for(Entity & target : util::dereference(sphereContent)) {
				
				if(target.index() == projectile.source
				   || std::find(projectile.piercedTargets.begin(), projectile.piercedTargets.end(), target.index())
				      != projectile.piercedTargets.end()) {
					continue;
				}
				
				const VertexId hitpoint = closestHitVertex(target, sphere.origin);
				if(g_dualScreenLayout && (!hitpoint || raycastScene(v0, target.obj->vertexWorldPositions[hitpoint].v,
				                                                  POLY_WATER | POLY_TRANS | POLY_NOCOL))) continue;
				if(target.ioflags & IO_NPC) {
					
					if(projectile.source == EntityHandle_Player) {
						
						if(!hitpoint) continue;
						const Vec3f body = target.obj->vertexWorldPositions[hitpoint].v;
						EntityRaycastResult block = traceNpcEquipment(v0, body, nullptr, &projectile.piercedTargets);
						if(block) { stopArrowOnEquipment(projectile, block, v0 + (projectile.position - original_pos)); return; }
						float damages = ARX_THROWN_ComputeDamages(projectile, target);
						if(damages > 0.f && isHeadHit(target, hitpoint)) {
							damages *= HeadshotMultiplier;
						}
						if(damages > 0.f) {
							
							Color color = target._npcdata->blood_color;
							Vec3f pos = target.obj->vertexWorldPositions[hitpoint].v;
							
							target._npcdata->SPLAT_TOT_NB = 0;
							ARX_PARTICLES_Spawn_Blood2(original_pos, damages, color, &target);
							
							ARX_PARTICLES_Spawn_Blood2(pos, damages, color, &target);
							// Store a recovered arrow before lethal damage can move the corpse's loot.
							// Every arrow that hits rolls on its own; they add up in one quiver of the target
							// (one per poison), saved with its inventory. A piercing arrow stays in one target at most.
							if(portGameplay() && !projectile.recovered && Random::getf() < player.arrowRecoveryChance()) {
								if(!target.inventory) {
									target.inventory = std::make_unique<Inventory>(&target, Vec2s(3, 11));
								}
								// The arrow left in a venomous creature (its own SET_POISONOUS, as spiders and
								// zombies have, not a poisoned weapon) comes out coated with that venom.
								const short venom = (target.poisonous > 0 && target.poisonous_count != 0)
								                    ? target.poisonous : 0;
								projectile.recovered = insertSingleArrow(*target.inventory, venom);
							}
							float dealt = damageNpc(target, damages, entities.get(projectile.source), nullptr, DAMAGE_TYPE_METAL, &pos);
							applyNpcLimbHit(target, hitpoint, dealt);
							if(dealt > 0.f) applyArrowEffect(target, arrowRules::impactCoating(projectile.coating, projectile.effectPower));
							
							if(Random::getf(0.f, 100.f) > target._npcdata->resist_poison) {
								target._npcdata->poisonned += projectile.poisonous * projectile.effectPower;
							}
							
							CheckExp(projectile);
							
						} else {
							spawnAudibleSound(v0, *entities.player());
							ParticleSparkSpawn(v0, 14);
						}
						
					}
					
				} else { // not NPC
					if(projectile.coating.type == ArrowTreatment::Fire && !(projectile.flags & ATO_UNDERWATER)) igniteArrowImpact(sphere.origin, &target);
					
					if(Entity * source = entities.get(projectile.source)) {
						if(target.ioflags & IO_FIX) {
							damageProp(target, 0.1f, source, nullptr, DAMAGE_TYPE_METAL);
						}
						spawnAudibleSound(v0, *source);
					}
					
					ParticleSparkSpawn(v0, 14);
					
					CheckExp(projectile);
					
				}
				
				if(projectile.piercing && (target.ioflags & IO_NPC)) {
					projectile.piercedTargets.push_back(target.index());
					projectile.damages *= arrowRules::PiercingRetention;
					projectile.effectPower *= arrowRules::PiercingRetention;
					// Recheck this same swept segment after omitting the body just pierced.
					if(blockFlyingArrow(projectile, original_pos)) return;
					continue;
				}

				projectile.vector = Vec3f(0.f);
				
				need_kill = true;
				
			}
			
			if(need_kill) {
				projectile.obj = nullptr;
				return;
			}
			
		}
		
		if(g_dualScreenLayout && result) {
			stopArrowOnScene(projectile, original_pos, v0, result.pos, result, true);
			return;
		}

	}
	
	if(projectile.m_trail) {
		projectile.m_trail->SetNextPosition(projectile.position);
		projectile.m_trail->Update(timeDelta);
	}
	
}

void ARX_THROWN_OBJECT_Manage(ShortGameDuration timeDelta) {
	
	ARX_PROFILE_FUNC();
	
	for(Projectile & projectile : g_projectiles) {
		ARX_THROWN_OBJECT_ManageProjectile(projectile, timeDelta);
	}
	
	util::unordered_remove_if(g_projectiles, [](const Projectile & projectile) { return !projectile.obj; });

	// The oldest stuck arrows go first above the limit
	size_t stuck = std::count_if(g_projectiles.begin(), g_projectiles.end(), [](const Projectile & projectile) {
		return projectile.vector == Vec3f(0.f);
	});
	while(stuck > MaxStuckArrows) {
		auto oldest = g_projectiles.end();
		for(auto it = g_projectiles.begin(); it != g_projectiles.end(); ++it) {
			if(it->vector == Vec3f(0.f) && (oldest == g_projectiles.end() || it->throwTime < oldest->throwTime)) {
				oldest = it;
			}
		}
		if(oldest != g_projectiles.end() - 1) {
			*oldest = std::move(g_projectiles.back());
		}
		g_projectiles.pop_back();
		stuck--;
	}

}
