// Beacon light balance. Keep independent of rendering so bounds can be checked on the host.
#ifndef ARX_GAME_MAGIC_SPELLS_BEACONRULES_H
#define ARX_GAME_MAGIC_SPELLS_BEACONRULES_H
#include <algorithm>
namespace beacon {
constexpr float ManaPerSecond = 0.15f;
constexpr float TargetRadius = 450.f;
constexpr float CookingRadius = 100.f;
inline float power(float casting, float mind) {
	return std::max(1.f, std::clamp(casting, 0.f, 100.f) * 0.2f
	                   + std::clamp(mind, 0.f, 20.f) * 0.1f);
}
inline float intensity(float power) { return 1.f + 0.22f * power; }
inline float fallStart(float power) { return 100.f + 8.f * power; }
inline float fallEnd(float power) { return 350.f + 25.f * power; }
}
#endif
