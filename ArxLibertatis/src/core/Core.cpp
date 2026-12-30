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
// Copyright (c) 1999-2001 ARKANE Studios SA. All rights reserved

#include "game/ArrowEffects.h"
#include "core/Core.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iomanip>
#include <sstream>
#include <vector>

#include <boost/version.hpp>
#include <boost/algorithm/string/predicate.hpp>

#include "Configure.h"

#include "ai/Paths.h"
#include "ai/PathFinderManager.h"

#include "animation/Animation.h"
#include "animation/AnimationRender.h"

#include "cinematic/Cinematic.h"
#include "cinematic/CinematicLoad.h"
#include "cinematic/CinematicKeyframer.h"

#include "core/Application.h"
#include "core/ArxGame.h"
#include "core/Benchmark.h"
#include "core/Config.h"
#include "core/Localisation.h"
#include "core/PortGameplay.h"
#include "core/GameTime.h"
#include "core/Version.h"

#include "game/Camera.h"
#include "game/Damage.h"
#include "game/EntityManager.h"
#include "game/Equipment.h"
#include "game/Inventory.h"
#include "game/Levels.h"
#include "game/Missile.h"
#include "game/NPC.h"
#include "game/Player.h"
#include "game/Spells.h"
#include "game/npc/Dismemberment.h"
#include "game/spell/FlyingEye.h"
#include "game/spell/Cheat.h"
#include "game/effect/Quake.h"
#include "graphics/BaseGraphicsTypes.h"
#include "graphics/Draw.h"
#include "graphics/DrawLine.h"
#include "graphics/DrawDebug.h"
#include "graphics/font/Font.h"
#include "graphics/GlobalFog.h"
#include "graphics/GraphicsTypes.h"
#include "graphics/Math.h"
#include "graphics/Raycast.h"
#include "graphics/Renderer.h"
#include "graphics/Vertex.h"
#include "graphics/data/TextureContainer.h"
#include "graphics/effects/Decal.h"
#include "graphics/effects/Fade.h"
#include "graphics/effects/Fog.h"
#include "graphics/image/Image.h"
#include "graphics/particle/ParticleEffects.h"
#include "graphics/particle/ParticleManager.h"
#include "graphics/particle/ParticleTextures.h"
#include "graphics/particle/MagicFlare.h"
#include "graphics/particle/Spark.h"
#include "graphics/texture/TextureStage.h"

#include "gui/Cursor.h"
#include "gui/Dragging.h"
#include "gui/Hud.h"
#include "gui/Interface.h"
#include "gui/LoadLevelScreen.h"
#include "gui/Menu.h"
#include "gui/MenuWidgets.h"
#include "gui/Speech.h"
#include "gui/MiniMap.h"
#include "gui/Text.h"
#include "gui/TextManager.h"
#include "gui/debug/DebugKeys.h"
#include "gui/hud/PlayerInventory.h"
#include "gui/hud/SecondaryInventory.h"

#include "input/Input.h"
#include "input/Keyboard.h"
#include "input/Mouse.h"

#include "io/fs/SystemPaths.h"
#include "io/resource/ResourcePath.h"
#include "io/resource/PakReader.h"
#include "io/Screenshot.h"
#include "io/log/Logger.h"

#include "math/Angle.h"
#include "math/Rectangle.h"
#include "math/Vector.h"
 
#include "physics/Collisions.h"
#include "physics/Projectile.h"

#include "platform/CrashHandler.h"
#include "platform/LoadTrace.h"
#include "platform/Platform.h"
#include "platform/ProgramOptions.h"
#if ARX_HAVE_3DS
#include "platform/ctr/CtrSystem.h"
#endif

#include "scene/LinkedObject.h"
#include "cinematic/CinematicSound.h"
#include "scene/ChangeLevel.h"
#include "scene/Scene.h"
#include "scene/GameSound.h"
#include "scene/LoadLevel.h"
#include "scene/Interactive.h"
#include "scene/LevelPrefetch.h"
#include "scene/Light.h"
#include "scene/Object.h"

#include "script/Script.h"

#include "window/RenderWindow.h"

class TextManager;

Image savegame_thumbnail;

//-----------------------------------------------------------------------------

TextureContainer * GoldCoinsTC[MAX_GOLD_COINS_VISUALS]; // Gold Coins Icons

Vec2s DANAEMouse;
Vec3f g_moveto;
std::unique_ptr<EERIE_3DOBJ> GoldCoinsObj[MAX_GOLD_COINS_VISUALS];// 3D Objects For Gold Coins
std::unique_ptr<EERIE_3DOBJ> arrowobj = nullptr; // 3D Object for arrows
std::unique_ptr<EERIE_3DOBJ> cameraobj = nullptr; // Camera 3D Object // NEEDTO: Remove for Final
std::unique_ptr<EERIE_3DOBJ> markerobj = nullptr; // Marker 3D Object // NEEDTO: Remove for Final

Vec2s g_dragStartPos;
Entity * COMBINE = nullptr;

bool GMOD_RESET = true;

Vec3f LastValidPlayerPos;

// START - Information for Player Teleport between/in Levels-------------------------------------
AreaId g_teleportToArea;
std::string TELEPORT_TO_POSITION;
long TELEPORT_TO_ANGLE;
// END -   Information for Player Teleport between/in Levels---------------------------------------
res::path LastLoadedScene;

float g_framedelay = 0.f;

bool LOAD_N_ERASE = true;

Rect g_size(640, 480);
Vec2f g_sizeRatio(1.f, 1.f);

// Dual-screen test layout (--dual-screen) mimics New 3DS XL in a 720x240 window:
// window x 0..400 is the top screen (3D scene), x 400..720 is the bottom screen (UI, logical 640x480 at half scale).
// When g_dualScreenLayout is false all mappings below are identity.
bool g_dualScreenLayout = false;
bool g_dualScreenTestWindow = false;

// The 3D view fills the whole top screen (16:10, decisions/0001-two-screen-layout.md): the projection keeps the vertical
// field of view and widens the horizontal one, so nothing is stretched. Used by the cameras, the input mapping of the
// scene, the book character and the cinematics (a 4:3 cinematic stays undistorted in the middle, see Cinematic.cpp).
Rect sceneViewportRect() {
	if(g_dualScreenLayout) {
		return Rect(0, 0, 400, 240);
	}
	return g_size;
}

// The 4:3 middle of the top screen, for 2D overlays drawn on the 640x480 canvas (subtitles, crosshair, logos, the
// loading pictures): the canvas maps at the same half scale on both axes as on the bottom screen, text and art keep
// their proportions. Its centre is the centre of the scene, so the crosshair marks the middle of the 3D view.
Rect sceneOverlayRect() {
	if(g_dualScreenLayout) {
		return Rect(40, 0, 360, 240);
	}
	return g_size;
}

// The 640x480 canvas scaled by 0.625 on both axes to cover the whole top screen: 4:3 art fills it undistorted, 30 pixels
// of the top and of the bottom of the art are cut off. The rectangle extends past the screen, the renderers clip to it.
// Used by full-screen art behind the scene (the title art of the menu and its loading screen).
Rect sceneFillRect() {
	if(g_dualScreenLayout) {
		return Rect(0, -30, 400, 270);
	}
	return g_size;
}

Rect uiToWindowRect(const Rect & logical) {
	if(g_dualScreenLayout) {
		return Rect(logical.left / 2 + 400, logical.top / 2, logical.right / 2 + 400, logical.bottom / 2);
	}
	return logical;
}

Vec2s windowToUi(Vec2s window) {
	if(!g_dualScreenLayout) {
		return window;
	}
	// Dual-screen: the bottom screen is window x 400..720, y 0..240, showing the 640x480 canvas at half scale
	if(window.x < 400 || window.x >= 720 || window.y < 0 || window.y >= 240) {
		return Vec2s(s16(-10000), s16(-10000));
	}
	return Vec2s(s16((window.x - 400) * 2), s16(window.y * 2));
}

bool g_touchPointer = false;
bool g_touchDown = false;
Vec2s g_touchPosition(0, 0);

//! The left press in progress, or the last one, began as a tap of the touch screen (see latchLeftClickSource)
static bool g_leftClickFromTouch = false;
//! The left press in progress, or the last one, began with the strike button of the console (R)
static bool g_leftClickFromStrike = false;

static bool isDualTouchInput() {
	return g_dualScreenLayout && g_touchPointer;
}

void latchLeftClickSource() {
	// A single press sets bit 1, the second press of a double click sets bit 4 instead
	const long pressBits = 1 | 4;
	if((EERIEMouseButton & pressBits) && !(LastMouseClick & pressBits)) {
		g_leftClickFromTouch = GInput->hasLeftButtonSource() ? GInput->leftButtonFromTouch() : g_touchDown;
		g_leftClickFromStrike = !g_leftClickFromTouch && GInput->strikeButtonHeld();
	}
}

bool leftClickFromTouch() {
	return isDualTouchInput() && g_leftClickFromTouch;
}

bool leftClickFromButtons() {
	return isDualTouchInput() && !g_leftClickFromTouch;
}

bool leftClickStrikes() {
	if(!isDualTouchInput()) {
		return true;
	}
	return !g_leftClickFromTouch && (!GInput->hasStrikeButton() || g_leftClickFromStrike);
}

Vec2s uiMouse() {

	if(isDualTouchInput() && ARXmenu.mode() == Mode_InGame) {
		// In game the finger is the only pointer of the bottom screen: the mouselook pins DANAEMouse to the crosshair,
		// and the A/R buttons must not click the UI element that was touched last. A lifted finger still points on the
		// frame its tap is released, so that the UI gets the release.
		// While A/R hold the left button a resting finger points at nothing either: the press acts in the world.
		const bool pressed = (EERIEMouseButton & (1 | 4)) != 0;
		const bool tapReleased = g_leftClickFromTouch && !pressed && (LastMouseClick & (1 | 4));
		if((!g_touchDown && !tapReleased) || (pressed && !g_leftClickFromTouch)) {
			return Vec2s(s16(-10000), s16(-10000));
		}
		return windowToUi(g_touchPosition);
	}

	if(isDualTouchInput() && ARXmenu.mode() == Mode_CharacterCreation && !menuPointerActive()) {
		// Character creation likewise: the finger points while it touches and on the frame it lifts, so that A/R,
		// which navigate the menus, do not click the part of the book or the button that was touched last
		return Vec2s(s16(-10000), s16(-10000));
	}

	return windowToUi(DANAEMouse);
}

Vec2f windowToScene(Vec2f window) {
	return window - Vec2f(sceneViewportRect().topLeft());
}

Vec2i uiToWindowPoint(const Vec2i & logical) {
	if(g_dualScreenLayout) {
		return Vec2i(logical.x / 2 + 400, logical.y / 2);
	}
	return logical;
}

bool REQUEST_SPEECH_SKIP = false;
AreaId g_currentArea;
bool DONT_ERASE_PLAYER = false;

ChangeLevelIcon CHANGE_LEVEL_ICON = NoChangeLevel;

bool g_cursorOverBook = false;
//-----------------------------------------------------------------------------
// DEBUG FLAGS/Vars
//-----------------------------------------------------------------------------
bool g_requestLevelInit = false;

bool START_NEW_QUEST = false;
static long LAST_WEAPON_TYPE = -1;

float PULSATE;

bool AdjustUI() {
	
	// Sets Danae Screen size depending on windowed/full-screen state
	g_size = Rect(mainApp->getWindow()->getSize().x, mainApp->getWindow()->getSize().y);
		
	// Computes X & Y screen ratios compared to a standard 640x480 screen
	
	g_sizeRatio.x = float(g_size.width()) / 640.f;
	g_sizeRatio.y = float(g_size.height()) / 480.f;

	if(g_dualScreenLayout) {
		// Dual-screen: the logical UI canvas is always 640x480, the half scale to the window is done by the viewport
		g_size = Rect(640, 480);
		g_sizeRatio = Vec2f(1.f, 1.f);
	}

	if(!ARX_Text_Init()) {
		return false;
	}
	
	MenuReInitAll();
	
	return true;
}

void runGame() {
	
	mainApp = new ArxGame();
	if(mainApp->initialize()) {
		// Init all done, start the main loop
		mainApp->run();
	} else {
		// Fallback to a generic critical error in case none was set yet...
		LogCritical << "Initialization failed";
	}
	
	if(mainApp) {
		mainApp->shutdown();
		delete mainApp;
		mainApp = nullptr;
	}
}

Entity * FlyingOverObject(const Vec2s & pos) {
	
	if(g_draggedEntity) {
		return g_draggedEntity;
	}
	
	// Inventories take canvas points, InterClick and the world below take the window point
	Vec2s uiPos = windowToUi(pos);
	bool world = true;
	if(isDualTouchInput()) {
		// Dual layout on a touch screen: the inventories are under the finger, not under pos (the mouselook pins it to
		// the crosshair), and a finger on the bottom screen never points into the world
		uiPos = uiMouse();
		world = (uiPos.x < 0);
	}

	// TODO do this properly!
	if(player.torch && eMouseState == MOUSE_IN_TORCH_ICON) {
		return player.torch;
	}

	if(g_secondaryInventoryHud.containsPos(uiPos)) {
		return g_secondaryInventoryHud.getObj(uiPos);
	}

	if(g_playerInventoryHud.containsPos(uiPos)) {
		return g_playerInventoryHud.getObj(uiPos);
	}

	if(world) {
		if(Entity * entity = InterClick(pos)) {
			return entity;
		}
	}

	return nullptr;
}

void SetEditMode() {
	
	LAST_JUMP_ENDTIME = 0;
	
	if(!DONT_ERASE_PLAYER) {
		player.lifePool.current = 0.1f;
	}
	
	RestoreAllLightsInitialStatus();

	RestoreInitialIOStatus();
	
	if(!DONT_ERASE_PLAYER) {
		ARX_PLAYER_MakeFreshHero();
	}
	
}

void levelInit() {
	
	arx_assert(entities.player());
	
	LogDebug("Initializing level ...");
	
	g_particleTextures.init();
	g_renderBatcher.reset();
	
	progressBarAdvance(2.f);
	LoadLevelScreen();
	
	g_particleManager.Clear();
	
	if(GMOD_RESET)
		ARX_GLOBALMODS_Reset();

	GMOD_RESET = true;
	
	g_dragStartPos = Vec2s(0);
	DANAEMouse = Vec2s(0);
	LastMouseClick = 0;
	
	PolyBoomClear();
	ARX_DAMAGES_Reset();
	ARX_MISSILES_ClearAll();
	spells.clearAll();
	ARX_SPELLS_ClearAllSymbolDraw();
	
	ARX_PARTICLES_ClearAll();
	ParticleSparkClear();
	
	if(LOAD_N_ERASE) {
		CleanScriptLoadedIO();
		RestoreInitialIOStatus();
		setDraggedEntity(nullptr);
	}
	
	ARX_SPELLS_ResetRecognition();
	
	eyeball.reset();
	
	resetDynLights();
	
	if(LOAD_N_ERASE) {
		CleanInventory();
		g_playerInventoryHud.setCurrentBag(0);
		ARX_SCRIPT_Timer_ClearAll();
		UnlinkAllLinkedObjects();
		ARX_SCRIPT_ResetAll(false);
	}
	
	ARX_FOGS_Render();
	
	if(LOAD_N_ERASE) {
		
		if(!DONT_ERASE_PLAYER)
			ARX_PLAYER_InitPlayer();

		g_hudRoot.playerInterfaceFader.resetSlid();

		player.lifePool.current = player.m_lifeMaxWithoutMods;
		player.manaPool.current = player.m_manaMaxWithoutMods;
		if(!DONT_ERASE_PLAYER) {
			ARX_PLAYER_MakeFreshHero();
		}
	}
	
	InitSnapShot(fs::getUserDir() / "snapshot");
	
	progressBarAdvance(4.f);
	LoadLevelScreen();

	if(player.torch) {
		player.torch_loop = ARX_SOUND_PlaySFX_loop(g_snd.TORCH_LOOP, nullptr, 1.f);
	}
	
	g_playerCamera.m_pos = g_moveto = player.pos;
	g_playerCamera.angle = player.angle;
	
	RestoreLastLoadedLightning();
	ARX_LOAD_TRACE_STAGE("level: init to lighting");

	progressBarAdvance();
	LoadLevelScreen();

	if(LOAD_N_ERASE) {
		SetEditMode();
		ARX_SOUND_MixerStop(ARX_SOUND_MixerGame);
		prefetchScriptResources();
		ARX_SCRIPT_ResetAll(true);
		EERIE_ANIMMANAGER_PurgeUnused();
	}

	progressBarAdvance();
	LoadLevelScreen();

	LOAD_N_ERASE = true;
	DONT_ERASE_PLAYER = false;

	progressBarAdvance();
	LoadLevelScreen();
	
	PrepareIOTreatZone(1);
	
	progressBarAdvance(2.f);
	LoadLevelScreen();

	player.desiredangle.setPitch(0.f);
	player.angle.setPitch(0.f);
	ARX_PLAYER_RectifyPosition();

	entities.player()->_npcdata->vvpos = -99999;
	
	SendMsgToAllIO(nullptr, SM_GAME_READY);
	
	PLAYER_MOUSELOOK_ON = false;
	
	g_note.clear();
	
	if(Entity * stool = entities.getById("seat_stool1_0012")) {
		stool->ioflags |= IO_FORCEDRAW;
	}
	
	ARX_NPC_RestoreCuts();
	
	ResetVVPos(entities.player());
	
	progressBarAdvance();
	LoadLevelScreen();
	LoadLevelScreenDestroy();
	
	if(!CheckInPoly(player.pos) && LastValidPlayerPos.x != 0.f
	   && LastValidPlayerPos.y != 0.f && LastValidPlayerPos.z != 0.f) {
		player.pos = LastValidPlayerPos;
	}
	
	LastValidPlayerPos = player.pos;

	ARX_CHANGELEVEL_RestorePlayerState();
	
	g_platformTime.updateFrame();
	
	g_gameTime.resume(GameTime::PauseInitial | GameTime::PauseMenu);
	
	#if ARX_HAVE_3DS
	// What the level load prefetched and did not use, before the stage line reports the memory
	g_resources->clearPrefetch();
	#endif
	
	ARX_LOAD_TRACE_STAGE("level: init done");
	#if ARX_HAVE_3DS
	ctrTexFormatLog("level: init done");
	#endif
}

void ManageNONCombatModeAnimations() {
	arx_assert(entities.player());
	
	Entity * io = entities.player();
	
	AnimLayer & layer3 = io->animlayer[3];
	
	if(player.m_currentMovement & (PLAYER_LEAN_LEFT | PLAYER_LEAN_RIGHT))
		return;
	
	if(entities.get(player.equiped[EQUIP_SLOT_SHIELD]) && !BLOCK_PLAYER_CONTROLS) {
		if(layer3.cur_anim == nullptr || (layer3.cur_anim != io->anims[ANIM_SHIELD_CYCLE]
		                               && layer3.cur_anim != io->anims[ANIM_SHIELD_HIT]
		                               && layer3.cur_anim != io->anims[ANIM_SHIELD_START])) {
			changeAnimation(io, 3, io->anims[ANIM_SHIELD_START]);
		} else if(layer3.cur_anim == io->anims[ANIM_SHIELD_START] && (layer3.flags & EA_ANIMEND)) {
			changeAnimation(io, 3, io->anims[ANIM_SHIELD_CYCLE], EA_LOOP);
		}
	} else {
		if(layer3.cur_anim == io->anims[ANIM_SHIELD_CYCLE]) {
			changeAnimation(io, 3, io->anims[ANIM_SHIELD_END]);
		} else if(layer3.cur_anim == io->anims[ANIM_SHIELD_END] && (layer3.flags & EA_ANIMEND)) {
			layer3.cur_anim = nullptr;
		}
	}
	
}

static bool StrikeAimtime() {
	
	ARX_PLAYER_Remove_Invisibility();
	
	player.m_strikeAimRatio = glm::clamp(player.m_aimTime / player.Full_AimTime, 0.1f, 1.0f);
	
	return (player.m_strikeAimRatio > 0.8f);
}

static void strikeSpeak(Entity * io) {
	
	if(!StrikeAimtime()) {
		return;
	}
	
	std::string_view speech = io->strikespeech;
	Entity * equiped = entities.get(player.equiped[EQUIP_SLOT_WEAPON]);
	if(equiped && !equiped->strikespeech.empty()) {
		speech = equiped->strikespeech;
	}
	
	ARX_SPEECH_AddSpeech(*io, speech, ANIM_TALK_NEUTRAL, ARX_SPEECH_FLAG_NOTEXT);
}

//! The strike button is the left button, but a tap on the touch screen of the dual layout is a UI click and never
//! starts or holds a strike (see leftClickFromTouch)
static bool strikeButtonPressed() {
	return eeMousePressed1() && leftClickStrikes();
}

bool isPlayerBowDrawn() {

	const Entity * io = entities.player();
	if(!io || !(player.Interface & INTER_COMBATMODE) || ARX_EQUIPMENT_GetPlayerWeaponType() != WEAPON_BOW) {
		return false;
	}

	const ANIM_HANDLE * anim = io->animlayer[1].cur_anim;
	return anim && (anim == io->anims[ANIM_MISSILE_STRIKE_PART_1] || anim == io->anims[ANIM_MISSILE_STRIKE_PART_2]
	                || anim == io->anims[ANIM_MISSILE_STRIKE_CYCLE]);
}

Vec2f bowGyroLook(bool active) {

	#if ARX_HAVE_3DS

	// On only while aiming (bow drawn or strike button held): the gyroscope draws power, and the samples need no warm-up worth keeping it on
	ctrGyroSetEnabled(active);

	float x = 0.f;
	float y = 0.f;
	float z = 0.f;
	if(!active || !ctrGyroRate(&x, &y, &z)) {
		return Vec2f(0.f);
	}

	// Held normally (top screen facing the player) the vertical lies between the touch screen normal (y, bottom half
	// flat) and the D-Pad up axis (z, bottom half upright). Without the accelerometer the hold angle is taken as 45
	// degrees: the turn keeps at least 71% of its speed over the whole range, and the roll leaks in little.
	// The turn around the vertical is positive to the left (right-hand rule, up axis); the tilt around x (towards the
	// D-Pad LEFT) is positive when the far edge goes down, so the view looks down.
	const float yawRate = (y + z) * 0.70710678f;
	const float pitchRate = x;

	// A soft dead zone takes the noise left after the zero offset (ctrGyroRate) away without a jump at its edge; it
	// is small so that fine turns are followed smoothly (2 degrees per second ate them and they came out in jerks)
	const float deadZone = 0.5f; // degrees per second
	const auto dead = [deadZone](float rate) {
		return std::abs(rate) <= deadZone ? 0.f : rate - std::copysign(deadZone, rate);
	};

	// One to one: the view turns as far as the console. The frame time is capped as for the other look inputs.
	const float seconds = std::min(toMsf(g_platformTime.lastFrameDuration()), 100.f) / 1000.f;
	Vec2f rotation(-dead(yawRate) * seconds, dead(pitchRate) * seconds); // x: turn right, y: look down
	if(config.input.invertMouse) {
		rotation.y = -rotation.y;
	}
	return rotation;

	#else
	ARX_UNUSED(active);
	return Vec2f(0.f);
	#endif
}

void ManageCombatModeAnimations() {

	arx_assert(entities.player());
	
	if(player.m_aimTime > 0) {
		player.m_aimTime += g_platformTime.lastFrameDuration();
	}
	
	Entity * const io = entities.player();
	
	AnimLayer & layer1 = io->animlayer[1];
	
	const auto & alist = io->anims;
	WeaponType weapontype = ARX_EQUIPMENT_GetPlayerWeaponType();
	
	if(weapontype == WEAPON_BARE && LAST_WEAPON_TYPE != weapontype) {
		if(layer1.cur_anim != alist[ANIM_BARE_WAIT]) {
			changeAnimation(io, 1, alist[ANIM_BARE_WAIT]);
			player.m_aimTime = 0;
		}
	}
	
	switch(weapontype) {
		case WEAPON_BARE: { // BARE HANDS PLAYER MANAGEMENT
			if(layer1.cur_anim == alist[ANIM_BARE_WAIT]) {
				player.m_aimTime = 0;
				if(strikeButtonPressed()) {
					changeAnimation(io, 1, alist[ANIM_BARE_STRIKE_LEFT_START + player.m_strikeDirection * 3]);
					io->isHit = false;
				}
			}
			
			// Now go for strike cycle...
			for(long j = 0; j < 4; j++) {
				if(layer1.cur_anim == alist[ANIM_BARE_STRIKE_LEFT_START + j * 3] && (layer1.flags & EA_ANIMEND)) {
					changeAnimation(io, 1, alist[ANIM_BARE_STRIKE_LEFT_CYCLE + j * 3], EA_LOOP);
					player.m_aimTime = PlatformDuration::ofRaw(1);
				} else if(layer1.cur_anim == alist[ANIM_BARE_STRIKE_LEFT_CYCLE + j * 3] && !strikeButtonPressed()) {
					changeAnimation(io, 1, alist[ANIM_BARE_STRIKE_LEFT + j * 3]);
					strikeSpeak(io);
					SendIOScriptEvent(nullptr, io, SM_STRIKE, "bare");
					player.m_weaponBlocked = AnimationDuration::ofRaw(-1); // TODO inband signaling AnimationDuration
					player.m_strikeDirection = 0;
					player.m_aimTime = 0;
				} else if(layer1.cur_anim == alist[ANIM_BARE_STRIKE_LEFT + j * 3]) {
					if(layer1.flags & EA_ANIMEND) {
						changeAnimation(io, 1, alist[ANIM_BARE_WAIT], EA_LOOP);
						player.m_strikeDirection = 0;
						player.m_aimTime = PlatformDuration::ofRaw(1);
						player.m_weaponBlocked = AnimationDuration::ofRaw(-1);
					} else if( layer1.ctime > layer1.currentAltAnim()->anim_time * 0.2f
					        && layer1.ctime < layer1.currentAltAnim()->anim_time * 0.8f
					        && player.m_weaponBlocked == AnimationDuration::ofRaw(-1)) {
						
						VertexId id = io->obj->fastaccess.primary_attach;
						if(layer1.cur_anim == alist[ANIM_BARE_STRIKE_LEFT]) {
							id = io->obj->fastaccess.left_attach;
						}
						
						if(id) {
							Sphere sphere;
							sphere.origin = io->obj->vertexWorldPositions[id].v;
							sphere.radius = 25.f;
							
							Entity * hit = nullptr;
							if(CheckAnythingInSphere(sphere, entities.player(), 0, &hit)) {
								float dmgs = (player.m_miscFull.damages + 1) * player.m_strikeAimRatio;
								
								if(tryToDoDamage(io->obj->vertexWorldPositions[id].v, dmgs, 40, *entities.player())) {
									player.m_weaponBlocked = layer1.ctime;
								}
								
								ParticleSparkSpawnContinous(sphere.origin, unsigned(dmgs), Color3f(0.45f, 0.1f, 0.f).toRGB());
								
								if(hit) {
									static PlatformInstant lastHit = 0;
									PlatformInstant now = g_platformTime.frameStart();
									if(now - lastHit > toPlatformDuration(layer1.ctime)) {
										ARX_SOUND_PlayCollision(hit->material, MATERIAL_FLESH, 1.f, 1.f, sphere.origin, nullptr);
										lastHit = now;
									}
								}
							}
						}
					}
				}
			}
			break;
		}
		case WEAPON_DAGGER: { // DAGGER PLAYER MANAGEMENT
			// Waiting and receiving Strike Impulse
			if(layer1.cur_anim == alist[ANIM_DAGGER_WAIT]) {
				player.m_aimTime = 0;
				if(strikeButtonPressed()) {
					changeAnimation(io, 1, alist[ANIM_DAGGER_STRIKE_LEFT_START + player.m_strikeDirection * 3]);
					io->isHit = false;
				}
			}
			
			// Now go for strike cycle...
			for(long j = 0; j < 4; j++) {
				if(layer1.cur_anim == alist[ANIM_DAGGER_STRIKE_LEFT_START + j * 3] && (layer1.flags & EA_ANIMEND)) {
					changeAnimation(io, 1, alist[ANIM_DAGGER_STRIKE_LEFT_CYCLE + j * 3], EA_LOOP);
					player.m_aimTime = PlatformDuration::ofRaw(1);
				} else if(layer1.cur_anim == alist[ANIM_DAGGER_STRIKE_LEFT_CYCLE + j * 3] && !strikeButtonPressed()) {
					changeAnimation(io, 1, alist[ANIM_DAGGER_STRIKE_LEFT + j * 3]);
					strikeSpeak(io);
					SendIOScriptEvent(nullptr, io, SM_STRIKE, "dagger");
					player.m_strikeDirection = 0;
					player.m_aimTime = 0;
				} else if(layer1.cur_anim == alist[ANIM_DAGGER_STRIKE_LEFT + j * 3]) {
					if(   layer1.ctime > layer1.currentAltAnim()->anim_time * 0.3f
					   && layer1.ctime < layer1.currentAltAnim()->anim_time * 0.7f
					) {
						Entity * weapon = entities[player.equiped[EQUIP_SLOT_WEAPON]];
						
						if(player.m_weaponBlocked == AnimationDuration::ofRaw(-1)
							&& ARX_EQUIPMENT_Strike_Check(io, weapon, player.m_strikeAimRatio, 0))
						{
							player.m_weaponBlocked = layer1.ctime;
						}
					}
					
					if(layer1.flags & EA_ANIMEND) {
						changeAnimation(io, 1, alist[ANIM_DAGGER_WAIT], EA_LOOP);
						layer1.flags &= ~(EA_PAUSED | EA_REVERSE);
						player.m_strikeDirection = 0;
						player.m_aimTime = PlatformDuration::ofRaw(1);
						player.m_weaponBlocked = AnimationDuration::ofRaw(-1);
					}
					
					if(   player.m_weaponBlocked != AnimationDuration::ofRaw(-1)
					   && layer1.ctime < layer1.currentAltAnim()->anim_time * 0.9f
					) {
						Entity * weapon = entities[player.equiped[EQUIP_SLOT_WEAPON]];
						ARX_EQUIPMENT_Strike_Check(io, weapon, player.m_strikeAimRatio, 1);
					}
				}
			}
			break;
		}
		case WEAPON_1H: { // 1HANDED PLAYER MANAGEMENT
			// Waiting and Received Strike Impulse
			if(layer1.cur_anim == alist[ANIM_1H_WAIT]) {
				player.m_aimTime = 0;
				if(strikeButtonPressed()) {
					changeAnimation(io, 1, alist[ANIM_1H_STRIKE_LEFT_START + player.m_strikeDirection * 3]);
					io->isHit = false;
				}
			}
			
			// Now go for strike cycle...
			for(long j = 0; j < 4; j++) {
				if(layer1.cur_anim == alist[ANIM_1H_STRIKE_LEFT_START + j * 3] && (layer1.flags & EA_ANIMEND)) {
					changeAnimation(io, 1, alist[ANIM_1H_STRIKE_LEFT_CYCLE + j * 3], EA_LOOP);
					player.m_aimTime = PlatformDuration::ofRaw(1);
				} else if(layer1.cur_anim == alist[ANIM_1H_STRIKE_LEFT_CYCLE + j * 3] && !strikeButtonPressed()) {
					changeAnimation(io, 1, alist[ANIM_1H_STRIKE_LEFT + j * 3]);
					strikeSpeak(io);
					SendIOScriptEvent(nullptr, io, SM_STRIKE, "1h");
					player.m_strikeDirection = 0;
					player.m_aimTime = 0;
				} else if(layer1.cur_anim == alist[ANIM_1H_STRIKE_LEFT + j * 3]) {
					if(   layer1.ctime > layer1.currentAltAnim()->anim_time * 0.3f
					   && layer1.ctime < layer1.currentAltAnim()->anim_time * 0.7f
					) {
						Entity * weapon = entities[player.equiped[EQUIP_SLOT_WEAPON]];
						
						if(player.m_weaponBlocked == AnimationDuration::ofRaw(-1)
							&& ARX_EQUIPMENT_Strike_Check(io, weapon, player.m_strikeAimRatio, 0))
						{
							player.m_weaponBlocked = layer1.ctime;
						}
					}
					
					if(layer1.flags & EA_ANIMEND) {
						changeAnimation(io, 1, alist[ANIM_1H_WAIT], EA_LOOP);
						layer1.flags &= ~(EA_PAUSED | EA_REVERSE);
						player.m_strikeDirection = 0;
						player.m_aimTime = 0;
						player.m_weaponBlocked = AnimationDuration::ofRaw(-1);
					}
					
					if(   player.m_weaponBlocked != AnimationDuration::ofRaw(-1)
					   && layer1.ctime < layer1.currentAltAnim()->anim_time * 0.9f
					) {
						Entity * weapon = entities[player.equiped[EQUIP_SLOT_WEAPON]];
						ARX_EQUIPMENT_Strike_Check(io, weapon, player.m_strikeAimRatio, 1);
					}
				}
			}
			break;
		}
		case WEAPON_2H: { // 2HANDED PLAYER MANAGEMENT
			// Waiting and Receiving Strike Impulse
			if(layer1.cur_anim == alist[ANIM_2H_WAIT]) {
				player.m_aimTime = 0;
				if(strikeButtonPressed()) {
					changeAnimation(io, 1, alist[ANIM_2H_STRIKE_LEFT_START + player.m_strikeDirection * 3]);
					io->isHit = false;
				}
			}
			
			// Now go for strike cycle...
			for(long j = 0; j < 4; j++) {
				if(layer1.cur_anim == alist[ANIM_2H_STRIKE_LEFT_START + j * 3] && (layer1.flags & EA_ANIMEND)) {
					changeAnimation(io, 1, alist[ANIM_2H_STRIKE_LEFT_CYCLE + j * 3], EA_LOOP);
					player.m_aimTime = PlatformDuration::ofRaw(1);
				} else if(layer1.cur_anim == alist[ANIM_2H_STRIKE_LEFT_CYCLE + j * 3] && !strikeButtonPressed()) {
					changeAnimation(io, 1, alist[ANIM_2H_STRIKE_LEFT + j * 3]);
					strikeSpeak(io);
					SendIOScriptEvent(nullptr, io, SM_STRIKE, "2h");
					player.m_strikeDirection = 0;
					player.m_aimTime = 0;
				} else if(layer1.cur_anim == alist[ANIM_2H_STRIKE_LEFT + j * 3]) {
					if(   layer1.ctime > layer1.currentAltAnim()->anim_time * 0.3f
					   && layer1.ctime < layer1.currentAltAnim()->anim_time * 0.7f
					) {
						Entity * weapon = entities[player.equiped[EQUIP_SLOT_WEAPON]];
						
						if(player.m_weaponBlocked == AnimationDuration::ofRaw(-1)
							&& ARX_EQUIPMENT_Strike_Check(io, weapon, player.m_strikeAimRatio, 0))
						{
							player.m_weaponBlocked = layer1.ctime;
						}
					}
					
					if(layer1.flags & EA_ANIMEND) {
						changeAnimation(io, 1, alist[ANIM_2H_WAIT], EA_LOOP);
						layer1.flags &= ~(EA_PAUSED | EA_REVERSE);
						player.m_strikeDirection = 0;
						player.m_aimTime = 0;
						player.m_weaponBlocked = AnimationDuration::ofRaw(-1);
					}
					
					if(   player.m_weaponBlocked != AnimationDuration::ofRaw(-1)
					   && layer1.ctime < layer1.currentAltAnim()->anim_time * 0.9f
					) {
						Entity * weapon = entities[player.equiped[EQUIP_SLOT_WEAPON]];
						ARX_EQUIPMENT_Strike_Check(io, weapon, player.m_strikeAimRatio, 1);
					}
				}
			}
			break;
		}
		case WEAPON_BOW: { // MISSILE PLAYER MANAGEMENT
			// Console: the modifier (L) pressed while the string is drawn puts the arrow back. The arrow is only taken
			// from the quiver at the launch, so nothing is used up; the bow goes straight back to its ready wait (there
			// is no animation for easing the string). Checked before the launch: pressing L also releases R, which
			// would shoot in the same update. R stays consumed until it is released (CtrBindings), so the string is
			// not drawn again at once, and the release of L draws or stows nothing.
			if(GInput->modifierHeld() && isPlayerBowDrawn()) {
				EERIE_LINKEDOBJ_UnLinkObjectFromObject(io->obj, arrowobj.get());
				changeAnimation(io, 1, alist[ANIM_MISSILE_WAIT], EA_LOOP);
				player.m_aimTime = 0;
				player.m_bowAimRotation = Anglef();
				GInput->useModifier("used by the game (bow draw cancelled)");
				LogInfo << "L: bow draw cancelled";
				break;
			}

			if(layer1.cur_anim == alist[ANIM_MISSILE_STRIKE_CYCLE]) {
				player.m_bowAimRatio += bowZoomFromDuration(toMsf(g_platformTime.lastFrameDuration()));
				
				if(player.m_bowAimRatio > 1.f)
					player.m_bowAimRatio = 1.f;
			} else {
				player.m_bowAimRotation = Anglef();
			}
			
			// Waiting and Receiving Strike Impulse
			if(layer1.cur_anim == alist[ANIM_MISSILE_WAIT]) {
				player.m_aimTime = PlatformDuration::ofRaw(1);
				
				if(strikeButtonPressed() && getInventoryItemWithLowestDurability("arrows", 1.f) != nullptr) {
					changeAnimation(io, 1, alist[ANIM_MISSILE_STRIKE_PART_1]);
					io->isHit = false;
				}
			}
			
			if(layer1.cur_anim == alist[ANIM_MISSILE_STRIKE_PART_1] && (layer1.flags & EA_ANIMEND)) {
				player.m_aimTime = 0;
				changeAnimation(io, 1, alist[ANIM_MISSILE_STRIKE_PART_2]);
				EERIE_LINKEDOBJ_LinkObjectToObject(io->obj, arrowobj.get(), "left_attach", "attach");
			}
			
			// Now go for strike cycle...
			if(layer1.cur_anim == alist[ANIM_MISSILE_STRIKE_PART_2] && (layer1.flags & EA_ANIMEND)) {
				changeAnimation(io, 1, alist[ANIM_MISSILE_STRIKE_CYCLE], EA_LOOP);
				player.m_aimTime = PlatformDuration::ofRaw(1);
			} else if(layer1.cur_anim == alist[ANIM_MISSILE_STRIKE_CYCLE]) {
				
				VertexId attach = getNamedVertex(arrowobj.get(), "attach");
				if(!attach) {
					attach = arrowobj->origin;
				}
				
				VertexId hit;
				{
					float maxdist = 0.f;
					for(const EERIE_ACTIONLIST & action : arrowobj->actionlist) {
						if(!boost::starts_with(action.name, "hit_")) {
							continue;
						}
						float dist = arx::distance2(arrowobj->vertexlist[attach].v, arrowobj->vertexlist[action.idx].v);
						if(dist > maxdist) {
							hit = action.idx;
							maxdist = dist;
						}
					}
				}
				if(!hit) {
					hit = attach;
					float maxdist = 0.f;
					for(VertexId vertex : arrowobj->vertexlist.handles()) {
						float dist = arx::distance2(arrowobj->vertexlist[attach].v, arrowobj->vertexlist[vertex].v);
						if(vertex != VertexId(0) && dist > maxdist) {
							hit = vertex;
							maxdist = dist;
						}
					}
				}
				
				// Start arrow at the center of the player and shoot it directly forwards
				Vec3f pos = player.pos + Vec3f(0.f, 40.f, 0.f); // Start position for the arrow
				Vec3f dir = angleToVector(player.angle); // Unit vector describing the arrow direction
				
				if(config.input.improvedBowAim) {
					
					// Use position and direction of the arrow object attached to the player while drawing the bow
					// We need to manually transform the vertices here or we will be one frame behind
					
					VertexGroupId leftAttach = getGroupForVertex(io->obj, io->obj->fastaccess.left_attach);
					arx_assert(leftAttach);
					
					const Bone & bone2 = io->obj->m_skeleton->bones[leftAttach];
					TransformInfo t2(io->obj->vertexWorldPositions[io->obj->fastaccess.left_attach].v, bone2.anim.quat);
					t2.pos = t2(arrowobj->vertexlist[arrowobj->origin].v - arrowobj->vertexlist[attach].v);
					
					pos = t2(arrowobj->vertexlist[attach].v);
					dir = glm::normalize(t2(arrowobj->vertexlist[hit].v) - pos);
					
					// Rotate the bow towards whatever the player is aiming at
					
					PolyType ignored = POLY_HIDE | POLY_TRANS | POLY_NODRAW | POLY_NOCOL;
					RaycastFlags flags = RaycastIgnorePlayer;
					Vec3f dest = g_playerCamera.m_pos + angleToVector(player.angle) * 100000.f;
					if(RaycastResult result = raycastScene(g_playerCamera.m_pos, dest, ignored, flags)) {
						dest = result.pos;
					}
					if(EntityRaycastResult result = raycastEntities(g_playerCamera.m_pos, dest, ignored, flags)) {
						dest = result.pos;
					}
					
					Anglef desired = vectorToAngle(dest - pos);
					Anglef actual = unitVectorToAngle(dir);
					
					float t = g_platformTime.lastFrameDuration() / 100ms * player.m_bowAimRatio;
					float dpitch = AngleDifference(actual.getPitch(), desired.getPitch()) * t;
					float dyaw = AngleDifference(desired.getYaw(), actual.getYaw()) * t;
					player.m_bowAimRotation.setPitch(glm::clamp(player.m_bowAimRotation.getPitch() + dpitch, -90.f, 90.f));
					player.m_bowAimRotation.setYaw(glm::clamp(player.m_bowAimRotation.getYaw() + dyaw, -90.f, 90.f));
					player.m_bowAimRotation.setRoll(0);
					
				}
				
				if(const Entity * quiver = getPlayerQuiverToShoot()) {
					drawReadiedArrowTip(pos + dir * fdist(arrowobj->vertexlist[hit].v, arrowobj->vertexlist[attach].v), arrowCoating(*quiver));
				}
				if(strikeButtonPressed()) {
					break;
				}
				
				// Launch the arrow
				
				EERIE_LINKEDOBJ_UnLinkObjectFromObject(io->obj, arrowobj.get());
				changeAnimation(io, 1, alist[ANIM_MISSILE_STRIKE]);
				SendIOScriptEvent(nullptr, io, SM_STRIKE, "bow");
				StrikeAimtime();
				player.m_strikeAimRatio = player.m_bowAimRatio;
				Entity * quiver = getPlayerQuiverToShoot();
				float poisonous = 0.f;
				ArrowCoating coating;
				
				if(quiver) {
					coating = consumeArrowCoating(*quiver);
					poisonous = quiver->poisonous;
					if(quiver->poisonous_count > 0) {
						quiver->poisonous_count--;
						
						if(quiver->poisonous_count <= 0)
							quiver->poisonous = 0;
					}
					
					ARX_DAMAGES_DurabilityLoss(quiver, 1.f);
					
					// TODO is this needed ?, quivers seem to self destruct via script, but maybe not all
					if(ValidIOAddress(quiver) && quiver->durability <= 0.f) {
						ARX_INTERACTIVE_DestroyIOdelayed(quiver);
					}
				}
				
				float aimratio = player.m_strikeAimRatio;
				
				if(cur_mx == CHEAT_ENABLED && poisonous < 3.f)
					poisonous = 3.f;
				
				if(!arrowobj || arrowobj->vertexlist.size() < 2) {
					break;
				}
				
				glm::quat quat; // Arrow object orientation relative to the arrow projectile direction
				
				VertexGroupId group = getGroupForVertex(io->obj, io->obj->fastaccess.left_attach);
				if(config.input.improvedBowAim && group) {
					// Maintain arrow object orientation
					// In practice this is the same as the alternative below except for additional roll around dir
					quat = io->obj->m_skeleton->bones[group].anim.quat;
					quat = glm::inverse(getProjectileQuatFromVector(dir)) * quat;
				} else {
					// Orient arrow so that the hit_15 action point points forward
					Vec3f pos0 = arrowobj->vertexlist[attach].v;
					Vec3f orientation = arrowobj->vertexlist[hit].v - pos0;
					quat = glm::inverse(getProjectileQuatFromVector(orientation));
				}
				
				float velocity = std::max(aimratio + 0.3f, 0.9f);
				
				Vec3f vect = dir * velocity;
				
				// Apply downwards gravity if not fully charged
				float gravity = 0.0002f * glm::clamp(1.f - aimratio, 0.f, 1.f);
				
				float wd = getEquipmentBaseModifier(IO_EQUIPITEM_ELEMENT_Damages);
				// TODO Why ignore relative modifiers? Why not just use player.Full_damages?
				
				// Projectile above 200 adds nothing (decisions/0021-difficulty-levels.md, "2026-10-21")
				float projectile = player.m_skillFull.projectile;
				if(portGameplay()) {
					projectile = std::min(projectile, PlayerMaxDamageSkill);
				}
				float damages = wd * (1.f + (projectile + player.m_attributeFull.dexterity) * 0.02f);
				
				ARX_THROWN_OBJECT_Throw(EntityHandle_Player, pos, vect, gravity, arrowobj.get(), attach, quat,
				                        damages, poisonous, coating);
				
				if(portGameplay() && Random::getf() < player.archeryMasteryChance()) {
					const Vec3f second = VRotateY(vect, 2.f);
					ARX_THROWN_OBJECT_Throw(EntityHandle_Player, pos, second, gravity, arrowobj.get(), attach, quat,
					                        damages, poisonous, coating);
				}

				if(cur_mx == CHEAT_ENABLED) {
					for(int i = -2; i <= 2; i++) {
						if(i != 0) {
							Vec3f vect2 = VRotateY(vect, 4.f * float(i));
							ARX_THROWN_OBJECT_Throw(EntityHandle_Player, pos, vect2, gravity, arrowobj.get(), attach, quat,
							                        damages, poisonous, coating);
						}
					}
				}
				
				player.m_aimTime = 0;
			} else if(layer1.cur_anim == alist[ANIM_MISSILE_STRIKE]) {
				player.m_bowAimRatio -= bowZoomFromDuration(toMsf(g_platformTime.lastFrameDuration()));
				
				if(player.m_bowAimRatio < 0)
					player.m_bowAimRatio = 0;
				
				if(layer1.flags & EA_ANIMEND) {
					player.m_bowAimRatio = 0;
					changeAnimation(io, 1, alist[ANIM_MISSILE_WAIT], EA_LOOP);
					player.m_aimTime = 0;
					player.m_weaponBlocked = AnimationDuration::ofRaw(-1);
					EERIE_LINKEDOBJ_UnLinkObjectFromObject(io->obj, arrowobj.get());
				}
			}
			break;
		}
	}
	
	LAST_WEAPON_TYPE = weapontype;
}

void ManageCombatModeAnimationsEND() {
	
	Entity * io = entities.player();
	
	AnimLayer & layer1 = io->animlayer[1];
	AnimLayer & layer3 = io->animlayer[3];
	
	const auto & alist = io->anims;
	
	if(layer1.cur_anim
	   && (layer1.cur_anim == alist[ANIM_BARE_READY]
	       || layer1.cur_anim == alist[ANIM_DAGGER_READY_PART_2]
	       || layer1.cur_anim == alist[ANIM_DAGGER_READY_PART_1]
	       || layer1.cur_anim == alist[ANIM_1H_READY_PART_2]
	       || layer1.cur_anim == alist[ANIM_1H_READY_PART_1]
	       || layer1.cur_anim == alist[ANIM_2H_READY_PART_2]
	       || layer1.cur_anim == alist[ANIM_2H_READY_PART_1]
	       || layer1.cur_anim == alist[ANIM_MISSILE_READY_PART_1]
	       || layer1.cur_anim == alist[ANIM_MISSILE_READY_PART_2])) {
		player.m_aimTime = PlatformDuration::ofRaw(1);
	}
	
	if(layer1.flags & EA_ANIMEND) {
		
		WeaponType weapontype = ARX_EQUIPMENT_GetPlayerWeaponType();
		
		if(layer1.cur_anim
		   && (layer1.cur_anim == io->anims[ANIM_BARE_UNREADY]
		       || layer1.cur_anim == io->anims[ANIM_DAGGER_UNREADY_PART_2]
		       || layer1.cur_anim == io->anims[ANIM_1H_UNREADY_PART_2]
		       || layer1.cur_anim == io->anims[ANIM_2H_UNREADY_PART_2]
		       || layer1.cur_anim == io->anims[ANIM_MISSILE_UNREADY_PART_2])) {
			AcquireLastAnim(io);
			layer1.cur_anim = nullptr;
		}
		
		switch(weapontype) {
			case WEAPON_BARE: {
				// Is Weapon Ready ? In this case go to Fight Wait anim
				if(layer1.cur_anim == alist[ANIM_BARE_READY]) {
					if(player.Interface & INTER_NO_STRIKE) {
						player.Interface &= ~INTER_NO_STRIKE;
						changeAnimation(io, 1, alist[ANIM_BARE_WAIT], EA_LOOP);
					} else {
						changeAnimation(io, 1, alist[ANIM_BARE_STRIKE_LEFT_START + player.m_strikeDirection * 3]);
					}
					player.m_aimTime = PlatformDuration::ofRaw(1);
					io->isHit = false;
				}
				break;
			}
			case WEAPON_DAGGER: { // DAGGER ANIMS end

				if(alist[ANIM_DAGGER_READY_PART_1]) {
					if(layer1.cur_anim == alist[ANIM_DAGGER_READY_PART_1]) {
						ARX_EQUIPMENT_AttachPlayerWeaponToHand();
						changeAnimation(io, 1, alist[ANIM_DAGGER_READY_PART_2]);
					} else if(layer1.cur_anim == alist[ANIM_DAGGER_READY_PART_2]) {
						if(player.Interface & INTER_NO_STRIKE) {
							player.Interface &= ~INTER_NO_STRIKE;
							changeAnimation(io, 1, alist[ANIM_DAGGER_WAIT], EA_LOOP);
						} else {
							changeAnimation(io, 1, alist[ANIM_DAGGER_STRIKE_LEFT_START + player.m_strikeDirection * 3]);
						}
						player.m_aimTime = PlatformDuration::ofRaw(1);
						io->isHit = false;
					} else if(layer1.cur_anim == alist[ANIM_DAGGER_UNREADY_PART_1]) {
						ARX_EQUIPMENT_AttachPlayerWeaponToBack();
						changeAnimation(io, 1, alist[ANIM_DAGGER_UNREADY_PART_2]);
					}
				}

			break;
			}
			case WEAPON_1H: { // 1H ANIMS end

				if(alist[ANIM_1H_READY_PART_1]) {
					if(layer1.cur_anim == alist[ANIM_1H_READY_PART_1]) {
						ARX_EQUIPMENT_AttachPlayerWeaponToHand();
						changeAnimation(io, 1, alist[ANIM_1H_READY_PART_2]);
					} else if(layer1.cur_anim == alist[ANIM_1H_READY_PART_2]) {
						if(player.Interface & INTER_NO_STRIKE) {
							player.Interface &= ~INTER_NO_STRIKE;
							changeAnimation(io, 1, alist[ANIM_1H_WAIT], EA_LOOP);
						} else {
							changeAnimation(io, 1, alist[ANIM_1H_STRIKE_LEFT_START + player.m_strikeDirection * 3]);
						}
						player.m_aimTime = PlatformDuration::ofRaw(1);
						io->isHit = false;
					} else if(layer1.cur_anim == alist[ANIM_1H_UNREADY_PART_1]) {
						ARX_EQUIPMENT_AttachPlayerWeaponToBack();
						changeAnimation(io, 1, alist[ANIM_1H_UNREADY_PART_2]);
					}
				}

			break;
			}
			case WEAPON_2H: { // 2H ANIMS end

				if(alist[ANIM_2H_READY_PART_1]) {
					if(layer1.cur_anim == alist[ANIM_2H_READY_PART_1]) {
						ARX_EQUIPMENT_AttachPlayerWeaponToHand();
						changeAnimation(io, 1, alist[ANIM_2H_READY_PART_2]);
					} else if(layer1.cur_anim == alist[ANIM_2H_READY_PART_2]) {
						if(player.Interface & INTER_NO_STRIKE) {
							player.Interface &= ~INTER_NO_STRIKE;
							changeAnimation(io, 1, alist[ANIM_2H_WAIT], EA_LOOP);
						} else {
							changeAnimation(io, 1, alist[ANIM_2H_STRIKE_LEFT_START + player.m_strikeDirection * 3]);
						}
						player.m_aimTime = PlatformDuration::ofRaw(1);
						io->isHit = false;
					} else if(layer1.cur_anim == alist[ANIM_2H_UNREADY_PART_1]) {
						ARX_EQUIPMENT_AttachPlayerWeaponToBack();
						changeAnimation(io, 1, alist[ANIM_2H_UNREADY_PART_2]);
					}
				}

			break;
			}
			case WEAPON_BOW: { // MISSILE Weapon ANIMS end

				if(alist[ANIM_MISSILE_READY_PART_1]) {
					if(layer1.cur_anim == alist[ANIM_MISSILE_READY_PART_1]) {
						ARX_EQUIPMENT_AttachPlayerWeaponToHand();
						changeAnimation(io, 1, alist[ANIM_MISSILE_READY_PART_2]);
					} else if(layer1.cur_anim == alist[ANIM_MISSILE_READY_PART_2]) {
						if(getInventoryItemWithLowestDurability("arrows", 1.f) != nullptr) {
							if(player.Interface & INTER_NO_STRIKE) {
								player.Interface &= ~INTER_NO_STRIKE;
								changeAnimation(io, 1, alist[ANIM_MISSILE_WAIT], EA_LOOP);
							} else {
								changeAnimation(io, 1, alist[ANIM_MISSILE_STRIKE_PART_1]);
							}
							io->isHit = false;
						} else {
							changeAnimation(io, 1, alist[ANIM_MISSILE_WAIT]);
						}
						EERIE_LINKEDOBJ_UnLinkObjectFromObject(io->obj, arrowobj.get());
					} else if(layer1.cur_anim == alist[ANIM_MISSILE_STRIKE_PART_1]) {
						// TODO why no AcquireLastAnim()?
						ANIM_Set(layer1, alist[ANIM_MISSILE_STRIKE_PART_2]);
					} else if(layer1.cur_anim == alist[ANIM_MISSILE_STRIKE_PART_2]) {
						// TODO why no AcquireLastAnim()?
						ANIM_Set(layer1, alist[ANIM_MISSILE_STRIKE_CYCLE]);
					} else if(layer1.cur_anim == alist[ANIM_MISSILE_UNREADY_PART_1]) {
						ARX_EQUIPMENT_AttachPlayerWeaponToBack();
						changeAnimation(io, 1, alist[ANIM_MISSILE_UNREADY_PART_2]);
					}
				}

			break;
			}
		}

		// Spell casting anims
		if(alist[ANIM_CAST] && layer1.cur_anim == alist[ANIM_CAST]) {
			if(alist[ANIM_CAST_END]) {
				changeAnimation(io, 1, alist[ANIM_CAST_END]);
			}
		} else if(alist[ANIM_CAST_END] && layer1.cur_anim == alist[ANIM_CAST_END]) {
			AcquireLastAnim(io);
			layer1.cur_anim = nullptr;
			player.doingmagic = 0;

			if(WILLRETURNTOCOMBATMODE) {
				player.Interface |= INTER_COMBATMODE;
				player.Interface |= INTER_NO_STRIKE;

				ARX_EQUIPMENT_LaunchPlayerReadyWeapon();
				WILLRETURNTOCOMBATMODE = false;
			}
		}
	}

	// Is the shield off ?
	if(layer3.flags & EA_ANIMEND) {
		if(io->anims[ANIM_SHIELD_END] && layer3.cur_anim == io->anims[ANIM_SHIELD_END]) {
			AcquireLastAnim(io);
			layer3.cur_anim = nullptr;
		}
	}
}

extern TextureContainer * ombrignon;

void DrawImproveVisionInterface() {
	
	if(ombrignon) {
		float mod = 0.6f + PULSATE * 0.35f;
		UseRenderState state(render2D().blendAdditive());
		EERIEDrawBitmap(Rectf(g_size), 0.0001f, ombrignon, Color::red * ((0.5f + PULSATE * 0.1f) * mod));
	}
	
}

void DANAE_StartNewQuest() {
	
	benchmark::begin(benchmark::LoadLevel);
	player.Interface = INTER_LIFE_MANA | INTER_MINIBACK | INTER_MINIBOOK;
	if(g_dualScreenLayout) {
		player.Interface |= INTER_INVENTORY;
	}
	progressBarSetTotal(108);
	progressBarReset();
	LoadLevelScreen(AreaId(1));
	DONT_ERASE_PLAYER = true;
	DanaeClearLevel();
	progressBarAdvance(2.f);
	LoadLevelScreen();
	DanaeLoadLevel(AreaId(1));
	START_NEW_QUEST = false;
	BLOCK_PLAYER_CONTROLS = false;
	fadeReset();
	player.Interface = INTER_LIFE_MANA | INTER_MINIBACK | INTER_MINIBOOK;
	if(g_dualScreenLayout) {
		player.Interface |= INTER_INVENTORY;
	}
	
}
