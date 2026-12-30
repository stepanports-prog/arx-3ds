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

#ifndef ARX_GUI_HUD_SECONDARYINVENTORY_H
#define ARX_GUI_HUD_SECONDARYINVENTORY_H

#include <string>

#include "game/Inventory.h"
#include "graphics/Color.h"
#include "gui/hud/HudCommon.h"
#include "math/Vector.h"

class Entity;
class TextureContainer;
struct MenuNavigation;


class SecondaryInventoryPickAllHudIcon : public HudIconBase {
	
	Vec2f m_size;
	
public:
	
	SecondaryInventoryPickAllHudIcon() : m_size(0.f) { }
	
	void init();
	void update(const Rectf & parent);
	void updateInput();
	
};

class SecondaryInventoryCloseHudIcon : public HudIconBase {
	
	Vec2f m_size;
	
public:
	
	SecondaryInventoryCloseHudIcon() : m_size(0.f) { }
	
	void init();
	void update(const Rectf & parent);
	void updateInput();
	
};


class SecondaryInventoryHud : public HudItem {
	
	Vec2f m_size;
	TextureContainer * ingame_inventory;
	TextureContainer * m_canNotSteal;
	TextureContainer * m_defaultBackground;
	
	SecondaryInventoryPickAllHudIcon m_pickAllButton;
	SecondaryInventoryCloseHudIcon m_closeButton;
	
	Entity * m_container;
	bool m_open;
	// Dual layout: the panel is scaled to fit the free area above the bag (see updateRect)
	float m_dualScale;

	Entity * getSecondaryOrStealInvEntity();

	//! Scale of the panel and its cells: the HUD scale, in the dual layout the fitted one
	float panelScale() const noexcept;
	//! Dual layout: canvas position of the top left corner of cell (0, 0)
	Vec2f dualGridOrigin() const noexcept;
	//! Cell of the grid under a canvas point, or nothing (in the PC layout as upstream, with the fade offset)
	bool cellAt(Vec2s pos, Vec2s & cell) const noexcept;
	//! The entity of a cell that can be taken (interactive, not barred by stealing), as getObj
	Entity * takeableAt(Vec2s cell) const noexcept;

public:

	SecondaryInventoryHud()
		: m_size(0.f)
		, ingame_inventory(nullptr)
		, m_canNotSteal(nullptr)
		, m_defaultBackground(nullptr)
		, m_container(nullptr)
		, m_open(false)
		, m_dualScale(1.f)
		, m_fadeDirection(Fade_stable)
		, m_fadePosition(0.f)
	{ }
	
	void init();
	void update();
	void updateRect();
	void updateCombineFlags(Entity * source);
	void draw();
	void drawItemPrice(float scale);
	/*!
	 * Dual screen (owner decision 20.10): the price of an item while a shop is open, for the top screen hint: in the
	 * shop what the player pays (as dragEntity charges), in the bag what the player gets for the stack (as dropEntityAt
	 * pays) or "does not buy". False with no shop open or for an item elsewhere
	 */
	bool dualTradePrice(Entity * item, std::string & text, Color & color, bool & coin) const;
	//! Dual screen (owner decision 20.10): the gold of the player beside the shop panel while trading
	void drawDualShopGold();
	
	void updateInputButtons();
	
	/*!
	 * \brief Returns true if position is in secondary inventory
	 */
	[[nodiscard]] bool containsPos(Vec2s pos) const noexcept;
	[[nodiscard]] Entity * getObj(Vec2s pos) const noexcept;
	
	void dropEntity();
	//! Puts the entity in hand at a cell position (cell units, may be fractional), with the shop rules of dropEntity
	void dropEntityAt(Vec2f pos);
	//! Dual layout: moves an item of the open inventory into the bag at once (a shop sells one, if affordable)
	bool takeItem(Entity * io);
	//! Dual layout: moves an item of the bag into the open inventory at once (a shop buys it, if it deals in it)
	bool putItem(Entity * io);
	void dragEntity(Entity * io);

	//! Dual layout: the panel or its buttons are under this canvas point
	[[nodiscard]] bool isDualTouchTarget(const Vec2f & pos) noexcept;
	//! The open inventory, nullptr if none
	[[nodiscard]] Entity * container() const noexcept { return isOpen() ? m_container : nullptr; }
	//! Grid size of the open inventory, (0, 0) if none
	[[nodiscard]] Vec2s gridSize() const noexcept;
	//! Canvas rectangle of a cell
	[[nodiscard]] Rectf cellRect(Vec2s cell) const noexcept;
	//! The entity in a cell that can be taken (see getObj), nullptr if none
	[[nodiscard]] Entity * getObjAtCell(Vec2s cell) const noexcept { return takeableAt(cell); }

	void open(Entity * container);
	void close();
	
	[[nodiscard]] bool isVisible() const noexcept;
	[[nodiscard]] bool isOpen() const noexcept;
	[[nodiscard]] bool isOpen(const Entity * container) const noexcept;
	
	void clear(const Entity * container);
	
	void updateFader();
	
	void takeAllItems();
	
	bool isSlotVisible(InventoryPos pos);
	
	enum Fade {
		Fade_left = -1,
		Fade_stable = 0,
		Fade_right = 1
	};
	
	Fade m_fadeDirection;
	float m_fadePosition;
	
};

extern SecondaryInventoryHud g_secondaryInventoryHud;

/*!
 * Dual layout on the console (owner decision 19.10: the D-Pad always moves over the inventories): the D-Pad moves a
 * frame over the cells of the bag and of an open secondary inventory (corpse, chest, shop) above it (crossing at the
 * shared edge, flipping bags at the side edges of the bag). A takes the item under the frame into hand, puts the one in
 * hand there or applies the selected one to it, B puts the item in hand back where it was taken from, ends the
 * selection, closes the secondary inventory or, with the bag alone, puts the frame away. Input comes from
 * Input::cursorNavigation (Interface.cpp).
 */
class DualInventoryCursor {

public:

	void navigate(const MenuNavigation & nav);
	void draw();
	//! A touch takes over: the frame is hidden until the next button
	void hide() { m_shown = false; }
	//! The frame is shown, over the inventory it was placed in: A and B are for it, not for the world
	bool isShown() const;
	//! The item under the shown frame that can be taken, nullptr if none
	Entity * framedItem() const;
	//! L + A with a secondary inventory open: the item under the frame goes to the other side (chest <-> bag)
	bool transferFramed();

private:

	enum Panel {
		Panel_Secondary,
		Panel_Bag
	};

	Panel m_panel = Panel_Secondary;
	Vec2s m_cell = Vec2s(0);
	bool m_shown = false;
	//! The inventory the cursor was placed in: another one starts it over
	const Entity * m_container = nullptr;

	static bool isBagNavigable();
	static Vec2s panelSize(Panel panel);
	static Rectf panelCellRect(Panel panel, Vec2s cell);
	static Entity * entityAt(Panel panel, Vec2s cell);
	//! Rectangle of the frame: the whole item in the cell, or the cell
	Rectf frameRect() const;
	void validate();
	void step(Vec2s direction);
	//! Column of the other panel nearest to the canvas x of this cell
	static s16 nearestColumn(Panel panel, float x);
	bool putDraggedEntity(Panel panel, Vec2s cell);
	void accept();
	void back();

};

extern DualInventoryCursor g_dualInventoryCursor;

#endif // ARX_GUI_HUD_SECONDARYINVENTORY_H
