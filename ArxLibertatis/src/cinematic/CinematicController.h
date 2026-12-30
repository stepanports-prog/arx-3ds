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

#ifndef ARX_CINEMATIC_CINEMATICCONTROLLER_H
#define ARX_CINEMATIC_CINEMATICCONTROLLER_H

#include <string_view>

#include "io/resource/ResourcePath.h"

void cinematicInit();
void cinematicDestroy();

void cinematicPrepare(std::string_view name, bool preload);

void cinematicRequestStart();

void cinematicKill();

/*!
 * A new playthrough starts. Only the first one of a launch skips the scripted replay of the cinematic already played
 * by cinematicPlayDetached.
 */
void cinematicNewGame();

void cinematicLaunchWaiting();

/*!
 * Play a cinematic outside of the game (3DS: the introduction before the main menu).
 * \param narration speech sample spoken over the cinematic (in the game a level script speaks it)
 * When it ends no script is notified and no camera is restored.
 */
void cinematicPlayDetached(std::string_view name, const res::path & narration = res::path());

bool cinematicIsStopped();

//! A cinematic played outside of the game is running and has been for long enough to accept a skip
//! (the button that skipped the logos must not skip it on release)
bool cinematicDetachedSkipAllowed();

void cinematicEnd();

bool isInCinematic();
void cinematicRender();

#endif // ARX_CINEMATIC_CINEMATICCONTROLLER_H
