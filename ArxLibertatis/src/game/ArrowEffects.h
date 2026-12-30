// Copyright 2026 Arx Libertatis 3DS port authors. GPL-3.0-or-later.
#ifndef ARX_GAME_ARROWEFFECTS_H
#define ARX_GAME_ARROWEFFECTS_H

#include <string>
#include "game/ArrowTreatmentRules.h"
#include "graphics/Color.h"
#include "math/Rectangle.h"
#include "script/Script.h"

class Entity;
struct EERIEPOLY;

// Coating state and inventory helpers are shared by quivers and poisonable blades.
bool isCoatableBlade(const Entity & item);
short stackedBladePoison(const Entity & weapon, short strength, short added);
short bladeContactPoison(const Entity & weapon, const Entity & target);
void applyBladeCoatingHit(Entity & weapon, Entity & target, float dealt, short contactPoison = 0);
bool igniteBladeImpact(Entity & weapon, const Vec3f & position, Entity * target, const EERIEPOLY * background);
ArrowTreatment arrowPreparation(const Entity & source, const Entity & target);
ScriptResult prepareArrows(Entity & source, Entity & target, bool peekOnly);
ArrowCoating arrowCoating(const Entity & quiver);
int coatedArrowCount(const Entity & quiver);
ArrowCoating consumeArrowCoating(Entity & quiver);
void clearArrowCoating(Entity & quiver);
bool mergeArrowCoatings(Entity & target, Entity & source, int transferred);
Color arrowItemColor(const Entity & item);
void drawArrowCoatingBadge(const Entity & item, const Rectf & rect, float scale);
void drawArrowCombineHint(const Entity & source, const Entity & target, const Rectf & rect, float scale);
std::string describeArrowCoating(const Entity & quiver);

void startCorpseBurn(Entity & target);
void burnBladeFuel(Entity & weapon, float delta);
bool playerHasBurningBlade();
void updateBurningBlade();
void applyArrowEffect(Entity & target, const ArrowCoating & coating);
void igniteArrowImpact(const Vec3f & position, Entity * target = nullptr, const EERIEPOLY * background = nullptr);
void updateArrowEffects(Entity & entity);
void updateArrowEffectsFrame();
void resetArrowEffects();
void drawArrowTip(const Vec3f & position, const ArrowCoating & coating);
void drawFlyingArrowTip(const Vec3f & position, const ArrowCoating & coating);
void drawReadiedArrowTip(const Vec3f & position, const ArrowCoating & coating);
bool playerHasBurningArrow();
float remainingArrowDamage(const Entity & npc, ArrowTreatment type);
float arrowHealingFlash();

#endif
