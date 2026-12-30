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

#ifndef ARX_CORE_CONFIG_H
#define ARX_CORE_CONFIG_H

#include <string>

#include "audio/AudioTypes.h"

#include "input/InputKey.h"
#include "input/CtrBindings.h"

#include "io/fs/FilePath.h"

#include "math/Types.h"
#include "math/Vector.h"

#include "window/DisplayMode.h"

//! Enum for all the controlling actions
enum ControlAction {
	CONTROLS_CUST_JUMP = 0,
	CONTROLS_CUST_MAGICMODE,
	CONTROLS_CUST_STEALTHMODE,
	CONTROLS_CUST_WALKFORWARD,
	CONTROLS_CUST_WALKBACKWARD,
	CONTROLS_CUST_STRAFELEFT,
	CONTROLS_CUST_STRAFERIGHT,
	CONTROLS_CUST_LEANLEFT,
	CONTROLS_CUST_LEANRIGHT,
	CONTROLS_CUST_CROUCH,
	CONTROLS_CUST_USE,
	CONTROLS_CUST_ACTION,
	CONTROLS_CUST_INVENTORY,
	CONTROLS_CUST_BOOK,
	CONTROLS_CUST_BOOKCHARSHEET,
	CONTROLS_CUST_BOOKSPELL,
	CONTROLS_CUST_BOOKMAP,
	CONTROLS_CUST_BOOKQUEST,
	CONTROLS_CUST_DRINKPOTIONLIFE,
	CONTROLS_CUST_DRINKPOTIONMANA,
	CONTROLS_CUST_DRINKPOTIONCURE,
	CONTROLS_CUST_TORCH,
	CONTROLS_CUST_PRECAST1,
	CONTROLS_CUST_PRECAST2,
	CONTROLS_CUST_PRECAST3,
	CONTROLS_CUST_WEAPON,
	CONTROLS_CUST_QUICKLOAD,
	CONTROLS_CUST_QUICKSAVE,
	CONTROLS_CUST_TURNLEFT,
	CONTROLS_CUST_TURNRIGHT,
	CONTROLS_CUST_LOOKUP,
	CONTROLS_CUST_LOOKDOWN,
	CONTROLS_CUST_STRAFE,
	CONTROLS_CUST_CENTERVIEW,
	CONTROLS_CUST_FREELOOK,
	CONTROLS_CUST_PREVIOUS,
	CONTROLS_CUST_NEXT,
	CONTROLS_CUST_CROUCHTOGGLE,
	CONTROLS_CUST_UNEQUIPWEAPON,
	CONTROLS_CUST_CANCELCURSPELL,
	CONTROLS_CUST_MINIMAP,
	CONTROLS_CUST_TOGGLE_FULLSCREEN,
	CONTROLS_CUST_CONSOLE,
	CONTROLS_CUST_DEBUG,
	NUM_ACTION_KEY
};

enum CinematicWidescreenMode {
	CinematicLetterbox = 0,
	CinematicHardEdges = 1,
	CinematicFadeEdges = 2
};

enum UIScaleFilter {
	UIFilterNearest = 0,
	UIFilterBilinear = 1
};

enum QuickLevelTransition {
	NoQuickLevelTransition = 0,
	JumpToChangeLevel = 1,
	ChangeLevelImmediately = 2,
};

enum AutoReadyWeapon {
	NeverAutoReadyWeapon = 0,
	AutoReadyWeaponNearEnemies = 1,
	AlwaysAutoReadyWeapon = 2,
};

//! Scales only the damage to and from the player and the kill experience (game/Damage.h,
//! decisions/0021-difficulty-levels.md), so it can change in the middle of a game and is not in the saves.
enum Difficulty {
	DifficultyEasy = 0,
	DifficultyNormal = 1,
	DifficultyHard = 2,
	DifficultyNightmare = 3,
};

struct ActionKey {
	
	explicit constexpr ActionKey(InputKeyId key_0 = UNUSED,
	                             InputKeyId key_1 = UNUSED)
		: key{ key_0, (key_0 != UNUSED && key_0 == key_1) ? UNUSED : key_1 }
	{ }
	
	InputKeyId key[2];
	static const InputKeyId UNUSED = -1;
};

class Config {
	
public:
	
	// section 'video'
	struct {
		
		std::string renderer;
		
		bool fullscreen;
		DisplayMode mode;
		float gamma;
		//! 3DS only: shadow contrast, 0 (original) to 10 (squared scene colour).
		int darkness;
		
		int vsync;
		int fpsLimit;
		
		float fov;
		bool viewBobbing;
		bool screenShake;
		
		int levelOfDetail;
		float fogDistance;
		bool antialiasing;
		int maxAnisotropicFiltering;
		bool colorkeyAntialiasing;
		int alphaCutoutAntialiasing;
		
		int bufferSize;
		std::string bufferUpload;
		std::string extensionOverride;
		//! 3DS only: top screen in the 800x240 wide mode while the 3D slider is at 0, read at startup
		//! (decisions/0011-wide-top-screen.md)
		bool wideTopScreen;
		//! 3DS only: in a level, turn the stereo depth down to mono while the frame rate stays low and back up when
		//! the right eye's measured price fits again; the 3D slider stays the maximum. Read at startup.
		bool adaptiveStereo;
		//! 3DS only: in a level, once the right eye is off, scale the render depth down (to 0.5) while the frame rate
		//! stays below 22 fps, and below full depth also cap the particles and skin far NPCs every other frame; back
		//! by probes. The game keeps the full depth. Read at startup.
		bool adaptiveQuality;
		//! 3DS only: fires and torches light the walls with their steady colour (they flicker themselves, and on the
		//! entities), so the lit wall colours are kept from frame to frame and computed again only when a light
		//! changes; with a large frame rate surplus the walls flicker again. Read at startup.
		bool steadyWallLight;

	} video;
	
	// section 'interface'
	struct {
		
		std::string language;
		
		bool showCrosshair;
		bool showSubtitles;
		
		bool limitSpeechWidth;
		CinematicWidescreenMode cinematicWidescreenMode;
		
		float hudScale;
		bool hudScaleInteger;
		float bookScale;
		bool bookScaleInteger;
		float cursorScale;
		bool cursorScaleInteger;
		UIScaleFilter scaleFilter;
		
		float fontSize;
		int fontWeight;
		
		Vec2i thumbnailSize;
		
	} interface;
	
	// section 'window'
	struct {
		
		Vec2i size;
		
		bool minimizeOnFocusLost;
		
	} window;
	
	// section 'audio'
	struct {
		
		std::string language;
		
		std::string backend;
		std::string device;
		
		float volume;
		float sfxVolume;
		float speechVolume;
		float ambianceVolume;
		
		bool eax;
		audio::HRTFAttribute hrtf;
		bool muteOnFocusLost;
		
	} audio;
	
	// section 'input'
	struct {
		
		bool invertMouse;
		AutoReadyWeapon autoReadyWeapon;
		bool mouseLookToggle;
		bool autoDescription;
		int mouseSensitivity;
		int mouseAcceleration;
		bool rawMouseInput;
		bool borderTurning;
		bool useAltRuneRecognition;
		bool improvedBowAim;
		QuickLevelTransition quickLevelTransition;
		bool allowConsole;
		
	} input;
	
	// section 'game'
	struct {

		//! Read where the damage is dealt, a change applies at once
		Difficulty difficulty;
		//! Dual screen only: the common hostile creatures come back some game minutes after their death
		//! (game/Respawn.h, decisions/0029-respawn.md), read where it is used
		bool respawn;
		//! Dual screen only: before a change of level the game is written to one autosave slot, overwritten each
		//! time (decisions/0032-autosave-on-level-change.md), read where the level changes
		bool autosave;

	} game;

	ctr::Bindings consoleBindings = ctr::Defaults;
	int consoleBuffSet = 0; // Seven combat buffs, stored as stable slot bits.
	
	// section 'key'
	ActionKey actions[NUM_ACTION_KEY];
	
	enum MigrationStatus {
		OriginalAssets = 0,
		CaseSensitiveFilenames = 1
	};
	
	// section 'misc'
	struct {
		
		bool forceToggle; // should be in input?
		
		MigrationStatus migration;
		
		int quicksaveSlots;
		
		std::string debug; //!< Logger debug levels.
		
		std::string realtimeOverride;
		
		//! 3DS only: the frame profile in sdmc:/arx-debug.txt ("phases" and "counts" lines after the frame summary
		//! line, platform/ctr/CtrSystem.h), read at startup
		bool frameProfile;
		
	} misc;
	
	// section 'debug'
	struct {
		
		//! Dual screen: the instance number ("#0012") after the name in the label of NPCs and corpses, for reports
		//! (decisions/0029-respawn.md), read where it is drawn
		bool showEntityIds;
		
	} debug;
	
	bool setActionKey(ControlAction actionId, size_t index, InputKeyId key);
	void setDefaultActionKeys();
	
	/*!
	 * Saves all config entries to a file.
	 * \return true if the config was saved successfully.
	 */
	bool save();
	
	bool init(const fs::path & file);
	
	void setOutputFile(const fs::path & file);
	
private:
	
	fs::path m_file;
	
};

extern Config config;

#endif // ARX_CORE_CONFIG_H
