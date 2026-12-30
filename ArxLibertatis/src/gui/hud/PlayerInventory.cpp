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
#include "gui/hud/PlayerInventory.h"

#include <cmath>

#include "core/Application.h"
#include "core/Config.h"
#include "core/Core.h"
#include "core/GameTime.h"
#include "game/EntityManager.h"
#include "game/Item.h"
#include "game/Player.h"
#include "graphics/Draw.h"
#include "graphics/data/TextureContainer.h"
#include "gui/Cursor.h"
#include "gui/Dragging.h"
#include "gui/Hud.h"
#include "gui/Interface.h"
#include "input/Input.h"
#include "scene/GameSound.h"
#include "scene/Interactive.h"
#include "util/Cast.h"


bool bInventorySwitch = false;
float fDecPulse;

extern PlayerInterfaceFlags lOldInterface;

// Dual layout: the bag panel ends this far above the bottom edge of the canvas
static constexpr float DualBagBottomMargin = 8.f;
// Dual layout: one indicator square per bag slot, in a column under the bag arrows
static constexpr size_t DualBagSlots = 3;
static constexpr float DualIndicatorSize = 8.f;
static constexpr float DualIndicatorGap = 2.f;

//! Draws an untextured, filled rectangle
static void drawFilledRect(const Rectf & rect, Color color) {
	
	Rectf r = rect;
	r.move(-.5f, -.5f);
	
	ColorRGBA col = color.toRGBA();
	TexturedVertex v[4];
	v[0] = TexturedVertex(Vec3f(r.topLeft(), 0.001f), 1.f, col, Vec2f(0.f));
	v[1] = TexturedVertex(Vec3f(r.topRight(), 0.001f), 1.f, col, Vec2f(0.f));
	v[2] = TexturedVertex(Vec3f(r.bottomRight(), 0.001f), 1.f, col, Vec2f(0.f));
	v[3] = TexturedVertex(Vec3f(r.bottomLeft(), 0.001f), 1.f, col, Vec2f(0.f));
	
	GRenderer->ResetTexture(0);
	EERIEDRAWPRIM(Renderer::TriangleFan, v, 4);
}

void PlayerInventoryHud::init() {
	m_heroInventory = TextureContainer::LoadUI("graph/interface/inventory/hero_inventory");
	m_heroInventoryLink = TextureContainer::LoadUI("graph/interface/inventory/hero_inventory_link");
	m_heroInventoryUp = TextureContainer::LoadUI("graph/interface/inventory/scroll_up");
	m_heroInventoryDown = TextureContainer::LoadUI("graph/interface/inventory/scroll_down");
	arx_assert(m_heroInventory);
	arx_assert(m_heroInventoryLink);
	arx_assert(m_heroInventoryUp);
	arx_assert(m_heroInventoryDown);
	
	m_slotSize = Vec2f(32, 32);
	m_slotSpacing = Vec2f(7, 6);
	
	m_bagSize = Vec2f(562, 121);
	
	m_isClosing = false;
	m_inventoryY = hiddenOffset(false);
}


Vec2f PlayerInventoryHud::anchorPosition() const {
	
	if(g_dualScreenLayout) {
		// The bag block sits at the bottom of the canvas, the bag panel ends 8 units above the bottom edge
		// (the all-bags view stacks its bags upwards from the same anchor)
		const float scale = layoutScale();
		const float panelBottom = float(g_size.height()) - DualBagBottomMargin * scale;
		return Vec2f(0.f, panelBottom - m_bagSize.y * scale + 5.f * scale + m_inventoryY * scale);
	}
	
	return Vec2f(g_size.center().x - (320 * layoutScale()) + (35 * layoutScale()) ,
	g_size.height() - (101 * layoutScale()) + (m_inventoryY * layoutScale()));
}

//! Dual layout: canvas y of the top of the bag panel, including the slide offset
float PlayerInventoryHud::dualBagTop() const {
	return anchorPosition().y - 5.f * layoutScale();
}

bool PlayerInventoryHud::isDualHiddenForMagic() {
	// Owner decision: «инвентарь тоже скрывается, если режим магии». The bag also slides down meanwhile (doingmagic,
	// see update()), so it slides back up when the rune mode ends
	return g_dualScreenLayout && (MAGICMODE || magicModeHeld());
}

Rectf PlayerInventoryHud::dualFreeArea(bool bagAtRest) const {
	float bottom = dualBagTop();
	if(bagAtRest) {
		bottom -= float(m_inventoryY) * layoutScale();
	}
	return Rectf(0.f, 0.f, float(g_size.width()), bottom);
}

void PlayerInventoryHud::updateRect() {
	
	Vec2f anchorPos = anchorPosition();
	Vec2f bagSize = m_bagSize * layoutScale();
	
	if(player.Interface & INTER_INVENTORYALL) {
		float bags = float(entities.player()->inventory->bags());
		m_rect = Rectf(anchorPos - Vec2f(0.f, (bags - 1.f) * bagSize.y), bagSize.x, bags * bagSize.y);
	} else {
		m_rect = Rectf(anchorPos, bagSize.x, bagSize.y);
	}
	
}

bool PlayerInventoryHud::updateInput() {
	
	Vec2f anchorPos = anchorPosition();
	Vec2f pos = anchorPos + Vec2f((m_bagSize.x * layoutScale()) - ((32 + 3) * layoutScale()), ((g_dualScreenLayout ? 10.f : 22.f) * layoutScale()));
	
	bool bQuitCombine = true;

	if(m_currentBag > 0) {
		
		const Rect mouseTestRect(Vec2i(pos), int(32 * layoutScale()), int(32 * layoutScale()));
		if(mouseTestRect.contains(Vec2i(uiMouse()))) {
			bQuitCombine = false;
		}
		
	}
	
	if(size_t(m_currentBag) < entities.player()->inventory->bags() - 1) {
		
		pos.y += std::floor((g_dualScreenLayout ? 66.f : 37.f) * layoutScale());
		
		const Rect mouseTestRect(Vec2i(pos), int(32 * layoutScale()), int(32 * layoutScale()));
		if(mouseTestRect.contains(Vec2i(uiMouse()))) {
			bQuitCombine = false;
		}
		
	}
	
	return bQuitCombine;
}

void PlayerInventoryHud::updateCombineFlags(Entity * source) {
	
	for(auto slot : entities.player()->inventory->slots()) {
		if(slot.show) {
			updateCombineFlagForEntity(source, slot.entity);
		}
	}
	
}

void PlayerInventoryHud::update() {
	
	const float framedelay = toMsf(g_platformTime.lastFrameDuration());
	
	if(player.Interface & INTER_INVENTORY) {
		
		long t = long(framedelay * 0.2f + 2.0f);
		if((player.Interface & INTER_COMBATMODE) || player.doingmagic >= 2) {
			
			m_inventoryY += t;
			
			if(m_inventoryY > hiddenOffset(false)) {
				m_inventoryY = hiddenOffset(false);
			}
		} else {
			if(m_isClosing) {
				m_inventoryY += t;
				
				if(m_inventoryY > hiddenOffset(false)) {
					m_inventoryY = hiddenOffset(false);
					m_isClosing = false;
					
					player.Interface &= ~INTER_INVENTORY;
					
					if(bInventorySwitch) {
						bInventorySwitch = false;
						ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
						player.Interface |= INTER_INVENTORYALL;
						ARX_INTERFACE_NoteClose();
						m_inventoryY = hiddenOffset(true);
						lOldInterface = INTER_INVENTORYALL;
					}
				}
			} else if(m_inventoryY > 0) {
				m_inventoryY -= t;
				
				if(m_inventoryY < 0) {
					m_inventoryY = 0;
				}
			}
		}
		
	} else if((player.Interface & INTER_INVENTORYALL) || isClosing()) {
		
		float fSpeed = 1.f / 3;
		long t = long((framedelay * fSpeed) + 2.f);
		if((player.Interface & INTER_COMBATMODE) || player.doingmagic >= 2) {
			if(m_inventoryY < hiddenOffset(true)) {
				m_inventoryY += t;
			}
		} else {
			if(m_isClosing) {
				m_inventoryY += t;
				if(m_inventoryY > hiddenOffset(true)) {
					m_isClosing = false;
					if(player.Interface & INTER_INVENTORYALL) {
						player.Interface &= ~INTER_INVENTORYALL;
					}
					lOldInterface = 0;
				}
			} else if(m_inventoryY > 0) {
				m_inventoryY -= t;
				if(m_inventoryY < 0) {
					m_inventoryY = 0;
				}
			}
		}
		
	}
}

void PlayerInventoryHud::CalculateInventoryCoordinates() {
	
	
	Vec2f anchorPos = anchorPosition();
	
	m_arrowsAnchor.x = anchorPos.x + (m_bagSize.x * layoutScale()) - ((32 + 3)  * layoutScale());
	m_arrowsAnchor.y = anchorPos.y + ((g_dualScreenLayout ? 10.f : 22.f) * layoutScale());
}

//! Layout scale of the bag block, the dual layout stretches the bag panel over the full canvas width
float PlayerInventoryHud::layoutScale() const {
	
	if(g_dualScreenLayout && m_bagSize.x > 0.f) {
		return float(g_size.width()) / m_bagSize.x;
	}
	
	return m_scale;
}

//! Returns the m_inventoryY value at which the whole bag block is below the canvas
long PlayerInventoryHud::hiddenOffset(bool allBags) const {
	
	if(!g_dualScreenLayout) {
		return allBags ? long(121 * entities.player()->inventory->bags()) : 110;
	}
	
	// The block is the bag panel, or all bag panels stacked above it, ending DualBagBottomMargin above the canvas bottom
	const float bags = allBags ? float(entities.player()->inventory->bags()) : 1.f;
	return long(std::ceil(DualBagBottomMargin + bags * m_bagSize.y));
}

//! Dual layout: one square per backpack in a column under the bag arrows, the current bag is bright
void PlayerInventoryHud::drawBagIndicators() {
	
	const size_t bags = entities.player()->inventory->bags();
	const float scale = layoutScale();
	const float size = DualIndicatorSize * scale;
	const float pitch = (DualIndicatorSize + DualIndicatorGap) * scale;
	
	// The column sits between the up arrow and the down arrow, centred in the x column of the arrows
	const Vec2f first = m_arrowsAnchor + Vec2f(0.f, 35.f) * scale;
	
	for(size_t i = 0; i < DualBagSlots; i++) {
		
		const Rectf rect = Rectf(Vec2f(first.x + (32.f * scale - size) * 0.5f, first.y + float(i) * pitch), size, size);
		const bool available = i < bags;
		const bool active = size_t(m_currentBag) == i;
		
		Color fill = Color::gray(0.15f);
		if(available) {
			fill = active ? Color::gray(0.8f) : Color::gray(0.4f);
		}
		
		drawFilledRect(rect, fill);
		
		if(available && !active && rect.contains(Vec2f(uiMouse()))) {
			
			cursorSetInteraction();
			
			if(eeMouseUp1()) {
				ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
				setCurrentBag(short(i));
			}
		}
	}
}

//-----------------------------------------------------------------------------
void PlayerInventoryHud::drawBag(size_t bag, Vec2f i) {
	
	fDecPulse += toMsf(g_platformTime.lastFrameDuration()) * 0.5f;
	
	const Vec2f pos = anchorPosition() + i;
	
	{
		Rectf rect = Rectf(pos + Vec2f(0.f, -(5 * layoutScale())), m_bagSize.x * layoutScale(), m_bagSize.y * layoutScale());
		EERIEDrawBitmap(rect, 0.001f, m_heroInventory, Color::white);
	}
	
	for(auto slot : entities.player()->inventory->slotsInBag(bag)) {
		
		Entity * io = slot.entity;
		if(!io || !slot.show) {
			continue;
		}
		
		TextureContainer * tc = io->m_icon;
		TextureContainer * tc2 = nullptr;
		
		if(NeedHalo(io)) {
			tc2 = io->m_icon->getHalo();
		}
		
		if(!tc) {
			continue;
		}
		
		const Vec2f p = pos + Vec2f(slot) * (m_slotSize * layoutScale()) + (m_slotSpacing * layoutScale());
		
		Color color = arrowItemColor(*io);
		
		Rectf rect(p, tc->m_size.x * layoutScale(), tc->m_size.y * layoutScale());
		
		if(tc2) {
			ARX_INTERFACE_HALO_Render(io->halo.color, io->halo.flags, tc2, p, Vec2f(layoutScale()));
		}
		
		EERIEDrawBitmap(rect, 0.001f, tc, color);
		
		Color overlayColor = Color::black;
		
		if(io == FlyingOverIO)
			overlayColor = Color::white;
		else if(io->ioflags & IO_CAN_COMBINE)
			overlayColor = Color::gray(glm::abs(glm::cos(glm::radians(fDecPulse))));
		
		
		if(overlayColor != Color::black) {
			UseRenderState state(render2D().blendAdditive());
			EERIEDrawBitmap(rect, 0.001f, tc, overlayColor);
		}

		drawArrowCoatingBadge(*io, rect, layoutScale());
		if(COMBINE && COMBINE != io) drawArrowCombineHint(*COMBINE, *io, rect, layoutScale());

		// Dual screen: the item selected to be applied to another one (L + Y, see Interface.cpp) is framed
		if(g_dualScreenLayout && io == COMBINE) {
			drawDualFrame(rect, DualSelectedItemColor, 3.f);
		}

		if((io->ioflags & IO_ITEM) && io->_itemdata->count != 1) {
			ARX_INTERFACE_DrawNumber(rect.topRight(), io->_itemdata->count, Color::white, layoutScale());
		} else if(g_dualScreenLayout && io->className() == "arrows") {
			// Dual screen: quivers add up their arrows (up to 999, Inventory.cpp), the count of arrows is shown
			ARX_INTERFACE_DrawNumber(rect.topRight(), long(io->durability), Color::white, layoutScale());
		}
		
	}
	
}

void PlayerInventoryHud::draw() {

	if(isDualHiddenForMagic()) {
		return;
	}

	if(player.Interface & INTER_INVENTORY) {
		
		arx_assert(entities.player()->inventory->bags() > 0);
		
		drawBag(m_currentBag, Vec2f(0.f));
		
		CalculateInventoryCoordinates();
		
		if(g_dualScreenLayout) {
			drawBagIndicators();
		}
		
		// Dual screen: both bag arrows are always drawn beside the bag (owner: arrows to flip the bags), dimmed
		// and inert while there is no bag in that direction
		const Color inertArrow = Color::gray(0.35f);

		const bool hasPreviousBag = m_currentBag > 0;
		if(hasPreviousBag || g_dualScreenLayout) {
			Rectf rect = Rectf(m_arrowsAnchor, 32.f * layoutScale(), 32.f * layoutScale());

			EERIEDrawBitmap(rect, 0.001f, m_heroInventoryUp, hasPreviousBag ? Color::white : inertArrow);

			if(hasPreviousBag && rect.contains(Vec2f(uiMouse()))) {
				
				cursorSetInteraction();
				
				UseRenderState state(render2D().blendAdditive());
				EERIEDrawBitmap(rect, 0.001f, m_heroInventoryUp, Color::white);
				
				cursorSetInteraction();
				
				if(eeMouseUp1()) {
					previousBag();
				}
			}
		}
		
		const bool hasNextBag = size_t(m_currentBag) < entities.player()->inventory->bags() - 1;
		if(hasNextBag || g_dualScreenLayout) {

			Rectf rect = Rectf(m_arrowsAnchor + Vec2f(0.f, g_dualScreenLayout ? 66.f : 32.f + 5.f) * layoutScale(), 32.f * layoutScale(), 32.f * layoutScale());

			EERIEDrawBitmap(rect, 0.001f, m_heroInventoryDown, hasNextBag ? Color::white : inertArrow);

			if(hasNextBag && rect.contains(Vec2f(uiMouse()))) {
				
				UseRenderState state(render2D().blendAdditive());
				EERIEDrawBitmap(rect, 0.001f, m_heroInventoryDown, Color::white);
				
				cursorSetInteraction();
				
				if(eeMouseUp1()) {
					nextBag();
				}
			}
			
		}
		
	} else if((player.Interface & INTER_INVENTORYALL) || m_isClosing) {
		
		Vec2f anchorPos = anchorPosition();
		
		// TODO see about these coords, might be calculated once only
		const float bagStart = std::floor(float(entities.player()->inventory->bags() - 1) * (-121.f * layoutScale()));
		const float bagOffsetY = std::floor(121 * layoutScale());
		
		float offsetY = bagStart + bagOffsetY;
		float posx = std::floor(anchorPos.x);
		float posy = std::floor(anchorPos.y + ((-3.f + 25 - 32) * layoutScale()));
		
		for(size_t i = 0; i < entities.player()->inventory->bags(); i++) {
			
			float linkPosY = posy + offsetY;
			Vec2f pos1 = Vec2f(posx + (45 * layoutScale()), linkPosY);
			Vec2f pos2 = Vec2f(posx + (m_bagSize.x * layoutScale()) * 0.5f + (-16.f * layoutScale()), linkPosY);
			Vec2f pos3 = Vec2f(posx + (m_bagSize.x * layoutScale()) + (-77.f * layoutScale()), linkPosY);
			
			TextureContainer * tex = m_heroInventoryLink;
			Vec2f texSize = Vec2f(tex->m_size) * layoutScale();
			
			EERIEDrawBitmap(Rectf(pos1, texSize.x, texSize.y), 0.001f, tex, Color::white);
			EERIEDrawBitmap(Rectf(pos2, texSize.x, texSize.y), 0.001f, tex, Color::white);
			EERIEDrawBitmap(Rectf(pos3, texSize.x, texSize.y), 0.001f, tex, Color::white);
			
			offsetY += bagOffsetY;
		}
		
		offsetY = bagStart;
		
		for(size_t i = 0; i < entities.player()->inventory->bags(); i++) {
			drawBag(i, Vec2f(0, offsetY));
			offsetY += bagOffsetY;
		}
		
	}
	
}

void PlayerInventoryHud::nextBag() {
	
	size_t bags = entities.player()->inventory->bags();
	arx_assert(bags > 0);
	if((player.Interface & INTER_INVENTORY) && size_t(m_currentBag) < bags - 1) {
		ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
		m_currentBag++;
	}
	
}

void PlayerInventoryHud::previousBag() {
	
	arx_assert(entities.player()->inventory->bags() > 0);
	if((player.Interface & INTER_INVENTORY) && m_currentBag > 0) {
		ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
		m_currentBag--;
	}
	
}

PlayerInventoryHud g_playerInventoryHud;

bool PlayerInventoryHud::InPlayerInventoryBag(const Vec2s & pos) {
	
	if(pos.x >= 0 && pos.y >= 0) {
		Vec2s t(s16(pos.x / (32 * layoutScale())), s16((pos.y + 5 * layoutScale()) / (32 * layoutScale())));
		Vec2s size = entities.player()->inventory->size();
		if(t.x >= 0 && t.x <= size.x && t.y >= 0 && t.y <= size.y) {
			return true;
		}
	}
	
	return false;
}

/*!
 * \brief Returns true if xx,yy is a position in player inventory
 */
bool PlayerInventoryHud::containsPos(const Vec2s & pos) {

	if(isDualHiddenForMagic()) {
		return false;
	}

	Vec2f anchorPos = anchorPosition();

	Vec2s iPos = Vec2s(anchorPos);

	if(player.Interface & INTER_INVENTORY) {
		Vec2s t = pos - iPos;
		
		return InPlayerInventoryBag(t);
	}
	
	if(player.Interface & INTER_INVENTORYALL) {
		
		Vec3s size = entities.player()->inventory->size();
		float fBag = (size.z - 1) * (-121 * layoutScale());
		
		s16 iY = util::to<s16>(fBag);
		
		if(   pos.x >= iPos.x
		   && pos.x <= iPos.x + size.x * (32 * layoutScale())
		   && pos.y >= iPos.y + iY
		   && pos.y <= g_size.height()
		) {
			return true;
		}
		
		for(size_t i = 0; i < size_t(size.z); i++) {
			Vec2s t = pos - iPos;
			t.y -= iY;
			
			if(InPlayerInventoryBag(t))
				return true;
			
			float fRatio = (121 * layoutScale());
			
			iY = util::to<s16>(iY + fRatio);
			
		}
		
	}
	
	return false;
}

Entity * PlayerInventoryHud::getObj(const Vec2s & pos) {

	if(isDualHiddenForMagic()) {
		return nullptr;
	}

	Vec2f anchorPos = anchorPosition();
	
	Vec2i iPos = Vec2i(anchorPos);
	
	Vec3s size = entities.player()->inventory->size();
	
	if(player.Interface & INTER_INVENTORY) {
		
		s16 tx = pos.x - iPos.x;
		s16 ty = pos.y - iPos.y;
		if(tx >= 0 && ty >= 0) {
			tx = util::to<s16>((tx - 6 * layoutScale()) / (32 * layoutScale()));
			ty = util::to<s16>((ty - 5 * layoutScale()) / (32 * layoutScale()));
			if(tx >= 0 && tx < size.x && ty >= 0 && ty < size.y) {
				Entity * result = entities.player()->inventory->get(Vec3s(tx, ty, m_currentBag)).entity;
				if(result && (result->gameFlags & GFLAG_INTERACTIVITY)) {
					return result;
				}
			}
			return nullptr;
		}
		
	} else if(player.Interface & INTER_INVENTORYALL) {
		
		float fBag = (size.z - 1) * (-121 * layoutScale());
		
		s32 iY = util::to<s32>(fBag);
		
		for(size_t bag = 0; bag < size_t(size.z); bag++) {
			
			long tx = pos.x - iPos.x;
			long ty = pos.y - iPos.y - iY;
			tx = util::to<long>((tx - 6 * layoutScale()) / (32 * layoutScale()));
			ty = util::to<long>((ty - 5 * layoutScale()) / (32 * layoutScale()));
			
			if(tx >= 0 && tx < size.x && ty >= 0 && ty < size.y) {
				Entity * result = entities.player()->inventory->get(Vec3s(tx, ty, bag)).entity;
				if(result && (result->gameFlags & GFLAG_INTERACTIVITY)) {
					return result;
				}
				return nullptr;
			}
			
			iY += util::to<s32>((121 * layoutScale()));
			
		}
	}
	
	return nullptr;
}

Rectf PlayerInventoryHud::dualSlotRect(Vec2s cell) const {
	// Where drawBag() draws the item of the slot
	const float scale = layoutScale();
	const Vec2f pos = anchorPosition() + Vec2f(cell) * (m_slotSize * scale) + m_slotSpacing * scale;
	return Rectf(pos, m_slotSize.x * scale, m_slotSize.y * scale);
}

Entity * PlayerInventoryHud::getObjAtCell(Vec2s cell) const {

	const Vec3s size = entities.player()->inventory->size();
	if(!(player.Interface & INTER_INVENTORY) || cell.x < 0 || cell.y < 0 || cell.x >= size.x || cell.y >= size.y) {
		return nullptr;
	}

	Entity * result = entities.player()->inventory->get(Vec3s(cell, m_currentBag)).entity;
	if(result && (result->gameFlags & GFLAG_INTERACTIVITY)) {
		return result;
	}

	return nullptr;
}

void PlayerInventoryHud::dropEntity() {

	if(!(player.Interface & INTER_INVENTORY) && !(player.Interface & INTER_INVENTORYALL)) {
		return;
	}
	
	if(m_inventoryY != 0) {
		return;
	}
	
	// The dragged icon offset is in UI canvas units, see dragEntity()
	Vec2s mouse = uiMouse() + Vec2s(g_draggedIconOffset);
	
	if(!g_playerInventoryHud.containsPos(mouse)) {
		return;
	}
	
	// If inventories overlap entity might have been dropped alreadry
	if(!g_draggedEntity) {
		return;
	}
	
	Vec2s anchor = Vec2s(g_playerInventoryHud.anchorPosition());
	
	// In the single bag view only the bag itself is a drop target, anything else keeps the item in hand
	if(g_dualScreenLayout && !(player.Interface & INTER_INVENTORYALL) && !InPlayerInventoryBag(mouse - anchor)) {
		return;
	}

	s16 itemPitch = s16(32.f * layoutScale());
	
	int bag = m_currentBag;
	Vec2f pos = Vec2f(mouse - anchor) / float(itemPitch);
	if(player.Interface & INTER_INVENTORYALL) {
		s16 bagPitch = s16(121.f * layoutScale());
		s16 topAnchor = anchor.y - s16(entities.player()->inventory->bags() - 1) * bagPitch
		                - g_draggedEntity->m_inventorySize.y * itemPitch / 2;
		bag = glm::clamp((mouse.y - topAnchor) / bagPitch, 0, int(entities.player()->inventory->bags() - 1));
		pos = Vec2f(mouse - (anchor - Vec2s(0, (entities.player()->inventory->bags() - 1 - bag) * bagPitch)));
		pos /= float(itemPitch);
	}
	
	insertIntoInventoryAt(g_draggedEntity, entities.player(), bag, pos, g_draggedItemPreviousPosition);
	
}

void PlayerInventoryHud::dragEntity(Entity * io) {
	
	arx_assert(io->ioflags & IO_ITEM);
	
	InventoryPos pos = locateInInventories(io);
	arx_assert(pos.container == entities.player());
	Vec2s anchor = Vec2s(g_playerInventoryHud.anchorPosition()) + Vec2s(m_slotSpacing * layoutScale());
	s16 itemPitch = s16(32.f * layoutScale());
	if(player.Interface & INTER_INVENTORYALL) {
		s16 bagPitch = s16(121.f * layoutScale());
		anchor.y -= s16(entities.player()->inventory->bags() - 1 - pos.bag) * bagPitch;
	}
	// Dual-screen: past the bottom screen, use the drag start point or the offset would be huge
	const Vec2s dragUi = (!g_dualScreenLayout || uiMouse().x >= 0) ? uiMouse() : windowToUi(g_dragStartPos);
	Vec2f offset(anchor + Vec2s(pos.x, pos.y) * itemPitch - dragUi);
	
	ARX_SOUND_PlayInterface(g_snd.INVSTD);
	
	// Take only one item from stacks unless requested otherwise
	if(io->_itemdata->count > 1 && !GInput->actionPressed(CONTROLS_CUST_STEALTHMODE)) {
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

void PlayerInventoryHud::close() {
	m_isClosing = true;
}

bool PlayerInventoryHud::isClosing() const {
	return m_isClosing;
}

void PlayerInventoryHud::resetPos() {
	if(player.Interface & INTER_INVENTORY) {
		m_inventoryY = hiddenOffset(false);
	} else if(player.Interface & INTER_INVENTORYALL) {
		m_inventoryY = hiddenOffset(true);
	}
}

void PlayerInventoryHud::hideNow() {
	m_isClosing = false;
	// A pending bag switch or default reopen must not fire after the book closes
	bInventorySwitch = false;
	lOldInterface = 0;
	resetPos();
}

void PlayerInventoryHud::setCurrentBag(short bag) {
	if(size_t(bag) < entities.player()->inventory->bags()) {
		m_currentBag = bag;
	}
}

bool PlayerInventoryHud::isSlotVisible(InventoryPos pos) const noexcept {
	
	if(pos.container != entities.player()) {
		// Slot is not in the player inventory
		return false;
	}
	
	if(player.Interface & INTER_INVENTORYALL) {
		return true;
	}
	
	if((player.Interface & INTER_INVENTORY) && m_currentBag == pos.bag) {
		return true;
	}
	
	return false;
}
