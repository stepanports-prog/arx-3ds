/*
 * Copyright 2026 the Arx Libertatis 3DS port authors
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

#ifndef ARX_INPUT_CTRINPUTBACKEND_H
#define ARX_INPUT_CTRINPUTBACKEND_H

#include "input/InputBackend.h"
#include "input/CtrBindings.h"

/*!
 * Input for the Nintendo 3DS: the touch screen is the mouse, placed on the bottom
 * half of the 720x240 window (x 400..720), see CtrWindow. The C-Stick is the relative
 * mouse movement of the look mode (see getRelativeMouseCoords).
 */
class CtrInputBackend final : public InputBackend {

public:

	CtrInputBackend();
	~CtrInputBackend() override;

	bool update() override;

	bool setMouseMode(Mouse::Mode mode) override;
	bool getAbsoluteMouseCoords(int & absX, int & absY) const override;
	void setAbsoluteMouseCoords(int absX, int absY) override;
	void getRelativeMouseCoords(int & relX, int & relY, int & wheelDir) const override;
	void getMouseButtonClickCount(int buttonId, int & numClick, int & numUnClick) const override;

	bool isKeyboardKeyPressed(int keyId) const override;
	void startTextInput(const Rect & box, TextInputHandler * handler) override;
	void stopTextInput() override;
	std::string getKeyName(Keyboard::Key key) const override;

	bool getMenuNavigationButtons(MenuNavigation & held) const override;
	bool getGrabButton(bool & held) const override;
	bool getModifierButtons(ModifierButtons & held) const override;
	bool getStrikeButton(bool & held) const override;
	bool getUseButton(bool & held) const override;
	bool getLeftButtonSource(bool & touch) const override;
	void setButtonCursor(bool directions, bool buttons) override;
	bool getButtonCursorButtons(MenuNavigation & held) const override;

private:

	//! Turns the C-Stick deflection into this update's relative mouse movement (look mode only)
	void updateCStickLook();
	//! Routes configurable game chords and the fixed bag cursor without leaking component presses.
	void updateRouting();

	int m_mouseX;
	int m_mouseY;
	// C-Stick look: whole mouse counts of this update, the fraction is kept for the next one
	bool m_relativeMouse;
	int m_relX;
	int m_relY;
	float m_relRemainderX;
	float m_relRemainderY;
	bool m_touching;
	bool m_pressedThisFrame;
	// Holding SELECT stands in for the debug hotkeys: 1.5 s pulses F11 (cycle the debug info panel on the
	// bottom screen), 4 s pulses F12 (profiler flush). Each fires once per hold.
	long long m_selectHeldSinceMs;
	int m_selectHoldStage;
	bool m_pulseF11;
	bool m_pulseF12;
	// The D-Pad, A and B keep their fixed cursor roles; configured game chords take precedence.
	bool m_cursorDirections;
	bool m_cursorButtons;
	ctr::Buttons m_actions;
	ctr::BuffButtons m_buffButtons;
	bool m_actionMouseHeld;
	bool m_actionMouseDown;
	unsigned m_routedCursor;
	// While L is held or in the update that releases it: another button or the touch screen went down
	bool m_modifierCombined;
	// The left mouse button is either the touch screen or A/R (for the game), never both: the newest press takes it
	// over, the button is first released and pressed again by the new source on the next update (updateLeftButton)
	enum LeftSource {
		LeftNone,
		LeftTouch,
		LeftButtons
	};
	LeftSource m_leftSource;
	LeftSource m_leftPending;
	bool m_leftClick;
	bool m_leftUnclick;
	void updateLeftButton();

};

#endif // ARX_INPUT_CTRINPUTBACKEND_H
