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
// Copyright (c) 1999-2000 ARKANE Studios SA. All rights reserved

#ifndef ARX_CORE_CORE_H
#define ARX_CORE_CORE_H

#include <stddef.h>
#include <memory>
#include <string>

#include "core/TimeTypes.h"
#include "graphics/BaseGraphicsTypes.h"
#include "graphics/Color.h"
#include "graphics/data/Mesh.h"
#include "gui/debug/DebugKeys.h"
#include "io/resource/ResourcePath.h"
#include "math/Types.h"

#include "Configure.h"

class TextureContainer;
struct EERIE_3DOBJ;

const size_t MAX_GOLD_COINS_VISUALS = 7;
extern TextureContainer * GoldCoinsTC[MAX_GOLD_COINS_VISUALS];

extern std::unique_ptr<EERIE_3DOBJ> arrowobj;
extern std::unique_ptr<EERIE_3DOBJ> cameraobj;
extern std::unique_ptr<EERIE_3DOBJ> markerobj;
extern Vec2s DANAEMouse;
// DANAEMouse is a window pixel. windowToUi maps it to the 640x480 UI canvas, and points outside the bottom screen map to (-10000, -10000).
// uiMouse() is windowToUi(DANAEMouse), except in game with the dual layout on a touch screen: there it is the finger
// (g_touchPosition), off-screen while no finger touches, see Core.cpp; in the character creation it is off-screen
// likewise while menuPointerActive() is false. Non-dual: identity.
// Use uiMouse() for UI hit tests, DANAEMouse for world picking.
Vec2s windowToUi(Vec2s window);
Vec2s uiMouse();
// Projected boxes and points are relative to the 3D viewport, the mouse is a window pixel: windowToScene maps one to the other
Vec2f windowToScene(Vec2f window);
// Touch screens have no hovering pointer: when g_touchPointer is set the cursor is drawn only while g_touchDown
extern bool g_touchPointer;
extern bool g_touchDown;
// Window pixel of the last touch point, set by touch screen input backends together with g_touchDown
extern Vec2s g_touchPosition;
// Dual layout on a touch screen (3DS): the left button is both a tap on the bottom screen and the A/R buttons.
// A tap is a UI click only and must not act on the world (strike, use, pick up, throw, light); the A/R buttons act on
// the world only and point at nothing on the bottom screen. latchLeftClickSource() remembers, when a left press starts,
// whether it is a tap; leftClickFromTouch()/leftClickFromButtons() tell the source of the press in progress (or of the
// last one). Both are false without the dual layout or without a touch screen, so the PC behaviour is unchanged.
void latchLeftClickSource();
bool leftClickFromTouch();
bool leftClickFromButtons();
//! The left press in progress may strike: not a tap, and on the console only R (owner decision 19.10: A never strikes)
bool leftClickStrikes();
//! The player's bow string is drawn (an arrow nocked or held, not yet released)
bool isPlayerBowDrawn();
/*!
 * Console: the look rotation of this frame from turning and tilting the console while the bow is drawn, in the units
 * of the mouse look (degrees; x turns right, y looks down, invert_mouse applied). Switches the gyroscope on while
 * \p active and off otherwise, so call it every frame. Always zero off the 3DS.
 */
Vec2f bowGyroLook(bool active);
extern Vec3f g_moveto;
extern Vec2s g_dragStartPos;
extern std::unique_ptr<EERIE_3DOBJ> GoldCoinsObj[MAX_GOLD_COINS_VISUALS];
extern Entity * COMBINE;
extern res::path LastLoadedScene;

extern AreaId g_teleportToArea;
extern std::string TELEPORT_TO_POSITION;

extern float PULSATE;

extern float g_framedelay;

extern bool g_requestLevelInit;

extern AreaId g_currentArea;
extern long TELEPORT_TO_ANGLE;

inline float bowZoomFromDuration(float duration) {
	return duration / 710.f;
}

extern Rect g_size;

extern Vec2f g_sizeRatio;
inline float minSizeRatio() { return std::min(g_sizeRatio.x, g_sizeRatio.y); }

inline float RATIO_X(float a) { return a * g_sizeRatio.x; }
inline float RATIO_Y(float a) { return a * g_sizeRatio.y; }

inline Vec2f RATIO_2(const Vec2f & in) {
	return Vec2f(RATIO_X(in.x), RATIO_Y(in.y));
}

// Dual-screen test layout (--dual-screen), see Core.cpp
extern bool g_dualScreenLayout;
// The desktop --dual-screen test window (720x240) must not overwrite the user's config, the 3DS saves it normally
extern bool g_dualScreenTestWindow;
//! The 3D view: the whole top screen in the dual-screen layout
Rect sceneViewportRect();
//! The 4:3 middle of the top screen, for overlays on the 640x480 canvas at the uniform scale of the bottom screen
Rect sceneOverlayRect();
//! The 640x480 canvas uniformly scaled to cover the top screen, the art above and below it is cut off
Rect sceneFillRect();
Rect uiToWindowRect(const Rect & logical);
Vec2i uiToWindowPoint(const Vec2i & logical);

class Image;
extern Image savegame_thumbnail;

enum ChangeLevelIcon {
	NoChangeLevel,
	ConfirmChangeLevel,
	ChangeLevelNow
};
extern ChangeLevelIcon CHANGE_LEVEL_ICON;

extern Vec3f LastValidPlayerPos;

void SetEditMode();

void DANAE_StartNewQuest();
bool AdjustUI();

void levelInit();

void DrawImproveVisionInterface();

void ManageCombatModeAnimations();
void ManageCombatModeAnimationsEND();
void ManageNONCombatModeAnimations();

/*!
 * Returns IO under cursor, be it in inventories or in scene
 * Returns nullptr if no IO under cursor
 */
Entity * FlyingOverObject(const Vec2s & pos);

void runGame();

#endif // ARX_CORE_CORE_H
