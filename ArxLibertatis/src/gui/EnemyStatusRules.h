#ifndef ARX_GUI_ENEMYSTATUSRULES_H
#define ARX_GUI_ENEMYSTATUSRULES_H
#include <algorithm>
#include <cmath>
namespace enemyStatus {
inline bool eligible(float link, float health, float invisibility, bool hidden) {
	return std::isfinite(link) && link >= 40.f && std::isfinite(health) && health > 0.f
	    && std::isfinite(invisibility) && invisibility <= 0.f && !hidden;
}
inline float fraction(float current, float maximum) {
	if(!std::isfinite(current) || !std::isfinite(maximum) || maximum <= 0.f) return 0.f;
	return std::clamp(current / maximum, 0.f, 1.f);
}
inline float expectedPoisonDamage(float poison, float resistance) {
	if(!std::isfinite(poison) || !std::isfinite(resistance) || poison <= 0.1f || resistance >= 100.f) return 0.f;
	// ARX_NPC_ManagePoison: a damaging tick consumes cp/10 poison and deals cp/3 HP;
	// a resisted tick consumes cp. Integrate expected damage / expected poison loss
	// down to the 0.1 cutoff. This is a continuous estimate, not a guaranteed loss.
	const double resist = std::max(0.0, double(resistance));
	const double chance = (100.0 - resist) / 100.0;
	double damage = std::max(0.0, double(poison) - 10.0) * chance / (3.0 * (1.0 - 0.9 * chance));
	const double start = std::max(0.1, resist - 90.0);
	const double end = std::min(10.0, double(poison));
	if(end > start) {
		const double p0 = (90.0 - resist + start) / 100.0;
		const double p1 = (90.0 - resist + end) / 100.0;
		damage += 100.0 / 2.43 * std::log1p(0.9 * (p1 - p0) / (1.0 - 0.9 * p1))
		        - (end - start) / 2.7;
	}
	return float(std::max(0.0, damage));
}
}
#endif
