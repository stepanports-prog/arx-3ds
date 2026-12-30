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

#ifndef ARX_GUI_BOOK_BOOK_H
#define ARX_GUI_BOOK_BOOK_H

#include <string>

#include "graphics/Color.h"
#include "gui/Menu.h"
#include "gui/Note.h"

struct MenuNavigation;
class TextureContainer;


enum ARX_INTERFACE_BOOK_MODE
{
	BOOKMODE_STATS = 0,
	BOOKMODE_SPELLS,
	BOOKMODE_MINIMAP,
	BOOKMODE_QUESTS,
	//! Dual screen only: the creatures met (decisions/0028-bestiary.md)
	BOOKMODE_BESTIARY
};

class PlayerBookPage {
	
public:
	
	void playReleaseSound();
	void playErrorSound();
	void manageLeftTabs(long tabNum, long & activeTab);
	
private:
	
	static const Vec2f m_activeTabOffsets[10];
	static const Vec2f m_tabOffsets[10];
	
	void drawTab(long tabNum);
	void drawActiveTab(long tabNum);
	void checkTabClick(long tabNum, long & activeTab);
	
};

static const size_t MAX_FLYOVER = 32;

class StatsPage : public PlayerBookPage {
public:
	void loadStrings();
	
	void manage();
	void manageNewQuest();
	//! Dual screen: the middle of the left page turns between its values and the modifiers
	void navigateDualPage(int direction);
private:
	void manageStats();
	void RenderBookPlayerCharacter();
	bool CheckAttributeClick(Vec2f pos, float * val, TextureContainer * tc);
	bool CheckSkillClick(Vec2f pos, float * val, TextureContainer * tc, float oldval);
	Color attributeModToColor(float modValue);
	
	std::string flyover[MAX_FLYOVER];
};

class SpellsPage : public PlayerBookPage {
	
public:
	
	SpellsPage();
	void manage();
	//! Dual screen on the console: the next (1) or previous (-1) tab of a spell level the player has
	void navigateTabs(int direction);

private:
	
	long m_currentTab;
	
	void drawLeftTabs();
	void drawSpells() const;
	
};

class MapPage : public PlayerBookPage {
	
public:
	
	MapPage();
	void manage();
	void setMapLevel(long level);
	//! Dual screen on the console: the map of the next (1) or previous (-1) level tab
	void navigateTabs(int direction);
	
private:
	
	long m_currentLevel;
	
	void drawLeftTabs();
	void drawMaps() const;
	
};

class QuestBookPage : public PlayerBookPage {
public:
	void manage();
	void clear();
	//! Dual screen on the console: the next (1) or previous (-1) two pages, as the page corners do
	void navigatePages(int direction);
private:
	Note m_questBook;
};

/*!
 * Dual screen (owner decision 20.10, decisions/0028-bestiary.md): one creature met per spread, its model on the left
 * page and its stats with the modifiers of the difficulty on the right one; up and down turn to the next and previous.
 */
class BestiaryPage : public PlayerBookPage {
public:
	BestiaryPage();
	void manage();
	//! The next (1) or previous (-1) creature
	void navigate(int direction);
	//! Frees the model of the shown creature (its textures may go with the level), loaded again when shown
	void releaseModel();
private:
	size_t m_current;
};

class PlayerBook {
	
public:
	
	StatsPage stats;
	SpellsPage spells;
	MapPage map;
	QuestBookPage questBook;
	BestiaryPage bestiary;

	ARX_INTERFACE_BOOK_MODE m_currentPage;

	PlayerBook();
	void update();
	void manage();
	void openPage(ARX_INTERFACE_BOOK_MODE newPage, bool toggle = false);
	void openNextPage();
	void openPrevPage();
	ARX_INTERFACE_BOOK_MODE currentPage() const { return m_currentPage; }
	void forcePage(ARX_INTERFACE_BOOK_MODE page);
	void open();
	void close();
	void toggle();
	
	void clearJournal();

	float getScale();
	const Rectf & getArea();

	/*!
	 * Dual screen on the console: the D-Pad over the open book (Interface.cpp, owner decision 19.10). Left and right
	 * turn to the previous and next page (the bookmarks), up and down turn the tabs of the spell and map pages and the
	 * pages of the quest book, B closes the book.
	 */
	void navigate(const MenuNavigation & nav);

private:

	Vec2f lastRatio;
	float lastHudScale;
	float lastScaleSetting;
	MenuMode lastMenuMode;

	//! Where the bookmark of a page is drawn and hit (larger in the dual layout)
	Rectf bookmarkRect(ARX_INTERFACE_BOOK_MODE page, const TextureContainer * tc) const;

	bool canOpenPage(ARX_INTERFACE_BOOK_MODE page) const;
	ARX_INTERFACE_BOOK_MODE nextPage();
	ARX_INTERFACE_BOOK_MODE prevPage();
	void onClosePage();
	void manageTopTabs();
	
	bool needsUpdate();
	void updateRect();
	void updateScale();
	
};

extern PlayerBook g_playerBook;

/*!
 * Dual screen (owner decision 19.10: "текст подсказок … перенеси на первый дисплей"): the descriptions of the character
 * sheet, the spells and the character creation buttons are shown at the bottom of the top screen on a dark plate
 * instead of the top of the touch screen. The last item touched keeps its hint until another one is touched.
 */
void setDualTopScreenHint(std::string text, Color color);
/*!
 * Dual screen (owner decision 20.10): a second line under the hint of setDualTopScreenHint, in its own colour, with the
 * coin of the purse after it if coin is set (the price of an item in a shop); setDualTopScreenHint removes it
 */
void setDualTopScreenHintPrice(std::string text, Color color, bool coin);
//! Removes the hint of setDualTopScreenHint
void clearDualTopScreenHint();
//! Draws the hint of setDualTopScreenHint on the top screen (call with the 640x480 canvas set up)
void drawDualTopScreenHint();
//! The canvas y of the top of the plate drawn by drawDualTopScreenHint this frame (its bottom margin without a hint)
float dualTopScreenHintTop();

#endif // ARX_GUI_BOOK_BOOK_H
