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

#ifndef ARX_INPUT_INPUTBACKEND_H
#define ARX_INPUT_INPUTBACKEND_H

#include <string>

#include "input/Keyboard.h"
#include "input/Mouse.h"
#include "math/Types.h"


class TextInputHandler;
class Window;
struct MenuNavigation;

/*!
 * The modifier button of the console (L) and what is pressed together with it, see
 * InputBackend::getModifierButtons
 */
struct ModifierButtons {

	bool modifier = false; //!< The modifier is held
	//! A press of A that began with the modifier held (or released in that update), while held: it is no left
	//! button and no Enter
	bool accept = false;
	//! A press of R that began with the modifier held (or released in that update), while held: it is no left button
	bool action = false;
	//! A press of Y that began with the modifier held (or released in that update), while held: it is no use key
	bool use = false;
	//! While the modifier is held, or in the update that releases it: another button or the touch screen went down
	bool combined = false;

};

class InputBackend {
	
public:
	
	virtual bool update() = 0;
	
	// Mouse
	virtual bool setMouseMode(Mouse::Mode mode) = 0;
	//! return true if the mouse position is currently being updated
	virtual bool getAbsoluteMouseCoords(int & absX, int & absY) const = 0;
	virtual void setAbsoluteMouseCoords(int absX, int absY) = 0;
	virtual void getRelativeMouseCoords(int & relX, int & relY, int & wheelDir) const = 0;
	virtual void getMouseButtonClickCount(int buttonId, int & _iNumClick, int & _iNumUnClick) const = 0;
	
	// Keyboard
	virtual bool isKeyboardKeyPressed(int keyId) const = 0;
	virtual void startTextInput(const Rect & box, TextInputHandler * handler) = 0;
	virtual void stopTextInput() = 0;
	virtual std::string getKeyName(Keyboard::Key key) const = 0;
	
	/*!
	 * Buttons dedicated to the menu navigation (see \ref MenuNavigation), held in this update
	 *
	 * \return false when there are none: then the arrow keys, Enter and Escape navigate the menus.
	 */
	virtual bool getMenuNavigationButtons(MenuNavigation & held) const {
		(void)held;
		return false;
	}

	/*!
	 * Button that takes the entity in the crosshair into hand and puts the one in hand down (the console B in the
	 * game), held in this update
	 *
	 * \return false when there is none
	 */
	virtual bool getGrabButton(bool & held) const {
		held = false;
		return false;
	}

	/*!
	 * Modifier button of the console (L) and the buttons pressed together with it, held in this update
	 *
	 * \return false when there is none
	 */
	virtual bool getModifierButtons(ModifierButtons & held) const {
		(void)held;
		return false;
	}

	/*!
	 * Strike button of the console (R), held in this update: of the presses of the left mouse button only those of
	 * this button strike in combat (A, the other left button, acts in the world only)
	 *
	 * \return false when there is none: then every left button press strikes
	 */
	virtual bool getStrikeButton(bool & held) const {
		held = false;
		return false;
	}

	/*!
	 * Which source holds the left mouse button: the touch screen or buttons (A/R on the console)
	 *
	 * \return false when the backend does not tell, then a touching finger is the source
	 */
	virtual bool getLeftButtonSource(bool & touch) const {
		touch = false;
		return false;
	}

	/*!
	 * Button of the console that uses the item under the button cursor (Y), held in this update
	 *
	 * \return false when there is none
	 */
	virtual bool getUseButton(bool & held) const {
		held = false;
		return false;
	}

	/*!
	 * A new press of the D-Pad (directions) or of A and B (buttons) drives the button cursor of the game (cells of
	 * the inventories, pages of the book) instead of its game role, until it is released
	 */
	virtual void setButtonCursor(bool directions, bool buttons) {
		(void)directions;
		(void)buttons;
	}

	/*!
	 * Buttons of the button cursor (see setButtonCursor), held in this update
	 *
	 * \return false when there are none
	 */
	virtual bool getButtonCursorButtons(MenuNavigation & held) const {
		(void)held;
		return false;
	}

protected:
	
	virtual ~InputBackend() = default;
	
};

#endif // ARX_INPUT_INPUTBACKEND_H
