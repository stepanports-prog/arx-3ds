/*
 * Copyright 2026 Arx Libertatis Team (see the AUTHORS file)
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

#ifndef ARX_CORE_PORTGAMEPLAY_H
#define ARX_CORE_PORTGAMEPLAY_H

#include "platform/Platform.h"

/*!
 * The rules a playthrough is played by (decisions/0070-port-gameplay-mode.md).
 * The values are the ones stored in savegames.
 */
enum class GameplayMode : s32 {
	Port = 0,     //!< With the additions of the 3DS port
	Original = 1  //!< The rules of the original game
};

//! The mode of the current playthrough
GameplayMode gameplayMode();

/*!
 * Should the gameplay additions of the port be active?
 * Only in the dual screen layout in a playthrough with the additions: false on the desktop without --dual-screen.
 * The layout, controls and rendering of the port do not depend on this, they use g_dualScreenLayout.
 */
bool portGameplay();

//! The mode the next new game is started with, also the mode the engine starts in
GameplayMode pendingGameplayMode();
void setPendingGameplayMode(GameplayMode mode);

/*!
 * Switch to the mode of a playthrough: set the mode, mount or unmount the port/ resource layer,
 * drop prefetched files, reload the localisation and reset cached gameplay state.
 * Does nothing if the mode does not change.
 * Only call this while no level is loaded.
 */
void applyGameplayMode(GameplayMode mode);

/*!
 * Enter the pending mode at startup, after the game resources have been added
 * and before the localisation is loaded.
 */
void mountStartupGameplayResources();

#endif // ARX_CORE_PORTGAMEPLAY_H
