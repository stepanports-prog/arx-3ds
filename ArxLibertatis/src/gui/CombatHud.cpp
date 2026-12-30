// Copyright 2026 Arx Libertatis 3DS port authors. GPL-3.0-or-later.
#include "gui/CombatHud.h"
#include <algorithm>
#include <cmath>
#include <string>
#include "core/Localisation.h"
#include "game/ArrowEffects.h"
#include "game/EntityManager.h"
#include "game/Equipment.h"
#include "game/Inventory.h"
#include "game/Item.h"
#include "game/Player.h"
#include "game/Spells.h"
#include "graphics/Draw.h"
#include "graphics/Renderer.h"
#include "graphics/data/TextureContainer.h"
#include "graphics/font/Font.h"
#include "gui/Text.h"
#include "gui/hud/HudCommon.h"

CombatEquipmentStatus combatEquipmentStatus() {
	CombatEquipmentStatus status;
	Entity * weapon = entities.get(player.equiped[EQUIP_SLOT_WEAPON]);
	if(!weapon || !(weapon->ioflags & IO_ITEM)) return status;
	status.ammunition = bool(weapon->type_flags & OBJECT_TYPE_BOW);
	status.item = status.ammunition ? getPlayerQuiverToShoot() : weapon;
	if(status.ammunition && status.item) status.arrows = std::max(0L, long(status.item->durability));
	if(status.item) {
		const ArrowCoating coating = arrowCoating(*status.item);
		if(coating.type == ArrowTreatment::Fire) status.effects.push_back({SPELL_IGNIT, coatedArrowCount(*status.item), Color(255, 177, 65)});
		if(coating.type == ArrowTreatment::Blood) status.effects.push_back({SPELL_LIFE_DRAIN, coatedArrowCount(*status.item), Color(225, 65, 115)});
		if(status.item->poisonous > 0 && status.item->poisonous_count != 0 && coating.type == ArrowTreatment::None) {
			long charges = status.item->poisonous_count;
			if(status.ammunition) charges = charges < 0 ? status.arrows : std::min(charges, status.arrows);
			status.effects.push_back({SPELL_POISON_PROJECTILE, charges, Color(100, 195, 80)});
		}
	}
	if(weapon->ioflags & IO_FIERY) status.effects.push_back({SPELL_FIREBALL, -1, Color(255, 177, 65)});
	if(!status.ammunition && weapon->_itemdata->equipitem) {
		bool drain = false, paralysis = false;
		for(int i = IO_EQUIPITEM_ELEMENT_SPECIAL_1; i <= IO_EQUIPITEM_ELEMENT_SPECIAL_4; ++i) {
			const auto & element = weapon->_itemdata->equipitem->elements[i];
			if(element.special == IO_SPECIAL_ELEM_DRAIN_LIFE && !drain) {
				drain = true;
				if(element.value > 0.f) status.effects.push_back({SPELL_LIFE_DRAIN, -1, Color(225, 65, 115)});
			} else if(element.special == IO_SPECIAL_ELEM_PARALYZE && !paralysis) {
				paralysis = true;
				if(element.value > 0.f) status.effects.push_back({SPELL_PARALYSE, -1, Color(120, 165, 235)});
			}
		}
	}
	return status;
}

static Font * combatHudFont() { return hFontControls ? hFontControls : hFontInGame; }
void drawCombatHudLabel(const Vec2f & pos, std::string_view key) {
	if(Font * font = combatHudFont()) font->draw(Vec2i(pos), getLocalised(key), Color(210, 186, 143));
}
void drawCombatEquipmentStatus(const Rectf & area, float scale) {
	const CombatEquipmentStatus status = combatEquipmentStatus();
	if(status.effects.empty()) return;
	Font * font = combatHudFont();
	if(!font) return;
	UseRenderState state(render2D().blend(BlendSrcAlpha, BlendInvSrcAlpha));
	// Effect and charge only: no weapon picture, name, total ammo or empty panel.
	const float cellWidth = area.width() * .5f;
	const float cellHeight = area.height() * .5f;
	for(size_t i = 0; i < status.effects.size(); ++i) {
		const CombatEquipmentEffect & effect = status.effects[i];
		const float center = area.left + (float(i % 2) + .5f) * cellWidth;
		const float y = area.top + float(i / 2) * cellHeight;
		TextureContainer * icon = spellicons[effect.spell].tc;
		if(icon) EERIEDrawBitmap(Rectf(Vec2f(center - 12.f * scale, y), 24.f * scale, 24.f * scale), .001f, icon, effect.color);
		const std::string count = effect.charges < 0 ? "\xE2\x88\x9E" : std::to_string(effect.charges);
		font->draw(Vec2i(center - float(font->getTextSize(count).width()) * .5f, y + 25.f * scale), count, effect.color);
	}
}
