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

#include "core/PortGameplay.h"

#include "core/Core.h"
#include "core/Localisation.h"
#include "game/ArrowEffects.h"
#include "game/Bestiary.h"
#include "game/NotesBook.h"
#include "game/Respawn.h"
#include "game/magic/Precast.h"
#include "io/log/Logger.h"
#include "io/resource/PakReader.h"
#include "io/resource/ResourceSetup.h"

namespace {

GameplayMode g_gameplayMode = GameplayMode::Port;
GameplayMode g_pendingGameplayMode = GameplayMode::Port;

const char * getGameplayModeName(GameplayMode mode) {
	return mode == GameplayMode::Original ? "original" : "port additions";
}

//! Mount or unmount the port/ layer to match portGameplay(), \return true if the resources changed
bool updatePortResources() {
	
	if(portGameplay() == g_resources->hasLayer()) {
		return false;
	}
	
	if(portGameplay()) {
		return addPortResources(g_resources);
	}
	
	g_resources->removeLayer();
	
	return true;
}

//! Drop gameplay state cached outside of the level and the savegame when the mode changes
void resetGameplayModeCaches() {
	// The level is not loaded: only what outlives it
	resetArrowEffects();
	resetRespawnCaches();
	notesBookClose();
	resetBestiaryCache();
	ARX_SPELLS_Precast_Reset();
	ARX_SPELLS_Precast_ForgetLast();
}

} // anonymous namespace

GameplayMode gameplayMode() {
	return g_gameplayMode;
}

bool portGameplay() {
	return g_dualScreenLayout && g_gameplayMode == GameplayMode::Port;
}

GameplayMode pendingGameplayMode() {
	return g_pendingGameplayMode;
}

void setPendingGameplayMode(GameplayMode mode) {
	g_pendingGameplayMode = mode;
}

void applyGameplayMode(GameplayMode mode) {
	
	if(mode == g_gameplayMode) {
		return;
	}
	
	g_gameplayMode = mode;
	LogInfo << "Gameplay mode: " << getGameplayModeName(mode);
	
	resetGameplayModeCaches();
	
	#if ARX_HAVE_3DS
	g_resources->clearPrefetch();
	#endif
	
	if(updatePortResources() && !initLocalisation()) {
		LogError << "Could not reload the localisation";
	}
	
}

void mountStartupGameplayResources() {
	
	g_gameplayMode = g_pendingGameplayMode;
	LogInfo << "Gameplay mode: " << getGameplayModeName(g_gameplayMode);
	
	// Check before mounting the layer, and in both modes: stale copies change the original game
	warnStalePortFiles(g_resources);
	
	updatePortResources();
	
}
