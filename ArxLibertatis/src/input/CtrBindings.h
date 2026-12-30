/* Copyright 2026 the Arx Libertatis 3DS port authors. GPL-3.0-or-later. */
#ifndef ARX_INPUT_CTRBINDINGS_H
#define ARX_INPUT_CTRBINDINGS_H

#include <array>
#include <string>
#include "platform/ctr/CtrSystem.h"

namespace ctr {

enum Action { Act, Strike, Grab, Use, Jump, Crouch, Cast, Modifier, Apply, TakeAll, SelectItem, RememberBuffs, Menu, Diagnostics, Count };
constexpr unsigned Bindable = CTR_BTN_A | CTR_BTN_B | CTR_BTN_X | CTR_BTN_Y | CTR_BTN_L | CTR_BTN_R
                            | CTR_BTN_ZL | CTR_BTN_ZR | CTR_BTN_SELECT | CTR_BTN_START
                            | CTR_BTN_DUP | CTR_BTN_DDOWN | CTR_BTN_DLEFT | CTR_BTN_DRIGHT;
using Bindings = std::array<unsigned, Count>;
constexpr Bindings Defaults = { CTR_BTN_A, CTR_BTN_R, CTR_BTN_B, CTR_BTN_Y, CTR_BTN_X, CTR_BTN_ZL,
                               CTR_BTN_ZR, CTR_BTN_L, CTR_BTN_L | CTR_BTN_A, CTR_BTN_L | CTR_BTN_R | CTR_BTN_A,
                               CTR_BTN_L | CTR_BTN_Y, CTR_BTN_L | CTR_BTN_ZR, CTR_BTN_START, CTR_BTN_SELECT };
constexpr std::array<const char *, Count> Names = { "action", "attack", "grab", "use", "jump", "crouch",
                                                  "cast", "modifier", "apply", "take_all", "select_item", "remember_buffs", "menu", "diagnostics" };
inline bool valid(unsigned mask, bool modifier = false) {
	return mask && !(mask & ~Bindable) && (!modifier || !(mask & (mask - 1)));
}
inline std::string name(unsigned mask) {
	std::string result;
	for(auto button : {CTR_BTN_L, CTR_BTN_R, CTR_BTN_ZL, CTR_BTN_ZR, CTR_BTN_A, CTR_BTN_B,
	                   CTR_BTN_X, CTR_BTN_Y, CTR_BTN_SELECT, CTR_BTN_START, CTR_BTN_DUP, CTR_BTN_DDOWN, CTR_BTN_DLEFT, CTR_BTN_DRIGHT}) {
		if(!(mask & unsigned(button))) continue;
		if(!result.empty()) result += "+";
		switch(button) {
			case CTR_BTN_L: result += "L"; break; case CTR_BTN_R: result += "R"; break;
			case CTR_BTN_ZL: result += "ZL"; break; case CTR_BTN_ZR: result += "ZR"; break;
			case CTR_BTN_A: result += "A"; break; case CTR_BTN_B: result += "B"; break;
			case CTR_BTN_X: result += "X"; break; case CTR_BTN_Y: result += "Y"; break;
			case CTR_BTN_SELECT: result += "SELECT"; break;
			case CTR_BTN_START: result += "START"; break;
			case CTR_BTN_DUP: result += "D-Up"; break; case CTR_BTN_DDOWN: result += "D-Down"; break;
			case CTR_BTN_DLEFT: result += "D-Left"; break; case CTR_BTN_DRIGHT: result += "D-Right"; break;
			default: break;
		}
	}
	return result.empty() ? "---" : result;
}

// Keep every action reachable when two assignments exchange buttons. Validate before changing either one.
inline bool assign(Bindings & bindings, Action action, unsigned mask) {
	if(!valid(mask, action == Modifier)) return false;
	unsigned old = bindings[action];
	for(size_t i = 0; i < Count; ++i) {
		if(i != size_t(action) && bindings[i] == mask && !valid(old, i == Modifier)) return false;
	}
	for(size_t i = 0; i < Count; ++i) {
		if(i != size_t(action) && bindings[i] == mask) bindings[i] = old;
	}
	bindings[action] = mask;
	return true;
}

// Fixed buff gestures. A short ZR is emitted on release; holding it never also casts the last spell.
class BuffButtons {
public:
	bool remember = false;
	bool restore = false;
	bool castTap = false;
	unsigned consumed = 0;
	void update(unsigned held, long long now, bool enabled, unsigned cast = CTR_BTN_ZR, unsigned chord = CTR_BTN_L | CTR_BTN_ZR) {
		remember = restore = castTap = false;
		consumed &= held;
		if(!enabled) {
			if(held & cast) consumed |= held & cast;
			m_tracking = false;
			m_chordHeld = false;
			return;
		}
		if((held & chord) == chord
		   && !(cast != chord && (cast & chord) == chord && (held & cast) == cast)) {
			if(!m_chordHeld) remember = true;
			m_chordHeld = true;
			consumed |= chord;
			m_tracking = false;
		} else {
			m_chordHeld = false;
		}
		if((held & cast) == cast) {
			if(!(consumed & cast) && !m_tracking) {
				m_tracking = true;
				m_started = now;
			}
			if(m_tracking && now - m_started >= 800) {
				restore = true;
				m_tracking = false;
				consumed |= cast;
			}
		} else if(m_tracking) {
			castTap = true;
			m_tracking = false;
		}
	}
private:
	bool m_tracking = false;
	bool m_chordHeld = false;
	long long m_started = 0;
};

// Chords consume their component presses until release: releasing L before A never causes a stray action.
class Buttons {
public:
	std::array<bool, Count> active = {};
	std::array<bool, Count> blocked = {};
	unsigned consumed = 0;
	void update(const Bindings & bindings, unsigned held, unsigned cursor) {
		consumed &= held;
		unsigned chords = 0;
		for(size_t i = 0; i < Count; ++i) {
			unsigned mask = bindings[i];
			if(i != Modifier && mask && (mask & (mask - 1)) && (held & mask) == mask && !(mask & cursor)) {
				chords |= mask;
			}
		}
		unsigned modifier = bindings[Modifier];
		if((held & modifier) == modifier) {
			for(unsigned mask : bindings) {
				if(mask != modifier && (mask & modifier) == modifier) consumed |= held & mask;
			}
		}
		consumed |= chords;
		for(size_t i = 0; i < Count; ++i) {
			unsigned mask = bindings[i];
			bool chord = (mask & (mask - 1)) != 0;
			bool superseded = false;
			for(unsigned other : bindings) {
				if(other != mask && (other & mask) == mask && (held & other) == other && !(other & cursor)) {
					superseded = true;
				}
			}
			if((held & mask) != mask) blocked[i] = false;
			else if(superseded) blocked[i] = true;
			active[i] = (i == Modifier || !blocked[i]) && mask && (held & mask) == mask && !(mask & cursor)
			            && (i == Modifier || chord || !(mask & consumed));
		}
	}
};

} // namespace ctr
#endif // ARX_INPUT_CTRBINDINGS_H
