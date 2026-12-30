/*
 * Copyright 2015-2022 Arx Libertatis Team (see the AUTHORS file)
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

#include "game/ArrowEffects.h"
#include "gui/hud/SecondaryInventory.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <string_view>

#include "core/Application.h"
#include "core/Config.h"
#include "core/Core.h"
#include "core/PortGameplay.h"
#include "core/Localisation.h"
#include "game/EntityManager.h"
#include "core/GameTime.h"
#include "game/Item.h"
#include "game/Player.h"
#include "graphics/Color.h"
#include "graphics/Draw.h"
#include "graphics/data/TextureContainer.h"
#include "graphics/font/Font.h"
#include "gui/Cursor.h"
#include "gui/Dragging.h"
#include "gui/Hud.h"
#include "gui/Interface.h"
#include "gui/Text.h"
#include "gui/hud/HudCommon.h"
#include "gui/hud/PlayerInventory.h"
#include "input/Input.h"
#include "scene/GameSound.h"
#include "scene/Interactive.h"
#include "script/Script.h"
#include "util/Cast.h"


SecondaryInventoryHud g_secondaryInventoryHud;
DualInventoryCursor g_dualInventoryCursor;

// Dual layout: margin of the panel in the free area above the bag, and its buttons beside it at the size of their
// texture on the screen (the canvas is shown at half scale): in the corners of the scaled panel they would be too small
// to tap
static constexpr float DualPanelMargin = 4.f;
static constexpr float DualButtonSize = 32.f;
static constexpr float DualButtonGap = 4.f;

// The multiplier a shop had when the player first traded there (dual screen, owner decision 20.10): scripts change it
// with quests (SHOP_MULTIPLY in ON RELOAD, e.g. the jewellers of level 11 go from 1.3 to 1.1 after #TROLL_QUEST), the
// change against this one is shown as a discount or a markup. Kept in a local float variable of the shop, so it goes
// into the saves with the shop's other variables
static constexpr std::string_view DualShopBaseVar = "@arx3ds_shop_base";

static float dualShopBaseMultiplier(Entity & shop) {
	if(GetVarAddress(shop.m_variables, DualShopBaseVar)) {
		return GETVarValueFloat(shop.m_variables, DualShopBaseVar);
	}
	SETVarValueFloat(shop.m_variables, DualShopBaseVar, shop.shop_multiply);
	return shop.shop_multiply;
}

void SecondaryInventoryPickAllHudIcon::init() {
	m_tex = TextureContainer::LoadUI("graph/interface/inventory/inv_pick");
	arx_assert(m_tex);
	
	m_size = Vec2f(16, 16);
}

void SecondaryInventoryPickAllHudIcon::update(const Rectf & parent) {
	
	Rectf spacer = createChild(parent, Anchor_BottomLeft, Vec2f(16, 16) * m_scale, Anchor_BottomLeft);
	
	m_rect = createChild(spacer, Anchor_BottomRight, m_size * m_scale, Anchor_BottomLeft);
}

void SecondaryInventoryPickAllHudIcon::updateInput() {
	
	m_isSelected = m_rect.contains(Vec2f(uiMouse()));
	
	if(m_isSelected) {
		cursorSetInteraction();
		
		if(eeMouseDown1()) {
			// play un son que si un item est pris
			g_secondaryInventoryHud.takeAllItems();
		}
		
	}
	
}


void SecondaryInventoryCloseHudIcon::init() {
	m_tex = TextureContainer::LoadUI("graph/interface/inventory/inv_close");
	arx_assert(m_tex);
	
	m_size = Vec2f(16, 16);
}

void SecondaryInventoryCloseHudIcon::update(const Rectf & parent) {
	
	Rectf spacer = createChild(parent, Anchor_BottomRight, Vec2f(16, 16) * m_scale, Anchor_BottomRight);
	
	m_rect = createChild(spacer, Anchor_BottomLeft, m_size * m_scale, Anchor_BottomRight);
}

void SecondaryInventoryCloseHudIcon::updateInput() {
	
	m_isSelected = m_rect.contains(Vec2f(uiMouse()));
	if(!m_isSelected) {
		return;
	}
	
	cursorSetInteraction();
	
	if(eeMouseDown1() && g_secondaryInventoryHud.isOpen()) {
		ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
		g_secondaryInventoryHud.close();
	}
	
}


void SecondaryInventoryHud::init() {
	m_size = Vec2f(115.f, 378.f);
	m_canNotSteal = TextureContainer::LoadUI("graph/interface/icons/cant_steal_item");
	arx_assert(m_canNotSteal);
	
	m_defaultBackground = TextureContainer::LoadUI("graph/interface/inventory/ingame_inventory");
	arx_assert(m_defaultBackground);
	
	m_pickAllButton.init();
	m_closeButton.init();
	
	m_fadeDirection = Fade_stable;
	m_fadePosition = -60.f;
}

Entity * SecondaryInventoryHud::getSecondaryOrStealInvEntity() {
	if(isOpen()) {
		return m_container;
	}
	if(player.Interface & INTER_STEAL) {
		return ioSteal;
	}
	return nullptr;
}

void SecondaryInventoryHud::update() {
	Entity * io = getSecondaryOrStealInvEntity();
	if(io) {
		float dist = fdist(io->pos, player.pos + Vec3f(0.f, 80.f, 0.f));
		
		float maxDist = player.m_telekinesis ? 900.f : 350.f;
		
		if(dist > maxDist) {
			if(m_fadeDirection != Fade_left) {
				ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
				m_fadeDirection = Fade_left;
				SendIOScriptEvent(entities.player(), io, SM_INVENTORY2_CLOSE);
				m_open = false;
			} else {
				if(player.Interface & INTER_STEAL) {
					player.Interface &= ~INTER_STEAL;
				}
			}
		}
	} else if(m_fadeDirection != Fade_left) {
		m_fadeDirection = Fade_left;
	}
	
	if(!(player.Interface & INTER_COMBATMODE) && (player.Interface & INTER_MINIBACK)) {
		// Pick All/Close Secondary Inventory
		if(m_container && g_dualScreenLayout) {
			// Dual screen: close at the top, pick all at the bottom, both right of the panel
			const float x = m_rect.right + DualButtonGap;
			m_closeButton.setRect(Rectf(Vec2f(x, m_rect.top), DualButtonSize, DualButtonSize));
			m_pickAllButton.setRect(Rectf(Vec2f(x, m_rect.bottom - DualButtonSize), DualButtonSize, DualButtonSize));
		} else if(m_container) {
			// These have to be calculated on each frame (to make them move).
			m_pickAllButton.setScale(m_scale);
			m_closeButton.setScale(m_scale);
			m_pickAllButton.update(m_rect);
			m_closeButton.update(m_rect);
		}
	}

}

void SecondaryInventoryHud::updateRect() {

	if(g_dualScreenLayout) {
		// Dual screen (owner decision 19.10: open it above the bag, not under it): centered in the free area above the
		// bag at rest, scaled down to fit its height, the bag stays uncovered; the fade slides it in from the top edge
		const Rectf area = g_playerInventoryHud.dualFreeArea(true);
		const Vec3s grid = m_container && m_container->inventory ? m_container->inventory->size() : Vec3s(3, 11, 1);
		m_size = Vec2f(float(grid.x) * 32.f + 19.f, float(grid.y) * 32.f + 26.f);
		m_dualScale = std::min(m_scale, std::min((area.height() - 2.f * DualPanelMargin) / m_size.y,
		                        (area.width() - 2.f * DualPanelMargin - 2.f * DualButtonSize) / m_size.x));
		const Vec2f size = m_size * m_dualScale;
		const float top = area.top + DualPanelMargin;
		const float slide = m_fadePosition / 160.f * (top + size.y);
		m_rect = Rectf(Vec2f(area.center().x - size.x / 2.f, top + slide), size.x, size.y);
		return;
	}

	m_rect = Rectf(Vec2f(m_fadePosition * m_scale, 0.f), m_size.x * m_scale, m_size.y * m_scale);
}

float SecondaryInventoryHud::panelScale() const noexcept {
	return g_dualScreenLayout ? m_dualScale : m_scale;
}

Vec2f SecondaryInventoryHud::dualGridOrigin() const noexcept {
	return m_rect.topLeft() + Vec2f(2.f, 13.f) * m_dualScale;
}

bool SecondaryInventoryHud::cellAt(Vec2s pos, Vec2s & cell) const noexcept {

	if(!m_container) {
		return false;
	}

	if(g_dualScreenLayout) {
		// The bag drawn over it wins (owner: a touch on the bag never goes to the chest); the panel stands above the
		// bag at rest and does not reach it, this only guards against a future overlap
		if(g_playerInventoryHud.containsPos(pos)) {
			return false;
		}
		// The cells where they are drawn
		const Vec2f offset = Vec2f(pos) - dualGridOrigin();
		if(offset.x < 0.f || offset.y < 0.f) {
			return false;
		}
		cell = Vec2s(glm::floor(offset / (32.f * m_dualScale)));
	} else {
		cell = (pos + Vec2s(util::to<s16>(m_fadePosition), 0) - Vec2s(Vec2f(2.f, 13.f) * m_scale)) / s16(32 * m_scale);
	}

	return cell.x >= 0 && cell.x < m_container->inventory->size().x
	       && cell.y >= 0 && cell.y < m_container->inventory->size().y;
}

Entity * SecondaryInventoryHud::takeableAt(Vec2s cell) const noexcept {

	if(!isOpen() || cell.x < 0 || cell.y < 0
	   || cell.x >= m_container->inventory->size().x || cell.y >= m_container->inventory->size().y) {
		return nullptr;
	}

	Entity * io = m_container->inventory->get(Vec3s(cell, 0)).entity;
	if(!io || !(io->gameFlags & GFLAG_INTERACTIVITY)) {
		return nullptr;
	}
	if((player.Interface & INTER_STEAL) && !ARX_PLAYER_CanStealItem(io)) {
		return nullptr;
	}
	return io;
}

bool SecondaryInventoryHud::isDualTouchTarget(const Vec2f & pos) noexcept {

	if(!isVisible() || g_playerInventoryHud.containsPos(Vec2s(pos))) {
		return false;
	}

	if(m_rect.contains(pos)) {
		return true;
	}

	if(!(player.Interface & INTER_COMBATMODE) && (player.Interface & INTER_MINIBACK)) {
		if(m_closeButton.rect().contains(pos)) {
			return true;
		}
		if(!(m_container->ioflags & IO_SHOP) && m_container != ioSteal && m_pickAllButton.rect().contains(pos)) {
			return true;
		}
	}

	return false;
}

Vec2s SecondaryInventoryHud::gridSize() const noexcept {
	if(!isOpen()) {
		return Vec2s(0);
	}
	return Vec2s(m_container->inventory->size().x, m_container->inventory->size().y);
}

Rectf SecondaryInventoryHud::cellRect(Vec2s cell) const noexcept {
	const float scale = panelScale();
	const Vec2f origin = m_rect.topLeft() + Vec2f(2.f, 13.f) * scale;
	return Rectf(origin + Vec2f(cell) * (32.f * scale), 32.f * scale, 32.f * scale);
}

void SecondaryInventoryHud::draw() {
	
	if(!isVisible()) {
		return;
	}
	
	bool _bSteal = (player.Interface & INTER_STEAL) != 0;
	
	arx_assert(m_defaultBackground);
	ingame_inventory = m_defaultBackground;
	if(!m_container->inventory_skin.empty()) {
		res::path file = "graph/interface/inventory" / m_container->inventory_skin;
		TextureContainer * tc = TextureContainer::LoadUI(file);
		if(tc) {
			ingame_inventory = tc;
		}
	}
	
	if(g_dualScreenLayout && m_container->inventory->width() > 3 && (m_container->ioflags & IO_NPC)) {
		const float scale = panelScale();
		for(s16 x = 0; x < m_container->inventory->width(); x += 3) {
			const Rectf section(m_rect.topLeft() + Vec2f(float(x) * 32.f * scale, 0.f),
			                    115.f * scale, m_rect.height());
			EERIEDrawBitmap(section, 0.001f, ingame_inventory, Color::white);
		}
	} else {
		EERIEDrawBitmap(m_rect, 0.001f, ingame_inventory, Color::white);
	}

	// The PC layout keeps the panel at the top of the screen (m_rect.top is 0), the dual layout scales and places it
	const float scale = panelScale();

	for(auto slot : m_container->inventory->slotsInGrid()) {
		
		Entity * io = slot.entity;
		if(!io) {
			continue;
		}
		
		bool bItemSteal = false;
		TextureContainer * tc = io->m_icon;
		TextureContainer * tc2 = nullptr;
		
		if(NeedHalo(io)) {
			tc2 = io->m_icon->getHalo();
		}
		
		if(_bSteal) {
			if(!ARX_PLAYER_CanStealItem(io)) {
				bItemSteal = true;
				tc = m_canNotSteal;
				tc2 = nullptr;
			}
		}
		
		if(tc && (slot.show || bItemSteal)) {
			UpdateGoldObject(io);
			
			Vec2f p = Vec2f(m_rect.left + float(slot.x) * (32.f * scale) + (2.f * scale),
			                m_rect.top + float(slot.y) * (32.f * scale) + (13.f * scale));

			Vec2f size = Vec2f(tc->size());

			Color color = arrowItemColor(*io);

			if(tc2) {
				ARX_INTERFACE_HALO_Render(io->halo.color, io->halo.flags, tc2, p, Vec2f(scale));
			}

			Rectf rect(p, size.x * scale, size.y * scale);
			EERIEDrawBitmap(rect, 0.001f, tc, color);
			
			Color overlayColor = Color::black;
			
			if(!bItemSteal && io == FlyingOverIO) {
				overlayColor = Color::white;
			} else if(!bItemSteal && (io->ioflags & IO_CAN_COMBINE)) {
				overlayColor = Color::gray(glm::abs(glm::cos(glm::radians(fDecPulse))));
			}
			
			if(overlayColor != Color::black) {
				UseRenderState state(render2D().blendAdditive());
				EERIEDrawBitmap(rect, 0.001f, tc, overlayColor);
			}

			drawArrowCoatingBadge(*io, rect, scale);
			if(COMBINE && COMBINE != io) drawArrowCombineHint(*COMBINE, *io, rect, scale);

			// Dual screen: the item selected to be applied to another one (L + Y, see Interface.cpp) is framed
			if(g_dualScreenLayout && io == COMBINE) {
				drawDualFrame(rect, DualSelectedItemColor, 3.f);
			}

			if((io->ioflags & IO_ITEM) && io->_itemdata->count != 1) {
				ARX_INTERFACE_DrawNumber(rect.topRight(), io->_itemdata->count, Color::white, scale);
			} else if(g_dualScreenLayout && io->className() == "arrows") {
				// Dual screen: the arrows of a quiver, see PlayerInventoryHud::drawBag
				ARX_INTERFACE_DrawNumber(rect.topRight(), long(io->durability), Color::white, scale);
			}

		}

	}
	
	if(!(player.Interface & INTER_COMBATMODE) && (player.Interface & INTER_MINIBACK)) {
		if(!(m_container->ioflags & IO_SHOP) && m_container != ioSteal) {
			m_pickAllButton.draw();
		}
		m_closeButton.draw();
	}
	
	if(g_dualScreenLayout && (m_container->ioflags & IO_SHOP)) {
		drawDualShopGold();
	}
	
}

void SecondaryInventoryHud::drawDualShopGold() {
	
	// Dual screen (owner decision 20.10): the gold of the player while trading, amount and the coin of the purse left
	// of the shop panel at its bottom, every frame (the "+N/-N" of the purse shows each payment); merchants have no
	// gold of their own in the engine (a sale pays through ARX_PLAYER_AddGold)
	static TextureContainer * s_coin = TextureContainer::LoadUI("graph/interface/inventory/gold");
	const std::string text = std::to_string(player.gold);
	const Vec2f size = Vec2f(hFontInGame->getTextSize(text).size());
	const float coinSize = size.y;
	const float right = m_rect.left - DualButtonGap;
	const float top = m_rect.bottom - size.y;
	if(s_coin) {
		EERIEDrawBitmap(Rectf(Vec2f(right - coinSize, top), coinSize, coinSize), 0.001f, s_coin, Color::white);
	}
	hFontInGame->draw(Vec2i(Vec2f(right - coinSize - 2.f - size.x, top)), text, Color::white);
}

void SecondaryInventoryHud::updateCombineFlags(Entity * source) {
	
	if(!isOpen()) {
		return;
	}
	
	for(auto slot : m_container->inventory->slots()) {
		if(slot.show) {
			updateCombineFlagForEntity(source, slot.entity);
		}
	}
	
}

void SecondaryInventoryHud::updateInputButtons() {
	
	if(isVisible()) {
		
		if(!(m_container->ioflags & IO_SHOP) && m_container != ioSteal) {
			m_pickAllButton.updateInput();
		}
		
		m_closeButton.updateInput();
		
	}
	
}

bool SecondaryInventoryHud::containsPos(Vec2s pos) const noexcept {

	Vec2s cell;
	return isOpen() && cellAt(pos, cell);
}

Entity * SecondaryInventoryHud::getObj(Vec2s pos) const noexcept {

	Vec2s cell;
	if(isOpen() && cellAt(pos, cell)) {
		return takeableAt(cell);
	}

	return nullptr;
}

void SecondaryInventoryHud::dropEntity() {

	// The dragged icon offset is in UI canvas units, see dragEntity()
	Vec2s mouse = uiMouse() + Vec2s(g_draggedIconOffset);

	if(!isOpen() || !g_secondaryInventoryHud.containsPos(mouse)) {
		return;
	}

	Vec2f pos;
	if(g_dualScreenLayout) {
		pos = (Vec2f(mouse) - dualGridOrigin()) / (32.f * m_dualScale);
	} else {
		s16 itemPitch = s16(32.f * m_scale);
		pos = Vec2f(mouse - Vec2s(2 * m_scale - m_fadePosition, 13 * m_scale)) / float(itemPitch);
	}

	dropEntityAt(pos);

}

void SecondaryInventoryHud::dropEntityAt(Vec2f pos) {

	if(!isOpen() || !g_draggedEntity) {
		return;
	}

	if(m_container->ioflags & IO_SHOP) {
		
		if(!m_container->shop_category.empty()
		   && g_draggedEntity->groups.find(m_container->shop_category) == g_draggedEntity->groups.end()) {
			// Item not allowed by shop category
			return;
		}
		
		long price = ARX_INTERACTIVE_GetSellValue(g_draggedEntity, m_container, g_draggedEntity->_itemdata->count);
		if(price <= 0) {
			return;
		}
		
		if(m_container->inventory->insert(g_draggedEntity)) {
			ARX_PLAYER_AddGold(price);
			ARX_SOUND_PlayInterface(g_snd.GOLD);
			ARX_SOUND_PlayInterface(g_snd.INVSTD);
		}
		
		return;
	}

	insertIntoInventoryAt(g_draggedEntity, m_container, 0, pos, g_draggedItemPreviousPosition);

}

bool SecondaryInventoryHud::takeItem(Entity * io) {
	
	if(!isOpen() || !io || !(io->ioflags & IO_ITEM) || g_draggedEntity) {
		return false;
	}
	
	if(m_container->ioflags & IO_SHOP) {
		// As a drag out of the shop: one item of a stack, paid for (dragEntity), then into the bag; no room left, it
		// stays in hand
		dragEntity(io);
		Entity * bought = g_draggedEntity;
		if(!bought) {
			return false;
		}
		// The icon offset of dragEntity is measured from no finger: a later touch must find it at the finger
		g_draggedIconOffset = Vec2f(0.f);
		entities.player()->inventory->insert(bought);
		return true; // bought, in the bag or, without room, in hand
	}
	
	// As the pick all button for this one item: the whole stack
	if(entities.player()->inventory->insert(io)) {
		ARX_SOUND_PlayInterface(g_snd.INVSTD);
		return true;
	}
	
	return false;
}

bool SecondaryInventoryHud::putItem(Entity * io) {
	
	if(!isOpen() || !io || !(io->ioflags & IO_ITEM) || g_draggedEntity) {
		return false;
	}
	
	if(m_container->ioflags & IO_SHOP) {
		// The rules of a drop into the shop (dropEntityAt): its category, a price above zero, the whole stack sold
		if(!m_container->shop_category.empty()
		   && io->groups.find(m_container->shop_category) == io->groups.end()) {
			return false;
		}
		long price = ARX_INTERACTIVE_GetSellValue(io, m_container, io->_itemdata->count);
		if(price <= 0 || !m_container->inventory->insert(io)) {
			return false;
		}
		if(COMBINE == io) {
			// A shop item cannot stay selected to be applied
			applyDualCombine(nullptr, false);
		}
		ARX_PLAYER_AddGold(price);
		ARX_SOUND_PlayInterface(g_snd.GOLD);
		ARX_SOUND_PlayInterface(g_snd.INVSTD);
		return true;
	}
	
	if(m_container->inventory->insert(io)) {
		ARX_SOUND_PlayInterface(g_snd.INVSTD);
		return true;
	}
	
	return false;
}

void SecondaryInventoryHud::dragEntity(Entity * io) {
	
	arx_assert(isOpen());
	arx_assert(io->ioflags & IO_ITEM);
	
	InventoryPos pos = locateInInventories(io);
	arx_assert(pos.container == m_container);
	Vec2s anchor = Vec2s(2 * m_scale - m_fadePosition, 13 * m_scale);
	s16 itemPitch = s16(32.f * m_scale);
	// Dual-screen: past the bottom screen, use the drag start point or the offset would be huge
	const Vec2s dragUi = (!g_dualScreenLayout || uiMouse().x >= 0) ? uiMouse() : windowToUi(g_dragStartPos);
	Vec2f offset(anchor + Vec2s(pos.x, pos.y) * itemPitch - dragUi);
	if(g_dualScreenLayout) {
		// The cells of the placed and scaled panel
		offset = cellRect(Vec2s(pos.x, pos.y)).topLeft() - Vec2f(dragUi);
	}
	
	// For shops, check if the player can afford the item and deduct the cost
	Entity * container = m_container;
	if(container->ioflags & IO_SHOP) {
		
		long price = ARX_INTERACTIVE_GetPrice(io, container);
		price = util::to<long>(float(price) - float(price) * ARX_PLAYER_TradeBonus());
		if(player.gold < price) {
			return;
		}
		
		ARX_SOUND_PlayInterface(g_snd.GOLD);
		player.gold -= price;
		
	}
	
	ARX_SOUND_PlayInterface(g_snd.INVSTD);
	
	// Take only one item from stacks unless requested otherwise
	if(io->_itemdata->count > 1
	   && ((container->ioflags & IO_SHOP) || !GInput->actionPressed(CONTROLS_CUST_STEALTHMODE))) {
		Entity * unstackedEntity = CloneIOItem(io);
		unstackedEntity->scriptload = 1;
		unstackedEntity->_itemdata->count = 1;
		io->_itemdata->count--;
		setDraggedEntity(unstackedEntity);
		g_draggedItemPreviousPosition = locateInInventories(io);
		g_draggedIconOffset = offset;
		ARX_INVENTORY_IdentifyIO(unstackedEntity);
		return;
	}
	
	setDraggedEntity(io);
	g_draggedIconOffset = offset;
	ARX_INVENTORY_IdentifyIO(io);
	
}

void SecondaryInventoryHud::open(Entity * container) {
	
	if(container && !container->inventory) {
		container = nullptr;
	}
	
	if(!container || isOpen(container)) {
		
		if(isOpen()) {
			SendIOScriptEvent(entities.player(), m_container, SM_INVENTORY2_CLOSE);
		}
		g_secondaryInventoryHud.m_fadeDirection = SecondaryInventoryHud::Fade_left;
		m_open = false;
		DRAGGING = false;
		
	} else {
		
		if(m_container) {
			SendIOScriptEvent(entities.player(), m_container, SM_INVENTORY2_CLOSE);
		}
		g_secondaryInventoryHud.m_fadeDirection = SecondaryInventoryHud::Fade_right;
		m_container = container;
		m_open = true;
		
		if(SendIOScriptEvent(entities.player(), m_container, SM_INVENTORY2_OPEN) == REFUSE) {
			g_secondaryInventoryHud.m_fadeDirection = SecondaryInventoryHud::Fade_left;
			m_container = nullptr;
			m_open = false;
			return;
		}
		
		if(portGameplay() && (m_container->ioflags & IO_NPC)
		   && m_container->_npcdata->lifePool.current <= 0.f) {
			m_container->inventory->stackDuplicates();
		}

		if(player.Interface & INTER_COMBATMODE) {
			ARX_INTERFACE_setCombatMode(COMBAT_MODE_OFF);
		}
		
		// Dual screen: the chest opens on the touch screen, the look mode of the top screen stays
		if(config.input.autoReadyWeapon != AlwaysAutoReadyWeapon && !g_dualScreenLayout) {
			TRUE_PLAYER_MOUSELOOK_ON = false;
		}
		
		if(isOpen() && (m_container->ioflags & IO_SHOP)) {
			optimizeInventory(m_container);
			if(g_dualScreenLayout) {
				dualShopBaseMultiplier(*m_container);
			}
		}
		
		DRAGGING = false;
		
	}
	
}

void SecondaryInventoryHud::close() {
	
	Entity * io = getSecondaryOrStealInvEntity();
	
	if(io) {
		m_fadeDirection = Fade_left;
		SendIOScriptEvent(entities.player(), io, SM_INVENTORY2_CLOSE);
		m_open = false;
	}
	
}

bool SecondaryInventoryHud::isVisible() const noexcept {
	return m_container != nullptr;
}

bool SecondaryInventoryHud::isOpen() const noexcept {
	return m_open;
}


bool SecondaryInventoryHud::isOpen(const Entity * container) const noexcept {
	return (isOpen() && m_container == container);
}

void SecondaryInventoryHud::clear(const Entity * container) {
	
	if(m_container == container) {
		m_container = nullptr;
		m_open = false;
	}
	
}

void SecondaryInventoryHud::updateFader() {
	
	if(m_fadeDirection != Fade_stable) {
		
		float frameDelay = g_platformTime.lastFrameDuration() / 3ms;
		if((player.Interface & INTER_COMBATMODE) || player.doingmagic >= 2 || m_fadeDirection == Fade_left) {
			if(m_fadePosition > -160)
				m_fadePosition -= frameDelay * m_scale;
		} else {
			if(m_fadePosition < 0)
				m_fadePosition += float(m_fadeDirection) * frameDelay * m_scale;
		}
		
		if(m_fadePosition <= -160) {
			m_fadePosition = -160;
			m_fadeDirection = Fade_stable;
			if(player.Interface & INTER_STEAL || ioSteal) {
				SendIOScriptEvent(entities.player(), ioSteal, SM_STEAL, "off");
				player.Interface &= ~INTER_STEAL;
				ioSteal = nullptr;
			}
			m_container = nullptr;
			m_open = false;
			m_fadeDirection = Fade_stable;
		} else if(m_fadePosition >= 0) {
			m_fadePosition = 0;
			m_fadeDirection = Fade_stable;
		}
		
	}
	
}

void SecondaryInventoryHud::takeAllItems() {
	
	if(!isVisible()) {
		return;
	}
	
	bool success = false;
	for(auto slot : m_container->inventory->slotsInOrder()) {
		if(slot.show && entities.player()->inventory->insert(slot.entity)) {
			success = true;
		}
	}
	
	ARX_SOUND_PlayInterface(g_snd.INVSTD, success ? 1.f : 0.1f);
	
}

void SecondaryInventoryHud::drawItemPrice(float scale) {
	
	if(!isOpen()) {
		return;
	}
	
	if(m_container->ioflags & IO_SHOP) {
		
		Vec2f pos = Vec2f(uiMouse());
		pos += Vec2f(60, -10) * scale;
		
		if(g_secondaryInventoryHud.containsPos(uiMouse())) {
			
			long amount = ARX_INTERACTIVE_GetPrice(FlyingOverIO, m_container);
			// achat
			float famount = amount - amount * ARX_PLAYER_TradeBonus();
			// check should always be OK because amount is supposed positive
			amount = util::to<long>(famount);
			
			Color color = (amount <= player.gold) ? Color::green : Color::red;
			
			ARX_INTERFACE_DrawNumber(pos, amount, color, scale);
			
		} else if(g_playerInventoryHud.containsPos(uiMouse())) {
			
			long amount = ARX_INTERACTIVE_GetSellValue(FlyingOverIO, m_container);
			if(amount) {
				Color color = Color::red;
				
				if(m_container->shop_category.empty() ||
				   FlyingOverIO->groups.find(m_container->shop_category) != FlyingOverIO->groups.end()) {
					color = Color::green;
				}
				ARX_INTERFACE_DrawNumber(pos, amount, color, scale);
			}
			
		}
		
	}
	
}

// The change of the price against one without the player's bonuses: the shop's multiplier against its first one and
// intuition x 0.5 %, at most 50 % (ARX_PLAYER_TradeBonus of dragEntity and ARX_INTERACTIVE_GetSellValue), as
// " (-6%)" / " (+6%)", nothing when it rounds to 0
static std::string dualPriceChangePercent(Entity & shop, bool buying) {
	const float base = dualShopBaseMultiplier(shop);
	const float shopRatio = (base > 0.f && shop.shop_multiply > 0.f) ? shop.shop_multiply / base : 1.f;
	const float bonus = ARX_PLAYER_TradeBonus();
	const float ratio = shopRatio * (buying ? 1.f - bonus : 1.f + bonus);
	const long percent = std::lround((ratio - 1.f) * 100.f);
	if(percent == 0) {
		return std::string();
	}
	// An ASCII minus, as the "-N" of the purse (PurseIconGui::drawGoldChange)
	return std::string(percent < 0 ? " (-" : " (+") + std::to_string(percent < 0 ? -percent : percent) + "%)";
}

bool SecondaryInventoryHud::dualTradePrice(Entity * item, std::string & text, Color & color, bool & coin) const {
	
	if(!isOpen() || !m_container || !(m_container->ioflags & IO_SHOP) || !item || !(item->ioflags & IO_ITEM)) {
		return false;
	}
	
	const Entity * container = locateInInventories(item).container;
	if(container == m_container) {
		// The charge of dragEntity: one item of a stack, less the intuition bonus
		long price = ARX_INTERACTIVE_GetPrice(item, m_container);
		price = util::to<long>(float(price) - float(price) * ARX_PLAYER_TradeBonus());
		text = std::string(getLocalised("system_3ds_shop_buy_price", "Buy price:")) + " " + std::to_string(price)
		       + dualPriceChangePercent(*m_container, true);
		color = (price <= long(player.gold)) ? Color(64, 220, 64) : Color(230, 60, 50);
		coin = true;
		return true;
	}
	
	if(container != entities.player()) {
		return false;
	}
	
	// The rules of dropEntityAt: the category of the shop and a price above zero, the whole stack paid
	long price = 0;
	if(m_container->shop_category.empty()
	   || item->groups.find(m_container->shop_category) != item->groups.end()) {
		price = ARX_INTERACTIVE_GetSellValue(item, m_container, item->_itemdata->count);
	}
	if(price <= 0) {
		text = std::string(getLocalised("system_3ds_shop_not_buying", "Does not buy this"));
		color = Color(150, 150, 150);
		coin = false;
		return true;
	}
	text = std::string(getLocalised("system_3ds_shop_sell_price", "Sell price:")) + " " + std::to_string(price)
	       + dualPriceChangePercent(*m_container, false);
	color = Color(64, 220, 64);
	coin = true;
	return true;
}

bool SecondaryInventoryHud::isSlotVisible(InventoryPos pos) {
	return isVisible() && pos.container == m_container;
}

bool DualInventoryCursor::isBagNavigable() {
	return (player.Interface & INTER_INVENTORY) && !PlayerInventoryHud::isDualHiddenForMagic();
}

Vec2s DualInventoryCursor::panelSize(Panel panel) {
	if(panel == Panel_Bag) {
		Vec3s size = entities.player()->inventory->size();
		return Vec2s(size.x, size.y);
	}
	return g_secondaryInventoryHud.gridSize();
}

Rectf DualInventoryCursor::panelCellRect(Panel panel, Vec2s cell) {
	if(panel == Panel_Bag) {
		return g_playerInventoryHud.dualSlotRect(cell);
	}
	return g_secondaryInventoryHud.cellRect(cell);
}

Entity * DualInventoryCursor::entityAt(Panel panel, Vec2s cell) {
	
	const Vec2s size = panelSize(panel);
	if(cell.x < 0 || cell.y < 0 || cell.x >= size.x || cell.y >= size.y) {
		return nullptr;
	}
	
	// Every slot of a big item holds it, so that the steps and the frame treat the item as one
	if(panel == Panel_Bag) {
		return entities.player()->inventory->get(Vec3s(cell, g_playerInventoryHud.currentBag())).entity;
	}
	Entity * container = g_secondaryInventoryHud.container();
	return container ? container->inventory->get(Vec3s(cell, 0)).entity : nullptr;
}

Rectf DualInventoryCursor::frameRect() const {
	
	const Entity * io = entityAt(m_panel, m_cell);
	if(io && (io->ioflags & IO_ITEM)) {
		const Vec3s & pos = io->_itemdata->m_inventoryPos;
		const Rectf first = panelCellRect(m_panel, Vec2s(pos.x, pos.y));
		const Rectf last = panelCellRect(m_panel, Vec2s(pos.x + io->m_inventorySize.x - 1,
		                                                 pos.y + io->m_inventorySize.y - 1));
		return Rectf(first.left, first.top, last.right, last.bottom);
	}
	
	return panelCellRect(m_panel, m_cell);
}

void DualInventoryCursor::validate() {
	
	if(m_panel == Panel_Secondary && !g_secondaryInventoryHud.container()) {
		m_panel = Panel_Bag;
	}
	if(m_panel == Panel_Bag && !isBagNavigable() && g_secondaryInventoryHud.container()) {
		m_panel = Panel_Secondary;
	}
	
	const Vec2s size = panelSize(m_panel);
	m_cell = glm::clamp(m_cell, Vec2s(0), glm::max(size - Vec2s(1), Vec2s(0)));
}

s16 DualInventoryCursor::nearestColumn(Panel panel, float x) {
	
	s16 best = 0;
	float bestDistance = std::numeric_limits<float>::max();
	for(s16 column = 0; column < panelSize(panel).x; column++) {
		const float distance = glm::abs(panelCellRect(panel, Vec2s(column, 0)).center().x - x);
		if(distance < bestDistance) {
			best = column;
			bestDistance = distance;
		}
	}
	
	return best;
}

void DualInventoryCursor::step(Vec2s direction) {
	
	const Entity * start = entityAt(m_panel, m_cell);
	const Vec2s size = panelSize(m_panel);
	
	Vec2s cell = m_cell;
	while(true) {
		
		cell += direction;
		
		if(cell.x < 0 || cell.y < 0 || cell.x >= size.x || cell.y >= size.y) {
			
			// Past the edge: the shared edge of the panel above the bag leads to the other one, the side edges of the bag
			// flip the bags, the other edges stop the frame
			const float x = panelCellRect(m_panel, m_cell).center().x;
			if(direction.y > 0 && m_panel == Panel_Secondary && isBagNavigable()) {
				m_panel = Panel_Bag;
				m_cell = Vec2s(nearestColumn(Panel_Bag, x), 0);
			} else if(direction.y < 0 && m_panel == Panel_Bag && panelSize(Panel_Secondary).y > 0) {
				const s16 column = nearestColumn(Panel_Secondary, x);
				m_panel = Panel_Secondary;
				m_cell = Vec2s(column, s16(panelSize(Panel_Secondary).y - 1));
			} else if(direction.x < 0 && m_panel == Panel_Bag && g_playerInventoryHud.currentBag() > 0) {
				g_playerInventoryHud.previousBag();
				m_cell.x = s16(size.x - 1);
			} else if(direction.x > 0 && m_panel == Panel_Bag
			          && size_t(g_playerInventoryHud.currentBag()) + 1 < entities.player()->inventory->bags()) {
				g_playerInventoryHud.nextBag();
				m_cell.x = 0;
			} else {
				m_cell = Vec2s((cell.x + size.x) % size.x, (cell.y + size.y) % size.y);
			}
			
			return;
		}
		
		// Cells of the same item are skipped, a step always leaves it
		if(!start || entityAt(m_panel, cell) != start) {
			break;
		}
		
	}
	
	m_cell = cell;
}

bool DualInventoryCursor::putDraggedEntity(Panel panel, Vec2s cell) {
	
	if(!g_draggedEntity || !(g_draggedEntity->ioflags & IO_ITEM)) {
		// Only items go into inventories (B also takes a crate of the world into hand)
		return false;
	}
	
	if(panel == Panel_Bag) {
		return insertIntoInventoryAt(g_draggedEntity, entities.player(), g_playerInventoryHud.currentBag(), Vec2f(cell),
		                             g_draggedItemPreviousPosition);
	}
	
	g_secondaryInventoryHud.dropEntityAt(Vec2f(cell));
	return !g_draggedEntity;
}

bool DualInventoryCursor::isShown() const {
	// A closed or changed secondary inventory resets the frame on the next navigate(): until then it is not shown
	return m_shown && g_secondaryInventoryHud.container() == m_container;
}

Entity * DualInventoryCursor::framedItem() const {

	if(!m_shown || g_secondaryInventoryHud.container() != m_container
	   || (m_panel == Panel_Bag && !isBagNavigable())
	   || (m_panel == Panel_Secondary && !m_container)) {
		return nullptr;
	}

	return (m_panel == Panel_Bag) ? g_playerInventoryHud.getObjAtCell(m_cell)
	                              : g_secondaryInventoryHud.getObjAtCell(m_cell);
}

bool DualInventoryCursor::transferFramed() {
	
	Entity * io = framedItem();
	if(!io || !g_secondaryInventoryHud.container()) {
		return false;
	}
	
	const bool moved = (m_panel == Panel_Secondary) ? g_secondaryInventoryHud.takeItem(io)
	                                                : g_secondaryInventoryHud.putItem(io);
	if(!moved) {
		// No room, no money, a shop that does not deal in it: the faint sound of the pick all button
		ARX_SOUND_PlayInterface(g_snd.INVSTD, 0.1f);
	}
	return moved;
}

void DualInventoryCursor::accept() {
	
	if(g_draggedEntity) {
		putDraggedEntity(m_panel, m_cell);
		return;
	}
	
	Entity * io = (m_panel == Panel_Bag) ? g_playerInventoryHud.getObjAtCell(m_cell)
	                                     : g_secondaryInventoryHud.getObjAtCell(m_cell);
	
	if(COMBINE || COMBINEGOLD) {
		// The selected item is applied to the item under the frame, as a tap on it does
		applyDualCombine(io, false);
		return;
	}
	
	if(!io || !(io->ioflags & IO_ITEM)) {
		return;
	}
	
	// Into hand as with a drag of the stylus: a stack gives one item unless Y (stealth) is held, a shop asks its price
	if(m_panel == Panel_Bag) {
		g_playerInventoryHud.dragEntity(io);
	} else {
		g_secondaryInventoryHud.dragEntity(io);
	}
	
	if(g_draggedEntity) {
		// The icon in hand is drawn at the frame, a later touch drops it at the finger
		g_draggedIconOffset = Vec2f(0.f);
		ARX_PLAYER_Remove_Invisibility();
	}
}

void DualInventoryCursor::back() {
	
	if(COMBINE || COMBINEGOLD) {
		applyDualCombine(nullptr, false); // ends the selection
		return;
	}
	
	if(g_draggedEntity && (g_draggedEntity->ioflags & IO_ITEM)) {
		// Back where it was taken from. An item bought in a shop stays bought: it goes into the bag, B sells nothing.
		const InventoryPos previous = g_draggedItemPreviousPosition;
		Entity * secondary = g_secondaryInventoryHud.container();
		const bool fromShop = secondary && previous.container == secondary && (secondary->ioflags & IO_SHOP);
		if(previous.container && previous.container == secondary && !fromShop) {
			if(putDraggedEntity(Panel_Secondary, Vec2s(previous.x, previous.y))) {
				return;
			}
		} else if(previous.container == entities.player() || fromShop) {
			if(entities.player()->inventory->insert(g_draggedEntity, fromShop ? InventoryPos() : previous)) {
				ARX_SOUND_PlayInterface(g_snd.INVSTD);
				return;
			}
		}
		// Taken from the world or no room left: it stays in hand, the inventory closes as without it
	}
	
	if(!g_secondaryInventoryHud.container()) {
		// The bag alone closes nothing: B puts the frame away, A and B act in the world again
		m_shown = false;
		return;
	}
	
	ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
	g_secondaryInventoryHud.close();
}

void DualInventoryCursor::navigate(const MenuNavigation & nav) {
	
	Entity * container = g_secondaryInventoryHud.container();
	if(container != m_container) {
		// Another inventory opened or it closed: the frame starts over, in that inventory or else in the bag
		m_container = container;
		m_panel = container ? Panel_Secondary : Panel_Bag;
		m_cell = Vec2s(0);
		m_shown = false;
	}
	
	if(!container && !isBagNavigable()) {
		m_shown = false;
		return;
	}
	
	validate();
	
	if(nav.back) {
		back();
		return;
	}
	
	if(!nav.direction() && !nav.accept) {
		return;
	}
	
	if(!m_shown) {
		// The first button only shows where the frame is
		m_shown = true;
		return;
	}
	
	if(nav.up) {
		step(Vec2s(0, -1));
	}
	if(nav.down) {
		step(Vec2s(0, 1));
	}
	if(nav.left) {
		step(Vec2s(-1, 0));
	}
	if(nav.right) {
		step(Vec2s(1, 0));
	}
	
	if(nav.accept) {
		accept();
	}
	
}

void DualInventoryCursor::draw() {
	
	if(!m_shown || !isDualButtonCursorActive() || g_secondaryInventoryHud.container() != m_container
	   || (!m_container && !isBagNavigable())) {
		return;
	}
	
	validate();
	
	const Rectf rect = frameRect();
	drawDualFrame(rect, DualCursorColor, 3.f);
	
	// The item in hand rides on the frame, a little offset so that the item under it stays visible
	if(g_draggedEntity && g_draggedEntity->m_icon && !(g_draggedEntity->ioflags & IO_MOVABLE)) {
		TextureContainer * tc = g_draggedEntity->m_icon;
		const float scale = g_hudRoot.getScale();
		const Vec2f pos = rect.topLeft() + Vec2f(8.f, 8.f);
		EERIEDrawBitmap(Rectf(pos, float(tc->m_size.x) * scale, float(tc->m_size.y) * scale), 0.001f, tc,
		                Color::gray(0.8f));
	}
	
}
