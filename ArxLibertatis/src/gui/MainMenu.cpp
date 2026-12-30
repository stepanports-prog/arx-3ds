/*
 * Copyright 2014-2022 Arx Libertatis Team (see the AUTHORS file)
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

#include "gui/MainMenu.h"

#include <algorithm>
#include <functional>
#include <iomanip>
#include <memory>
#include <numeric>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "audio/Audio.h"

#include "core/Application.h"
#include "core/Benchmark.h"
#include "core/Config.h"
#include "core/ArxGame.h"
#include "core/Core.h"
#include "core/PortVersion.h"
#include "core/Localisation.h"
#include "core/SaveGame.h"
#include "core/Version.h"

#include "gui/Hud.h"
#include "gui/Menu.h"
#include "gui/MenuPublic.h"
#include "gui/MenuWidgets.h"
#include "gui/Text.h"
#include "gui/TextManager.h"
#include "gui/book/Book.h"
#include "gui/menu/MenuCursor.h"
#include "gui/menu/MenuFader.h"
#include "gui/menu/MenuPage.h"
#include "gui/widget/CheckboxWidget.h"
#include "gui/widget/CycleTextWidget.h"
#include "gui/widget/KeybindWidget.h"
#include "gui/widget/PanelWidget.h"
#include "gui/widget/SaveSlotWidget.h"
#include "gui/widget/SliderWidget.h"
#include "gui/widget/TextInputWidget.h"
#include "gui/widget/TextWidget.h"
#include "gui/widget/Spacer.h"

#include "graphics/Draw.h"
#include "graphics/Math.h"
#include "graphics/Renderer.h"
#include "graphics/font/Font.h"
#include "graphics/data/TextureContainer.h"

#include "input/Input.h"
#include "input/Keyboard.h"

#include "io/log/Logger.h"

#include "platform/Platform.h"
#if ARX_HAVE_3DS
#include "platform/ctr/CtrSystem.h"
#endif

#include "scene/GameSound.h"

#include "util/Number.h"
#include "util/Unicode.h"

#include "window/RenderWindow.h"


//! A game by the original rules is running: what the menu says about the additions of the port does not apply to it
static bool isOriginalGameRunning() {
	return g_dualScreenLayout && g_canResumeGame && gameplayMode() == GameplayMode::Original;
}

//! What the pages of the menu are built from apart from the language, see MainMenu::update
static int menuGameState() {
	return (g_canResumeGame ? 1 : 0) + 2 * int(gameplayMode());
}

// Greedy word wrap. An empty first line means that the first word does not fit into firstWidth.
static std::vector<std::string> wrapText(Font * font, std::string_view text, float firstWidth, float width) {
	
	std::vector<std::string> lines;
	std::string line;
	
	size_t pos = 0;
	while(pos <= text.size()) {
		size_t end = std::min(text.find(' ', pos), text.size());
		std::string_view word = text.substr(pos, end - pos);
		pos = end + 1;
		if(word.empty()) {
			continue;
		}
		std::string candidate = line.empty() ? std::string(word) : line + ' ' + std::string(word);
		float limit = lines.empty() ? firstWidth : width;
		if(float(font->getTextSize(candidate).width()) <= limit) {
			line = std::move(candidate);
		} else if(!line.empty()) {
			lines.push_back(std::move(line));
			line = word;
		} else if(lines.empty() && firstWidth < width) {
			lines.emplace_back();
			line = word;
		} else {
			line = std::move(candidate); // a single word wider than the page
		}
	}
	
	if(!line.empty()) {
		lines.push_back(std::move(line));
	}
	
	return lines;
}

class NewQuestMenuPage final : public MenuPage {
	
public:
	
	NewQuestMenuPage()
		: MenuPage(Page_NewQuestConfirm)
	{ }
	
	void init() override {
		
		reserveBottom();
		
		{
			auto txt = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_menus_main_editquest_confirm"));
			txt->setEnabled(false);
			addCenter(std::move(txt));
		}
		
		{
			auto txt = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_menus_main_newquest_confirm"));
			txt->setEnabled(false);
			addCenter(std::move(txt));
		}
		
		{
			auto txt = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_yes"));
			if(g_dualScreenLayout) {
				txt->setTargetPage(Page_NewQuestMode);
			} else {
				txt->clicked = [](Widget * /* widget */) {
					ARXMenu_NewQuest();
				};
			}
			addCorner(std::move(txt), BottomRight);
		}
		
		{
			auto txt = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_no"));
			txt->setTargetPage(Page_None);
			txt->setShortcut(Keyboard::Key_Escape);
			addCorner(std::move(txt), BottomLeft);
		}
		
	}
	
};

/*!
 * Dual screen: the rules a new game is played by, chosen once and kept in its saves
 * (decisions/0070-port-gameplay-mode.md). Everything the port does for the console applies to both.
 */
class NewQuestModePage final : public MenuPage {
	
public:
	
	NewQuestModePage()
		: MenuPage(Page_NewQuestMode)
	{
		m_rowSpacing = 2;
	}
	
	void init() override {
		
		reserveTop();
		reserveBottom();
		
		Widget * port = addMode(GameplayMode::Port,
			getLocalised("system_newquest_mode_port", "With port additions"));
		addDescription(getLocalised("system_newquest_mode_port_desc",
			"New spells and items, a bestiary, difficulty levels, returning enemies, changed balance and quest fixes."));
		addCenter(std::make_unique<Spacer>(float(hFontInGame->getLineHeight())));
		addMode(GameplayMode::Original,
			getLocalised("system_newquest_mode_original", "As in the original"));
		addDescription(getLocalised("system_newquest_mode_original_desc",
			"Original rules and balance with the 3DS controls. The choice is made once, for a new game."));
		setDefaultFocus(port);
		
		auto title = std::make_unique<TextWidget>(hFontMenu,
			getLocalised("system_newquest_mode_title", "Choose the rules"));
		title->setEnabled(false);
		addCorner(std::move(title), TopCenter);
		
		addBackButton(Page_None);
		
	}
	
private:
	
	Widget * addMode(GameplayMode mode, std::string_view name) {
		// The same fallback as for the console bindings: a name too long for the page takes the smaller font
		Font * font = float(hFontMenu->getTextSize(name).width()) <= m_rect.width() ? hFontMenu : hFontInGame;
		auto txt = std::make_unique<TextWidget>(font, name);
		txt->clicked = [mode](Widget * /* widget */) {
			setPendingGameplayMode(mode);
			ARXMenu_NewQuest();
		};
		txt->setTargetPage(Page_None);
		Widget * widget = txt.get();
		addCenter(std::move(txt));
		return widget;
	}
	
	void addDescription(std::string_view text) {
		// Clear of the frame of the window and of the items of the main menu, which are drawn next to its right edge
		const float width = m_rect.width() - RATIO_X(44.f);
		for(const std::string & line : wrapText(hFontInGame, text, width, width)) {
			auto txt = std::make_unique<TextWidget>(hFontInGame, line);
			txt->setEnabled(false);
			addCenter(std::move(txt));
		}
	}
	
};

class SaveConfirmMenuPage final : public MenuPage {
	
public:
	
	SaveConfirmMenuPage()
		: MenuPage(Page_SaveConfirm)
		, m_textbox(nullptr)
		, pDeleteButton(nullptr)
	{ }
	
	void init() override {
		
		reserveTop();
		reserveBottom();
		
		{
			auto cb = std::make_unique<ButtonWidget>(buttonSize(48, 48), "graph/interface/icons/menu_main_save");
			cb->setEnabled(false);
			addCenter(std::move(cb));
		}
		
		{
			std::string_view text = getLocalised("system_menu_editquest_newsavegame");
			auto txt = std::make_unique<TextInputWidget>(hFontMenu, text, m_rect);
			txt->setMaxLength(255); // Don't allow the user to enter names that cannot be stored in save files
			txt->unfocused = [this](TextInputWidget * /* widget */) {
				if(m_textbox->text().empty()) {
					setSaveHandle(m_savegame);
				}
			};
			m_textbox = txt.get();
			addCenter(std::move(txt));
		}
		
		// Delete button
		{
			auto txt = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_menus_main_editquest_delete"));
			txt->clicked = [this](Widget * /* widget */) {
				g_mainMenu->bReInitAll = true;
				savegames.remove(m_savegame);
			};
			txt->setTargetPage(Page_Save);
			txt->setEnabled(m_savegame != SavegameHandle());
			// Kept so that setSaveHandle() updates it: left unset (upstream), Delete kept the state of the first slot
			// the page was opened for, and on a new slot it removed the invalid handle (savelist[-1])
			pDeleteButton = txt.get();
			addCorner(std::move(txt), TopRight);
		}
		
		// Save button
		{
			auto txt = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_menus_main_editquest_save"));
			txt->clicked = [this](Widget * /* widget */) {
				m_textbox->unfocus();
				#if ARX_HAVE_3DS
				// A working save logs nothing (LogDebug), and arx.log is the only trace on the console
				LogInfo << "Saving the game as \"" << m_textbox->text() << '"';
				#endif
				const bool saved = savegames.save(m_textbox->text(), m_savegame, savegame_thumbnail);
				#if ARX_HAVE_3DS
				if(saved) {
					LogInfo << "Saved the game";
				} else {
					LogError << "Could not save the game";
				}
				#endif
				ARX_UNUSED(saved);
			};
			txt->setTargetPage(Page_None);
			// Menu navigation: start on Save, not on Delete (first in reading order)
			setDefaultFocus(txt.get());
			addCorner(std::move(txt), BottomRight);
		}
		
		addBackButton(Page_Save);
		
		setSaveHandle(m_savegame);
		
	}
	
	void focus() override {
		MenuPage::focus();
		// Console buttons cannot type (no keyboard on the 3DS): the name field is not opened for editing, the save
		// keeps the default or the old name and the page starts on Save (menu navigation)
		if(!GInput->hasMenuButtons()) {
			activate(m_textbox);
		}
	}
	
	void setSaveHandle(SavegameHandle savegame) {
		
		m_savegame = savegame;
		
		if(pDeleteButton) {
			pDeleteButton->setEnabled(m_savegame != SavegameHandle());
		}
		
		if(m_textbox) {
			if(savegame != SavegameHandle()) {
				m_textbox->setText(savegames[savegame].name);
			} else {
				m_textbox->setText(getLocalised("system_menu_editquest_newsavegame"));
				m_textbox->selectAll();
			}
		}
		
	}
	
private:
	
	SavegameHandle m_savegame;
	TextInputWidget * m_textbox;
	TextWidget * pDeleteButton;
	
};

class LoadMenuPage final : public MenuPage {
	
public:
	
	LoadMenuPage()
		: MenuPage(Page_Load)
		, m_selected(nullptr)
		, pLoadConfirm(nullptr)
		, pDeleteConfirm(nullptr)
	{
		m_rowSpacing = 5;
	}
	
	void init() override {
		
		reserveTop();
		reserveBottom();
		
		{
			auto cb = std::make_unique<ButtonWidget>(buttonSize(48, 48), "graph/interface/icons/menu_main_load");
			cb->setEnabled(false);
			addCenter(std::move(cb));
		}
		
		// TODO make this list scrollable
		
		std::function<void(Widget * widget)> saveClicked = [this](Widget * widget) {
			resetSelection();
			
			arx_assert(widget->type() == WidgetType_SaveSlot);
			m_selected = static_cast<SaveSlotWidget *>(widget);
			m_selected->setSelected(true);
			
			pLoadConfirm->setEnabled(true);
			pDeleteConfirm->setEnabled(true);
		};
		
		std::function<void(Widget * widget)> saveDoubleClicked = [this](Widget * widget) {
			widget->click();
			pLoadConfirm->click();
		};
		
		// Show the autosave (made before a change of level, decisions/0032-autosave-on-level-change.md).
		for(SavegameHandle save : savegames) {
			if(savegames[save].autosave) {
				auto txt = std::make_unique<SaveSlotWidget>(save, 0, hFontControls, m_rect);
				txt->clicked = saveClicked;
				txt->doubleClicked = saveDoubleClicked;
				addCenter(std::move(txt));
			}
		}
		
		// Show quicksaves.
		size_t quicksaveNum = 0;
		for(SavegameHandle save : savegames) {
			if(savegames[save].quicksave) {
				auto txt = std::make_unique<SaveSlotWidget>(save, ++quicksaveNum, hFontControls, m_rect);
				txt->clicked = saveClicked;
				txt->doubleClicked = saveDoubleClicked;
				addCenter(std::move(txt));
			}
		}
		
		// Show regular saves.
		for(SavegameHandle save : savegames) {
			if(!savegames[save].quicksave && !savegames[save].autosave) {
				auto txt = std::make_unique<SaveSlotWidget>(save, 0, hFontControls, m_rect);
				txt->clicked = saveClicked;
				txt->doubleClicked = saveDoubleClicked;
				addCenter(std::move(txt));
			}
		}
		
		// Delete button
		{
			auto txt = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_menus_main_editquest_delete"));
			txt->clicked = [this](Widget * /* widget */) {
				if(m_selected && m_selected->savegame() != SavegameHandle()) {
					g_mainMenu->bReInitAll = true;
					savegames.remove(m_selected->savegame());
					return;
				}
			};
			txt->setTargetPage(Page_Load);
			pDeleteConfirm = txt.get();
			addCorner(std::move(txt), TopRight);
		}
		
		// Load button
		{
			auto txt = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_menus_main_editquest_load"));
			txt->clicked = [this](Widget * /* widget */) {
				if(m_selected && m_selected->savegame() != SavegameHandle()) {
					ARX_SOUND_PlayMenu(g_snd.MENU_CLICK);
					LOADQUEST_SLOT = m_selected->savegame();
					if(pTextManage) {
						pTextManage->Clear();
					}
				}
			};
			txt->setTargetPage(Page_None);
			pLoadConfirm = txt.get();
			addCorner(std::move(txt), BottomRight);
		}
		
		addBackButton(Page_LoadOrSave);
		
	}
	
	void resetSelection() {
		if(m_selected) {
			m_selected->setSelected(false);
			m_selected = nullptr;
		}
	}
	
	void focus() override {
		MenuPage::focus();
		resetSelection();
		pLoadConfirm->setEnabled(false);
		pDeleteConfirm->setEnabled(false);
	}
	
private:
	
	SaveSlotWidget * m_selected;
	
	TextWidget * pLoadConfirm;
	TextWidget * pDeleteConfirm;
	
};

class SaveMenuPage final : public MenuPage {
	
public:
	
	SaveMenuPage()
		: MenuPage(Page_Save)
	{
		m_rowSpacing = 5;
	}
	
	void init() override {
		
		reserveBottom();
		
		{
			auto cb = std::make_unique<ButtonWidget>(buttonSize(48, 48), "graph/interface/icons/menu_main_save");
			cb->setEnabled(false);
			addCenter(std::move(cb));
		}
		
		std::function<void(Widget * widget)> saveClicked = [](Widget * widget) {
			arx_assert(widget->type() == WidgetType_SaveSlot);
			SavegameHandle savegame = static_cast<SaveSlotWidget *>(widget)->savegame();
			MenuPage * page = g_mainMenu->m_window->getPage(Page_SaveConfirm);
			arx_assert(page->id() == Page_SaveConfirm);
			static_cast<SaveConfirmMenuPage *>(page)->setSaveHandle(savegame);
		};
		
		// Show the autosave and the quicksaves, not to be overwritten by hand.
		for(SavegameHandle save : savegames) {
			if(savegames[save].autosave) {
				auto txt = std::make_unique<SaveSlotWidget>(save, 0, hFontControls, m_rect);
				txt->clicked = saveClicked;
				txt->setTargetPage(Page_SaveConfirm);
				txt->setEnabled(false);
				addCenter(std::move(txt));
			}
		}
		size_t quicksaveNum = 0;
		for(SavegameHandle save : savegames) {
			if(savegames[save].quicksave) {
				auto txt = std::make_unique<SaveSlotWidget>(save, ++quicksaveNum, hFontControls, m_rect);
				txt->clicked = saveClicked;
				txt->setTargetPage(Page_SaveConfirm);
				txt->setEnabled(false);
				addCenter(std::move(txt));
			}
		}
		
		// Show regular saves.
		for(SavegameHandle save : savegames) {
			if(!savegames[save].quicksave && !savegames[save].autosave) {
				auto txt = std::make_unique<SaveSlotWidget>(save, 0, hFontControls, m_rect);
				txt->clicked = saveClicked;
				txt->setTargetPage(Page_SaveConfirm);
				addCenter(std::move(txt));
			}
		}
		
		for(size_t i = savegames.size(); i <= 15; i++) {
			auto txt = std::make_unique<SaveSlotWidget>(SavegameHandle(), i, hFontControls, m_rect);
			txt->clicked = saveClicked;
			txt->setTargetPage(Page_SaveConfirm);
			addCenter(std::move(txt));
		}
		
		addBackButton(Page_LoadOrSave);
		
	}
	
};

class ChooseLoadOrSaveMenuPage final : public MenuPage {
	
	TextWidget * m_loadButton;
	TextWidget * m_saveButton;
	
public:
	
	ChooseLoadOrSaveMenuPage()
		: MenuPage(Page_LoadOrSave)
		, m_loadButton(nullptr)
		, m_saveButton(nullptr)
	{ }
	
	void init() override {
		
		reserveTop();
		reserveBottom();
		
		{
			auto load = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_menus_main_editquest_load"));
			load->setTargetPage(Page_Load);
			m_loadButton = load.get();
			addCenter(std::move(load));
		}
		
		{
			auto save = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_menus_main_editquest_save"));
			save->setTargetPage(Page_Save);
			m_saveButton = save.get();
			addCenter(std::move(save));
		}
		
		addBackButton(Page_None);
		
	}
	
	void focus() override {
		MenuPage::focus();
		m_loadButton->setEnabled(!savegames.empty());
		m_saveButton->setEnabled(g_canResumeGame);
	}
	
};

class OptionsMenuPage final : public MenuPage {
	
public:
	
	OptionsMenuPage()
		: MenuPage(Page_Options)
	{ }
	
	void init() override {
		
		reserveTop();
		reserveBottom();
		
		{
			auto txt = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_menus_options_localization"));
			txt->setTargetPage(Page_Localization);
			addCenter(std::move(txt));
		}
		
		{
			auto txt = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_menus_options_video"));
			txt->setTargetPage(Page_OptionsVideo);
			addCenter(std::move(txt));
		}
		
		{
			auto txt = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_menus_options_render"));
			txt->setTargetPage(Page_OptionsRender);
			addCenter(std::move(txt));
		}
		
		{
			auto txt = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_menus_options_interface"));
			txt->setTargetPage(Page_OptionsInterface);
			addCenter(std::move(txt));
		}
		
		#if !ARX_HAVE_3DS // volume is the console's slider, no audio options on the 3DS
		{
			auto txt = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_menus_options_audio"));
			txt->setTargetPage(Page_OptionsAudio);
			addCenter(std::move(txt));
		}
		#endif
		
		{
			auto txt = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_menus_options_input"));
			txt->setTargetPage(Page_OptionsInput);
			addCenter(std::move(txt));
		}
		
		addBackButton(Page_None);
		
	}
	
};

// All console settings use the same title, five fixed rows and bottom navigation.
static std::string_view consoleText(std::string_view key, std::string_view fallback) {
	return getLocalised(key, fallback);
}

class ConsoleBindingWidget final : public Widget {
public:
	explicit ConsoleBindingWidget(ctr::Action action, float width)
		: m_action(action) { m_rect = Rectf(width, RATIO_Y(76.f)); }
	WidgetType type() const override { return WidgetType_Keybind; }
	bool isNavigable() const override { return true; }
	bool wantFocus() const override { return m_editing; }
	bool capturesConsoleButtons() const override { return true; }
	bool click() override {
		if(!m_editing) { m_editing = true; m_armed = false; m_candidate = 0; m_error = false; m_startHeldSince = 0; }
		return true;
	}
	void unfocus() override { m_editing = false; }
	void update() override {
		if(!m_editing) return;
		unsigned held = 0;
		bool cancel = false;
		#if ARX_HAVE_3DS
		held = ctrButtonsHeld() & ctr::Bindable;
		if(held & CTR_BTN_START) {
			if(m_startHeldSince == PlatformInstant(0)) m_startHeldSince = g_platformTime.frameStart();
			cancel = g_platformTime.frameStart() - m_startHeldSince >= 1500ms;
		} else m_startHeldSince = 0;
		#else
		// Desktop dual-screen reference: the named keys stand in for console buttons.
		for(auto pair : {std::pair(Keyboard::Key_A, CTR_BTN_A), std::pair(Keyboard::Key_B, CTR_BTN_B),
		                std::pair(Keyboard::Key_X, CTR_BTN_X), std::pair(Keyboard::Key_Y, CTR_BTN_Y),
		                std::pair(Keyboard::Key_L, CTR_BTN_L), std::pair(Keyboard::Key_R, CTR_BTN_R),
		                std::pair(Keyboard::Key_1, CTR_BTN_ZL), std::pair(Keyboard::Key_2, CTR_BTN_ZR),
		                std::pair(Keyboard::Key_3, CTR_BTN_SELECT), std::pair(Keyboard::Key_4, CTR_BTN_START),
		                std::pair(Keyboard::Key_UpArrow, CTR_BTN_DUP), std::pair(Keyboard::Key_DownArrow, CTR_BTN_DDOWN),
		                std::pair(Keyboard::Key_LeftArrow, CTR_BTN_DLEFT), std::pair(Keyboard::Key_RightArrow, CTR_BTN_DRIGHT)}) {
			if(GInput->isKeyPressed(pair.first)) held |= unsigned(pair.second);
		}
		cancel = GInput->isKeyPressedNowPressed(Keyboard::Key_Escape);
		#endif
		if(cancel) { unfocus(); return; }
		if(!m_armed) { m_armed = !held && !GInput->getMouseButtonRepeat(Mouse::Button_0); return; }
		if(held) {
			m_error = false;
			// Remember the largest simultaneously held set, not sequential unrelated presses.
			if(!m_candidate || (held & m_candidate) == m_candidate) m_candidate = held;
			return;
		}
		if(!m_candidate) return;
		if(!ctr::assign(config.consoleBindings, m_action, m_candidate)) {
			m_candidate = 0; m_error = true; return;
		}
		if(!g_dualScreenTestWindow) config.save();
		g_mainMenu->bReInitAll = true;
		unfocus();
	}
	void render(bool hover) override {
		static constexpr const char * labels[] = {"Action", "Attack", "Grab / put down", "Use item", "Jump", "Crouch",
		                                           "Cast spell", "Weapon / modifier", "Apply / transfer", "Take all", "Select item", "Remember buffs", "Menu / skip", "Diagnostics"};
		std::string key = std::string("system_bind_3ds_") + ctr::Names[m_action];
		Color color = m_editing ? Color::white : hover ? Color::white : Color(232, 204, 142);
		ARX_UNICODE_DrawTextInRect(hFontInGame, m_rect.topLeft(), m_rect.left + RATIO_X(175.f),
		                          consoleText(key, labels[m_action]), color);
		std::string value = m_editing ? (m_error ? std::string(consoleText("system_settings_3ds_retry", "Other button")) : m_candidate ? ctr::name(m_candidate) : "...") : ctr::name(config.consoleBindings[m_action]);
		Font * font = hFontMenu->getTextSize(value).width() <= RATIO_X(110.f) ? hFontMenu : hFontInGame;
		auto size = font->getTextSize(value);
		font->draw(Vec2i(m_rect.right - size.width(), m_rect.top), value, color);
		static constexpr const char * descriptions[] = {
			"Pick up, talk, open", "Hold to charge, release to strike", "Grab or put an object down", "Use the selected item",
			"Jump over obstacles", "Toggle crouching", "Tap: cast; hold 0.8 s: restore buffs", "Tap: draw/stow; hold 0.6 s: previous",
			"Apply to target; transfer in containers", "Take all from a chest or corpse", "Select an item for combining",
			"Remember the active buff set", "Open menu or skip a scene", "Hold 1.5 s: panel; 4 s: save profile"};
		std::string_view help = consoleText(key + "_help", descriptions[m_action]);
		if(isOriginalGameRunning()) {
			// The buff set is an addition of the port
			if(m_action == ctr::Cast) {
				help = consoleText("system_newquest_mode_cast_help", "Tap: cast");
			} else if(m_action == ctr::RememberBuffs) {
				help = consoleText("system_newquest_mode_buffs_help", "Port additions only");
			}
		}
		ARX_UNICODE_DrawTextInRect(hFontInGame, m_rect.topLeft() + Vec2f(0.f, RATIO_Y(27.f)), m_rect.right,
		                          help, Color(180, 170, 145));
	}
private:
	ctr::Action m_action;
	bool m_error = false;
	bool m_editing = false;
	bool m_armed = false;
	unsigned m_candidate = 0;
	PlatformInstant m_startHeldSince = 0;
};

class ConsoleSettingsPage final : public MenuPage {
public:
	explicit ConsoleSettingsPage(MENUSTATE page) : MenuPage(page) { }
	void init() override {
		reserveTop(); reserveBottom();
		int row = 0;
		std::string_view title = consoleText("system_menus_main_options", "Settings");
		auto link = [&](std::string_view key, std::string_view text, MENUSTATE target) {
			auto widget = std::make_unique<TextWidget>(hFontMenu, consoleText(key, text));
			widget->setTargetPage(target); addSettingsRow(std::move(widget), row++);
		};
		auto check = [&](std::string_view key, std::string_view text, bool & value) {
			auto widget = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, consoleText(key, text));
			widget->setChecked(value);
			widget->stateChanged = [&value](bool checked) { value = checked; GInput->setInvertMouseY(config.input.invertMouse); if(!g_dualScreenTestWindow) config.save(); };
			addSettingsRow(std::move(widget), row++);
		};
		if(id() == Page_Options) {
			link("system_settings_3ds_language", "Language", Page_Localization);
			link("system_menus_options_display", "Display", Page_OptionsVideo);
			link("system_settings_3ds_game", "Game", Page_OptionsRender);
			link("system_menus_options_controls", "Controls", Page_OptionsInput);
		} else if(id() == Page_Localization) {
			title = consoleText("system_settings_3ds_language", "Language");
			languages(true, row++); languages(false, row++);
		} else if(id() == Page_OptionsVideo) {
			title = consoleText("system_menus_options_display", "Display");
			auto slider = std::make_unique<SliderWidget>(sliderSize(), hFontMenu, consoleText("system_menus_options_darkness", "Darkness"));
			slider->setValue(config.video.darkness);
			slider->valueChanged = [](int value) { config.video.darkness = value; if(!g_dualScreenTestWindow) config.save(); };
			addSettingsRow(std::move(slider), row++);
			auto stereo = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, consoleText("system_menus_options_adaptive_stereo", "Auto 3D"));
			stereo->setChecked(config.video.adaptiveStereo);
			stereo->stateChanged = [](bool value) {
				config.video.adaptiveStereo = value;
				#if ARX_HAVE_3DS
				ctrSetAdaptiveStereoEnabled(value); if(value) ctrAdaptiveStereoReset();
				#endif
				if(!g_dualScreenTestWindow) config.save();
			};
			addSettingsRow(std::move(stereo), row++);
			check("system_menus_options_interface_subtitles", "Subtitles", config.interface.showSubtitles);
		} else if(id() == Page_OptionsRender) {
			title = consoleText("system_settings_3ds_game", "Game");
			auto difficulty = std::make_unique<CycleTextWidget>(sliderSize(), hFontMenu, consoleText("system_menus_options_difficulty", "Level"));
			if(isOriginalGameRunning()) {
				// The original rules have no difficulty levels
				difficulty->addEntry(consoleText("system_newquest_mode_difficulty", "Original"));
				difficulty->setEnabled(false);
			} else {
				for(auto name : {"easy", "normal", "hard", "nightmare"}) {
					difficulty->addEntry(getLocalised(std::string("system_menus_options_difficulty_") + name, name));
				}
				difficulty->setValue(int(config.game.difficulty));
			}
			difficulty->valueChanged = [](int value, std::string_view) { config.game.difficulty = Difficulty(value); if(!g_dualScreenTestWindow) config.save(); };
			addSettingsRow(std::move(difficulty), row++);
			check("system_menus_options_autosave", "Autosave", config.game.autosave);
		} else {
			title = consoleText("system_menus_options_controls", "Controls");
			auto sensitivity = std::make_unique<SliderWidget>(sliderSize(), hFontMenu, consoleText("system_menus_options_cstick_sensitivity", "C-Stick"));
			sensitivity->setValue(config.input.mouseSensitivity);
			sensitivity->valueChanged = [](int value) { config.input.mouseSensitivity = value; GInput->setMouseSensitivity(value); if(!g_dualScreenTestWindow) config.save(); };
			addSettingsRow(std::move(sensitivity), row++);
			check("system_settings_3ds_invert", "Invert look", config.input.invertMouse);
			link("system_settings_3ds_bindings", "Button bindings", Page_OptionsInputCustomizeKeys1);
			#if ARX_HAVE_3DS
			link("system_settings_3ds_help", "Control guide", Page_Controls3DS);
			#endif
			auto reset = std::make_unique<TextWidget>(hFontMenu, consoleText("system_settings_3ds_reset", "Reset buttons"));
			reset->clicked = [](Widget * /* widget */) { config.consoleBindings = ctr::Defaults; g_mainMenu->bReInitAll = true; if(!g_dualScreenTestWindow) config.save(); };
			addSettingsRow(std::move(reset), row++);
		}
		auto heading = std::make_unique<TextWidget>(hFontMenu, title); heading->setEnabled(false);
		addCorner(std::move(heading), TopCenter);
		addBackButton(id() == Page_Options ? Page_None : Page_Options);
	}
private:
	void languages(bool text, int row) {
		Languages available = text ? getAvailableTextLanguages() : getAvailableAudioLanguages();
		std::vector<std::string> values;
		auto cycle = std::make_unique<CycleTextWidget>(sliderSize(), hFontMenu,
		                 consoleText(text ? "system_settings_3ds_text" : "system_settings_3ds_voice", text ? "Text" : "Voice"), hFontControls);
		for(const auto & entry : available) {
			cycle->addEntry(entry.second.name);
			if((text ? config.interface.language : config.audio.language) == entry.first) cycle->selectLast();
			values.push_back(entry.first);
		}
		cycle->setEnabled(values.size() > 1);
		cycle->valueChanged = [text, values](int value, std::string_view) {
			if(size_t(value) >= values.size()) return;
			if(text) { config.interface.language = values[size_t(value)]; g_playerBook.questBook.clear(); initLocalisation(); ARX_Text_Init(true); g_mainMenu->bReInitAll = true; }
			else config.audio.language = values[size_t(value)];
			if(!g_dualScreenTestWindow) config.save();
		};
		addSettingsRow(std::move(cycle), row);
	}
};

class ConsoleBindingHint final : public Widget {
public:
	explicit ConsoleBindingHint(float width) { m_rect = Rectf(width, RATIO_Y(70.f)); setEnabled(false); }
	WidgetType type() const override { return WidgetType_Text; }
	void render(bool /* mouseOver */) override {
		ARX_UNICODE_DrawTextInRect(hFontInGame, m_rect.topLeft(), m_rect.right,
		                          consoleText("system_settings_3ds_capture", "Press and release buttons. Hold START 1.5 s to cancel."), Color(232, 204, 142));
	}
};

class ConsoleBindingsPage final : public MenuPage {
public:
	explicit ConsoleBindingsPage(int index) : MenuPage(page(index)), m_index(index) { }
	static MENUSTATE page(int index) { return index == 0 ? Page_OptionsInputCustomizeKeys1 : index == 1 ? Page_OptionsInputCustomizeKeys2 : index == 2 ? Page_OptionsInputCustomizeKeys3 : index == 3 ? Page_OptionsInputCustomizeKeys4 : Page_OptionsInputCustomizeKeys5; }
	void init() override {
		reserveTop(); reserveBottom();
		int row = 0;
		for(int action = m_index * 3; action < std::min(int(ctr::Count), (m_index + 1) * 3); ++action) {
			addSettingsRow(std::make_unique<ConsoleBindingWidget>(ctr::Action(action), sliderSize().x), row++, 80.f);
		}
		auto hint = std::make_unique<ConsoleBindingHint>(sliderSize().x);
		hint->setEnabled(false); addSettingsRow(std::move(hint), 3, 80.f);
		auto title = std::make_unique<TextWidget>(hFontMenu, std::string(consoleText("system_settings_3ds_bindings", "Buttons")) + " " + std::to_string(m_index + 1) + "/5");
		title->setEnabled(false); addCorner(std::move(title), TopCenter);
		addBackButton(Page_OptionsInput);
		if(m_index > 0) { auto previous = std::make_unique<ButtonWidget>(buttonSize(16, 16), "graph/interface/menus/back"); previous->setTargetPage(page(m_index - 1)); addCorner(std::move(previous), BottomCenter); }
		if(m_index < 4) { auto next = std::make_unique<ButtonWidget>(buttonSize(16, 16), "graph/interface/menus/next"); next->setTargetPage(page(m_index + 1)); addCorner(std::move(next), BottomRight); }
	}
protected:
	bool navigateHorizontal(int direction) override {
		int next = std::clamp(m_index + direction, 0, 4);
		if(next != m_index) g_mainMenu->requestPage(page(next));
		return true;
	}
private:
	int m_index;
};

class LocalizationMenuPage final : public MenuPage {
	
	std::vector<std::string> m_textLanguages;
	std::vector<std::string> m_audioLanguages;
	
	CycleTextWidget * m_textLanguageSlider;
	CycleTextWidget * m_audioLanguageSlider;
	
public:
	
	LocalizationMenuPage()
		: MenuPage(Page_Localization)
	{ }
	
	void init() override {
		
		reserveBottom();
		
		addCenter(std::make_unique<Spacer>(hFontMainMenu->getLineHeight()));
		
		{
			std::unique_ptr<TextWidget> txt;
			if(g_iconFont) {
				txt = std::make_unique<TextWidget>(g_iconFont, getLocalised("system_localization_text"));
			} else {
				txt = std::make_unique<TextWidget>(hFontMenu, "Text");
			}
			txt->setEnabled(false);
			addCenter(std::move(txt));
		}
		
		{
			m_textLanguages.clear();
			auto slider = std::make_unique<CycleTextWidget>(sliderSize(), hFontMainMenu, "");
			slider->valueChanged = [this](int pos, std::string_view /* string */) {
				if(size_t(pos) >= m_textLanguages.size() || config.interface.language == m_textLanguages[size_t(pos)]) {
					return;
				}
				config.interface.language = m_textLanguages[size_t(pos)];
				g_playerBook.questBook.clear();
				initLocalisation();
				ARX_Text_Init(true);
				g_mainMenu->bReInitAll = true;
				if(!g_dualScreenTestWindow) {
					config.save();
				}
			};
			Languages languages = getAvailableTextLanguages();
			for(const Languages::value_type & language : languages) {
				slider->addEntry(language.second.name);
				if(m_textLanguages.empty() || config.interface.language == language.first) {
					slider->selectLast();
				}
				m_textLanguages.push_back(language.first);
			}
			slider->setEnabled(m_textLanguages.size() > 1);
			m_textLanguageSlider = slider.get();
			addCenter(std::move(slider));
		}
		
		addCenter(std::make_unique<Spacer>(hFontMainMenu->getLineHeight()));
		
		{
			std::unique_ptr<TextWidget> txt;
			if(g_iconFont) {
				txt = std::make_unique<TextWidget>(g_iconFont, getLocalised("system_localization_audio"));
			} else {
				txt = std::make_unique<TextWidget>(hFontMenu, "Audio");
			}
			txt->setEnabled(false);
			addCenter(std::move(txt));
		}
		
		{
			m_audioLanguages.clear();
			auto slider = std::make_unique<CycleTextWidget>(sliderSize(), hFontMainMenu, "");
			slider->valueChanged = [this](int pos, std::string_view /* string */) {
				if(size_t(pos) >= m_audioLanguages.size() || config.audio.language == m_audioLanguages[size_t(pos)]) {
					return;
				}
				config.audio.language = m_audioLanguages[size_t(pos)];
				if(!g_dualScreenTestWindow) {
					config.save();
				}
			};
			Languages languages = getAvailableAudioLanguages();
			for(const Languages::value_type & language : languages) {
				slider->addEntry(language.second.name);
				if(m_audioLanguages.empty() || config.audio.language == language.first) {
					slider->selectLast();
				}
				m_audioLanguages.push_back(language.first);
			}
			slider->setEnabled(m_audioLanguages.size() > 1);
			m_audioLanguageSlider = slider.get();
			addCenter(std::move(slider));
		}
		
		#if ARX_HAVE_3DS
		// Subtitles for speech (shown on the top screen); the rest of the interface page is unreachable on the 3DS
		addCenter(std::make_unique<Spacer>(hFontMainMenu->getLineHeight()));
		{
			std::string_view label = getLocalised("system_menus_options_interface_subtitles", "Subtitles");
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			cb->setChecked(config.interface.showSubtitles);
			cb->stateChanged = [](bool checked) {
				config.interface.showSubtitles = checked;
				if(!g_dualScreenTestWindow) {
					config.save();
				}
			};
			addCenter(std::move(cb));
		}
		{
			auto txt = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_menus_options_display", "Display"));
			txt->setTargetPage(Page_OptionsVideo);
			addCenter(std::move(txt));
		}
		addAutosaveCheckbox();
		{
			// Look speed of the C-Stick (CtrInputBackend), stored as the mouse sensitivity; the D-Pad keeps its speed.
			// A short label: the slider leaves 180 of the 292 units of the row, "C-Stick sensitivity" needs 215.
			std::string_view label = getLocalised("system_menus_options_cstick_sensitivity", "C-Stick");
			auto sld = std::make_unique<SliderWidget>(sliderSize(), hFontMenu, label);
			sld->valueChanged = [](int value) {
				config.input.mouseSensitivity = glm::clamp(value, 0, 10);
				GInput->setMouseSensitivity(config.input.mouseSensitivity);
				if(!g_dualScreenTestWindow) {
					config.save();
				}
			};
			sld->setValue(config.input.mouseSensitivity);
			addCenter(std::move(sld));
		}
		{
			// Scales only the damage to and from the player and the kill experience, read where they are dealt, so a
			// change applies at once, also in the middle of a game (decisions/0021-difficulty-levels.md).
			// Short words in the menu font: the row is 292 units, the arrows take 32, the label its width plus its
			// height (29), the value keeps the rest — "Level" + "Nightmare" 65 + 128, "Уровень" + "Кошмар" 105 + 103.
			std::string_view label = getLocalised("system_menus_options_difficulty", "Level");
			auto cb = std::make_unique<CycleTextWidget>(sliderSize(), hFontMenu, label);
			cb->valueChanged = [](int pos, std::string_view /* string */) {
				config.game.difficulty = Difficulty(glm::clamp(pos, 0, int(DifficultyNightmare)));
				if(!g_dualScreenTestWindow) {
					config.save();
				}
			};
			cb->addEntry(getLocalised("system_menus_options_difficulty_easy", "Easy"));
			cb->addEntry(getLocalised("system_menus_options_difficulty_normal", "Normal"));
			cb->addEntry(getLocalised("system_menus_options_difficulty_hard", "Hard"));
			cb->addEntry(getLocalised("system_menus_options_difficulty_nightmare", "Nightmare"));
			cb->setValue(int(config.game.difficulty));
			addCenter(std::move(cb));
		}
		{
			// What the console buttons do (read-only, the bindings are fixed)
			auto txt = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_menus_options_controls", "Controls"));
			txt->setTargetPage(Page_Controls3DS);
			addCenter(std::move(txt));
		}
		#else
		if(g_dualScreenLayout) {
			// The desktop dual screen layout (the reference of the port) has the autosave too, and its switch here
			addCenter(std::make_unique<Spacer>(hFontMainMenu->getLineHeight()));
			addAutosaveCheckbox();
		}
		#endif
		
		addCenter(std::make_unique<Spacer>(hFontMainMenu->getLineHeight()));
		
		#if ARX_HAVE_3DS
		addBackButton(Page_None); // opened straight from the main menu
		#else
		addBackButton(Page_Options);
		#endif

	}

private:

	//! Autosave before a change of level, [game] autosave_3ds (decisions/0032-autosave-on-level-change.md)
	void addAutosaveCheckbox() {
		std::string_view label = getLocalised("system_menus_options_autosave", "Autosave");
		auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
		cb->setChecked(config.game.autosave);
		cb->stateChanged = [](bool checked) {
			config.game.autosave = checked;
			if(!g_dualScreenTestWindow) {
				config.save();
			}
		};
		addCenter(std::move(cb));
	}

};

#if ARX_HAVE_3DS

/*!
 * A picture drawn opaque at one texel per screen pixel. In the dual layout the 640x480 canvas is shown at half size
 * on the 320x240 touch screen, so the widget is twice the texture size in canvas units. Used for the QR code of the
 * About pages: a phone camera does not read a scaled or blurred code.
 */
class ImageWidget final : public Widget {
	
public:
	
	explicit ImageWidget(TextureContainer * texture)
		: m_texture(texture)
	{
		arx_assert(m_texture);
		Vec2f size = Vec2f(m_texture->m_size) * 2.f;
		m_rect = Rectf(size.x, size.y);
		setEnabled(false); // a tap neither clicks nor selects it
	}
	
	void render(bool /* mouseOver */) override {
		// Corners on even canvas units (whole screen pixels, also while the menu window slides in) plus the half unit
		// that EERIEDrawBitmap takes off: every pixel then samples one texel at its centre, and the linear filter
		// (the only one of the 3DS renderer) does not blur the modules of the code
		Vec2f pos(std::floor(m_rect.left / 2.f) * 2.f + 0.5f, std::floor(m_rect.top / 2.f) * 2.f + 0.5f);
		UseRenderState state(render2D());
		EERIEDrawBitmap(Rectf(pos, m_rect.width(), m_rect.height()), 0.f, m_texture, Color::white);
	}
	
	WidgetType type() const override {
		return WidgetType_Image;
	}
	
private:
	
	TextureContainer * m_texture;
	
};

/*!
 * Read-only pages of localised lines (data/3ds/localisation/xtext_*_900_3ds.ini): the New 3DS buttons (bindings in
 * src/input/CtrInputBackend.cpp) over four pages, and "About the 3DS port" over eight. Each entry is one string; in a
 * "NAME — text" entry the part up to the em dash is drawn white and the text in the usual menu colour. Long entries
 * wrap. A page may end with a picture (the QR code of the support link).
 */
class ControlsMenuPage final : public MenuPage {
	
public:
	
	struct Entry {
		std::string_view key;
		std::string_view fallback;
	};
	
	enum TextStyle {
		MenuText,        //!< hFontMenu, the size of the other menu items (the Controls pages)
		SmallText,       //!< hFontInGame: about a quarter more text on a line and on a page (the About pages)
		SmallParagraphs, //!< hFontInGame, wrapped lines without the hanging indent: running text (the author's note)
	};
	
	ControlsMenuPage(MENUSTATE id, std::vector<Entry> entries, MENUSTATE back, MENUSTATE next,
	                 std::string_view pageNumber)
		: ControlsMenuPage(id, std::move(entries), back, next, pageNumber,
		                   Entry{ "system_menus_options_controls", "Controls" }, MenuText, std::string_view())
	{ }
	
	/*!
	 * \param title The localised page title, followed by the page number
	 * \param image UI texture (TextureContainer::LoadUI) drawn 1:1 under the entries, empty for none; a missing
	 *              file only leaves the picture out
	 */
	ControlsMenuPage(MENUSTATE id, std::vector<Entry> entries, MENUSTATE back, MENUSTATE next,
	                 std::string_view pageNumber, Entry title, TextStyle textStyle, std::string_view image)
		: MenuPage(id)
		, m_entries(std::move(entries))
		, m_back(back)
		, m_next(next)
		, m_pageNumber(pageNumber)
		, m_title(title)
		, m_textStyle(textStyle)
		, m_image(image)
	{
		m_rowSpacing = 3;
	}
	
	void init() override {
		
		reserveTop();
		reserveBottom();
		
		// The fonts are recreated with the language, take the current one
		Font * font = (m_textStyle == MenuText) ? hFontMenu : hFontInGame;
		
		for(const Entry & entry : m_entries) {
			// The remembered buff set is an addition of the port, L with a rune is not
			if(isOriginalGameRunning() && (entry.key == "system_controls_3ds_cast_hold"
			                               || entry.key == "system_controls_3ds_remember_buffs")) {
				continue;
			}
			std::string line(getLocalised(entry.key, entry.fallback));
			// Nothing is repeated without a prepared spell in the original mode
			if(isOriginalGameRunning() && entry.key == "system_controls_3ds_zr") {
				line = getLocalised("system_newquest_mode_zr", "ZR \xe2\x80\x94 cast the prepared spell");
			}
			static constexpr const char * bindingKeys[] = {"system_controls_3ds_a", "system_controls_3ds_r", "system_controls_3ds_b",
				"system_controls_3ds_y", "system_controls_3ds_x", "system_controls_3ds_zl", "system_controls_3ds_zr",
				"system_controls_3ds_l", "system_controls_3ds_l_a", "system_controls_3ds_l_r_a", "system_controls_3ds_l_y",
				"system_controls_3ds_remember_buffs", "system_controls_3ds_start", "system_controls_3ds_diagnostics"};
			for(size_t i = 0; i < ctr::Count; ++i) {
				if(entry.key == bindingKeys[i]) {
					size_t dash = line.find(" — ");
					if(dash != std::string::npos) line = ctr::name(config.consoleBindings[i]) + line.substr(dash);
				}
			}
			const size_t dash = line.find(" — ");
			if(dash != std::string::npos && entry.key == "system_controls_3ds_weapon_hold") line = ctr::name(config.consoleBindings[ctr::Modifier]) + line.substr(dash);
			if(dash != std::string::npos && entry.key == "system_controls_3ds_cast_hold") line = ctr::name(config.consoleBindings[ctr::Cast]) + line.substr(dash);
			if(entry.key == "system_controls_3ds_l_rune") {
				size_t plus = line.find('+');
				if(plus != std::string::npos) line = ctr::name(config.consoleBindings[ctr::Modifier]) + line.substr(plus);
			}
			addEntry(font, line);
		}
		
		// About the port: the rules of the running game, and on the first page of the changes what the original has not
		if(id() == Page_About3DS && g_dualScreenLayout && g_canResumeGame) {
			std::string line(getLocalised("system_newquest_mode_current", "Mode"));
			line += " \xe2\x80\x94 ";
			line += gameplayMode() == GameplayMode::Original
			        ? getLocalised("system_newquest_mode_original", "As in the original")
			        : getLocalised("system_newquest_mode_port", "With port additions");
			addEntry(font, line);
		}
		if(id() == Page_About3DS4 && isOriginalGameRunning()) {
			addEntry(font, getLocalised("system_newquest_mode_additions_only",
			                            "New mechanics and difficulty: only in the mode with port additions."));
		}
		
		if(!m_image.empty()) {
			if(TextureContainer * texture = TextureContainer::LoadUI(m_image)) {
				addCenter(std::make_unique<ImageWidget>(texture));
			}
		}
		
		// Added after the entries: addCenter() stacks every widget added before it, the title stays in the strip
		// kept by reserveTop(); between the title and the buttons (323 units) there is room for ten lines of
		// hFontMenu or twelve of hFontInGame, addCenter() squeezes only the row spacing
		{
			std::string title(getLocalised(m_title.key, m_title.fallback));
			title += ' ';
			title += m_pageNumber;
			auto txt = std::make_unique<TextWidget>(hFontMenu, title);
			txt->setEnabled(false);
			addCorner(std::move(txt), TopCenter);
		}
		
		addBackButton(m_back);
		
		if(m_next != NOP) {
			auto cb = std::make_unique<ButtonWidget>(buttonSize(16, 16), "graph/interface/menus/next");
			cb->setTargetPage(m_next);
			addCorner(std::move(cb), BottomRight);
		}
		
	}
	
protected:
	
	// Menu navigation: left and right turn the pages, right to the next one and left to the previous one (the back
	// target of the pages after the first); B leaves like the back button
	bool navigateHorizontal(int direction) override {
		MENUSTATE target = NOP;
		if(direction > 0) {
			target = m_next;
		} else if(isListPage(m_back)) {
			target = m_back;
		}
		if(target != NOP && g_mainMenu) {
			ARX_SOUND_PlayMenu(g_snd.MENU_CLICK);
			g_mainMenu->requestPage(target);
		}
		return true;
	}
	
private:
	
	//! Whether the page is one of these lists, i.e. a back target that is the previous page and not the way out
	static bool isListPage(MENUSTATE page) {
		switch(page) {
			case Page_Controls3DS:
			case Page_Controls3DS2:
			case Page_Controls3DS3:
			case Page_Controls3DS4:
			case Page_Controls3DS5:
			case Page_About3DS:
			case Page_About3DS2:
			case Page_About3DS3:
			case Page_About3DS4:
			case Page_About3DS5:
			case Page_About3DS6:
			case Page_About3DS7:
			case Page_About3DS8:
				return true;
			default:
				return false;
		}
	}
	
	void addEntry(Font * font, std::string_view text) {
		
		const float width = m_rect.width();
		const float indent = (m_textStyle == SmallParagraphs) ? 0.f : RATIO_X(16.f);
		
		constexpr std::string_view separator = " \xe2\x80\x94 "; // " — "
		std::string_view name;
		std::string_view action = text;
		size_t split = text.find(separator);
		if(split != std::string_view::npos) {
			std::string_view prefix = text.substr(0, split + separator.size());
			if(float(font->getTextSize(prefix).advance()) <= width * 0.75f) {
				name = prefix;
				action = text.substr(prefix.size());
			}
		}
		
		auto panel = std::make_unique<PanelWidget>();
		
		float nameWidth = 0.f;
		if(!name.empty()) {
			auto txt = std::make_unique<TextWidget>(font, name);
			txt->setEnabled(false);
			txt->forceDisplay(TextWidget::MouseOver); // white
			nameWidth = float(font->getTextSize(name).advance());
			panel->add(std::move(txt));
		}
		
		float y = 0.f;
		bool first = true;
		for(const std::string & line : wrapText(font, action, width - nameWidth, width - indent)) {
			if(!line.empty()) {
				auto txt = std::make_unique<TextWidget>(font, line);
				txt->setEnabled(false);
				txt->setPosition(Vec2f(first ? nameWidth : indent, y));
				panel->add(std::move(txt));
			}
			first = false;
			y += float(font->getLineHeight());
		}
		
		addCenter(std::move(panel), false);
		
	}
	
	std::vector<Entry> m_entries;
	MENUSTATE m_back;
	MENUSTATE m_next;
	std::string_view m_pageNumber;
	Entry m_title;
	TextStyle m_textStyle;
	std::string_view m_image;
	
};

#endif // ARX_HAVE_3DS

class VideoOptionsMenuPage final : public MenuPage {
	
	CheckboxWidget * m_fullscreenCheckbox;
	CycleTextWidget * m_resolutionSlider;
	SliderWidget * m_gammaSlider;
	CheckboxWidget * m_minimizeOnFocusLostCheckbox;
	TextWidget * m_applyButton;
	bool m_fullscreen;
	DisplayMode m_mode;
	
public:
	
	VideoOptionsMenuPage()
		: MenuPage(Page_OptionsVideo)
		, m_fullscreenCheckbox(nullptr)
		, m_resolutionSlider(nullptr)
		, m_gammaSlider(nullptr)
		, m_minimizeOnFocusLostCheckbox(nullptr)
		, m_applyButton(nullptr)
		, m_fullscreen(false)
	{ }
	
	void init() override {
		
		reserveBottom();
		
		#if ARX_HAVE_3DS
		{
			std::string_view label = getLocalised("system_menus_options_darkness", "Darkness");
			auto sld = std::make_unique<SliderWidget>(sliderSize(), hFontMenu, label);
			sld->setValue(config.video.darkness);
			sld->valueChanged = [](int value) {
				config.video.darkness = glm::clamp(value, 0, 10);
				if(!g_dualScreenTestWindow) {
					config.save();
				}
			};
			addCenter(std::move(sld));
		}
		{
			// Adaptive stereo (decisions/0019-adaptive-stereo.md): on, the right eye gives way while the frame rate is
			// low; off, the 3D slider is applied as it is. Applies at once; switched on, it starts anew (full depth).
			std::string_view label = getLocalised("system_menus_options_adaptive_stereo", "Auto 3D");
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			cb->setChecked(config.video.adaptiveStereo);
			cb->stateChanged = [](bool checked) {
				config.video.adaptiveStereo = checked;
				ctrSetAdaptiveStereoEnabled(checked);
				if(checked) {
					ctrAdaptiveStereoReset();
				}
				if(!g_dualScreenTestWindow) {
					config.save();
				}
			};
			addCenter(std::move(cb));
		}
		addBackButton(Page_Localization);
		return;
		#endif

		m_fullscreen = config.video.fullscreen;
		m_mode = config.video.mode;
		
		#if !ARX_HAVE_3DS // no window, display modes or GL options on the 3DS
		{
			std::string_view label = getLocalised("system_menus_options_videos_full_screen");
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			cb->setChecked(config.video.fullscreen);
			cb->stateChanged = [this](bool checked) {
				m_fullscreen = checked;
				m_resolutionSlider->setEnabled(m_fullscreen);
				updateGammaSlider();
				updateMinimizeOnFocusLostStateCheckbox();
				updateApplyButton();
			};
			m_fullscreenCheckbox = cb.get();
			addCenter(std::move(cb));
		}
		#endif
		
		#if !ARX_HAVE_3DS // no window, display modes or GL options on the 3DS
		{
			std::string_view label = getLocalised("system_menus_options_video_resolution");
			auto slider = std::make_unique<CycleTextWidget>(sliderSize(), hFontMenu, label, hFontControls);
			slider->valueChanged = [this](int pos, std::string_view /* string */) {
				const RenderWindow::DisplayModes & modes = mainApp->getWindow()->getDisplayModes();
				if(size_t(pos) < modes.size()) {
					m_mode = modes[size_t(pos)];
				} else {
					m_mode = DisplayMode();
				}
				updateApplyButton();
			};
			slider->setEnabled(config.video.fullscreen);
			
			for(const DisplayMode & mode : mainApp->getWindow()->getDisplayModes()) {
				
				// Find the aspect ratio
				Vec2i aspect = mode.resolution / Vec2i(std::gcd(mode.resolution.x, mode.resolution.y));
				
				std::stringstream ss;
				ss << mode;
				if(aspect.x < 50 && aspect.y < 50) {
					if(aspect.y == 5) {
						// 8:5 is conventionally called 16:10
						aspect *= 2;
					}
					ss << " (" << aspect.x << ':' << aspect.y << ')';
				}
				
				slider->addEntry(ss.str());
				if(mode == config.video.mode) {
					slider->selectLast();
				}
				
			}
			
			slider->addEntry(getLocalised("system_menus_options_video_resolution_desktop"));
			if(config.video.mode.resolution == Vec2i(0)) {
				slider->selectLast();
			}
			
			m_resolutionSlider = slider.get();
			addCenter(std::move(slider));
		}
		#endif
		
		#if !ARX_HAVE_3DS // no window, display modes or GL options on the 3DS
		{
			std::string_view label = getLocalised("system_menus_options_video_gamma");
			auto sld = std::make_unique<SliderWidget>(sliderSize(), hFontMenu, label);
			sld->valueChanged = [this](int value) {
				if(m_gammaSlider->isEnabled()) {
					ARXMenu_Options_Video_SetGamma(float(value));
				}
			};
			m_gammaSlider = sld.get();
			addCenter(std::move(sld));
			updateGammaSlider();
		}
		#endif
		
		#if !ARX_HAVE_3DS // no window, display modes or GL options on the 3DS
		{
			std::string_view label = getLocalised("system_menus_options_videos_minimize_on_focus_lost");
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			cb->stateChanged = [this](bool checked) {
				if(m_minimizeOnFocusLostCheckbox->isEnabled()) {
					config.window.minimizeOnFocusLost = checked;
					mainApp->getWindow()->setMinimizeOnFocusLost(config.window.minimizeOnFocusLost);
				}
			};
			m_minimizeOnFocusLostCheckbox = cb.get();
			addCenter(std::move(cb));
			updateMinimizeOnFocusLostStateCheckbox();
		}
		#endif
		
		addCenter(std::make_unique<Spacer>(hFontMenu->getLineHeight() / 2));
		
		#if !ARX_HAVE_3DS // no window, display modes or GL options on the 3DS
		{
			std::string_view label = getLocalised("system_menus_options_video_vsync");
			auto cb = std::make_unique<CycleTextWidget>(sliderSize(), hFontMenu, label);
			cb->valueChanged = [](int pos, std::string_view /* string */) {
				config.video.vsync = pos > 1 ? -1 : pos;
				mainApp->getWindow()->setVSync(config.video.vsync);
			};
			cb->addEntry(getLocalised("system_menus_options_video_vsync_off"));
			if(benchmark::isEnabled()) {
				cb->setValue(0);
				cb->setEnabled(false);
			} else {
				cb->addEntry(getLocalised("system_menus_options_video_vsync_on"));
				cb->addEntry(getLocalised("system_menus_options_video_vsync_auto"));
				cb->setValue(config.video.vsync < 0 ? 2 : config.video.vsync);
			}
			addCenter(std::move(cb));
		}
		#endif
		
		#if !ARX_HAVE_3DS // no window, display modes or GL options on the 3DS
		{
			std::string_view label = getLocalised("system_menus_options_video_fps_limit");
			auto cb = std::make_unique<CycleTextWidget>(sliderSize(), hFontMenu, label);
			cb->valueChanged = [](int pos, std::string_view string) {
				if(pos == 0) {
					config.video.fpsLimit = 0;
				} else {
					config.video.fpsLimit = util::toInt(string).value_or(-1);
				}
			};
			cb->addEntry(getLocalised("system_menus_options_video_fps_limit_off"));
			cb->setValue(0);
			if(benchmark::isEnabled()) {
				cb->setEnabled(false);
			} else {
				std::vector<s32> rates;
				rates.push_back(30);
				rates.push_back(60);
				rates.push_back(72);
				rates.push_back(75);
				rates.push_back(100);
				rates.push_back(120);
				rates.push_back(144);
				rates.push_back(150);
				rates.push_back(200);
				for(const DisplayMode & mode : mainApp->getWindow()->getDisplayModes()) {
					if(mode.refresh) {
						rates.push_back(mode.refresh);
						if(mode.refresh >= 60) {
							rates.push_back(2 * mode.refresh);
						}
					}
				}
				if(config.video.fpsLimit > 0) {
					rates.push_back(config.video.fpsLimit);
				}
				std::sort(rates.begin(), rates.end());
				rates.erase(std::unique(rates.begin(), rates.end()), rates.end());
				for(s32 refresh : rates) {
					cb->addEntry(std::to_string(refresh));
					if(config.video.fpsLimit == refresh) {
						cb->selectLast();
					}
				}
				cb->addEntry(getLocalised("system_menus_options_video_fps_limit_display"));
				if(config.video.fpsLimit < 0) {
					cb->selectLast();
				}
			}
			addCenter(std::move(cb));
		}
		#endif
		
		addCenter(std::make_unique<Spacer>(hFontMenu->getLineHeight() / 2));
		
		{
			std::string_view label = getLocalised("system_menus_options_video_fov");
			auto sld = std::make_unique<SliderWidget>(sliderSize(), hFontMenu, label);
			sld->valueChanged = [](int value) noexcept {
				config.video.fov = 50.f + float(value) * 5.f;
			};
			sld->setValue(glm::clamp(int((config.video.fov - 50.f) / 5.f), 0, 10));
			addCenter(std::move(sld));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_videos_view_bobbing");
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			cb->setChecked(config.video.viewBobbing);
			cb->stateChanged = [](bool checked) noexcept {
				config.video.viewBobbing = checked;
			};
			m_fullscreenCheckbox = cb.get();
			addCenter(std::move(cb));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_videos_screen_shake");
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			cb->setChecked(config.video.screenShake);
			cb->stateChanged = [](bool checked) noexcept {
				config.video.screenShake = checked;
			};
			m_fullscreenCheckbox = cb.get();
			addCenter(std::move(cb));
		}
		
		#if !ARX_HAVE_3DS // no window, display modes or GL options on the 3DS
		{
			auto txt = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_menus_video_apply"));
			txt->clicked = [this](Widget * /* widget */) {
				
				config.video.mode = m_mode;
				
				if(!m_fullscreen) {
					if(config.video.mode.resolution == Vec2i(0)) {
						LogInfo << "Configuring automatic fullscreen resolution selection";
					} else {
						LogInfo << "Configuring fullscreen resolution to " << config.video.mode;
					}
				}
				
				RenderWindow * window = mainApp->getWindow();
				
				if(!g_dualScreenLayout && (window->isFullScreen() != m_fullscreen || m_fullscreen)) {
					GRenderer->Clear(Renderer::ColorBuffer);
					mainApp->getWindow()->showFrame();
					mainApp->setWindowSize(m_fullscreen);
				}
				
				g_mainMenu->bReInitAll = true;
				
			};
			txt->setEnabled(false);
			m_applyButton = txt.get();
			addCorner(std::move(txt), BottomRight);
		}
		#endif
		
		addBackButton(Page_Options);
		
	}
	
private:
	
	void updateGammaSlider() {
		
		if(m_fullscreen) {
			m_gammaSlider->setValue(int(config.video.gamma));
			m_gammaSlider->setEnabled(true);
		} else {
			m_gammaSlider->setEnabled(false);
			m_gammaSlider->setValue(5);
		}
		
	}
	
	void updateMinimizeOnFocusLostStateCheckbox() {
		
		if(m_fullscreen) {
			Window::MinimizeSetting minimize = mainApp->getWindow()->willMinimizeOnFocusLost();
			bool checked = (minimize == Window::Enabled || minimize == Window::AlwaysEnabled);
			bool enabled = (minimize != Window::AlwaysDisabled && minimize != Window::AlwaysEnabled);
			m_minimizeOnFocusLostCheckbox->setChecked(checked);
			m_minimizeOnFocusLostCheckbox->setEnabled(enabled);
		} else {
			m_minimizeOnFocusLostCheckbox->setEnabled(false);
			m_minimizeOnFocusLostCheckbox->setChecked(false);
		}
		
	}
	
	void updateApplyButton() {
		
		bool enable = (m_mode != config.video.mode || m_fullscreen != config.video.fullscreen);
		m_applyButton->setEnabled(enable);
		
	}
	
};

class RenderOptionsMenuPage final : public MenuPage {
	
public:
	
	RenderOptionsMenuPage()
		: MenuPage(Page_OptionsRender)
		, m_alphaCutoutAntialiasingCycleText(nullptr)
	{ }
	
	CycleTextWidget * m_alphaCutoutAntialiasingCycleText;
	
	void init() override {
		
		reserveBottom();
		
		// Renderer selection
		#if !ARX_HAVE_3DS // no window, display modes or GL options on the 3DS
		{
			std::string_view label = getLocalised("system_menus_options_video_renderer");
			auto slider = std::make_unique<CycleTextWidget>(sliderSize(), hFontMenu, label);
			slider->valueChanged = [](int pos, std::string_view /* string */) {
				switch(pos) {
					case 0:  config.video.renderer = "auto"; break;
					case 1:  config.video.renderer = "OpenGL";  break;
					default: arx_unreachable();
				}
			};
			slider->addEntry("Auto-Select");
			slider->selectLast();
			slider->addEntry("OpenGL");
			if(config.video.renderer == "OpenGL") {
				slider->selectLast();
			}
			addCenter(std::move(slider));
		}
		#endif
		
		addCenter(std::make_unique<Spacer>(hFontMenu->getLineHeight() / 2));
		
		{
			std::string_view label = getLocalised("system_menus_options_detail");
			auto cb = std::make_unique<CycleTextWidget>(sliderSize(), hFontMenu, label);
			cb->valueChanged = [](int pos, std::string_view /* string */) {
				ARXMenu_Options_Video_SetDetailsQuality(pos);
			};
			cb->addEntry(getLocalised("system_menus_options_video_texture_low"));
			cb->addEntry(getLocalised("system_menus_options_video_texture_med"));
			cb->addEntry(getLocalised("system_menus_options_video_texture_high"));
			cb->setValue(config.video.levelOfDetail);
			addCenter(std::move(cb));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_video_brouillard");
			auto sld = std::make_unique<SliderWidget>(sliderSize(), hFontMenu, label);
			sld->valueChanged = [](int value) {
				ARXMenu_Options_Video_SetFogDistance(value);
			};
			sld->setValue(int(config.video.fogDistance));
			addCenter(std::move(sld));
		}
		
		#if !ARX_HAVE_3DS // no window, display modes or GL options on the 3DS
		{
			std::string_view label = getLocalised("system_menus_options_video_antialiasing");
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			cb->setChecked(config.video.antialiasing);
			cb->stateChanged = [this](bool checked) {
				config.video.antialiasing = checked;
				setAlphaCutoutAntialisingState();
			};
			addCenter(std::move(cb));
		}
		#endif
		
		{
			std::string_view label = getLocalised("system_menus_options_video_colorkey_antialiasing");
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			cb->setChecked(config.video.colorkeyAntialiasing);
			cb->stateChanged = [](bool checked) {
				config.video.colorkeyAntialiasing = checked;
				GRenderer->reloadColorKeyTextures();
			};
			addCenter(std::move(cb));
		}
		
		#if !ARX_HAVE_3DS // no window, display modes or GL options on the 3DS
		{
			std::string_view label = getLocalised("system_menus_options_video_alpha_cutout_antialiasing");
			auto cb = std::make_unique<CycleTextWidget>(sliderSize(), hFontMenu, label);
			cb->valueChanged = [](int pos, std::string_view /* string */) noexcept {
				config.video.alphaCutoutAntialiasing = pos;
			};
			cb->addEntry(getLocalised("system_menus_options_video_alpha_cutout_antialiasing_off"));
			Renderer::AlphaCutoutAntialising maxAA = GRenderer->getMaxSupportedAlphaCutoutAntialiasing();
			if(maxAA >= Renderer::FuzzyAlphaCutoutAA) {
				cb->addEntry(getLocalised("system_menus_options_video_alpha_cutout_antialiasing_fuzzy"));
			}
			if(maxAA >= Renderer::CrispAlphaCutoutAA) {
				cb->addEntry(getLocalised("system_menus_options_video_alpha_cutout_antialiasing_crisp"));
			}
			m_alphaCutoutAntialiasingCycleText = cb.get();
			setAlphaCutoutAntialisingState();
			addCenter(std::move(cb));
		}
		#endif
		
		#if !ARX_HAVE_3DS // no window, display modes or GL options on the 3DS
		{
			std::string_view label = getLocalised("system_menus_options_video_texture_filter_anisotropic");
			auto cb = std::make_unique<CycleTextWidget>(sliderSize(), hFontMenu, label);
			cb->valueChanged = [](int pos, std::string_view string) {
				int anisotropy = 1;
				if(pos > 0) {
					if(!string.empty() && string[0] == 'x') {
						anisotropy = util::toInt(string.substr(1)).value_or(1);
					} else {
						anisotropy = 9001;
					}
				}
				config.video.maxAnisotropicFiltering = anisotropy;
				GRenderer->setMaxAnisotropy(anisotropy);
			};
			cb->addEntry(getLocalised("system_menus_options_video_filter_anisotropic_off"));
			int maxAnisotropy = int(GRenderer->getMaxSupportedAnisotropy());
			int selected = 0;
			if(maxAnisotropy > 1) {
				int i = 1;
				std::ostringstream oss;
				for(int anisotropy = 2; ; anisotropy *= 2, i++) {
					if(anisotropy > maxAnisotropy) {
						anisotropy = maxAnisotropy;
					}
					oss.str(std::string());
					oss << 'x' << anisotropy;
					cb->addEntry(oss.str());
					if(config.video.maxAnisotropicFiltering == anisotropy) {
						selected = i;
					}
					if(config.video.maxAnisotropicFiltering > anisotropy
					   && config.video.maxAnisotropicFiltering < anisotropy * 2
					   && config.video.maxAnisotropicFiltering <= maxAnisotropy) {
						oss.str(std::string());
						oss << 'x' << config.video.maxAnisotropicFiltering;
						cb->addEntry(oss.str());
						selected = ++i;
					}
					if(anisotropy == maxAnisotropy) {
						i++;
						break;
					}
				}
				cb->addEntry(getLocalised("system_menus_options_video_filter_anisotropic_max"));
				if(config.video.maxAnisotropicFiltering > maxAnisotropy) {
					selected = i;
				}
			}
			cb->setValue(selected);
			cb->setEnabled(maxAnisotropy > 1);
			addCenter(std::move(cb));
		}
		#endif
		
		addBackButton(Page_Options);
		
	}
	
private:
	
	void setAlphaCutoutAntialisingState() {
		
		CycleTextWidget * cb = m_alphaCutoutAntialiasingCycleText;
		
		int maxAA = int(GRenderer->getMaxSupportedAlphaCutoutAntialiasing());
		if(config.video.antialiasing || maxAA == int(Renderer::NoAlphaCutoutAA)) {
			int value = config.video.alphaCutoutAntialiasing;
			if(value > maxAA) {
				value = int(Renderer::NoAlphaCutoutAA);
			}
			cb->setValue(value);
			cb->setEnabled(true);
		} else {
			cb->setValue(0);
			cb->setEnabled(false);
		}
		
	}
	
};

class InterfaceOptionsMenuPage final : public MenuPage {
	
public:
	
	InterfaceOptionsMenuPage()
		: MenuPage(Page_OptionsInterface)
	{ }
	
	void init() override {
		
		reserveBottom();
		
		{
			std::string_view label = getLocalised("system_menus_options_video_crosshair");
			label = getLocalised("system_menus_options_interface_crosshair", label);
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			cb->setChecked(config.interface.showCrosshair);
			cb->stateChanged = [](bool checked) noexcept {
				config.interface.showCrosshair = checked;
			};
			addCenter(std::move(cb));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_interface_limit_speech_width");
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			cb->setChecked(config.interface.limitSpeechWidth);
			cb->stateChanged = [](bool checked) noexcept {
				config.interface.limitSpeechWidth = checked;
			};
			addCenter(std::move(cb));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_interface_cinematic_widescreen_mode");
			auto cb = std::make_unique<CycleTextWidget>(sliderSize(), hFontMenu, label, hFontControls);
			cb->valueChanged = [](int pos, std::string_view /* string */) noexcept {
				config.interface.cinematicWidescreenMode = CinematicWidescreenMode(pos);
			};
			cb->addEntry(getLocalised("system_menus_options_interface_letterbox"));
			cb->addEntry(getLocalised("system_menus_options_interface_hard_edges"));
			cb->addEntry(getLocalised("system_menus_options_interface_fade_edges"));
			cb->setValue(config.interface.cinematicWidescreenMode);
			addCenter(std::move(cb));
		}
		
		addCenter(std::make_unique<Spacer>(hFontMenu->getLineHeight() / 2));
		
		{
			std::string_view label = getLocalised("system_menus_options_interface_hud_scale");
			auto sld = std::make_unique<SliderWidget>(sliderSize(), hFontMenu, label);
			sld->valueChanged = [](int value) {
				config.interface.hudScale = float(value) * 0.1f;
				g_hudRoot.recalcScale();
			};
			sld->setValue(int(config.interface.hudScale * 10.f));
			addCenter(std::move(sld));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_interface_hud_scale_integer");
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			cb->setChecked(config.interface.hudScaleInteger);
			cb->stateChanged = [](bool checked ) {
				config.interface.hudScaleInteger = checked;
				g_hudRoot.recalcScale();
			};
			addCenter(std::move(cb));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_interface_book_scale");
			auto sld = std::make_unique<SliderWidget>(sliderSize(), hFontMenu, label);
			sld->valueChanged = [](int value) noexcept {
				config.interface.bookScale = float(value) * 0.1f;
			};
			sld->setValue(int(config.interface.bookScale * 10.f));
			addCenter(std::move(sld));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_interface_book_scale_integer");
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			cb->setChecked(config.interface.bookScaleInteger);
			cb->stateChanged = [](bool checked) noexcept {
				config.interface.bookScaleInteger = checked;
			};
			addCenter(std::move(cb));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_interface_cursor_scale");
			auto sld = std::make_unique<SliderWidget>(sliderSize(), hFontMenu, label);
			sld->valueChanged = [](int value) noexcept {
				config.interface.cursorScale = float(value) * 0.1f;
			};
			sld->setValue(int(config.interface.cursorScale * 10.f));
			addCenter(std::move(sld));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_interface_cursor_scale_integer");
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			cb->setChecked(config.interface.cursorScaleInteger);
			cb->stateChanged = [](bool checked) noexcept {
				config.interface.cursorScaleInteger = checked;
			};
			addCenter(std::move(cb));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_interface_scale_filter");
			auto cb = std::make_unique<CycleTextWidget>(sliderSize(), hFontMenu, label);
			cb->valueChanged = [](int pos, std::string_view /* string */) noexcept {
				config.interface.scaleFilter = UIScaleFilter(pos);
			};
			cb->addEntry(getLocalised("system_menus_options_video_filter_nearest"));
			cb->addEntry(getLocalised("system_menus_options_video_filter_bilinear"));
			cb->setValue(config.interface.scaleFilter);
			addCenter(std::move(cb));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_interface_font_size");
			auto sld = std::make_unique<SliderWidget>(sliderSize(), hFontMenu, label);
			sld->valueChanged = [](int value) {
				config.interface.fontSize = 0.75f + float(value) / 20.f;
				ARX_Text_Init();
			};
			sld->setValue(int(glm::clamp((config.interface.fontSize - 0.75f) * 20.f + 0.5f, 0.f, 10.f)));
			addCenter(std::move(sld));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_interface_font_weight");
			auto cb = std::make_unique<CycleTextWidget>(sliderSize(), hFontMenu, label);
			cb->valueChanged = [](int pos, std::string_view /* string */) {
				config.interface.fontWeight = pos;
				ARX_Text_Init();
			};
			cb->addEntry(getLocalised("system_menus_options_interface_font_weight_0"));
			cb->addEntry(getLocalised("system_menus_options_interface_font_weight_1"));
			cb->addEntry(getLocalised("system_menus_options_interface_font_weight_2"));
			cb->addEntry(getLocalised("system_menus_options_interface_font_weight_3"));
			cb->addEntry(getLocalised("system_menus_options_interface_font_weight_4"));
			cb->addEntry(getLocalised("system_menus_options_interface_font_weight_5"));
			cb->setValue(config.interface.fontWeight);
			addCenter(std::move(cb));
		}
		
		addBackButton(Page_Options);
		
	}
	
};


class AudioOptionsMenuPage final : public MenuPage {
	
public:
	
	AudioOptionsMenuPage()
		: MenuPage(Page_OptionsAudio)
	{ }
	
	void init() override {
		
		reserveBottom();
		
		// Audio backend selection
		{
			std::string_view label = getLocalised("system_menus_options_audio_device");
			auto slider = std::make_unique<CycleTextWidget>(sliderSize(), hFontMenu, label, hFontControls);
			slider->valueChanged = [](int pos, std::string_view string) {
				ARXMenu_Options_Audio_SetDevice((pos == 0) ? "auto" : string);
			};
			slider->addEntry("Default");
			slider->selectLast();
			for(std::string_view device : audio::getDevices()) {
				slider->addEntry(device);
				if(config.audio.device == device) {
					slider->selectLast();
				}
			}
			addCenter(std::move(slider));
		}
		
		addCenter(std::make_unique<Spacer>(hFontMenu->getLineHeight() / 2));
		
		{
			std::string_view label = getLocalised("system_menus_options_audio_master_volume");
			auto sld = std::make_unique<SliderWidget>(sliderSize(), hFontMenu, label);
			sld->valueChanged = [](int value) {
				ARXMenu_Options_Audio_SetMasterVolume(value);
			};
			sld->setValue(int(config.audio.volume)); // TODO use float sliders
			addCenter(std::move(sld));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_audio_effects_volume");
			auto sld = std::make_unique<SliderWidget>(sliderSize(), hFontMenu, label);
			sld->valueChanged = [](int value) {
				ARXMenu_Options_Audio_SetSfxVolume(value);
			};
			sld->setValue(int(config.audio.sfxVolume));
			addCenter(std::move(sld));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_audio_speech_volume");
			auto sld = std::make_unique<SliderWidget>(sliderSize(), hFontMenu, label);
			sld->valueChanged = [](int value) {
				ARXMenu_Options_Audio_SetSpeechVolume(value);
			};
			sld->setValue(int(config.audio.speechVolume));
			addCenter(std::move(sld));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_audio_ambiance_volume");
			auto sld = std::make_unique<SliderWidget>(sliderSize(), hFontMenu, label);
			sld->valueChanged = [](int value) {
				ARXMenu_Options_Audio_SetAmbianceVolume(value);
			};
			sld->setValue(int(config.audio.ambianceVolume));
			addCenter(std::move(sld));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_audio_mute_on_focus_lost");
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			cb->setChecked(config.audio.muteOnFocusLost);
			cb->stateChanged = [](bool checked) {
				config.audio.muteOnFocusLost = checked;
				if(!mainApp->getWindow()->hasFocus()) {
					ARXMenu_Options_Audio_SetMuted(config.audio.muteOnFocusLost);
				}
			};
			addCenter(std::move(cb));
		}
		
		addCenter(std::make_unique<Spacer>(hFontMenu->getLineHeight() / 2));
		
		{
			std::string_view label = getLocalised("system_menus_options_audio_eax");
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			if(audio::isReverbSupported()) {
				cb->setChecked(config.audio.eax);
			} else {
				cb->setEnabled(false);
			}
			cb->stateChanged = [](bool checked) {
				config.audio.eax = checked;
				ARX_SOUND_SetReverb(config.audio.eax);
			};
			addCenter(std::move(cb));
		}
		
		audio::HRTFStatus hrtf = audio::getHRTFStatus();
		if(hrtf != audio::HRTFUnavailable) {
			std::string_view label = getLocalised("system_menus_options_audio_hrtf");
			auto slider = std::make_unique<CycleTextWidget>(sliderSize(), hFontMenu, label);
			slider->valueChanged = [](int pos, std::string_view /* string */) {
				switch(pos) {
					case 0: config.audio.hrtf = audio::HRTFDisable; break;
					case 1: config.audio.hrtf = audio::HRTFDefault; break;
					case 2: config.audio.hrtf = audio::HRTFEnable; break;
					default: arx_unreachable();
				}
				audio::setHRTFEnabled(config.audio.hrtf);
			};
			slider->addEntry("Disabled");
			if(config.audio.hrtf == audio::HRTFDisable || hrtf == audio::HRTFForbidden) {
				slider->selectLast();
			}
			slider->addEntry("Automatic");
			if(config.audio.hrtf == audio::HRTFDefault) {
				slider->selectLast();
			}
			slider->addEntry("Enabled");
			if(config.audio.hrtf == audio::HRTFEnable || hrtf == audio::HRTFRequired) {
				slider->selectLast();
			}
			if(hrtf == audio::HRTFRequired || hrtf == audio::HRTFForbidden) {
				slider->setEnabled(false);
			}
			addCenter(std::move(slider));
		}
		
		addBackButton(Page_Options);
		
	}
	
};

class InputOptionsMenuPage final : public MenuPage {
	
public:
	
	InputOptionsMenuPage()
		: MenuPage(Page_OptionsInput)
	{ }
	
	void init() override {
		
		reserveBottom();
		
		{
			std::string label(getLocalised("system_menus_options_input_customize_controls"));
			label += "…";
			auto txt = std::make_unique<TextWidget>(hFontMenu, label);
			txt->setTargetPage(Page_OptionsInputCustomizeKeys1);
			addCenter(std::move(txt), false);
		}
		
		addCenter(std::make_unique<Spacer>(hFontMenu->getLineHeight() / 2));
		
		{
			std::string_view label = getLocalised("system_menus_options_input_invert_mouse");
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			cb->setChecked(config.input.invertMouse);
			cb->stateChanged = [](bool checked) {
				config.input.invertMouse = checked;
				GInput->setInvertMouseY(config.input.invertMouse);
			};
			addCenter(std::move(cb));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_auto_ready_weapon");
			auto cb = std::make_unique<CycleTextWidget>(sliderSize(), hFontMenu, label);
			cb->valueChanged = [](int pos, std::string_view /* string */) noexcept {
				config.input.autoReadyWeapon = AutoReadyWeapon(pos);
			};
			cb->addEntry(getLocalised("system_menus_options_auto_ready_weapon_off"));
			cb->addEntry(getLocalised("system_menus_options_auto_ready_weapon_enemies"));
			cb->addEntry(getLocalised("system_menus_options_auto_ready_weapon_always"));
			cb->setValue(int(config.input.autoReadyWeapon));
			addCenter(std::move(cb));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_input_mouse_look_toggle");
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			cb->setChecked(config.input.mouseLookToggle);
			cb->stateChanged = [](bool checked) noexcept {
				config.input.mouseLookToggle = checked;
			};
			addCenter(std::move(cb));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_input_mouse_sensitivity");
			auto sld = std::make_unique<SliderWidget>(sliderSize(), hFontMenu, label);
			sld->valueChanged = [](int value) {
				config.input.mouseSensitivity = glm::clamp(value, 0, 10);
				GInput->setMouseSensitivity(config.input.mouseSensitivity);
			};
			sld->setValue(config.input.mouseSensitivity);
			addCenter(std::move(sld));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_input_mouse_acceleration");
			auto sld = std::make_unique<SliderWidget>(sliderSize(), hFontMenu, label);
			sld->valueChanged = [](int value) {
				config.input.mouseAcceleration = glm::clamp(value, 0, 10);
				GInput->setMouseAcceleration(config.input.mouseAcceleration);
			};
			sld->setValue(config.input.mouseAcceleration);
			addCenter(std::move(sld));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_raw_mouse_input");
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			cb->setChecked(config.input.rawMouseInput);
			cb->stateChanged = [](bool checked) {
				config.input.rawMouseInput = checked;
				GInput->setRawMouseInput(config.input.rawMouseInput);
			};
			addCenter(std::move(cb));
		}
		
		{
			std::string_view label = getLocalised("system_menus_autodescription");
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			cb->setChecked(config.input.autoDescription);
			cb->stateChanged = [](bool checked) noexcept {
				config.input.autoDescription = checked;
			};
			addCenter(std::move(cb));
		}
		
		{
			std::string_view label = getLocalised("system_menus_options_misc_quicksave_slots");
			auto sld = std::make_unique<SliderWidget>(sliderSize(), hFontMenu, label);
			sld->setMinimum(1);
			sld->valueChanged = [](int value) noexcept {
				config.misc.quicksaveSlots = value;
			};
			sld->setValue(config.misc.quicksaveSlots);
			addCenter(std::move(sld));
		}
		
		{
			std::string_view label = getLocalised("system_menus_border_turning");
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			cb->setChecked(config.input.borderTurning);
			cb->stateChanged = [](bool checked) noexcept {
				config.input.borderTurning = checked;
			};
			addCenter(std::move(cb));
		}
		
		{
			std::string_view label = getLocalised("system_menus_alt_rune_recognition");
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			cb->setChecked(config.input.useAltRuneRecognition);
			cb->stateChanged = [](bool checked) noexcept {
				config.input.useAltRuneRecognition = checked;
			};
			addCenter(std::move(cb));
		}
		
		{
			std::string_view label = getLocalised("system_menus_alt_bow_aim");
			auto cb = std::make_unique<CheckboxWidget>(checkboxSize(), hFontMenu, label);
			cb->setChecked(config.input.improvedBowAim);
			cb->stateChanged = [](bool checked) noexcept {
				config.input.improvedBowAim = checked;
			};
			addCenter(std::move(cb));
		}
		
		{
			std::string_view label = getLocalised("system_menus_quick_level_transition");
			auto cb = std::make_unique<CycleTextWidget>(sliderSize(), hFontMenu, label);
			cb->valueChanged = [](int pos, std::string_view /* string */) noexcept {
				config.input.quickLevelTransition = QuickLevelTransition(pos);
			};
			cb->addEntry(getLocalised("system_menus_quick_level_transition_off"));
			cb->addEntry(getLocalised("system_menus_quick_level_transition_jump"));
			cb->addEntry(getLocalised("system_menus_quick_level_transition_immediate"));
			cb->setValue(int(config.input.quickLevelTransition));
			addCenter(std::move(cb));
		}
		
		addBackButton(Page_Options);
		
		{
			auto cb = std::make_unique<ButtonWidget>(buttonSize(16, 16), "graph/interface/menus/next");
			cb->setTargetPage(Page_OptionsInputCustomizeKeys1);
			addCorner(std::move(cb), BottomRight);
		}
		
	}
	
};

class ControlOptionsPage : public MenuPage {
	
public:
	
	explicit ControlOptionsPage(MENUSTATE state)
		: MenuPage(state)
	{
		m_rowSpacing = 3;
	}
	
	void focus() override {
		MenuPage::focus();
		reinitActionKeys();
	}
	
protected:
	
	void addControlRow(ControlAction controlAction, std::string_view text) {
		
		auto panel = std::make_unique<PanelWidget>();
		
		{
			auto txt = std::make_unique<TextWidget>(hFontControls, getLocalised(text));
			txt->setEnabled(false);
			panel->add(std::move(txt));
		}
		
		std::function<void(KeybindWidget * keybind)> keyChanged = [this](KeybindWidget * keybind) {
			
			if(keybind->action() == CONTROLS_CUST_ACTION && !(keybind->key() & int(Mouse::ButtonBase))) {
				// Only allow mouse buttons for for the action binding
				keybind->setKey(config.actions[keybind->action()].key[keybind->index()]);
				return;
			}
			
			if(config.setActionKey(keybind->action(), keybind->index(), keybind->key())) {
				// Changing one key can unbind others so we have to update them all
				reinitActionKeys();
			}
			
		};
		
		for(size_t i = 0; i < 2; i++) {
			auto keybind = std::make_unique<KeybindWidget>(controlAction, i, hFontControls);
			keybind->keyChanged = keyChanged;
			keybind->setPosition(RATIO_2(Vec2f(150.f + 95.f * float(i), 0.f)));
			panel->add(std::move(keybind));
		}
		
		addCenter(std::move(panel), false);
		
	}
	
	void reinitActionKeys() {
		
		for(Widget & widget : children()) {
			if(widget.type() == WidgetType_Panel) {
				auto & panel = static_cast<PanelWidget &>(widget);
				for(Widget & child : panel.children()) {
					if(child.type() == WidgetType_Keybind) {
						auto & keybind = static_cast<KeybindWidget &>(child);
						keybind.setKey(config.actions[keybind.action()].key[keybind.index()]);
					}
				}
			}
		}
		
	}
	
	void resetActionKeys() {
		config.setDefaultActionKeys();
		reinitActionKeys();
	}
	
};


class ControlOptionsMenuPage1 final : public ControlOptionsPage {
	
public:
	
	ControlOptionsMenuPage1()
		: ControlOptionsPage(Page_OptionsInputCustomizeKeys1)
	{ }
	
	void init() override {
		
		reserveBottom();
		
		addControlRow(CONTROLS_CUST_USE,          "system_menus_options_input_customize_controls_mouselook");
		
		addControlRow(CONTROLS_CUST_ACTION,       "system_menus_options_input_customize_controls_action_combine");
		addControlRow(CONTROLS_CUST_JUMP,         "system_menus_options_input_customize_controls_jump");
		addControlRow(CONTROLS_CUST_MAGICMODE,    "system_menus_options_input_customize_controls_magic_mode");
		addControlRow(CONTROLS_CUST_STEALTHMODE,  "system_menus_options_input_customize_controls_stealth_mode");
		addControlRow(CONTROLS_CUST_WALKFORWARD,  "system_menus_options_input_customize_controls_walk_forward");
		addControlRow(CONTROLS_CUST_WALKBACKWARD, "system_menus_options_input_customize_controls_walk_backward");
		addControlRow(CONTROLS_CUST_STRAFELEFT,   "system_menus_options_input_customize_controls_strafe_left");
		addControlRow(CONTROLS_CUST_STRAFERIGHT,  "system_menus_options_input_customize_controls_strafe_right");
		addControlRow(CONTROLS_CUST_LEANLEFT,     "system_menus_options_input_customize_controls_lean_left");
		addControlRow(CONTROLS_CUST_LEANRIGHT,    "system_menus_options_input_customize_controls_lean_right");
		addControlRow(CONTROLS_CUST_CROUCH,       "system_menus_options_input_customize_controls_crouch");
		addControlRow(CONTROLS_CUST_CROUCHTOGGLE, "system_menus_options_input_customize_controls_crouch_toggle");
		
		addControlRow(CONTROLS_CUST_STRAFE,       "system_menus_options_input_customize_controls_strafe");
		addControlRow(CONTROLS_CUST_CENTERVIEW,   "system_menus_options_input_customize_controls_center_view");
		addControlRow(CONTROLS_CUST_FREELOOK,     "system_menus_options_input_customize_controls_freelook");
		
		addControlRow(CONTROLS_CUST_TURNLEFT,     "system_menus_options_input_customize_controls_turn_left");
		addControlRow(CONTROLS_CUST_TURNRIGHT,    "system_menus_options_input_customize_controls_turn_right");
		addControlRow(CONTROLS_CUST_LOOKUP,       "system_menus_options_input_customize_controls_look_up");
		addControlRow(CONTROLS_CUST_LOOKDOWN,     "system_menus_options_input_customize_controls_look_down");
		
		addControlRow(CONTROLS_CUST_MINIMAP,      "system_menus_options_input_customize_controls_minimap");
		
		if(config.input.allowConsole) {
			addControlRow(CONTROLS_CUST_CONSOLE, "system_menus_options_input_customize_controls_console");
		}
		
		addBackButton(Page_OptionsInput);
		
		{
			std::string_view label = getLocalised("system_menus_options_input_customize_default");
			auto txt = std::make_unique<TextWidget>(hFontMenu, label);
			txt->clicked = [this](Widget * /* widget */) {
				resetActionKeys();
			};
			addCorner(std::move(txt), BottomCenter);
		}
		
		{
			auto cb = std::make_unique<ButtonWidget>(buttonSize(16, 16), "graph/interface/menus/next");
			cb->setTargetPage(Page_OptionsInputCustomizeKeys2);
			addCorner(std::move(cb), BottomRight);
		}
		
		reinitActionKeys();
		
	}
	
};

class ControlOptionsMenuPage2 final : public ControlOptionsPage {
	
public:
	
	ControlOptionsMenuPage2()
		: ControlOptionsPage(Page_OptionsInputCustomizeKeys2)
	{ }
	
	void init() override {
		
		reserveBottom();
		
		addControlRow(CONTROLS_CUST_INVENTORY,         "system_menus_options_input_customize_controls_inventory");
		addControlRow(CONTROLS_CUST_BOOK,              "system_menus_options_input_customize_controls_book");
		addControlRow(CONTROLS_CUST_BOOKCHARSHEET,     "system_menus_options_input_customize_controls_bookcharsheet");
		addControlRow(CONTROLS_CUST_BOOKMAP,           "system_menus_options_input_customize_controls_bookmap");
		addControlRow(CONTROLS_CUST_BOOKSPELL,         "system_menus_options_input_customize_controls_bookspell");
		addControlRow(CONTROLS_CUST_BOOKQUEST,         "system_menus_options_input_customize_controls_bookquest");
		addControlRow(CONTROLS_CUST_DRINKPOTIONLIFE,   "system_menus_options_input_customize_controls_drink_potion_life");
		addControlRow(CONTROLS_CUST_DRINKPOTIONMANA,   "system_menus_options_input_customize_controls_drink_potion_mana");
		addControlRow(CONTROLS_CUST_DRINKPOTIONCURE,   "system_menus_options_input_customize_controls_drink_potion_cure");
		addControlRow(CONTROLS_CUST_TORCH,             "system_menus_options_input_customize_controls_torch");
		
		addControlRow(CONTROLS_CUST_CANCELCURSPELL,    "system_menus_options_input_customize_controls_cancelcurrentspell");
		addControlRow(CONTROLS_CUST_PRECAST1,          "system_menus_options_input_customize_controls_precast1");
		addControlRow(CONTROLS_CUST_PRECAST2,          "system_menus_options_input_customize_controls_precast2");
		addControlRow(CONTROLS_CUST_PRECAST3,          "system_menus_options_input_customize_controls_precast3");
		
		addControlRow(CONTROLS_CUST_WEAPON,            "system_menus_options_input_customize_controls_weapon");
		addControlRow(CONTROLS_CUST_UNEQUIPWEAPON,     "system_menus_options_input_customize_controls_unequipweapon");
		
		addControlRow(CONTROLS_CUST_PREVIOUS,          "system_menus_options_input_customize_controls_previous");
		addControlRow(CONTROLS_CUST_NEXT,              "system_menus_options_input_customize_controls_next");
		
		addControlRow(CONTROLS_CUST_QUICKLOAD,         "system_menus_options_input_customize_controls_quickload");
		addControlRow(CONTROLS_CUST_QUICKSAVE,         "system_menus_options_input_customize_controls_quicksave");
		
		addControlRow(CONTROLS_CUST_TOGGLE_FULLSCREEN, "system_menus_options_input_customize_controls_toggle_fullscreen");
		
		addControlRow(CONTROLS_CUST_DEBUG,             "system_menus_options_input_customize_controls_debug");
		
		addBackButton(Page_OptionsInputCustomizeKeys1);
		
		{
			std::string_view label = getLocalised("system_menus_options_input_customize_default");
			auto txt = std::make_unique<TextWidget>(hFontMenu, label);
			txt->clicked = [this](Widget * /* widget */) {
				resetActionKeys();
			};
			addCorner(std::move(txt), BottomCenter);
		}
		
		reinitActionKeys();
		
	}
	
};

class QuitConfirmMenuPage final : public MenuPage {
	
public:
	
	QuitConfirmMenuPage()
		: MenuPage(Page_QuitConfirm)
	{ }
	
	void init() override {
		
		reserveBottom();
		
		{
			auto txt = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_menus_main_quit"));
			txt->setEnabled(false);
			addCenter(std::move(txt));
		}
		
		{
			auto txt = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_menus_main_editquest_confirm"));
			txt->setEnabled(false);
			addCenter(std::move(txt));
		}
		
		{
			auto yes = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_yes"));
			yes->clicked = [](Widget * /* widget */) {
				MenuFader_start(Fade_In, Mode_InGame);
			};
			addCorner(std::move(yes), BottomRight);
		}
		
		{
			auto no = std::make_unique<TextWidget>(hFontMenu, getLocalised("system_no"));
			no->setTargetPage(Page_None);
			no->setShortcut(Keyboard::Key_Escape);
			addCorner(std::move(no), BottomLeft);
		}
		
	}
	
};

void MainMenu::initWindowPages() {
	
	m_window.reset();
	
	m_window = std::make_unique<MenuWindow>();
	
	m_window->add(std::make_unique<NewQuestMenuPage>());
	m_window->add(std::make_unique<NewQuestModePage>());
	
	m_window->add(std::make_unique<ChooseLoadOrSaveMenuPage>());
	m_window->add(std::make_unique<LoadMenuPage>());
	m_window->add(std::make_unique<SaveMenuPage>());
	m_window->add(std::make_unique<SaveConfirmMenuPage>());
	
	if(g_dualScreenLayout) {
		for(MENUSTATE page : {Page_Options, Page_Localization, Page_OptionsVideo, Page_OptionsRender, Page_OptionsInput}) {
			m_window->add(std::make_unique<ConsoleSettingsPage>(page));
		}
		for(int i = 0; i < 5; ++i) m_window->add(std::make_unique<ConsoleBindingsPage>(i));
	} else {
		m_window->add(std::make_unique<OptionsMenuPage>());
		m_window->add(std::make_unique<VideoOptionsMenuPage>());
		m_window->add(std::make_unique<RenderOptionsMenuPage>());
		m_window->add(std::make_unique<InterfaceOptionsMenuPage>());
		m_window->add(std::make_unique<AudioOptionsMenuPage>());
		m_window->add(std::make_unique<InputOptionsMenuPage>());
		m_window->add(std::make_unique<ControlOptionsMenuPage1>());
		m_window->add(std::make_unique<ControlOptionsMenuPage2>());
		m_window->add(std::make_unique<LocalizationMenuPage>());
	}
	
	m_window->add(std::make_unique<QuitConfirmMenuPage>());
	
	#if ARX_HAVE_3DS
	// A page holds ten lines of hFontMenu (11 x 31 = 341 > the 323 units between the title and the buttons, see
	// ControlsMenuPage::init); long entries wrap to two lines
	// Page 1: the stick, the pad and the buttons of the actions in the world, page 2: ZR (four lines in Russian since it
	// repeats the last spell) and the other buttons, page 3: START, the frame and the book, page 4: L alone and its
	// combinations, page 5: the touch screen
	m_window->add(std::make_unique<ControlsMenuPage>(Page_Controls3DS, std::vector<ControlsMenuPage::Entry>{
		{ "system_controls_3ds_circlepad", "Circle Pad \xe2\x80\x94 move" },
		{ "system_controls_3ds_dpad", "D-Pad \xe2\x80\x94 bag frame, book, menus" },
		{ "system_controls_3ds_cstick", "C-Stick \xe2\x80\x94 turn, look" },
		{ "system_controls_3ds_a", "A \xe2\x80\x94 pick up, action" },
		{ "system_controls_3ds_r", "R \xe2\x80\x94 attack; unarmed as A" },
		{ "system_controls_3ds_b", "B \xe2\x80\x94 grab, put down" },
	}, Page_OptionsInput, Page_Controls3DS2, "1/6"));
	m_window->add(std::make_unique<ControlsMenuPage>(Page_Controls3DS2, std::vector<ControlsMenuPage::Entry>{
		{ "system_controls_3ds_zr", "ZR \xe2\x80\x94 cast the prepared spell; if none, repeat the last one" },
		{ "system_controls_3ds_x", "X \xe2\x80\x94 jump" },
		{ "system_controls_3ds_zl", "ZL \xe2\x80\x94 crouch on/off" },
		{ "system_controls_3ds_y", "Y \xe2\x80\x94 use (bag / crosshair)" },
	}, Page_Controls3DS, Page_Controls3DS3, "2/6"));
	m_window->add(std::make_unique<ControlsMenuPage>(Page_Controls3DS3, std::vector<ControlsMenuPage::Entry>{
		{ "system_controls_3ds_start", "START \xe2\x80\x94 menu, skip" },
		{ "system_controls_3ds_cursor", "Frame \xe2\x80\x94 A take/put, B back" },
		{ "system_controls_3ds_book", "Book \xe2\x80\x94 pages, tabs, scroll" },
	}, Page_Controls3DS2, Page_Controls3DS4, "3/6"));
	m_window->add(std::make_unique<ControlsMenuPage>(Page_Controls3DS4, std::vector<ControlsMenuPage::Entry>{
		{ "system_controls_3ds_l", "L \xe2\x80\x94 weapon; with a button: combos" },
		{ "system_controls_3ds_l_y", "L+Y \xe2\x80\x94 select item" },
		{ "system_controls_3ds_l_a", "L+A \xe2\x80\x94 on the target; chest: move" },
		{ "system_controls_3ds_l_r_a", "L+R+A \xe2\x80\x94 take all" },
		{ "system_controls_3ds_l_rune", "L+rune \xe2\x80\x94 prepare the spell" },
	}, Page_Controls3DS3, Page_Controls3DS5, "4/6"));
	m_window->add(std::make_unique<ControlsMenuPage>(Page_Controls3DS5, std::vector<ControlsMenuPage::Entry>{
		{ "system_controls_3ds_menu", "Menus \xe2\x80\x94 A OK, B back" },
		{ "system_controls_3ds_touch", "Touch \xe2\x80\x94 cursor, book, bag" },
		{ "system_controls_3ds_touch_runes", "Runes \xe2\x80\x94 stylus above the bag" },
		{ "system_controls_3ds_touch_potion", "Potion \xe2\x80\x94 tap health (cure if poisoned) or mana" },
		{ "system_controls_3ds_touch_purse", "Purse: tap \xe2\x80\x94 amount, hold \xe2\x80\x94 give a coin" },
	}, Page_Controls3DS4, Page_Controls3DS6, "5/6"));
	
	m_window->add(std::make_unique<ControlsMenuPage>(Page_Controls3DS6, std::vector<ControlsMenuPage::Entry>{
		{ "system_controls_3ds_weapon_hold", "L — hold 0.6 s: previous weapon; tap: draw/stow" },
		{ "system_controls_3ds_cast_hold", "ZR — hold 0.8 s: restore the remembered buffs" },
		{ "system_controls_3ds_remember_buffs", "L+ZR — remember active buffs" },
		{ "system_controls_3ds_diagnostics", "SELECT — hold 1.5 s: debug panel; 4 s: save profile" },
		{ "system_controls_3ds_fixed", "Circle Pad, C-Stick, D-Pad, touch and A/B in menus keep their navigation roles." },
	}, Page_Controls3DS5, NOP, "6/6", ControlsMenuPage::Entry{"system_menus_options_controls", "Controls"}, ControlsMenuPage::SmallText, std::string_view()));
	
	// About the 3DS port, in the small font (twelve lines a page): page 1 who made it and the licence, pages 2-3 the
	// author's note (one paragraph a page), pages 4-7 what it changes in the game (only what is done, see
	// PLAN-ui-3ds.md and decisions/), page 8 the support link with its QR code drawn 1:1
	// (data/3ds/graph/interface/misc/qr_boosty.png, 111x111 pixels). Opened from the main menu.
	const ControlsMenuPage::Entry aboutTitle = { "system_about_3ds_title", "About the port" };
	const ControlsMenuPage::Entry noteTitle = { "system_about_3ds_note_title", "Author's note" };
	const ControlsMenuPage::Entry changesTitle = { "system_about_3ds_changes", "What changed" };
	const ControlsMenuPage::Entry supportTitle = { "system_about_3ds_support_title", "Support" };
	m_window->add(std::make_unique<ControlsMenuPage>(Page_About3DS, std::vector<ControlsMenuPage::Entry>{
		{ "system_about_3ds_name", "Arx Libertatis \xe2\x80\x94 Nintendo 3DS port" },
		{ "system_about_3ds_author", "Port by Stepan Orlov, 2026" },
		{ "system_about_3ds_license", "Unofficial port, GPLv3, arx-libertatis.org" },
		{ "system_about_3ds_data", "Arx Fatalis \xc2\xa9 Arkane Studios; game data not included" },
		{ "system_about_3ds_console", "New 3DS / New 2DS only" },
	}, Page_None, Page_About3DS2, "1/8", aboutTitle, ControlsMenuPage::SmallText, std::string_view()));
	m_window->add(std::make_unique<ControlsMenuPage>(Page_About3DS2, std::vector<ControlsMenuPage::Entry>{
		{ "system_about_3ds_note_1", "I always thought the Nintendo 3DS was a perfect fit for this game: you can draw the "
		                             "magic runes natively, with the stylus on the touch screen. Now I have finally done "
		                             "it." },
	}, Page_About3DS, Page_About3DS3, "2/8", noteTitle, ControlsMenuPage::SmallParagraphs, std::string_view()));
	m_window->add(std::make_unique<ControlsMenuPage>(Page_About3DS3, std::vector<ControlsMenuPage::Entry>{
		{ "system_about_3ds_note_2", "I made this port for myself first and played the game through on it several "
		                             "times. Along the way I fixed the known bugs and dupes, and added difficulty "
		                             "settings and new mechanics." },
	}, Page_About3DS2, Page_About3DS4, "3/8", noteTitle, ControlsMenuPage::SmallParagraphs, std::string_view()));
	m_window->add(std::make_unique<ControlsMenuPage>(Page_About3DS4, std::vector<ControlsMenuPage::Entry>{
		{ "system_about_3ds_top", "Top screen \xe2\x80\x94 3D world, cinematics" },
		{ "system_about_3ds_bottom", "Bottom screen \xe2\x80\x94 bag, book, magic, menus" },
		{ "system_about_3ds_touch", "Touch \xe2\x80\x94 tap to click, draw runes with the stylus" },
		{ "system_about_3ds_buttons", "Buttons \xe2\x80\x94 editable in Controls" },
	}, Page_About3DS3, Page_About3DS5, "4/8", changesTitle, ControlsMenuPage::SmallText, std::string_view()));
	m_window->add(std::make_unique<ControlsMenuPage>(Page_About3DS5, std::vector<ControlsMenuPage::Entry>{
		{ "system_about_3ds_stereo", "3D \xe2\x80\x94 by the slider; 2D while FPS is low" },
		{ "system_about_3ds_textures", "Textures \xe2\x80\x94 16-bit, no mipmaps" },
		{ "system_about_3ds_fog", "Fog \xe2\x80\x94 on the GPU (W-buffer)" },
		{ "system_about_3ds_sound", "Sound \xe2\x80\x94 OpenAL software mixer, output via the DSP, 22 kHz; reverb off by "
		                            "default" },
	}, Page_About3DS4, Page_About3DS6, "5/8", changesTitle, ControlsMenuPage::SmallText, std::string_view()));
	m_window->add(std::make_unique<ControlsMenuPage>(Page_About3DS6, std::vector<ControlsMenuPage::Entry>{
		{ "system_about_3ds_loading", "Loading \xe2\x80\x94 scripts in RAM, batched reads" },
		{ "system_about_3ds_saves", "Saves \xe2\x80\x94 default name, no typing" },
		{ "system_about_3ds_settings", "Settings \xe2\x80\x94 language, difficulty, subtitles, C-Stick" },
		{ "system_about_3ds_volume", "Volume \xe2\x80\x94 console slider" },
	}, Page_About3DS5, Page_About3DS7, "6/8", changesTitle, ControlsMenuPage::SmallText, std::string_view()));
	m_window->add(std::make_unique<ControlsMenuPage>(Page_About3DS7, std::vector<ControlsMenuPage::Entry>{
		{ "system_about_3ds_log", "Hardware log \xe2\x80\x94 sdmc:/arx-debug.txt; engine log: arx.log" },
		{ "system_about_3ds_limits", "Limits \xe2\x80\x94 no face culling, low FPS in big scenes" },
	}, Page_About3DS6, Page_About3DS8, "7/8", changesTitle, ControlsMenuPage::SmallText, std::string_view()));
	m_window->add(std::make_unique<ControlsMenuPage>(Page_About3DS8, std::vector<ControlsMenuPage::Entry>{
		{ "system_about_3ds_support", "Support the port: boosty.to/stepan_ports" },
	}, Page_About3DS7, NOP, "8/8", supportTitle, ControlsMenuPage::SmallText, "graph/interface/misc/qr_boosty"));
	#endif
	
}



MainMenu::MainMenu()
	: bReInitAll(false)
	, m_window(nullptr)
	, m_requestedPage(Page_None)
	, m_background(nullptr)
	, m_resumeGame(nullptr)
	, m_loadSave(nullptr)
	, m_selected(nullptr)
	, m_gameState(0)
{ }

MainMenu::~MainMenu() {
	// Dual screen (3DS): the background stays loaded for the next menu (START in the game, back to the main menu):
	// loaded again with the title art it took ~0.9 s of decoding (Azahar) at each START. A level load frees both
	// (ARX_Menu_ReleaseArt), the first menu in the level loads them again; a texture that then finds no linear memory
	// goes to VRAM (decisions/0026-linear-memory-reserve.md), without room there either it would be drawn white.
	if(!g_dualScreenLayout) {
		delete m_background;
	}
}

void MainMenu::init() {
	
	m_gameState = menuGameState();
	
	// Dual screen: drawn on the 320x240 bottom screen, stored at 400x300 on the 3DS (TextureContainer::HalfSize)
	TextureContainer::TCFlags backgroundFlags = TextureContainer::NoColorKey;
	if(g_dualScreenLayout) {
		backgroundFlags |= TextureContainer::HalfSize;
	}
	m_background = TextureContainer::LoadUI("graph/interface/menus/menu_main_background", backgroundFlags);
	
	// Dual screen: the readable (larger) menu font makes "Resume game" in Russian wider than the 270 px left of
	// the original column, so the column starts further left on the 640 px canvas of the bottom screen
	Vec2f pos = RATIO_2(Vec2f(g_dualScreenLayout ? 310.f : 370.f, 100.f));
	float yOffset = RATIO_Y(50);
	
	{
		auto txt = std::make_unique<TextWidget>(hFontMainMenu, getLocalised("system_menus_main_resumegame"));
		txt->clicked = [](Widget * /* widget */) {
			if(g_canResumeGame) {
				ARXMenu_ResumeGame();
			} else {
				ARX_QuickLoad();
			}
		};
		txt->setPosition(pos);
		m_resumeGame = txt.get();
		m_widgets.add(std::move(txt));
	}
	pos.y += yOffset;
	{
		auto txt = std::make_unique<TextWidget>(hFontMainMenu, getLocalised("system_menus_main_newquest"));
		txt->clicked = [this](Widget * /* widget */) {
			// Dual screen: after the confirmation comes the choice of the rules
			if(g_canResumeGame || g_dualScreenLayout) {
				requestPage(g_canResumeGame ? Page_NewQuestConfirm : Page_NewQuestMode);
				if(m_window) {
					m_window->setScroll(0.f);
				}
			} else {
				ARXMenu_NewQuest();
			}
		};
		txt->setPosition(pos);
		m_widgets.add(std::move(txt));
	}
	pos.y += yOffset;
	{
		auto txt = std::make_unique<TextWidget>(hFontMainMenu, getLocalised("system_menus_main_editquest"));
		txt->setTargetPage(Page_LoadOrSave);
		txt->setPosition(pos);
		m_loadSave = txt.get();
		m_widgets.add(std::move(txt));
	}
	pos.y += yOffset;
	{
		auto txt = std::make_unique<TextWidget>(hFontMainMenu, getLocalised("system_menus_main_options"));
		txt->setTargetPage(Page_Options);
		txt->setPosition(pos);
		m_widgets.add(std::move(txt));
	}
	pos.y += yOffset;
	{
		auto txt = std::make_unique<TextWidget>(hFontMainMenu, getLocalised("system_menus_main_credits"));
		txt->clicked = [](Widget * /* widget */) {
			MenuFader_start(Fade_In, Mode_Credits);
		};
		txt->setPosition(pos);
		m_widgets.add(std::move(txt));
	}
	pos.y += yOffset;
	#if ARX_HAVE_3DS
	{
		// Who made the port, what it changes in the game and how to support it (read-only pages). Seven items from
		// y = 100 in steps of 50 end at 448 of the 480 canvas; "About the 3DS port" would be 384 units wide from
		// x = 310, so the English label is "About the port" (290)
		auto txt = std::make_unique<TextWidget>(hFontMainMenu, getLocalised("system_menus_options_about_3ds",
		                                                                    "About the port"));
		txt->setTargetPage(Page_About3DS);
		txt->setPosition(pos);
		m_widgets.add(std::move(txt));
	}
	pos.y += yOffset;
	#endif
	{
		auto txt = std::make_unique<TextWidget>(hFontMainMenu, getLocalised("system_menus_main_quit"));
		txt->setTargetPage(Page_QuitConfirm);
		txt->setPosition(pos);
		m_widgets.add(std::move(txt));
	}
	pos.y += yOffset;
	
	{
		#if ARX_HAVE_3DS
		std::string version = "Arx 3DS v" ARX_3DS_VERSION " | Stepan Ports | GPL-3.0+";
		#else
		std::string version = arx_name + " " + arx_version;
		if(!arx_release_codename.empty()) {
			version += " \"";
			version += arx_release_codename;
			version += "\"";
		}
		#endif
		float verPosX = g_size.right - 20 * g_sizeRatio.x - hFontControls->getTextSize(version).width();
		auto txt = std::make_unique<TextWidget>(hFontControls, version);
		txt->setEnabled(false);
		txt->forceDisplay(TextWidget::Disabled);
		txt->setPosition(RATIO_2(Vec2f(verPosX / g_sizeRatio.x, 80)));
		m_widgets.add(std::move(txt));
	}
	
	#if !ARX_HAVE_3DS // on the 3DS the Options item opens the language page itself
	{
		std::unique_ptr<TextWidget> txt;
		if(g_iconFont) {
			txt = std::make_unique<TextWidget>(g_iconFont, getLocalised("system_localization"));
		} else {
			txt = std::make_unique<TextWidget>(hFontMenu, "Language");
		}
		txt->setTargetPage(Page_Localization);
		txt->setPosition(Vec2f(g_size.bottomRight() - txt->font()->getTextSize(txt->text()).size()) - Vec2f(minSizeRatio() * 25.f, 0.f));
		m_widgets.add(std::move(txt));
	}
	#endif
	
}

void MainMenu::update() {
	
	// Dual screen: the pages depend on the game that runs (difficulty, help, about, language of the mode),
	// they are built anew when another one starts or it ends
	if(g_dualScreenLayout && m_gameState != menuGameState()) {
		bReInitAll = true;
		return;
	}
	
	if(m_resumeGame) {
		m_resumeGame->setEnabled(g_canResumeGame || !savegames.empty());
	}
	if(m_loadSave && g_dualScreenLayout) {
		// 3DS: nothing to load and nothing to save until a game runs or a save exists
		m_loadSave->setEnabled(g_canResumeGame || !savegames.empty());
	}
	
	// Menu navigation (dual layout): an open window page takes it, else the main items. Decided before a requested
	// page opens below, so that the input that opens a page is not taken by that page too. Back (B) without a page
	// resumes the game like Escape, see ARX_Menu_Manage.
	const MenuNavigation & navigation = GInput->menuNavigation();
	const bool pageOpen = m_window && m_window->currentPageId() != Page_None;
	bool navigated = false;
	if(g_dualScreenLayout) {
		m_navigation.update(m_widgets);
		if(!pageOpen) {
			navigated = m_navigation.move(navigation);
			Widget * focus = m_navigation.widget();
			if(navigation.accept && focus) {
				focus->navigationAccept();
				if(focus->targetPage() != NOP && m_window) {
					m_window->setScroll(0.f);
				}
				navigated = true;
			}
		}
	}
	
	// Dual layout: the pointer hovers and clicks only while it is used (see menuPointerActive)
	m_selected = nullptr;
	if(menuPointerActive()) {
		m_selected = m_widgets.getWidgetAt(Vec2f(windowToUi(GInput->getMousePosition())));
	}
	if(g_dualScreenLayout && m_selected) {
		m_navigation.follow(m_selected);
	}
	
	if(!navigated && m_selected && GInput->getMouseButton(Mouse::Button_0)) {
		m_selected->click();
		if(m_selected->targetPage() != NOP && m_window) {
			m_window->setScroll(0.f);
		}
	}
	
	if(m_requestedPage != (m_window ? m_window->currentPageId() : Page_None)) {
		if(!m_window) {
			initWindowPages();
		}
		m_window->setCurrentPage(m_requestedPage);
	}
	
	m_widgets.update();
	
	if(m_selected) {
		pMenuCursor->SetMouseOver();
	}
	
	if(m_window) {
		m_window->update(pageOpen ? navigation : MenuNavigation());
	}
	
}

#if ARX_HAVE_3DS
// A display-relative reference: no texture, compression or filtering alters the near-black samples.
// Draw as an overlay, with the same 8-bit contrast curve as the scene, keeping the instructions readable.
static void drawDarknessCalibration() {
	GRenderer->setLogical2DSize(Vec2i(640, 480));
	GRenderer->SetViewport(sceneOverlayRect());
	GRenderer->SetScissor(Rect());
	UseRenderState state(render2D().noBlend());
	EERIEDrawBitmap(Rectf(0.f, 0.f, 640.f, 480.f), 0.f, nullptr, Color::black);
	drawTextCentered(hFontMenu, Vec2f(320.f, 65.f),
	                 getLocalised("system_menus_darkness_title", "Darkness calibration"));
	static constexpr const char * eye[] = {
		"00001110000", "00110001100", "01000100010", "10001110001",
		"01000100010", "00110001100", "00001110000"
	};
	static constexpr const unsigned int samples[] = { 8, 32, 224 };
	static constexpr const char * labels[] = {
		"system_menus_darkness_hidden", "system_menus_darkness_faint", "system_menus_darkness_visible"
	};
	static constexpr const char * fallback[] = { "Invisible", "Barely visible", "Clearly visible" };
	const unsigned int strength = (glm::clamp(config.video.darkness, 0, 10) * 255 + 5) / 10;
	for(size_t sample = 0; sample < 3; sample++) {
		const unsigned int c = samples[sample];
		const u8 corrected = u8((c * (255u - strength) + c * c * strength / 255u + 127u) / 255u);
		const float center = 110.f + float(sample) * 210.f;
		for(size_t y = 0; y < 7; y++) {
			for(size_t x = 0; x < 11; x++) {
				if(eye[y][x] == '1') {
					EERIEDrawBitmap(Rectf(Vec2f(center - 55.f + float(x) * 10.f, 175.f + float(y) * 10.f), 10.f, 10.f),
					                0.f, nullptr, Color(corrected, corrected, corrected));
				}
			}
		}
		drawTextCentered(hFontMenu, Vec2f(center, 290.f), getLocalised(labels[sample], fallback[sample]));
	}
	g_textClipOnScene = true;
	ARX_UNICODE_DrawTextInRect(hFontMenu, Vec2f(30.f, 360.f), 610.f,
	                         getLocalised("system_menus_darkness_hint",
	                                      "Adjust Darkness until the middle eye is barely visible. The left eye should disappear."),
	                         Color::white);
	g_textClipOnScene = false;
	GRenderer->SetViewport(uiToWindowRect(Rect(0, 0, 640, 480)));
	GRenderer->SetScissor(Rect());
}
#endif

void MainMenu::render() {
	
	if(m_background) {
		UseRenderState state(render2D().noBlend());
		EERIEDrawBitmap(Rectf(Vec2f(0, 0), g_size.width(), g_size.height()), 0.999f, m_background, Color::white);
	}
	
	// Without the pointer on an item the dual layout highlights the focus, while no window page has the navigation
	const Widget * highlight = m_selected;
	if(!highlight && g_dualScreenLayout && (!m_window || m_window->currentPageId() == Page_None)) {
		highlight = m_navigation.widget();
	}
	m_widgets.render(highlight);
	
	m_widgets.drawDebug();
	
	if(m_window) {
		m_window->render();
		#if ARX_HAVE_3DS
		if(m_window->currentPageId() == Page_OptionsVideo) {
			drawDarknessCalibration();
		}
		#endif
	}
	
}

MainMenu * g_mainMenu;
