// Copyright 2026 Arx Libertatis 3DS port authors. GPL-3.0-or-later.
#include "game/ArrowEffects.h"

#include <array>
#include <sstream>
#include <iomanip>
#include "animation/Animation.h"
#include "core/Core.h"
#include "core/PortGameplay.h"
#include "core/GameTime.h"
#include "core/Localisation.h"
#include "game/Damage.h"
#include "game/EntityManager.h"
#include "game/Equipment.h"
#include "game/Inventory.h"
#include "game/Item.h"
#include "game/LootCooking.h"
#include "game/NPC.h"
#include "game/Player.h"
#include "graphics/Draw.h"
#include "graphics/Renderer.h"
#include "graphics/data/TextureContainer.h"
#include "graphics/particle/ParticleEffects.h"
#include "graphics/particle/ParticleTextures.h"
#include "gui/Notification.h"
#include "gui/Speech.h"
#include "math/Random.h"
#include "gui/Interface.h"
#include "gui/hud/HudCommon.h"
#include "scene/GameSound.h"
#include "scene/Interactive.h"
#include "scene/Light.h"
#include "scene/LinkedObject.h"
#include "scene/Tiles.h"
#include "script/ScriptEvent.h"

namespace {
constexpr std::string_view CoatingType = "\xA7" "arx3ds_arrow_type";
constexpr std::string_view CoatingCount = "\xA7" "arx3ds_arrow_count";
constexpr std::string_view CoatingTime = "@arx3ds_arrow_time";
constexpr std::string_view CoatingRate = "@arx3ds_arrow_rate";
struct EffectKeys { std::string_view time, pending, rate; };
constexpr EffectKeys Burn{"@arx3ds_burn_time", "@arx3ds_burn_tick", "@arx3ds_burn_rate"};
constexpr EffectKeys Drain{"@arx3ds_drain_time", "@arx3ds_drain_tick", "@arx3ds_drain_rate"};
constexpr std::string_view BladeFuelTime = "@arx3ds_blade_fuel";
constexpr float BladeSecondsPerCharge = 10.f;
constexpr std::string_view CorpseFireTime = "@arx3ds_corpse_fire";
constexpr float CorpseBurnSeconds = 10.f;
constexpr std::string_view WoodTime = "@arx3ds_wood_time";
constexpr std::string_view VisualTime = "@arx3ds_arrow_visual";
constexpr size_t MaxSceneryFires = 8;
std::array<LightHandle, MaxSceneryFires> sceneryLights;
std::array<audio::SourcedSample, MaxSceneryFires> scenerySounds;
LightHandle drawnArrowLight;
LightHandle bladeLight;
audio::SourcedSample bladeSound;
float bladeVisualTime = 0.f;
GameInstant healingFlashEnd = 0;
size_t effectLightCount = 0;

const EffectKeys & effectKeys(ArrowTreatment type) { return type == ArrowTreatment::Fire ? Burn : Drain; }
float var(const Entity & entity, std::string_view key) { return GETVarValueFloat(entity.m_variables, key); }
void set(Entity & entity, std::string_view key, float value) { SETVarValueFloat(entity.m_variables, key, value); }
std::string sceneryKey(size_t slot, std::string_view suffix) {
	return "&arx3ds_wood" + std::to_string(slot) + std::string(suffix);
}
void stopEffectFire(Entity & entity) {
	lightHandleDestroy(entity.arrowEffectLight);
	ARX_SOUND_Stop(entity.arrowEffectSound);
	entity.arrowEffectSound = {};
}
void fireLight(LightHandle & handle, const Vec3f & pos, bool small) {
	if(EERIE_LIGHT * light = dynLightCreate(handle)) {
		light->pos = pos;
		light->intensity = small ? .65f : 1.f;
		light->fallstart = small ? 25.f : 60.f;
		light->fallend = small ? 150.f : 240.f;
		light->rgb = Color3f(1.f, .55f, .18f);
	}
}
void fireSound(audio::SourcedSample & sound, const Vec3f & pos) {
	if(sound == audio::SourcedSample()) {
		sound = ARX_SOUND_PlaySFX_loop(g_snd.FIREPLACE_LOOP, &pos);
		ARX_SOUND_RefreshVolume(sound, .35f);
	} else ARX_SOUND_RefreshPosition(sound, pos);
}
void redParticle(const Vec3f & pos, bool healing) {
	if(PARTICLE_DEF * particle = createParticle()) {
		particle->ov = pos;
		particle->move = Vec3f(0.f, -3.f, 0.f);
		particle->size = healing ? .6f : 1.f;
		particle->sizeDelta = -1.f;
		particle->duration = healing ? 120ms : 200ms;
		particle->tc = g_particleTextures.healing;
		particle->rgb = Color3f(.65f, .03f, .12f);
		particle->m_flags = FADE_IN_AND_OUT;
	}
}
void bladeFlameParticle(const Vec3f & position) {
	if(PARTICLE_DEF * particle = createParticle()) {
		particle->ov = position;
		particle->move = Vec3f(0.f, -1.5f, 0.f);
		particle->size = 1.2f;
		particle->sizeDelta = -1.2f;
		particle->duration = 180ms;
		particle->tc = g_particleTextures.fire2;
		particle->rgb = Color3f(1.f, .5f, .1f);
		particle->m_flags = FADE_IN_AND_OUT;
	}
}
bool canDrain(const Entity & target) {
	if(!(target.ioflags & IO_NPC) || target == *entities.player() || target._npcdata->lifePool.current <= 0.f
	   || (target.ioflags & IO_INVULNERABILITY)) return false;
	const std::string_view name = target.className();
	const std::string_view kind = GETVarValueText(target.m_variables, "\xA3" "type");
	return target.material != MATERIAL_METAL && target.material != MATERIAL_STONE
	       && name.find("undead") == std::string_view::npos && name.find("golem") == std::string_view::npos
	       && kind.find("undead") == std::string_view::npos && kind.find("golem") == std::string_view::npos;
}
void clearEffect(Entity & target, const EffectKeys & keys) {
	if(var(target, keys.time) != 0.f) set(target, keys.time, 0.f);
	if(var(target, keys.pending) != 0.f) set(target, keys.pending, 0.f);
}
void burnShields(Entity & target) {
	if(!target.obj) return;
	std::vector<Entity *> shields;
	for(const EERIE_LINKED & link : target.obj->linked) {
		if(link.io && link.io->owner() == &target && (link.io->type_flags & OBJECT_TYPE_SHIELD)) shields.push_back(link.io);
	}
	for(Entity * shield : shields) {
		set(*shield, WoodTime, 20.f);
		dropLinkedEntity(target, *shield);
	}
}
}

bool isCoatableBlade(const Entity & item) {
	return (item.ioflags & IO_ITEM) && (item.type_flags & OBJECT_TYPE_WEAPON)
	       && (item.type_flags & (OBJECT_TYPE_DAGGER | OBJECT_TYPE_1H | OBJECT_TYPE_2H))
	       && item.groups.count("blade") && GETVarValueLong(item.m_variables, "\xA7" "poisonable") != 0;
}

ArrowTreatment arrowPreparation(const Entity & source, const Entity & target) {
	if(!portGameplay()) return ArrowTreatment::None;
	const bool arrows = target.className() == "arrows";
	if(!(target.ioflags & IO_ITEM) || !std::isfinite(target.durability)
	   || (arrows ? target.durability < 1.f : target.durability <= 0.f || !isCoatableBlade(target))) return ArrowTreatment::None;
	if(source.className() == "torch") return ArrowTreatment::Fire;
	if(source.className() == "bottle_blood") return ArrowTreatment::Blood;
	return ArrowTreatment::None;
}

int coatedArrowCount(const Entity & quiver) {
	const bool arrows = quiver.className() == "arrows";
	if(!arrows && !isCoatableBlade(quiver)) return 0;
	if(!std::isfinite(quiver.durability) || quiver.durability <= 0.f) return 0;
	const long capacity = arrows ? long(std::min(quiver.durability, 32767.f)) : 32767L;
	return int(std::clamp(GETVarValueLong(quiver.m_variables, CoatingCount), 0L, capacity));
}
ArrowCoating arrowCoating(const Entity & quiver) {
	if(!coatedArrowCount(quiver)) return {};
	const long type = GETVarValueLong(quiver.m_variables, CoatingType);
	if(type != long(ArrowTreatment::Fire) && type != long(ArrowTreatment::Blood)) return {};
	return {ArrowTreatment(type), std::clamp(var(quiver, CoatingTime), 0.f, 10.f), std::clamp(var(quiver, CoatingRate), 0.f, 4.f)};
}
void clearArrowCoating(Entity & quiver) {
	if(GETVarValueLong(quiver.m_variables, CoatingCount)) SETVarValueLong(quiver.m_variables, CoatingCount, 0);
}
ArrowCoating consumeArrowCoating(Entity & quiver) {
	ArrowCoating coating = arrowCoating(quiver);
	if(coating.type != ArrowTreatment::None) SETVarValueLong(quiver.m_variables, CoatingCount, coatedArrowCount(quiver) - 1);
	return coating;
}
bool mergeArrowCoatings(Entity & target, Entity & source, int transferred) {
	const ArrowCoating a = arrowCoating(target), b = arrowCoating(source);
	if(a.type != b.type || (a.type != ArrowTreatment::None && (a.seconds != b.seconds || a.damagePerSecond != b.damagePerSecond))) return false;
	if(a.type != ArrowTreatment::None) {
		const int moved = std::min(transferred, coatedArrowCount(source));
		SETVarValueLong(target.m_variables, CoatingCount, coatedArrowCount(target) + moved);
		SETVarValueLong(source.m_variables, CoatingCount, coatedArrowCount(source) - moved);
	}
	return true;
}

ScriptResult prepareArrows(Entity & source, Entity & target, bool peekOnly) {
	const ArrowTreatment type = arrowPreparation(source, target);
	if(type == ArrowTreatment::None) return REFUSE;
	if(peekOnly) return DESTRUCTIVE; // Discoverable even below the skill threshold. Never mutate during a preview.
	const float knowledge = player.m_skillFull.objectKnowledge;
	const bool blade = isCoatableBlade(target);
	if(type == ArrowTreatment::Blood && arrowRules::batch(type, knowledge) == 0) {
		ARX_SPEECH_AddSpeech(*entities.player(), "player_not_skilled_enough", ANIM_TALK_NEUTRAL, ARX_SPEECH_FLAG_NOTEXT);
		notification_add(blade ? "system_blade_blood_skill" : "system_arrow_blood_skill");
		return ACCEPT;
	}
	const ArrowCoating coating = arrowRules::coating(type, knowledge);
	const int added = arrowRules::batch(type, knowledge, source.durability);
	const ArrowCoating previous = arrowCoating(target);
	const bool same = previous.type == type && previous.damagePerSecond == coating.damagePerSecond
	                  && previous.seconds == coating.seconds;
	const int existing = same ? coatedArrowCount(target) : 0;
	// Matching blade doses accumulate independently of durability; quivers are bounded by their arrow count.
	const int capacity = blade ? 32767 : int(std::min(target.durability, 32767.f));
	const int count = std::min(existing + added, capacity);
	if(added == 0 || count <= existing) {
		notification_add(blade ? "system_blade_already_prepared" : "system_arrow_already_prepared");
		return ACCEPT;
	}
	// One roll, only after all checks pass, just like preserving a poison bottle.
	const bool preserve = Random::getf() < arrowRules::preservationChance(knowledge);
	if(!preserve && type == ArrowTreatment::Blood) {
		// Create the replacement before consuming anything; exactly one bottle, even from a stack.
		Entity * empty = AddItem("graph/obj3d/interactive/items/provisions/bottle_empty/bottle_empty");
		if(!empty) return ACCEPT;
		empty->scriptload = 1;
		SendInitScriptEvent(empty);
		if(source._itemdata->count > 1) --source._itemdata->count;
		else source.destroy();
		if(!giveToPlayer(empty)) PutInFrontOfPlayer(empty);
	} else if(!preserve && type == ArrowTreatment::Fire) {
		// Preparing arrows or a blade consumes one whole torch, lit or unlit; preservation keeps it intact.
		if(source._itemdata->count > 1) --source._itemdata->count;
		else source.destroy();
	}
	SETVarValueLong(target.m_variables, CoatingType, long(type));
	SETVarValueLong(target.m_variables, CoatingCount, count);
	set(target, CoatingTime, coating.seconds);
	set(target, CoatingRate, coating.damagePerSecond);
	if(blade && !same) set(target, BladeFuelTime, 0.f);
	target.poisonous = 0;
	target.poisonous_count = 0;
	ARX_SOUND_PlayInterface(g_snd.INVSTD);
	notification_add(blade ? (preserve ? "system_blade_preserved" : "system_blade_prepared")
	                       : (preserve ? "system_arrow_preserved" : "system_arrow_prepared"));
	return ACCEPT;
}

Color arrowItemColor(const Entity & item) {
	const ArrowTreatment type = arrowCoating(item).type;
	if(type == ArrowTreatment::Fire) return Color(255, 174, 70);
	if(type == ArrowTreatment::Blood) return Color(220, 70, 112);
	return item.poisonous && item.poisonous_count ? Color::green : Color::white;
}
void drawArrowCoatingBadge(const Entity & item, const Rectf & rect, float scale) {
	if(item.className() == "arrows" && getPlayerQuiverToShoot() == &item) {
		drawDualFrame(rect, Color(90, 190, 220), 2.f * scale);
	}
	const ArrowTreatment type = arrowCoating(item).type;
	const bool poison = item.className() == "arrows" && item.poisonous && item.poisonous_count;
	if(type == ArrowTreatment::None && !poison) return;
	const Vec2f origin = rect.topLeft() + Vec2f(2.f, 2.f) * scale;
	// Distinct silhouettes, drawn from small rectangles so no new texture asset is required.
	EERIEDrawBitmap(Rectf(origin, 10.f * scale, 12.f * scale), .00001f, nullptr, Color(26, 18, 15));
	const Color color = arrowItemColor(item);
	for(int row = 0; row < 8; ++row) {
		const int width = type == ArrowTreatment::Fire ? (row < 4 ? row + 1 : 8 - row)
		                                                   : (row < 5 ? 1 + row : 5 - (row - 5));
		EERIEDrawBitmap(Rectf(origin + Vec2f(5.f - float(width) * .5f, float(row + 1)) * scale,
		                     float(width) * scale, scale), .00001f, nullptr, color);
	}
	if(type == ArrowTreatment::Fire) EERIEDrawBitmap(Rectf(origin + Vec2f(4.f, 6.f) * scale, 2.f * scale, 3.f * scale), .00001f, nullptr, Color(255, 235, 130));
	const int poisonCharges = item.className() == "arrows" ? std::min(int(item.durability), int(item.poisonous_count < 0 ? item.durability : item.poisonous_count))
	                                                     : std::max(0, int(item.poisonous_count));
	ARX_INTERFACE_DrawNumber(rect.bottomRight() - Vec2f(0.f, 10.f * scale), type != ArrowTreatment::None ? coatedArrowCount(item)
	                        : poisonCharges, color, scale);
}
void drawArrowCombineHint(const Entity & source, const Entity & target, const Rectf & rect, float scale) {
	const ArrowTreatment type = arrowPreparation(source, target);
	if(type == ArrowTreatment::None) return;
	const bool skilled = arrowRules::batch(type, player.m_skillFull.objectKnowledge) > 0;
	const Color color = skilled ? (type == ArrowTreatment::Fire ? Color(255, 156, 45) : Color(215, 45, 100)) : Color(120, 102, 87);
	drawDualFrame(rect, color, scale);
	if(!skilled) {
		const Vec2f p = rect.topRight() + Vec2f(-9.f, 3.f) * scale;
		drawDualFrame(Rectf(p, 6.f * scale, 5.f * scale), color, scale);
		EERIEDrawBitmap(Rectf(p + Vec2f(-1.f, 4.f) * scale, 8.f * scale, 5.f * scale), .00001f, nullptr, color);
	}
}
std::string describeArrowCoating(const Entity & quiver) {
	const ArrowCoating coating = arrowCoating(quiver);
	std::ostringstream text;
	// The choice of the quiver is a control of the port, it is marked in both modes
	if(quiver.className() == "arrows" && getPlayerQuiverToShoot() == &quiver) {
		text << " [" << getLocalised("system_arrow_active") << ']';
	}
	if(coating.type == ArrowTreatment::None) return text.str();
	const bool blade = isCoatableBlade(quiver);
	text << " (" << getLocalised(blade ? (coating.type == ArrowTreatment::Fire ? "system_blade_fire" : "system_blade_blood")
	                                 : (coating.type == ArrowTreatment::Fire ? "system_arrow_fire" : "system_arrow_blood"))
	     << ": " << coatedArrowCount(quiver);
	if(!blade) text << '/' << int(quiver.durability);
	text << "; " << std::fixed << std::setprecision(1) << coating.damagePerSecond << ' '
	     << getLocalised("system_arrow_damage_second") << ", " << coating.seconds << ' ' << getLocalised("system_arrow_seconds") << ')';
	return text.str();
}

void startCorpseBurn(Entity & target) {
	if(!portGameplay()) return;
	if(!(target.ioflags & IO_NPC) || target == *entities.player() || target._npcdata->lifePool.current > 0.f
	   || (target.ioflags & IO_UNDERWATER) || target._npcdata->resist_fire >= 100.f) return;
	set(target, CorpseFireTime, std::max(var(target, CorpseFireTime), CorpseBurnSeconds));
	cookLootOfBurnedNpc(target);
}

void applyArrowEffect(Entity & target, const ArrowCoating & coating) {
	if(coating.type == ArrowTreatment::None || !(target.ioflags & IO_NPC) || target == *entities.player()
	   || (target.ioflags & IO_INVULNERABILITY)) return;
	if(target._npcdata->lifePool.current <= 0.f) {
		if(coating.type == ArrowTreatment::Fire) startCorpseBurn(target);
		return;
	}
	if(coating.type == ArrowTreatment::Blood && !canDrain(target)) return;
	if(coating.type == ArrowTreatment::Fire && ((target.ioflags & IO_UNDERWATER) || target._npcdata->resist_fire >= 100)) return;
	const EffectKeys & keys = effectKeys(coating.type);
	const bool active = var(target, keys.time) > 0.f;
	if(!active) set(target, keys.pending, 0.f);
	set(target, keys.time, std::max(var(target, keys.time), coating.seconds));
	set(target, keys.rate, std::max(active ? var(target, keys.rate) : 0.f, coating.damagePerSecond));
	if(coating.type == ArrowTreatment::Fire) burnShields(target);
}

short stackedBladePoison(const Entity & weapon, short strength, short added) {
	if(!portGameplay()) return added;
	if(added <= 0 || arrowCoating(weapon).type != ArrowTreatment::None || weapon.poisonous != strength) return added;
	if(weapon.poisonous_count == -1) return -1;
	return short(std::min(32767, std::max(0, int(weapon.poisonous_count)) + int(added)));
}

short bladeContactPoison(const Entity & weapon, const Entity & target) {
	if(!portGameplay()) return 0;
	if(!isCoatableBlade(weapon) || arrowCoating(weapon).type != ArrowTreatment::None
	   || (weapon.poisonous > 0 && weapon.poisonous_count != 0) || (weapon.ioflags & IO_FIERY)
	   || !(target.ioflags & IO_NPC) || target == *entities.player() || target._npcdata->lifePool.current <= 0.f
	   || target.poisonous <= 0 || target.poisonous_count == 0) return 0;
	if(weapon._itemdata->equipitem) {
		for(int i = IO_EQUIPITEM_ELEMENT_SPECIAL_1; i <= IO_EQUIPITEM_ELEMENT_SPECIAL_4; ++i) {
			const auto & element = weapon._itemdata->equipitem->elements[i];
			if(element.special && element.value > 0.f) return 0;
		}
	}
	return target.poisonous;
}

void applyBladeCoatingHit(Entity & weapon, Entity & target, float dealt, short contactPoison) {
	if(dealt <= 0.f || !isCoatableBlade(weapon) || !(target.ioflags & IO_NPC) || target == *entities.player()) return;
	const ArrowCoating coating = consumeArrowCoating(weapon);
	applyArrowEffect(target, coating);
	// Eligibility was captured before damage, so a spent last charge cannot refill itself on the same hit.
	if(contactPoison > 0 && coating.type == ArrowTreatment::None
	   && !(weapon.poisonous > 0 && weapon.poisonous_count != 0) && !(weapon.ioflags & IO_FIERY)) {
		weapon.poisonous = contactPoison;
		weapon.poisonous_count = 1;
	}
}

float remainingArrowDamage(const Entity & npc, ArrowTreatment type) {
	if(!(npc.ioflags & IO_NPC) || (npc.ioflags & IO_INVULNERABILITY) || npc._npcdata->lifePool.current <= 0.f) return 0.f;
	if(type == ArrowTreatment::Blood && !canDrain(npc)) return 0.f;
	if(type == ArrowTreatment::Fire && (npc.ioflags & IO_UNDERWATER)) return 0.f;
	const EffectKeys & keys = effectKeys(type);
	const float resistance = type == ArrowTreatment::Fire ? arrowRules::fireMultiplier(npc._npcdata->resist_fire) : 1.f;
	return std::max(0.f, var(npc, keys.time) + var(npc, keys.pending)) * var(npc, keys.rate) * resistance * difficultyFactors().damageByPlayer;
}

void updateArrowEffects(Entity & entity) {
	const float delta = g_gameTime.lastFrameDuration() / 1s;
	if(delta <= 0.f) return;
	const EntityHandle handle = entity.index();
	if((entity.ioflags & IO_NPC) && entity != *entities.player()) {
		for(ArrowTreatment type : {ArrowTreatment::Fire, ArrowTreatment::Blood}) {
			const EffectKeys & keys = effectKeys(type);
			float remaining = var(entity, keys.time), pending = var(entity, keys.pending);
			if(remaining <= 0.f && pending <= 0.f) continue;
			if(entity._npcdata->lifePool.current <= 0.f || (entity.ioflags & IO_INVULNERABILITY)
			   || (type == ArrowTreatment::Blood && !canDrain(entity))
			   || (type == ArrowTreatment::Fire && (entity.ioflags & IO_UNDERWATER))) {
				if(type == ArrowTreatment::Fire && entity._npcdata->lifePool.current <= 0.f) startCorpseBurn(entity);
				clearEffect(entity, keys);
				continue;
			}
			const float tick = arrowRules::advance(remaining, pending, delta);
			set(entity, keys.time, remaining);
			set(entity, keys.pending, pending);
			if(tick > 0.f) {
				const float resistance = type == ArrowTreatment::Fire ? arrowRules::fireMultiplier(entity._npcdata->resist_fire) : 1.f;
				const float dealt = damageNpc(entity, tick * var(entity, keys.rate) * resistance, entities.player(), nullptr,
				                              DAMAGE_TYPE_FAKESPELL | (type == ArrowTreatment::Fire ? DAMAGE_TYPE_FIRE : DAMAGE_TYPE_DRAIN_LIFE), nullptr);
				if(type == ArrowTreatment::Blood && dealt > 0.f && player.lifePool.current > 0.f) {
					healCharacter(*entities.player(), dealt);
					if(g_gameTime.now() >= healingFlashEnd) {
						healingFlashEnd = g_gameTime.now() + 150ms;
						redParticle(player.pos + Vec3f(0.f, 60.f, 0.f), true);
					}
				}
				if(entities.get(handle) != &entity) return;
				if(entity._npcdata->lifePool.current <= 0.f) {
					if(type == ArrowTreatment::Fire) startCorpseBurn(entity);
					clearEffect(entity, Burn);
					clearEffect(entity, Drain);
					break;
				}
			}
		}
	}
	float wood = var(entity, WoodTime);
	if(wood > 0.f) {
		wood = (entity.ioflags & IO_UNDERWATER) ? 0.f : std::max(0.f, wood - delta);
		set(entity, WoodTime, wood);
	}
	float corpseFire = var(entity, CorpseFireTime);
	if(corpseFire > 0.f) {
		corpseFire = (entity.ioflags & IO_UNDERWATER) ? 0.f : std::max(0.f, corpseFire - delta);
		set(entity, CorpseFireTime, corpseFire);
	}
	const bool burning = var(entity, Burn.time) > 0.f || wood > 0.f || corpseFire > 0.f;
	const bool draining = var(entity, Drain.time) > 0.f;
	const bool inScene = entity.show == SHOW_FLAG_IN_SCENE || entity.show == SHOW_FLAG_LINKED;
	if((!burning && !draining) || !inScene || fartherThan(player.pos, entity.pos, 1400.f)) {
		stopEffectFire(entity);
		return;
	}
	float visual = var(entity, VisualTime) - delta;
	if(visual <= 0.f) {
		visual = .1f;
		if(burning && entity.obj && !entity.obj->facelist.empty()) createObjFireParticles(entity.obj, 3, 2, 30ms);
		if(draining) redParticle(entity.pos + Vec3f(0.f, entity.physics.cyl.height * .5f, 0.f), false);
	}
	set(entity, VisualTime, visual);
	if(burning) {
		const Vec3f pos = entity.pos + Vec3f(0.f, (entity.ioflags & IO_NPC) ? entity.physics.cyl.height * .5f : -15.f, 0.f);
		if(effectLightCount++ < 6) {
			fireLight(entity.arrowEffectLight, pos, false);
			fireSound(entity.arrowEffectSound, pos);
		} else stopEffectFire(entity);
	} else stopEffectFire(entity);
}

void igniteArrowImpact(const Vec3f & position, Entity * target, const EERIEPOLY * background) {
	if(!portGameplay()) return;
	if(EEIsUnderWater(position)) return;
	igniteLights(Sphere(position, 60.f), true, false);
	igniteEntities(Sphere(position, 60.f), true);
	if(target && !(target->ioflags & IO_NPC) && !(target->ioflags & IO_UNDERWATER)) {
		if(target->material == MATERIAL_WOOD || (target->type_flags & OBJECT_TYPE_SHIELD)) set(*target, WoodTime, 20.f);
	}
	if(!background || !background->tex || GetMaterialString(background->tex->m_texName) != "wood") return;
	size_t chosen = MaxSceneryFires;
	float shortest = 21.f;
	for(size_t i = 0; i < MaxSceneryFires; ++i) {
		const float time = GETVarValueFloat(svar, sceneryKey(i, "t"));
		const Vec3f pos(GETVarValueFloat(svar, sceneryKey(i, "x")), GETVarValueFloat(svar, sceneryKey(i, "y")), GETVarValueFloat(svar, sceneryKey(i, "z")));
		if(time > 0.f && GETVarValueFloat(svar, sceneryKey(i, "a")) == float(s32(g_currentArea)) && closerThan(pos, position, 70.f)) { chosen = i; break; }
		if(time < shortest) { shortest = time; chosen = i; }
	}
	if(chosen == MaxSceneryFires) return;
	SETVarValueFloat(svar, sceneryKey(chosen, "x"), position.x);
	SETVarValueFloat(svar, sceneryKey(chosen, "y"), position.y);
	SETVarValueFloat(svar, sceneryKey(chosen, "z"), position.z);
	SETVarValueFloat(svar, sceneryKey(chosen, "a"), float(s32(g_currentArea)));
	SETVarValueFloat(svar, sceneryKey(chosen, "t"), 20.f);
}

bool igniteBladeImpact(Entity & weapon, const Vec3f & position, Entity * target, const EERIEPOLY * background) {
	if(!portGameplay()) return false;
	if(!isCoatableBlade(weapon) || arrowCoating(weapon).type != ArrowTreatment::Fire
	   || EEIsUnderWater(position) || (target && (target->ioflags & IO_UNDERWATER))) return false;
	consumeArrowCoating(weapon);
	if(target && (target->ioflags & IO_NPC) && target->_npcdata->lifePool.current <= 0.f) startCorpseBurn(*target);
	igniteArrowImpact(position, target, background);
	return true;
}

void burnBladeFuel(Entity & weapon, float delta) {
	if(!std::isfinite(delta) || delta <= 0.f || !isCoatableBlade(weapon)
	   || arrowCoating(weapon).type != ArrowTreatment::Fire) return;
	const int charges = coatedArrowCount(weapon);
	const float saved = var(weapon, BladeFuelTime);
	const float elapsed = (std::isfinite(saved) ? std::clamp(saved, 0.f, BladeSecondsPerCharge) : 0.f) + delta;
	const int used = int(std::min(float(charges), std::floor(elapsed / BladeSecondsPerCharge)));
	SETVarValueLong(weapon.m_variables, CoatingCount, charges - used);
	set(weapon, BladeFuelTime, charges > used ? elapsed - float(used) * BladeSecondsPerCharge : 0.f);
}

bool playerHasBurningBlade() {
	// Also true for the original fiery weapons: without the additions they must not change stealth or give light
	if(!portGameplay()) return false;
	if(!entities.player() || player.lifePool.current <= 0.f || !(player.Interface & INTER_COMBATMODE)) return false;
	const Entity * weapon = entities.get(player.equiped[EQUIP_SLOT_WEAPON]);
	if(!weapon || !(weapon->ioflags & IO_ITEM) || (weapon->ioflags & IO_UNDERWATER)
	   || !(weapon->type_flags & (OBJECT_TYPE_DAGGER | OBJECT_TYPE_1H | OBJECT_TYPE_2H))
	   || EEIsUnderWater(player.pos + Vec3f(0.f, 70.f, 0.f))) return false;
	return (weapon->ioflags & IO_FIERY) || arrowCoating(*weapon).type == ArrowTreatment::Fire;
}

void updateBurningBlade() {
	if(playerHasBurningBlade()) {
		Entity & weapon = *entities.get(player.equiped[EQUIP_SLOT_WEAPON]);
		burnBladeFuel(weapon, g_gameTime.lastFrameDuration() / 1s);
	}
	if(!playerHasBurningBlade()) {
		lightHandleDestroy(bladeLight);
		ARX_SOUND_Stop(bladeSound);
		bladeSound = {};
		bladeVisualTime = 0.f;
		return;
	}
	const Entity & weapon = *entities.get(player.equiped[EQUIP_SLOT_WEAPON]);
	Vec3f position = player.pos + Vec3f(0.f, 70.f, 0.f) + angleToVector(player.angle) * 40.f;
	if(weapon.obj && !weapon.obj->actionlist.empty()) {
		const Vec3f tip = weapon.obj->vertexWorldPositions[weapon.obj->actionlist.back().idx].v;
		if(closerThan(tip, player.pos, 250.f)) position = tip;
	}
	if(EERIE_LIGHT * light = dynLightCreate(bladeLight)) {
		const float flicker = Random::getf();
		light->pos = position;
		light->intensity = 1.6f;
		light->fallstart = 280.f + flicker * 20.f;
		light->fallend = light->fallstart + 280.f;
		light->rgb = Color3f(1.f, .8f, .6f) - Color3f(.1f, .1f, .1f) * flicker;
	}
	fireSound(bladeSound, position);
	const float delta = g_gameTime.lastFrameDuration() / 1s;
	bladeVisualTime -= delta;
	if(delta > 0.f && bladeVisualTime <= 0.f) {
		bladeVisualTime = .15f;
		bladeFlameParticle(position);
	}
}

bool playerHasBurningArrow() {
	if(!isPlayerBowDrawn() || !entities.player() || player.lifePool.current <= 0.f) return false;
	const Entity & hero = *entities.player();
	const ANIM_HANDLE * animation = hero.animlayer[1].cur_anim;
	if(animation != hero.anims[ANIM_MISSILE_STRIKE_PART_2] && animation != hero.anims[ANIM_MISSILE_STRIKE_CYCLE]) return false;
	if(EEIsUnderWater(player.pos + Vec3f(0.f, 70.f, 0.f))) return false;
	const Entity * quiver = getPlayerQuiverToShoot();
	return quiver && arrowCoating(*quiver).type == ArrowTreatment::Fire;
}
void drawArrowTip(const Vec3f & position, const ArrowCoating & coating) {
	if(coating.type == ArrowTreatment::None || g_gameTime.lastFrameDuration() <= 0) return;
	if(coating.type == ArrowTreatment::Blood) {
		if(Random::getf() < (g_gameTime.lastFrameDuration() / 1s) * 5.f) redParticle(position, false);
		return;
	}
	if(EEIsUnderWater(position)) return;
	// Flame is proportional to the arrow, not the torch/body fire particle size.
	if(Random::getf() < (g_gameTime.lastFrameDuration() / 1s) * 28.f) {
		if(PARTICLE_DEF * particle = createParticle()) {
			particle->ov = position;
			particle->move = Vec3f(0.f, -2.f, 0.f);
			particle->size = 1.8f;
			particle->sizeDelta = -2.f;
			particle->duration = 250ms;
			particle->tc = g_particleTextures.fire2;
			particle->rgb = Color3f(1.f, .5f, .1f);
			particle->m_flags = FADE_IN_AND_OUT;
		}
	}
}
void drawFlyingArrowTip(const Vec3f & position, const ArrowCoating & coating) {
	drawArrowTip(position, coating);
	if(coating.type != ArrowTreatment::Fire || EEIsUnderWater(position)
	   || g_gameTime.lastFrameDuration() <= 0 || effectLightCount++ >= 6) return;
	LightHandle handle;
	fireLight(handle, position, true);
	if(EERIE_LIGHT * light = lightHandleGet(handle)) light->duration = 80ms;
}
void drawReadiedArrowTip(const Vec3f & position, const ArrowCoating & coating) {
	if(coating.type == ArrowTreatment::Fire && !EEIsUnderWater(position)) fireLight(drawnArrowLight, position, true);
	else lightHandleDestroy(drawnArrowLight);
	drawArrowTip(position, coating);
}
void updateArrowEffectsFrame() {
	updateBurningBlade();
	effectLightCount = 0;
	if(playerHasBurningArrow()) {
		// The tip's exact visual position is supplied by Core after the bow pose is evaluated.
		fireLight(drawnArrowLight, player.pos + Vec3f(0.f, 70.f, 0.f) + angleToVector(player.angle) * 40.f, true);
	} else lightHandleDestroy(drawnArrowLight);
	if(!entities.player()) return;
	const float delta = g_gameTime.lastFrameDuration() / 1s;
	for(size_t i = 0; i < MaxSceneryFires; ++i) {
		float time = GETVarValueFloat(svar, sceneryKey(i, "t"));
		const bool current = GETVarValueFloat(svar, sceneryKey(i, "a")) == float(s32(g_currentArea));
		if(time <= 0.f || !current) {
			lightHandleDestroy(sceneryLights[i]);
			ARX_SOUND_Stop(scenerySounds[i]);
			scenerySounds[i] = {};
			continue;
		}
		const Vec3f pos(GETVarValueFloat(svar, sceneryKey(i, "x")), GETVarValueFloat(svar, sceneryKey(i, "y")), GETVarValueFloat(svar, sceneryKey(i, "z")));
		time = EEIsUnderWater(pos) ? 0.f : std::max(0.f, time - delta);
		SETVarValueFloat(svar, sceneryKey(i, "t"), time);
		if(time > 0.f && closerThan(player.pos, pos, 1400.f)) {
			if(effectLightCount++ < 6) {
				fireLight(sceneryLights[i], pos, false);
				fireSound(scenerySounds[i], pos);
			} else {
				lightHandleDestroy(sceneryLights[i]);
				ARX_SOUND_Stop(scenerySounds[i]);
				scenerySounds[i] = {};
			}
			if(delta > 0.f && Random::getf() < delta * 10.f) createFireParticles(pos, 4, 20ms);
		} else {
			lightHandleDestroy(sceneryLights[i]);
			ARX_SOUND_Stop(scenerySounds[i]);
			scenerySounds[i] = {};
		}
	}
}
void resetArrowEffects() {
	lightHandleDestroy(drawnArrowLight);
	lightHandleDestroy(bladeLight);
	ARX_SOUND_Stop(bladeSound);
	bladeSound = {};
	bladeVisualTime = 0.f;
	for(size_t i = 0; i < MaxSceneryFires; ++i) {
		lightHandleDestroy(sceneryLights[i]);
		ARX_SOUND_Stop(scenerySounds[i]);
		scenerySounds[i] = {};
	}
	healingFlashEnd = 0;
}
float arrowHealingFlash() { return g_gameTime.now() < healingFlashEnd ? .5f : 0.f; }
