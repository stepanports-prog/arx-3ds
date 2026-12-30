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

#include "input/CtrInputBackend.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "core/Core.h"
#include "core/Config.h"
#include "core/GameTime.h"
#include "input/Input.h"
#include "game/magic/Precast.h"
#include "platform/ctr/CtrSystem.h"

// Top screen is x 0..400, the bottom touch screen starts at x 400 in the 720x240 window
static const int kBottomScreenX = 400;
static const int kCirclePadDeadZone = 50;

// C-Stick look (owner decision: the look speed is set by the sensitivity slider of the 3DS menu). irrst reports
// roughly -150..150 per axis (not measured on the owner's console); a resting or lightly touched nub stays within the
// dead zone, and from kCStickFullDeflection on the stick counts as fully deflected, so every console reaches full speed.
static const float kCStickDeadZone = 15.f;
static const float kCStickFullDeflection = 120.f;
// Mouse counts per second at full deflection. Input scales a raw count by 2 * the sensitivity factor
// (Input::setMouseSensitivity), 0.406 degrees at the default sensitivity 6: full deflection then turns 140 degrees
// per second, the speed of the D-Pad. The slider spans about 13 (0) to 286 (10) degrees per second.
static const float kCStickCountsPerSecond = 345.f;

// Before the first touch the pointer rests at the centre of the top screen: there it points at nothing on the UI
// canvas (windowToUi maps it off-screen), so no menu item is highlighted or clicked by A/R without a tap
CtrInputBackend::CtrInputBackend()
	: m_mouseX(200)
	, m_mouseY(120)
	, m_relativeMouse(false)
	, m_relX(0)
	, m_relY(0)
	, m_relRemainderX(0.f)
	, m_relRemainderY(0.f)
	, m_touching(false)
	, m_pressedThisFrame(false)
	, m_selectHeldSinceMs(0)
	, m_selectHoldStage(-1)
	, m_pulseF11(false)
	, m_pulseF12(false)
	, m_cursorDirections(false)
	, m_cursorButtons(false)
	, m_actionMouseHeld(false)
	, m_actionMouseDown(false)
	, m_routedCursor(0)
	, m_modifierCombined(false)
	, m_leftSource(LeftNone)
	, m_leftPending(LeftNone)
	, m_leftClick(false)
	, m_leftUnclick(false)
{ }

// The buttons of the console, without the pseudo keys hid also reports (touch, Circle Pad and C-Stick directions)
static const unsigned kButtons = CTR_BTN_A | CTR_BTN_B | CTR_BTN_SELECT | CTR_BTN_START | CTR_BTN_DRIGHT
                                 | CTR_BTN_DLEFT | CTR_BTN_DUP | CTR_BTN_DDOWN | CTR_BTN_R | CTR_BTN_L
                                 | CTR_BTN_X | CTR_BTN_Y | CTR_BTN_ZL | CTR_BTN_ZR;
// Pressed while the button cursor takes them, these drive it and not their game roles. The D-Pad has no other game
// role (owner decision 19.10: the D-Pad always moves over the bag or the book, the C-Stick looks around).
static const unsigned kCursorDirections = CTR_BTN_DUP | CTR_BTN_DDOWN | CTR_BTN_DLEFT | CTR_BTN_DRIGHT;
static const unsigned kCursorButtons = CTR_BTN_A | CTR_BTN_B;

static long long ctrNowMs() {
	return std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now().time_since_epoch()).count();
}

CtrInputBackend::~CtrInputBackend() = default;

bool CtrInputBackend::update() {
	
	ctrScanInput();
	
	bool wasTouching = m_touching;
	int x = 0;
	int y = 0;
	m_touching = ctrTouchState(&x, &y);
	m_pressedThisFrame = m_touching && !wasTouching;
	
	if(m_touching) {
		m_mouseX = kBottomScreenX + x;
		m_mouseY = y;
	}
	g_touchPointer = true;
	g_touchDown = m_touching;
	g_touchPosition = Vec2s(s16(m_mouseX), s16(m_mouseY));

	updateRouting();
	
	updateLeftButton();

	updateCStickLook();

	// Both diagnostic hold durations follow the configured button or chord.
	m_pulseF11 = false;
	m_pulseF12 = false;
	const unsigned diagnostic = config.consoleBindings[ctr::Diagnostics];
	if(m_actions.active[ctr::Diagnostics] && (ctrButtonsHeld() & diagnostic) == diagnostic) {
		const long long now = ctrNowMs();
		if(m_selectHoldStage < 0) {
			m_selectHeldSinceMs = now;
			m_selectHoldStage = 0;
		}
		const long long held = now - m_selectHeldSinceMs;
		if(m_selectHoldStage == 0 && held >= 1500) {
			m_selectHoldStage = 1;
			m_pulseF11 = true;
		} else if(m_selectHoldStage == 1 && held >= 4000) {
			m_selectHoldStage = 2;
			m_pulseF12 = true;
		}
	} else {
		m_selectHoldStage = -1;
	}

	return true;
}

void CtrInputBackend::updateRouting() {

	const unsigned held = ctrButtonsHeld() & kButtons;
	const unsigned down = ctrButtonsDown() & kButtons;
	const unsigned up = ctrButtonsUp() & kButtons;
	const unsigned modifier = config.consoleBindings[ctr::Modifier];
	const bool modifierHeld = ((held | up) & modifier) == modifier;
	m_routedCursor &= held | up;
	m_routedCursor &= ~down;
	const unsigned cursor = (m_cursorDirections ? kCursorDirections : 0u) | (m_cursorButtons ? kCursorButtons : 0u);
	// A configured chord takes precedence over the bag cursor, as L+A did before remapping.
	unsigned combo = 0;
	for(unsigned mask : config.consoleBindings) {
		if((mask & (mask - 1)) && (held & mask) == mask) combo |= mask;
	}
	m_routedCursor |= down & cursor & ~combo;
	m_buffButtons.update(held & ~m_routedCursor, ctrNowMs(), ARX_SPELLS_Precast_CanManageBuffSet()
	                     && !(m_routedCursor & config.consoleBindings[ctr::Cast]),
	                     config.consoleBindings[ctr::Cast], config.consoleBindings[ctr::RememberBuffs]);
	if(m_buffButtons.remember) ARX_SPELLS_Precast_RememberBuffSet();
	if(m_buffButtons.restore) ARX_SPELLS_Precast_RestoreBuffSet();
	m_actions.consumed |= m_buffButtons.consumed;
	// A spell button belongs to its tap/hold recognizer until release.
	const unsigned cast = config.consoleBindings[ctr::Cast];
	if((held & cast) == cast) m_actions.consumed |= cast;
	m_actions.update(config.consoleBindings, held, m_routedCursor);
	m_actions.active[ctr::Cast] = false;
	const bool mouseHeld = m_actions.active[ctr::Act] || m_actions.active[ctr::Strike];
	m_actionMouseDown = mouseHeld && !m_actionMouseHeld;
	m_actionMouseHeld = mouseHeld;
	m_modifierCombined = (m_buffButtons.consumed & modifier) || (modifierHeld && ((held & ~modifier) != 0 || (down & ~modifier) != 0 || m_pressedThisFrame
	                                     || m_actions.active[ctr::Apply] || m_actions.active[ctr::TakeAll]
	                                     || m_actions.active[ctr::SelectItem]));
}

void CtrInputBackend::updateLeftButton() {
	
	// A or R pressed with L (combinations) or for the button cursor are no mouse button
	const bool buttons = m_actionMouseHeld;
	const bool buttonsDown = m_actionMouseDown;
	const auto active = [&](LeftSource source) {
		return (source == LeftTouch && m_touching) || (source == LeftButtons && buttons != 0);
	};
	
	LeftSource wanted = m_leftSource;
	if(m_pressedThisFrame) {
		wanted = LeftTouch;
	} else if(buttonsDown) {
		wanted = LeftButtons;
	} else if(m_leftSource == LeftNone && active(m_leftPending)) {
		wanted = m_leftPending;
	} else if(!active(m_leftSource)) {
		// The source let go: another one still held keeps the button down, the touch first
		wanted = m_touching ? LeftTouch : (buttons ? LeftButtons : LeftNone);
	}
	
	m_leftClick = false;
	m_leftUnclick = false;
	if(wanted == m_leftSource) {
		return;
	}
	if(m_leftSource != LeftNone) {
		m_leftUnclick = true;
		m_leftSource = LeftNone;
		m_leftPending = wanted;
	} else {
		m_leftClick = true;
		m_leftSource = wanted;
		m_leftPending = LeftNone;
	}
}

bool CtrInputBackend::getLeftButtonSource(bool & touch) const {
	touch = (m_leftSource == LeftTouch);
	return true;
}

void CtrInputBackend::updateCStickLook() {

	m_relX = 0;
	m_relY = 0;

	float dx = 0.f;
	float dy = 0.f;
	if(m_relativeMouse) {
		int cx = 0;
		int cy = 0;
		ctrCStick(&cx, &cy);
		const float length = std::sqrt(float(cx * cx + cy * cy));
		if(length > kCStickDeadZone) {
			// Radial dead zone, then a quadratic curve: a small deflection aims finely, full deflection still reaches
			// the full speed. The frame time is the engine's (capped at 100 ms like the D-Pad turning in
			// ArxGame::manageKeyMouse), so the look speed does not depend on the frame rate.
			const float deflection = std::min((length - kCStickDeadZone) / (kCStickFullDeflection - kCStickDeadZone), 1.f);
			const float counts = deflection * deflection * kCStickCountsPerSecond
			                     * toMsf(g_platformTime.lastFrameDuration()) / 1000.f;
			dx = float(cx) / length * counts;
			dy = -float(cy) / length * counts; // stick up is mouse up (negative y), the look goes up
		}
	}

	if(dx == 0.f && dy == 0.f) {
		// At rest, or not in the look mode (menus, rune drawing): no movement and no leftover fraction
		m_relRemainderX = 0.f;
		m_relRemainderY = 0.f;
		return;
	}

	m_relRemainderX += dx;
	m_relRemainderY += dy;
	m_relX = int(m_relRemainderX); // truncated towards zero, the sign stays with the fraction
	m_relY = int(m_relRemainderY);
	m_relRemainderX -= float(m_relX);
	m_relRemainderY -= float(m_relY);

}

bool CtrInputBackend::setMouseMode(Mouse::Mode mode) {
	// Input only moves the look in relative mode; in absolute mode (menus, rune drawing) the C-Stick moves nothing
	m_relativeMouse = (mode == Mouse::Relative);
	return true;
}

bool CtrInputBackend::getAbsoluteMouseCoords(int & absX, int & absY) const {
	// The last touch point stays valid after the finger is lifted, so releases reach the UI
	absX = m_mouseX;
	absY = m_mouseY;
	return true;
}

void CtrInputBackend::setAbsoluteMouseCoords(int absX, int absY) {
	(void)absX;
	(void)absY;
}

void CtrInputBackend::getRelativeMouseCoords(int & relX, int & relY, int & wheelDir) const {
	// The C-Stick as a mouse: Input scales the counts by the sensitivity setting and applies invert_mouse
	relX = m_relX;
	relY = m_relY;
	wheelDir = 0;
}

void CtrInputBackend::getMouseButtonClickCount(int buttonId, int & numClick, int & numUnClick) const {
	numClick = 0;
	numUnClick = 0;
	if(buttonId == Mouse::Button_0) {
		// Touch, A and R are one left mouse button (action / UI click), at most one click or release per update (see
		// updateLeftButton). Counting each source on its own made overlapping presses (R while A or the stylus is held)
		// toggle the button state of Input out of step, and the button stayed pressed after all of them were released
		// (the automatic weapon ready of a pressed left button drew the weapon again right after L had put it away).
		numClick = m_leftClick ? 1 : 0;
		numUnClick = m_leftUnclick ? 1 : 0;
	}
	// No right mouse button (owner decision 19.10): L draws the weapon (alone, on release). The look mode key (FREELOOK,
	// the right mouse button) has no button, so the look mode stays on, see managePlayerControls; the touch screen is
	// the cursor.
}

// Buttons and the Circle Pad stand in for the default keyboard bindings (see Config.cpp). The C-Stick is no key:
// it is the mouse of the look mode (getRelativeMouseCoords). L is no key either: it is the modifier
// (getModifierButtons), a press of L alone draws the weapon on release (Input::modifierTapped).
bool CtrInputBackend::isKeyboardKeyPressed(int keyId) const {
	// The D-Pad and A pressed for the button cursor, and A pressed with L, keep no key role

	int px = 0;
	int py = 0;
	ctrCirclePad(&px, &py);
	switch(keyId) {
		case Keyboard::Key_W: return py > kCirclePadDeadZone;                       // walk forward
		case Keyboard::Key_S: return py < -kCirclePadDeadZone;                      // walk backward
		case Keyboard::Key_A: return px < -kCirclePadDeadZone;                      // strafe left
		case Keyboard::Key_D: return px > kCirclePadDeadZone;                       // strafe right
		// The D-Pad is no key (owner decision 19.10): it never turns nor looks, it is the button cursor and the menus
		case Keyboard::Key_Escape: return m_actions.active[ctr::Menu];              // menu / skip
		case Keyboard::Key_Spacebar: return m_actions.active[ctr::Jump];                // jump
		// B is no key: it grabs (getGrabButton). The magic mode has no button, runes are drawn with the stylus.
		// Y is no key (owner decision 19.10): it uses the item under the button cursor (getUseButton), sneaking is
		// crouching with ZL
		case Keyboard::Key_Enter: return m_actions.active[ctr::Act];                   // use / confirm
		// Owner decision (19.10): ZL switches crouching on and off, no holding. It is the key of the crouch toggle
		// (Key_C, CONTROLS_CUST_CROUCHTOGGLE), not of crouching while held (Key_X).
		case Keyboard::Key_C: return m_actions.active[ctr::Crouch];                      // crouch on/off (New 3DS)
		// Owner decision (19.10): ZR casts the first prepared spell (the key of the first precast slot); using what is in
		// the crosshair is Y now (Interface.cpp). With no prepared spell ZR repeats the last spell cast (20.10, Precast.cpp)
		case Keyboard::Key_1: return m_buffButtons.castTap;                      // first precast (New 3DS)
		case Keyboard::Key_F11: return m_pulseF11;                                  // SELECT held 1.5 s: debug panel
		case Keyboard::Key_F12: return m_pulseF12;                                  // SELECT held 4 s: profiler flush
		default: return false;
	}
}

void CtrInputBackend::startTextInput(const Rect & box, TextInputHandler * handler) {
	(void)box;
	(void)handler;
}

void CtrInputBackend::stopTextInput() { }

// In the menus the D-Pad moves the focus, A activates it and B goes back (see MenuNavigation). They keep their game
// roles too: the menus only take their press while a menu is open, so B still grabs in the game. The menus read the
// buttons as they are, the routes of the game (combinations, button cursor) do not apply to them.
bool CtrInputBackend::getMenuNavigationButtons(MenuNavigation & held) const {
	const unsigned buttons = ctrButtonsHeld();
	held.up = (buttons & CTR_BTN_DUP) != 0;
	held.down = (buttons & CTR_BTN_DDOWN) != 0;
	held.left = (buttons & CTR_BTN_DLEFT) != 0;
	held.right = (buttons & CTR_BTN_DRIGHT) != 0;
	held.accept = (buttons & CTR_BTN_A) != 0;
	held.back = (buttons & CTR_BTN_B) != 0;
	return true;
}

// Owner decision: B takes the entity in the crosshair into hand and puts it down again (ArxGame::manageEditorControls)
// B pressed for the button cursor (it closes the window there) does not grab
bool CtrInputBackend::getGrabButton(bool & held) const {
	held = m_actions.active[ctr::Grab];
	return true;
}

// Owner decision (19.10): L is a modifier. A, R or Y pressed while it is held are combinations (Input::modifierAccept,
// Input::modifierAction, Input::modifierUse), and a press of L without any other button or touch meanwhile draws the weapon on release.
bool CtrInputBackend::getModifierButtons(ModifierButtons & held) const {
	held.modifier = m_actions.active[ctr::Modifier];
	held.accept = m_actions.active[ctr::Apply];
	held.action = m_actions.active[ctr::TakeAll];
	held.use = m_actions.active[ctr::SelectItem];
	held.combined = m_modifierCombined;
	return true;
}

// Owner decision (19.10): R strikes, A never does (A acts in the world: into the bag, doors, levers, talking)
bool CtrInputBackend::getStrikeButton(bool & held) const {
	held = m_actions.active[ctr::Strike];
	return true;
}

// Owner decision (19.10): Y uses the item under the button cursor, as a right click on it on the PC
bool CtrInputBackend::getUseButton(bool & held) const {
	held = m_actions.active[ctr::Use];
	return true;
}

void CtrInputBackend::setButtonCursor(bool directions, bool buttons) {
	m_cursorDirections = directions;
	m_cursorButtons = buttons;
}

bool CtrInputBackend::getButtonCursorButtons(MenuNavigation & held) const {
	const unsigned buttons = ctrButtonsHeld() & m_routedCursor;
	held.up = (buttons & CTR_BTN_DUP) != 0;
	held.down = (buttons & CTR_BTN_DDOWN) != 0;
	held.left = (buttons & CTR_BTN_DLEFT) != 0;
	held.right = (buttons & CTR_BTN_DRIGHT) != 0;
	held.accept = (buttons & CTR_BTN_A) != 0;
	held.back = (buttons & CTR_BTN_B) != 0;
	return true;
}

std::string CtrInputBackend::getKeyName(Keyboard::Key key) const {
	switch(key) {
		case Keyboard::Key_W: case Keyboard::Key_S: case Keyboard::Key_A: case Keyboard::Key_D: return "Circle Pad";
		case Keyboard::Key_Escape: return "START";
		case Keyboard::Key_Spacebar: return ctr::name(config.consoleBindings[ctr::Jump]);
		case Keyboard::Key_Enter: return ctr::name(config.consoleBindings[ctr::Act]);
		case Keyboard::Key_Tab: return ctr::name(config.consoleBindings[ctr::Modifier]); // the weapon key: L alone, on release (Input::modifierTapped)
		case Keyboard::Key_C: return ctr::name(config.consoleBindings[ctr::Crouch]);
		case Keyboard::Key_1: return ctr::name(config.consoleBindings[ctr::Cast]);
		default: return std::string();
	}
}
