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

#ifndef ARX_GUI_WIDGET_WIDGET_H
#define ARX_GUI_WIDGET_WIDGET_H

#include <functional>

#include "core/SaveGame.h"
#include "input/InputKey.h"
#include "math/Rectangle.h"


enum MENUSTATE {
	NOP,
	Page_None,
	Page_NewQuestConfirm,
	Page_LoadOrSave,
	Page_Load,
	Page_Save,
	Page_SaveConfirm,
	Page_Options,
	Page_OptionsVideo,
	Page_OptionsRender,
	Page_OptionsInterface,
	Page_OptionsAudio,
	Page_OptionsInput,
	Page_OptionsInputCustomizeKeys1,
	Page_OptionsInputCustomizeKeys2,
	Page_OptionsInputCustomizeKeys3,
	Page_OptionsInputCustomizeKeys4,
	Page_OptionsInputCustomizeKeys5,
	Page_QuitConfirm,
	Page_Localization,
	Page_Controls3DS,  //!< 3DS: read-only list of the console buttons, page 1
	Page_Controls3DS2, //!< 3DS: read-only list of the console buttons, page 2
	Page_Controls3DS3, //!< 3DS: read-only list of the console buttons, page 3
	Page_Controls3DS4, //!< 3DS: read-only list of the console buttons, page 4
	Page_Controls3DS6,
	Page_Controls3DS5, //!< 3DS: read-only list of the console buttons, page 5
	Page_About3DS,     //!< 3DS: about the port (author, licence), page 1
	Page_About3DS2,    //!< 3DS: the author's note, page 2
	Page_About3DS3,    //!< 3DS: the author's note, page 3
	Page_About3DS4,    //!< 3DS: what the port changed, page 4
	Page_About3DS5,    //!< 3DS: what the port changed, page 5
	Page_About3DS6,    //!< 3DS: what the port changed, page 6
	Page_About3DS7,    //!< 3DS: what the port changed, page 7
	Page_About3DS8,    //!< 3DS: supporting the port (link and QR code), page 8
	Page_NewQuestMode, //!< Dual screen: the rules of the new game, see decisions/0070-port-gameplay-mode.md
};

enum WidgetType {
	WidgetType_Spacer,
	WidgetType_Button,
	WidgetType_Checkbox,
	WidgetType_CycleText,
	WidgetType_Panel,
	WidgetType_Slider,
	WidgetType_Text,
	WidgetType_TextInput,
	WidgetType_Keybind,
	WidgetType_SaveSlot,
	WidgetType_Image, //!< 3DS: a picture on a read-only menu page (MainMenu.cpp)
};

class Widget {
	
public:
	
	Widget(const Widget &) = delete;
	Widget & operator=(const Widget &) = delete;
	
	Widget();
	virtual ~Widget() = default;
	
	virtual bool click();
	virtual bool doubleClick();
	virtual void hover() { }
	virtual void update() { }
	virtual void render(bool mouseOver = false) = 0;
	virtual bool wantFocus() const { return false; }
	virtual bool capturesConsoleButtons() const { return false; }
	virtual void unfocus() { }
	
	// Menu navigation with buttons (dual layout, see MenuFocus)
	
	//! Whether the widget takes the navigation focus: by default when it reacts to a click
	virtual bool isNavigable() const;
	//! The accept button on the focused widget; returns like click() whether it wants the keyboard focus
	virtual bool navigationAccept() { return click(); }
	//! Left or right (direction -1 or 1) on the focused widget: steps its value, false if it has none
	virtual bool navigationStep(int direction) {
		(void)direction;
		return false;
	}
	
	MENUSTATE targetPage() const { return m_targetPage; }
	void setTargetPage(MENUSTATE page) { m_targetPage = page; }
	
	InputKeyId shortcut() const { return m_shortcut; }
	void setShortcut(InputKeyId key);
	
	virtual void setEnabled(bool enable);
	bool isEnabled() const { return m_enabled; }
	
	virtual void move(const Vec2f & offset);
	void setPosition(Vec2f pos) { move(pos - m_rect.topLeft()); }
	
	virtual Widget * getWidgetAt(const Vec2f & mousePos);
	
	virtual WidgetType type() const = 0;
	
	std::function<void(Widget * /* widget */)> clicked;
	std::function<void(Widget * /* widget */)> doubleClicked;
	
	Rectf m_rect;
	
protected:
	
	bool m_enabled;
	
private:
	
	MENUSTATE m_targetPage;
	InputKeyId m_shortcut;
	
};

#endif // ARX_GUI_WIDGET_WIDGET_H
