/*
 * Copyright 2013-2022 Arx Libertatis Team (see the AUTHORS file)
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

#ifndef ARX_GUI_LOADLEVELSCREEN_H
#define ARX_GUI_LOADLEVELSCREEN_H

#include <string_view>

#include "graphics/BaseGraphicsTypes.h"


void progressBarReset();
void progressBarSetTotal(float total);
void progressBarAdvance(float delta = 1.f);

void LoadLevelScreen(AreaId area = { });
void LoadLevelScreenDestroy();

/*!
 * A short line drawn under the progress bar from the next redraw of the loading screen on, empty for none: the
 * autosave before a change of level shows "Saving..." (decisions/0032-autosave-on-level-change.md).
 */
void LoadLevelScreenSetLabel(std::string_view label);

#endif // ARX_GUI_LOADLEVELSCREEN_H
