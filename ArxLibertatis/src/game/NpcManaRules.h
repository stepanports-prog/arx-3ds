#ifndef ARX_GAME_NPCMANARULES_H
#define ARX_GAME_NPCMANARULES_H
#include <algorithm>
#include <cstddef>
namespace npcMana {
inline float capacity(int level, bool ratman) { return ratman ? 60.f : 80.f + 20.f * std::clamp(level, 1, 10); }
inline float regeneration(int level, bool ratman, bool fighting, float strength = 1.f) {
	float rate = ratman ? 0.5f : 0.5f + 0.05f * std::clamp(level, 1, 10);
	rate = std::min(6.f, rate * std::max(1.f, strength));
	return fighting ? rate : rate * 3.f;
}
inline float migrate(float current, float maximum, float capacity) {
	return maximum > 0.f ? capacity * std::clamp(current / maximum, 0.f, 1.f) : 0.f;
}
inline float minimumCastCost(float original) { return std::max(6.f, original); }
// Positions in legacy ratman saves refer to the original class script.
inline size_t migrateRatmanTimer(size_t oldPosition) {
	if(oldPosition >= 37896) return 38665;
	size_t position = oldPosition;
	if(oldPosition >= 9) position += 30;
	if(oldPosition >= 10675) position += 33;
	if(oldPosition >= 12696) position += 70;
	if(oldPosition >= 37292) position += 369;
	return position;
}
}
#endif
