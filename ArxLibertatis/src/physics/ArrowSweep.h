/* Copyright 2026 the Arx Libertatis 3DS port authors. GPL-3.0-or-later. */
#ifndef ARX_PHYSICS_ARROWSWEEP_H
#define ARX_PHYSICS_ARROWSWEEP_H

#include <algorithm>
#include <cmath>
#include <stddef.h>

#include "math/Vector.h"

inline size_t arrowSweepSteps(const Vec3f & travel, float radius) {
	return std::max(size_t(1), size_t(std::ceil(glm::length(travel) / std::max(radius, 1.f))));
}

inline Vec3f arrowSweepPoint(const Vec3f & from, const Vec3f & travel, size_t step, size_t steps) {
	return from + travel * (float(step) / float(steps));
}

#endif // ARX_PHYSICS_ARROWSWEEP_H
