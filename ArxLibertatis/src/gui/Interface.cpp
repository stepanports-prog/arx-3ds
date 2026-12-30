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
// Copyright (c) 1999-2000 ARKANE Studios SA. All rights reserved

#include "game/ArrowEffects.h"
#include <array>
#include "game/Camera.h"
#include "graphics/Raycast.h"
#include "gui/EnemyStatusRules.h"
#include "gui/Interface.h"
#include "gui/Notification.h"

#include <stddef.h>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <string>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <algorithm>
#include <set>
#include <utility>
#include <vector>

#include <boost/algorithm/string/predicate.hpp>

#include "animation/Animation.h"
#include "animation/AnimationRender.h"

#include "cinematic/CinematicController.h"

#include "core/Application.h"
#include "core/ArxGame.h"
#include "core/Config.h"
#include "core/GameTime.h"
#include "core/Localisation.h"
#include "core/Core.h"
#include "core/PortGameplay.h"

#include "game/Damage.h"
#include "game/EntityManager.h"
#include "game/Equipment.h"
#include "game/Inventory.h"
#include "game/NotesBook.h"
#include "game/Item.h"
#include "game/Levels.h"
#include "game/NPC.h"
#include "game/Player.h"
#include "game/Respawn.h"
#include "game/Spells.h"
#include "game/magic/Precast.h"
#include "game/magic/SpellData.h"
#include "game/magic/SpellRecognition.h"
#include "game/spell/FlyingEye.h"

#include "graphics/BaseGraphicsTypes.h"
#include "graphics/Color.h"
#include "graphics/GraphicsTypes.h"
#include "graphics/Draw.h"
#include "graphics/Math.h"
#include "graphics/Renderer.h"
#include "graphics/Vertex.h"
#include "graphics/data/Mesh.h"
#include "graphics/data/TextureContainer.h"
#include "graphics/effects/Halo.h"
#include "graphics/font/Font.h"
#include "graphics/particle/ParticleEffects.h"
#include "graphics/texture/TextureStage.h"
#include "graphics/texture/Texture.h"

#include "gui/Cursor.h"
#include "gui/Dragging.h"
#include "gui/Hud.h"
#include "gui/Menu.h"
#include "gui/Speech.h"
#include "gui/MiniMap.h"
#include "gui/TextManager.h"
#include "gui/Text.h"
#include "gui/hud/PlayerInventory.h"
#include "gui/hud/SecondaryInventory.h"

#include "input/Input.h"
#include "input/Keyboard.h"

#include "io/log/Logger.h"
#include "io/resource/ResourcePath.h"

#include "math/Angle.h"
#include "math/Random.h"
#include "math/Rectangle.h"
#include "math/Vector.h"

#include "physics/Collisions.h"
#include "physics/Physics.h"
#include "physics/Projectile.h"

#include "platform/profiler/Profiler.h"

#include "scene/LinkedObject.h"
#include "scene/GameSound.h"
#include "scene/Interactive.h"
#include "scene/Light.h"

#include "script/Script.h"

#include "util/Cast.h"
#include "util/Range.h"

#include "window/RenderWindow.h"


extern AnimationDuration PLAYER_ROTATION;
extern float SLID_VALUE;

float lSLID_VALUE = 0;

extern bool WILLRETURNTOFREELOOK;
extern short ARX_FLARES_broken;

extern bool SHOW_INGAME_MINIMAP;

//-----------------------------------------------------------------------------

E_ARX_STATE_MOUSE eMouseState;
Vec2s MemoMouse;

Entity * FlyingOverIO = nullptr;
Entity * STARTED_ACTION_ON_IO = nullptr;

INTERFACE_TC g_bookResouces = INTERFACE_TC();

Note g_note;

extern PlatformInstant SLID_START;

bool PLAYER_MOUSELOOK_ON = false;
bool TRUE_PLAYER_MOUSELOOK_ON = false;
static bool MEMO_PLAYER_MOUSELOOK_ON = false;

bool COMBINEGOLD = false;

bool DRAGGING = false;
bool MAGICMODE = false;
// Dual screen: a rune stroke that started above the bag in inventory mode, latched in manageEditorControls()
static bool g_dualMagicStroke = false;
// Dual screen: the rune mode of the strokes ends at this time unless another stroke starts (0: a stroke is drawn)
static PlatformInstant g_dualMagicStrokeEnd = 0;
// Time to start the next rune of a spell after a stroke has been read; then the spell is cast. Chosen without testing
// on the console: long enough to lift the stylus and move to the next rune, short enough not to delay the cast much.
static constexpr PlatformDuration DualRuneGap = 1s;

bool magicModeHeld() {
	if(g_dualScreenLayout) {
		return GInput->actionPressed(CONTROLS_CUST_MAGICMODE) || g_dualMagicStroke;
	}
	return GInput->actionPressed(CONTROLS_CUST_MAGICMODE);
}

void cancelDualMagicStroke() {
	g_dualMagicStroke = false;
	g_dualMagicStrokeEnd = 0;
}

extern long LOOKING_FOR_SPELL_TARGET;

// Dual screen on the 3DS (owner decision): A/R, not a tap, on an item in the crosshair puts it straight into the
// bag, as Shift+click does on the PC; an item that does not fit goes into hand. The press latches the item
// (latchButtonTakeToBag), the release of that click on the same item takes it (buttonClickTakesToBag). The second
// press of a double click does the same: quick presses on a pile take one item after the other, they do not use or
// combine the next one.
static EntityHandle g_buttonTakeToBagItem;

//! An item lying in the world, which Shift+click puts into the bag (for a fixed item A stays the use key)
static bool isWorldItemForBag(const Entity & io) {
	return (io.ioflags & IO_ITEM) && !(io.ioflags & (IO_MOVABLE | IO_FIX)) && io.show == SHOW_FLAG_IN_SCENE;
}

//! The left click ends on this frame: the release of a single click (bit 1) or of a double click (bit 4)
static bool leftClickReleased() {
	return eeMouseUp1() || (!(EERIEMouseButton & 4) && (LastMouseClick & 4));
}

//! On an A/R press (never on PC or with a tap), remembers the item under the crosshair
static void latchButtonTakeToBag() {

	if(!eeMouseDown1() && !eeMouseDoubleClick1()) {
		if(!eeMousePressed1() && !(EERIEMouseButton & 4) && !leftClickReleased()) {
			g_buttonTakeToBagItem = EntityHandle(); // no click in progress
		}
		return;
	}

	// A press spent on combining, a spell target, the item in hand or closing a note takes nothing
	const bool canTake = leftClickFromButtons() && !g_draggedEntity && !COMBINE && !COMBINEGOLD
	                     && !LOOKING_FOR_SPELL_TARGET && !g_note.isOpen();
	if(canTake && FlyingOverIO && isWorldItemForBag(*FlyingOverIO)) {
		g_buttonTakeToBagItem = FlyingOverIO->index();
	} else {
		g_buttonTakeToBagItem = EntityHandle();
	}

}

//! The A/R press in progress started on this item: it goes into the bag on release, the press does nothing else
static bool buttonPressTakesToBag(const Entity * io) {
	return io && leftClickFromButtons() && io->index() == g_buttonTakeToBagItem;
}

//! The left click released on this frame is an A/R click on this item that puts it into the bag
static bool buttonClickTakesToBag(const Entity * io) {
	return buttonPressTakesToBag(io) && leftClickReleased() && isWorldItemForBag(*io) && !g_draggedEntity
	       && !LOOKING_FOR_SPELL_TARGET;
}

//! Dual screen: an entity of the world goes into hand as with a drag (B, or A/R on an item the bag cannot take)
static void takeIntoHand(Entity & io, bool onRelease) {

	if(onRelease) {
		setDraggedEntityOnRelease(&io);
	} else {
		setDraggedEntity(&io);
	}

	if(io.ioflags & IO_UNDERWATER) {
		io.ioflags &= ~IO_UNDERWATER;
		ARX_SOUND_PlayInterface(g_snd.PLOUF, Random::getf(0.8f, 1.2f));
	}

	ARX_PLAYER_Remove_Invisibility();

}

//! The player is putting the weapon away: no item is used meanwhile
static bool isPlayerPuttingAwayWeapon() {
	
	Entity * io = entities.player();
	const AnimLayer & layer1 = io->animlayer[1];
	
	switch(ARX_EQUIPMENT_GetPlayerWeaponType()) {
		case WEAPON_DAGGER: return layer1.cur_anim == io->anims[ANIM_DAGGER_UNREADY_PART_1];
		case WEAPON_1H:     return layer1.cur_anim == io->anims[ANIM_1H_UNREADY_PART_1];
		case WEAPON_2H:     return layer1.cur_anim == io->anims[ANIM_2H_UNREADY_PART_1];
		case WEAPON_BOW:    return layer1.cur_anim == io->anims[ANIM_MISSILE_UNREADY_PART_1];
		default:            return false;
	}
}

static PlatformInstant COMBAT_MODE_ON_START_TIME = 0;
static long SPECIAL_DRAW_WEAPON = 0;
bool bGCroucheToggle = false;


bool bInverseInventory = false;
bool lOldTruePlayerMouseLook = TRUE_PLAYER_MOUSELOOK_ON;
bool bForceEscapeFreeLook = false;
bool bRenderInCursorMode = true;

long lChangeWeapon = 0;
Entity * pIOChangeWeapon = nullptr;

PlayerInterfaceFlags lOldInterface;

static TextureContainer * inventory_font = nullptr;

void ARX_INTERFACE_DrawNumberInit() {
	inventory_font = TextureContainer::LoadUI("graph/interface/font/font10x10_inventory");
}

void ARX_INTERFACE_DrawNumber(const Vec2f & pos, const long num, const Color color, float scale) {
	
	if(!inventory_font) {
		return;
	}
	
	TexturedVertex v[4];
	v[0] = TexturedVertex(Vec3f(0.f), 1.f, ColorRGBA(1), Vec2f(0.f));
	v[1] = TexturedVertex(Vec3f(0.f), 1.f, ColorRGBA(1), Vec2f(1.f, 0.f));
	v[2] = TexturedVertex(Vec3f(0.f), 1.f, ColorRGBA(1), Vec2f(1.f, 1.f));
	v[3] = TexturedVertex(Vec3f(0.f), 1.f, ColorRGBA(1), Vec2f(0.f, 1.f));
	
	v[0].p.z = v[1].p.z = v[2].p.z = v[3].p.z = 0.0000001f;
	
	GRenderer->SetTexture(0, inventory_font);
	
	float divideX = 1.f / float(inventory_font->m_size.x);
	float divideY = 1.f / float(inventory_font->m_size.y);
	
	Vec2f p = pos;
	
	for(long n = num; n != 0; n /= 10) {
		
		long digit = n % 10;
		
		p.x -= 10.f * scale;
		
		v[0].p.x = v[3].p.x = p.x;
		v[1].p.x = v[2].p.x = p.x + (10 * scale);
		v[0].p.y = v[1].p.y = p.y;
		v[2].p.y = v[3].p.y = p.y + (10 * scale);
		v[0].color = v[1].color = v[2].color = v[3].color =  color.toRGBA();
		
		float ttx = float(digit) * 11.f + 1.5f;
		v[3].uv.x = v[0].uv.x = ttx * divideX;
		v[1].uv.x = v[2].uv.x = (ttx + 10.f) * divideX;
		
		v[1].uv.y = v[0].uv.y = 1.5f * divideY;
		v[2].uv.y = v[3].uv.y = 11.5f * divideY;
		
		EERIEDRAWPRIM(Renderer::TriangleFan, v, 4);
		
	}
	
}

void INTERFACE_TC::init() {
	
	playerbook            = TextureContainer::LoadUI("graph/interface/book/character_sheet/char_sheet_book");
	ic_casting            = TextureContainer::LoadUI("graph/interface/book/character_sheet/buttons_carac/icone_casting");
	ic_close_combat       = TextureContainer::LoadUI("graph/interface/book/character_sheet/buttons_carac/icone_close_combat");
	ic_constitution       = TextureContainer::LoadUI("graph/interface/book/character_sheet/buttons_carac/icone_constit");
	ic_defense            = TextureContainer::LoadUI("graph/interface/book/character_sheet/buttons_carac/icone_defense");
	ic_dexterity          = TextureContainer::LoadUI("graph/interface/book/character_sheet/buttons_carac/icone_dext");
	ic_etheral_link       = TextureContainer::LoadUI("graph/interface/book/character_sheet/buttons_carac/icone_etheral_link");
	ic_mind               = TextureContainer::LoadUI("graph/interface/book/character_sheet/buttons_carac/icone_intel");
	ic_intuition          = TextureContainer::LoadUI("graph/interface/book/character_sheet/buttons_carac/icone_intuition");
	ic_mecanism           = TextureContainer::LoadUI("graph/interface/book/character_sheet/buttons_carac/icone_mecanism");
	ic_object_knowledge   = TextureContainer::LoadUI("graph/interface/book/character_sheet/buttons_carac/icone_obj_knowledge");
	ic_projectile         = TextureContainer::LoadUI("graph/interface/book/character_sheet/buttons_carac/icone_projectile");
	ic_stealth            = TextureContainer::LoadUI("graph/interface/book/character_sheet/buttons_carac/icone_stealth");
	ic_strength           = TextureContainer::LoadUI("graph/interface/book/character_sheet/buttons_carac/icone_strenght");
	
	questbook        = TextureContainer::LoadUI("graph/interface/book/questbook");
	ptexspellbook    = TextureContainer::LoadUI("graph/interface/book/spellbook");
	bookmark_char    = TextureContainer::LoadUI("graph/interface/book/bookmark_char");
	bookmark_magic   = TextureContainer::LoadUI("graph/interface/book/bookmark_magic");
	bookmark_map     = TextureContainer::LoadUI("graph/interface/book/bookmark_map");
	bookmark_quest   = TextureContainer::LoadUI("graph/interface/book/bookmark_quest");
	bestiary_skull   = TextureContainer::LoadUI("graph/interface/icons/spell_repel_undead");
	
	accessibleTab[0]   = TextureContainer::LoadUI("graph/interface/book/accessible/accessible_1");
	accessibleTab[1]   = TextureContainer::LoadUI("graph/interface/book/accessible/accessible_2");
	accessibleTab[2]   = TextureContainer::LoadUI("graph/interface/book/accessible/accessible_3");
	accessibleTab[3]   = TextureContainer::LoadUI("graph/interface/book/accessible/accessible_4");
	accessibleTab[4]   = TextureContainer::LoadUI("graph/interface/book/accessible/accessible_5");
	accessibleTab[5]   = TextureContainer::LoadUI("graph/interface/book/accessible/accessible_6");
	accessibleTab[6]   = TextureContainer::LoadUI("graph/interface/book/accessible/accessible_7");
	accessibleTab[7]   = TextureContainer::LoadUI("graph/interface/book/accessible/accessible_8");
	accessibleTab[8]   = TextureContainer::LoadUI("graph/interface/book/accessible/accessible_9");
	accessibleTab[9]   = TextureContainer::LoadUI("graph/interface/book/accessible/accessible_10");
	currentTab[0]   = TextureContainer::LoadUI("graph/interface/book/current_page/current_1");
	currentTab[1]   = TextureContainer::LoadUI("graph/interface/book/current_page/current_2");
	currentTab[2]   = TextureContainer::LoadUI("graph/interface/book/current_page/current_3");
	currentTab[3]   = TextureContainer::LoadUI("graph/interface/book/current_page/current_4");
	currentTab[4]   = TextureContainer::LoadUI("graph/interface/book/current_page/current_5");
	currentTab[5]   = TextureContainer::LoadUI("graph/interface/book/current_page/current_6");
	currentTab[6]   = TextureContainer::LoadUI("graph/interface/book/current_page/current_7");
	currentTab[7]   = TextureContainer::LoadUI("graph/interface/book/current_page/current_8");
	currentTab[8]   = TextureContainer::LoadUI("graph/interface/book/current_page/current_9");
	currentTab[9]   = TextureContainer::LoadUI("graph/interface/book/current_page/current_10");
	
	
	arx_assert(playerbook);
	arx_assert(ic_casting);
	arx_assert(ic_close_combat);
	arx_assert(ic_constitution);
	arx_assert(ic_defense);
	arx_assert(ic_dexterity);
	arx_assert(ic_etheral_link);
	arx_assert(ic_mind);
	arx_assert(ic_intuition);
	arx_assert(ic_mecanism);
	arx_assert(ic_object_knowledge);
	arx_assert(ic_projectile);
	arx_assert(ic_stealth);
	arx_assert(ic_strength);
	
	arx_assert(questbook);
	arx_assert(ptexspellbook);
	arx_assert(bookmark_char);
	arx_assert(bookmark_magic);
	arx_assert(bookmark_map);
	arx_assert(bookmark_quest);
	arx_assert(bestiary_skull);
	
	arx_assert(accessibleTab[1]);
	arx_assert(accessibleTab[1]);
	arx_assert(accessibleTab[2]);
	arx_assert(accessibleTab[3]);
	arx_assert(accessibleTab[4]);
	arx_assert(accessibleTab[5]);
	arx_assert(accessibleTab[6]);
	arx_assert(accessibleTab[7]);
	arx_assert(accessibleTab[8]);
	arx_assert(accessibleTab[9]);
	arx_assert(currentTab[0]);
	arx_assert(currentTab[1]);
	arx_assert(currentTab[2]);
	arx_assert(currentTab[3]);
	arx_assert(currentTab[4]);
	arx_assert(currentTab[5]);
	arx_assert(currentTab[6]);
	arx_assert(currentTab[7]);
	arx_assert(currentTab[8]);
	arx_assert(currentTab[9]);
	
}


//-----------------------------------------------------------------------------
void ARX_INTERFACE_HALO_Render(Color3f color, long _lHaloType, TextureContainer * haloTexture,
                               Vec2f pos, Vec2f ratio) {
	
	float wave = timeWaveSin(g_gameTime.now(), 200ms * glm::pi<float>());
	
	float power = 0.9f;
	power -= wave * 0.3f;

	RenderState desiredState = render2D().blendAdditive();
	if(_lHaloType & HALO_NEGATIVE) {
		desiredState.setBlend(BlendZero, BlendInvSrcColor);
	}
	
	UseRenderState state(desiredState);
	
	float x = pos.x - TextureContainer::HALO_RADIUS * ratio.x;
	float y = pos.y - TextureContainer::HALO_RADIUS * ratio.y;
	float width = haloTexture->m_size.x * ratio.x;
	float height = haloTexture->m_size.y * ratio.y;
	
	EERIEDrawBitmap(Rectf(Vec2f(x, y), width, height), 0.00001f, haloTexture, Color(color * power));
}

//-----------------------------------------------------------------------------
bool NeedHalo(Entity * io)
{
	if(!io || !(io->ioflags & IO_ITEM))
		return false;

	if(io->halo.flags & HALO_ACTIVE) {
		if(io->m_icon)
			io->m_icon->getHalo();

		return true;
	}

	return false;
}


void InventoryOpenClose(unsigned long t) {
	
	if(t == 1 && (player.Interface & INTER_INVENTORY))
		return;

	if(t == 2 && !(player.Interface & INTER_INVENTORY))
		return;

	ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));

	// Dual screen: the bag lives on the touch screen and does not suspend or end the look mode of the top screen,
	// only the look mode key switches it (owner decision; the 3DS has none, the look mode stays on there)
	const bool bagSwitchesLook = !g_dualScreenLayout;

	if((player.Interface & INTER_INVENTORY) || (player.Interface & INTER_INVENTORYALL)) {
		g_playerInventoryHud.close();

		if(WILLRETURNTOFREELOOK && bagSwitchesLook) {
			TRUE_PLAYER_MOUSELOOK_ON = true;
			SLID_START = g_platformTime.frameStart();
			WILLRETURNTOFREELOOK = false;
		}
	} else {
		player.Interface |= INTER_INVENTORY;
		g_playerInventoryHud.resetPos();

		if(TRUE_PLAYER_MOUSELOOK_ON && bagSwitchesLook)
			WILLRETURNTOFREELOOK = true;

		// Dual screen: opening the bag closes the book and a note, they share the touch screen with it
		if(g_dualScreenLayout) {
			g_playerBook.close();
			ARX_INTERFACE_NoteClose();
		}
	}

	if((player.Interface & INTER_INVENTORYALL) || (TRUE_PLAYER_MOUSELOOK_ON && bagSwitchesLook)) {
		ARX_INTERFACE_NoteClose();
	}

	if(!g_playerInventoryHud.isClosing() && config.input.autoReadyWeapon != AlwaysAutoReadyWeapon && bagSwitchesLook) {
		TRUE_PLAYER_MOUSELOOK_ON = false;
	}

}

void ARX_INTERFACE_NoteClear() {
	notesBookClose();
	g_note.clear();
}

void ARX_INTERFACE_NoteOpen(Note::Type type, std::string_view text) {
	
	ARX_INTERFACE_NoteClose();
	
	g_playerBook.close();
	
	g_note.setData(type, getLocalised(text));
	g_note.setPage(0);
	
	switch(g_note.type()) {
		case Note::Notice: {
			ARX_SOUND_PlayInterface(g_snd.MENU_CLICK, Random::getf(0.9f, 1.1f));
			break;
		}
		case Note::Book:
			ARX_SOUND_PlayInterface(g_snd.BOOK_OPEN, Random::getf(0.9f, 1.1f));
			break;
		case Note::SmallNote:
		case Note::BigNote:
			ARX_SOUND_PlayInterface(g_snd.SCROLL_OPEN, Random::getf(0.9f, 1.1f));
			break;
		default: break;
	}
	
	// Dual screen: the note is read on the touch screen, the look mode of the top screen stays
	if(TRUE_PLAYER_MOUSELOOK_ON && type == Note::Book && !g_dualScreenLayout) {
		TRUE_PLAYER_MOUSELOOK_ON = false;
	}
	
	if(player.Interface & INTER_INVENTORYALL) {
		g_playerInventoryHud.close();
		ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
	}
	
	if(g_dualScreenLayout) {
		// Dual screen (owner decision): the note replaces the bag on the touch screen like the book, so the bag (and the
		// big minimap above it) is parked hidden at once, and an open chest closes too; the bag comes back once the note
		// is closed (ArxGame::managePlayerControls). The rest of the HUD is hidden meanwhile (HudRoot::draw).
		g_playerInventoryHud.hideNow();
		player.Interface &= ~(INTER_INVENTORY | INTER_INVENTORYALL);
		g_secondaryInventoryHud.close();
	}
	
}

void ARX_INTERFACE_NoteClose() {
	
	if(!g_note.isOpen()) {
		return;
	}
	
	switch(g_note.type()) {
		case Note::Notice: {
			ARX_SOUND_PlayInterface(g_snd.MENU_CLICK, Random::getf(0.9f, 1.1f));
			break;
		}
		case Note::Book:
			ARX_SOUND_PlayInterface(g_snd.BOOK_CLOSE, Random::getf(0.9f, 1.1f));
			break;
		case Note::SmallNote:
		case Note::BigNote:
			ARX_SOUND_PlayInterface(g_snd.SCROLL_CLOSE, Random::getf(0.9f, 1.1f));
			break;
		default: break;
	}
	
	ARX_INTERFACE_NoteClear();
}

void ARX_INTERFACE_NoteManage() {
	
	ARX_PROFILE_FUNC();
	
	if(!g_note.isOpen()) {
		return;
	}
	
	if(g_note.manageActions()) {
		ARX_INTERFACE_NoteClose();
	} else {
		g_note.render();
	}
	
}


//-------------------------------------------------------------------------------------
// Keyboard/Mouse Management
//-------------------------------------------------------------------------------------

void ResetPlayerInterface() {
	player.Interface |= INTER_LIFE_MANA;
	g_hudRoot.playerInterfaceFader.resetSlid();
	lSLID_VALUE = 0.f;
	SLID_START = g_platformTime.frameStart();
}

static ScriptResult combineEntities(Entity * source, Entity * target, bool peekOnly = false) {
	
	arx_assert(source != nullptr);

	if(target && arrowPreparation(*source, *target) != ArrowTreatment::None) {
		return prepareArrows(*source, *target, peekOnly);
	}

	if(target && (isNotesBook(source) || isNotesBook(target))) {
		return notesBookCombine(*source, *target, peekOnly);
	}

	if(portGameplay() && source->className() == "portable_apparatus"
	   && target && target->className() != "portable_apparatus") {
		std::swap(source, target);
	}

	if(portGameplay() && target && target->className() == "crusher") {
		const std::string_view plant = source->className();
		if(plant == "fern" || plant == "medicinal_herb" || plant == "waterlily"
		   || plant == "snow_drop" || plant == "morning_glory") std::swap(source, target);
	}

	ScriptParameters parameters(source->idString());
	
	parameters.setPeekOnly(peekOnly);
	
	if(boost::starts_with(source->className(), "keyring")) {
		
		for(std::string_view key : util::StableIndexedRange<const std::vector<std::string> &>(g_playerKeyring)) {
			parameters[0] = key;
			ScriptResult ret = SendIOScriptEvent(source, target, SM_COMBINE, parameters);
			if(ret == REFUSE || ret == DESTRUCTIVE) {
				return ret;
			}
		}
		
		return ACCEPT;
	}
	
	const EntityHandle handle = target ? target->index() : EntityHandle();
	const bool poisoning = portGameplay() && target && (target->className() == "arrows" || isCoatableBlade(*target))
	                       && source->className() == "potion_green"
	                       && player.m_skillFull.objectKnowledge >= 30.f;
	if(!peekOnly && poisoning && isCoatableBlade(*target)
	   && target->poisonous == arrowRules::poisonStrength(player.m_skillFull.objectKnowledge)
	   && (target->poisonous_count == 32767 || target->poisonous_count == -1)
	   && arrowCoating(*target).type == ArrowTreatment::None) {
		notification_add("system_blade_already_prepared");
		return ACCEPT;
	}
	const ScriptResult result = SendIOScriptEvent(source, target, SM_COMBINE, parameters);
	if(!peekOnly && poisoning && entities.get(handle) == target && target->poisonous > 0 && target->poisonous_count) {
		clearArrowCoating(*target);
	}
	return result;
}

void updateCombineFlagForEntity(Entity * source, Entity * target) {
	
	if(!target) {
		return;
	}
	
	if(source && combineEntities(source, target, /* peekOnly = */ true) == DESTRUCTIVE) {
		target->ioflags |= IO_CAN_COMBINE;
	} else {
		target->ioflags &= ~IO_CAN_COMBINE;
	}
	
}

static void updateCombineFlags(Entity * source) {
	g_playerInventoryHud.updateCombineFlags(source);
	g_secondaryInventoryHud.updateCombineFlags(source);
}

static bool isPlayerLookingAtEnemy() {
	
	if(FlyingOverIO) {
		// Looking directly at an enemy or ally
		return isEnemy(FlyingOverIO);
	}
	
	const float maxLookAtDistance = 500.f;
	const float maxFriendlyDistance = 300.f;
	const float maxLookAtAngle = glm::radians(45.f);
	const float maxNearByDistance = 300.f;
	
	float closestNPCInFrontDistance = std::numeric_limits<float>::max();
	Entity * closestNPCInFront = nullptr;
	bool isEnemyNearBy = false;
	
	for(Entity & npc : entities(IO_NPC)) {
		
		float distance = glm::distance(npc.pos, entities.player()->pos);
		if(npc == *entities.player() || distance > maxLookAtDistance) {
			continue;
		}
		
		// Determine the direction of the entity from the player
		Vec3f dir = glm::normalize(toXZ(npc.pos) - toXZ(player.pos));
		float cangle = glm::dot(dir, angleToVectorXZ(player.angle.getYaw()));
		
		if(cangle > glm::cos(maxLookAtAngle)) {
			if(distance <= closestNPCInFrontDistance) {
				closestNPCInFrontDistance = distance;
				closestNPCInFront = &npc;
			}
		} else if(distance <= maxNearByDistance && isEnemy(&npc)) {
			isEnemyNearBy = true;
		}
		
	}
	
	if(closestNPCInFront) {
		if(isEnemy(closestNPCInFront) || closestNPCInFrontDistance < maxFriendlyDistance) {
			// Enemy or ally in front
			return isEnemy(closestNPCInFront);
		}
	}
	
	// No ally in front - enemy near by?
	return isEnemyNearBy;
}

//-----------------------------------------------------------------------------
// Switches from/to combat Mode i=-1 for switching from actual configuration
// 2 to force Draw Weapon
// 1 to force Combat Mode On
// 0 to force Combat Mode Off
//-----------------------------------------------------------------------------
void ARX_INTERFACE_setCombatMode(ARX_INTERFACE_COMBAT_MODE i) {
	arx_assert(entities.player());
	arx_assert(arrowobj);
	
	if(i >= 1 && (player.Interface & INTER_COMBATMODE))
		return;

	if(i == COMBAT_MODE_OFF && !(player.Interface & INTER_COMBATMODE))
		return;

	if(player.Interface & INTER_COMBATMODE) {
		
		player.Interface &= ~INTER_COMBATMODE;
		player.Interface &= ~INTER_NO_STRIKE;
		
		ARX_EQUIPMENT_LaunchPlayerUnReadyWeapon();
		WeaponType weapontype = ARX_EQUIPMENT_GetPlayerWeaponType();
		if(weapontype == WEAPON_BOW) {
			EERIE_LINKEDOBJ_UnLinkObjectFromObject(entities.player()->obj, arrowobj.get());
		}
		
		player.doingmagic = 0;
		
	} else if(!entities.player()->animlayer[1].cur_anim
	          || entities.player()->animlayer[1].cur_anim == entities.player()->anims[ANIM_WAIT]) {
		
		g_playerBook.close();
		
		player.Interface |= INTER_COMBATMODE;
		
		if(i == 2) {
			player.Interface |= INTER_NO_STRIKE;
			if(config.input.mouseLookToggle) {
				TRUE_PLAYER_MOUSELOOK_ON = true;
				SLID_START = g_platformTime.frameStart();
			}
		}
		
		ARX_EQUIPMENT_LaunchPlayerReadyWeapon();
		player.doingmagic = 0;
		
	}
}

long CSEND = 0;
long MOVE_PRECEDENCE = 0;

extern PlatformInstant REQUEST_JUMP;
//-----------------------------------------------------------------------------
/*!
 * Console (owner decisions 19.10): with a chest or a corpse open, L + R + A takes all of it into the bag, as the pick
 * all button (each press of A once more; not from a shop nor a theft, which have no such button). L + R alone does
 * nothing: the first prepared spell is cast with ZR (the key of the first precast slot).
 */
static void manageDualTakeAllCombo() {
	
	if(!g_dualScreenLayout || (GInput->hasMenuButtons() ? !GInput->modifierActionPressed()
	                          : (!GInput->modifierAcceptPressed() || !GInput->modifierActionHeld()))) {
		return;
	}
	
	Entity * container = g_secondaryInventoryHud.container();
	if(container && !(container->ioflags & IO_SHOP) && container != ioSteal) {
		// What does not fit stays in the inventory, gold goes into the purse
		g_secondaryInventoryHud.takeAllItems();
	}
}

void ArxGame::managePlayerControls() {
	
	ARX_PROFILE_FUNC();
	
	// A double tap on the touch screen of the dual layout is a UI click, it does not talk to or open what is in the world
	if(eeMouseDoubleClick1() && !(player.Interface & INTER_COMBATMODE) && !player.doingmagic
	   && !g_secondaryInventoryHud.containsPos(uiMouse()) && !g_playerInventoryHud.containsPos(uiMouse())
	   && !g_cursorOverBook && eMouseState != MOUSE_IN_NOTE && !leftClickFromTouch()) {
		
		Entity * t = InterClick(DANAEMouse);

		// Dual screen: the second A/R press on an item in the crosshair puts it into the bag, it is no action on it
		if(t && !buttonPressTakesToBag(t)) {
			if(t->ioflags & IO_NPC) {
				if(t->script.valid) {
					if(t->_npcdata->lifePool.current > 0.f) {
						SendIOScriptEvent(entities.player(), t, SM_CHAT);
						DRAGGING = false;
					} else {
						if(t->inventory) {
							
							if((player.Interface & INTER_STEAL) && ioSteal && t != ioSteal) {
								SendIOScriptEvent(entities.player(), ioSteal, SM_STEAL, "off");
								player.Interface &= ~INTER_STEAL;
							}
							
							g_secondaryInventoryHud.open(t);
							
							if(player.Interface & INTER_INVENTORYALL) {
								ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
								g_playerInventoryHud.close();
							} else if(player.Interface & INTER_INVENTORY) {
								ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
							}
							
							if(g_secondaryInventoryHud.isOpen()) {
								bForceEscapeFreeLook = true;
								lOldTruePlayerMouseLook = !TRUE_PLAYER_MOUSELOOK_ON;
							}
							
						}
					}
				}
			} else {
				if(t->inventory) {
					
					if(player.Interface & INTER_STEAL) {
						if(ioSteal && t != ioSteal) {
							SendIOScriptEvent(entities.player(), ioSteal, SM_STEAL, "off");
							player.Interface &= ~INTER_STEAL;
						}
					}
					
					g_secondaryInventoryHud.open(t);
					
					if(player.Interface & INTER_INVENTORYALL) {
						ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
						g_playerInventoryHud.close();
					}
					
					if(g_secondaryInventoryHud.isOpen()) {
						bForceEscapeFreeLook = true;
						lOldTruePlayerMouseLook = !TRUE_PLAYER_MOUSELOOK_ON;
					}
					
				} else if(t->script.valid) {
					SendIOScriptEvent(entities.player(), t, SM_ACTION);
				}
				
				DRAGGING = false;
			}
		}
	}
	
	// Checks STEALTH Key Status.
	float MoveDiv;
	if(GInput->actionPressed(CONTROLS_CUST_STEALTHMODE)) {
		MoveDiv = 0.02f;
		player.m_currentMovement |= PLAYER_MOVE_STEALTH;
	} else {
		MoveDiv = 0.0333333f;
	}
	
	{
		long NOMOREMOVES = 0;
		float FD = 1.f;
		
		if(eyeball.isActive()) {
			FD = 18.f;
			Vec3f move = Vec3f();
			
			// Checks WALK_FORWARD Key Status.
			if(GInput->actionPressed(CONTROLS_CUST_WALKFORWARD)) {
				move += angleToVectorXZ(eyeball.getAngle().getYaw()) * 20.f * FD * 0.033f;
				NOMOREMOVES = 1;
			}
			
			// Checks WALK_BACKWARD Key Status.
			if(GInput->actionPressed(CONTROLS_CUST_WALKBACKWARD)) {
				move += angleToVectorXZ_180offset(eyeball.getAngle().getYaw()) * 20.f * FD * 0.033f;
				NOMOREMOVES = 1;
			}
			
			// Checks STRAFE_LEFT Key Status.
			if((GInput->actionPressed(CONTROLS_CUST_STRAFELEFT)
			    || (GInput->actionPressed(CONTROLS_CUST_STRAFE) && GInput->actionPressed(CONTROLS_CUST_TURNLEFT)))
			   && !NOMOREMOVES) {
				move += angleToVectorXZ(eyeball.getAngle().getYaw() + 90.f) * 10.f * FD * 0.033f;
				NOMOREMOVES = 1;
			}
			
			// Checks STRAFE_RIGHT Key Status.
			if((GInput->actionPressed(CONTROLS_CUST_STRAFERIGHT)
			    || (GInput->actionPressed(CONTROLS_CUST_STRAFE) && GInput->actionPressed(CONTROLS_CUST_TURNRIGHT)))
			   && !NOMOREMOVES) {
				move += angleToVectorXZ(eyeball.getAngle().getYaw() - 90.f) * 10.f * FD * 0.033f;
				NOMOREMOVES = 1;
			}
			
			IO_PHYSICS phys;
			phys.cyl.height = -110.f;
			phys.cyl.origin = eyeball.getPosition() + move + Vec3f(0.f, 70.f, 0.f);
			phys.cyl.radius = 45.f;

			Cylinder test = phys.cyl;
			
			bool npc = AttemptValidCylinderPos(test, nullptr, CFLAG_JUST_TEST | CFLAG_NPC);
			float val = CheckAnythingInCylinder(phys.cyl, entities.player(), CFLAG_NO_NPC_COLLIDE | CFLAG_JUST_TEST);
			
			if(val > -40.f) {
				if(val <= 70.f) {
					eyeball.move(Vec3f(0.f, val - 70.f, 0.f));
				}
				if(!npc) {
					MagicSightFader += g_platformTime.lastFrameDuration() / 200ms;
					if(MagicSightFader > 1.f)
						MagicSightFader = 1.f;
				}
				eyeball.move(move);
			}
		}
		
		if(g_gameTime.isPaused()) {
			FD = 40.f;
		}
		
		bool left = GInput->actionPressed(CONTROLS_CUST_STRAFELEFT);
		if(!left) {
			if(GInput->actionPressed(CONTROLS_CUST_STRAFE) && GInput->actionPressed(CONTROLS_CUST_TURNLEFT)) {
				left = true;
			}
		}
		
		bool right = GInput->actionPressed(CONTROLS_CUST_STRAFERIGHT);
		if(!right) {
			if(GInput->actionPressed(CONTROLS_CUST_STRAFE) && GInput->actionPressed(CONTROLS_CUST_TURNRIGHT)) {
				right = true;
			}
		}
		
		Vec3f tm(0.f);
		
		// Checks WALK_BACKWARD Key Status.
		if(GInput->actionPressed(CONTROLS_CUST_WALKBACKWARD) && !NOMOREMOVES) {
			
			player.m_strikeDirection = 3;
			float multi = 1;
			
			if(left || right) {
				multi = 0.8f;
			}
			
			multi = 5.f * FD * MoveDiv * multi;
			tm += angleToVectorXZ_180offset(player.angle.getYaw()) * multi;
			if(!USE_PLAYERCOLLISIONS) {
				float t = glm::radians(player.angle.getPitch());
				tm.y -= std::sin(t) * multi;
			}
			
			player.m_currentMovement |= PLAYER_MOVE_WALK_BACKWARD;
			if(GInput->actionNowPressed(CONTROLS_CUST_WALKBACKWARD)) {
				MOVE_PRECEDENCE = PLAYER_MOVE_WALK_BACKWARD;
			}
			
		} else if(MOVE_PRECEDENCE == PLAYER_MOVE_WALK_BACKWARD) {
			MOVE_PRECEDENCE = 0;
		}
		
		// Checks WALK_FORWARD Key Status.
		if(GInput->actionPressed(CONTROLS_CUST_WALKFORWARD) && !NOMOREMOVES) {
			
			player.m_strikeDirection = 2;
			
			float multi = 1;
			if(left || right) {
				multi = 0.8f;
			}
			multi = 10.f * FD * MoveDiv * multi;
			
			tm += angleToVectorXZ(player.angle.getYaw()) * multi;
			if(!USE_PLAYERCOLLISIONS) {
				float t = glm::radians(player.angle.getPitch());
				tm.y += std::sin(t) * multi;
			}
			
			player.m_currentMovement |= PLAYER_MOVE_WALK_FORWARD;
			if(GInput->actionNowPressed(CONTROLS_CUST_WALKFORWARD)) {
				MOVE_PRECEDENCE = PLAYER_MOVE_WALK_FORWARD;
			}
			
		} else if(MOVE_PRECEDENCE == PLAYER_MOVE_WALK_FORWARD) {
			MOVE_PRECEDENCE = 0;
		}
		
		// Checks STRAFE_LEFT Key Status.
		if(left && !NOMOREMOVES) {
			
			player.m_strikeDirection = 0;
			float multi = 6.f * FD * MoveDiv;
			tm += angleToVectorXZ(player.angle.getYaw() + 90.f) * multi;
			
			player.m_currentMovement |= PLAYER_MOVE_STRAFE_LEFT;
			if(GInput->actionNowPressed(CONTROLS_CUST_STRAFELEFT)) {
				MOVE_PRECEDENCE = PLAYER_MOVE_STRAFE_LEFT;
			}
			
		} else if(MOVE_PRECEDENCE == PLAYER_MOVE_STRAFE_LEFT) {
			MOVE_PRECEDENCE = 0;
		}
		
		// Checks STRAFE_RIGHT Key Status.
		if(right && !NOMOREMOVES) {
			
			player.m_strikeDirection = 1;
			float multi = 6.f * FD * MoveDiv;
			tm += angleToVectorXZ(player.angle.getYaw() - 90.f) * multi;
			
			player.m_currentMovement |= PLAYER_MOVE_STRAFE_RIGHT;
			if(GInput->actionNowPressed(CONTROLS_CUST_STRAFERIGHT)) {
				MOVE_PRECEDENCE = PLAYER_MOVE_STRAFE_RIGHT;
			}
			
		} else if(MOVE_PRECEDENCE == PLAYER_MOVE_STRAFE_RIGHT) {
			MOVE_PRECEDENCE = 0;
		}
		
		g_moveto = player.pos + tm;
	}
	
	// Checks CROUCH Key Status.
	if(GInput->actionNowPressed(CONTROLS_CUST_CROUCHTOGGLE)) {
		bGCroucheToggle = !bGCroucheToggle;
	}

	if(GInput->actionPressed(CONTROLS_CUST_CROUCH) || bGCroucheToggle) {
		player.m_currentMovement |= PLAYER_CROUCH;
	}

	if(GInput->actionNowPressed(CONTROLS_CUST_UNEQUIPWEAPON)) {
		ARX_EQUIPMENT_UnEquipPlayerWeapon();
	}

	// Can only lean outside of combat mode
	if(!(player.Interface & INTER_COMBATMODE)) {
		// Checks LEAN_LEFT Key Status.
		if(GInput->actionPressed(CONTROLS_CUST_LEANLEFT))
			player.m_currentMovement |= PLAYER_LEAN_LEFT;

		// Checks LEAN_RIGHT Key Status.
		if(GInput->actionPressed(CONTROLS_CUST_LEANRIGHT))
			player.m_currentMovement |= PLAYER_LEAN_RIGHT;
	}
	
	// Checks JUMP Key Status.
	if(player.jumpphase == NotJumping && GInput->actionNowPressed(CONTROLS_CUST_JUMP) && !player.levitate) {
		REQUEST_JUMP = g_platformTime.frameStart();
	}
	
	// MAGIC
	if(magicModeHeld()) {
		if(!(player.m_currentMovement & PLAYER_CROUCH) && !BLOCK_PLAYER_CONTROLS && ARXmenu.mode() == Mode_InGame) {
			if(!ARX_SOUND_IsPlaying(player.magic_ambient)) {
				player.magic_ambient = ARX_SOUND_PlaySFX_loop(g_snd.MAGIC_AMBIENT_LOOP, nullptr, 1.f);
			}
		}
	} else {
		ARX_SOUND_Stop(player.magic_ambient);
		player.magic_ambient = audio::SourcedSample();
		ARX_SOUND_Stop(player.magic_draw);
		player.magic_draw = audio::SourcedSample();
	}

	if(GInput->actionNowPressed(CONTROLS_CUST_DRINKPOTIONLIFE)) {
		useInventoryItemWithLowestDurability("potion_life");
	}

	if(GInput->actionNowPressed(CONTROLS_CUST_DRINKPOTIONMANA)) {
		useInventoryItemWithLowestDurability("potion_mana");
	}

	if(GInput->actionNowPressed(CONTROLS_CUST_DRINKPOTIONCURE)) {
		useInventoryItemWithLowestDurability("potion_purple");
	}

	if(GInput->actionNowPressed(CONTROLS_CUST_TORCH)) {
		if(Entity * torch = player.torch) {
			InventoryPos pos = locateInInventories(torch);
			torch->setOwner(nullptr);
			giveToPlayer(torch, pos);
		} else {
			useInventoryItemWithLowestDurability("torch");
		}
	}

	if(GInput->actionNowPressed(CONTROLS_CUST_MINIMAP)) {
		SHOW_INGAME_MINIMAP = !SHOW_INGAME_MINIMAP;
	}

	if(GInput->actionNowPressed(CONTROLS_CUST_PREVIOUS)) {
		if(eMouseState == MOUSE_IN_BOOK) {
			if(player.Interface & INTER_PLAYERBOOK) {
				g_playerBook.openPrevPage();
			}
		} else if(g_playerInventoryHud.containsPos(uiMouse())) {
			g_playerInventoryHud.previousBag();
		} else if(player.Interface & INTER_PLAYERBOOK) {
			g_playerBook.openPrevPage();
		} else {
			g_playerInventoryHud.previousBag();
		}
	}

	if(GInput->actionNowPressed(CONTROLS_CUST_NEXT)) {
		if(eMouseState == MOUSE_IN_BOOK) {
			if(player.Interface & INTER_PLAYERBOOK) {
				g_playerBook.openNextPage();
			}
		} else if(g_playerInventoryHud.containsPos(uiMouse())) {
			g_playerInventoryHud.nextBag();
		} else if(player.Interface & INTER_PLAYERBOOK) {
			g_playerBook.openNextPage();
		} else {
			g_playerInventoryHud.nextBag();
		}
	}
	
	if(GInput->actionNowPressed(CONTROLS_CUST_BOOKCHARSHEET)) {
		g_playerBook.openPage(BOOKMODE_STATS, true);
	}
	
	if(GInput->actionNowPressed(CONTROLS_CUST_BOOKSPELL) && player.rune_flags) {
		g_playerBook.openPage(BOOKMODE_SPELLS, true);
	}
	
	if(GInput->actionNowPressed(CONTROLS_CUST_BOOKMAP)) {
		g_playerBook.openPage(BOOKMODE_MINIMAP, true);
	}
	
	if(GInput->actionNowPressed(CONTROLS_CUST_BOOKQUEST)) {
		g_playerBook.openPage(BOOKMODE_QUESTS, true);
	}
	
	if(GInput->actionNowPressed(CONTROLS_CUST_CANCELCURSPELL)) {
		Spell * lastSpell = nullptr;
		for(Spell & spell : spells.byCaster(EntityHandle_Player)) {
			if(!spellicons[spell.m_type].m_hasDuration) {
				continue;
			}
			if(!lastSpell || lastSpell->m_timcreation < spell.m_timcreation) {
				lastSpell = &spell;
			}
		}
		if(lastSpell) {
			ARX_SOUND_PlaySFX(g_snd.MAGIC_FIZZLE);
			spells.endSpell(lastSpell);
		}
	}
	
	if(((player.Interface & INTER_COMBATMODE) && !player.isAiming()) || !player.doingmagic) {
		if(GInput->actionNowPressed(CONTROLS_CUST_PRECAST1)) {
			// Port additions (owner decision 20.10): ZR with no prepared spell draws the runes of the last spell cast in the
			// air, then casts it; ZR does nothing while the runes are drawn
			if(portGameplay() && (g_precast.empty() || ARX_SPELLS_Precast_IsRecasting())) {
				if(!(player.Interface & INTER_PLAYERBOOK) && !isInCinematic() && player.lifePool.current > 0.f) {
					ARX_SPELLS_Precast_RecastLast();
				}
			} else {
				ARX_SPELLS_Precast_Launch(PrecastHandle(0));
			}
		}
	
		if(GInput->actionNowPressed(CONTROLS_CUST_PRECAST2)) {
			ARX_SPELLS_Precast_Launch(PrecastHandle(1));
		}
	
		if(GInput->actionNowPressed(CONTROLS_CUST_PRECAST3)) {
			ARX_SPELLS_Precast_Launch(PrecastHandle(2));
		}
	}

	manageDualTakeAllCombo();

	// One switch per hold; a new hold advances backwards through the same history.
	static std::string s_cycleWeaponChange;
	if(!lChangeWeapon) s_cycleWeaponChange.clear();
	if(g_dualScreenLayout && GInput->modifierLongHeld() && !lChangeWeapon
	   && (player.Interface & INTER_COMBATMODE) && !player.doingmagic && !g_draggedEntity
	   && player.lifePool.current > 0.f && !isInCinematic()) {
		GInput->useModifier("previous weapon");
		if(Entity * previous = previousPlayerWeapon()) {
			pIOChangeWeapon = previous;
			lChangeWeapon = 2;
			s_cycleWeaponChange = previous->idString();
		}
	}

	// Console: L alone draws or stows the weapon when it is released (L held with another button is a combination)
	if(GInput->actionNowPressed(CONTROLS_CUST_WEAPON) || GInput->modifierTapped() || lChangeWeapon) {
		
		bool bGo = true;
		
		// Console: a weapon change of the scripts (a broken weapon swapped for another of the bag) waits for the bare
		// wait animation; should it never come, L would stay dead until the next level. Past a while it is given up.
		// Only frames with the player controls count (this function), capped as the frame time of the movement.
		static PlatformDuration s_changeWeaponWait = 0;
		if(lChangeWeapon != 1) {
			s_changeWeaponWait = 0;
		} else {
			s_changeWeaponWait += std::min(PlatformDuration(g_platformTime.lastFrameDuration()), PlatformDuration(100ms));
			if(g_dualScreenLayout && s_changeWeaponWait > 3s) {
				LogInfo << "Weapon change given up after 3 s without the wait animation";
				lChangeWeapon = 0;
				pIOChangeWeapon = nullptr;
				s_changeWeaponWait = 0;
				if(!GInput->modifierTapped()) {
					// Given up, not done: the combat mode does not toggle by itself
					bGo = false;
				}
			}
		}
		
		if(lChangeWeapon > 0) {
			if(lChangeWeapon == 2) {
				lChangeWeapon--;
			} else {
				if(!entities.player()->animlayer[1].cur_anim ||
					entities.player()->animlayer[1].cur_anim == entities.player()->anims[ANIM_WAIT])
				{
					lChangeWeapon--;
					if(pIOChangeWeapon) {
						if(!s_cycleWeaponChange.empty()) {
							Entity * previous = entities.getById(s_cycleWeaponChange);
							if(previous && previous == pIOChangeWeapon && IsInPlayerInventory(previous)) {
								usePreviousPlayerWeapon(*previous);
							}
							s_cycleWeaponChange.clear();
						} else {
							SendIOScriptEvent(entities.player(), pIOChangeWeapon, SM_INVENTORYUSE);
						}
						pIOChangeWeapon = nullptr;
					}
				} else {
					bGo = false;
				}
			}
		}
		
		if(GInput->modifierTapped()) {
			if(!bGo) {
				LogInfo << "L ignored: a weapon change is in progress";
			} else {
				LogInfo << "L: " << ((player.Interface & INTER_COMBATMODE) ? "stow" : "draw") << " the weapon";
			}
		}
		
		if(bGo) {
			if(player.Interface & INTER_COMBATMODE) {
				ARX_INTERFACE_setCombatMode(COMBAT_MODE_OFF);
				SPECIAL_DRAW_WEAPON = 0;
				if(config.input.mouseLookToggle) {
					TRUE_PLAYER_MOUSELOOK_ON = MEMO_PLAYER_MOUSELOOK_ON;
				}
			} else {
				MEMO_PLAYER_MOUSELOOK_ON = TRUE_PLAYER_MOUSELOOK_ON;
				SPECIAL_DRAW_WEAPON = 1;
				TRUE_PLAYER_MOUSELOOK_ON = true;
				SLID_START = g_platformTime.frameStart();
				ARX_INTERFACE_setCombatMode(COMBAT_MODE_DRAW_WEAPON);
			}
		}
	}
	
	if(bForceEscapeFreeLook) {
		// Dual screen: a chest or a theft opens on the touch screen, the look mode of the top screen stays
		if(!g_dualScreenLayout) {
			TRUE_PLAYER_MOUSELOOK_ON = false;
		}
		if(!GInput->actionPressed(CONTROLS_CUST_FREELOOK)) {
			bForceEscapeFreeLook = false;
		}
	} else {
		if(eMouseState != MOUSE_IN_INVENTORY_ICON) {
			if(!config.input.mouseLookToggle) {
				if(GInput->actionPressed(CONTROLS_CUST_FREELOOK)) {
					if(!TRUE_PLAYER_MOUSELOOK_ON) {
						TRUE_PLAYER_MOUSELOOK_ON = true;
						SLID_START = g_platformTime.frameStart();
					}
				} else {
					TRUE_PLAYER_MOUSELOOK_ON = false;
				}
			} else {
				if(GInput->actionNowPressed(CONTROLS_CUST_FREELOOK)) {
					if(!TRUE_PLAYER_MOUSELOOK_ON) {
						// Dual screen: the book stays open on the touch screen while the top screen looks around
						if(!g_dualScreenLayout) {
							g_playerBook.close();
						}
						TRUE_PLAYER_MOUSELOOK_ON = true;
						SLID_START = g_platformTime.frameStart();
					} else {
						TRUE_PLAYER_MOUSELOOK_ON = false;

						if(player.Interface & INTER_COMBATMODE)
							ARX_INTERFACE_setCombatMode(COMBAT_MODE_OFF);
					}
				}
			}
		}
	}

	if((player.Interface & INTER_COMBATMODE) && GInput->actionNowReleased(CONTROLS_CUST_FREELOOK)) {
		ARX_INTERFACE_setCombatMode(COMBAT_MODE_OFF);
	}

	#if ARX_HAVE_3DS
	// Owner decision (19.10): on the 3DS the look mode is always on, there is no cursor mode (the touch screen is the
	// cursor) and no button for it, L draws the weapon. Only drawing runes suspends it (doingmagic 2, Spells.cpp brings
	// it back when the stroke ends). Whatever else ends it would leave no way back, so it comes back here, before the
	// rest of this function uses it: putting away with L a weapon readied without L (the automatic ready weapon on an
	// enemy leaves MEMO_PLAYER_MOUSELOOK_ON false) or while the look was suspended. Using an item with
	// auto_ready_weapon set to always (manageKeyMouse, earlier in the frame) still leaves one frame without the look.
	if(g_dualScreenLayout && !TRUE_PLAYER_MOUSELOOK_ON && player.doingmagic != 2) {
		TRUE_PLAYER_MOUSELOOK_ON = true;
		SLID_START = g_platformTime.frameStart();
	}
	#endif

	// Checks INVENTORY Key Status.
	if(GInput->actionNowPressed(CONTROLS_CUST_INVENTORY)) {
		
		if(player.Interface & INTER_COMBATMODE) {
			ARX_INTERFACE_setCombatMode(COMBAT_MODE_OFF);
		}
		
		bInverseInventory = !bInverseInventory;
		lOldTruePlayerMouseLook = TRUE_PLAYER_MOUSELOOK_ON;
		
		if(!config.input.mouseLookToggle) {
			bForceEscapeFreeLook = true;
		}
		
	}
	
	// Checks BOOK Key Status.
	if(GInput->actionNowPressed(CONTROLS_CUST_BOOK))
		g_playerBook.toggle();

	// Dual screen: the book replaces the bag on the bottom screen, so an open book closes the bag
	if(g_dualScreenLayout && (player.Interface & INTER_PLAYERBOOK) && !g_playerInventoryHud.isClosing()) {
		if(player.Interface & INTER_INVENTORY) {
			InventoryOpenClose(2);
		} else if(player.Interface & INTER_INVENTORYALL) {
			g_playerInventoryHud.close();
		}
	}

	// Check For Combat Mode ON/OFF
	if(   eeMousePressed1()
	   && !(player.Interface & INTER_COMBATMODE)
	   && !g_cursorOverBook
	   && !cursorIsSpecial()
	   && PLAYER_MOUSELOOK_ON
	   && !g_draggedEntity
	   && !g_secondaryInventoryHud.containsPos(uiMouse())
	   && !g_playerInventoryHud.containsPos(uiMouse())
	   && leftClickStrikes() // a tap on the touch screen of the dual layout is a UI click, A on the console no strike
	   && (config.input.autoReadyWeapon == AlwaysAutoReadyWeapon
	       || (config.input.autoReadyWeapon == AutoReadyWeaponNearEnemies && isPlayerLookingAtEnemy()))) {
		if(eeMouseDown1()) {
			COMBAT_MODE_ON_START_TIME = g_platformTime.frameStart();
		} else {
			if(g_platformTime.frameStart() - COMBAT_MODE_ON_START_TIME > 10ms) {
				ARX_INTERFACE_setCombatMode(COMBAT_MODE_ON);
			}
		}
	}
	
	if(lOldTruePlayerMouseLook != TRUE_PLAYER_MOUSELOOK_ON) {
		bInverseInventory = false;
		if(TRUE_PLAYER_MOUSELOOK_ON) {
			if(!CSEND) {
				CSEND = 1;
				SendIOScriptEvent(nullptr, entities.player(), SM_EXPLORATIONMODE);
			}
		}
	} else {
		if(CSEND) {
			CSEND = 0;
			SendIOScriptEvent(nullptr, entities.player(), SM_CURSORMODE);
		}
	}
	
	static PlayerInterfaceFlags lOldInterfaceTemp = 0;

	if(g_dualScreenLayout) {

		// Dual screen: the bag is the default panel of the touch screen in both look modes, the look mode does not
		// close it and the bag does not switch the look mode (only its key does, none on the 3DS; owner decision). Only
		// the book and a note replace the bag (a cutscene hides it with the rest of the HUD), it comes back after them.
		bInverseInventory = false;
		bRenderInCursorMode = !TRUE_PLAYER_MOUSELOOK_ON;

		if(TRUE_PLAYER_MOUSELOOK_ON) {
			g_hudRoot.mecanismIcon.reset();
		}

		if(!MAGICMODE && !(player.Interface & INTER_PLAYERBOOK) && !g_note.isOpen()) {
			if(lOldInterface) {
				player.Interface |= lOldInterface;
				player.Interface &= ~INTER_INVENTORY;
			} else {
				InventoryOpenClose(1);
			}
		}

		if(bRenderInCursorMode) {
			spells.endByCaster(EntityHandle_Player, SPELL_FLYING_EYE);
		}

	} else if(TRUE_PLAYER_MOUSELOOK_ON) {
		if(bInverseInventory) {
			
			bRenderInCursorMode = true;
			
			if(!MAGICMODE) {
				InventoryOpenClose(1);
			}
			
		} else {
			if(!g_playerInventoryHud.isClosing()) {
				
				g_hudRoot.mecanismIcon.reset();
				
				if(player.Interface & INTER_INVENTORYALL) {
					ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
					g_playerInventoryHud.close();
					lOldInterfaceTemp = INTER_INVENTORYALL;
				}
				
				bRenderInCursorMode = false;
				InventoryOpenClose(2);
				
				if(player.Interface & INTER_INVENTORY) {
					g_secondaryInventoryHud.close();
				}
				
				if(config.input.mouseLookToggle) {
					TRUE_PLAYER_MOUSELOOK_ON = true;
					SLID_START = g_platformTime.frameStart();
				}
				
			}
		}
	} else {
		if(bInverseInventory) {
			if(!g_playerInventoryHud.isClosing()) {
				
				bRenderInCursorMode = false;
				
				InventoryOpenClose(2);
				
				if(player.Interface & INTER_INVENTORY) {
					g_secondaryInventoryHud.close();
				}
				
				if(config.input.mouseLookToggle) {
					TRUE_PLAYER_MOUSELOOK_ON = true;
					SLID_START = g_platformTime.frameStart();
				}
				
			}
		} else {
			
			bRenderInCursorMode = true;

			if(!MAGICMODE) {
				if(lOldInterfaceTemp) {
					lOldInterface = lOldInterfaceTemp;
					lOldInterfaceTemp = 0;
					ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
				}
				if(lOldInterface) {
					player.Interface |= lOldInterface;
					player.Interface &= ~INTER_INVENTORY;
				} else {
					InventoryOpenClose(1);
				}
			}
			
		}
		
		if(bRenderInCursorMode) {
			spells.endByCaster(EntityHandle_Player, SPELL_FLYING_EYE);
		}
	}
}

void ARX_INTERFACE_Reset()
{
	g_hudRoot.playerInterfaceFader.reset();
	g_hudRoot.playerInterfaceFader.resetSlid();
	BLOCK_PLAYER_CONTROLS = false;
	cinematicBorder.reset();
	cinematicBorder.CINEMA_DECAL = 0;
	g_hudRoot.quickSaveIconGui.hide();
}


void ArxGame::manageKeyMouse() {
	arx_assert(entities.player());
	
	if(ARXmenu.mode() == Mode_InGame) {
		Entity * pIO = nullptr;

		if(!BLOCK_PLAYER_CONTROLS) {
			if(TRUE_PLAYER_MOUSELOOK_ON
			   && !(player.Interface & INTER_COMBATMODE)
			   && eMouseState != MOUSE_IN_NOTE
			) {
				Vec2s poss = MemoMouse;

				// mode systemshock
				if(config.input.mouseLookToggle && config.input.autoReadyWeapon != AlwaysAutoReadyWeapon) {
					
					DANAEMouse = sceneViewportRect().center();
					
					pIO = FlyingOverObject(DANAEMouse);
					if(pIO) {
						FlyingOverIO = pIO;
						MemoMouse = DANAEMouse;
					}
				} else {
					pIO = FlyingOverObject(poss);
				}
			} else {
				pIO = FlyingOverObject(DANAEMouse);
			}
		}
		
		if(pIO && g_cursorOverBook && isEquippedByPlayer(pIO)) {
			FlyingOverIO = pIO;
		}
		
		if(pIO
		   && (pIO->gameFlags & GFLAG_INTERACTIVITY)
		   && !g_cursorOverBook
		   && eMouseState != MOUSE_IN_NOTE
		) {
			if(   eeMouseUp2()
			   && STARTED_ACTION_ON_IO == pIO
			   // Dual screen: A is also the use key, its release that puts the item into the bag does not use it
			   && !buttonClickTakesToBag(pIO)
			) {
				if(pIO->ioflags & IO_ITEM) {
					FlyingOverIO = pIO;
					COMBINE = nullptr;

					if(!g_draggedEntity) {
						
						bool bOk = true;
						Entity * container = locateInInventories(FlyingOverIO).container;
						if(container && (container->ioflags & IO_SHOP)) {
							// Cannot use items in shop inventories
							bOk = false;
						}
						
						if(isPlayerPuttingAwayWeapon()) {
							bOk = false;
						}
						
						if(bOk && (itemStackSize(*FlyingOverIO) > 1 || FlyingOverIO->_itemdata->count <= 1)) {
							SendIOScriptEvent(entities.player(), FlyingOverIO, SM_INVENTORYUSE);
							if(config.input.autoReadyWeapon == AlwaysAutoReadyWeapon || !config.input.mouseLookToggle) {
								TRUE_PLAYER_MOUSELOOK_ON = false;
							}
						}
						
					}
					
					if(config.input.autoReadyWeapon != AlwaysAutoReadyWeapon && config.input.mouseLookToggle) {
						EERIEMouseButton &= ~2;
					}
				}
			} else {
				if(eeMouseDown2()) {
					STARTED_ACTION_ON_IO = FlyingOverIO;
				}
			}
		}
		
		if((eMouseState == MOUSE_IN_WORLD ||
		    (eMouseState == MOUSE_IN_BOOK &&
		     (!g_cursorOverBook || g_playerBook.currentPage() == BOOKMODE_MINIMAP))) &&
		   !config.input.mouseLookToggle &&
		   TRUE_PLAYER_MOUSELOOK_ON &&
		   !(EERIEMouseButton & 2) &&
		   !SPECIAL_DRAW_WEAPON &&
		   !GInput->actionPressed(CONTROLS_CUST_FREELOOK)) {
			TRUE_PLAYER_MOUSELOOK_ON = false;
		}
		
		PLAYER_MOUSELOOK_ON = TRUE_PLAYER_MOUSELOOK_ON;
		
		if(player.doingmagic == 2 && config.input.mouseLookToggle)
			PLAYER_MOUSELOOK_ON = false;
	}

	if(ARXmenu.mode() != Mode_InGame) {
		PLAYER_MOUSELOOK_ON = false;
	}
	
	// Checks For MouseGrabbing/Restoration after Grab
	bool bRestoreCoordMouse = true;
	
	static bool LAST_PLAYER_MOUSELOOK_ON = false;
	bool mouselook = PLAYER_MOUSELOOK_ON && !BLOCK_PLAYER_CONTROLS && !isInCinematic();
	if(mouselook && !LAST_PLAYER_MOUSELOOK_ON) {
		
		MemoMouse = DANAEMouse;
		GInput->setMouseMode(Mouse::Relative);
		
	} else if(!mouselook && LAST_PLAYER_MOUSELOOK_ON) {
		
		GInput->setMouseMode(Mouse::Absolute);
		DANAEMouse = MemoMouse;
		
		if(mainApp->getWindow()->isFullScreen()) {
			GInput->setMousePosAbs(DANAEMouse);
		}
		
		bRestoreCoordMouse = false;
	}
	
	LAST_PLAYER_MOUSELOOK_ON = mouselook;
	PLAYER_ROTATION = 0;

	Vec2f rotation = GInput->getRelativeMouseMovement();
	
	// Console: turning and tilting the console aims while the bow is drawn or the strike button (R) is held, for
	// fine aiming of the crosshair at objects, on top of the C-Stick (zero elsewhere)
	const Vec2f gyroRotation = bowGyroLook(mouselook && ARXmenu.mode() == Mode_InGame && !eyeball.isActive()
	                                       && (isPlayerBowDrawn() || GInput->strikeButtonHeld()));
	
	ARX_Menu_Manage();
	
	if(bRestoreCoordMouse) {
		DANAEMouse = GInput->getMousePosition();
	}
	
	// Player/Eyeball Freelook Management
	if(!BLOCK_PLAYER_CONTROLS) {
		
		bool bKeySpecialMove = false;
		
		struct PushTime {
			PlatformInstant turnLeft;
			PlatformInstant turnRight;
			PlatformInstant lookUp;
			PlatformInstant lookDown;
		};
		
		static PushTime pushTime = { 0, 0, 0, 0 };
		
		if(!GInput->actionPressed(CONTROLS_CUST_STRAFE)) {
			const PlatformInstant now = g_platformTime.frameStart();
			if(GInput->actionPressed(CONTROLS_CUST_TURNLEFT)) {
				if(pushTime.turnLeft == 0) {
					pushTime.turnLeft = now;
				}
				bKeySpecialMove = true;
			} else {
				pushTime.turnLeft = 0;
			}
			if(GInput->actionPressed(CONTROLS_CUST_TURNRIGHT)) {
				if(pushTime.turnRight == 0) {
					pushTime.turnRight = now;
				}
				bKeySpecialMove = true;
			} else {
				pushTime.turnRight = 0;
			}
		}
		
		if(USE_PLAYERCOLLISIONS) {
			const PlatformInstant now = g_platformTime.frameStart();
			if(GInput->actionPressed(CONTROLS_CUST_LOOKUP)) {
				if(pushTime.lookUp == 0) {
					pushTime.lookUp = now;
				}
				bKeySpecialMove = true;
			} else {
				pushTime.lookUp = 0;
			}
			if(GInput->actionPressed(CONTROLS_CUST_LOOKDOWN)) {
				if(pushTime.lookDown == 0) {
					pushTime.lookDown = now;
				}
				bKeySpecialMove = true;
			} else {
				pushTime.lookDown = 0;
			}
		}
		
		if(bKeySpecialMove) {
			
			rotation = Vec2f(0.f);
			
			if(pushTime.turnLeft != 0 || pushTime.turnRight != 0) {
				rotation.x = (pushTime.turnLeft < pushTime.turnRight) ? 1.f : -1.f;
			}
			
			if(pushTime.lookUp != 0 || pushTime.lookDown != 0) {
				rotation.y = (pushTime.lookUp < pushTime.lookDown) ? 1.f : -1.f;
			}

			// The 3DS has no turn keys: the D-Pad is the button cursor (owner decision 19.10), the C-Stick looks
			// TODO use a separate sensitivity setting for this?
			rotation *= (float(config.input.mouseSensitivity) + 1.f) * 0.02f;
			rotation *= toMsf(g_platformTime.lastFrameDuration());
			
		} else if(config.input.borderTurning) {
			
			// Turn the player if the cursor is close to the edges
			
			bool dragging = GInput->getMouseButtonRepeat(Mouse::Button_0);
			
			static bool mouseInBorder = false;
			static PlatformInstant mouseInBorderTime = 0;
			
			if(!bRenderInCursorMode || (!dragging && !GInput->isMouseInWindow())) {
				mouseInBorder = false;
			} else {
				
				int borderSize = 10;
				PlatformDuration borderDelay = 100ms;
				if(!dragging && !mainApp->getWindow()->isFullScreen()) {
					borderSize = 50;
					borderDelay = 200ms;
				}
				
				const Rect sceneRect = sceneViewportRect();
				int distLeft = DANAEMouse.x - sceneRect.left;
				int distRight = sceneRect.right - DANAEMouse.x;
				int distTop = DANAEMouse.y - sceneRect.top;
				int distBottom = sceneRect.bottom - DANAEMouse.y;
				if(g_dualScreenLayout && !sceneRect.contains(Vec2i(DANAEMouse))) {
					// The pointer is on the bottom screen, the 3D view does not turn
					distLeft = distRight = distTop = distBottom = 10000;
				}
				
				if(g_secondaryInventoryHud.containsPos(uiMouse())
				   || g_playerInventoryHud.containsPos(uiMouse())
				   || (!dragging && distBottom < sceneRect.height() / 4 && distRight <= borderSize)
				   || (!dragging && distTop <= 4 * borderSize && distRight <= 4 * borderSize)) {
					borderSize = 2;
					borderDelay = 600ms;
				}
				
				rotation = Vec2f(0.f);
				
				if(distLeft < borderSize) {
					rotation.x -= 1.f - float(distLeft) / float(borderSize);
				}
				
				if(distRight < borderSize) {
					rotation.x += 1.f - float(distRight) / float(borderSize);
				}
				
				if(distTop < borderSize) {
					rotation.y -= 1.f - float(distTop) / float(borderSize);
				}
				
				if(distBottom < borderSize) {
					rotation.y += 1.f - float(distBottom) / float(borderSize);
				}
				
				// TODO use a separate sensitivity setting for this?
				rotation *= (float(config.input.mouseSensitivity) + 1.f) * 0.02f;
				rotation *= toMsf(g_platformTime.lastFrameDuration());
				
				if(distLeft >= 3 * borderSize && distRight >= 3 * borderSize
				   && distTop >= 3 * borderSize && distBottom >= 3 * borderSize) {
					mouseInBorder = false;
				} else if(!mouseInBorder) {
					mouseInBorderTime = g_platformTime.frameStart();
					mouseInBorder = true;
				}
				
				if(borderDelay > 0 && g_platformTime.frameStart() - mouseInBorderTime < borderDelay) {
					rotation = Vec2f(0.f);
				} else {
					bKeySpecialMove = true;
				}
				
			}
		}

		if(GInput->actionPressed(CONTROLS_CUST_CENTERVIEW)) {
			eyeball.centerView();
			player.desiredangle.setPitch(0);
			player.angle.setPitch(0);
			player.desiredangle.setRoll(0);
			player.angle.setRoll(0);
		}
		
		rotation += gyroRotation;
		
		if(PLAYER_MOUSELOOK_ON || bKeySpecialMove) {

			if(eyeball.isActive()) {
				float eyePitch = eyeball.getAngle().getPitch();
				if(   ((eyePitch < 70.f)  && (eyePitch + rotation.y < 70.f))
				   || ((eyePitch > 300.f) && (eyePitch + rotation.y > 300.f)))
					eyeball.turn(Anglef(rotation.y, 0.f, 0.f));
				
				eyeball.turn(Anglef(0.f, -rotation.x, 0.f));
			} else if(ARXmenu.mode() != Mode_CharacterCreation) {

				float iangle = player.angle.getPitch();

				player.desiredangle.setPitch(MAKEANGLE(iangle + rotation.y));

				if(player.desiredangle.getPitch() >= 74.9f && player.desiredangle.getPitch() <= 301.f) {
					if(iangle < 75.f)
						player.desiredangle.setPitch(74.9f);
					else
						player.desiredangle.setPitch(301.f);
				}

				if(glm::abs(rotation.y) > 2.f)
					entities.player()->animBlend.lastanimtime = 0;

				if(rotation.x != 0.f)
					player.m_currentMovement |= PLAYER_ROTATE;
				
				PLAYER_ROTATION = std::chrono::microseconds(s64(rotation.x * 5.f * 1000.f));
				
				player.desiredangle.setYaw(player.angle.getYaw());
				player.desiredangle.setYaw(MAKEANGLE(player.desiredangle.getYaw() - rotation.x));
			}
		}
	}
	
	manageEntityDescription();
}

//! Show the crypt chicken's reward weapons with their current combat properties.
static void describeCryptWeapon(std::ostream & ss, const Entity & item) {
	if(!portGameplay() || !(item.ioflags & IO_ITEM) || !item._itemdata->equipitem
	   || (item.className() != "bow_mx" && item.className() != "sword_mx")) return;
	const IO_EQUIPITEM & equip = *item._itemdata->equipitem;
	ss << std::defaultfloat << std::setprecision(3);
	auto value = [&](std::string_view key, std::string_view fallback, float amount, bool percent = false) {
		if(amount <= 0.f || !std::isfinite(amount)) return;
		ss << "; " << getLocalised(key, fallback) << " " << amount;
		if(percent) ss << "%";
	};
	const auto & damage = equip.elements[IO_EQUIPITEM_ELEMENT_Damages];
	value("description_weapon_base_damage", "Base damage:", damage.value, damage.flags.has(IO_ELEMENT_FLAG_PERCENT));
	for(const auto & [type, key] : {
		std::pair{IO_EQUIPITEM_ELEMENT_Armor_Class, "system_book_mod_armor"},
		std::pair{IO_EQUIPITEM_ELEMENT_STRENGTH, "system_book_mod_strength"},
		std::pair{IO_EQUIPITEM_ELEMENT_DEXTERITY, "system_book_mod_dexterity"}
	}) {
		const auto & element = equip.elements[type];
		if(element.value != 0.f && std::isfinite(element.value)) {
			ss << "; " << getLocalised(key) << " " << std::showpos << element.value << std::noshowpos;
			if(element.flags.has(IO_ELEMENT_FLAG_PERCENT)) ss << "%";
		}
	}
	if((item.type_flags & OBJECT_TYPE_BOW) && (item.ioflags & IO_FIERY)) {
		value("description_weapon_fire_base", "Fire explosion, base damage:", FieryArrowBaseDamage);
	}
	// Combat uses the first slot of each special type, rather than adding duplicates.
	bool drainShown = false, paralysisShown = false;
	for(int i = IO_EQUIPITEM_ELEMENT_SPECIAL_1; i <= IO_EQUIPITEM_ELEMENT_SPECIAL_4; ++i) {
		const auto & element = equip.elements[i];
		if(element.special == IO_SPECIAL_ELEM_DRAIN_LIFE && !drainShown) {
			value("description_weapon_life_gain", "HP restored per hit: up to", element.value);
			drainShown = true;
		} else if(element.special == IO_SPECIAL_ELEM_PARALYZE && !paralysisShown) {
			value("description_weapon_paralysis", "Paralysis, seconds: up to", element.value * 0.001f);
			paralysisShown = true;
		}
	}
}

//! The description of an entity as the pointer shows it: name, weapon properties, poison, durability
static std::string entityDescription(Entity & entity) {
	
	std::stringstream ss;
	
	if(entity.ioflags & IO_GOLD) {
		ss << entity._itemdata->price << " ";
	}
	
	ss << getLocalised(entity.locname);
	describeCryptWeapon(ss, entity);
	ss << describeArrowCoating(entity);
	
	if(entity.poisonous > 0 && entity.poisonous_count != 0) {
		ss << " (" << getLocalised("description_poisoned") << " " << entity.poisonous;
		// A quiver also shows how many of its arrows are poisoned: the poisoned shots left, at most its arrows
		if(entity.className() == "arrows" && entity.poisonous_count > 0) {
			const int poisoned = std::min(int(entity.poisonous_count), int(entity.durability));
			ss << ", " << getLocalised("description_poisoned_arrows", "poisoned arrows") << " " << poisoned;
		}
		ss << ")";
	}
	
	if((entity.ioflags & IO_ITEM) && !entity.isInvulnerable()) {
		ss << " " << getLocalised("description_durability") << " "
		   << std::fixed << std::setw(3) << std::setprecision(0) << entity.durability << "/" << entity.max_durability;
	}
	
	return ss.str();
}

/*!
 * Dual screen (owner decision 20.10): the health of a living NPC next to its name under the pointer, in percent of its
 * maximum life, or -1 for no percent (not an NPC, dead, invulnerable)
 */
static int dualNpcHealthPercent(const Entity & entity) {
	
	if(!(entity.ioflags & IO_NPC) || !entity._npcdata || IsDeadNPC(entity)
	   || (entity.ioflags & IO_INVULNERABILITY) || entity._npcdata->lifePool.max <= 0.f) {
		return -1;
	}
	
	const float ratio = entity._npcdata->lifePool.current / entity._npcdata->lifePool.max;
	return glm::clamp(int(std::lround(ratio * 100.f)), 0, 100);
}

//! Colour of the health percent of dualNpcHealthPercent: green above 66, yellow above 33, red below
static Color dualHealthColor(int percent) {
	if(percent > 66) {
		return Color(96, 216, 96);
	}
	if(percent > 33) {
		return Color(232, 216, 64);
	}
	return Color(232, 72, 56);
}

namespace {

//! An effect icon of the NPC label, in canvas coordinates
struct DualLabelIcon {
	Rectf rect;
	TextureContainer * tc = nullptr;
	bool harmful = false;
};

//! The effect icons of the label of the NPC under the pointer, drawn by drawDualNpcLabelIcons until expiry
std::vector<DualLabelIcon> g_dualLabelIcons;
PlatformInstant g_dualLabelIconsExpiry = 0;

//! The spells acting on an NPC that the label shows, harmful ones first
const std::pair<SpellType, bool> g_dualLabelSpells[] = {
	{ SPELL_PARALYSE, true }, { SPELL_MASS_PARALYSE, true }, { SPELL_SLOW_DOWN, true }, { SPELL_CURSE, true },
	{ SPELL_CONFUSE, true }, { SPELL_LOWER_ARMOR, true }, { SPELL_INCINERATE, true }, { SPELL_MASS_INCINERATE, true },
	{ SPELL_SPEED, false }, { SPELL_BLESS, false }, { SPELL_ARMOR, false }, { SPELL_FIRE_PROTECTION, false },
	{ SPELL_COLD_PROTECTION, false }, { SPELL_LEVITATE, false }, { SPELL_INVISIBILITY, false },
};

} // anonymous namespace

/*!
 * Dual screen (owner decisions 20.10): the label of a living NPC under the pointer is its name, its health in percent
 * coloured by health (not for an invulnerable NPC) and the icons of its effects: poison (the icon of the poison
 * projectile spell) and the spells acting on it (spellicons, the icons of the book and of the active spells of the HUD),
 * with a red bar under the harmful ones and a blue one under the others. The pieces wrap to the next line rather than
 * leave the text area; a name too long for one line wraps on its own and the rest goes under it.
 */
//! Dual screen: dualLabelExtra in small grey letters (or of this colour) at x on the first line of the label, or under
//! it if it does not fit; returns the x after it
static int addDualLabelExtra(std::string extra, const Rect & area, int x, PlatformDuration duration,
                             Color color = Color(160, 160, 160)) {
	
	if(extra.empty()) {
		return x;
	}
	
	Font * font = hFontControls;
	Rect rect = area;
	if(x != area.left) {
		x += hFontInGame->getTextSize(" ").advance();
	}
	if(x != area.left && x + font->getTextSize(extra).width() > area.right) {
		x = area.left;
		rect.top += hFontInGame->getLineHeight();
	} else {
		// On the line of the name, at its baseline
		rect.top += std::max(0, hFontInGame->getLineHeight() - font->getLineHeight());
	}
	rect.left = x;
	const int end = x + font->getTextSize(extra).advance();
	pTextManage->AddText(font, std::move(extra), rect, color, duration);
	return end;
}

/*!
 * Dual screen (owner decision 21.10, decisions/0029-respawn.md): the strength factor k the respawn scaling gave the
 * NPC (a multiplication sign and "1.8", respawnStrengthOf), empty if it has none; white below 1.3, yellow below 2, red from 2.
 */
static std::string dualStrengthText(const Entity & npc, Color & color) {
	const float strength = respawnStrengthOf(npc);
	if(strength <= 0.f) {
		return { };
	}
	char text[16];
	std::snprintf(text, sizeof(text), "\xC3\x97%.1f", double(strength));
	color = strength < 1.3f ? Color(255, 255, 255) : (strength < 2.f ? Color(255, 220, 60) : Color(255, 70, 50));
	return text;
}

static void addDualNpcLabel(const Entity & npc, std::string name, const Rect & area, Color nameColor,
                            PlatformDuration duration) {
	
	Font * font = hFontInGame;
	const int lineHeight = font->getLineHeight();
	
	const int percent = dualNpcHealthPercent(npc);
	std::string health = (percent >= 0) ? std::to_string(percent) + "%" : std::string();
	
	Vec2i pos = area.topLeft();
	if(font->getTextSize(health.empty() ? name : name + " " + health).width() <= area.width()) {
		if(!health.empty()) {
			name += " ";
			Rect healthRect = area;
			healthRect.left += font->getTextSize(name).advance();
			pos.x = healthRect.left + font->getTextSize(health).advance();
			pTextManage->AddText(font, std::move(health), healthRect, dualHealthColor(percent), duration);
		} else {
			pos.x += font->getTextSize(name).advance();
		}
		pTextManage->AddText(font, std::move(name), area, nameColor, duration);
		Color strengthColor;
		std::string strength = dualStrengthText(npc, strengthColor);
		pos.x = addDualLabelExtra(std::move(strength), area, pos.x, duration, strengthColor);
	} else {
		if(!health.empty()) {
			name += " " + health;
		}
		Color strengthColor;
		const std::string strength = dualStrengthText(npc, strengthColor);
		if(!strength.empty()) {
			name += " " + strength;
		}
		pos.y += s32(ARX_UNICODE_TextHeightInRect(font, name, float(area.width())));
		pTextManage->AddText(font, std::move(name), area, nameColor, duration);
	}
	
	std::vector<std::pair<TextureContainer *, bool>> effects;
	if(remainingArrowDamage(npc, ArrowTreatment::Fire) > 0.f) effects.emplace_back(spellicons[SPELL_IGNIT].tc, true);
	if(remainingArrowDamage(npc, ArrowTreatment::Blood) > 0.f) effects.emplace_back(spellicons[SPELL_LIFE_DRAIN].tc, true);
	if(npc._npcdata->poisonned > 0.f) {
		effects.emplace_back(spellicons[SPELL_POISON_PROJECTILE].tc, true);
	}
	for(const auto & [type, harmful] : g_dualLabelSpells) {
		if(spells.getSpellOnTarget(npc.index(), type)) {
			effects.emplace_back(spellicons[type].tc, harmful);
		}
	}
	
	g_dualLabelIcons.clear();
	g_dualLabelIconsExpiry = g_platformTime.frameStart() + duration;
	const int size = lineHeight;
	const int gap = std::max(2, size / 8);
	if(pos.x != area.left) {
		pos.x += font->getTextSize(" ").advance();
	}
	for(const auto & [tc, harmful] : effects) {
		if(!tc) {
			continue;
		}
		if(pos.x != area.left && pos.x + size > area.right) {
			pos = Vec2i(area.left, pos.y + lineHeight);
		}
		DualLabelIcon & icon = g_dualLabelIcons.emplace_back();
		icon.rect = Rectf(Vec2f(pos), float(size), float(size));
		icon.tc = tc;
		icon.harmful = harmful;
		pos.x += size + gap;
	}
	
}

static void drawDualInjuryIcon(float left, float top) {
	// Small engraved silhouettes, drawn on the same dark bronze plate as the health bars.
	// Two logical pixels make one physical pixel on the 3DS top screen.
	static constexpr const char * legGlyph[10] = {
		" ###      ", " ####     ", "  ####    ", "   ####   ", "   ###    ",
		"  ###     ", "  ###     ", "  ###     ", "  ######  ", " ######## "
	};
	// Submit the whole engraving together, rather than one draw call per pixel strip.
	std::array<TexturedVertex, 256> vertices;
	size_t count = 0;
	auto fill = [&](float x, float y, float width, float height, Color color) {
		arx_assert(count + 6 <= vertices.size());
		ColorRGBA pigment = color.toRGBA();
		auto vertex = [&](float dx, float dy) {
			return TexturedVertex(Vec3f(left + x + dx - 0.5f, top + y + dy - 0.5f, 0.f),
			                      1.f, pigment, Vec2f(0.f));
		};
		vertices[count++] = vertex(0.f, 0.f);
		vertices[count++] = vertex(width, 0.f);
		vertices[count++] = vertex(0.f, height);
		vertices[count++] = vertex(width, 0.f);
		vertices[count++] = vertex(width, height);
		vertices[count++] = vertex(0.f, height);
	};
	fill(0.f, 0.f, 24.f, 24.f, Color(91, 76, 53));
	fill(1.f, 1.f, 22.f, 22.f, Color(29, 24, 19));
	fill(2.f, 2.f, 20.f, 20.f, Color(44, 35, 26));
	const char * const * glyph = legGlyph;
	for(int row = 0; row < 10; ++row) {
		for(int col = 0; col < 10;) {
			if(glyph[row][col] != '#') { ++col; continue; }
			int begin = col;
			while(col < 10 && glyph[row][col] == '#') ++col;
			fill(2.f + 2.f * begin, 2.f + 2.f * row, 2.f * (col - begin), 2.f, Color(213, 194, 145));
		}
	}
	// A dark cut under the red diagonal keeps the injury mark legible over the bone silhouette.
	for(int step = 0; step < 9; ++step) {
		fill(3.f + 2.f * step, 19.f - 2.f * step, 3.f, 3.f, Color(42, 21, 17));
	}
	for(int step = 0; step < 9; ++step) {
		fill(4.f + 2.f * step, 20.f - 2.f * step, 2.f, 2.f, Color(177, 67, 45));
	}
	GRenderer->SetTexture(0, static_cast<TextureContainer *>(nullptr));
	EERIEDRAWPRIM(Renderer::TriangleList, vertices.data(), count);
}

static bool dualEnemyStatusVisible(const Entity & npc, const Vec3f & from) {
	const Vec3f chest = npc.pos + Vec3f(0.f, std::min(-20.f, npc.physics.cyl.height) * 0.65f, 0.f);
	// Doors and other movable barriers are entities, not part of the static level.
	const PolyType transparent = POLY_TRANS | POLY_WATER | POLY_HIDE;
	RaycastResult wall = raycastScene(from, chest, transparent);
	if(wall && fartherThan(wall.pos, chest, 1.f)) return false;
	EntityRaycastResult obstruction = raycastEntities(from, chest, transparent, RaycastIgnorePlayer);
	if(!obstruction) return true;
	// The target's body or its carried equipment must not occlude its own status.
	for(const Entity * owner = obstruction.entity; owner; owner = owner->owner()) {
		if(owner == &npc) return true;
	}
	return false;
}

void drawDualEnemyStatus() {
	if(!portGameplay() || ARXmenu.mode() != Mode_InGame || BLOCK_PLAYER_CONTROLS
	   || player.lifePool.current <= 0.f || player.m_skillFull.etheralLink < 40.f
	   || !g_camera || (player.Interface & INTER_PLAYERBOOK)) return;
	struct Candidate { const Entity * npc; float distance; Vec2f position; };
	std::array<Candidate, 8> candidates;
	size_t count = 0;
	const Rect viewport = sceneViewportRect();
	if(viewport.width() <= 0 || viewport.height() <= 0) return;
	for(const Entity & npc : entities.inScene(IO_NPC)) {
		const bool hidden = (npc.gameFlags & (GFLAG_INVISIBILITY | GFLAG_MEGAHIDE))
		                 || spells.getSpellOnTarget(npc.index(), SPELL_INVISIBILITY);
		if(!enemyStatus::eligible(player.m_skillFull.etheralLink, npc._npcdata->lifePool.current,
		                          npc.invisibility, hidden) || !g_miniMap.isAuraEnemy(npc, true)) continue;
		Vec3f head = npc.pos + Vec3f(0.f, std::min(-20.f, npc.physics.cyl.height) - 18.f, 0.f);
		Vec4f clip = worldToClipSpace(head);
		if(!std::isfinite(clip.w) || clip.w <= 0.f) continue;
		Vec2f position = Vec2f(clip) / clip.w * Vec2f(800.f / viewport.width(), 480.f / viewport.height());
		if(!std::isfinite(position.x) || !std::isfinite(position.y)
		   || position.x < 4.f || position.x > 796.f || position.y < 24.f || position.y > 450.f) continue;
		float distance = arx::distance2(player.pos, npc.pos);
		Candidate entry{&npc, distance, position};
		if(count < candidates.size()) candidates[count++] = entry;
		else if(distance < candidates[count - 1].distance) candidates[count - 1] = entry;
		else continue;
		std::sort(candidates.begin(), candidates.begin() + count, [](const Candidate & a, const Candidate & b) {
			return a.distance < b.distance;
		});
	}
	if(!count) return;
	GRenderer->setLogical2DSize(Vec2i(800, 480));
	GRenderer->SetViewport(viewport);
	for(size_t i = 0; i < count; ++i) {
		const Entity & npc = *candidates[i].npc;
		if(!dualEnemyStatusVisible(npc, g_camera->m_pos)) continue;
		const float x = glm::clamp(candidates[i].position.x - 46.f, 3.f, 705.f);
		const float y = candidates[i].position.y - 20.f;
		const float hp = enemyStatus::fraction(npc._npcdata->lifePool.current, npc._npcdata->lifePool.max);
		const float poisonDamage = enemyStatus::expectedPoisonDamage(npc._npcdata->poisonned,
		                                                           npc._npcdata->resist_poison);
		const float hpAfterPoison = enemyStatus::fraction(std::max(0.f, npc._npcdata->lifePool.current - poisonDamage),
		                                                npc._npcdata->lifePool.max);
		const float hpAfterFire = enemyStatus::fraction(std::max(0.f, npc._npcdata->lifePool.current - poisonDamage
		                            - remainingArrowDamage(npc, ArrowTreatment::Fire)), npc._npcdata->lifePool.max);
		const float hpAfterBlood = enemyStatus::fraction(std::max(0.f, npc._npcdata->lifePool.current - poisonDamage
		                             - remainingArrowDamage(npc, ArrowTreatment::Fire) - remainingArrowDamage(npc, ArrowTreatment::Blood)), npc._npcdata->lifePool.max);
		const float mana = enemyStatus::fraction(npc._npcdata->manaPool.current, npc._npcdata->manaPool.max);
		{
			UseRenderState state(render2D().blend(BlendSrcAlpha, BlendInvSrcAlpha));
			EERIEDrawBitmap(Rectf(x - 2.f, y - 2.f, x + 94.f, y + 17.f), 0.f, nullptr, Color(25, 21, 17, 200));
			// Tarnished bronze edging and muted pigments, matching the book and old dungeon HUD.
			EERIEDrawBitmap(Rectf(x - 1.f, y - 1.f, x + 93.f, y + 9.f), 0.f, nullptr, Color(91, 76, 53));
			EERIEDrawBitmap(Rectf(x - 1.f, y + 9.f, x + 93.f, y + 16.f), 0.f, nullptr, Color(72, 65, 53));
			EERIEDrawBitmap(Rectf(x, y, x + 92.f, y + 8.f), 0.f, nullptr, Color(39, 29, 25));
			if(hp > 0.f) EERIEDrawBitmap(Rectf(x, y, x + hp * 92.f, y + 8.f), 0.f, nullptr, Color(126, 51, 43));
			if(hpAfterPoison < hp) {
				EERIEDrawBitmap(Rectf(x + hpAfterPoison * 92.f, y, x + hp * 92.f, y + 8.f),
				               0.f, nullptr, Color(67, 126, 54));
			}
			if(hpAfterFire < hpAfterPoison) EERIEDrawBitmap(Rectf(x + hpAfterFire * 92.f, y, x + hpAfterPoison * 92.f, y + 8.f), 0.f, nullptr, Color(226, 183, 52));
			if(hpAfterBlood < hpAfterFire) EERIEDrawBitmap(Rectf(x + hpAfterBlood * 92.f, y, x + hpAfterFire * 92.f, y + 8.f), 0.f, nullptr, Color(180, 48, 100));
			EERIEDrawBitmap(Rectf(x, y + 10.f, x + 92.f, y + 15.f), 0.f, nullptr, Color(27, 30, 36));
			if(mana > 0.f) EERIEDrawBitmap(Rectf(x, y + 10.f, x + mana * 92.f, y + 15.f), 0.f, nullptr, Color(66, 83, 107));
		}
		size_t effect = 0;
		auto drawInjury = [&]() {
			const float left = x + float(effect % 3) * 28.f;
			const float top = y - 28.f - float(effect / 3) * 28.f;
			if(top < 2.f) return;
			UseRenderState state(render2D().blend(BlendSrcAlpha, BlendInvSrcAlpha));
			drawDualInjuryIcon(left, top);
			++effect;
		};
		if(GETVarValueLong(npc.m_variables, NpcLegInjury) != 0) drawInjury();
		std::array<bool, SPELL_TYPES_COUNT> displayed{};
		auto drawEffect = [&](SpellType type, bool harmful) {
			TextureContainer * texture = spellicons[type].tc;
			if(!texture || displayed[type]) return;
			displayed[type] = true;
			const float left = x + float(effect % 3) * 28.f;
			const float top = y - 28.f - float(effect / 3) * 28.f;
			if(top < 2.f) return;
			{
				UseRenderState state(render2D().blendAdditive());
				EERIEDrawBitmap(Rectf(left, top, left + 24.f, top + 24.f), 0.f, texture, Color::white);
			}
			UseRenderState state(render2D());
			EERIEDrawBitmap(Rectf(left, top + 24.f, left + 24.f, top + 26.f), 0.f, nullptr,
			               harmful ? Color(126, 51, 43) : Color(66, 83, 107));
			++effect;
		};
		if(npc._npcdata->poisonned > 0.f) drawEffect(SPELL_POISON_PROJECTILE, true);
		if(remainingArrowDamage(npc, ArrowTreatment::Fire) > 0.f) drawEffect(SPELL_IGNIT, true);
		if(remainingArrowDamage(npc, ArrowTreatment::Blood) > 0.f) drawEffect(SPELL_LIFE_DRAIN, true);
		for(const Spell & spell : spells) {
			bool aura = spell.m_caster == npc.index()
			         && (spell.m_type == SPELL_HARM || spell.m_type == SPELL_LIFE_DRAIN || spell.m_type == SPELL_MANA_DRAIN);
			if(!aura && std::find(spell.m_targets.begin(), spell.m_targets.end(), npc.index()) == spell.m_targets.end()) continue;
			bool harmful = false;
			for(const auto & known : g_dualLabelSpells) if(known.first == spell.m_type) harmful = known.second;
			drawEffect(spell.m_type, harmful);
		}
	}
	GRenderer->setLogical2DSize(Vec2i(640, 480));
	GRenderer->SetViewport(uiToWindowRect(Rect(0, 0, 640, 480)));
}

void drawDualNpcLabelIcons() {
	
	if(g_dualLabelIcons.empty() || g_platformTime.frameStart() > g_dualLabelIconsExpiry) {
		return;
	}
	
	{
		UseRenderState state(render2D().blendAdditive());
		for(const DualLabelIcon & icon : g_dualLabelIcons) {
			EERIEDrawBitmap(icon.rect, 0.01f, icon.tc, Color::white);
		}
	}
	
	UseRenderState state(render2D());
	for(const DualLabelIcon & icon : g_dualLabelIcons) {
		const float bar = std::max(2.f, icon.rect.height() / 10.f);
		Rectf rect(icon.rect.left, icon.rect.bottom - bar, icon.rect.right, icon.rect.bottom);
		EERIEDrawBitmap(rect, 0.01f, nullptr, icon.harmful ? Color(232, 72, 56) : Color(80, 144, 240));
	}
	
}

/*!
 * Dual screen (owner decision 20.10): the lock of a locked door or chest under the pointer. The class scripts of the
 * lockable doors, chests, locks and sarcophagi (the inlined fix_inter/_common/lockpick.asl) keep the lock in
 * the local variables \xA7unlock (1 = unlocked) and \xA7lockpickability, and on a combine with lockpicks refuse to pick
 * when \xA7lockpickability == 100 (player_off_impossible: a key only) or ^player_skill_mecanism < \xA7lockpickability
 * (player_picklock_impossible, the lockpicks are damaged); otherwise the chance is mecanism - lockpickability + 20
 * percent, at most 95 (the script sees at most lockpickability + 75, scriptMecanism in Script.cpp; that does not move
 * the "mecanism < lockpickability" border the colour below follows). Returns the lockpickability of a closed (\xA7open == 0) locked door or chest, nothing otherwise. Levers,
 * lever bases and pressure pads use the same variables for their traps, and portcullises (lever gates, also used for
 * secret walls) the same script with lockpickability 100; they are no lockable doors or chests and get no colour.
 */
static std::optional<long> dualLockpickability(const Entity & entity) {
	
	if((entity.ioflags & (IO_NPC | IO_ITEM)) || entity.className() == "lever" || entity.className() == "lever_base"
	   || entity.className() == "pressurepad_gob" || entity.className() == "porticullis") {
		return std::nullopt;
	}
	
	const SCRIPT_VAR * unlock = GetVarAddress(entity.m_variables, "\xA7unlock");
	const SCRIPT_VAR * lockpickability = GetVarAddress(entity.m_variables, "\xA7lockpickability");
	const SCRIPT_VAR * open = GetVarAddress(entity.m_variables, "\xA7open");
	if(!unlock || !lockpickability || unlock->ival != 0 || (open && open->ival != 0)) {
		return std::nullopt;
	}
	
	return lockpickability->ival;
}

//! Dual screen: the colour of the name of a locked door or chest, from its lock (dualLockpickability)
static Color dualLockColor(long lockpickability) {
	if(lockpickability == 100) {
		return Color(232, 72, 56); // a key only
	}
	if(player.m_skillFull.mecanism < float(lockpickability)) {
		return Color(232, 216, 64); // pickable with more skill
	}
	return Color(96, 216, 96); // the player may try to pick it now
}

/*!
 * Dual screen (owner decision 19.10): the description of the item under the frame of the D-Pad, or under the stylus,
 * in the bag or an open inventory, is shown on the top screen (setDualTopScreenHint) while it is pointed at
 */
static void updateDualItemHint() {
	
	static bool s_shown = false;
	
	Entity * item = isDualButtonCursorActive() ? g_dualInventoryCursor.framedItem() : nullptr;
	if(!item && g_touchDown && FlyingOverIO && (FlyingOverIO->ioflags & IO_ITEM)
	   && locateInInventories(FlyingOverIO).container) {
		item = FlyingOverIO;
	}
	
	if(item && !item->locname.empty()) {
		ARX_INVENTORY_IdentifyIO(item);
		setDualTopScreenHint(entityDescription(*item), Color(232, 204, 143));
		std::string price;
		Color priceColor;
		bool coin = false;
		if(g_secondaryInventoryHud.dualTradePrice(item, price, priceColor, coin)) {
			setDualTopScreenHintPrice(std::move(price), priceColor, coin);
		}
		s_shown = true;
	} else if(s_shown) {
		clearDualTopScreenHint();
		s_shown = false;
	}
}

void ArxGame::manageEntityDescription() {
	
	if(BLOCK_PLAYER_CONTROLS || (player.Interface & INTER_COMBATMODE) || g_draggedEntity
	   || !FlyingOverIO || FlyingOverIO->locname.empty()) {
		return;
	}
	
	if(!config.input.autoDescription && (!eeMouseUp1() || eeMouseDoubleClick1() || (LastMouseClick & 4))) {
		return;
	}
	
	Entity * temp = FlyingOverIO;
	
	ARX_INVENTORY_IdentifyIO(temp);
	
	if(temp->obj && temp->obj->pbox && temp->obj->pbox->active == 1) {
		return;
	}
	
	s32 x = util::to<s32>(120.f * g_sizeRatio.x);
	s32 y = util::to<s32>(14.f * g_sizeRatio.y);
	s32 w = util::to<s32>(620.f * g_sizeRatio.x);
	s32 h = util::to<s32>(214.f * g_sizeRatio.y);
	Rect rDraw(x, y, w, h);
	
	pTextManage->Clear();
	// The effect icons belong to the label text: without autoDescription they would otherwise stay over the next
	// label (a door pointed at after an NPC) until they expire
	g_dualLabelIcons.clear();
	std::string description = entityDescription(*temp);
	
	PlatformDuration duration = 0; // just for this frame
	if(!config.input.autoDescription) {
		duration = 2s + description.length() * 60ms;
	}
	
	const Color nameColor(232, 204, 143);
	
	if(g_dualScreenLayout && (temp->ioflags & IO_NPC) && temp->_npcdata && !IsDeadNPC(*temp)) {
		addDualNpcLabel(*temp, std::move(description), rDraw, nameColor, duration);
		return;
	}
	
	if(g_dualScreenLayout) {
		if(std::optional<long> lockpickability = dualLockpickability(*temp)) {
			pTextManage->AddText(hFontInGame, std::move(description), rDraw, dualLockColor(*lockpickability), duration);
			return;
		}
	}
	
	pTextManage->AddText(hFontInGame, std::move(description), rDraw, nameColor, duration);
	
}

EntityHandle LastSelectedIONum = EntityHandle();

//! An item applied to no entity lights or douses the static lights under the pointer (torch, candle...)
static void combineWithLights(Entity * item) {

	float fMaxdist = player.m_telekinesis ? 850 : 300;

	for(EERIE_LIGHT & light : g_staticLights) {

		arx_assert(light.m_exists);

		if(!fartherThan(light.pos, player.pos, fMaxdist)
		   && !(light.extras & EXTRAS_NO_IGNIT)
		   && light.m_screenRect.contains(windowToScene(Vec2f(DANAEMouse)))
		   && (item->ioflags & IO_ITEM)
		) {

			if((item == player.torch) || (item->_itemdata->LightValue == 1)) {
				if(!light.m_ignitionStatus) {
					light.m_ignitionStatus = true;
					ARX_SOUND_PlaySFX(g_snd.TORCH_START, &light.pos);
				}
			}

			if(item->_itemdata->LightValue == 0) {
				if(light.m_ignitionStatus) {
					light.m_ignitionStatus = false;
					ARX_SOUND_PlaySFX(g_snd.TORCH_END, &light.pos);
					SendIOScriptEvent(nullptr, item, SM_CUSTOM, "douse");
				}
			}

		}

	}

}

void applyDualCombine(Entity * target, bool lights) {

	if(!COMBINE && !COMBINEGOLD) {
		return;
	}

	updateCombineFlags(nullptr);

	if(target) {
		if(COMBINEGOLD) {
			SendIOScriptEvent(nullptr, target, SM_COMBINE, "gold_coin");
		} else if(target != COMBINE) {
			combineEntities(COMBINE, target);
		}
	} else if(COMBINE && lights) {
		combineWithLights(COMBINE);
	}

	COMBINE = nullptr;
	COMBINEGOLD = false;
}

// Dual screen on the console: the D-Pad, A and B drive the button cursor in the frame that set it, see
// updateDualButtonCursor (a frame without it, a paralysed player say, has no cursor)
static bool g_dualButtonCursor = false;
static PlatformInstant g_dualButtonCursorFrame = 0;

bool isDualButtonCursorActive() {
	return g_dualButtonCursor && g_dualButtonCursorFrame == g_platformTime.frameStart();
}

/*!
 * Dual screen on the console (owner decision 19.10: the D-Pad always moves over the inventories or turns the book,
 * looking around is the C-Stick): the D-Pad never turns. With the book open it turns its pages and tabs (A, B for it
 * too); with the bag shown it moves a frame over the bag and an open secondary inventory. A and B are the frame's while
 * a secondary inventory is open or the frame is shown, else they keep their world roles. In the rune mode (the bag is
 * hidden), in combat and with nothing of this open the D-Pad does nothing.
 */
static void updateDualButtonCursor() {

	if(g_dualScreenLayout && notesBookIsOpen()) {
		g_dualButtonCursor = false;
		g_dualInventoryCursor.hide();
		GInput->setButtonCursor(true, true);
		return;
	}
	const bool bookOpen = (player.Interface & INTER_PLAYERBOOK) && !(player.Interface & INTER_COMBATMODE);
	const bool bagShown = (player.Interface & INTER_INVENTORY) && !PlayerInventoryHud::isDualHiddenForMagic();

	g_dualButtonCursor = g_dualScreenLayout && GInput->hasMenuButtons() && !BLOCK_PLAYER_CONTROLS
	                     && !(player.Interface & INTER_COMBATMODE) && !magicModeHeld() && !MAGICMODE
	                     && !g_note.isOpen() && !LOOKING_FOR_SPELL_TARGET
	                     && (bookOpen || g_secondaryInventoryHud.isOpen() || bagShown);
	g_dualButtonCursorFrame = g_platformTime.frameStart();

	if(!g_dualButtonCursor || bookOpen) {
		// The frame of the inventories does not wait under the book or through a fight to catch A and B later
		g_dualInventoryCursor.hide();
	}

	// Presses of the next input update go to the cursor while it stays active
	const bool buttons = bookOpen || g_secondaryInventoryHud.isOpen() || g_dualInventoryCursor.isShown();
	GInput->setButtonCursor(g_dualButtonCursor, g_dualButtonCursor && buttons);

	if(!g_dualButtonCursor) {
		return;
	}

	const MenuNavigation & nav = GInput->cursorNavigation();
	if(bookOpen) {
		g_playerBook.navigate(nav);
	} else {
		g_dualInventoryCursor.navigate(nav);
	}

}

/*!
 * Dual screen: the entity in the crosshair of the top screen (in the look mode DANAEMouse is the centre of the 3D
 * view), or one a few pixels beside it: a thin target (a rope pulley, a lever) is easily missed by a single point
 */
static Entity * dualCrosshairTarget() {
	
	static const Vec2s offsets[] = { Vec2s(0, 0), Vec2s(-6, 0), Vec2s(6, 0), Vec2s(0, -6), Vec2s(0, 6) };
	for(const Vec2s & offset : offsets) {
		if(Entity * io = InterClick(DANAEMouse + offset)) {
			return io;
		}
	}
	
	return nullptr;
}

/*!
 * Dual screen: selects an item of an inventory to be applied to another one (COMBINE), or drops the selection if it is
 * that item already
 * \return false if the item cannot be selected (not in an inventory, a shop item, a crate)
 */
static bool toggleDualSelection(Entity * io) {
	
	if(!io || g_draggedEntity || !(io->ioflags & IO_ITEM) || (io->ioflags & IO_MOVABLE)) {
		return false;
	}
	
	Entity * container = locateInInventories(io).container;
	if(!container || (container->ioflags & IO_SHOP)) {
		// Items of shops cannot be combined, as in the original
		return false;
	}
	
	if(COMBINE == io) {
		applyDualCombine(nullptr, false);
	} else {
		COMBINEGOLD = false;
		COMBINE = io;
		updateCombineFlags(COMBINE);
	}
	
	return true;
}

/*!
 * Dual screen on the console (owner decisions 19.10): Y uses the item under the frame of the button cursor (bag or
 * open inventory), as a right click on it does on the PC: eat, drink, read, put on. L is a modifier: L + Y selects the
 * item under the frame to be applied to another one (COMBINE, framed; again on it drops the selection), L + A applies
 * the selected item to the target in the crosshair as the original click with the combine cursor (B ends the
 * selection), or with a chest or a corpse open moves the item under the frame to the other side. A tap on another
 * item, or A on it with the frame, applies the selected one there (the original combine branch below,
 * DualInventoryCursor). L + R and L + R + A are in managePlayerControls.
 */
static void manageDualModifierCombos() {
	
	if(!g_dualScreenLayout || BLOCK_PLAYER_CONTROLS || (player.Interface & INTER_COMBATMODE)) {
		return;
	}
	
	Entity * framed = isDualButtonCursorActive() ? g_dualInventoryCursor.framedItem() : nullptr;
	
	if(GInput->useButtonNowPressed() && framed && (framed->ioflags & IO_ITEM) && !g_draggedEntity) {
		// The checks of the use key on an item (manageKeyMouse): not in a shop, not while putting the weapon away,
		// not a part of a stack the player cannot hold whole
		Entity * container = locateInInventories(framed).container;
		if((!container || !(container->ioflags & IO_SHOP)) && !isPlayerPuttingAwayWeapon()
		   && (itemStackSize(*framed) > 1 || framed->_itemdata->count <= 1)) {
			if(COMBINE == framed) {
				// As the use key on the PC (manageKeyMouse): a used item is no longer selected
				COMBINE = nullptr;
				updateCombineFlags(nullptr);
			}
			SendIOScriptEvent(entities.player(), framed, SM_INVENTORYUSE);
		}
	} else if(GInput->useButtonNowPressed() && !framed && !g_draggedEntity && !isPlayerPuttingAwayWeapon()) {
		// Owner decision (19.10): no item under the frame, Y uses what is in the crosshair: an item as the use key
		// (ZR) does, anything else as the double A of the original (drink from a well, read, operate)
		if(Entity * target = dualCrosshairTarget()) {
			if(target->ioflags & IO_ITEM) {
				Entity * container = locateInInventories(target).container;
				if((!container || !(container->ioflags & IO_SHOP))
				   && (itemStackSize(*target) > 1 || target->_itemdata->count <= 1)) {
					SendIOScriptEvent(entities.player(), target, SM_INVENTORYUSE);
				}
			} else if(!(target->ioflags & IO_NPC) && !target->inventory && target->script.valid) {
				SendIOScriptEvent(entities.player(), target, SM_ACTION);
			}
		}
	}
	
	if(GInput->modifierUsePressed()) {
		toggleDualSelection(framed);
	}
	
	// L + R + A takes all (managePlayerControls), it is no L + A
	if(GInput->modifierAcceptPressed() && !GInput->modifierActionHeld()) {
		if(isDualButtonCursorActive() && g_dualInventoryCursor.isShown() && g_secondaryInventoryHud.isOpen()) {
			// Owner decision (19.10): with a chest or a corpse open, L + A moves the item under the frame to the other
			// side at once; an empty cell does nothing (no surprise use on whoever stands in the crosshair, a trader say)
			g_dualInventoryCursor.transferFramed();
		} else if(COMBINE || COMBINEGOLD) {
			Entity * target = dualCrosshairTarget();
			if(COMBINE) {
				LogInfo << "Applying " << COMBINE->idString() << " to "
				        << (target ? std::string(target->idString()) : std::string("nothing in the crosshair"));
			}
			applyDualCombine(target, true);
		}
	}
	
}

// Select the equipped torch before rune routing. A tap is UI input even over its flame,
// and its selecting press must not also apply/cancel the newly selected item below.
static bool selectDualTorchFromTouch() {
	if(!g_dualScreenLayout || !leftClickFromTouch() || BLOCK_PLAYER_CONTROLS
	   || !(eeMouseDown1() || eeMouseDoubleClick1()) || g_draggedEntity || LOOKING_FOR_SPELL_TARGET
	   || (player.Interface & (INTER_COMBATMODE | INTER_PLAYERBOOK)) || g_note.isOpen()
	   || !g_hudRoot.isCurrentTorchTouchTarget(Vec2f(uiMouse()))) return false;
	cancelDualMagicStroke();
	COMBINEGOLD = false;
	COMBINE = player.torch;
	updateCombineFlags(COMBINE);
	return true;
}

void ArxGame::manageEditorControls() {
	
	ARX_PROFILE_FUNC();
	
	eMouseState = MOUSE_IN_WORLD;

	if(   TRUE_PLAYER_MOUSELOOK_ON
	   && config.input.autoReadyWeapon != AlwaysAutoReadyWeapon
	   && config.input.mouseLookToggle
	) {
		DANAEMouse = sceneViewportRect().center();
	}

	// Before the combine and note handling below use up the press
	latchButtonTakeToBag();

	// Dual screen on the console: the D-Pad, A and B over an open inventory or the book (their presses never reach the
	// grab below or the left button)
	updateDualButtonCursor();
	if(g_dualScreenLayout && !(player.Interface & INTER_PLAYERBOOK)) {
		updateDualItemHint();
	}

	// Dual screen on the 3DS (owner decision): B takes what is in the crosshair into hand, as dragging it with the mouse
	// does on the PC, and with something in hand B puts it down under the crosshair (a tap on the bag puts it there)
	if(GInput->grabNowPressed() && !BLOCK_PLAYER_CONTROLS) {
		if(g_draggedEntity) {
			requestDraggedEntityDrop();
		} else if(COMBINE || COMBINEGOLD) {
			// B ends the selection of an item to apply (L + Y), it takes nothing
			applyDualCombine(nullptr, false);
		} else if(!(player.Interface & INTER_COMBATMODE) && !magicModeHeld()
		          && !COMBINE && !COMBINEGOLD && !LOOKING_FOR_SPELL_TARGET && !g_note.isOpen()) {
			// Same exclusions as the A/R take-to-bag: combining, choosing a spell target or reading a note
			Entity * io = InterClick(DANAEMouse);
			if(io && !(io->ioflags & (IO_NPC | IO_FIX)) && io->show == SHOW_FLAG_IN_SCENE) {
				takeIntoHand(*io, false);
				ARX_SOUND_PlayInterface(g_snd.INVSTD);
			}
		}
	}

	if(eeMousePressed1()) {
		static float s_dragDistance = 0.f;
		// Dual screen: a tap drags on the touch screen, wherever the mouselook pins DANAEMouse
		const Vec2s dragPointer = leftClickFromTouch() ? g_touchPosition : DANAEMouse;
		if(eeMouseDown1()) {
			g_dragStartPos = dragPointer;
			DRAGGING = false;
			s_dragDistance = 0.f;
		} else if(!DRAGGING) {
			s_dragDistance += 5.f * glm::length(GInput->getRelativeMouseMovement());
			if(s_dragDistance + glm::length(Vec2f(dragPointer - g_dragStartPos)) > 5.f) {
				DRAGGING = true;
			}
		}
	} else {
		DRAGGING = false;
	}

	const bool selectedTorchFromTouch = selectDualTorchFromTouch();

	// Dual screen: a rune stroke started above the bag in inventory mode holds the rune mode. The 3DS has no magic button
	// (owner decision), so after a stroke has given a rune the mode stays on for DualRuneGap: a stroke started meanwhile
	// adds the next rune of the spell, a tap elsewhere or A/R ends the mode at once, and then ARX_SPELLS_ManageMagic
	// casts the spell.
	if(g_dualScreenLayout) {
		// A stroke that starts within the double click time of the last one is the second press of a double click
		// (bit 4 instead of bit 1): a stroke all the same, see also strokePressed in ARX_SPELLS_ManageMagic
		const bool strokeDown = eeMouseDown1() || eeMouseDoubleClick1();
		const bool strokeHeld = (EERIEMouseButton & (1 | 4)) != 0;
		if(strokeDown) {
			Vec2s ui = uiMouse();
			const bool inFreeArea = g_playerInventoryHud.dualFreeArea(false).contains(Vec2f(ui));
			// A tap on a HUD icon or gauge, a chest, a note or with an item in hand is a UI click, not a stroke
			const bool zoomButton = !g_secondaryInventoryHud.isVisible() && g_miniMap.zoomTouchTarget(Vec2f(ui));
			if(zoomButton) {
				g_miniMap.clickZoom(Vec2f(ui));
			}
			const bool onUi = zoomButton || g_hudRoot.isDualTouchTarget(Vec2f(ui))
			                  || g_secondaryInventoryHud.containsPos(ui)
			                  || g_secondaryInventoryHud.isDualTouchTarget(Vec2f(ui))
			                  || (g_note.isOpen() && g_note.area().contains(Vec2f(ui)))
			                  || g_draggedEntity;
			// The rune mode is ignored while crouching (see ARX_SPELLS_ManageMagic), so is the stroke
			const bool canCast = !(player.m_currentMovement & PLAYER_CROUCH);
			// With a secondary inventory open above the bag, a tap beside it closes it (owner decision 19.10) and draws
			// no rune; the next touch draws again
			const bool closesInventory = leftClickFromTouch() && g_secondaryInventoryHud.isOpen() && inFreeArea && !onUi;
			if(closesInventory) {
				ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
				g_secondaryInventoryHud.close();
			}
			g_dualMagicStroke = (player.Interface & INTER_INVENTORY) && inFreeArea && !onUi && canCast && !closesInventory;
			g_dualMagicStrokeEnd = 0;
			if(leftClickFromTouch()) {
				// The finger takes over from the button cursor
				g_dualInventoryCursor.hide();
			}
		} else if(g_dualMagicStroke && !strokeHeld && ARX_FLARES_broken != 0) {
			// The rune mode is held after the finger is lifted until ARX_SPELLS_ManageMagic has seen the stroke
			// end (ARX_FLARES_broken leaves 0 once the symbol is analysed), else the stroke would never be read;
			// from then on the gap for the next rune runs, unless no rune has been drawn at all (a stray tap)
			const PlatformInstant now = g_platformTime.frameStart();
			if(CurrSpellSymbol == 0 || (g_dualMagicStrokeEnd != 0 && now >= g_dualMagicStrokeEnd)) {
				cancelDualMagicStroke();
			} else if(g_dualMagicStrokeEnd == 0) {
				g_dualMagicStrokeEnd = now + DualRuneGap;
			}
		}
	}

	if((player.Interface & INTER_COMBATMODE) || player.doingmagic >= 2) {
		g_secondaryInventoryHud.close();
	}
	
	g_hudRoot.playerInterfaceFader.update();
	cinematicBorder.update();
	
	g_hudRoot.updateInput();
	
	if(player.Interface & INTER_PLAYERBOOK) {
		
		Vec2f pos(97 * g_sizeRatio.x, 64 * g_sizeRatio.y);
		
		TextureContainer * playerbook = g_bookResouces.playerbook;
		arx_assert(g_bookResouces.playerbook);
		
		Rect mouseTestRect(s32(pos.x), s32(pos.y),
		                   s32(pos.x + playerbook->m_size.x * g_sizeRatio.x),
		                   s32(pos.y + playerbook->m_size.y * g_sizeRatio.y));
		if(g_dualScreenLayout) {
			// Dual screen: the book is scaled to the bottom screen, its area is not the texture at (97, 64)
			mouseTestRect = Rect(g_playerBook.getArea());
		}
		if(mouseTestRect.contains(Vec2i(uiMouse()))) {
			eMouseState = MOUSE_IN_BOOK;
		}
		
	}
	
	// gros book/note
	if(g_note.isOpen()) {
		if(g_note.area().contains(Vec2f(uiMouse()))) {
			eMouseState = MOUSE_IN_NOTE;
			return;
		}
	}
	
	g_secondaryInventoryHud.updateInputButtons();
	
	// Single Click On Object
	// Dual screen on the 3DS: A/R on an item in the crosshair is a Shift+click, also the second press of a double click
	// (see g_buttonTakeToBagItem); it is a world item, so the bag and book checks of the Shift+click do not apply
	const bool byButtons = buttonClickTakesToBag(FlyingOverIO);
	if(   (eeMouseUp1() || byButtons)
	   && FlyingOverIO
	   && !g_draggedEntity
	) {

		SendIOScriptEvent(entities.player(), FlyingOverIO, SM_CLICKED);

		bool bOk = true;
		Entity * container = locateInInventories(FlyingOverIO).container;
		if(container && (container->ioflags & IO_SHOP)) {
			// Cannot shift click items in shop inventories
			bOk = false;
		}

		if(   !(FlyingOverIO->ioflags & IO_MOVABLE)
		   && (FlyingOverIO->ioflags & IO_ITEM)
		   && bOk
		   && (byButtons
		       || (GInput->actionPressed(CONTROLS_CUST_STEALTHMODE)
		           && !g_playerInventoryHud.containsPos(uiMouse())
		           && !ARX_INTERFACE_MouseInBook()))
		) {

			if(FlyingOverIO->ioflags & IO_GOLD) {
				ARX_SOUND_PlayInterface(g_snd.GOLD);
			}

			ARX_SOUND_PlayInterface(g_snd.INVSTD);

			Entity * clicked = FlyingOverIO;
			while(FlyingOverIO && entities.player()->inventory->insert(FlyingOverIO)) {
				// Dual screen: a tap took the item from a chest, it does not pick up what lies under the crosshair
				FlyingOverIO = leftClickFromTouch() ? nullptr : InterClick(DANAEMouse);
				ARX_INVENTORY_IdentifyIO(FlyingOverIO);
			}
			// If there is no space, leave the item where it is

			// Dual screen (A/R): the clicked item itself did not fit into the bag, it goes into hand as with a drag;
			// B or A/R lay it back under the crosshair, the touch screen drops it into the bag or a chest
			if(byButtons && FlyingOverIO == clicked && isWorldItemForBag(*clicked)) {
				takeIntoHand(*clicked, true);
			}

			FlyingOverIO = nullptr;
		}
	}

	// A missed arrow of the player stuck in the world: a click (A/R on the console) on it puts it into the bag,
	// stacked with the other arrows; with no room it stays. Taps on the touch screen never point into the world.
	if(!FlyingOverIO && !g_draggedEntity && !COMBINE && !COMBINEGOLD && !LOOKING_FOR_SPELL_TARGET && !MAGICMODE
	   && !BLOCK_PLAYER_CONTROLS && !g_note.isOpen() && !(player.Interface & INTER_COMBATMODE) && !leftClickFromTouch()
	   && (g_dualScreenLayout || (!g_playerInventoryHud.containsPos(uiMouse())
	                              && !g_secondaryInventoryHud.containsPos(uiMouse()) && !ARX_INTERFACE_MouseInBook()))
	   && ARX_THROWN_OBJECT_IsArrowAt(DANAEMouse)) {
		cursorSetInteraction();
		if(eeMouseUp1()) {
			ARX_THROWN_OBJECT_TakeArrowAt(DANAEMouse);
		}
	}

	if(!(player.Interface & INTER_COMBATMODE)) {
		
		if(COMBINE && COMBINE != player.torch) {
			Vec3f pos = GetItemWorldPosition(COMBINE);
			
			if(fartherThan(pos, player.pos, 300.f))
				COMBINE = nullptr;
		}

		// Dual screen on the console: Y uses, L + Y selects the item under the frame, L + A applies the selection to the
		// crosshair target or moves the framed item between a chest and the bag
		manageDualModifierCombos();

		if(eeMouseDown1() && !selectedTorchFromTouch && (COMBINE || COMBINEGOLD)) {
			
			updateCombineFlags(nullptr);
			
			Entity * io = FlyingOverIO;
			if(!io && g_dualScreenLayout && leftClickFromButtons()) {
				// Dual screen: A applies to what is in the crosshair, with the same tolerance as L + A
				io = dualCrosshairTarget();
			}
			
			if(io) {
				if(COMBINEGOLD) {
					SendIOScriptEvent(nullptr, io, SM_COMBINE, "gold_coin");
				} else if(io != COMBINE) {
					combineEntities(COMBINE, io);
				}
			} else if(COMBINE && !leftClickFromTouch()) { // GLights, not reached by a tap on the touch screen (UI only)
				combineWithLights(COMBINE);
			}
			
			COMBINEGOLD = false;
			bool bQuitCombine = true;
			
			if((player.Interface & INTER_INVENTORY)) {
				bQuitCombine = g_playerInventoryHud.updateInput();
			}
			
			if(bQuitCombine) {
				COMBINE = nullptr;
			}
			
		}
		
		if(COMBINE) {
			float fMaxdist = player.m_telekinesis ? 850 : 300;
			for(const EERIE_LIGHT & light : g_staticLights) {
				arx_assert(light.m_exists);
				if(!fartherThan(light.pos, player.pos, fMaxdist)
				   && !(light.extras & EXTRAS_NO_IGNIT)
				   && light.m_screenRect.contains(windowToScene(Vec2f(DANAEMouse)))
				) {
					cursorSetInteraction();
				}
			}
		}
		
		// Double Clicked and not already combining.
		// Dual screen: the second A/R press on an item in the crosshair puts it into the bag instead
		if(eeMouseDoubleClick1() && !selectedTorchFromTouch && !COMBINE && FlyingOverIO && (FlyingOverIO->ioflags & IO_ITEM)
		   && !buttonPressTakesToBag(FlyingOverIO)) {
			
			bool accept_combine = true;
			Entity * container = locateInInventories(FlyingOverIO).container;
			if(container && (container->ioflags & IO_SHOP)) {
				// Cannot combine items in shop inventories
				accept_combine = false;
			}
			
			if(accept_combine && !(FlyingOverIO->ioflags & IO_MOVABLE)) {
				COMBINE = FlyingOverIO;
				updateCombineFlags(COMBINE);
			}
			
		}
		
		// Checks for Object Dragging
		// Dual screen: the touch screen is always in cursor mode, its inventories drag in the mouselook too
		if(   DRAGGING
		   && (!PLAYER_MOUSELOOK_ON || config.input.autoReadyWeapon != AlwaysAutoReadyWeapon || g_dualScreenLayout)
		   && !magicModeHeld()
		   && !g_draggedEntity
		) {
			Vec2s dragStartUi = windowToUi(g_dragStartPos);
			if(g_secondaryInventoryHud.containsPos(dragStartUi)) {
				Entity * item = g_secondaryInventoryHud.getObj(dragStartUi);
				if(item) {
					g_secondaryInventoryHud.dragEntity(item);
					ARX_PLAYER_Remove_Invisibility();
				}
			} else if(g_playerInventoryHud.containsPos(dragStartUi)) {
				Entity * item = g_playerInventoryHud.getObj(dragStartUi);
				if(item) {
					g_playerInventoryHud.dragEntity(item);
					ARX_PLAYER_Remove_Invisibility();
				}
			} else if(!BLOCK_PLAYER_CONTROLS && !leftClickFromTouch()) { // a tap never picks up from the world

				Entity * io = InterClick(g_dragStartPos);
				if(io && (!g_cursorOverBook || io->show == SHOW_FLAG_ON_PLAYER)) {
					
					if(io->show == SHOW_FLAG_ON_PLAYER) {
						ARX_EQUIPMENT_UnEquip(entities.player(), io, 1);
						io->bbox2D.max.x = -1;
					}
					
					setDraggedEntity(io);
					
					if(!g_cursorOverBook && (io->ioflags & IO_ITEM) && GInput->actionPressed(CONTROLS_CUST_STEALTHMODE)) {
						EntityShowState show = io->show;
						io->show = SHOW_FLAG_MEGAHIDE;
						while(io->_itemdata->count < itemStackSize(*io)) {
							Entity * other = InterClick(g_dragStartPos);
							ARX_INVENTORY_IdentifyIO(other);
							if(!other || other == io || !(other->ioflags & IO_ITEM)) {
								break;
							}
							if(!combineItemStacks(io, other)) {
								break;
							}
						}
						arx_assert(!locateInInventories(io));
						io->show = show;
					}
					
					ARX_PLAYER_Remove_Invisibility();
					
					if((io->ioflags & IO_NPC) || (io->ioflags & IO_FIX)) {
						setDraggedEntity(nullptr);
					} else {
						if(io->ioflags & IO_UNDERWATER) {
							io->ioflags &= ~IO_UNDERWATER;
							ARX_SOUND_PlayInterface(g_snd.PLOUF, Random::getf(0.8f, 1.2f));
						}
						ARX_SOUND_PlayInterface(g_snd.INVSTD);
					}
					
				}
				
			}
		}
		
		// Dual screen: the touch that selected an item (double tap) went on to drag it, the item is in hand now and no
		// longer selected (in the original any press first ends the selection)
		if(g_dualScreenLayout && COMBINE && COMBINE == g_draggedEntity) {
			applyDualCombine(nullptr, false);
		}
	
		// Debug Selection
		if(eeMouseUp1()) {
			Entity * io = GetFirstInterAtPos(DANAEMouse);

			if(io) {
				LastSelectedIONum = io->index();
			} else {
				if(LastSelectedIONum == EntityHandle())
					LastSelectedIONum = EntityHandle_Player;
				else
					LastSelectedIONum = EntityHandle();
			}
		}
	}
}

float getInterfaceScale(float scaleFactor, bool roundToInteger) {
	
	float maxScale = minSizeRatio();
	float scale = glm::clamp(1.f, maxScale * scaleFactor, maxScale);
	
	if(roundToInteger && maxScale > 1.f) {
		if(scale < 1.3f || maxScale < 1.5f) {
			scale = 1.f;
		} else if(scale < 1.75f || maxScale < 2.f) {
			scale = 1.5f;
		} else {
			scale = std::floor(std::min(scale + 0.5f, maxScale));
		}
	}
	
	return scale;
}

TextureStage::FilterMode getInterfaceTextureFilter() {
	switch(config.interface.scaleFilter) {
		case UIFilterNearest:  return TextureStage::FilterNearest;
		case UIFilterBilinear: return TextureStage::FilterLinear;
	}
	arx_unreachable();
}
