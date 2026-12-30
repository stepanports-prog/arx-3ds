#ifndef ARX_GAME_RESPAWNEQUIPMENTRULES_H
#define ARX_GAME_RESPAWNEQUIPMENTRULES_H

#include <algorithm>
#include <string_view>

namespace respawnEquipment {
inline constexpr std::string_view weapons[4][5] = {
	{ "club", "dagger", "short_sword", "club", "dagger" },
	{ "dagger_jeweld", "long_sword", "axe", "sabre", "long_sword" },
	{ "long_sword_jeweld", "sword_2handed", "axe_2handed", "long_sword_jeweld", "sword_2handed" },
	{ "sword_2handed_mithril", "sabre_ylside", "sword_2handed_mithril", "sabre_ylside", "sword_2handed_mithril" }
};
inline int maximumTier(int level) {
	return level >= 26 ? 3 : level >= 18 ? 2 : level >= 10 ? 1 : 0;
}
inline int weaponTier(int level, int roll) {
	level = std::clamp(level, 0, 100);
	roll = std::clamp(roll, 0, 99);
	if(level >= 26 && roll < std::min(40, (level - 25) * 5)) return 3;
	if(level >= 18 && roll < std::min(80, (level - 17) * 10)) return 2;
	if(level >= 10 && roll < std::min(95, (level - 9) * 10)) return 1;
	return 0;
}
// Shields start uncommon, then become more frequent and better as the player grows.
inline bool hasShield(int level, int roll) {
	return level >= 6 && roll < std::min(45, 5 + (std::clamp(level, 6, 100) - 6) * 3);
}
inline std::string_view shieldClass(int level, int roll) {
	if(level >= 22 && roll < std::min(40, (std::clamp(level, 22, 100) - 21) * 5)) return "shield_tower_metal";
	if(level >= 14 && roll < std::min(80, (std::clamp(level, 14, 100) - 13) * 10)) return "shield_metal";
	return "shield";
}
inline int classTier(std::string_view name) {
	for(int tier = 0; tier != 4; ++tier) {
		for(std::string_view weapon : weapons[tier]) if(weapon == name) return tier;
	}
	return -1;
}
} // namespace respawnEquipment

#endif
