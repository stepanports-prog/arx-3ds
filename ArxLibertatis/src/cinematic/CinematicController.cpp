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

#include "cinematic/CinematicController.h"

#include <string>

#include "core/Application.h"
#include "core/GameTime.h"
#include "core/TimeTypes.h"

#include "io/log/Logger.h"
#include "io/resource/PakReader.h"
#include "cinematic/CinematicLoad.h"

#include "cinematic/Cinematic.h"
#include "cinematic/CinematicKeyframer.h"
#include "cinematic/CinematicSound.h"

#include "game/Camera.h"
#include "game/Player.h"

#include "gui/Speech.h"

#include "platform/Time.h"

#include "scene/GameSound.h"

#include "graphics/Renderer.h"
#include "input/Input.h"

#include "window/RenderWindow.h"

enum CinematicState {
	Cinematic_Stopped,
	Cinematic_StartRequested,
	Cinematic_Started
};
static CinematicState PLAY_LOADED_CINEMATIC = Cinematic_Stopped;

static bool CINE_PRELOAD = false;
static std::string WILL_LAUNCH_CINE;
static std::string LAST_LAUNCHED_CINE;

#if ARX_HAVE_3DS
/*
 * 3DS: a cinematic that a script preloads (CINE -p) is only loaded once it is played (CINE PLAY). Its textures
 * would stay in linear memory for the whole level otherwise, and most scripts never play the preloaded one: they
 * start it by name later (CINE ylside), which loads it again. Level12 ran out of the heap preloading ylside.cin.
 */
static std::string g_deferredPreload;
#endif

Cinematic * ControlCinematique = nullptr; // 2D Cinematic Controller

void cinematicInit() {
	const Vec2i & size = mainApp->getWindow()->getSize();
	ControlCinematique = new Cinematic(size);
}

void cinematicDestroy() {
	delete ControlCinematique, ControlCinematique = nullptr;
}

void cinematicPrepare(std::string_view name, bool preload) {

	WILL_LAUNCH_CINE = name;
	CINE_PRELOAD = preload;
}

void cinematicRequestStart() {
	#if ARX_HAVE_3DS
	if(!g_deferredPreload.empty() && !(ControlCinematique && ControlCinematique->projectload)) {
		// Loaded and started by cinematicLaunchWaiting at the start of the next frame
		WILL_LAUNCH_CINE = g_deferredPreload;
		CINE_PRELOAD = false;
		g_deferredPreload.clear();
		return;
	}
	#endif
	PLAY_LOADED_CINEMATIC = Cinematic_StartRequested;
	g_gameTime.pause(GameTime::PauseCinematic);
}

static bool g_detachedCinematic = false;
static std::string g_detachedPlayed; // a cinematic already played before the menu is not replayed by scripts
static bool g_newGameStarted = false; // that only holds for the first playthrough after it
static audio::SourcedSample g_detachedNarration;
static PlatformInstant g_detachedStart;

//! End of a cinematic played outside of the game: its narration stops and the menu gets its sound back
static void detachedCinematicStop() {
	if(!g_detachedCinematic) {
		return;
	}
	g_detachedCinematic = false;
	ARX_SOUND_Stop(g_detachedNarration);
	g_detachedNarration = audio::SourcedSample();
	ARX_SOUND_MixerPause(ARX_SOUND_MixerGame);
	ARX_SOUND_MixerResume(ARX_SOUND_MixerMenu);
}

void cinematicKill() {
	detachedCinematicStop();
	#if ARX_HAVE_3DS
	g_deferredPreload.clear();
	#endif
	if(ControlCinematique && ControlCinematique->projectload) {
		ControlCinematique->projectload = false;
		ControlCinematique->OneTimeSceneReInit();
		PLAY_LOADED_CINEMATIC = Cinematic_Stopped;
		g_gameTime.resume(GameTime::PauseCinematic);
		CINE_PRELOAD = false;
	}
}

void cinematicNewGame() {
	if(g_newGameStarted) {
		g_detachedPlayed.clear();
	}
	g_newGameStarted = true;
}

static Vec3f g_originalCameraPosition;

void cinematicLaunchWaiting() {

	// A cinematic is waiting to be played...
	if(WILL_LAUNCH_CINE.empty()) {
		return;
	}

	LogDebug("LaunchWaitingCine " << CINE_PRELOAD);
	
	if(g_camera) {
		g_originalCameraPosition = g_camera->m_pos;
	}
	
	cinematicKill();

	res::path cinematic = res::path("graph/interface/illustrations") / WILL_LAUNCH_CINE;

	if(g_resources->getFile(cinematic)) {
		
		#if ARX_HAVE_3DS
		if(CINE_PRELOAD) {
			LogDebug("preload deferred until the cinematic is played");
			g_deferredPreload = WILL_LAUNCH_CINE;
			PLAY_LOADED_CINEMATIC = Cinematic_Stopped;
			LAST_LAUNCHED_CINE = WILL_LAUNCH_CINE;
			WILL_LAUNCH_CINE.clear();
			return;
		}
		#endif
		
		ControlCinematique->OneTimeSceneReInit();

		if(loadCinematic(ControlCinematique, cinematic)) {

			if(CINE_PRELOAD) {
				LogDebug("only preloaded cinematic");
				PLAY_LOADED_CINEMATIC = Cinematic_Stopped;
			} else {
				LogDebug("starting cinematic");
				cinematicRequestStart();
			}

			LAST_LAUNCHED_CINE = WILL_LAUNCH_CINE;
		} else {
			LogWarning << "Error loading cinematic " << cinematic;
		}

	} else {
		LogWarning << "Could not find cinematic " << cinematic;
	}

	WILL_LAUNCH_CINE.clear();
}

void cinematicPlayDetached(std::string_view name, const res::path & narration) {

	cinematicKill();

	res::path cinematic = res::path("graph/interface/illustrations") / name;
	if(!g_resources->getFile(cinematic)) {
		LogWarning << "Could not find cinematic " << cinematic;
		return;
	}

	ControlCinematique->OneTimeSceneReInit();
	if(!loadCinematic(ControlCinematique, cinematic)) {
		LogWarning << "Error loading cinematic " << cinematic;
		return;
	}

	g_detachedCinematic = true;
	g_detachedStart = g_platformTime.frameStart();
	g_detachedPlayed = name;
	LAST_LAUNCHED_CINE = name;
	cinematicRequestStart();

	// The menu is already up (its mixer plays the menu ambiance) but the narration and the music of
	// the cinematic go through the game mixer: swap them until the cinematic ends
	ARX_SOUND_MixerPause(ARX_SOUND_MixerMenu);
	ARX_SOUND_MixerResume(ARX_SOUND_MixerGame);
	
	if(!narration.empty()) {
		g_detachedNarration = ARX_SOUND_PlaySpeech(narration);
	}
}

bool cinematicDetachedSkipAllowed() {
	return g_detachedCinematic && isInCinematic() && g_platformTime.frameStart() - g_detachedStart > 500ms;
}

bool cinematicIsStopped() {
	return PLAY_LOADED_CINEMATIC == Cinematic_Stopped;
}

bool isInCinematic() {
	return PLAY_LOADED_CINEMATIC != Cinematic_Stopped && ControlCinematique && ControlCinematique->projectload;
}

void cinematicEnd() {

	StopSoundKeyFramer();

	if(g_detachedCinematic) {
		// Not part of the game: nothing to notify and no camera to restore (cinematicKill restores the menu sound)
		cinematicKill();
		ARX_SPEECH_Reset();
		return;
	}

	cinematicKill();

	if(g_camera) {
		arx_assert(isallfinite(g_originalCameraPosition));
		g_camera->m_pos = g_originalCameraPosition;
	}
	
	ARX_SPEECH_Reset();
	SendMsgToAllIO(nullptr, SM_CINE_END, LAST_LAUNCHED_CINE);
	
}

// Manages Currently playing 2D cinematic
void cinematicRender() {

	PlatformDuration diff = g_platformTime.lastFrameDuration();

	if(PLAY_LOADED_CINEMATIC == Cinematic_StartRequested) {
		if(!g_detachedCinematic && !g_detachedPlayed.empty() && LAST_LAUNCHED_CINE == g_detachedPlayed) {
			// Already seen before the main menu (3DS): the scripted replay ends at once, as if Escape was pressed
			cinematicEnd();
			return;
		}
		LogDebug("really starting cinematic now");
		diff = 0;
		PLAY_LOADED_CINEMATIC = Cinematic_Started;
	}

	PlayTrack(ControlCinematique);

	ControlCinematique->Render(diff);

	// end the animation
	if(!ControlCinematique->m_key) {
		cinematicEnd();
	}
	
}
