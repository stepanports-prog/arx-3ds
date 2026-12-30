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

#ifndef ARX_PHYSICS_PROJECTILE_H
#define ARX_PHYSICS_PROJECTILE_H

#include "core/TimeTypes.h"
#include "game/GameTypes.h"
#include "game/ArrowTreatmentRules.h"
#include "graphics/BaseGraphicsTypes.h"
#include "graphics/GraphicsTypes.h"

//! Base damage of the fiery arrow explosion, before area scaling and protection.
constexpr float FieryArrowBaseDamage = 8.f;

glm::quat getProjectileQuatFromVector(Vec3f vector);

void ARX_THROWN_OBJECT_Throw(EntityHandle source, const Vec3f & position, const Vec3f & vect, float gravity,
                             EERIE_3DOBJ * obj, VertexId attach, const glm::quat & rotation,
                             float damages, float poisonous, ArrowCoating coating = {});

void ARX_THROWN_OBJECT_KillAll();
void ARX_THROWN_OBJECT_Manage(ShortGameDuration timeDelta);
void ARX_THROWN_OBJECT_Render(bool equipmentArrows = false);

//! A missed arrow of the player stuck in the world is at this window point (as drawn last), within reach
bool ARX_THROWN_OBJECT_IsArrowAt(const Vec2s & pos);
//! Takes the stuck arrow at this window point into the player's bag; false if there is none or no room
bool ARX_THROWN_OBJECT_TakeArrowAt(const Vec2s & pos);

#endif // ARX_PHYSICS_PROJECTILE_H
