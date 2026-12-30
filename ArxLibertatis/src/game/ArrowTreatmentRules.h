// Copyright 2026 Arx Libertatis 3DS port authors. GPL-3.0-or-later.
#ifndef ARX_GAME_ARROWTREATMENTRULES_H
#define ARX_GAME_ARROWTREATMENTRULES_H

#include <algorithm>
#include <cmath>

enum class ArrowTreatment { None, Fire, Blood };

struct ArrowCoating {
	ArrowTreatment type = ArrowTreatment::None;
	float seconds = 0.f;
	float damagePerSecond = 0.f;
};

namespace arrowRules {
constexpr float PiercingRetention = .75f;
// Preserve duration: reduce one damage channel once per body, rather than both damage and lifetime.
inline ArrowCoating impactCoating(ArrowCoating coating, float power) {
	coating.damagePerSecond *= std::clamp(power, 0.f, 1.f);
	return coating;
}
inline float skill(float value) { return std::isfinite(value) ? std::clamp(value, 0.f, 100.f) : 0.f; }
inline float requirement(ArrowTreatment type) { return type == ArrowTreatment::Fire ? 0.f : 60.f; }
inline float poisonQuantityMultiplier(float knowledge) {
	return 1.f + std::clamp(skill(knowledge) - 50.f, 0.f, 50.f) / 50.f;
}
// The vanilla poison scripts use integer #TMP: truncate skill, subtract 27, then divide by 3.
inline int poisonStrength(float knowledge) {
	return skill(knowledge) < 30.f ? 0 : (int(skill(knowledge)) - 27) / 3;
}
inline int batch(ArrowTreatment type, float knowledge, float torchDurability = 20.f) {
	knowledge = skill(knowledge);
	if(type == ArrowTreatment::None || knowledge < requirement(type)) return 0;
	if(type == ArrowTreatment::Fire) {
		// One arrow per remaining fuel point; keep fractional, usable torches worth at least one.
		return std::isfinite(torchDurability) && torchDurability > 0.f
		       ? std::max(1, int(std::min(torchDurability, 32767.f))) : 0;
	}
	// arrows.asl uses integer #TMP: truncate skill, subtract 27, then divide by 3.
	const int base = poisonStrength(knowledge);
	return int(float(base) * poisonQuantityMultiplier(knowledge));
}
inline ArrowCoating coating(ArrowTreatment type, float knowledge) {
	knowledge = skill(knowledge);
	if(!batch(type, knowledge)) return {};
	if(type == ArrowTreatment::Fire) {
		// Learn immediately; smoothly reach the old strength at 60 and retain the established high-skill balance.
		return knowledge < 60.f ? ArrowCoating{type, 2.f + knowledge / 15.f, .5f + knowledge * .025f}
		                       : ArrowCoating{type, 6.f + (knowledge - 60.f) * .1f, 2.f + (knowledge - 60.f) * .05f};
	}
	return {type, 8.f + (knowledge - 60.f) * .05f, 2.f + (knowledge - 60.f) * .0125f};
}
inline float preservationChance(float knowledge) { return std::clamp(skill(knowledge) - 50.f, 0.f, 50.f) * .005f; }
inline float fireMultiplier(float resistance) { return 1.f - std::clamp(resistance, 0.f, 100.f) * .01f; }
// Accumulate sub-second frames, including the last partial tick, without losing damage on save/load.
inline float advance(float & remaining, float & pending, float delta) {
	const float elapsed = std::min(std::max(delta, 0.f), std::max(remaining, 0.f));
	remaining = std::max(0.f, remaining - elapsed);
	pending += elapsed;
	if(pending < 1.f && remaining > 0.f) return 0.f;
	const float tick = pending;
	pending = 0.f;
	return tick;
}
}
#endif
