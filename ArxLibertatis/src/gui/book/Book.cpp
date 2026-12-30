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

#include "gui/book/Book.h"
#include "game/ArrowTreatmentRules.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <memory>
#include <string_view>
#include <sstream>
#include <tuple>
#include <utility>
#include <vector>

#include "animation/Animation.h"
#include "animation/AnimationRender.h"
#include "core/Application.h"
#include "core/Core.h"
#include "core/PortGameplay.h"
#include "core/GameTime.h"
#include "core/Localisation.h"
#include "game/Bestiary.h"
#include "game/EntityManager.h"
#include "game/Damage.h"
#include "game/Equipment.h"
#include "game/Inventory.h"
#include "game/Levels.h"
#include "game/Player.h"
#include "game/Respawn.h"
#include "core/GameTime.h"
#include "game/magic/RuneDraw.h"
#include "game/magic/SpellData.h"
#include "game/npc/Dismemberment.h"
#include "graphics/Draw.h"
#include "graphics/DrawLine.h"
#include "graphics/Renderer.h"
#include "graphics/data/MeshManipulation.h"
#include "graphics/effects/Halo.h"
#include "graphics/font/Font.h"
#include "graphics/particle/ParticleEffects.h"
#include "graphics/texture/TextureStage.h"
#include "gui/Cursor.h"
#include "gui/Hud.h"
#include "gui/MiniMap.h"
#include "gui/Speech.h"
#include "gui/Text.h"
#include "gui/TextManager.h"
#include "gui/hud/PlayerInventory.h"
#include "gui/hud/SecondaryInventory.h"
#include "input/Input.h"
#include "scene/GameSound.h"
#include "scene/Interactive.h"
#include "scene/Object.h"
#include "script/Script.h"


long IN_BOOK_DRAW = 0;

PlayerBook g_playerBook;

float g_bookScale = 1.0f;
Rectf g_bookRect = Rectf(Vec2f(97, 64), 513, 313);

// Dual screen (canvas 640x480): side margin of the full-screen book, and on the character creation screen the
// margin above it and the strip kept free below it (buttons in hFontMenu)
static constexpr float DualBookSideMargin = 10.f;
// The descriptions of the character creation are on the top screen (setDualTopScreenHint), no strip for them above
// the book any more: a small margin only
static constexpr float DualCharCreationTopMargin = 4.f;
static constexpr float DualCharCreationButtonStrip = 56.f;


void PlayerBook::open() {
	if((player.Interface & INTER_PLAYERBOOK))
		return;
	
	g_playerBook.toggle();
}

void PlayerBook::close() {
	if(!(player.Interface & INTER_PLAYERBOOK))
		return;
	
	g_playerBook.toggle();
}

static bool MouseInBookRect(const Vec2f pos, const Vec2f size) {
	
	Rectf rect = Rectf(pos, size.x, size.y);
	
	return rect.contains(Vec2f(uiMouse()));
}

bool ARX_INTERFACE_MouseInBook() {
	if((player.Interface & INTER_PLAYERBOOK) && !(player.Interface & INTER_COMBATMODE)) {
		return MouseInBookRect(g_bookRect.topLeft() + Vec2f(2, 1) * g_bookScale, Vec2f(500, 307) * g_bookScale);
	}
	return false;
}


static std::string g_dualTopScreenHint;
static Color g_dualTopScreenHintColor;
static std::string g_dualTopScreenHintPrice;
static Color g_dualTopScreenHintPriceColor;
static bool g_dualTopScreenHintPriceCoin = false;
// The top of the plate drawn by drawDualTopScreenHint in the last frame, the bottom margin of the canvas without one
static float g_dualTopScreenHintTop = 480.f - 12.f;

float dualTopScreenHintTop() {
	return g_dualTopScreenHintTop;
}

void setDualTopScreenHint(std::string text, Color color) {
	g_dualTopScreenHint = std::move(text);
	g_dualTopScreenHintColor = color;
	g_dualTopScreenHintPrice.clear();
}

void setDualTopScreenHintPrice(std::string text, Color color, bool coin) {
	g_dualTopScreenHintPrice = std::move(text);
	g_dualTopScreenHintPriceColor = color;
	g_dualTopScreenHintPriceCoin = coin;
}

void clearDualTopScreenHint() {
	g_dualTopScreenHint.clear();
	g_dualTopScreenHintPrice.clear();
}

void drawDualTopScreenHint() {
	
	// A finger points only while it touches: the hint of the last item touched stays until another one is touched
	// (owner: the description of the characteristic stays while it is being chosen), the book clears it when it opens,
	// closes or turns a page
	const float margin = 12.f;
	g_dualTopScreenHintTop = 480.f - margin;
	if(!g_dualScreenLayout || g_dualTopScreenHint.empty()) {
		return;
	}
	
	// The 4:3 middle of the top screen at the scale of the bottom one; the font of the in-game texts (x1.25 in dual)
	Font * font = hFontInGame;
	const float padding = 6.f;
	const float width = 640.f - 2.f * (margin + padding);
	const float textHeight = float(ARX_UNICODE_TextHeightInRect(font, g_dualTopScreenHint, width));
	// The price line of a trade (setDualTopScreenHintPrice) under the description
	const float priceHeight = g_dualTopScreenHintPrice.empty()
	                          ? 0.f : float(ARX_UNICODE_TextHeightInRect(font, g_dualTopScreenHintPrice, width));
	const float height = textHeight + priceHeight;
	const float top = 480.f - margin - padding - height;
	g_dualTopScreenHintTop = top - padding;
	
	GRenderer->setLogical2DSize(Vec2i(640, 480));
	GRenderer->SetViewport(sceneOverlayRect());
	GRenderer->SetScissor(Rect());
	UseRenderState baseState(render2D());
	
	{
		// A dark plate under the text, so that it does not mix with the character drawn there
		UseRenderState state(render2D().blend(BlendSrcAlpha, BlendInvSrcAlpha));
		EERIEDrawBitmap(Rectf(margin, top - padding, 640.f - margin, 480.f - margin), 0.f, nullptr, Color(0, 0, 0, 170));
	}
	ARX_UNICODE_DrawTextInRect(font, Vec2f(margin + padding, top), 640.f - margin - padding, g_dualTopScreenHint,
	                           g_dualTopScreenHintColor);
	if(!g_dualTopScreenHintPrice.empty()) {
		const Vec2f pricePos(margin + padding, top + textHeight);
		ARX_UNICODE_DrawTextInRect(font, pricePos, 640.f - margin - padding, g_dualTopScreenHintPrice,
		                           g_dualTopScreenHintPriceColor);
		if(g_dualTopScreenHintPriceCoin) {
			// The coin of the purse (Hud.cpp PurseIconGui) after the amount, as high as the line
			static TextureContainer * s_coin = TextureContainer::LoadUI("graph/interface/inventory/gold");
			if(s_coin) {
				const float textWidth = float(font->getTextSize(g_dualTopScreenHintPrice).width());
				EERIEDrawBitmap(Rectf(pricePos + Vec2f(textWidth + 4.f, 0.f), priceHeight, priceHeight), 0.f, s_coin,
				                Color::white);
			}
		}
	}
	
	GRenderer->SetViewport(uiToWindowRect(Rect(0, 0, 640, 480)));
}

static void DrawBookInterfaceItem(TextureContainer * tc, Vec2f pos, Color color, float z) {
	arx_assert(tc);
	Rectf rect = Rectf(pos, float(tc->m_size.x) * g_bookScale, float(tc->m_size.y) * g_bookScale);
	EERIEDrawBitmap(rect, z, tc, color);
}

const Vec2f PlayerBookPage::m_activeTabOffsets[10] = {
	Vec2f(5.f, 18.f), Vec2f(3.f, 50.f), Vec2f(4.f, 77.f), Vec2f(3.f, 106.f), Vec2f(0.f, 135.f),
	Vec2f(6.f, 162.f), Vec2f(4.f, 191.f), Vec2f(2.f, 219.f), Vec2f(2.f, 243.f), Vec2f(7.f, 267.f)
};

const Vec2f PlayerBookPage::m_tabOffsets[10] = {
	Vec2f(3.f, 18.f), Vec2f(1.f, 48.f), Vec2f(0.f, 79.f), Vec2f(-2.f, 106.f), Vec2f(-2.f, 136.f),
	Vec2f(-3.f, 165.f), Vec2f(-3.f, 195.f), Vec2f(-5.f, 218.f), Vec2f(-7.f, 244.f), Vec2f(0.f, 267.f)
};

void PlayerBookPage::playReleaseSound() {
	ARX_SOUND_PlayInterface(g_snd.MENU_RELEASE);
}

void PlayerBookPage::playErrorSound() {
	ARX_SOUND_PlayInterface(g_snd.MENU_CLICK);
}

void PlayerBook::clearJournal() {
	questBook.clear();
}

void PlayerBookPage::drawTab(long tabNum) {
	Vec2f bookPos = g_bookRect.topLeft();
	float scale = g_bookScale;
	DrawBookInterfaceItem(g_bookResouces.accessibleTab[tabNum], bookPos + m_tabOffsets[tabNum] * scale, Color::white, 0.000001f);
}

void PlayerBookPage::drawActiveTab(long tabNum) {
	Vec2f bookPos = g_bookRect.topLeft();
	float scale = g_bookScale;
	DrawBookInterfaceItem(g_bookResouces.currentTab[tabNum], bookPos + m_activeTabOffsets[tabNum] * scale, Color::white, 0.000001f);
}

void PlayerBookPage::checkTabClick(long tabNum, long & activeTab) {
	
	Vec2f bookPos = g_bookRect.topLeft();
	float scale = g_bookScale;

	if(MouseInBookRect(bookPos + m_tabOffsets[tabNum] * scale, Vec2f(32, 32) * scale)) {
		UseRenderState state(render2D().blendAdditive());
		DrawBookInterfaceItem(g_bookResouces.accessibleTab[tabNum], bookPos + m_tabOffsets[tabNum] * scale,
		                      Color::gray(1.f / 3), 0.000001f);
		cursorSetInteraction();
		if(eeMouseDown1() || eeMouseDown2()) {
			ARX_SOUND_PlayInterface(g_snd.BOOK_PAGE_TURN, Random::getf(0.9f, 1.1f));
			activeTab =  tabNum;
		}
	}
}

void PlayerBookPage::manageLeftTabs(long tabNum, long & activeTab) {
	
	if(activeTab != tabNum) {
		drawTab(tabNum);
		checkTabClick(tabNum, activeTab);
	} else {
		drawActiveTab(tabNum);
	}
}

PlayerBook::PlayerBook()
	: m_currentPage(BOOKMODE_STATS)
	, lastRatio(0.f)
	, lastHudScale(0.f)
	, lastScaleSetting(-1.f)
	, lastMenuMode(MenuMode(-1))
{ }

bool PlayerBook::canOpenPage(ARX_INTERFACE_BOOK_MODE page) const {
	switch(page) {
		case BOOKMODE_SPELLS: return !!player.rune_flags;
		case BOOKMODE_BESTIARY: return portGameplay();
		default:              return true;
	}
}

void PlayerBook::forcePage(ARX_INTERFACE_BOOK_MODE page) {
	if(page != m_currentPage) {
		clearDualTopScreenHint();
		if(m_currentPage == BOOKMODE_BESTIARY) {
			bestiary.releaseModel();
		}
	}
	m_currentPage = page;
}

void PlayerBook::onClosePage() {

	if(currentPage() == BOOKMODE_SPELLS) {
		// Closing spell page - clean up any rune flares
		ARX_SPELLS_ClearAllSymbolDraw();
	}
	
	if(currentPage() == BOOKMODE_BESTIARY) {
		bestiary.releaseModel();
	}
}

void PlayerBook::toggle() {
	
	if(player.Interface & INTER_PLAYERBOOK) {
		ARX_SOUND_PlayInterface(g_snd.BOOK_CLOSE, Random::getf(0.9f, 1.1f));
		SendIOScriptEvent(nullptr, entities.player(), SM_BOOK_CLOSE);
		player.Interface &= ~INTER_PLAYERBOOK;
		g_miniMap.purgeTexContainerExcept(getMapLevelForArea(g_currentArea));
		onClosePage();
		clearDualTopScreenHint();
	} else {
		clearDualTopScreenHint();
		ARX_SOUND_PlayInterface(g_snd.BOOK_OPEN, Random::getf(0.9f, 1.1f));
		SendIOScriptEvent(nullptr, entities.player(), SM_BOOK_OPEN);
		ARX_INTERFACE_NoteClose();
		player.Interface |= INTER_PLAYERBOOK;
		map.setMapLevel(glm::clamp(int(getMapLevelForArea(g_currentArea)), 0, 7));
	
		if(g_dualScreenLayout) {
			// The book replaces the bag in dual mode: park the bag hidden, then clear it at once. An open chest above
			// the bag closes too, the book covers the whole touch screen.
			g_playerInventoryHud.hideNow();
			player.Interface &= ~(INTER_INVENTORY | INTER_INVENTORYALL);
			g_secondaryInventoryHud.close();
			forcePage(BOOKMODE_MINIMAP);
		}
	}
	
	if(player.Interface & INTER_COMBATMODE) {
		player.Interface &= ~INTER_COMBATMODE;
		ARX_EQUIPMENT_LaunchPlayerUnReadyWeapon();
	}
	
	if(player.Interface & INTER_INVENTORYALL) {
		ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
		g_playerInventoryHud.close();
	}
	
	pTextManage->Clear();

	// Dual screen: the book is on the touch screen, the look mode of the top screen stays (only its key switches it)
	if(!g_dualScreenLayout) {
		TRUE_PLAYER_MOUSELOOK_ON = false;
	}

}

void PlayerBook::manage() {
	arx_assert(entities.player());
	
	UseRenderState state(render2D());
	UseTextureState textureState(getInterfaceTextureFilter(), TextureStage::WrapClamp);
	
	update();
	
	switch(currentPage()) {
		case BOOKMODE_STATS: {
			stats.manage();
			break;
		}
		case BOOKMODE_SPELLS: {
			spells.manage();
			break;
		}
		case BOOKMODE_MINIMAP: {
			map.manage();
			break;
		}
		case BOOKMODE_QUESTS: {
			questBook.manage();
			break;
		}
		case BOOKMODE_BESTIARY: {
			bestiary.manage();
			break;
		}
	}
	
	manageTopTabs();
	
}

void PlayerBook::openPage(ARX_INTERFACE_BOOK_MODE newPage, bool _toggle) {
	if((player.Interface & INTER_PLAYERBOOK) && currentPage() == newPage) {

		if(_toggle) {
			// Close the book
			g_playerBook.close();
		}

		return; // nothing to do
	}

	if(!canOpenPage(newPage)) {
		return;
	}

	if(player.Interface & INTER_PLAYERBOOK) {

		onClosePage();

		// If the book is already open, play the page turn sound
		ARX_SOUND_PlayInterface(g_snd.BOOK_PAGE_TURN, Random::getf(0.9f, 1.1f));

	} else {
		// Otherwise open the book
		toggle();
	}

	forcePage(newPage);
}

void PlayerBook::openNextPage() {
	openPage(nextPage());
}

void PlayerBook::openPrevPage() {
	openPage(prevPage());
}

ARX_INTERFACE_BOOK_MODE PlayerBook::nextPage() {

	ARX_INTERFACE_BOOK_MODE nextPage = currentPage(), oldPage;
	do {
		oldPage = nextPage;

		switch(oldPage) {
			case BOOKMODE_STATS:   nextPage = BOOKMODE_SPELLS;  break;
			case BOOKMODE_SPELLS:  nextPage = BOOKMODE_MINIMAP; break;
			case BOOKMODE_MINIMAP: nextPage = BOOKMODE_QUESTS;  break;
			case BOOKMODE_QUESTS:  nextPage = BOOKMODE_BESTIARY; break;
			case BOOKMODE_BESTIARY: nextPage = BOOKMODE_BESTIARY; break;
		}

		if(canOpenPage(nextPage)) {
			return nextPage;
		}

	} while(nextPage != oldPage);
	return currentPage();
}

ARX_INTERFACE_BOOK_MODE PlayerBook::prevPage() {

	ARX_INTERFACE_BOOK_MODE prevPage = currentPage(), oldPage;
	do {
		oldPage = prevPage;
		
		switch(oldPage) {
			case BOOKMODE_STATS:   prevPage = BOOKMODE_STATS;   break;
			case BOOKMODE_SPELLS:  prevPage = BOOKMODE_STATS;   break;
			case BOOKMODE_MINIMAP: prevPage = BOOKMODE_SPELLS;  break;
			case BOOKMODE_QUESTS:  prevPage = BOOKMODE_MINIMAP; break;
			case BOOKMODE_BESTIARY: prevPage = BOOKMODE_QUESTS; break;
		}

		if(canOpenPage(prevPage)) {
			return prevPage;
		}

	} while(prevPage != oldPage);
	return currentPage();
}

float PlayerBook::getScale() {
	update();
	return g_bookScale;
}

const Rectf & PlayerBook::getArea() {
	update();
	return g_bookRect;
}

// Dual screen: size of the bookmarks over their original size at the book scale (owner: too small to tap). At 1.5 a
// bookmark is 58 canvas units, 29 pixels of the touch screen, still no more than its 32 texels: no blur from the scale.
static constexpr float DualBookmarkZoom = 1.5f;

Rectf PlayerBook::bookmarkRect(ARX_INTERFACE_BOOK_MODE page, const TextureContainer * tc) const {

	const float scale = g_bookScale;

	// The bookmarks stand in a row above the left page, in the order of the pages
	const Vec2f pos = g_bookRect.topLeft() + Vec2f(119.f + 32.f * float(page), -4.f) * scale;
	Rectf rect(pos, float(tc->m_size.x) * scale, float(tc->m_size.y) * scale);

	if(g_dualScreenLayout) {
		// Larger, side by side around the centre of the original row and with its lower edge, so that they grow up
		// into the strip above the book; they reach a little over the gutter, clear of the text of the right page.
		// The fifth one, the bestiary (decisions/0028-bestiary.md), moves the row half a bookmark to the left.
		const Vec2f size = Vec2f(tc->m_size) * scale * DualBookmarkZoom;
		const float rowCenter = g_bookRect.left + (119.f + 64.f) * scale;
		rect = Rectf(Vec2f(rowCenter + (float(page) - (portGameplay() ? 2.5f : 2.f)) * size.x, rect.bottom - size.y), size.x, size.y);
	}

	return rect;
}

void PlayerBook::manageTopTabs() {

	const std::pair<ARX_INTERFACE_BOOK_MODE, TextureContainer *> bookmarks[] = {
		{ BOOKMODE_STATS, g_bookResouces.bookmark_char },
		{ BOOKMODE_SPELLS, g_bookResouces.bookmark_magic },
		{ BOOKMODE_MINIMAP, g_bookResouces.bookmark_map },
		{ BOOKMODE_QUESTS, g_bookResouces.bookmark_quest },
		{ BOOKMODE_BESTIARY, g_bookResouces.bookmark_char },
	};

	for(const auto & [page, tc] : bookmarks) {

		// No bookmark for the open page, nor for the spells before the first rune
		if(m_currentPage == page || !canOpenPage(page)) {
			continue;
		}

		const Rectf rect = bookmarkRect(page, tc);
		EERIEDrawBitmap(rect, 0.000001f, tc, Color::white);
		if(page == BOOKMODE_BESTIARY) {
			// The cloth of the character bookmark with a dark skull over its emblem (white on black: multiplied out)
			UseRenderState state(render2D().blend(BlendZero, BlendInvSrcColor));
			const Rectf skull(rect.topLeft() + rect.size() * Vec2f(0.3f, 0.2f), rect.width() * 0.48f, rect.height() * 0.48f);
			EERIEDrawBitmap(skull, 0.000001f, g_bookResouces.bestiary_skull, Color::white);
		}

		if(page == BOOKMODE_SPELLS && NewSpell == 1) {
			NewSpell = 2;
			for(long nk = 0; nk < 2; nk++) {
				// TODO this effect is barely visible
				MagFX(Vec3f(rect.topLeft(), 0.000001f), 1.f);
			}
		}

		if(rect.contains(Vec2f(uiMouse()))) {

			// Draw the highlighted bookmark
			{
				UseRenderState state(render2D().blendAdditive());
				EERIEDrawBitmap(rect, 0.000001f, tc, Color::gray(1.f / 3));
			}

			// Set cursor to interacting
			cursorSetInteraction();

			// Check for click
			if(eeMouseDown1() || eeMouseDown2()) {
				openPage(page);
				pTextManage->Clear();
			}
		}

	}

}

void PlayerBook::navigate(const MenuNavigation & nav) {

	if(nav.back) {
		// The bag comes back in place of the book (managePlayerControls)
		close();
		return;
	}

	// The pages in the order of their bookmarks, those that cannot be opened yet are skipped
	if(nav.left) {
		openPrevPage();
		pTextManage->Clear();
	} else if(nav.right) {
		openNextPage();
		pTextManage->Clear();
	}

	if(nav.up || nav.down) {
		const int direction = nav.down ? 1 : -1;
		switch(m_currentPage) {
			case BOOKMODE_STATS: stats.navigateDualPage(direction); break;
			case BOOKMODE_SPELLS: spells.navigateTabs(direction); break;
			case BOOKMODE_MINIMAP: map.navigateTabs(direction); break;
			case BOOKMODE_QUESTS: questBook.navigatePages(direction); break;
			case BOOKMODE_BESTIARY: bestiary.navigate(direction); break;
		}
	}

	// A has nothing to confirm here, the pages turn at once (it is the book's all the same, it does not strike)

}


bool PlayerBook::needsUpdate() {
	
	if(lastRatio == g_sizeRatio
	   && lastScaleSetting == config.interface.bookScale
	   && lastHudScale == g_hudRoot.getScale()
	   && lastMenuMode == ARXmenu.mode()) {
		return false;
	} else {
		lastRatio = g_sizeRatio;
		lastHudScale = g_hudRoot.getScale();
		lastScaleSetting = config.interface.bookScale;
		lastMenuMode = ARXmenu.mode();
		return true;
	}
}

void PlayerBook::updateScale() {
	
	float scale = getInterfaceScale(config.interface.bookScale, config.interface.bookScaleInteger);
	if(g_dualScreenLayout) {
		// Dual screen: the book takes the whole bottom screen (owner: "книгу нужно увеличить на весь нижний
		// дисплей"), so its scale is whatever fits the 640x480 canvas, not the setting. A small side margin keeps
		// the bookmarks that stick out of the left page on screen. On the character creation screen the hint
		// text above and the three buttons below the book need their strips of the canvas.
		const Vec2f bookSize(513.f, 313.f);
		Vec2f available(float(g_size.width()) - 2.f * DualBookSideMargin, float(g_size.height()));
		if(ARXmenu.mode() == Mode_CharacterCreation) {
			available.y -= DualCharCreationTopMargin + DualCharCreationButtonStrip;
		}
		scale = std::min(available.x / bookSize.x, available.y / bookSize.y);
	}

	if(needsUpdate() || scale != g_bookScale) {
		g_bookScale = scale;
		ARX_Text_scaleBookFont(g_bookScale, config.interface.fontWeight);
		updateRect();
	}
	
}

void PlayerBook::updateRect() {
	
	float scale = g_bookScale;
	
	const Rectf bookRectOrig = Rectf(Vec2f(97.f, 64.f), 513.f, 313.f);
	
	g_bookRect = Rectf(Vec2f(g_size.center()) - bookRectOrig.size() * scale / 2.f,
	                   bookRectOrig.width() * scale,
	                   bookRectOrig.height() * scale);
	
	// Dual screen: the book fills the canvas and stays centered, the HUD icons are drawn over its right edge;
	// on the character creation screen it sits under the hint strip so that the buttons below it stay on screen
	if(g_dualScreenLayout && ARXmenu.mode() == Mode_CharacterCreation) {
		g_bookRect.move(0.f, DualCharCreationTopMargin - g_bookRect.top);
	}
	if(ARXmenu.mode() != Mode_CharacterCreation && !g_dualScreenLayout) {
		Rectf availableArea((bookRectOrig.topLeft() + Vec2f(10.f, 0.f)) * g_hudRoot.getScale(),
		                    Vec2f(g_size.bottomRight())
		                    - (Vec2f(640.f, 480.f) - bookRectOrig.bottomRight()) * g_hudRoot.getScale());
		// Move book horizontally to make place for other HUD elements if needed
		// Otherwise keep it centered in the whole screen
		if(g_bookRect.left < availableArea.left) {
			g_bookRect.move(availableArea.left - g_bookRect.left, 0.f);
		}
		if(g_bookRect.right > availableArea.right) {
			g_bookRect.move(availableArea.right - g_bookRect.right, 0.f);
		}
		// Center book vertically in the available area
		g_bookRect.move(0.f, availableArea.center().y - g_bookRect.center().y);
	}
	
}

void PlayerBook::update() {
	updateScale();
}

enum ARX_INTERFACE_BOOK_ITEM
{
	BOOK_NOTHING,
	BOOK_STRENGTH,
	BOOK_MIND,
	BOOK_DEXTERITY,
	BOOK_CONSTITUTION,
	BOOK_STEALTH,
	BOOK_MECANISM,
	BOOK_INTUITION,
	BOOK_ETHERAL_LINK,
	BOOK_OBJECT_KNOWLEDGE,
	BOOK_CASTING,
	BOOK_CLOSE_COMBAT,
	BOOK_PROJECTILE,
	BOOK_DEFENSE,
	WND_ATTRIBUTES,
	WND_SKILLS,
	WND_STATUS,
	WND_LEVEL,
	WND_XP,
	WND_HP,
	WND_MANA,
	WND_AC,
	WND_RESIST_MAGIC,
	WND_RESIST_POISON,
	WND_DAMAGE,
	WND_NEXT_LEVEL
};

//! " -N" after an attribute that hunger lowers on the hard difficulties (decisions/0021-difficulty-levels.md);
//! the value itself is red like any lowered attribute
static void appendHungerPenalty(std::stringstream & ss, float penalty) {
	if(penalty > 0.f) {
		ss << " -" << std::setprecision(0) << std::fixed << penalty;
	}
}

void StatsPage::loadStrings() {
	
	flyover[BOOK_STRENGTH] = "system_charsheet_strength";
	flyover[BOOK_MIND] = "system_charsheet_intel";
	flyover[BOOK_DEXTERITY] = "system_charsheet_dex";
	flyover[BOOK_CONSTITUTION] = "system_charsheet_consti";
	flyover[BOOK_STEALTH] = "system_charsheet_stealth";
	flyover[BOOK_MECANISM] = "system_charsheet_mecanism";
	flyover[BOOK_INTUITION] = "system_charsheet_intuition";
	flyover[BOOK_ETHERAL_LINK] = "system_charsheet_etheral_link";
	flyover[BOOK_OBJECT_KNOWLEDGE] = "system_charsheet_objknoledge";
	flyover[BOOK_CASTING] = "system_charsheet_casting";
	flyover[BOOK_PROJECTILE] = "system_charsheet_projectile";
	flyover[BOOK_CLOSE_COMBAT] = "system_charsheet_closecombat";
	flyover[BOOK_DEFENSE] = "system_charsheet_defense";
	flyover[WND_ATTRIBUTES] = "system_charsheet_atributes";
	flyover[WND_SKILLS] = "system_charsheet_skills";
	flyover[WND_STATUS] = "system_charsheet_status";
	flyover[WND_LEVEL] = "system_charsheet_level";
	flyover[WND_XP] = "system_charsheet_xpoints";
	flyover[WND_HP] = "system_charsheet_hp";
	flyover[WND_MANA] = "system_charsheet_mana";
	flyover[WND_AC] = "system_charsheet_ac";
	flyover[WND_RESIST_MAGIC] = "system_charsheet_res_magic";
	flyover[WND_RESIST_POISON] = "system_charsheet_res_poison";
	flyover[WND_DAMAGE] = "system_charsheet_damage";
}

void StatsPage::manage() {
	
	DrawBookInterfaceItem(g_bookResouces.playerbook, g_bookRect.topLeft(), Color::white, 0.9999f);
	
	manageStats();
}

void StatsPage::manageNewQuest() {
	
	g_playerBook.update();

	Vec2f bookPos = g_bookRect.topLeft();
	DrawBookInterfaceItem(g_bookResouces.playerbook, bookPos, Color::white, 0.000001f);
	
	manageStats();
}

//! The modifiers the character sheet lists for the equipment (dual screen), with their long and short labels
static constexpr std::tuple<EquipmentModifierType, std::string_view, std::string_view> g_bookModifiers[] = {
	{ IO_EQUIPITEM_ELEMENT_STRENGTH, "system_book_mod_strength", "system_book_ring_strength" },
	{ IO_EQUIPITEM_ELEMENT_MIND, "system_book_mod_mind", "system_book_ring_mind" },
	{ IO_EQUIPITEM_ELEMENT_DEXTERITY, "system_book_mod_dexterity", "system_book_ring_dexterity" },
	{ IO_EQUIPITEM_ELEMENT_CONSTITUTION, "system_book_mod_constitution", "system_book_ring_constitution" },
	{ IO_EQUIPITEM_ELEMENT_Stealth, "system_book_mod_stealth", "system_book_ring_stealth" },
	{ IO_EQUIPITEM_ELEMENT_Mecanism, "system_book_mod_mecanism", "system_book_ring_mecanism" },
	{ IO_EQUIPITEM_ELEMENT_Intuition, "system_book_mod_intuition", "system_book_ring_intuition" },
	{ IO_EQUIPITEM_ELEMENT_Etheral_Link, "system_book_mod_etheral_link", "system_book_ring_etheral_link" },
	{ IO_EQUIPITEM_ELEMENT_Object_Knowledge, "system_book_mod_object_knowledge", "system_book_ring_object_knowledge" },
	{ IO_EQUIPITEM_ELEMENT_Casting, "system_book_mod_casting", "system_book_ring_casting" },
	{ IO_EQUIPITEM_ELEMENT_Projectile, "system_book_mod_projectile", "system_book_ring_projectile" },
	{ IO_EQUIPITEM_ELEMENT_Close_Combat, "system_book_mod_close_combat", "system_book_ring_close_combat" },
	{ IO_EQUIPITEM_ELEMENT_Defense, "system_book_mod_defense", "system_book_ring_defense" },
	{ IO_EQUIPITEM_ELEMENT_Armor_Class, "system_book_mod_armor", "system_book_ring_armor" },
	{ IO_EQUIPITEM_ELEMENT_Resist_Magic, "system_book_mod_resist_magic", "system_book_ring_resist_magic" },
	{ IO_EQUIPITEM_ELEMENT_Resist_Poison, "system_book_mod_resist_poison", "system_book_ring_resist_poison" },
	{ IO_EQUIPITEM_ELEMENT_Critical_Hit, "system_book_mod_critical", "system_book_ring_critical" },
};

static constexpr EquipmentSlot g_bookRingSlots[] = {
	EQUIP_SLOT_RING_LEFT, EQUIP_SLOT_RING_RIGHT, EQUIP_SLOT_RING_3, EQUIP_SLOT_RING_4
};

//! The absolute modifier of one equipped item (percent modifiers are left out)
static float itemModifier(const Entity & item, EquipmentModifierType type) {
	if(!(item.ioflags & IO_ITEM) || !item._itemdata->equipitem) {
		return 0.f;
	}
	const IO_EQUIPITEM_ELEMENT & element = item._itemdata->equipitem->elements[type];
	return element.flags.has(IO_ELEMENT_FLAG_PERCENT) ? 0.f : element.value;
}

/*!
 * Dual screen (owner decision 20.10: "перки от колец — под ними пиши, под каждым свой"): under the window of a ring the
 * two largest modifiers of that ring in the small in-game font, green for the player and red against him
 */
static void drawDualRingPerks(const Entity & ring, Vec2f iconPos) {
	
	std::vector<std::pair<long, std::string_view>> perks;
	for(const auto & [type, longKey, shortKey] : g_bookModifiers) {
		(void)longKey;
		if(long value = long(std::lround(itemModifier(ring, type))); value != 0) {
			perks.emplace_back(value, shortKey);
		}
	}
	std::sort(perks.begin(), perks.end(), [](const auto & a, const auto & b) {
		return std::abs(a.first) > std::abs(b.first);
	});
	
	Vec2f bookPos = g_bookRect.topLeft();
	float y = 282.f;
	for(size_t i = 0; i < perks.size() && i < 2; i++) {
		std::stringstream ss;
		ss << getLocalised(perks[i].second) << ' ' << (perks[i].first > 0 ? "+" : "\u2212")
		   << std::abs(perks[i].first);
		const Color color = (perks[i].first > 0) ? Color(0, 120, 0) : Color(170, 0, 0);
		UNICODE_ARXDrawTextCenter(hFontInGame, bookPos + Vec2f(iconPos.x + 16.f, y) * g_bookScale, ss.str(), color);
		y += 14.f;
	}
}

/*!
 * Dual screen (owner decisions 20.10): the middle of the left page of the character sheet, between the defences and the
 * life/mana/damage column. Owner from the console (20.10): «текст малочитаемый, сделай его крупнее, а числа под текстом
 * перенеси на вторую страницу». So one value per row, the label on the left and the value right-aligned on the same line,
 * in a font larger than the book font of the attribute values (20 px): page 1, the vitals, in the menu font (27), pages
 * 2.. (the difficulty with its multipliers and the bonuses of the equipment, as many pages as they need) in the in-game
 * font (22). A row too wide for one line takes its short label, else two lines (the value right-aligned on the second).
 */
static int g_dualStatsPage = 0;
static int g_dualStatsPageCount = 2;

//! The rows of the middle of the left page (book units): between the icon columns (their edges at 74 and 212, a few units off), above the
//! page number at 206
static constexpr float DualStatsLeft = 77.f;
static constexpr float DualStatsRight = 206.f;
static constexpr float DualStatsTop = 58.f;
static constexpr float DualStatsBottom = 204.f;
static constexpr float DualStatsPageNumberY = 206.f;
//! The satiety bar under its row: the row is that much higher
static constexpr float DualStatsBarSpace = 6.f;
//! Between the label and the value of a row
static constexpr float DualStatsGap = 6.f;

void StatsPage::navigateDualPage(int direction) {
	ARX_SOUND_PlayInterface(g_snd.BOOK_PAGE_TURN, Random::getf(0.9f, 1.1f));
	const int count = std::max(g_dualStatsPageCount, 1);
	g_dualStatsPage = ((g_dualStatsPage + (direction < 0 ? -1 : 1)) % count + count) % count;
}

namespace {

//! One row of the middle of the left page
struct DualStatsRow {
	std::string label;
	std::string shortLabel; //!< Used when the long label does not fit on one line
	std::string value;
	Color labelColor = Color::black;
	Color valueColor = Color::black;
	bool optionalValue = false; //!< Left out rather than making the row smaller than the largest font
	float bar = -1.f; //!< Satiety 0..1 drawn as a bar under the row, < 0 for none
};

//! How a row is drawn: label, value (may be empty), on one line or on two
struct DualStatsRowLayout {
	std::string_view label;
	std::string_view value;
	bool twoLines = false;
};

} // anonymous namespace

//! The fonts of the rows, largest first; the smallest is the book font of the attribute values
static std::array<Font *, 3> dualStatsFonts() {
	return { hFontMenu ? hFontMenu : hFontInBook, hFontInGame ? hFontInGame : hFontInBook, hFontInBook };
}

//! Height of one line in book units: the line of the largest font, so the rows do not move from page to page
static float dualStatsLineHeight(float scale) {
	return float(dualStatsFonts()[0]->getLineHeight()) / scale;
}

static float dualStatsTextWidth(Font * font, std::string_view text) {
	return text.empty() ? 0.f : float(font->getTextSize(text).advance());
}

/*!
 * How a row goes in the given font: the label and the value on one line (an optional value is left out if that does not
 * fit), else the short label on one line, else the label on one line and the value right-aligned on the next
 */
static DualStatsRowLayout dualStatsRowLayout(const DualStatsRow & row, Font * font, float scale) {
	
	const float width = (DualStatsRight - DualStatsLeft) * scale;
	const auto oneLine = [&](std::string_view label, std::string_view value) {
		const float gap = value.empty() ? 0.f : DualStatsGap * scale;
		return dualStatsTextWidth(font, label) + gap + dualStatsTextWidth(font, value) <= width;
	};
	
	std::string_view value = row.value;
	if(row.optionalValue && !oneLine(row.label, value)) {
		value = std::string_view();
	}
	if(oneLine(row.label, value)) {
		return { row.label, value, false };
	}
	if(!row.shortLabel.empty() && oneLine(row.shortLabel, value)) {
		return { row.shortLabel, value, false };
	}
	return { row.label, value, true };
}

/*!
 * The font of a page, the same for all its rows so they read alike: the vitals take the largest in which every row fits
 * on one line (the menu font with the usual values), the details the in-game font, a step above the book font of the
 * attribute values (the menu font would put most of the long labels on two lines)
 */
static Font * dualStatsPageFont(const std::vector<DualStatsRow> & rows, bool vitals, float scale) {
	if(!vitals) {
		return dualStatsFonts()[1];
	}
	for(Font * font : dualStatsFonts()) {
		bool oneLine = true;
		for(const DualStatsRow & row : rows) {
			oneLine = oneLine && !dualStatsRowLayout(row, font, scale).twoLines;
		}
		if(oneLine) {
			return font;
		}
	}
	return dualStatsFonts().back();
}

//! Height of a row in book units
static float dualStatsRowHeight(const DualStatsRow & row, Font * font, float scale) {
	const float lines = dualStatsRowLayout(row, font, scale).twoLines ? 2.f : 1.f;
	return lines * dualStatsLineHeight(scale) + (row.bar >= 0.f ? DualStatsBarSpace : 0.f);
}

//! Draws a row at y (book units)
static void drawDualStatsRow(const DualStatsRow & row, Font * font, Vec2f bookPos, float scale, float y) {
	
	const DualStatsRowLayout layout = dualStatsRowLayout(row, font, scale);
	const float lineHeight = dualStatsLineHeight(scale) * scale;
	const Vec2f origin = bookPos + Vec2f(DualStatsLeft, y) * scale;
	const float right = bookPos.x + DualStatsRight * scale;
	// A smaller font sits in the middle of the line of the largest one, so the rows do not move from page to page
	const float top = origin.y + (lineHeight - float(font->getLineHeight())) / 2.f;
	
	font->draw(Vec2i(Vec2f(origin.x, top)), layout.label, row.labelColor);
	if(!layout.value.empty()) {
		const float valueTop = top + (layout.twoLines ? lineHeight : 0.f);
		font->draw(Vec2i(Vec2f(right - dualStatsTextWidth(font, layout.value), valueTop)), layout.value, row.valueColor);
	}
	
	if(row.bar >= 0.f) {
		// Satiety from red (starving) to green (fed), a bar the width of the row under it
		const float barTop = origin.y + lineHeight * (layout.twoLines ? 2.f : 1.f);
		const Rectf bar(Vec2f(origin.x, barTop), right - origin.x, (DualStatsBarSpace - 1.f) * scale);
		EERIEDrawBitmap(bar, 0.f, nullptr, Color(60, 40, 20));
		const float fed = glm::clamp(row.bar, 0.f, 1.f);
		const Rectf filled(bar.left + 1.f, bar.top + 1.f, bar.left + 1.f + (bar.width() - 2.f) * fed, bar.bottom - 1.f);
		EERIEDrawBitmap(filled, 0.f, nullptr, Color(u8(230.f * (1.f - fed)), u8(40.f + 160.f * fed), 30));
	}
}

static std::string dualLocalised(std::string_view key, std::string_view fallback) {
	std::string text(getLocalised(key, fallback));
	// The labels of the first layout ended with a colon ("Крит:"), the value is in its own column now
	while(!text.empty() && (text.back() == ':' || text.back() == ' ')) {
		text.pop_back();
	}
	return text;
}

/*!
 * Page 1: satiety (bar, and the percentage if it fits the largest font), the attribute loss of hunger, the current life
 * and mana (their maximum is under their icons right beside), the critical hit chance, the poison
 */
static std::vector<DualStatsRow> dualVitalRows() {
	
	std::vector<DualStatsRow> rows;
	const Color bad(170, 0, 0);
	
	{
		DualStatsRow row;
		row.label = dualLocalised("system_book_satiety", "Satiety");
		row.value = std::to_string(long(std::ceil(glm::clamp(player.hunger, 0.f, 100.f)))) + " %";
		row.optionalValue = true;
		row.bar = player.hunger / 100.f;
		rows.push_back(row);
	}
	const PlayerAttribute & penalty = ARX_PLAYER_HungerAttributePenalty();
	const float loss = std::max(std::max(penalty.strength, penalty.mind), std::max(penalty.dexterity, penalty.constitution));
	if(loss > 0.f) {
		DualStatsRow row;
		row.label = dualLocalised("system_book_hunger_attributes", "Attributes");
		row.value = "−" + std::to_string(long(std::ceil(loss)));
		row.labelColor = row.valueColor = bad;
		rows.push_back(row);
	}
	{
		DualStatsRow row;
		row.label = dualLocalised("system_book_life", "Life");
		row.value = std::to_string(long(std::ceil(player.lifePool.current)));
		rows.push_back(row);
	}
	{
		DualStatsRow row;
		row.label = dualLocalised("system_book_mana", "Mana");
		row.value = std::to_string(long(std::ceil(player.manaPool.current)));
		rows.push_back(row);
	}
	{
		DualStatsRow row;
		row.label = dualLocalised("system_book_critical", "Critical");
		row.value = std::to_string(long(std::ceil(player.m_miscFull.criticalHit))) + " %";
		rows.push_back(row);
	}
	if(player.poison > 0.f) {
		DualStatsRow row;
		row.label = dualLocalised("system_book_poison", "Poison");
		row.value = std::to_string(long(std::ceil(player.poison)));
		row.labelColor = row.valueColor = bad;
		rows.push_back(row);
	}
	
	return rows;
}

//! Preserve small mana costs and fractional skill bonuses without trailing zeroes.
static std::string bookNumber(float value) {
	std::ostringstream text;
	text << std::fixed << std::setprecision(3) << value;
	std::string result = text.str();
	while(result.back() == '0') {
		result.pop_back();
	}
	if(result.back() == '.') {
		result.pop_back();
	}
	return result;
}

//! Details: difficulty, derived skill effects and equipment bonuses, paginated to fit.
static std::vector<DualStatsRow> dualDetailRows() {
	
	std::vector<DualStatsRow> rows;
	const Color good(0, 120, 0);
	const Color bad(170, 0, 0);
	
	const auto modifier = [&](std::string label, std::string shortLabel, long value, bool percent, bool higherIsGood) {
		if(value == 0) {
			return;
		}
		DualStatsRow row;
		row.label = std::move(label);
		row.shortLabel = std::move(shortLabel);
		row.value = std::string(value > 0 ? "+" : "−") + std::to_string(value > 0 ? value : -value);
		if(percent) {
			row.value += " %";
		}
		row.valueColor = ((value > 0) == higherIsGood) ? good : bad;
		rows.push_back(std::move(row));
	};
	const auto percent = [](float factor) { return long(std::lround((factor - 1.f) * 100.f)); };
	
	// The difficulty and the effects of the skills belong to the additions
	if(portGameplay()) {
		
		{
			static constexpr std::string_view levels[] = {
				"system_menus_options_difficulty_easy", "system_menus_options_difficulty_normal",
				"system_menus_options_difficulty_hard", "system_menus_options_difficulty_nightmare",
			};
			static constexpr std::string_view fallbacks[] = { "Easy", "Normal", "Hard", "Nightmare" };
			const size_t level = std::min(size_t(config.game.difficulty), std::size(levels) - 1);
			DualStatsRow row;
			row.label = dualLocalised("system_menus_options_difficulty", "Level");
			row.value = dualLocalised(levels[level], fallbacks[level]);
			rows.push_back(row);
		}
		
		const DifficultyFactors difficulty = difficultyFactors();
		modifier(dualLocalised("system_book_mod_damage_taken", "Damage to you"), std::string(),
		         percent(difficulty.damageToPlayer), true, false);
		modifier(dualLocalised("system_book_mod_damage_dealt", "Your damage"), std::string(),
		         percent(difficulty.damageByPlayer), true, true);
		modifier(dualLocalised("system_book_mod_experience", "Experience"), std::string(),
		         percent(difficulty.killExperience), true, true);
		modifier(dualLocalised("system_book_mod_wear", "Wear"), std::string(), percent(difficulty.equipmentWear), true, false);
		modifier(dualLocalised("system_book_mod_hunger", "Hunger"), std::string(), percent(difficulty.hungerRate), true, false);
		
		// Derived effects of the current skills, including bonuses above 100. Keep fractions visible.
		const auto skillBonus = [&](std::string_view key, std::string_view fallback, float value,
		                            std::string_view unit = " %") {
			DualStatsRow row;
			row.label = dualLocalised(key, fallback);
			row.value = "+" + bookNumber(value) + std::string(unit);
			row.valueColor = good;
			rows.push_back(std::move(row));
		};
		skillBonus("system_book_skill_spell_power", "Spell damage", (player.spellPowerMultiplier() - 1.f) * 100.f);
		{
			DualStatsRow row;
			row.label = dualLocalised("system_book_skill_crouch", "Crouch / run speed");
			row.value = player.m_skillFull.stealth >= 50.f ? bookNumber(ARX_PLAYER_CrouchSpeedBonus()) + " %" : "—";
			row.valueColor = good;
			rows.push_back(std::move(row));
		}
		skillBonus("system_book_skill_absorb", "Absorption", ARX_PLAYER_DefenseAbsorb());
		skillBonus("system_book_skill_trade", "Trade benefit", ARX_PLAYER_TradeBonus() * 100.f);
		skillBonus("system_book_skill_melee", "Melee damage", std::min(player.m_skillFull.closeCombat, PlayerMaxDamageSkill) * 0.1f, "");
		skillBonus("system_book_skill_bow", "Bow skill damage", std::min(player.m_skillFull.projectile, PlayerMaxDamageSkill) * 2.f);
		skillBonus("system_book_skill_backstab", "Melee sneak damage", (ARX_PLAYER_BackstabMultiplier() - 1.f) * 100.f);
		skillBonus("system_book_skill_bow_backstab", "Bow sneak damage", (ARX_PLAYER_BackstabMultiplier() - 1.f) * 100.f);
		const float etheralLink = player.m_skillFull.etheralLink - std::max(player.m_skillFull.etheralLink - 50.f, 0.f) * 0.5f;
		skillBonus("system_book_skill_mana_regen", "Mana recovery", etheralLink * 0.008f,
		           getLocalised("system_book_per_second", "/s"));
		if(player.hunger >= 0.f) {
			skillBonus("system_book_skill_life_regen", "Life recovery", player.m_skillFull.defense * 0.0016f,
			           getLocalised("system_book_per_second", "/s"));
		}
		
		const float archery = player.archeryMasteryChance() * 100.f;
		const float craft = glm::clamp(player.m_skillFull.objectKnowledge - 50.f, 0.f, 50.f) * 0.5f;
		const float magicPierce = glm::clamp(player.m_skillFull.casting - 50.f, 0.f, 50.f) * 0.5f;
		skillBonus("system_book_skill_double_arrow", "Double shot", archery);
		skillBonus("system_book_skill_recover_arrow", "Arrow recovery", player.arrowRecoveryChance() * 100.f);
		skillBonus("system_book_skill_pierce_arrow", "Arrow piercing", player.arrowPierceChance() * 100.f);
		skillBonus("system_book_skill_arrow_armor", "Arrow armour piercing", player.arrowArmorPiercing() * 100.f);
		skillBonus("system_book_skill_pierce_magic", "Magic piercing", magicPierce);
		skillBonus("system_book_skill_magic_backstab", "Magic sneak damage", (ARX_PLAYER_BackstabMultiplier() - 1.f) * 100.f);
		skillBonus("system_book_skill_melee_mastery", "Melee mastery damage", player.meleeMasteryBonus() * 100.f);
		skillBonus("system_book_skill_double_potion", "Extra potion", craft);
		skillBonus("system_book_skill_save_poison", "Save poison potion", craft);
		skillBonus("system_book_skill_save_pick", "Save lockpick use",
		           glm::clamp(player.m_skillFull.mecanism - 50.f, 0.f, 50.f) * 0.5f);
		skillBonus("system_book_skill_reflection", "Attack reflection",
		           glm::clamp(player.m_skillFull.defense - 50.f, 0.f, 50.f) * 1.5f);
		DualStatsRow wear;
		wear.label = dualLocalised("system_book_skill_mastery_wear", "Equipment wear reduction");
		wear.value = "−" + bookNumber((1.f - (1.f - player.meleeMasteryBonus()) * (1.f - craft * 0.01f)) * 100.f) + " %";
		wear.valueColor = good;
		rows.push_back(std::move(wear));
		const auto status = [&](std::string_view key, std::string_view fallback, bool enabled) {
			DualStatsRow row;
			row.label = dualLocalised(key, fallback);
			row.value = dualLocalised(enabled ? "system_book_bonus_on" : "system_book_bonus_off", enabled ? "On" : "Off");
			row.valueColor = enabled ? good : Color::gray(0.4f);
			rows.push_back(std::move(row));
		};
		const ArrowCoating fire = arrowRules::coating(ArrowTreatment::Fire, player.m_skillFull.objectKnowledge);
		const auto fireStat = [&](std::string_view key, std::string_view fallback, float value) {
			DualStatsRow row;
			row.label = dualLocalised(key, fallback);
			row.value = bookNumber(value);
			row.valueColor = good;
			rows.push_back(std::move(row));
		};
		fireStat("system_book_skill_fire_arrows", "Fire arrows / torch fuel point", 1.f);
		fireStat("system_book_skill_fire_damage", "Burn damage / second", fire.damagePerSecond);
		fireStat("system_book_skill_fire_duration", "Burn duration, seconds", fire.seconds);
		status("system_book_skill_blood_arrows", "Blood arrows (blood bottle, knowledge 60)",
		       player.m_skillFull.objectKnowledge >= arrowRules::requirement(ArrowTreatment::Blood));
		fireStat("system_book_skill_blood_count", "Blood arrows / bottle", float(arrowRules::batch(ArrowTreatment::Blood, player.m_skillFull.objectKnowledge)));

		skillBonus("system_book_skill_save_arrow_tool", "Save arrow treatment", craft);
		status("system_book_skill_silent", "Silent movement", player.m_skillFull.stealth > 50.f);
		status("system_book_skill_sneak_upright", "Sneaking upright", player.m_skillFull.stealth >= 100.f);
		status("system_book_skill_cache_map", "Caches on map", player.m_skillFull.intuition > 50.f);
	}
	
	// The absolute bonuses of the rest of the equipment: the rings show theirs under their windows (drawDualRingPerks)
	for(const auto & [type, key, shortKey] : g_bookModifiers) {
		float value = getEquipmentBaseModifier(type);
		for(EquipmentSlot slot : g_bookRingSlots) {
			if(const Entity * ring = entities.get(player.equiped[slot])) {
				value -= itemModifier(*ring, type);
			}
		}
		modifier(dualLocalised(key, key), dualLocalised(shortKey, shortKey), long(std::lround(value)), false, true);
	}
	
	return rows;
}

//! Draws the current page of the middle of the left page and returns the number of pages
static int drawDualStats(Vec2f bookPos, float scale) {
	
	// The pages: the vitals, then the details as many rows at a time as fit (at least one)
	std::vector<std::vector<DualStatsRow>> pages(1, dualVitalRows());
	std::vector<DualStatsRow> details = dualDetailRows();
	if(!details.empty()) {
		// The original may have no details at all: no empty page then
		pages.emplace_back();
	}
	Font * detailFont = dualStatsPageFont(details, false, scale);
	float y = DualStatsTop;
	for(DualStatsRow & row : details) {
		const float height = dualStatsRowHeight(row, detailFont, scale);
		if(!pages.back().empty() && y + height > DualStatsBottom) {
			pages.emplace_back();
			y = DualStatsTop;
		}
		pages.back().push_back(std::move(row));
		y += height;
	}
	
	const int count = int(pages.size());
	g_dualStatsPage = glm::clamp(g_dualStatsPage, 0, count - 1);
	
	const std::vector<DualStatsRow> & rows = pages[size_t(g_dualStatsPage)];
	Font * font = dualStatsPageFont(rows, g_dualStatsPage == 0, scale);
	y = DualStatsTop;
	for(const DualStatsRow & row : rows) {
		const float height = dualStatsRowHeight(row, font, scale);
		if(y + height > DualStatsBottom) {
			break; // the vitals have at most 6 rows with the bar, they fit
		}
		drawDualStatsRow(row, font, bookPos, scale, y);
		y += height;
	}
	
	return count;
}

void StatsPage::manageStats()
{
	long FLYING_OVER = 0;
	
	ARX_PLAYER_ComputePlayerFullStats();

	Vec2f bookPos = g_bookRect.topLeft();
	float scale = g_bookScale;
	
	{
		std::stringstream ss;
		ss << getLocalised("system_charsheet_player_lvl") << " " << std::setw(3) << player.level;
		UNICODE_ARXDrawTextCenter(hFontInBook, bookPos + Vec2f(301, 10) * scale, ss.str(), Color::black);
	}
	
	{
		const bool maximum = player.level >= ARX_PLAYER_MaxLevel();
		const long levelEnd = GetXPforLevel(maximum ? player.level : player.level + 1);
		const float progress = ARX_PLAYER_ExperienceProgress();
		const Rectf bar(bookPos + Vec2f(357.f, 11.f) * scale, 125.f * scale, 6.f * scale);
		EERIEDrawBitmap(bar, 0.f, nullptr, Color(60, 40, 20));
		const Rectf fill(bar.left + scale, bar.top + scale,
		                 bar.left + scale + (bar.width() - 2.f * scale) * progress, bar.bottom - scale);
		if(progress > 0.f) {
			EERIEDrawBitmap(fill, 0.f, nullptr, Color(40, 125, 175));
		}
		std::string text = maximum ? dualLocalised("system_book_max_level", "Maximum level")
		                          : dualLocalised("system_book_xp_remaining", "Remaining") + " "
		                            + std::to_string(std::max(0l, levelEnd - player.xp));
		Font * font = hFontInBook;
		if(float(font->getTextSize(text).advance()) > bar.width() && hFontControls) {
			font = hFontControls;
		}
		UNICODE_ARXDrawTextCenter(font, bookPos + Vec2f(419.5f, 18.f) * scale, text, Color::black);
	}
	
	if(MouseInBookRect(bookPos + Vec2f(357, 11) * scale, Vec2f(125, 20) * scale)) {
		FLYING_OVER = WND_XP;
	}
	
	{
		Vec2f attribAreaSize = Vec2f(32, 45) * scale;
		if(MouseInBookRect(bookPos + Vec2f(41, 62) * scale, attribAreaSize)) {
			FLYING_OVER = WND_AC;
		} else if(MouseInBookRect(bookPos + Vec2f(41, 120) * scale, attribAreaSize)) {
			FLYING_OVER = WND_RESIST_MAGIC;
		} else if(MouseInBookRect(bookPos + Vec2f(41, 178) * scale, attribAreaSize)) {
			FLYING_OVER = WND_RESIST_POISON;
		} else if(MouseInBookRect(bookPos + Vec2f(211, 62) * scale, attribAreaSize)) {
			FLYING_OVER = WND_HP;
		} else if(MouseInBookRect(bookPos + Vec2f(211, 120) * scale, attribAreaSize)) {
			FLYING_OVER = WND_MANA;
		} else if(MouseInBookRect(bookPos + Vec2f(211, 178) * scale, attribAreaSize)) {
			FLYING_OVER = WND_DAMAGE;
		}
	}
	
	if(player.Attribute_Redistribute != 0 || ARXmenu.mode() == Mode_CharacterCreation) {
		
		// Main Player Attributes
		if(CheckAttributeClick(bookPos + Vec2f(282, 31) * scale, &player.m_attribute.strength, g_bookResouces.ic_strength)) {
			FLYING_OVER = BOOK_STRENGTH;
			cursorSetRedistribute(player.Attribute_Redistribute);
		}
		
		if(CheckAttributeClick(bookPos + Vec2f(331, 31) * scale, &player.m_attribute.mind, g_bookResouces.ic_mind)) {
			FLYING_OVER = BOOK_MIND;
			cursorSetRedistribute(player.Attribute_Redistribute);
		}
		
		if(CheckAttributeClick(bookPos + Vec2f(380, 31) * scale, &player.m_attribute.dexterity, g_bookResouces.ic_dexterity)) {
			FLYING_OVER = BOOK_DEXTERITY;
			cursorSetRedistribute(player.Attribute_Redistribute);
		}
		
		if(CheckAttributeClick(bookPos + Vec2f(429, 31) * scale, &player.m_attribute.constitution, g_bookResouces.ic_constitution)) {
			FLYING_OVER = BOOK_CONSTITUTION;
			cursorSetRedistribute(player.Attribute_Redistribute);
		}
		
	}
	
	if(player.Skill_Redistribute != 0 || ARXmenu.mode() == Mode_CharacterCreation) {
		
		if(CheckSkillClick(bookPos + Vec2f(293, 113) * scale, &player.m_skill.stealth, g_bookResouces.ic_stealth, player.m_skillOld.stealth)) {
			FLYING_OVER = BOOK_STEALTH;
			cursorSetRedistribute(player.Skill_Redistribute);
		}
		
		if(CheckSkillClick(bookPos + Vec2f(356, 113) * scale, &player.m_skill.mecanism, g_bookResouces.ic_mecanism, player.m_skillOld.mecanism)) {
			FLYING_OVER = BOOK_MECANISM;
			cursorSetRedistribute(player.Skill_Redistribute);
		}
		
		if(CheckSkillClick(bookPos + Vec2f(419, 113) * scale, &player.m_skill.intuition, g_bookResouces.ic_intuition, player.m_skillOld.intuition)) {
			FLYING_OVER = BOOK_INTUITION;
			cursorSetRedistribute(player.Skill_Redistribute);
		}
		
		if(CheckSkillClick(bookPos + Vec2f(293, 166) * scale, &player.m_skill.etheralLink, g_bookResouces.ic_etheral_link, player.m_skillOld.etheralLink)) {
			FLYING_OVER = BOOK_ETHERAL_LINK;
			cursorSetRedistribute(player.Skill_Redistribute);
		}
		
		if(CheckSkillClick(bookPos + Vec2f(356, 166) * scale, &player.m_skill.objectKnowledge, g_bookResouces.ic_object_knowledge, player.m_skillOld.objectKnowledge)) {
			FLYING_OVER = BOOK_OBJECT_KNOWLEDGE;
			cursorSetRedistribute(player.Skill_Redistribute);
			if(eeMouseDown1()) {
				ARX_INVENTORY_IdentifyAll();
				ARX_EQUIPMENT_IdentifyAll();
			}
			ARX_PLAYER_ComputePlayerFullStats();
		}
		
		if(CheckSkillClick(bookPos + Vec2f(419, 166) * scale, &player.m_skill.casting, g_bookResouces.ic_casting, player.m_skillOld.casting)) {
			FLYING_OVER = BOOK_CASTING;
			cursorSetRedistribute(player.Skill_Redistribute);
		}
		
		if(CheckSkillClick(bookPos + Vec2f(293, 220) * scale, &player.m_skill.closeCombat, g_bookResouces.ic_close_combat, player.m_skillOld.closeCombat)) {
			FLYING_OVER = BOOK_CLOSE_COMBAT;
			cursorSetRedistribute(player.Skill_Redistribute);
		}
		
		if(CheckSkillClick(bookPos + Vec2f(356, 220) * scale, &player.m_skill.projectile, g_bookResouces.ic_projectile, player.m_skillOld.projectile)) {
			FLYING_OVER = BOOK_PROJECTILE;
			cursorSetRedistribute(player.Skill_Redistribute);
		}
		
		if(CheckSkillClick(bookPos + Vec2f(419, 220) * scale, &player.m_skill.defense, g_bookResouces.ic_defense, player.m_skillOld.defense)) {
			FLYING_OVER = BOOK_DEFENSE;
			cursorSetRedistribute(player.Skill_Redistribute);
		}
		
	} else {
		
		if(MouseInBookRect(bookPos + Vec2f(282, 31) * scale, Vec2f(32, 32) * scale)) {
			FLYING_OVER = BOOK_STRENGTH;
		} else if(MouseInBookRect(bookPos + Vec2f(331, 31) * scale, Vec2f(32, 32) * scale)) {
			FLYING_OVER = BOOK_MIND;
		} else if(MouseInBookRect(bookPos + Vec2f(380, 31) * scale, Vec2f(32, 32) * scale)) {
			FLYING_OVER = BOOK_DEXTERITY;
		} else if(MouseInBookRect(bookPos + Vec2f(429, 31) * scale, Vec2f(32, 32) * scale)) {
			FLYING_OVER = BOOK_CONSTITUTION;
		}
		if(MouseInBookRect(bookPos + Vec2f(292, 113) * scale, Vec2f(32, 32) * scale)) {
			FLYING_OVER = BOOK_STEALTH;
		} else if(MouseInBookRect(bookPos + Vec2f(356, 113) * scale, Vec2f(32, 32) * scale)) {
			FLYING_OVER = BOOK_MECANISM;
		} else if(MouseInBookRect(bookPos + Vec2f(419, 113) * scale, Vec2f(32, 32) * scale)) {
			FLYING_OVER = BOOK_INTUITION;
		} else if(MouseInBookRect(bookPos + Vec2f(292, 166) * scale, Vec2f(32, 32) * scale)) {
			FLYING_OVER = BOOK_ETHERAL_LINK;
		} else if(MouseInBookRect(bookPos + Vec2f(356, 166) * scale, Vec2f(32, 32) * scale)) {
			FLYING_OVER = BOOK_OBJECT_KNOWLEDGE;
		} else if(MouseInBookRect(bookPos + Vec2f(419, 166) * scale, Vec2f(32, 32) * scale)) {
			FLYING_OVER = BOOK_CASTING;
		} else if(MouseInBookRect(bookPos + Vec2f(292, 220) * scale, Vec2f(32, 32) * scale)) {
			FLYING_OVER = BOOK_CLOSE_COMBAT;
		} else if(MouseInBookRect(bookPos + Vec2f(356, 220) * scale, Vec2f(32, 32) * scale)) {
			FLYING_OVER = BOOK_PROJECTILE;
		} else if(MouseInBookRect(bookPos + Vec2f(419, 220) * scale, Vec2f(32, 32) * scale)) {
			FLYING_OVER = BOOK_DEFENSE;
		}
		
	}
	
	
	if(g_dualScreenLayout && (player.Attribute_Redistribute > 0 || player.Skill_Redistribute > 0)) {
		// Dual screen (owner decision 19.10): the points left to spend, on the ornament between the attributes and the
		// skills of the right page (book units 80..110, under the attribute values at 63, above the skills at 113)
		const auto points = [](std::string_view key, std::string_view fallback, long value) {
			std::string text(getLocalised(key, fallback));
			size_t pos = text.find("%d");
			if(pos != std::string::npos) {
				text.replace(pos, 2, std::to_string(value));
			} else {
				text += ' ' + std::to_string(value);
			}
			return text;
		};
		std::string text;
		if(player.Attribute_Redistribute > 0) {
			text = points("system_book_points_attributes", "Points: %d", long(player.Attribute_Redistribute));
		}
		if(player.Skill_Redistribute > 0) {
			text += (text.empty() ? "" : "   ")
			        + points("system_book_points_skills", "Skill pts: %d", long(player.Skill_Redistribute));
		}
		UNICODE_ARXDrawTextCenter(hFontInBook, bookPos + Vec2f(371.f, 88.f) * scale, text, Color(140, 20, 10));
	}
	
	if(!flyover[FLYING_OVER].empty()) {
		
		int t = Random::get(0, 2);
		
		pTextManage->Clear();
		
		std::string toDisplay;
		if(FLYING_OVER == WND_XP && (!portGameplay() || player.level < ARX_PLAYER_MaxLevel())) {
			std::stringstream ss;
			ss << getLocalised(flyover[WND_XP]) << " " << std::setw(8) << GetXPforLevel(player.level + 1) - player.xp;
			toDisplay = ss.str();
		} else {
			toDisplay = getLocalised(flyover[FLYING_OVER]);
			if(FLYING_OVER == BOOK_OBJECT_KNOWLEDGE && portGameplay()) {
				toDisplay += " ";
				toDisplay += getLocalised("system_arrow_skill_hint");
			}
		}
		
		if(g_dualScreenLayout) {
			setDualTopScreenHint(std::move(toDisplay), Color(232, 204, 143));
		} else {
			UNICODE_ARXDrawTextCenteredScroll(hFontInGame,
				float(g_size.width()) * 0.5f,
				4,
				float(g_size.center().x) * 0.82f,
				std::move(toDisplay),
				Color(232 + t, 204 + t, 143 + t),
				1s,
				0.01f,
				3,
				0);
		}
	}
	
	//------------------------------
	
	{
	Vec2f pos = bookPos + Vec2f(294, 63) * scale;
	
	std::stringstream ss3;
	ss3 << std::setw(3) << std::setprecision(0) << std::fixed << player.m_attributeFull.strength;
	appendHungerPenalty(ss3, ARX_PLAYER_HungerAttributePenalty().strength);
	
	Color color = attributeModToColor(player.m_attributeMod.strength);
	
	if(ARXmenu.mode() == Mode_CharacterCreation) {
		if(player.m_attributeFull.strength == 6)
			color = Color::red;
	}
	
	UNICODE_ARXDrawTextCenter(hFontInBook, pos, ss3.str(), color);
	}
	
	{
	Vec2f pos = bookPos + Vec2f(343, 63) * scale;
	
	std::stringstream ss3;
	ss3 << std::setw(3) << std::setprecision(0) << std::fixed << player.m_attributeFull.mind;
	appendHungerPenalty(ss3, ARX_PLAYER_HungerAttributePenalty().mind);
	
	Color color = attributeModToColor(player.m_attributeMod.mind);
	
	if(ARXmenu.mode() == Mode_CharacterCreation) {
		if(player.m_attributeFull.mind == 6)
			color = Color::red;
	}
	
	UNICODE_ARXDrawTextCenter(hFontInBook, pos, ss3.str(), color);
	}
	
	{
	Vec2f pos = bookPos + Vec2f(393, 63) * scale;
	
	std::stringstream ss3;
	ss3 << std::setw(3) << std::setprecision(0) << std::fixed << player.m_attributeFull.dexterity;
	appendHungerPenalty(ss3, ARX_PLAYER_HungerAttributePenalty().dexterity);
	
	Color color = attributeModToColor(player.m_attributeMod.dexterity);
	
	if(ARXmenu.mode() == Mode_CharacterCreation) {
		if(player.m_attributeFull.dexterity == 6)
			color = Color::red;
	}
	
	UNICODE_ARXDrawTextCenter(hFontInBook, pos, ss3.str(), color);
	}
	
	{
	Vec2f pos = bookPos + Vec2f(441, 63) * scale;
	
	std::stringstream ss3;
	ss3 << std::setw(3) << std::setprecision(0) << std::fixed << player.m_attributeFull.constitution;
	appendHungerPenalty(ss3, ARX_PLAYER_HungerAttributePenalty().constitution);
	
	Color color = attributeModToColor(player.m_attributeMod.constitution);
	
	if(ARXmenu.mode() == Mode_CharacterCreation) {
		if(player.m_attributeFull.constitution == 6)
			color = Color::red;
	}
	
	UNICODE_ARXDrawTextCenter(hFontInBook, pos, ss3.str(), color);
	}
	
	// Player Skills
	{
	Vec2f pos = bookPos + Vec2f(305, 144) * scale;
	
	std::stringstream ss3;
	ss3 << std::setw(3) << std::setprecision(0) << std::fixed << player.m_skillFull.stealth;
	
	Color color = attributeModToColor(player.m_skillMod.stealth);
	
	if(ARXmenu.mode() == Mode_CharacterCreation) {
		if(player.m_skill.stealth == 0)
			color = Color::red;
	}
	
	UNICODE_ARXDrawTextCenter(hFontInBook, pos, ss3.str(), color);
	}
	
	{
		Vec2f pos = bookPos + Vec2f(369, 144) * scale;
	
	std::stringstream ss3;
	ss3 << std::setw(3) << std::setprecision(0) << std::fixed << player.m_skillFull.mecanism;
	
	Color color = attributeModToColor(player.m_skillMod.mecanism);
	
	if(ARXmenu.mode() == Mode_CharacterCreation) {
		if(player.m_skill.mecanism == 0)
			color = Color::red;
	}
	
	UNICODE_ARXDrawTextCenter(hFontInBook, pos, ss3.str(), color);
	}
	
	{
	Vec2f pos = bookPos + Vec2f(433, 144) * scale;
	
	std::stringstream ss3;
	ss3 << std::setw(3) << std::setprecision(0) << std::fixed << player.m_skillFull.intuition;
	
	Color color = attributeModToColor(player.m_skillMod.intuition);
	
	if(ARXmenu.mode() == Mode_CharacterCreation) {
		if(player.m_skill.intuition == 0)
			color = Color::red;
	}

	UNICODE_ARXDrawTextCenter(hFontInBook, pos, ss3.str(), color);
	}
	
	{
	Vec2f pos = bookPos + Vec2f(305, 198) * scale;
	
	std::stringstream ss3;
	ss3 << std::setw(3) << std::setprecision(0) << std::fixed << player.m_skillFull.etheralLink;
	
	Color color = attributeModToColor(player.m_skillMod.etheralLink);
	
	if(ARXmenu.mode() == Mode_CharacterCreation) {
		if(player.m_skill.etheralLink == 0)
			color = Color::red;
	}

	UNICODE_ARXDrawTextCenter(hFontInBook, pos, ss3.str(), color);
	}
	
	{
	Vec2f pos = bookPos + Vec2f(369, 198) * scale;
	
	std::stringstream ss3;
	ss3 << std::setw(3) << std::setprecision(0) << std::fixed << player.m_skillFull.objectKnowledge;
	
	Color color = attributeModToColor(player.m_skillMod.objectKnowledge);
	
	if(ARXmenu.mode() == Mode_CharacterCreation) {
		if(player.m_skill.objectKnowledge == 0)
			color = Color::red;
	}
	
	UNICODE_ARXDrawTextCenter(hFontInBook, pos, ss3.str(), color);
	}
	
	{
	Vec2f pos = bookPos + Vec2f(433, 198) * scale;
	
	std::stringstream ss3;
	ss3 << std::setw(3) << std::setprecision(0) << std::fixed << player.m_skillFull.casting;
	
	Color color = attributeModToColor(player.m_skillMod.casting);
	
	if(ARXmenu.mode() == Mode_CharacterCreation) {
		if(player.m_skill.casting == 0)
			color = Color::red;
	}

	UNICODE_ARXDrawTextCenter(hFontInBook, pos, ss3.str(), color);
	}
	
	{
	Vec2f pos = bookPos + Vec2f(305, 253) * scale;
	
	std::stringstream ss3;
	ss3 << std::setw(3) << std::setprecision(0) << std::fixed << player.m_skillFull.closeCombat;
	
	Color color = attributeModToColor(player.m_skillMod.closeCombat);
	
	if(ARXmenu.mode() == Mode_CharacterCreation) {
		if(player.m_skill.closeCombat == 0)
			color = Color::red;
	}

	UNICODE_ARXDrawTextCenter(hFontInBook, pos, ss3.str(), color);
	}

	{
	Vec2f pos = bookPos + Vec2f(369, 253) * scale;
	
	std::stringstream ss3;
	ss3 << std::setw(3) << std::setprecision(0) << std::fixed << player.m_skillFull.projectile;
	
	Color color = attributeModToColor(player.m_skillMod.projectile);
	
	if(ARXmenu.mode() == Mode_CharacterCreation) {
		if(player.m_skill.projectile == 0)
			color = Color::red;
	}

	UNICODE_ARXDrawTextCenter(hFontInBook, pos, ss3.str(), color);
	}
	
	{
	Vec2f pos = bookPos + Vec2f(433, 253) * scale;
	
	std::stringstream ss3;
	ss3 << std::setw(3) << std::setprecision(0) << std::fixed << player.m_skillFull.defense;
	
	Color color = attributeModToColor(player.m_skillMod.defense);
	
	if(ARXmenu.mode() == Mode_CharacterCreation) {
		if(player.m_skill.defense == 0)
			color = Color::red;
	}
	
	UNICODE_ARXDrawTextCenter(hFontInBook, pos, ss3.str(), color);
	}
	
	// Secondary Attributes
	{
		Vec2f pos = bookPos + Vec2f(227, 90) * scale;
		std::string value = std::to_string(long(std::ceil(player.lifePool.max)));
		Color color = attributeModToColor(player.lifePool.max - player.m_lifeMaxWithoutMods);
		UNICODE_ARXDrawTextCenter(hFontInBook, pos, value, color);
	}
	
	{
		Vec2f pos = bookPos + Vec2f(227, 150) * scale;
		std::string value = std::to_string(long(std::ceil(player.manaPool.max)));
		Color color = attributeModToColor(player.manaPool.max - player.m_manaMaxWithoutMods);
		UNICODE_ARXDrawTextCenter(hFontInBook, pos, value, color);
	}
	
	{
		Vec2f pos = bookPos + Vec2f(227, 210) * scale;
		std::string value = std::to_string(long(std::ceil(player.m_miscFull.damages)));
		Color color = attributeModToColor(player.m_miscMod.damages);
		UNICODE_ARXDrawTextCenter(hFontInBook, pos, value, color);
	}
	
	{
		Vec2f pos = bookPos + Vec2f(54, 90) * scale;
		std::string value = std::to_string(long(std::ceil(player.m_miscFull.armorClass)));
		Color color = attributeModToColor(player.m_miscMod.armorClass);
		UNICODE_ARXDrawTextCenter(hFontInBook, pos, value, color);
	}
	
	{
		Vec2f pos = bookPos + Vec2f(54, 150) * scale;
		std::string value = std::to_string(long(std::ceil(player.m_miscFull.resistMagic)));
		Color color = attributeModToColor(player.m_miscMod.resistMagic);
		UNICODE_ARXDrawTextCenter(hFontInBook, pos, value, color);
	}
	
	{
		Vec2f pos = bookPos + Vec2f(54, 210) * scale;
		std::string value = std::to_string(long(std::ceil(player.m_miscFull.resistPoison)));
		Color color = attributeModToColor(player.m_miscMod.resistPoison);
		UNICODE_ARXDrawTextCenter(hFontInBook, pos, value, color);
	}
	
	if(g_dualScreenLayout) {
		// A tap on the middle of the left page turns to its next page (also up/down, navigateDualPage)
		if(eeMouseDown1() && MouseInBookRect(bookPos + Vec2f(DualStatsLeft, DualStatsTop - 2.f) * scale,
		                                     Vec2f(DualStatsRight - DualStatsLeft, 158.f) * scale)) {
			ARX_SOUND_PlayInterface(g_snd.BOOK_PAGE_TURN, Random::getf(0.9f, 1.1f));
			g_dualStatsPage = (g_dualStatsPage + 1) % std::max(g_dualStatsPageCount, 1);
		}
		g_dualStatsPageCount = drawDualStats(bookPos, scale);
		const std::string pageNumber = std::to_string(g_dualStatsPage + 1) + '/' + std::to_string(g_dualStatsPageCount);
		UNICODE_ARXDrawTextCenter(hFontControls ? hFontControls : hFontInBook,
		                          bookPos + Vec2f(140.f, DualStatsPageNumberY) * scale, pageNumber, Color::gray(0.35f));
	}
	
	RenderBookPlayerCharacter();
	
}

//! Draws an equipped ring in its window of the character page, at bookOffset (book units), and makes it pickable
static void renderBookRing(Entity & ring, Vec2f bookOffset) {
	
	TextureContainer * tc = ring.m_icon;
	if(!tc) {
		return;
	}
	
	TextureContainer * halo = NeedHalo(&ring) ? tc->getHalo() : nullptr;
	
	ring.bbox2D.min = g_bookRect.topLeft() + bookOffset * g_bookScale;
	
	if(halo) {
		ARX_INTERFACE_HALO_Render(ring.halo.color, ring.halo.flags, halo, ring.bbox2D.min, Vec2f(g_bookScale));
	}
	
	Color color = (ring.poisonous && ring.poisonous_count != 0) ? Color::green : Color::white;
	DrawBookInterfaceItem(tc, ring.bbox2D.min, color, 0);
	
	ring.bbox2D.max = ring.bbox2D.min + Vec2f(tc->size()) * g_bookScale;
	
	ring.ioflags |= IO_ICONIC;
}

//! The left ring window of char_sheet_book (book units): the light frame around the dark hole the ring sits in
const Rectf BookRingWindow(Vec2f(47.f, 243.f), Vec2f(87.f, 280.f));
//! Where a ring icon sits in its window: EQUIP_SLOT_RING_LEFT is drawn at (50, 246)
const Vec2f BookRingIconInWindow(3.f, 3.f);

/*!
 * Dual screen: an extra ring slot (decisions/0025). The window is the left ring window cut out of the page texture,
 * drawn at iconPos - BookRingIconInWindow; until the slot opens it is greyed out and its level is written above it.
 */
static void renderExtraRingSlot(EquipmentSlot slot, Vec2f iconPos, std::string_view lockedLabel) {
	
	Vec2f bookPos = g_bookRect.topLeft();
	float scale = g_bookScale;
	bool open = isRingSlotOpen(slot);
	
	TextureContainer * page = g_bookResouces.playerbook;
	Vec2f windowPos = iconPos - BookRingIconInWindow;
	Rectf rect(bookPos + windowPos * scale, BookRingWindow.width() * scale, BookRingWindow.height() * scale);
	Vec2f pageSize(page->m_size);
	EERIEDrawBitmap_uv(rect, 0.f, page, open ? Color::white : Color::gray(0.4f),
	                   BookRingWindow.left / pageSize.x, BookRingWindow.top / pageSize.y,
	                   BookRingWindow.right / pageSize.x, BookRingWindow.bottom / pageSize.y);
	
	Entity * ring = entities.get(player.equiped[slot]);
	if(ring) {
		// A ring stays in a slot that is closed again (cannot happen: the level does not go down)
		renderBookRing(*ring, iconPos);
	} else if(!open) {
		// Above the window, in the smaller font if the book one is wider than the window pitch (50 book units)
		std::string_view text = getLocalised(lockedLabel);
		Font * font = hFontInBook;
		if(hFontControls && float(font->getTextSize(text).advance()) > 48.f * scale) {
			font = hFontControls;
		}
		Vec2f pos = bookPos + Vec2f(windowPos.x + BookRingWindow.width() / 2.f, windowPos.y - 2.f) * scale;
		pos.y -= float(font->getLineHeight());
		UNICODE_ARXDrawTextCenter(font, pos, text, Color::gray(0.25f));
	}
}

void StatsPage::RenderBookPlayerCharacter() {
	
	// TODO use assert ?
	if(!entities.player()->obj)
		return;
	
	float scale = g_bookScale;
	Vec2f bookPos = g_bookRect.topLeft();
	
	Rect rec;
	if(ARXmenu.mode() == Mode_CharacterCreation) {
		
		rec = Rect(Vec2i(bookPos + Vec2f(23.f, 5.f) * scale),
		           Vec2i(bookPos + Vec2f(233.f, 236.f) * scale));
		if(!g_dualScreenLayout) {
			Rect windowRec = uiToWindowRect(rec);
			GRenderer->Clear(Renderer::DepthBuffer, Color(), 1.f, 1, &windowRec);

			Rect vp = Rect(Vec2i(bookPos + Vec2f(75.f, 5.f) * scale),
			               Vec2i(bookPos + Vec2f(212.f, 219.f) * scale));
			GRenderer->SetScissor(uiToWindowRect(vp));
		}

	} else {

		rec = Rect(Vec2i(bookPos + Vec2f(21.f, 5.f) * scale),
		           Vec2i(bookPos + Vec2f(253.f, 274.f) * scale));
		if(!g_dualScreenLayout) {
			Rect windowRec = uiToWindowRect(rec);
			GRenderer->Clear(Renderer::DepthBuffer, Color(), 1.f, 1, &windowRec);
		}
		rec.right -= s32(50.f * scale);

	}
	
	EERIE_LIGHT eLight1;
	eLight1.pos = Vec3f(50.f, 50.f, 200.f);
	eLight1.m_exists = true;
	eLight1.rgb = Color3f(0.15f, 0.06f, 0.003f);
	eLight1.intensity = 8.8f;
	eLight1.fallstart = 2020;
	eLight1.fallend = eLight1.fallstart + 60;
	RecalcLight(&eLight1);
	
	EERIE_LIGHT eLight2;
	eLight2.m_exists = true;
	eLight2.pos = Vec3f(-50.f, -50.f, -200.f);
	eLight2.rgb = Color3f::gray(0.6f);
	eLight2.intensity = 3.8f;
	eLight2.fallstart = 0;
	eLight2.fallend = eLight2.fallstart + 3460.f;
	RecalcLight(&eLight2);
	
	EERIE_LIGHT * SavePDL[2];
	SavePDL[0] = g_culledDynamicLights[0];
	SavePDL[1] = g_culledDynamicLights[1];
	size_t iSavePDL = g_culledDynamicLightsCount;
	
	g_culledDynamicLights[0] = &eLight1;
	g_culledDynamicLights[1] = &eLight2;
	g_culledDynamicLightsCount = 2;
	
	Camera bookcam;
	bookcam.angle = Anglef();
	bookcam.m_pos = Vec3f(0.f);
	bookcam.focal = 520.f;
	bookcam.cdepth = 2200.f;
	
	Camera * oldcam = g_camera;
	if(g_dualScreenLayout) {
		// Dual screen: the character stands large on the top screen over a dark backdrop instead of on the book page
		Rect scene = sceneViewportRect();
		GRenderer->SetScissor(Rect());
		GRenderer->setLogical2DSize(Vec2i(640, 480));
		GRenderer->SetViewport(scene);
		{
			UseRenderState state(render2D().noBlend());
			EERIEDrawFill2DRectDegrad(Vec2f(0.f, 0.f), Vec2f(640.f, 480.f), 0.f, Color(34, 24, 14), Color(6, 4, 2));
		}
		GRenderer->Clear(Renderer::DepthBuffer, Color(), 1.f, 1, &scene);
		PrepareCamera(&bookcam, scene, scene.center());
	} else {
		PrepareCamera(&bookcam, uiToWindowRect(Rect(g_bookRect)), uiToWindowPoint(rec.center()));
	}
	
	GRenderer->SetAntialiasing(true);
	
	Anglef ePlayerAngle;
	Vec3f pos;
	if(ARXmenu.mode() == Mode_CharacterCreation) {
		
		switch(player.skin) {
			case 0:
				ePlayerAngle.setYaw(-25.f);
				break;
			case 1:
				ePlayerAngle.setYaw(-10.f);
				break;
			case 2:
				ePlayerAngle.setYaw(20.f);
				break;
			case 3:
				ePlayerAngle.setYaw(35.f);
				break;
		}
		
		pos = Vec3f(8, 162, 75);
		if(g_dualScreenLayout) {
			// Further away and higher: head to hips framed for the wide 320x240 top screen
			pos = Vec3f(8.f, 134.f, 140.f);
		}
		eLight1.pos.z = -90.f;
		
	} else {
		
		ePlayerAngle.setYaw(-20.f);
		pos = Vec3f(20.f, 96.f, 260.f);
		
		ARX_EQUIPMENT_AttachPlayerWeaponToHand();
	}
	
	bool ti = player.m_improve;
	player.m_improve = false;
	
	
	float invisibility = entities.player()->invisibility;
	
	if(invisibility > 0.5f)
		invisibility = 0.5f;
	
	IN_BOOK_DRAW = 1;
	auto vertexlist = entities.player()->obj->vertexWorldPositions;
	
	arx_assert(player.bookAnimation[0].cur_anim);
	
	{
		EERIE_3DOBJ * eobj = entities.player()->obj;
		AnimationDuration time = toAnimationDuration(g_platformTime.lastFrameDuration());
		
		EERIEDrawAnimQuatUpdate(eobj, player.bookAnimation, ePlayerAngle, pos, time, nullptr, true);
		EERIEDrawAnimQuatRender(eobj, pos, nullptr, invisibility);
	}
	
	IN_BOOK_DRAW = 0;
	
	Halo_Render();
	
	PopAllTriangleListOpaque(render3D().fog(false));
	PopAllTriangleListTransparency();
	
	g_culledDynamicLights[0] = SavePDL[0];
	g_culledDynamicLights[1] = SavePDL[1];
	g_culledDynamicLightsCount = iSavePDL;
	
	entities.player()->obj->vertexWorldPositions = vertexlist;
	vertexlist.clear();
	
	player.m_improve = ti;
	
	if(ARXmenu.mode() == Mode_CharacterCreation) {
		GRenderer->SetScissor(Rect());
	}
	
	GRenderer->SetAntialiasing(false);
	
	PrepareCamera(oldcam, sceneViewportRect());
	// Keeps the scene projection centre, then returns to the UI viewport in dual-screen mode
	if(g_dualScreenLayout) {
		GRenderer->SetViewport(uiToWindowRect(g_size));
		GRenderer->setLogical2DSize(Vec2i(640, 480));
	}
	
	player.bookAnimation[0].cur_anim = herowaitbook;
	
	// Dual-screen: the character is drawn at half scale, so its boxes are scaled to canvas units
	const float bookUnit = g_dualScreenLayout ? 2.f : 1.f;
	if(Entity * weapon = entities.get(player.equiped[EQUIP_SLOT_WEAPON])) {
		if(weapon->type_flags & OBJECT_TYPE_2H) {
			player.bookAnimation[0].cur_anim = herowait_2h;
		}
		// TODO workaround for bbox2D being relative to viewport
		weapon->bbox2D.min = bookPos + weapon->bbox2D.min * bookUnit;
		weapon->bbox2D.max = bookPos + weapon->bbox2D.max * bookUnit;
	}
	
	if(Entity * shield = entities.get(player.equiped[EQUIP_SLOT_SHIELD])) {
		// TODO workaround for bbox2D being relative to viewport
		shield->bbox2D.min = bookPos + shield->bbox2D.min * bookUnit;
		shield->bbox2D.max = bookPos + shield->bbox2D.max * bookUnit;
	}
	
	if(Entity * tod = entities.get(player.equiped[EQUIP_SLOT_ARMOR])) {
		tod->bbox2D.min = bookPos + Vec2f(90.f, 52.f) * scale;
		tod->bbox2D.max = bookPos + Vec2f(170.f, 118.f) * scale;
		tod->ioflags |= IO_ICONIC;
	}
	
	if(Entity * tod = entities.get(player.equiped[EQUIP_SLOT_LEGGINGS])) {
		// The extra ring windows (dual screen) start at 243, the leggings box ends above them so a tap on a ring
		// does not pick the leggings
		const float leggingsBottom = hasExtraRingSlots() ? 240.f : 265.f;
		tod->bbox2D.min = bookPos + Vec2f(110.f, 119.f) * scale;
		tod->bbox2D.max = bookPos + Vec2f(170.f, leggingsBottom) * scale;
		tod->ioflags |= IO_ICONIC;
	}
	
	if(Entity * tod = entities.get(player.equiped[EQUIP_SLOT_HELMET])) {
		tod->bbox2D.min = bookPos + Vec2f(115.f, 20.f) * scale;
		tod->bbox2D.max = bookPos + Vec2f(153.f, 51.f) * scale;
		tod->ioflags |= IO_ICONIC;
	}
	
	if(Entity * todraw = entities.get(player.equiped[EQUIP_SLOT_RING_LEFT])) {
		renderBookRing(*todraw, Vec2f(50.f, 246.f));
	}
	
	if(Entity * todraw = entities.get(player.equiped[EQUIP_SLOT_RING_RIGHT])) {
		renderBookRing(*todraw, Vec2f(200.f, 246.f));
	}
	
	// Dual screen: two more ring windows evenly between the base ones (owner, decisions/0025)
	if(hasExtraRingSlots()) {
		renderExtraRingSlot(EQUIP_SLOT_RING_3, Vec2f(100.f, 246.f), "system_book_ringslot_lvl3");
		renderExtraRingSlot(EQUIP_SLOT_RING_4, Vec2f(150.f, 246.f), "system_book_ringslot_lvl6");
	}
	
	if(g_dualScreenLayout) {
		static constexpr float ringX[] = { 50.f, 200.f, 100.f, 150.f }; // in the order of g_bookRingSlots
		for(size_t i = 0; i < std::size(g_bookRingSlots); i++) {
			if(const Entity * ring = entities.get(player.equiped[g_bookRingSlots[i]])) {
				drawDualRingPerks(*ring, Vec2f(ringX[i], 246.f));
			}
		}
	}
	
	if(!(ARXmenu.mode() == Mode_CharacterCreation))
		ARX_EQUIPMENT_AttachPlayerWeaponToBack();
	
}

bool StatsPage::CheckAttributeClick(Vec2f pos, float * val, TextureContainer * tc) {
	
	bool rval = false;
	float t = *val;
	
	float scale = g_bookScale;
	
	if(MouseInBookRect(pos, Vec2f(32, 32) * scale)) {
		
		rval = true;
		
		if((eeMousePressed1() || eeMousePressed2()) && tc) {
			DrawBookInterfaceItem(tc, pos, Color::white, 0.000001f);
		}
		
		if(eeMouseUp1()) {
			if(ARX_PLAYER_IncreaseAttribute(*val)) {
				t = *val;
				playReleaseSound();
			} else {
				playErrorSound();
			}
		}
		
		if(eeMouseUp2()) {
			if(ARXmenu.mode() == Mode_CharacterCreation) {
				if(t > 6 && player.level == 0) {
					player.Attribute_Redistribute++;
					t--;
					*val = t;
					playReleaseSound();
				} else {
					playErrorSound();
				}
			} else {
				playErrorSound();
			}
		}
		
	}
	
	return rval;
}

bool StatsPage::CheckSkillClick(Vec2f pos, float * val, TextureContainer * tc, float oldval) {
	
	bool rval = false;
	
	float t = *val;
	float ot = oldval;

	float scale = g_bookScale;
	
	if(MouseInBookRect(pos, Vec2f(32, 32) * scale)) {
		
		rval = true;
		
		if((eeMousePressed1() || eeMousePressed2()) && tc)
			DrawBookInterfaceItem(tc, pos, Color::white, 0.000001f);
		
		if(eeMouseUp1()) {
			if(ARX_PLAYER_IncreaseSkill(*val)) {
				t = *val;
				playReleaseSound();
			} else {
				playErrorSound();
			}
		}
		
		if(eeMouseUp2()) {
			if(ARXmenu.mode() == Mode_CharacterCreation) {
				if(t > ot && player.level == 0) {
					player.Skill_Redistribute++;
					t--;
					*val = t;
					playReleaseSound();
				} else {
					playErrorSound();
				}
			} else {
				playErrorSound();
			}
		}
		
	}
	
	return rval;
}

Color StatsPage::attributeModToColor(float modValue) {
	if(modValue < 0.f) {
		return Color::red;
	}
	if(modValue > 0.f) {
		return Color::blue;
	}
	return Color::black;
}

SpellsPage::SpellsPage()
	: m_currentTab(0)
{
}

void SpellsPage::manage() {
	
	DrawBookInterfaceItem(g_bookResouces.ptexspellbook, g_bookRect.topLeft(), Color::white, 0.9999f);
	drawLeftTabs();
	
	float scale = g_bookScale;
	
	Rect runeDrawRect = Rect(Vec2i((g_bookRect.topLeft() + Vec2f(29, 210) * scale)),
	                         s32(g_bookRect.width() * 0.43f), s32(g_bookRect.height() * 0.25f));
	
	ARX_SPELLS_UpdateBookSymbolDraw(runeDrawRect);
	gui::ARX_INTERFACE_ManageOpenedBook_Finish(Vec2f(uiMouse()), g_bookRect, g_bookScale);
	drawSpells();
	
}

void SpellsPage::drawLeftTabs() {

	long tab = -1;
	for(const SPELL_ICON & spellInfo : spellicons) {
		if(tab != spellInfo.level - 1 && isSpellInBook(spellInfo)) {
			PlayerBookPage::manageLeftTabs(spellInfo.level - 1, m_currentTab);
			tab = spellInfo.level - 1;
		}
	}

}

void SpellsPage::navigateTabs(int direction) {

	// The nearest tab in that direction among those drawLeftTabs() shows
	long target = -1;
	for(const SPELL_ICON & spellInfo : spellicons) {
		const long tab = spellInfo.level - 1;
		if(!isSpellInBook(spellInfo)) {
			continue;
		}
		if(direction > 0 && tab > m_currentTab && (target < 0 || tab < target)) {
			target = tab;
		} else if(direction < 0 && tab < m_currentTab && tab > target) {
			target = tab;
		}
	}

	if(target >= 0) {
		ARX_SOUND_PlayInterface(g_snd.BOOK_PAGE_TURN, Random::getf(0.9f, 1.1f));
		m_currentTab = target;
	}

}

void SpellsPage::drawSpells() const {
	
	// Now Draws Spells for this level...
	ARX_PLAYER_ComputePlayerFullStats();
	
	Vec2f tmpPos(0.f);
	
	// Two columns of up to two rows; a third row would cover the rune formula at the bottom of the page, so a
	// page with more spells (the dual-screen layout lists the secret ones) has three narrower columns
	long pageSpells = std::count_if(spellicons.begin(), spellicons.end(), [this](const SPELL_ICON & spellInfo) {
		return spellInfo.level == (m_currentTab + 1) && isSpellInBook(spellInfo);
	});
	const bool threeColumns = pageSpells > 4;
	const float columns = threeColumns ? 3.f : 2.f;
	const Vec2f gridOrigin = threeColumns ? Vec2f(50.f, 71.f) : Vec2f(73.f, 71.f);
	const Vec2f gridStep = threeColumns ? Vec2f(66.f, 70.f) : Vec2f(85.f, 70.f);
	
	for(const SPELL_ICON & spellInfo : spellicons) {
		
		if(spellInfo.level != (m_currentTab + 1) || !isSpellInBook(spellInfo)) {
			continue;
		}
		
		float scale = g_bookScale;
		Vec2f bookPos = g_bookRect.topLeft();
		Vec2f fPos = bookPos + gridOrigin * scale + tmpPos * gridStep * scale;
		long flyingover = 0;
		
		if(MouseInBookRect(fPos, Vec2f(48, 48) * scale)) {
			flyingover = 1;
			
			cursorSetInteraction();
			// Dual screen: centred over the page, where longer names (the secret spells') fit
			float nameCenter = g_dualScreenLayout ? 143.f : 111.f;
			UNICODE_ARXDrawTextCenter(hFontInBook, bookPos + Vec2f(nameCenter, 26.f) * scale,
			                          getLocalised(spellInfo.name), Color());
			
			const SpellType type = spellInfo.spellid;
			const bool combatAura = portGameplay()
			    && (type == SPELL_HARM || type == SPELL_LIFE_DRAIN || type == SPELL_MANA_DRAIN);
			const bool combatBuff = combatAura || (portGameplay()
			    && (type == SPELL_ARMOR || type == SPELL_FIRE_PROTECTION
			        || type == SPELL_COLD_PROTECTION || type == SPELL_BLESS));
			std::string description = std::string(getLocalised(spellInfo.description)) + "\n"
			    + dualLocalised("system_spell_mana_start", "Mana to cast") + ": "
			    + bookNumber(combatAura ? 0.f : ARX_SPELLS_GetManaCost(spellInfo.spellid, player.spellLevel())) + ".";
			if(combatBuff) {
				description += "\n" + dualLocalised("system_spell_combat_buff",
				    "Stays armed until cancelled. Effects activate only near enemies. No mana is spent while idle; activation outside combat is free. Different buff groups can be used together.");
			}
			if(g_dualScreenLayout) {
				setDualTopScreenHint(description, Color(232, 204, 143));
			} else {
				pTextManage->Clear();
				UNICODE_ARXDrawTextCenteredScroll(hFontInGame, float(g_size.center().x), 12,
				                                  float(g_size.center().x) * 0.82f,
				                                  std::move(description),
				                                  Color(232, 204, 143), 1s, 0.01f, 2, 0);
			}
			
			size_t count = spellInfo.symbols.size() -
			               std::count(spellInfo.symbols.begin(), spellInfo.symbols.end(), RUNE_NONE);
			Vec2f pos = bookPos + Vec2f(143.f - float(count) * 16.f, 242.f) * scale;
			for(Rune rune : spellInfo.symbols) {
				if(rune != RUNE_NONE) {
					DrawBookInterfaceItem(gui::necklace.pTexTab[rune], pos, Color::white, 0.000001f);
					pos.x += 32.f * scale;
				}
			}
			
		}
		
		if(spellInfo.tc) {
			
			UseRenderState state(render2D().blend(BlendZero, BlendInvSrcColor).alphaCutout());
			
			Color color;
			if(flyingover) {
				color = Color::white;
				
				if(eeMouseDown1()) {
					player.SpellToMemorize.bSpell = true;
					
					arx_assert(std::size(player.SpellToMemorize.iSpellSymbols) == std::size(spellInfo.symbols));
					for(size_t j = 0; j < std::size(spellInfo.symbols); j++) {
						player.SpellToMemorize.iSpellSymbols[j] = spellInfo.symbols[j];
					}
					
					player.SpellToMemorize.lTimeCreation = g_gameTime.now();
				}
			} else {
				color = Color(168, 208, 223);
			}
			
			DrawBookInterfaceItem(spellInfo.tc, fPos, color, 0.000001f);
			
		}
		
		tmpPos.x++;
		
		if(tmpPos.x >= columns) {
			tmpPos.x = 0;
			tmpPos.y++;
		}
		
	}
}

MapPage::MapPage()
	: m_currentLevel(0)
{
}

void MapPage::manage() {
	DrawBookInterfaceItem(g_bookResouces.questbook, g_bookRect.topLeft(), Color::white, 0.9999f);
	drawLeftTabs();
	drawMaps();
}

void MapPage::setMapLevel(long level) {
	m_currentLevel = level;
}

void MapPage::drawMaps() const {
	
	Vec2f bookPos = g_bookRect.topLeft();
	float scale = g_bookScale;
	
	Rect leftSide = Rect(Rectf(Vec2f(43.f, 56.f) * scale, Vec2f(248.f, 226.f) * scale) + bookPos);
	g_miniMap.showBookEntireMap(MapLevel(m_currentLevel), leftSide, scale);
	
	Rect rightSide = Rect(Rectf(Vec2f(263.f, 21) * scale, Vec2f(480, 291) * scale) + bookPos);
	g_miniMap.showBookMiniMap(getMapLevelForArea(g_currentArea), rightSide, scale);
	if(portGameplay()) {
		const long long deadline = respawnLatestMapDeadline(m_currentLevel);
		const auto clock = [](long long milliseconds) {
			const long long seconds = (std::max(0ll, milliseconds) + 999) / 1000;
			std::ostringstream text;
			text << seconds / 3600 << ':' << std::setfill('0') << std::setw(2) << (seconds / 60) % 60
			     << ':' << std::setw(2) << seconds % 60;
			return text.str();
		};
		if(deadline >= 0) {
			const std::string title = dualLocalised("system_book_respawn_countdown", "Respawn in");
			const std::string time = clock(deadline - toMsi(g_gameTime.now()));
			Font * font = hFontMenu ? hFontMenu : hFontControls;
			if(float(font->getTextSize(title).advance()) > 246.f * scale) font = hFontControls;
			UNICODE_ARXDrawTextCenter(font, bookPos + Vec2f(164.f, 224.f) * scale, title, Color::black);
			UNICODE_ARXDrawTextCenter(font, bookPos + Vec2f(164.f, 246.f) * scale, time, Color::black);
		}

	}

	
}

static constexpr long MapPageLastTab = 7;

void MapPage::drawLeftTabs() {

	for(long i = 0; i <= MapPageLastTab; i++) {
		PlayerBookPage::manageLeftTabs(i, m_currentLevel);
	}

}

void MapPage::navigateTabs(int direction) {

	const long level = glm::clamp(m_currentLevel + long(direction), 0l, MapPageLastTab);
	if(level != m_currentLevel) {
		ARX_SOUND_PlayInterface(g_snd.BOOK_PAGE_TURN, Random::getf(0.9f, 1.1f));
		m_currentLevel = level;
	}

}

void QuestBookPage::manage() {
	
	// Cache the questbook data
	if(m_questBook.type() == Note::Undefined) {
		std::string text;
		for(std::string_view entry : g_playerQuestLogEntries) {
			std::string_view quest = getLocalised(entry);
			if(!quest.empty()) {
				text += quest;
				text += "\n\n";
			}
		}
		m_questBook.setData(Note::QuestBook, text);
		m_questBook.setPage(m_questBook.pageCount() - 1);
	}
	
	m_questBook.manageActions();
	
	m_questBook.render();
	
}

void QuestBookPage::navigatePages(int direction) {

	// The same steps as the page corners of the note (Note::manageActions), once it has its pages (manage())
	if(direction < 0 && !m_questBook.prevPageButton().empty()) {
		ARX_SOUND_PlayInterface(g_snd.BOOK_PAGE_TURN, Random::getf(0.9f, 1.1f));
		m_questBook.setPage(m_questBook.page() - 2);
	} else if(direction > 0 && !m_questBook.nextPageButton().empty()) {
		ARX_SOUND_PlayInterface(g_snd.BOOK_PAGE_TURN, Random::getf(0.9f, 1.1f));
		m_questBook.setPage(m_questBook.page() + 2);
	}

}

void QuestBookPage::clear() {
	// Clear the quest book cache - it will be re-created when needed
	m_questBook.clear();
}


/*
 * The bestiary (dual screen, owner decision 20.10, decisions/0028-bestiary.md). The model of the creature shown is a
 * copy of the mesh of its class (or of USEMESH: the big goblins) loaded for the page, with the tweaks of the first NPC recorded on the card (TWEAK
 * head/torso/legs/skin, USEMESH: Polsius without a helmet, Kultar with his own head) and its wait animation: the NPCs of
 * the level keep their own meshes and skeletons untouched. Its textures are those of the level, so it is freed whenever the page is left.
 */
namespace {

struct BestiaryModel {
	
	std::string classPath;
	std::string animation;
	std::string mesh;
	std::string tweaks;
	std::unique_ptr<EERIE_3DOBJ> object;
	ANIM_HANDLE * idle = nullptr;
	std::array<AnimLayer, MAX_ANIM_LAYERS> layers;
	//! Height of the bind pose and the vertical middle of it (y goes down), radius around the vertical axis
	float height = 0.f;
	float middle = 0.f;
	float radius = 0.f;
	bool failed = false;
	
};

} // anonymous namespace

static BestiaryModel g_bestiaryModel;
//! Seconds the page has been shown, for the slow turn of the model
static float g_bestiaryTurnTime = 0.f;

BestiaryPage::BestiaryPage()
	: m_current(0)
{ }

void BestiaryPage::releaseModel() {
	if(g_bestiaryModel.idle) {
		EERIE_ANIMMANAGER_ReleaseHandle(g_bestiaryModel.idle);
	}
	g_bestiaryModel = BestiaryModel();
}

void BestiaryPage::navigate(int direction) {
	
	const size_t count = bestiaryEntries().size();
	if(count < 2) {
		return;
	}
	
	ARX_SOUND_PlayInterface(g_snd.BOOK_PAGE_TURN, Random::getf(0.9f, 1.1f));
	m_current = (std::min(m_current, count - 1) + count + size_t(direction > 0 ? 1 : count - 1)) % count;
	clearDualTopScreenHint();
	
}

static bool loadBestiaryModel(const BestiaryEntry & entry) {
	
	BestiaryModel & model = g_bestiaryModel;
	if(model.classPath == entry.classPath && model.animation == entry.idleAnim && model.tweaks == entry.tweaks
	   && model.mesh == entry.mesh && (model.object || model.failed)) {
		return model.object != nullptr;
	}
	
	g_playerBook.bestiary.releaseModel();
	model.classPath = entry.classPath;
	model.animation = entry.idleAnim;
	model.tweaks = entry.tweaks;
	model.mesh = entry.mesh;
	
	if(!entry.mesh.empty()) {
		model.object = loadObject(res::path::load(entry.mesh), false);
	}
	if(!model.object && !entry.classPath.empty()) {
		model.object = loadObject(res::path(entry.classPath) + ".teo", false);
	}
	
	// The tweaks as ARX_INTERACTIVE_APPLY_TWEAK_INFO does them on the NPC, on this copy
	std::unique_ptr<EERIE_3DOBJ> untweaked;
	for(const TWEAK_INFO & tweak : bestiaryTweaks(entry)) {
		if(!model.object) {
			break;
		}
		if(tweak.type == TWEAK_REMOVE) {
			if(untweaked) {
				model.object = std::move(untweaked);
			}
		} else if(tweak.type == TWEAK_TYPE_SKIN) {
			EERIE_MESH_TWEAK_Skin(model.object.get(), tweak.param1, tweak.param2);
		} else if(tweak.type == TWEAK_TYPE_MESH) {
			// As ARX_INTERACTIVE_USEMESH: io->tweaky stays, and a later REMOVE gives back the mesh from before
			if(auto mesh = loadObject("graph/obj3d/interactive/npc" / tweak.param1, false)) {
				model.object = std::move(mesh);
			}
		} else if(tweak.type != TWEAK_TYPE_ICON) {
			if(auto mesh = EERIE_MESH_TWEAK_Copy(*model.object, tweak.type, tweak.param1)) {
				if(!untweaked) {
					untweaked = std::move(model.object);
				}
				model.object = std::move(mesh);
			}
		}
	}
	if(!model.object || model.object->vertexlist.empty()) {
		model.object.reset();
		model.failed = true;
		return false;
	}
	
	// The gore of the cut limbs stays hidden, as on the NPCs (ARX_INTERACTIVE_HideGore)
	if(MaterialId gore = getGoreMaterial(*model.object)) {
		for(EERIE_FACE & face : model.object->facelist) {
			if(face.material == gore) {
				face.facetype |= POLY_HIDE;
			}
		}
	}
	
	float top = 0.f;
	float bottom = 0.f;
	for(const EERIE_VERTEX & vertex : model.object->vertexlist) {
		top = std::min(top, vertex.v.y);
		bottom = std::max(bottom, vertex.v.y);
		model.radius = std::max(model.radius, glm::length(Vec2f(vertex.v.x, vertex.v.z)));
	}
	model.height = std::max(bottom - top, 1.f);
	model.middle = (top + bottom) * 0.5f;
	
	if(!entry.idleAnim.empty()) {
		model.idle = EERIE_ANIMMANAGER_Load_NoWarning(res::path(entry.idleAnim));
		if(model.idle) {
			ANIM_Set(model.layers[0], model.idle);
			model.layers[0].flags |= EA_LOOP;
		}
	}
	
	return true;
}

//! Draws the model of the creature in area (canvas units), turning slowly to both sides
static void renderBestiaryModel(const Rect & area) {
	
	BestiaryModel & model = g_bestiaryModel;
	EERIE_3DOBJ * object = model.object.get();
	if(!object) {
		return;
	}
	
	Rect viewport = uiToWindowRect(area);
	GRenderer->Clear(Renderer::DepthBuffer, Color(), 1.f, 1, &viewport);
	
	// The lights of the character on the stats page
	EERIE_LIGHT light1;
	light1.pos = Vec3f(50.f, 50.f, 200.f);
	light1.m_exists = true;
	light1.rgb = Color3f(0.15f, 0.06f, 0.003f);
	light1.intensity = 8.8f;
	light1.fallstart = 2020;
	light1.fallend = light1.fallstart + 60;
	RecalcLight(&light1);
	
	EERIE_LIGHT light2;
	light2.m_exists = true;
	light2.pos = Vec3f(-50.f, -50.f, -200.f);
	light2.rgb = Color3f::gray(0.6f);
	light2.intensity = 3.8f;
	light2.fallstart = 0;
	light2.fallend = light2.fallstart + 3460.f;
	RecalcLight(&light2);
	
	EERIE_LIGHT * savedLights[2] = { g_culledDynamicLights[0], g_culledDynamicLights[1] };
	const size_t savedLightCount = g_culledDynamicLightsCount;
	g_culledDynamicLights[0] = &light1;
	g_culledDynamicLights[1] = &light2;
	g_culledDynamicLightsCount = 2;
	
	Camera camera;
	camera.angle = Anglef();
	camera.m_pos = Vec3f(0.f);
	camera.focal = 520.f;
	camera.cdepth = 2200.f;
	
	Camera * oldCamera = g_camera;
	PrepareCamera(&camera, viewport, viewport.center());
	GRenderer->SetAntialiasing(true);
	
	// Far enough for the whole creature to fit in 85 % of the area both ways (the projection of createProjectionMatrix:
	// the larger side of the viewport spans the field of view), whatever its size, from a rat to a dragon. The width is
	// that of the bind pose, arms spread wider than any wait animation: 1.3 radii of it, not the whole span.
	const Vec2f size(viewport.size());
	const float cotangent = 2.f * camera.focal / 480.f;
	const float aspectX = size.y < size.x ? size.y / size.x : 1.f;
	const float aspectY = size.y < size.x ? 1.f : size.x / size.y;
	const float fill = 0.85f * 2.f;
	const float distance = std::min(std::max({ aspectY * cotangent * model.height / fill,
	                                           aspectX * cotangent * 1.3f * model.radius / fill, 50.f }),
	                                camera.cdepth - 2.f * model.radius - 10.f);
	const Vec3f pos(0.f, -model.middle, distance);
	
	g_bestiaryTurnTime += toMsf(g_platformTime.lastFrameDuration()) / 1000.f;
	Anglef angle;
	angle.setYaw(-20.f + 45.f * std::sin(g_bestiaryTurnTime * 0.6f));
	
	if(model.idle) {
		const AnimationDuration time = toAnimationDuration(g_platformTime.lastFrameDuration());
		EERIEDrawAnimQuatUpdate(object, model.layers.data(), angle, pos, time, nullptr, false);
		EERIEDrawAnimQuatRender(object, pos, nullptr, 0.f);
	} else {
		DrawEERIEInter(object, TransformInfo(pos, toQuaternion(angle)), nullptr, true, 0.f);
	}
	
	PopAllTriangleListOpaque(render3D().fog(false));
	PopAllTriangleListTransparency();
	
	g_culledDynamicLights[0] = savedLights[0];
	g_culledDynamicLights[1] = savedLights[1];
	g_culledDynamicLightsCount = savedLightCount;
	
	GRenderer->SetAntialiasing(false);
	
	PrepareCamera(oldCamera, sceneViewportRect());
	// Keeps the scene projection centre, then returns to the UI viewport in dual-screen mode
	if(g_dualScreenLayout) {
		GRenderer->SetViewport(uiToWindowRect(g_size));
		GRenderer->setLogical2DSize(Vec2i(640, 480));
	}
	
}

//! The stats of the creature and the modifiers of the difficulty on the right page (book units 268..475)
static void drawBestiaryStats(const BestiaryEntry & entry, Vec2f bookPos, float scale) {
	
	const float left = 278.f;
	const float right = 466.f;
	const float bottom = 284.f;
	const Color good(0, 120, 0);
	const Color bad(170, 0, 0);
	
	// The name, in the smaller font if it does not fit
	{
		const std::string name = bestiaryDisplayName(entry);
		Font * font = hFontInBook;
		if(hFontControls && float(font->getTextSize(name).advance()) > (right - left) * scale) {
			font = hFontControls;
		}
		UNICODE_ARXDrawTextCenter(font, bookPos + Vec2f((left + right) * 0.5f, 34.f) * scale, name, Color::black);
	}
	
	// Owner: immortal and quest creatures are marked under the name, in gold and in blue (a card is marked only if
	// every NPC recorded on it is, game/Bestiary.cpp)
	float top = 62.f;
	{
		std::vector<std::pair<std::string, Color>> marks;
		if(entry.immortal) {
			marks.emplace_back(getLocalised("system_book_bestiary_immortal", "Immortal"), Color(176, 128, 0));
		}
		if(entry.quest) {
			marks.emplace_back(getLocalised("system_book_bestiary_quest", "Quest"), Color(30, 60, 170));
		}
		if(!marks.empty()) {
			Font * font = hFontControls ? hFontControls : hFontInBook;
			const float gap = 10.f * scale;
			float width = gap * float(marks.size() - 1);
			for(const auto & mark : marks) {
				width += float(font->getTextSize(mark.first).advance());
			}
			float x = bookPos.x + (left + right) * 0.5f * scale - width * 0.5f;
			for(const auto & mark : marks) {
				font->draw(Vec2i(Vec2f(x, bookPos.y + 52.f * scale)), mark.first, mark.second);
				x += float(font->getTextSize(mark.first).advance()) + gap;
			}
			top = 68.f;
		}
	}
	
	struct Line {
		std::string label;
		std::string value;
		Color color;
	};
	std::vector<Line> lines;
	const auto localised = [](std::string_view key, std::string_view fallback) {
		return std::string(getLocalised(key, fallback));
	};
	const auto stat = [&](std::string_view key, std::string_view fallback, long value) {
		lines.push_back({ localised(key, fallback), std::to_string(value), Color::black });
	};
	
	// Each stat over the NPCs of this card met: one value or the range (owner: the stats are not in the key of the card,
	// the respawned NPCs strengthened by the level of the player widen the ranges)
	const auto range = [&](std::string_view key, std::string_view fallback, const BestiaryRange & value) {
		lines.push_back({ localised(key, fallback),
		                  value.min == value.max ? std::to_string(value.min)
		                  : std::to_string(value.min) + "\u2013" + std::to_string(value.max), Color::black });
	};
	BestiaryRange experience;
	experience.min = difficultyKillExperience(entry.xp.min);
	experience.max = difficultyKillExperience(entry.xp.max);
	range("system_book_bestiary_experience", "Experience", experience);
	range("system_book_bestiary_life", "Life", entry.life);
	range("system_book_bestiary_armor", "Armor", entry.armor);
	range("system_book_bestiary_resist_magic", "Resist magic", entry.resistMagic);
	range("system_book_bestiary_resist_poison", "Resist poison", entry.resistPoison);
	if(entry.damage.max > 0) {
		range("system_book_bestiary_damage", "Damage", entry.damage);
	}
	stat("system_book_bestiary_kills", "Killed", entry.kills);
	
	// The difficulty and its + and - for this fight, as on the second page of the character sheet
	static constexpr std::string_view levels[] = {
		"system_menus_options_difficulty_easy", "system_menus_options_difficulty_normal",
		"system_menus_options_difficulty_hard", "system_menus_options_difficulty_nightmare",
	};
	static constexpr std::string_view fallbacks[] = { "Easy", "Normal", "Hard", "Nightmare" };
	const size_t level = std::min(size_t(config.game.difficulty), std::size(levels) - 1);
	lines.push_back({ "", "", Color::black });
	lines.push_back({ localised("system_book_bestiary_difficulty", "Difficulty") + ": "
	                  + localised(levels[level], fallbacks[level]), "", Color::black });
	const DifficultyFactors difficulty = difficultyFactors();
	bool anyModifier = false;
	const auto modifier = [&](std::string_view key, std::string_view fallback, float factor, bool higherIsGood) {
		const long value = std::lround((factor - 1.f) * 100.f);
		if(value == 0) {
			return;
		}
		anyModifier = true;
		std::stringstream ss;
		ss << (value > 0 ? "+" : "−") << (value > 0 ? value : -value) << " %";
		lines.push_back({ localised(key, fallback), ss.str(), (value > 0) == higherIsGood ? good : bad });
	};
	modifier("system_book_mod_damage_taken", "Damage to you", difficulty.damageToPlayer, false);
	modifier("system_book_mod_damage_dealt", "Your damage", difficulty.damageByPlayer, true);
	modifier("system_book_mod_experience", "Experience", difficulty.killExperience, true);
	if(!anyModifier) {
		lines.push_back({ localised("system_book_bestiary_no_modifiers", "No modifiers"), "", Color::gray(0.35f) });
	}
	
	// The book font while all the lines fit under the name, the small one otherwise
	Font * font = hFontInBook;
	float lineHeight = float(font->getLineHeight()) / scale;
	if(hFontControls && top + lineHeight * float(lines.size()) > bottom) {
		font = hFontControls;
		lineHeight = float(font->getLineHeight()) / scale;
	}
	
	float y = top;
	for(const Line & line : lines) {
		if(y + lineHeight > bottom) {
			break;
		}
		if(!line.label.empty()) {
			font->draw(Vec2i(bookPos + Vec2f(left, y) * scale), line.label, line.color);
		}
		if(!line.value.empty()) {
			const float width = float(font->getTextSize(line.value).advance());
			font->draw(Vec2i(bookPos + Vec2f(right, y) * scale - Vec2f(width, 0.f)), line.value, line.color);
		}
		y += lineHeight;
	}
	
}

void BestiaryPage::manage() {
	
	DrawBookInterfaceItem(g_bookResouces.questbook, g_bookRect.topLeft(), Color::white, 0.9999f);
	
	const Vec2f bookPos = g_bookRect.topLeft();
	const float scale = g_bookScale;
	Font * smallFont = hFontControls ? hFontControls : hFontInBook;
	
	UNICODE_ARXDrawTextCenter(hFontInBook, bookPos + Vec2f(145.f, 28.f) * scale,
	                          getLocalised("system_book_bestiary_title", "Bestiary"), Color::black);
	
	const std::vector<BestiaryEntry> & entries = bestiaryEntries();
	if(entries.empty()) {
		releaseModel();
		UNICODE_ARXDrawTextCenter(hFontInBook, bookPos + Vec2f(145.f, 140.f) * scale,
		                          getLocalised("system_book_bestiary_empty", "Nobody met yet"), Color::gray(0.35f));
		return;
	}
	
	m_current = std::min(m_current, entries.size() - 1);
	
	// Under the picture: "<  3/12  >", a tap on an arrow turns to the previous or next creature (also up and down)
	{
		const float y = 262.f;
		std::stringstream ss;
		ss << (m_current + 1) << '/' << entries.size();
		UNICODE_ARXDrawTextCenter(smallFont, bookPos + Vec2f(145.f, y) * scale, ss.str(), Color::gray(0.35f));
		if(entries.size() > 1) {
			UNICODE_ARXDrawTextCenter(hFontInBook, bookPos + Vec2f(95.f, y - 4.f) * scale, "<", Color::black);
			UNICODE_ARXDrawTextCenter(hFontInBook, bookPos + Vec2f(195.f, y - 4.f) * scale, ">", Color::black);
			if(eeMouseDown1()) {
				if(MouseInBookRect(bookPos + Vec2f(70.f, y - 10.f) * scale, Vec2f(50.f, 34.f) * scale)) {
					navigate(-1);
				} else if(MouseInBookRect(bookPos + Vec2f(170.f, y - 10.f) * scale, Vec2f(50.f, 34.f) * scale)) {
					navigate(1);
				}
			}
		}
	}
	
	const BestiaryEntry & entry = entries[m_current];
	drawBestiaryStats(entry, bookPos, scale);
	
	// The picture: the model of the creature on the left page
	const Rect picture(Vec2i(bookPos + Vec2f(52.f, 50.f) * scale), Vec2i(bookPos + Vec2f(238.f, 252.f) * scale));
	if(loadBestiaryModel(entry)) {
		renderBestiaryModel(picture);
	} else {
		UNICODE_ARXDrawTextCenter(smallFont, Vec2f(picture.center()), getLocalised("system_book_bestiary_no_image", "No image"),
		                          Color::gray(0.35f));
	}
	
}
