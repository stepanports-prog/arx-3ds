/*
 * Copyright 2011-2022 Arx Libertatis Team (see the AUTHORS file)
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
/* Based on:
===========================================================================
ARX FATALIS GPL Source Code
Copyright (C) 1999-2010 Arkane Studios SA, a ZeniMax Media company.

This file is part of the Arx Fatalis GPL Source Code ('Arx Fatalis Source Code'). 

Arx Fatalis Source Code is free software: you can redistribute it and/or modify it under the terms of the GNU General Public 
License as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version.

Arx Fatalis Source Code is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied 
warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License along with Arx Fatalis Source Code.  If not, see 
<http://www.gnu.org/licenses/>.

In addition, the Arx Fatalis Source Code is also subject to certain additional terms. You should have received a copy of these 
additional terms immediately following the terms and conditions of the GNU General Public License which accompanied the Arx 
Fatalis Source Code. If not, please request a copy in writing from Arkane Studios at the address below.

If you have questions concerning this license or the applicable additional terms, you may contact in writing Arkane Studios, c/o 
ZeniMax Media Inc., Suite 120, Rockville, Maryland 20850 USA.
===========================================================================
*/
// Code: Cyril Meynier
//
// Copyright (c) 1999-2001 ARKANE Studios SA. All rights reserved

#ifndef ARX_INPUT_INPUT_H
#define ARX_INPUT_INPUT_H

#include <stddef.h>
#include <string_view>

#include "core/Config.h"
#include "core/TimeTypes.h"
#include "input/InputKey.h"
#include "input/Keyboard.h"
#include "input/Mouse.h"
#include "math/Vector.h"
#include "math/Types.h"

class Window;
class TextInputHandler;

extern long EERIEMouseButton;
extern long LastMouseClick;

inline bool eeMouseDown1() {
	return (EERIEMouseButton & 1) && !(LastMouseClick & 1);
}

inline bool eeMouseUp1() {
	return !(EERIEMouseButton & 1) && (LastMouseClick & 1);
}

inline bool eeMousePressed1() {
	return (EERIEMouseButton & 1) != 0;
}

inline bool eeMouseDoubleClick1() {
	return (EERIEMouseButton & 4) && !(LastMouseClick & 4);
}

inline bool eeMouseDown2() {
	return (EERIEMouseButton & 2) && !(LastMouseClick & 2);
}

inline bool eeMouseUp2() {
	return !(EERIEMouseButton & 2) && (LastMouseClick & 2);
}

inline bool eeMousePressed2() {
	return (EERIEMouseButton & 2) != 0;
}

/*!
 * Menu navigation with buttons (dual layout): the console D-Pad, A and B, or on a keyboard the arrow keys, Enter
 * and Escape. Directions fire when pressed, up and down also repeat while held. Accept and back fire on release,
 * and only for a press that began in a menu: B or A held in the game when the menu opens is no menu input.
 */
struct MenuNavigation {
	
	bool up = false;
	bool down = false;
	bool left = false;
	bool right = false;
	bool accept = false; //!< Activate the focused item (A, Enter)
	bool back = false;   //!< Leave the page or the menu like Escape (B, Escape)
	
	bool direction() const { return up || down || left || right; }
	bool any() const { return direction() || accept || back; }
	
};

class Input {
	
public:
	
	static constexpr const std::string_view KEY_NONE = "---";
	
	Input();
	
	bool init(Window * window);
	void reset();
	
	void update(float time);
	
	static std::string getKeyName(InputKeyId key);
	static InputKeyId getKeyId(std::string_view keyName);
	
	std::string getKeyDisplayName(InputKeyId key);
	
	// Action
	
	bool actionNowPressed(ControlAction actionId) const;
	bool actionPressed(ControlAction actionId) const;
	bool actionNowReleased(ControlAction actionId) const;
	
	// Mouse
	
	void setMouseMode(Mouse::Mode mode);
	
	const Vec2s & getMousePosition() const { return iMouseA; }
	const Vec2f & getRelativeMouseMovement() const { return m_mouseMovement; }
	bool isMouseInWindow() const { return mouseInWindow; }
	void setMousePosAbs(const Vec2s & mousePos);
	
	void setRawMouseInput(bool enabled);
	
	void setMouseSensitivity(int sensitivity);
	void setMouseAcceleration(int acceleration);
	void setInvertMouseY(bool invert);
	
	bool getMouseButton(int buttonId) const;
	int getMouseButtonClicked() const;
	bool getMouseButtonRepeat(int buttonId) const;
	bool getMouseButtonNowPressed(int buttonId) const;
	bool getMouseButtonNowUnPressed(int buttonId) const;
	bool getMouseButtonDoubleClick(int buttonId) const;
	
	int getMouseWheelDir() const { return iWheelDir; }
	
	// Keyboard
	
	int getKeyPressed() const { return iKeyId; }
	bool isAnyKeyPressed() const { return iKeyId >= 0; }
	bool isKeyPressed(int keyId) const;
	bool isKeyPressedNowPressed(int keyId) const;
	bool isKeyPressedNowUnPressed(int keyId) const;
	
	/*!
	 * Enter text input mode and send all text to the given handler
	 *
	 * While text input mode is enabled, all key presses will first be sent to the input handler's
	 * \ref TextInputHandler::keyPressed method. If that method returns \c true, the key press is not
	 * hidden from the rest of the input system.
	 *
	 * Use \ref stopTextInput() to end text input mode.
	 *
	 * This function can be called multiple times in which the box and handler from the last
	 * call will be used. A single \ref stopTextInput() call will end text input mode and will
	 * not restore previous boxes or handlers.
	 *
	 * \param box Rectangle of the text input field (used to position helper windows by input methods)
	 */
	void startTextInput(const Rect & box, TextInputHandler * handler);
	
	/*!
	 * End text input mode
	 */
	void stopTextInput();
	
	// Menu navigation
	
	/*!
	 * Menu navigation of this frame, see \ref MenuNavigation
	 *
	 * Always empty outside the dual layout: there the menus keep the upstream mouse behaviour.
	 */
	const MenuNavigation & menuNavigation() const { return m_menuNavigation; }
	
	/*!
	 * Whether the navigation comes from buttons that are no keyboard keys (the console)
	 *
	 * Then a widget waiting for keys (text input, key binding) never gets any.
	 */
	bool hasMenuButtons() const { return m_menuButtons; }
	
	//! The buttons of this frame did something else (the release that skips a cinematic): no menu input from them
	void discardMenuNavigation();

	//! The grab button of the console (B, see InputBackend::getGrabButton) went down in this update
	bool grabNowPressed() const { return m_grabPressed; }

	// Modifier button of the console (L, see InputBackend::getModifierButtons)

	//! The modifier is held
	bool modifierHeld() const { return m_modifierHeld; }
	/*!
	 * The modifier was released in this update after a short press alone: no other button or touch went down while
	 * it was held and the game did not use it (\ref useModifier). Its own role (the console L draws the weapon).
	 */
	bool modifierTapped() const { return m_modifierTapped; }
	bool modifierLongHeld() const;
	//! A went down while the modifier was held, in this update (L+A); that press is no left button or Enter
	bool modifierAcceptPressed() const { return m_modifierAcceptPressed; }
	//! R went down while the modifier was held, in this update (L+R); that press is no left button
	bool modifierActionPressed() const { return m_modifierActionPressed; }
	//! R pressed with the modifier is still held (L+R in progress)
	bool modifierActionHeld() const { return m_modifierAction; }
	//! Y went down while the modifier was held, in this update (L+Y); that press is no use button
	bool modifierUsePressed() const { return m_modifierUsePressed; }
	
	//! The console has a strike button (R, see InputBackend::getStrikeButton): only its presses strike
	bool hasStrikeButton() const { return m_strikeButton; }
	//! The strike button is held in this update
	bool strikeButtonHeld() const { return m_strikeHeld; }
	//! The use button of the console (Y, see InputBackend::getUseButton) went down in this update
	bool useButtonNowPressed() const { return m_usePressed; }
	//! The backend tells the source of the left button (see InputBackend::getLeftButtonSource)
	bool hasLeftButtonSource() const { return m_leftSourceKnown; }
	//! The left button is held by the touch screen, not by buttons
	bool leftButtonFromTouch() const { return m_leftFromTouch; }
	//! The game used the held modifier (a spell cast into the precast queue, a cancelled bow draw): its release is no tap
	void useModifier(const char * by = "used by the game (spell into the precast queue)") {
		m_modifierUsed = true;
		m_modifierUsedBy = by;
	}

	// Button cursor of the game (console: cells of the open inventories, bookmarks of the book)

	/*!
	 * The D-Pad (directions) and A and B (buttons) pressed in the next update drive the button cursor instead of
	 * their game roles, until they are released. Holds for the next update only: the game asks for it on every frame
	 * the cursor takes them.
	 */
	void setButtonCursor(bool directions, bool buttons) {
		m_cursorDirections = directions;
		m_cursorButtons = buttons;
	}
	//! Button cursor input of this update: directions on press and repeated while held, accept (A) and back (B) on press
	const MenuNavigation & cursorNavigation() const { return m_cursorNavigation; }

private:

	void centerMouse();
	void updateMenuNavigation();
	void updateModifier();
	void updateButtonCursor();
	
	class InputBackend * backend;
	
	// Mouse
	
	bool m_useRawMouseInput;
	Mouse::Mode m_mouseMode;
	Vec2f m_mouseMovement;
	Vec2s iMouseA;
	Vec2s m_lastMousePosition;
	bool  mouseInWindow;
	
	float m_mouseSensitivity;
	int   m_mouseAcceleration;
	bool  m_invertMouseY;
	int   iWheelDir;
	
	bool  bMouseButton[Mouse::ButtonCount];
	bool  bOldMouseButton[Mouse::ButtonCount];
	
	PlatformInstant iMouseTime[Mouse::ButtonCount][2];
	int   iMouseTimeSet[Mouse::ButtonCount];
	int   iOldNumClick[Mouse::ButtonCount];
	
	// Keyboard
	
	int   iKeyId;                         // Id of the key pressed in the last update
	int   keysStates[Keyboard::KeyCount]; // 0: up, 1: just pressed/released, 2: pressed
	
	// Menu navigation
	
	enum MenuControl {
		MenuUp,
		MenuDown,
		MenuLeft,
		MenuRight,
		MenuAccept,
		MenuBack,
		MenuControlCount
	};
	
	MenuNavigation m_menuNavigation;
	bool m_menuButtons;
	bool m_menuHeld[MenuControlCount];                // held in the last update
	bool m_menuArmed[MenuControlCount];               // the press began in a menu
	PlatformInstant m_menuRepeat[MenuControlCount];   // next repeat of a held up or down

	// Grab button

	bool m_grabHeld;    // held in the last update
	bool m_grabPressed; // went down in this update

	// Modifier button

	bool m_modifierHeld;            // held in the last update
	bool m_modifierUsed;            // the press in progress was combined with something, its release is no tap
	const char * m_modifierUsedBy;  // why, for the log
	bool m_modifierTapped;
	bool m_modifierAccept;          // L+A held in the last update
	bool m_modifierAction;          // L+R held in the last update
	bool m_modifierAcceptPressed;
	bool m_modifierActionPressed;
	bool m_modifierUse;             // L+Y held in the last update
	bool m_modifierUsePressed;
	
	bool m_strikeButton;
	bool m_strikeHeld;
	bool m_useHeld;                 // held in the last update
	bool m_usePressed;
	bool m_leftSourceKnown;
	bool m_leftFromTouch;
	PlatformInstant m_modifierStart;

	// Button cursor

	bool m_cursorDirections;                          // requested by the game for the next update
	bool m_cursorButtons;
	MenuNavigation m_cursorNavigation;
	bool m_cursorHeld[MenuControlCount];              // held in the last update
	PlatformInstant m_cursorRepeat[MenuControlCount]; // next repeat of a held direction

};

extern Input * GInput;

bool ARX_INPUT_Init(Window * window);
void ARX_INPUT_Release();
 
#endif // ARX_INPUT_INPUT_H
