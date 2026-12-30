// Copyright 2026 Arx Libertatis 3DS port authors. GPL-3.0-or-later.
#ifndef ARX_GUI_COMBATHUD_H
#define ARX_GUI_COMBATHUD_H
#include <vector>
#include <string_view>
#include "game/magic/Spell.h"
#include "graphics/Color.h"
#include "math/Rectangle.h"
class Entity;
struct CombatEquipmentEffect {
	SpellType spell;
	long charges; // -1: permanent effect, otherwise remaining applications
	Color color;
};
struct CombatEquipmentStatus {
	Entity * item = nullptr;
	bool ammunition = false;
	long arrows = 0;
	std::vector<CombatEquipmentEffect> effects;
};
CombatEquipmentStatus combatEquipmentStatus();
void drawCombatEquipmentStatus(const Rectf & area, float scale);
void drawCombatHudLabel(const Vec2f & pos, std::string_view key);
#endif
