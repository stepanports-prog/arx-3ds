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

#ifndef ARX_GUI_HUD_PLAYERINVENTORY_H
#define ARX_GUI_HUD_PLAYERINVENTORY_H

#include "game/Inventory.h"
#include "gui/hud/HudCommon.h"
#include "math/Vector.h"

class Entity;
class TextureContainer;

extern bool bInventorySwitch;
extern float fDecPulse;

class PlayerInventoryHud : public HudItem {
	
	TextureContainer * m_heroInventory;
	TextureContainer * m_heroInventoryLink;
	TextureContainer * m_heroInventoryUp;
	TextureContainer * m_heroInventoryDown;
	
	Vec2f m_arrowsAnchor;
	
	Vec2f m_slotSize;
	Vec2f m_slotSpacing;
	
	Vec2f m_bagSize;
	
	bool m_isClosing;
	long m_inventoryY;
	short m_currentBag;
	
public:
	
	PlayerInventoryHud()
		: m_heroInventory(nullptr)
		, m_heroInventoryLink(nullptr)
		, m_heroInventoryUp(nullptr)
		, m_heroInventoryDown(nullptr)
		, m_arrowsAnchor(0.f)
		, m_slotSize(0.f)
		, m_slotSpacing(0.f)
		, m_bagSize(0.f)
		, m_isClosing(false)
		, m_inventoryY(0)
		, m_currentBag(0)
	{ }
	
	void init();
	Vec2f anchorPosition() const;
	//! Dual layout: canvas y of the top of the bag panel, including the slide offset
	float dualBagTop() const;
	//! Dual layout: canvas area above the bag panel (rune strokes, the big minimap),
	//! with bagAtRest the fully open bag bounds it, so the area stays put while the bag slides
	Rectf dualFreeArea(bool bagAtRest) const;
	//! Dual layout: in rune mode the bag is neither drawn nor hit, the whole touch screen is for the runes
	static bool isDualHiddenForMagic();
	void update();
	void updateRect();
	bool updateInput();
	void updateCombineFlags(Entity * source);
	void draw();
	
	void nextBag();
	void previousBag();
	void setCurrentBag(short bag);
	
	//! pos is a UI canvas point, see uiMouse()
	bool containsPos(const Vec2s & pos);
	Entity * getObj(const Vec2s & pos);

	//! The bag of the single bag view
	short currentBag() const { return m_currentBag; }
	//! Dual layout, single bag view: canvas rectangle of a slot of the current bag
	Rectf dualSlotRect(Vec2s cell) const;
	//! Single bag view: the entity in a slot of the current bag that can be taken (see getObj), nullptr if none
	Entity * getObjAtCell(Vec2s cell) const;
	
	void dropEntity();
	void dragEntity(Entity * io);
	
	void close();
	bool isClosing() const;
	void resetPos();
	// Hides the bag at once and ends a closing slide, call while the bag flags are still set
	void hideNow();
	
	[[nodiscard]] bool isSlotVisible(InventoryPos pos) const noexcept;
	
private:
	
	void CalculateInventoryCoordinates();
	void drawBag(size_t bag, Vec2f i);
	void drawBagIndicators();
	bool InPlayerInventoryBag(const Vec2s & pos);

	float layoutScale() const;
	long hiddenOffset(bool allBags) const;

};

extern PlayerInventoryHud g_playerInventoryHud;

#endif // ARX_GUI_HUD_PLAYERINVENTORY_H
