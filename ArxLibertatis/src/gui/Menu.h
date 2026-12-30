/*
 * Copyright 2011-2019 Arx Libertatis Team (see the AUTHORS file)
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

#ifndef ARX_GUI_MENU_H
#define ARX_GUI_MENU_H

#include <string>

class TextureContainer;

enum MenuMode {
	Mode_InGame,
	Mode_MainMenu,
	Mode_Credits,
	Mode_CharacterCreation
};

struct ARX_MENU_DATA {
	
	MenuMode mode() {
		return m_currentMode;
	}
	void requestMode(MenuMode mode) {
		m_currentMode = mode;
	}
	
private:
	MenuMode m_currentMode;
};

extern ARX_MENU_DATA ARXmenu;
extern bool g_canResumeGame;

void ARX_Menu_Manage();
void ARX_Menu_Render();

/*!
 * Whether the pointer hovers and clicks the menus this frame (dual layout, menu navigation with buttons)
 *
 * A touch screen points only while it is touched and on the frame the finger lifts, so that A/R (the left mouse
 * button too) never click what was touched last. A mouse points from when it moves or clicks until a direction of
 * the menu navigation is used. Always true outside the dual layout. Updated by ARX_Menu_Manage().
 */
bool menuPointerActive();
void ARX_MENU_Launch(bool allowResume);
void ARX_Menu_Resources_Release();
/*!
 * When a level load starts (LoadLevelScreen): the menu closes and its art goes, so that the level gets that memory
 * (3 MB of linear memory on the 3DS) — the background of the main menu (kept by the dual layout from one menu to
 * the next, see ~MainMenu) and, unless keepTitleArt (level 10 shows it as its loading picture), the title art of the
 * dual layout's top screen (looked up by name each menu frame). The next menu loads them again.
 */
void ARX_Menu_ReleaseArt(bool keepTitleArt);
void ARX_MENU_Clicked_CREDITS();

void ARX_MENU_Clicked_NEWQUEST();

#endif // ARX_GUI_MENU_H
