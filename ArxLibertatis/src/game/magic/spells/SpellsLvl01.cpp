/*
 * Copyright 2014-2022 Arx Libertatis Team (see the AUTHORS file)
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

#include "game/magic/spells/SpellsLvl01.h"

#include <utility>

#include "core/Application.h"
#include "core/Core.h"
#include "core/PortGameplay.h"
#include "core/GameTime.h"

#include "game/Damage.h"
#include "game/Entity.h"
#include "game/Equipment.h"
#include "game/EntityManager.h"
#include "game/Player.h"
#include "game/EntityManager.h"
#include <algorithm>
#include "game/Spells.h"
#include "game/magic/spells/BeaconRules.h"
#include "graphics/Raycast.h"
#include "gui/Notification.h"
#include "core/Localisation.h"
#include "script/ScriptEvent.h"
#include "game/spell/Cheat.h"
#include "game/NPC.h"
#include "game/effect/ParticleSystems.h"
#include "game/magic/spells/SpellsLvl03.h"

#include "graphics/particle/ParticleEffects.h"
#include "graphics/particle/ParticleManager.h"

#include "physics/Collisions.h"

#include "scene/GameSound.h"
#include "scene/Object.h"

#include "util/Range.h"

bool MagicSightSpell::CanLaunch() {
	return spells.getSpellByCaster(m_caster, m_type) == nullptr;
}

void MagicSightSpell::Launch() {
	
	m_fManaCostPerSecond = 0.36f;
	
	m_hasDuration = m_launchDuration >= 0;
	m_duration = m_hasDuration ? m_launchDuration : 0;
	
	ARX_SOUND_PlaySFX(g_snd.SPELL_VISION_START, &m_caster_pos);
	
	if(m_caster == EntityHandle_Player) {
		player.m_improve = true;
		m_snd_loop = ARX_SOUND_PlaySFX_loop(g_snd.SPELL_VISION_LOOP, &m_caster_pos, 1.f);
	}
}

void MagicSightSpell::End() {
	
	if(m_caster == EntityHandle_Player) {
		player.m_improve = false;
	}
	
	ARX_SOUND_Stop(m_snd_loop);
	m_snd_loop = audio::SourcedSample();
	
	Entity * caster = entities.get(m_caster);
	if(caster) {
		ARX_SOUND_PlaySFX(g_snd.SPELL_VISION_START, &caster->pos);
	}
}

void MagicSightSpell::Update() {
	
	if(m_caster == EntityHandle_Player) {
		Vec3f pos = ARX_PLAYER_FrontPos();
		ARX_SOUND_RefreshPosition(m_snd_loop, pos);
	}
}

static void LaunchMagicMissileExplosion(const Vec3f & _ePos, bool mrCheat) {
	
	std::unique_ptr<ParticleSystem> particles = std::make_unique<ParticleSystem>();
	if(mrCheat) {
		particles->SetParams(g_particleParameters[ParticleParam_MagicMissileExplosionMar]);
	} else {
		particles->SetParams(g_particleParameters[ParticleParam_MagicMissileExplosion]);
	}
	particles->SetPos(_ePos);
	g_particleManager.AddSystem(std::move(particles));
	
	EERIE_LIGHT * light = dynLightCreate();
	if(light) {
		light->intensity = 2.3f;
		light->fallstart = 250.f;
		light->fallend   = 420.f;
		if(mrCheat) {
			light->rgb = Color3f(1.f, 0.3f, .8f);
		} else {
			light->rgb = Color3f(0.f, 0.f, .8f);
		}
		light->pos = _ePos;
		light->duration = 1500ms;
	}
	
	ARX_SOUND_PlaySFX(g_snd.SPELL_MM_HIT, &_ePos);
	
}

MagicMissileSpell::MagicMissileSpell()
	: m_mrCheat(false)
{ }

bool MagicMissileSpell::firstHitOnTarget(EntityHandle target) {
	if(std::find(m_damagedTargets.begin(), m_damagedTargets.end(), target) != m_damagedTargets.end()) {
		return false;
	}
	m_damagedTargets.push_back(target);
	return true;
}

void MagicMissileSpell::Launch() {
	m_damagedTargets.clear();
	
	m_duration = 6s;
	m_hasDuration = true;
	
	m_hand_group = entities[m_caster]->obj->fastaccess.primary_attach;
	
	if(m_hand_group) {
		m_hand_pos = entities[m_caster]->obj->vertexWorldPositions[m_hand_group].v;
	}
	
	Vec3f startPos = m_hand_pos;
	float pitch, yaw;
	if(m_caster == EntityHandle_Player) {
		pitch = player.angle.getPitch();
		yaw = player.angle.getYaw();
		if(!m_hand_group) {
			startPos = player.pos + angleToVectorXZ(yaw);
		}
	} else {
		pitch = 0.f;
		yaw = entities[m_caster]->angle.getYaw();
		if(!m_hand_group) {
			startPos = entities[m_caster]->pos;
		}
	}
	
	const Vec3f equipmentStart = startPos;
	startPos += angleToVector(Anglef(pitch, yaw, 0.f)) * 60.f;
	
	if(m_caster != EntityHandle_Player) {
		Entity * io = entities[m_caster];
		if(Entity * entityTarget = entities.get(io->targetinfo)) {
			const Vec3f & p1 = m_caster_pos;
			const Vec3f & p2 = entityTarget->pos;
			pitch = -glm::degrees(getAngle(p1.y, p1.z, p2.y, p2.z + glm::distance(getXZ(p2), getXZ(p1))));
		} else if(Entity * spellTarget = entities.get(m_target)) {
			const Vec3f & p1 = m_caster_pos;
			const Vec3f & p2 = spellTarget->pos;
			pitch = -glm::degrees(getAngle(p1.y, p1.z, p2.y, p2.z + glm::distance(getXZ(p2), getXZ(p1))));
		}
	}
	
	m_mrCheat = (m_caster == EntityHandle_Player && cur_mr == CHEAT_ENABLED);
	
	GameDuration lMax = 0;
	
	size_t number;
	if(cur_mx == CHEAT_ENABLED || cur_rf == CHEAT_ENABLED) {
		number = size_t(m_level);
	} else {
		number = glm::clamp<size_t>(size_t(m_level + 1) / 2, 1, 5);
	}
	
	m_lights.reserve(number);
	m_missiles.reserve(number);
	
	for(size_t i = 0; i < number; i++) {
		LightHandle lightHandle;
		EERIE_LIGHT * el = dynLightCreate(lightHandle);
		if(el) {
			el->intensity = 0.7f + 2.3f;
			el->fallend = 190.f;
			el->fallstart = 80.f;
			
			if(m_mrCheat) {
				el->rgb = Color3f(1.f, 0.3f, 0.8f);
			} else {
				el->rgb = Color3f(0.f, 0.f, 1.f);
			}
			
			el->pos = startPos;
			el->duration = 300ms;
		}
		m_lights.push_back(lightHandle);
	}
	
	for(size_t i = 0; i < number; i++) {
		
		if(!m_mrCheat) {
			m_missiles.emplace_back(std::make_unique<CMagicMissile>());
		} else {
			m_missiles.emplace_back(std::make_unique<MrMagicMissileFx>());
		}
		
		CMagicMissile & missile = *m_missiles.back();
		PiercingState piercing;
		piercing.previousPosition = equipmentStart;
		piercing.enabled = portGameplay() && m_caster == EntityHandle_Player
		                   && Random::getf() < glm::clamp(player.m_skillFull.casting - 50.f, 0.f, 50.f) * 0.005f;
		m_piercing.push_back(std::move(piercing));
		
		Anglef angles(pitch, yaw, 0.f);
		
		if(i > 0) {
			angles.setPitch(angles.getPitch() + Random::getf(-4.0f, 4.0f));
			angles.setYaw(angles.getYaw() + Random::getf(-6.0f, 6.0f));
		}
		
		missile.Create(startPos, angles);
		
		GameDuration lTime = m_duration + Random::get(-1000ms, 1000ms);
		
		lTime = std::max(GameDuration(1s), lTime);
		lMax = std::max(lMax, lTime);
		
		missile.SetDuration(lTime);
	}
	
	ARX_SOUND_PlaySFX(g_snd.SPELL_MM_CREATE, &startPos);
	ARX_SOUND_PlaySFX(g_snd.SPELL_MM_LAUNCH, &startPos);
	snd_loop = ARX_SOUND_PlaySFX_loop(g_snd.SPELL_MM_LOOP, &startPos, 1.f);
	
	m_duration = lMax + 1s;
}

void MagicMissileSpell::End() {
	
	for(LightHandle light : m_lights) {
		endLightDelayed(light, 500ms);
	}
	
	m_missiles.clear();
	m_piercing.clear();
	
	ARX_SOUND_Stop(snd_loop);
	snd_loop = audio::SourcedSample();
}

static void stopMagicMissileOnEquipment(CMagicMissile & missile, const EntityRaycastResult & hit, bool cheat) {
	playNpcEquipmentBlock(hit);
	missile.eCurPos = hit.pos;
	LaunchMagicMissileExplosion(hit.pos, cheat);
	missile.SetTTL(1s);
	missile.bExplo = true;
	missile.bMove = false;
	// No DamageCreate here: a blocked direct missile must not splash through its blocker.
}

void MagicMissileSpell::Update() {
	
	for(size_t missileIndex = 0; missileIndex < m_missiles.size(); missileIndex++) {
		CMagicMissile & missile = *m_missiles[missileIndex];
		PiercingState & piercing = m_piercing[missileIndex];
		
		if(missile.bExplo) {
			continue;
		}
			
		const Vec3f incoming = piercing.previousPosition;
		piercing.previousPosition = missile.eCurPos;
		if(m_caster == EntityHandle_Player) {
			Vec3f end = missile.eCurPos;
			Vec3f travel = end - incoming;
			if(glm::dot(travel, travel) > 0.0001f) end += glm::normalize(travel) * 10.f;
			EntityRaycastResult block = traceNpcEquipment(incoming, end);
			if(block) {
				stopMagicMissileOnEquipment(missile, block, m_mrCheat);
				piercing.power = 0.f;
				continue;
			}
		}

		Sphere sphere = Sphere(missile.eCurPos, 10.f);
		
		Entity * caster = entities.get(m_caster);
		if(piercing.enabled && !CheckAnythingInSphere(sphere, caster, CAS_NO_NPC_COL)) {
			std::vector<Entity *> targets;
			CheckEverythingInSphere(sphere, caster, nullptr, targets);
			const Vec3f direction = missile.eCurPos - incoming;
			std::sort(targets.begin(), targets.end(), [&](const Entity * a, const Entity * b) {
				return glm::dot(a->pos - incoming, direction) < glm::dot(b->pos - incoming, direction);
			});
			bool blocked = false;
			bool equipmentStopped = false;
			for(Entity * target : targets) {
				if(!(target->ioflags & IO_NPC)) { blocked = true; continue; }
				if(target->_npcdata->lifePool.current <= 0.f
				   || std::find(piercing.hit.begin(), piercing.hit.end(), target->index()) != piercing.hit.end()) continue;
				piercing.hit.push_back(target->index());
				VertexId contact = m_caster == EntityHandle_Player ? closestHitVertex(*target, missile.eCurPos) : VertexId();
				if(contact && target->obj) {
					EntityRaycastResult block = traceNpcEquipment(incoming, target->obj->vertexWorldPositions[contact].v, target);
					if(block) {
						stopMagicMissileOnEquipment(missile, block, m_mrCheat);
						piercing.power = 0.f;
						equipmentStopped = true;
						break;
					}
				}
				LaunchMagicMissileExplosion(missile.eCurPos, m_mrCheat);
				damageNpc(*target, (4 + m_level * 0.2f) * 0.8f * piercing.power
				          * std::max(0.f, 1.f - target->_npcdata->resist_magic * 0.01f),
				          caster, this, DAMAGE_TYPE_MAGICAL, &missile.eCurPos, contact);
				piercing.power *= 0.75f;
			}
			if(equipmentStopped || !blocked) continue;
		}
		Entity * impact = nullptr;
		if(CheckAnythingInSphere(sphere, caster, CAS_NO_SAME_GROUP, &impact)) {
			
			LaunchMagicMissileExplosion(missile.eCurPos, m_mrCheat);
			if(caster) {
				spawnAudibleSound(missile.eCurPos, *caster);
			}
			
			missile.SetTTL(1s);
			missile.bExplo = true;
			missile.bMove  = false;
			
			DamageParameters damage;
			damage.pos = missile.eCurPos;
			damage.radius = 80.f;
			damage.damages = piercing.enabled ? 0.f : (4 + m_level * 0.2f) * 0.8f;
			damage.area = DAMAGE_FULL;
			damage.source = m_caster;
			damage.flags = DAMAGE_ONCE | DAMAGE_NOT_FRAME_DEPENDANT | DAMAGE_FLAG_DONT_HURT_SOURCE;
			damage.type = DAMAGE_TYPE_MAGICAL;
			if(!piercing.enabled && m_caster == EntityHandle_Player && impact && (impact->ioflags & IO_NPC)) {
				damage.impactTarget = impact->index();
				damage.impactVertex = closestHitVertex(*impact, missile.eCurPos);
			}
			DamageCreate(this, damage);
			
			Color3f rgb(.3f, .3f, .45f);
			ARX_PARTICLES_Add_Smoke(missile.eCurPos, 0, 6, rgb);
		}
	}
	
	Vec3f averageMissilePos = Vec3f(0.f);
	
	for(CMagicMissile & missile : util::dereference(m_missiles)) {
		missile.Update(g_gameTime.lastFrameDuration());
		averageMissilePos += missile.eCurPos;
	}
	
	averageMissilePos /= float(m_missiles.size());
	ARX_SOUND_RefreshPosition(snd_loop, averageMissilePos);
	
	arx_assert(m_lights.size() == m_missiles.size());
	
	for(size_t i = 0; i < m_lights.size(); i++) {
		EERIE_LIGHT * light = lightHandleGet(m_lights[i]);
		if(light) {
			light->intensity = 0.7f + 2.3f * Random::getf(0.5f, 1.0f);
			light->pos = m_missiles[i]->eCurPos;
			light->creationTime = g_gameTime.now();
		}
	}
	
	{
		long nbmissiles = 0;
		for(const CMagicMissile & missile : util::dereference(m_missiles)) {
			if(missile.bMove) {
				nbmissiles++;
			}
		}
		if(nbmissiles == 0) {
			requestEnd();
		}
	}
	
	for(CMagicMissile & missile : util::dereference(m_missiles)) {
		missile.Render();
	}
	
}


IgnitSpell::IgnitSpell()
	: m_srcPos(0.f)
{ }

void IgnitSpell::Launch() {
	
	m_duration = 500ms;
	m_hasDuration = true;
	
	m_srcPos = m_hand_group ? m_hand_pos : (m_caster_pos - Vec3f(0.f, 50.f, 0.f));
	
	if(EERIE_LIGHT * light = dynLightCreate()) {
		light->intensity = 1.8f;
		light->fallend   = 450.f;
		light->fallstart = 380.f;
		light->rgb       = Color3f(1.f, 0.75f, 0.5f);
		light->pos       = m_srcPos;
		light->duration  = 300ms;
	}
	
	float fPerimeter = 400.f + m_level * 30.f;
	
	m_lights.clear();
	
	igniteEntities(Sphere(m_srcPos, fPerimeter), true);
	
	for(size_t ii = 0; ii < g_staticLights.size(); ii++) {
		const EERIE_LIGHT * light = &g_staticLights[ii];
		
		if(!(light->extras & EXTRAS_EXTINGUISHABLE)) {
			continue;
		}
		
		if(m_caster == EntityHandle_Player && (light->extras & EXTRAS_NO_IGNIT)) {
			continue;
		}
		
		if(!(light->extras & EXTRAS_SEMIDYNAMIC)
		  && !(light->extras & EXTRAS_SPAWNFIRE)
		  && !(light->extras & EXTRAS_SPAWNSMOKE)) {
			continue;
		}
		
		if(light->m_ignitionStatus) {
			continue;
		}
		
		if(!fartherThan(m_srcPos, light->pos, fPerimeter)) {
			
			T_LINKLIGHTTOFX entry;
			
			entry.m_targetLight = ii;
			
			EERIE_LIGHT * effectLight = dynLightCreate(entry.m_effectLight);
			if(effectLight) {
				effectLight->intensity = Random::getf(0.7f, 2.7f);
				effectLight->fallend = 400.f;
				effectLight->fallstart = 300.f;
				effectLight->rgb = Color3f(1.f, 1.f, 1.f);
				effectLight->pos = light->pos;
			}
			
			m_lights.push_back(entry);
		}
	}
	
	for(Spell & spell : spells.ofType(SPELL_FIREBALL)) {
		float radius = std::max(m_level * 2.f, 12.f); // TODO is this supposed to use spell.m_level?
		if(closerThan(m_srcPos, static_cast<FireballSpell &>(spell).getPosition(), fPerimeter + radius)) {
			spell.m_level += 1;
		}
	}
	
}

void IgnitSpell::End() {
	
	for(T_LINKLIGHTTOFX & entry : m_lights) {
		EERIE_LIGHT * light = &g_staticLights[entry.m_targetLight];
		light->m_ignitionStatus = true;
		ARX_SOUND_PlaySFX(g_snd.SPELL_IGNITE, &light->pos);
		lightHandleDestroy(entry.m_effectLight);
	}
	
	m_lights.clear();
	
}

void IgnitSpell::Update() {
	
	float a = m_elapsed / m_duration;
	
	if(a >= 1.f) {
		a = 1.f;
	}
	
	for(const T_LINKLIGHTTOFX & entry : m_lights) {
		EERIE_LIGHT * targetLight = &g_staticLights[entry.m_targetLight];
		EERIE_LIGHT * light = lightHandleGet(entry.m_effectLight);
		if(light) {
			light->intensity = Random::getf(0.7f, 2.7f);
			light->pos = glm::mix(m_srcPos, targetLight->pos, a);
		}
	}
	
}

static Vec3f beaconFlamePosition(const Entity & object) {
	if(object.obj && object.obj->fastaccess.fire) {
		return object.obj->vertexWorldPositions[object.obj->fastaccess.fire].v;
	}
	// A flame above the object, also for meshes without a native torch attachment.
	return object.pos - Vec3f(0.f, 25.f, 0.f);
}

bool BeaconSpell::CanLaunch() {
	m_object = EntityHandle();
	float nearest = beacon::TargetRadius;
	const Vec3f origin = m_caster_pos - Vec3f(0.f, 50.f, 0.f);
	for(const Entity & object : entities.inScene(IO_ITEM | IO_FIX)) {
		if(!object.obj || (object.ioflags & (IO_NPC | IO_UNDERWATER | IO_FIERY))
		   || object.index() == m_caster || object.ignition > 0.f) continue;
		Vec3f point = beaconFlamePosition(object);
		float distance = fdist(origin, point);
		if(distance >= nearest) continue;
		RaycastResult ray = raycastScene(origin, point);
		if(ray.hit && fartherThan(ray.pos, point, 20.f)) continue;
		nearest = distance;
		m_object = object.index();
		m_position = point;
	}
	if(!m_object && m_caster == EntityHandle_Player) {
		notification_add(std::string(getLocalised("system_spell_beacon_no_object")));
	}
	return bool(m_object);
}

void BeaconSpell::Launch() {
	spells.endByCaster(m_caster, SPELL_BEACON);
	m_target = m_object;
	m_targets.push_back(m_object);
	m_hasDuration = false;
	m_duration = 0;
	m_fManaCostPerSecond = beacon::ManaPerSecond;
	m_power = m_caster == EntityHandle_Player
	        ? beacon::power(player.m_skillFull.casting, player.m_attributeFull.mind) : m_level;
	m_nextCook = g_gameTime.now();
	if(!(m_flags & SPELLCAST_FLAG_NOSOUND)) ARX_SOUND_PlaySFX(g_snd.SPELL_IGNITE, &m_position);
	m_snd_loop = ARX_SOUND_PlaySFX_loop(g_snd.SPELL_FIRE_PROTECTION_LOOP, &m_position, 0.4f);
}

void BeaconSpell::Update() {
	Entity * object = entities.get(m_object);
	if(!object || !object->obj || object->show != SHOW_FLAG_IN_SCENE
	   || (object->ioflags & (IO_NPC | IO_UNDERWATER))) {
		spells.endSpell(this);
		return;
	}
	m_position = beaconFlamePosition(*object);
	if(EERIE_LIGHT * light = dynLightCreate(m_light)) {
		light->pos = m_position;
		light->rgb = Color3f(1.f, 0.85f, 0.6f);
		light->intensity = beacon::intensity(m_power);
		light->fallstart = beacon::fallStart(m_power);
		light->fallend = beacon::fallEnd(m_power);
		light->duration = 0;
		RecalcLight(light);
	}
	createFireParticles(m_position, 2, 1ms);
	ARX_SOUND_RefreshPosition(m_snd_loop, m_position);
	if(g_gameTime.now() < m_nextCook) return;
	m_nextCook = g_gameTime.now() + 500ms;
	// COOK starts each food's own campfire timer. Send once, otherwise repeated events reset it.
	// Entity slots may be reused when a cooked item replaces its raw source.
	m_cooking.erase(std::remove_if(m_cooking.begin(), m_cooking.end(), [](const auto & entry) {
		Entity * item = entities.get(entry.first);
		return !item || item->idString() != entry.second;
	}), m_cooking.end());
	std::vector<EntityHandle> nearby;
	for(const Entity & item : entities.inScene(IO_ITEM)) {
		if(closerThan(item.pos, m_position, beacon::CookingRadius)
		   && std::none_of(m_cooking.begin(), m_cooking.end(), [&item](const auto & entry) {
		       return entry.first == item.index();
		   })) {
			nearby.push_back(item.index());
		}
	}
	for(EntityHandle handle : nearby) {
		Entity * item = entities.get(handle);
		if(!item) continue;
		m_cooking.emplace_back(handle, item->idString());
		SendIOScriptEvent(entities.get(m_caster), item, ScriptEventName::parse("cook"));
	}
}

void BeaconSpell::End() {
	lightHandleDestroy(m_light);
	ARX_SOUND_Stop(m_snd_loop);
	m_snd_loop = audio::SourcedSample();
	m_targets.clear();
}

void DouseSpell::Launch() {
	
	m_duration = 500ms;
	m_hasDuration = true;
	
	Vec3f target = m_hand_group ? m_hand_pos : (m_caster_pos - Vec3f(0.f, 50.f, 0.f));
	
	float fPerimeter = 400.f + m_level * 30.f;
	
	igniteEntities(Sphere(target, fPerimeter), false);
	for(Spell & spell : spells.ofType(SPELL_BEACON)) {
		if(closerThan(target, spell.getPosition(), fPerimeter)) spells.endSpell(&spell);
	}
	
	for(size_t ii = 0; ii < g_staticLights.size(); ii++) {
		const EERIE_LIGHT * light = &g_staticLights[ii];
		
		if(!light || !(light->extras & EXTRAS_EXTINGUISHABLE)) {
			continue;
		}
		
		if(!(light->extras & EXTRAS_SEMIDYNAMIC)
		  && !(light->extras & EXTRAS_SPAWNFIRE)
		  && !(light->extras & EXTRAS_SPAWNSMOKE)) {
			continue;
		}
		
		if(!light->m_ignitionStatus) {
			continue;
		}
		
		if(!fartherThan(target, light->pos, fPerimeter)) {
			m_lights.push_back(ii);
		}
	}
	
	if(player.torch && closerThan(target, player.pos, fPerimeter)) {
		ARX_PLAYER_ClickedOnTorch(player.torch);
	}
	
	for(Spell & spell : spells) {
		
		switch(spell.m_type) {
			
			case SPELL_FIREBALL: {
				Vec3f pos = spell.getPosition();
				float radius = std::max(m_level * 2.f, 12.f);
				if(closerThan(target, pos, fPerimeter + radius)) {
					spell.m_level -= m_level;
					if(spell.m_level < 1) {
						spells.endSpell(&spell);
					}
				}
				break;
			}
			
			case SPELL_FIRE_FIELD: {
				Vec3f pos = spell.getPosition();
				if(closerThan(target, pos, fPerimeter + 200)) {
					spell.m_level -= m_level;
					if(spell.m_level < 1) {
						spells.endSpell(&spell);
					}
				}
				break;
			}
			
			default: break;
		}
		
	}
	
}

void DouseSpell::End() {
	
	for(size_t index : m_lights) {
		EERIE_LIGHT * light = &g_staticLights[index];
		light->m_ignitionStatus = false;
		ARX_SOUND_PlaySFX(g_snd.SPELL_DOUSE, &light->pos);
	}
	
}

void DouseSpell::Update() {
	
}

void ActivatePortalSpell::Launch() {
	
	ARX_SOUND_PlayInterface(g_snd.SPELL_ACTIVATE_PORTAL);
	
	m_duration = 20ms;
	m_hasDuration = true;
}
