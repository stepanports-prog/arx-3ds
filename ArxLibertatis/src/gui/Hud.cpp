/*
 * Copyright 2014-2022 Arx Libertatis Team (see the AUTHORS file)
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

#include "game/ArrowEffects.h"
#include "gui/Hud.h"
#include "gui/CombatHud.h"
#include "gui/CombatHudLayout.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

#include "core/Application.h"
#include "core/ArxGame.h"
#include "core/Config.h"
#include "core/Core.h"
#include "core/GameTime.h"
#include "core/Localisation.h"

#include "game/Entity.h"
#include "game/EntityManager.h"
#include "game/Equipment.h"
#include "game/Inventory.h"
#include "game/Item.h"
#include "game/Player.h"
#include "game/Spells.h"
#include "game/magic/Precast.h"

#include "graphics/Draw.h"
#include "graphics/Renderer.h"
#include "graphics/particle/ParticleEffects.h"
#include "graphics/data/TextureContainer.h"

#include "graphics/font/Font.h"
#include "gui/Cursor.h"
#include "gui/Dragging.h"
#include "gui/Interface.h"
#include "gui/Menu.h"
#include "gui/Notification.h"
#include "gui/Speech.h"
#include "gui/Text.h"
#include "gui/book/Book.h"
#include "gui/hud/HudCommon.h"
#include "gui/hud/PlayerInventory.h"
#include "gui/hud/SecondaryInventory.h"

#include "input/Input.h"

#include "math/RandomVector.h"
#include "platform/profiler/Profiler.h"

#include "scene/GameSound.h"
#include "scene/Interactive.h"

#include "util/Cast.h"


extern bool WILLRETURNTOFREELOOK;

static const int indicatorVertSpacing = 30;
static const int indicatorHorizSpacing = 20;

// Dual screen (owner decision 19.10: "значки книги и инвентаря, магии со здоровьем нужно сделать больше"): the canvas
// is shown at half scale, the icons of the right column (backpack, book, purse, level up) were 16 pixels of the touch
// screen and the gauges 16x40. Icons twice as large (32 pixels, as their 32 texels), the gauges one and a half (25x60);
// with the gauge on the bag at rest, backpack, book and purse still fit above it within the free area.
static constexpr float DualHudIconZoom = 2.f;
static constexpr float DualHudGaugeZoom = 1.5f;

//! The bag changes spell anchors, not visibility; combat also keeps them visible during drawing.
static bool spellIconsVisible() {
	return combatHud::spellsVisible(g_dualScreenLayout, bool(player.Interface & INTER_COMBATMODE),
	                               bool(player.Interface & (INTER_INVENTORY | INTER_INVENTORYALL)),
	                               bool(player.Interface & INTER_PLAYERBOOK) && !(player.Interface & INTER_COMBATMODE), g_note.isOpen(),
	                               PlayerInventoryHud::isDualHiddenForMagic());
}

HitStrengthGauge::HitStrengthGauge()
	: m_emptyTex(nullptr)
	, m_fullTex(nullptr)
	, m_hitTex(nullptr)
	, m_size(122.f, 70.f)
	, m_hitSize(172.f, 130.f)
	, m_intensity(0.f)
	, m_flashActive(false)
	, m_flashTime(0)
	, m_flashIntensity(0.f)
{ }

void HitStrengthGauge::init() {
	m_emptyTex = TextureContainer::LoadUI("graph/interface/bars/aim_empty");
	m_fullTex = TextureContainer::LoadUI("graph/interface/bars/aim_maxi");
	m_hitTex = TextureContainer::LoadUI("graph/interface/bars/flash_gauge");
	arx_assert(m_emptyTex);
	arx_assert(m_fullTex);
	arx_assert(m_hitTex);
}

void HitStrengthGauge::requestFlash(float flashIntensity) {
	m_flashActive = true;
	m_flashTime = 0;
	m_flashIntensity = flashIntensity;
}

void HitStrengthGauge::updateRect(const Rectf & parent) {
	m_rect = createChild(parent, Anchor_BottomCenter, m_size * m_scale, Anchor_BottomCenter);
	m_rect.move(0.f, -2.f);
	
	m_hitRect = createChild(m_rect, Anchor_Center, m_hitSize * m_scale, Anchor_Center);
}

void HitStrengthGauge::update() {
	
	if(!player.isAiming()) {
		m_intensity = 0.2f;
	} else {
		float j;
		if(player.m_bowAimRatio > 0) {
			j = player.m_bowAimRatio;
		} else {
			j = player.m_aimTime / player.Full_AimTime;
		}
		m_intensity = glm::clamp(j, 0.2f, 1.f);
	}
	
	if(m_flashActive) {
		m_flashTime += g_platformTime.lastFrameDuration();
		if(m_flashTime >= 500ms) {
			m_flashActive = false;
			m_flashTime = 0;
		}
	}
}

void HitStrengthGauge::draw() {
	
	{
		UseRenderState state(render2D().blendAdditive());
		EERIEDrawBitmap(m_rect, 0.0001f, m_fullTex, Color::gray(m_intensity));
	}
	
	EERIEDrawBitmap(m_rect, 0.0001f, m_emptyTex, Color::white);
	
	if(m_flashActive && player.m_skillFull.etheralLink >= 40) {
		
		float j = 1.0f - m_flashIntensity;
		Color col = (j < 0.5f) ? Color::rgb(j * 2.f, 1.f, 0.f) : Color::rgb(1.f, m_flashIntensity, 0.f);
		
		UseRenderState state(render2D().blendAdditive());
		EERIEDrawBitmap(m_hitRect, 0.0001f, m_hitTex, col);
		
	}
}

void BookIconGui::requestFX() {
	
	static const float z = 0.00001f;
	
	for(long i = 0; i < 12; i++) {
		MagFX(Vec3f(m_rect.topLeft(), z), m_scale);
	}
	
	for(int i = 0; i < 5; i++) {
		PARTICLE_DEF * pd = createParticle(true);
		if(!pd) {
			break;
		}
		float s = i * m_scale;
		pd->m_flags = PARTICLE_2D;
		pd->ov = Vec3f(m_rect.topLeft() - Vec2f(s * 2, s * 2), z);
		pd->move = Vec3f(s * -0.5f, s * -0.5f, 0.f);
		pd->sizeDelta = s * 10;
		pd->duration = Random::get(1200ms, 1600ms);
		pd->tc = m_tex;
		pd->rgb = Color3f(1.f - i * 0.1f, i * 0.1f, 0.5f - i * 0.1f);
		pd->size = m_rect.width() + s * 4.f;
	}
	
	NewSpell = 1;
	
}

BookIconGui::BookIconGui()
	: m_size(Vec2f(32, 32))
	, ulBookHaloTime(0)
{ }

void BookIconGui::init() {
	m_tex = TextureContainer::LoadUI("graph/interface/icons/book");
	arx_assert(m_tex);
	
	m_size = Vec2f(32, 32);
	
	m_haloColor = Color3f(0.2f, 0.4f, 0.8f);
	
	m_haloActive = false;
	ulBookHaloTime = 0;
}

void BookIconGui::requestHalo() {
	m_haloActive = true;
	ulBookHaloTime = 0;
}

void BookIconGui::update(const Rectf & parent) {
	
	m_rect = createChild(parent, Anchor_TopRight, m_size * m_scale, Anchor_BottomRight);
	
	if(m_haloActive) {
		ulBookHaloTime += g_platformTime.lastFrameDuration();
		if(ulBookHaloTime >= 3s) {
			m_haloActive = false;
		}
	}
}

void BookIconGui::draw() {
	HudIconBase::draw();
	if(!g_dualScreenLayout) {
		return;
	}
	// This draw is called only with the book icon; the progress cannot outlive the icon.
	const float width = 3.f * m_scale;
	const float inset = m_scale;
	const Rectf bar(Vec2f(m_rect.left - 3.f * m_scale - width, m_rect.top + 2.f * m_scale),
	                width, m_rect.height() - 4.f * m_scale);
	EERIEDrawBitmap(bar, 0.f, nullptr, Color(60, 40, 20));
	const float progress = ARX_PLAYER_ExperienceProgress();
	if(progress > 0.f) {
		const float bottom = bar.bottom - inset;
		const Rectf fill(bar.left + inset, bottom - (bar.height() - 2.f * inset) * progress,
		                 bar.right - inset, bottom);
		EERIEDrawBitmap(fill, 0.f, nullptr, Color(40, 125, 175));
	}
}

void BookIconGui::updateInput() {
	m_isSelected = m_rect.contains(Vec2f(uiMouse()));
	
	if(m_isSelected) {
		cursorSetInteraction();

		if(eeMouseDown1()) {
			g_playerBook.toggle();
		}
		return;
	}
}


void BackpackIconGui::init() {
	m_tex = TextureContainer::LoadUI("graph/interface/icons/backpack");
	arx_assert(m_tex);
}

void BackpackIconGui::update(const Rectf & parent) {
	
	m_rect = createChild(parent, Anchor_TopRight, Vec2f(32, 32) * m_scale, Anchor_BottomRight);
}

void BackpackIconGui::updateInput() {
	
	// Check for backpack Icon
	if(m_rect.contains(Vec2f(uiMouse()))) {
		if(eeMouseUp1() && entities.player()->inventory->insert(g_draggedEntity)) {
			ARX_SOUND_PlayInterface(g_snd.INVSTD);
		}
	}
	
	if(m_rect.contains(Vec2f(uiMouse())) || flDelay != 0) {
		eMouseState = MOUSE_IN_INVENTORY_ICON;
		cursorSetInteraction();
		
		
		if(eeMouseDoubleClick1()) {
			ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
			
			optimizeInventory(entities.player());
			
			flDelay = 0;
		} else if(eeMouseDown1() || flDelay != 0) {
			if(flDelay == 0) {
				flDelay = g_platformTime.frameStart();
				return;
			}
			if(g_platformTime.frameStart() - flDelay < 300ms) {
				return;
			}
			flDelay = 0;

			if(g_dualScreenLayout) {
				// Dual screen: the bag is the default panel of the touch screen, the icon brings it back in place
				// of the book (the bag reopens once the book is closed, see managePlayerControls)
				g_playerBook.close();
			} else if(player.Interface & INTER_INVENTORYALL) {
				ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
				g_playerInventoryHud.close();
			} else {
				bInverseInventory = !bInverseInventory;
				lOldTruePlayerMouseLook = TRUE_PLAYER_MOUSELOOK_ON;
			}
		} else if(eeMouseDown2()) {
			g_playerBook.close();
			g_secondaryInventoryHud.close();
			
			if(player.Interface & INTER_INVENTORYALL) {
				ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
				g_playerInventoryHud.close();
			} else {
				if(player.Interface & INTER_INVENTORY) {
					ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
					g_playerInventoryHud.close();
					bInventorySwitch = true;
				} else {
					ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
					player.Interface |= INTER_INVENTORYALL;
					
					g_playerInventoryHud.resetPos();
					
					ARX_INTERFACE_NoteClose();

					if(TRUE_PLAYER_MOUSELOOK_ON && !g_dualScreenLayout) {
						WILLRETURNTOFREELOOK = true;
					}
				}
			}

			// Dual screen: the bags are on the touch screen, the look mode of the top screen stays
			if(!g_dualScreenLayout) {
				TRUE_PLAYER_MOUSELOOK_ON = false;
			}
		}
		
	}
	
}

void BackpackIconGui::draw() {
	m_isSelected = eMouseState == MOUSE_IN_INVENTORY_ICON;
	HudIconBase::draw();
}


void StealIconGui::init() {
	m_tex = TextureContainer::LoadUI("graph/interface/icons/steal");
	arx_assert(m_tex);
	
	m_size = Vec2f(32, 32);
}

void StealIconGui::updateRect(const Rectf & parent) {
	
	m_rect = createChild(parent, Anchor_TopLeft, m_size * m_scale, Anchor_BottomLeft);
}

void StealIconGui::updateInput() {
	
	// steal
	if(player.Interface & INTER_STEAL) {
		if(m_rect.contains(Vec2f(uiMouse()))) {
			
			eMouseState = MOUSE_IN_STEAL_ICON;
			cursorSetInteraction();
			
			if(eeMouseDown1()) {
				g_secondaryInventoryHud.open(ioSteal);
				
				if(player.Interface & INTER_INVENTORYALL) {
					ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
					g_playerInventoryHud.close();
				} else if(player.Interface & INTER_INVENTORY) {
					ARX_SOUND_PlayInterface(g_snd.BACKPACK, Random::getf(0.9f, 1.1f));
				}
				
				if(g_secondaryInventoryHud.isOpen(ioSteal)) {
					SendIOScriptEvent(entities.player(), ioSteal, SM_STEAL);
					bForceEscapeFreeLook = true;
					lOldTruePlayerMouseLook = !TRUE_PLAYER_MOUSELOOK_ON;
				}
			}
			
		}
	}
	
}

void StealIconGui::draw() {
	m_isSelected = eMouseState == MOUSE_IN_STEAL_ICON;
	HudIconBase::draw();
}


LevelUpIconGui::LevelUpIconGui()
	: m_size(32.f, 32.f)
	, m_visible(false)
{ }

void LevelUpIconGui::init() {
	m_tex = TextureContainer::LoadUI("graph/interface/icons/lvl_up");
	arx_assert(m_tex);
	m_size = Vec2f(32.f, 32.f);
}

void LevelUpIconGui::update(const Rectf & parent) {
	m_rect = createChild(parent, Anchor_TopRight, m_size * m_scale, Anchor_BottomRight);
	
	m_visible = (player.Skill_Redistribute) || (player.Attribute_Redistribute);
}

void LevelUpIconGui::updateInput() {
	if(!m_visible)
		return;
	
	m_isSelected = m_rect.contains(Vec2f(uiMouse()));
	
	if(m_isSelected) {
		cursorSetInteraction();
		
		if(eeMouseDown1()) {
			g_playerBook.open();
		}
	}
}

void LevelUpIconGui::draw() {
	if(!m_visible)
		return;
	
	HudIconBase::draw();
}

PurseIconGui::PurseIconGui()
	: m_size(32.f, 32.f)
	, m_haloTime(0)
{ }

void PurseIconGui::init() {
	m_tex = TextureContainer::LoadUI("graph/interface/inventory/gold");
	arx_assert(m_tex);
	m_haloColor = Color3f(0.9f, 0.9f, 0.1f);
	m_haloActive = false;
}

void PurseIconGui::requestHalo() {
	m_haloActive = true;
	m_haloTime = 0;
}

void PurseIconGui::update(const Rectf & parent) {
	m_rect = createChild(parent, Anchor_TopRight, m_size * m_scale, Anchor_BottomRight);
	
	if(m_haloActive) {
		m_haloTime += g_platformTime.lastFrameDuration();
		if(m_haloTime >= 1s) {
			m_haloActive = false;
		}
	}
}

// Dual screen (owner decision 19.10): a tap on the purse shows the gold for a while instead of taking it to combine
static PlatformInstant g_dualPurseShownUntil = 0;
// Owner decision (25.12): holding the finger on the purse takes a coin, as the double click does on the PC
static constexpr PlatformDuration DualPurseHold = 600ms;
static PlatformInstant g_dualPurseHeldSince = 0;
static bool g_dualPurseHeld = false; //!< A press that began on the purse with nothing selected, still on it

//! Arms the hold on a press on the purse; a finger lifted or gone off the purse ends it
static void updateDualPurseHold(const Rectf & purse) {
	
	const PlatformInstant now = g_platformTime.frameStart();
	const bool onPurse = player.gold > 0 && purse.contains(Vec2f(uiMouse()));
	
	if(eeMouseDown1() || eeMouseDoubleClick1()) {
		// A press while something is selected puts that back (Interface.cpp), its hold takes no coin again
		g_dualPurseHeld = onPurse && !COMBINE && !COMBINEGOLD;
		g_dualPurseHeldSince = now;
		if(onPurse) {
			g_dualPurseShownUntil = now + 3s;
		}
		return;
	}
	
	// A second press within the double click time holds bit 4 instead of bit 1
	if(!onPurse || !(EERIEMouseButton & (1 | 4))) {
		g_dualPurseHeld = false;
	}
	
	if(g_dualPurseHeld && now - g_dualPurseHeldSince >= DualPurseHold) {
		g_dualPurseHeld = false;
		if(!magicModeHeld() && !COMBINE && !COMBINEGOLD && !g_draggedEntity) {
			COMBINEGOLD = true;
			ARX_SOUND_PlayInterface(g_snd.GOLD);
		}
	}
	
}

void PurseIconGui::updateInput() {
	m_isSelected = false;
	if(g_dualScreenLayout) {
		updateDualPurseHold(m_rect);
		m_isSelected = g_platformTime.frameStart() < g_dualPurseShownUntil;
		return;
	}
	// gold
	if(player.gold > 0) {
		m_isSelected = m_rect.contains(Vec2f(uiMouse()));
		
		if(m_isSelected) {
			cursorSetInteraction();
			
			if(   player.gold > 0
			   && !magicModeHeld()
			   && !COMBINE
			   && !COMBINEGOLD
			   && eeMouseDoubleClick1()
			) {
				COMBINEGOLD = true;
			}
			
		}
	}
}

void PurseIconGui::draw() {
	
	HudIconBase::draw();
	
	if(m_isSelected) {
		Vec2f numberPos = m_rect.topRight() + Vec2f(0.f, -15 * m_scale);
		if(g_dualScreenLayout) {
			// The purse stands at the top of the canvas: the amount goes left of it, at its top (the gold change below)
			numberPos = Vec2f(std::max(m_dualTextRight, 0.f), std::max(m_rect.top + 2.f, 0.f));
		}
		ARX_INTERFACE_DrawNumber(numberPos, player.gold, Color::white, m_scale);
	}
	
}

void PurseIconGui::drawGoldChange() {
	
	// Changes within half a second add up to one number, shown for two seconds
	static long s_lastGold = -1;
	static long s_change = 0;
	static PlatformInstant s_changeStart = 0;
	static PlatformInstant s_changeShownUntil = 0;
	
	const PlatformInstant now = g_platformTime.frameStart();
	if(s_lastGold < 0 || ARXmenu.mode() != Mode_InGame) {
		s_lastGold = player.gold; // a new game or a loaded save is no change
		return;
	}
	
	const long delta = long(player.gold) - s_lastGold;
	s_lastGold = player.gold;
	if(delta != 0) {
		if(now - s_changeStart > 500ms || now >= s_changeShownUntil) {
			s_change = 0;
			s_changeStart = now;
		}
		s_change += delta;
		s_changeShownUntil = now + 2s;
	}
	
	if(s_change == 0 || now >= s_changeShownUntil) {
		return;
	}
	
	std::string text = (s_change > 0 ? "+" : "-") + std::to_string(s_change > 0 ? s_change : -s_change);
	const Color color = (s_change > 0) ? Color(64, 220, 64) : Color(230, 60, 50);
	const Vec2f size = Vec2f(hFontInGame->getTextSize(text).size());
	// Left of the purse at its bottom, under the amount shown by a tap; kept on the canvas
	const Vec2f pos(std::max(m_dualTextRight - size.x, 0.f), std::max(m_rect.bottom - 2.f - size.y, 0.f));
	hFontInGame->draw(Vec2i(pos), text, color);
}

namespace {

// Dual screen (owner decision 21.10): the experience gained lately and the level it reached, see dualNoteExperienceGain
long g_dualXpGain = 0;
short g_dualXpLevel = 0;
// Noted but not drawn yet (a cutscene, a frame without the HUD): the time shown starts when it can be seen
bool g_dualXpPending = false;
bool g_dualXpLevelPending = false;
PlatformInstant g_dualXpShownUntil = 0;
PlatformInstant g_dualXpLevelShownUntil = 0;

struct DualDamageNotification {
	std::string target;
	std::string name;
	float damage = 0.f;
	int resource = 0; // 0 damage, 1 health gained, 2 mana gained
	PlatformInstant lastHit = 0;
	PlatformInstant shownAt = 0;
	bool shown = false;
};

std::vector<DualDamageNotification> g_dualDamageNotifications;
const size_t DualDamageMaxPending = 64;
const size_t DualDamageMaxVisible = 5;
const PlatformDuration DualDamageShowTime = 1400ms;
const PlatformDuration DualDamageFadeTime = 400ms;
const PlatformDuration DualDamageMergeTime = 250ms;

static void expireDualDamageNotifications(PlatformInstant now) {
	g_dualDamageNotifications.erase(std::remove_if(g_dualDamageNotifications.begin(), g_dualDamageNotifications.end(),
		[now](const DualDamageNotification & entry) {
			return entry.shown && (now < entry.shownAt || now >= entry.shownAt + DualDamageShowTime);
		}), g_dualDamageNotifications.end());
}

static std::string damageNotificationText(const DualDamageNotification & entry, Font & font) {
	std::ostringstream amount;
	amount << std::fixed << std::setprecision(1) << entry.damage;
	std::string value = amount.str();
	if(value.size() > 2 && value.substr(value.size() - 2) == ".0") value.resize(value.size() - 2);
	if(entry.damage < 0.1f) value = "<0.1";
	const std::string suffix = (entry.resource ? ": +" : ": -") + value;
	std::string name = entry.name;
	if(font.getTextSize(name + suffix).width() <= 360) return name + suffix;
	// Remove complete UTF-8 characters; the damage itself is always retained even for a long NPC name.
	while(!name.empty() && font.getTextSize(name + "..." + suffix).width() > 360) {
		size_t end = name.size() - 1;
		while(end > 0 && (static_cast<unsigned char>(name[end]) & 0xc0) == 0x80) --end;
		name.resize(end);
	}
	return name + "..." + suffix;
}

const PlatformDuration DualXpShowTime = 2s;
const PlatformDuration DualXpLevelShowTime = 3s;
const PlatformDuration DualXpFadeTime = 500ms;

} // anonymous namespace

void dualNoteExperienceGain(long xp, short levelBefore) {
	
	if(!g_dualScreenLayout || xp <= 0) {
		return;
	}
	
	// Gains while the number is up add to it (+40 then +40 shows +80), and keep it up for the whole time again
	const PlatformInstant now = g_platformTime.frameStart();
	if(!g_dualXpPending && now >= g_dualXpShownUntil) {
		g_dualXpGain = 0;
	}
	g_dualXpGain += xp;
	g_dualXpPending = true;
	
	if(player.level > levelBefore) {
		g_dualXpLevel = player.level;
		g_dualXpLevelPending = true;
	}
	
}

static void dualNoteCombatAmount(std::string key, std::string name, float damage, int resource) {
	if(!g_dualScreenLayout || !std::isfinite(damage) || damage <= 0.f) return;
	const PlatformInstant now = g_platformTime.frameStart();
	expireDualDamageNotifications(now);
	for(auto it = g_dualDamageNotifications.rbegin(); it != g_dualDamageNotifications.rend(); ++it) {
		if(it->target == key && it->resource == resource && (!it->shown || now - it->lastHit <= DualDamageMergeTime)) {
			it->damage += damage;
			it->lastHit = now;
			return;
		}
	}
	if(g_dualDamageNotifications.capacity() < DualDamageMaxPending) {
		g_dualDamageNotifications.reserve(DualDamageMaxPending);
	}
	if(g_dualDamageNotifications.size() == DualDamageMaxPending) {
		g_dualDamageNotifications.erase(g_dualDamageNotifications.begin());
	}
	DualDamageNotification entry;
	entry.target = std::move(key);
	entry.resource = resource;
	entry.name = std::move(name);
	entry.damage = damage;
	entry.lastHit = now;
	g_dualDamageNotifications.push_back(std::move(entry));
}

void dualNoteNpcDamage(const Entity & npc, float damage) {
	if(!g_dualScreenLayout || damage <= 0.f) return;
	dualNoteCombatAmount(npc.idString(), std::string(getLocalised(npc.locname, npc.className())), damage, 0);
}

void dualNotePlayerResourceGain(float amount, bool mana) {
	if(!g_dualScreenLayout || amount <= 0.f) return;
	dualNoteCombatAmount(mana ? "player_gain_mana" : "player_gain_health",
	    std::string(getLocalised(mana ? "system_gain_mana" : "system_gain_health", mana ? "Mana" : "Health")),
	    amount, mana ? 2 : 1);
}

void clearDualDamageNotifications() {
	g_dualDamageNotifications.clear();
}

void clearDualExperienceGain() {
	clearDualDamageNotifications();
	g_dualXpGain = 0;
	g_dualXpLevel = 0;
	g_dualXpPending = false;
	g_dualXpLevelPending = false;
	g_dualXpShownUntil = 0;
	g_dualXpLevelShownUntil = 0;
}

void drawDualExperienceGain() {
	
	if(!g_dualScreenLayout || ARXmenu.mode() != Mode_InGame) {
		return;
	}
	
	const PlatformInstant now = g_platformTime.frameStart();
	expireDualDamageNotifications(now);
	if(g_dualXpPending) {
		g_dualXpShownUntil = now + DualXpShowTime;
		g_dualXpPending = false;
	}
	if(g_dualXpLevelPending) {
		g_dualXpLevelShownUntil = now + DualXpLevelShowTime;
		g_dualXpLevelPending = false;
	}
	
	// Bottom up from above the item hint (or the bottom margin), right-aligned with it: the gain, the level over it.
	// The NPC label stays at the top of the screen, the crosshair in its middle.
	std::string lines[2];
	PlatformInstant until[2];
	Color colors[2];
	size_t count = 0;
	if(g_dualXpGain > 0 && now < g_dualXpShownUntil) {
		lines[count] = "+" + std::to_string(g_dualXpGain) + " "
		               + std::string(getLocalised("system_3ds_xp_gain", "experience"));
		until[count] = g_dualXpShownUntil;
		colors[count] = Color(255, 208, 64);
		count++;
	}
	if(g_dualXpLevel > 0 && now < g_dualXpLevelShownUntil) {
		lines[count] = std::string(getLocalised("system_3ds_level_reached", "Level")) + " "
		               + std::to_string(g_dualXpLevel) + "!";
		until[count] = g_dualXpLevelShownUntil;
		colors[count] = Color(255, 236, 150);
		count++;
	}
	if(count == 0 && g_dualDamageNotifications.empty()) {
		return;
	}
	
	Font * font = hFontInGame;
	const float right = 800.f - 18.f;
	const float padding = 4.f;
	float bottom = dualTopScreenHintTop() - 4.f;
	
	GRenderer->setLogical2DSize(Vec2i(800, 480));
	GRenderer->SetViewport(sceneViewportRect());
	GRenderer->SetScissor(Rect());
	UseRenderState baseState(render2D());
	
	for(size_t i = 0; i < count; i++) {
		const float fade = std::min(toMsf(until[i] - now) / toMsf(DualXpFadeTime), 1.f);
		const Vec2f size = Vec2f(font->getTextSize(lines[i]).size());
		const Vec2f pos(right - size.x, bottom - size.y);
		{
			// A light plate, so that the text reads over any scene
			UseRenderState state(render2D().blend(BlendSrcAlpha, BlendInvSrcAlpha));
			const Rectf plate(pos.x - padding - 2.f, pos.y - padding / 2.f, right + padding + 2.f, bottom + padding / 2.f);
			EERIEDrawBitmap(plate, 0.f, nullptr, Color(0, 0, 0, u8(120.f * fade)));
		}
		Color color = colors[i];
		color.a = u8(255.f * fade);
		font->draw(Vec2i(pos), lines[i], color);
		bottom = pos.y - padding - 2.f;
	}
	
	// Each area-effect target has its own entry. Pending rows begin their lifetime only when actually visible.
	for(size_t i = 0; i < std::min(DualDamageMaxVisible, g_dualDamageNotifications.size()); ++i) {
		DualDamageNotification & entry = g_dualDamageNotifications[i];
		const std::string text = damageNotificationText(entry, *font);
		const Vec2f size = Vec2f(font->getTextSize(text).size());
		if(bottom - size.y < 70.f) break;
		if(!entry.shown) {
			entry.shown = true;
			entry.shownAt = now;
		}
		const float remaining = toMsf(entry.shownAt + DualDamageShowTime - now);
		const float fade = glm::clamp(remaining / toMsf(DualDamageFadeTime), 0.f, 1.f);
		const float rise = 6.f * glm::clamp(toMsf(now - entry.shownAt) / toMsf(DualDamageShowTime), 0.f, 1.f);
		const Vec2f pos(right - size.x, bottom - size.y - rise);
		{
			UseRenderState state(render2D().blend(BlendSrcAlpha, BlendInvSrcAlpha));
			EERIEDrawBitmap(Rectf(pos.x - padding, pos.y - 1.f, right + padding, pos.y + size.y + 1.f),
			               0.f, nullptr, Color(0, 0, 0, u8(130.f * fade)));
		}
		const Color base = entry.resource == 1 ? Color(100, 240, 130)
		                 : entry.resource == 2 ? Color(100, 175, 255) : Color(255, 170, 100);
		font->draw(Vec2i(pos), text, Color(base.r, base.g, base.b, u8(255.f * fade)));
		bottom = pos.y - padding - 2.f;
	}
	
	GRenderer->setLogical2DSize(Vec2i(640, 480));
	GRenderer->SetViewport(uiToWindowRect(Rect(0, 0, 640, 480)));
}

CurrentTorchIconGui::CurrentTorchIconGui()
	: m_isActive(false)
	, m_tex(nullptr)
	, m_size(32.f, 64.f)
{ }

void CurrentTorchIconGui::init() { }

bool CurrentTorchIconGui::isVisible() {
	return !(player.Interface & INTER_COMBATMODE) && player.torch;
}

void CurrentTorchIconGui::updateRect(const Rectf & parent) {
	
	m_rect = createChild(parent, Anchor_TopLeft, m_size * m_scale, Anchor_BottomLeft);
	
	if(g_secondaryInventoryHud.rect().overlaps(m_rect)) {
		m_rect.move(g_secondaryInventoryHud.rect().right, 0.f);
	}
}

bool CurrentTorchIconGui::containsPos(const Vec2f & pos) {
	if(!isVisible()) return false;
	Rectf target = m_rect;
	if(g_dualScreenLayout) {
		// The visible 2D flame rises above the item icon. It belongs to the torch,
		// including for rune-stroke exclusion, rather than to the free drawing area.
		target.top -= 24.f * m_scale;
		target.left -= 4.f * m_scale;
		target.right += 4.f * m_scale;
	}
	return target.contains(pos);
}

void CurrentTorchIconGui::updateInput() {
	if(player.torch) {
		
		if(containsPos(Vec2f(uiMouse()))) {
			eMouseState = MOUSE_IN_TORCH_ICON;
			cursorSetInteraction();
			
			// Dual screen: the touch screen is always in cursor mode, the torch drags in the mouselook too
			if(!g_draggedEntity && (!PLAYER_MOUSELOOK_ON || g_dualScreenLayout) && DRAGGING) {
				player.torch->ignition = 1;
				setDraggedEntity(player.torch);
				g_draggedIconOffset = m_rect.topLeft() - Vec2f(uiMouse());
				arx_assert(!player.torch);
			} else {
				if(eeMouseDoubleClick1() && !COMBINE && !leftClickFromTouch()) {
					COMBINE = player.torch;
				}
				
				if(eeMouseUp2()) {
					ARX_PLAYER_ClickedOnTorch(player.torch);
					if(!g_dualScreenLayout) {
						TRUE_PLAYER_MOUSELOOK_ON = false;
					}
				}
			}
		}
	}
}

void CurrentTorchIconGui::update() {
	
	if(!isVisible()) {
		return;
	}
	
	if(g_note.isOpen() && g_secondaryInventoryHud.isVisible()
	   && (g_note.type() == Note::BigNote || g_note.type() == Note::Book)) {
		m_isActive = false;
		return;
	}
	m_isActive = true;
	
	m_tex = player.torch->m_icon;
	arx_assert(m_tex);
	
	if(m_quantizer.update(toMsf(g_gameTime.lastFrameDuration()) * 0.03f) < 1 || Random::getf() < 0.2f) {
		return;
	}
	
	Vec2f pos = m_rect.topLeft() + arx::linearRand(Vec2f(9.f, 0.f), Vec2f(12.f, 6.f)) * m_scale;
	spawn2DFireParticle(pos, m_scale);
	
}

void CurrentTorchIconGui::draw() {
	
	if(!isVisible()) {
		return;
	}
	
	EERIEDrawBitmap(m_rect, 0.001f, m_tex, Color::white);
	if(g_dualScreenLayout && COMBINE == player.torch) {
		drawDualFrame(m_rect, DualSelectedItemColor, 2.f * m_scale);
	}
	
}

ChangeLevelIconGui::ChangeLevelIconGui()
	: m_tex(nullptr)
	, m_size(32.f, 32.f)
	, m_intensity(1.f)
{ }

void ChangeLevelIconGui::init() {
	m_tex = TextureContainer::LoadUI("graph/interface/icons/change_lvl");
	arx_assert(m_tex);
}

bool ChangeLevelIconGui::isVisible() {
	return CHANGE_LEVEL_ICON != NoChangeLevel;
}

void ChangeLevelIconGui::update(const Rectf & parent) {
	m_rect = createChild(parent, Anchor_TopRight, m_size * m_scale, Anchor_TopRight);
	
	float wave = timeWaveSin(g_gameTime.now(), 100ms * glm::pi<float>());
	m_intensity = 0.9f - wave * 0.5f + Random::getf(0.f, 0.1f);
	m_intensity = glm::clamp(m_intensity, 0.f, 1.f);
}

void ChangeLevelIconGui::draw() {
	
	if(!isVisible())
		return;
	
	EERIEDrawBitmap(m_rect, 0.0001f, m_tex, Color::gray(m_intensity));
	
	if(m_rect.contains(Vec2f(uiMouse()))) {
		cursorSetInteraction();
		if(eeMouseUp1()) {
			CHANGE_LEVEL_ICON = ChangeLevelNow;
		}
	}
}


QuickSaveIconGui::QuickSaveIconGui()
	: m_duration(1s)
	, m_remainingTime(0)
{}

void QuickSaveIconGui::show() {
	m_remainingTime = m_duration;
}

void QuickSaveIconGui::hide() {
	m_remainingTime = 0;
}

void QuickSaveIconGui::update(const Rectf & parent) {
	
	if(m_remainingTime != 0) {
		if(m_remainingTime > g_gameTime.lastFrameDuration()) {
			m_remainingTime -= g_gameTime.lastFrameDuration();
		} else {
			m_remainingTime = 0;
		}
	}
	
	m_rect = createChild(parent, Anchor_TopLeft, Vec2f(48) * m_scale, Anchor_TopLeft);
	
}

void QuickSaveIconGui::draw() {
	
	if(m_remainingTime == 0) {
		return;
	}
	
	UseRenderState state(render2D().blend(BlendSrcColor, BlendOne).alphaCutout());
	
	// Flash the icon twice, starting at about 0.7 opacity
	float step = 1.f - (m_remainingTime / m_duration);
	float alpha = std::min(1.f, 0.6f * (std::sin(step * (7.f / 2.f * glm::pi<float>())) + 1.f));
	
	TextureContainer * tex = TextureContainer::LoadUI("graph/interface/icons/menu_main_save");
	arx_assert(tex);
	
	EERIEDrawBitmap(m_rect, 0.f, tex, Color::gray(alpha));
	
}

MemorizedRunesHud::MemorizedRunesHud()
	: m_size(0.f)
	, m_count(0)
{ }

void MemorizedRunesHud::update(const Rectf & parent) {
	int count = 0;
	int count2 = 0;
	for(long j = 0; j < 6; j++) {
		if(player.SpellToMemorize.iSpellSymbols[j] != RUNE_NONE) {
			count++;
		}
		if(SpellSymbol[j] != RUNE_NONE) {
			count2++;
		}
	}
	m_count = std::max(count, count2);
	
	m_size = Vec2f(m_count * 32, 32);
	
	m_rect = createChild(parent, Anchor_TopLeft, m_size * m_scale, Anchor_TopRight);
}

void MemorizedRunesHud::draw() {
	
	if(!(CurrSpellSymbol || player.SpellToMemorize.bSpell)) {
		return;
	}
	
	Vec2f pos = m_rect.topLeft();
	
	for(int i = 0; i < 6; i++) {
		bool bHalo = false;
		if(SpellSymbol[i] != RUNE_NONE) {
			if(SpellSymbol[i] == player.SpellToMemorize.iSpellSymbols[i]) {
				bHalo = true;
			} else {
				player.SpellToMemorize.iSpellSymbols[i] = SpellSymbol[i];
				for(int j = i + 1; j < 6; j++) {
					player.SpellToMemorize.iSpellSymbols[j] = RUNE_NONE;
				}
			}
		}
		if(player.SpellToMemorize.iSpellSymbols[i] != RUNE_NONE) {
			
			Vec2f size = Vec2f(32.f, 32.f) * m_scale;
			Rectf rect = Rectf(pos, size.x, size.y);
			
			TextureContainer * tc = gui::necklace.pTexTab[player.SpellToMemorize.iSpellSymbols[i]];
			
			if(bHalo) {
				ARX_INTERFACE_HALO_Render(Color3f(0.2f, 0.4f, 0.8f), HALO_ACTIVE, tc->getHalo(), pos, Vec2f(m_scale));
			}
			
			EERIEDrawBitmap(rect, 0, tc, Color::white);
			
			if(!player.hasRune(player.SpellToMemorize.iSpellSymbols[i])) {
				UseRenderState state(render2D().blend(BlendInvDstColor, BlendOne).alphaCutout());
				EERIEDrawBitmap(rect, 0, cursorMovable, Color::gray(0.8f));
			}
			
			pos.x += 32 * m_scale;
		}
	}
	if(g_gameTime.now() - player.SpellToMemorize.lTimeCreation > 30s) {
		player.SpellToMemorize.bSpell = false;
	}
}


HealthGauge::HealthGauge()
	: m_size(33.f, 80.f)
	, m_emptyTex(nullptr)
	, m_filledTex(nullptr)
	, m_amount(0.f)
{}

void HealthGauge::init() {
	m_emptyTex = TextureContainer::LoadUI("graph/interface/bars/empty_gauge_red");
	m_filledTex = TextureContainer::LoadUI("graph/interface/bars/filled_gauge_red");
	arx_assert(m_emptyTex);
	arx_assert(m_filledTex);
}

void HealthGauge::updateRect(const Rectf & parent) {
	m_rect = createChild(parent, Anchor_BottomLeft, m_size * m_scale, Anchor_BottomLeft);
	
	// Red gauge texures have a 2 pixel gap at the bottom,
	// tweak the position to hide it
	m_rect.move(0, 2.f * m_scale);
}

void HealthGauge::update() {
	
	m_amount = player.lifePool.current / player.lifePool.max;
	
	if(player.poison > 0.f) {
		float val = std::min(player.poison, 0.2f) * 5.f;
		m_color = Color::rgb(1.f - val, val, 0.f);
	} else {
		m_color = arrowHealingFlash() > 0.f ? Color(255, 70, 135) : Color::red;
	}
}

/*!
 * Dual screen: a tap on the life or mana gauge drinks a potion of that class from the player inventory, the same item
 * and event as the drink potion keys (owner: «при нажатии на показатели магии или жизней должны срабатывать зелья»).
 * Also in combat, as the keys. Returns false when nothing was drunk: no tap on the gauge, rune mode (the finger draws),
 * or no such potion, then the caller shows the amount as a click on the gauge does on the PC.
 */
static bool dualGaugeDrinkPotion(const Rectf & gauge, const Vec2f & mousePos, std::string_view potionClass) {

	if(!g_dualScreenLayout || !eeMouseDown1() || !gauge.contains(mousePos) || MAGICMODE || magicModeHeld()
	   || (player.Interface & INTER_PLAYERBOOK)) {
		// With the book open the gauges are not drawn (the book covers the bottom screen), so no tap on them
		return false;
	}

	// The same item and event as the potion keys
	return useInventoryItemWithLowestDurability(potionClass);
}

void HealthGauge::updateInput(const Vec2f & mousePos) {
	// Owner decision (19.10): poisoned (the gauge is green), the tap first drinks a cure poison potion if there is one,
	// the potion of the drink cure key (potion_purple), else a life potion
	if(player.poison > 0.f && getInventoryItemWithLowestDurability("potion_purple")) {
		// A temporarily busy antidote must not cause an accidental health-potion use.
		dualGaugeDrinkPotion(m_rect, mousePos, "potion_purple");
		return;
	}
	// Owner decision (19.10): a full gauge drinks nothing (the cure poison above still does)
	const bool lifeFull = player.lifePool.current >= player.lifePool.max - 0.5f;
	if(g_dualScreenLayout && lifeFull && player.poison <= 0.f && eeMouseDown1() && m_rect.contains(mousePos)) {
		return;
	}
	if(dualGaugeDrinkPotion(m_rect, mousePos, "potion_life")) {
		return;
	}
	if(!(player.Interface & INTER_COMBATMODE)) {
		if(m_rect.contains(mousePos)) {
			if(eeMouseDown1()) {
				std::stringstream ss;
				ss << util::to<int>(player.lifePool.current);
				notification_add(ss.str());
			}
		}
	}
}

void HealthGauge::draw() {
	
	EERIEDrawBitmap2DecalY(m_rect, 0.f, m_filledTex, m_color, (1.f - m_amount));
	EERIEDrawBitmap(m_rect, 0.001f, m_emptyTex, Color::white);
}


ManaGauge::ManaGauge()
	: m_size(33.f, 80.f)
	, m_emptyTex(nullptr)
	, m_filledTex(nullptr)
	, m_amount(0.f)
{ }

void ManaGauge::init() {
	m_emptyTex = TextureContainer::LoadUI("graph/interface/bars/empty_gauge_blue");
	m_filledTex = TextureContainer::LoadUI("graph/interface/bars/filled_gauge_blue");
	arx_assert(m_emptyTex);
	arx_assert(m_filledTex);
}

void ManaGauge::update(const Rectf & parent) {
	
	m_rect = createChild(parent, Anchor_BottomRight, m_size * m_scale, Anchor_BottomRight);
	
	m_amount = player.manaPool.current / player.manaPool.max;
}

void ManaGauge::updateInput(const Vec2f & mousePos) {
	// Owner decision (19.10): a full gauge drinks nothing
	const bool manaFull = player.manaPool.current >= player.manaPool.max - 0.5f;
	if(g_dualScreenLayout && manaFull && eeMouseDown1() && m_rect.contains(mousePos)) {
		return;
	}
	if(dualGaugeDrinkPotion(m_rect, mousePos, "potion_mana")) {
		return;
	}
	if(!(player.Interface & INTER_COMBATMODE)) {
		if(m_rect.contains(mousePos)) {
			if(eeMouseDown1()) {
				std::stringstream ss;
				ss << util::to<int>(player.manaPool.current);
				notification_add(ss.str());
			}
		}
	}
}

void ManaGauge::draw() {
	
	EERIEDrawBitmap2DecalY(m_rect, 0.f, m_filledTex, Color::white, (1.f - m_amount));
	EERIEDrawBitmap(m_rect, 0.001f, m_emptyTex, Color::white);
}


MecanismIcon::MecanismIcon()
	: m_iconSize(32.f, 32.f)
	, m_tex(nullptr)
	, m_timeToDraw(0)
	, m_nbToDraw(0)
{ }

void MecanismIcon::init() {
	m_tex = TextureContainer::LoadUI("graph/interface/cursors/mecanism");
	arx_assert(m_tex);
	
	reset();
}

void MecanismIcon::reset() {
	m_timeToDraw = 0;
	m_nbToDraw = 0;
}

void MecanismIcon::update() {
	m_color = Color::white;
	if(m_timeToDraw > 300ms) {
		m_color = Color::black;
		if(m_timeToDraw > 400ms) {
			m_timeToDraw = 0;
			m_nbToDraw++;
		}
	}
	m_timeToDraw += g_gameTime.lastFrameDuration();
	
	m_rect = createChild(Rectf(g_size), Anchor_TopLeft, m_iconSize * m_scale, Anchor_TopLeft);
}

void MecanismIcon::draw() {
	
	if(m_nbToDraw >= 3) {
		return;
	}
	
	UseRenderState state(render2D().blendAdditive());
	
	EERIEDrawBitmap(m_rect, 0.01f, m_tex, m_color);
}


ScreenArrows::ScreenArrows()
	: m_horizontalArrowSize(8, 16)
	, m_verticalArrowSize(16, 8)
	, m_arrowLeftTex(nullptr)
	, fArrowMove(0.f)
{ }

void ScreenArrows::init() {
	m_arrowLeftTex = TextureContainer::LoadUI("graph/interface/icons/arrow_left");
	arx_assert(m_arrowLeftTex);
}

void ScreenArrows::update() {
	
	if(!config.input.borderTurning) {
		return;
	}
	
	fArrowMove += .5f * toMsf(g_platformTime.lastFrameDuration());
	if(fArrowMove > 180.f) {
		fArrowMove = 0.f;
	}
	
	float fMove = glm::abs(glm::sin(glm::radians(fArrowMove))) * m_horizontalArrowSize.x * m_scale * .5f;
	
	const Rectf parent = createChild(Rectf(g_size), Anchor_Center, Vec2f(g_size.size()) - Vec2f(fMove), Anchor_Center);
	m_left   = createChild(parent, Anchor_LeftCenter,   m_horizontalArrowSize * m_scale, Anchor_LeftCenter);
	m_right  = createChild(parent, Anchor_RightCenter,  m_horizontalArrowSize * m_scale, Anchor_RightCenter);
	m_top    = createChild(parent, Anchor_TopCenter,    m_verticalArrowSize * m_scale,   Anchor_TopCenter);
	m_bottom = createChild(parent, Anchor_BottomCenter, m_verticalArrowSize * m_scale,   Anchor_BottomCenter);
	
}

void ScreenArrows::draw() {
	
	if(!config.input.borderTurning) {
		return;
	}
	
	UseRenderState state(render2D().blendAdditive());
	
	Color lcolor = Color::gray(0.5f);
	
	EERIEDrawBitmap(m_left, 0.01f, m_arrowLeftTex, lcolor);
	EERIEDrawBitmapUVs(m_right,  .01f, m_arrowLeftTex, lcolor, Vec2f(1.f, 0.f), Vec2f(0.f, 0.f), Vec2f(1.f, 1.f), Vec2f(0.f, 1.f));
	EERIEDrawBitmapUVs(m_top,    .01f, m_arrowLeftTex, lcolor, Vec2f(0.f, 1.f), Vec2f(0.f, 0.f), Vec2f(1.f, 1.f), Vec2f(1.f, 0.f));
	EERIEDrawBitmapUVs(m_bottom, .01f, m_arrowLeftTex, lcolor, Vec2f(1.f, 1.f), Vec2f(1.f, 0.f), Vec2f(0.f, 1.f), Vec2f(0.f, 0.f));
}


void PrecastSpellsGui::PrecastSpellIconSlot::update(const Rectf & rect, TextureContainer * tc, Color color, PrecastHandle precastIndex) {
	m_rect = rect;
	m_tc = tc;
	m_color = color;
	m_precastIndex = precastIndex;
}

void PrecastSpellsGui::PrecastSpellIconSlot::updateInput() {
	if(BLOCK_PLAYER_CONTROLS) return;
	
	if(m_rect.contains(Vec2f(uiMouse()))) {
		
		cursorSetInteraction();
		if(g_dualScreenLayout && leftClickFromTouch() && (eeMouseDown1() || eeMouseDoubleClick1())) {
			ARX_SPELLS_Precast_Launch(m_precastIndex);
			return; // The selecting press cannot launch again via the mouse double-click path.
		}
		
		if(eeMouseUp1() && g_precast[m_precastIndex].typ >= 0) {
			notification_add(std::string(spellicons[g_precast[m_precastIndex].typ].name));
		}
		
		if(eeMouseDoubleClick1()) {
			ARX_SPELLS_Precast_Launch(m_precastIndex);
		}
		
	}
	
}

void PrecastSpellsGui::PrecastSpellIconSlot::draw() const {
	EERIEDrawBitmap(m_rect, 0.01f, m_tc, m_color);
}

PrecastSpellsGui::PrecastSpellsGui()
	: m_iconSize(24.f, 24.f)
{ }

bool PrecastSpellsGui::isVisible() {
	return spellIconsVisible() && (!(player.Interface & INTER_PLAYERBOOK)
	                             || (g_dualScreenLayout && (player.Interface & INTER_COMBATMODE)));
}

void PrecastSpellsGui::updateRect(const Rectf & parent) {
	
	Vec2f size = m_iconSize * Vec2f(g_precast.size(), 1);
	
	m_rect = createChild(parent, Anchor_BottomRight, size * m_scale, Anchor_BottomLeft);
	
	if(g_playerInventoryHud.rect().overlaps(m_rect + Vec2f(0.0f, indicatorVertSpacing))) {
		m_rect.move(0.0f, g_playerInventoryHud.rect().top - parent.bottom - indicatorVertSpacing);
	}
}

void PrecastSpellsGui::update() {
	
	m_icons.clear();
	
	if(!isVisible()) {
		return;
	}
	
	float intensity = 1.f - PULSATE * 0.5f;
	intensity = glm::clamp(intensity, 0.f, 1.f);
	
	for(PrecastHandle handle : g_precast.handles()) {
		
		const PRECAST_STRUCT & precastSlot = g_precast[handle];
		
		float val = intensity;
		
		if(precastSlot.launch_time > 0 && g_gameTime.now() >= precastSlot.launch_time) {
			val *= (1.f - std::min((g_gameTime.now() - precastSlot.launch_time) / 1s, 1.f));
		}
		
		Color color = Color::rgb(0, val * 0.5f, val);
		
		Rectf childRect = createChild(m_rect, Anchor_BottomLeft, m_iconSize * m_scale, Anchor_BottomLeft);
		childRect.move(size_t(handle) * m_iconSize.x * m_scale, 0);
		
		SpellType typ = precastSlot.typ;
		
		TextureContainer * tc = spellicons[typ].tc;
		arx_assert(tc);
		
		PrecastSpellIconSlot icon;
		icon.update(childRect, tc, color, handle);
		
		if(g_dualScreenLayout || !(player.Interface & INTER_COMBATMODE)) {
			icon.updateInput();
		}
		
		m_icons.push_back(icon);
		
	}
	
}

void PrecastSpellsGui::draw() {
	
	UseRenderState state(render2D().blendAdditive());
	
	for(PrecastSpellIconSlot & slot : m_icons) {
		slot.draw();
	}
	
}


void ActiveSpellsGui::ActiveSpellIconSlot::updateInput(const Vec2f & mousePos) {
	
	if(!m_abortable)
		return;
	
	if(m_rect.contains(mousePos)) {
		cursorSetInteraction();
		
		if(eeMouseUp1()) {
			if(spells[spellIndex]->m_type >= 0) {
				notification_add(std::string(spellicons[spells[spellIndex]->m_type].name));
			}
		}
		
		if(eeMouseDoubleClick1()) {
			ARX_SOUND_PlaySFX(g_snd.MAGIC_FIZZLE);
			spells.endSpell(spells[spellIndex]);
		}
	}
}

void ActiveSpellsGui::ActiveSpellIconSlot::draw() const {
	
	if(!m_flicker)
		return;
	
	EERIEDrawBitmap(m_rect, 0.01f, m_tc, m_color);
	
}

ActiveSpellsGui::ActiveSpellsGui()
	: m_texUnknown(nullptr)
	, m_slotSize(24.f, 24.f)
	, m_spacerSize(60.f, 50.f)
	, m_slotSpacerSize(0.f, 9.f)
	, m_flickNow(false)
	, m_flickTime(0)
	, m_flickInterval(PlatformDuration(1s) / 60)
{ }

void ActiveSpellsGui::init() {
	m_texUnknown = TextureContainer::Load("graph/interface/icons/spell_unknown");
	arx_assert(m_texUnknown);
}

void ActiveSpellsGui::update(const Rectf & parent) {
	
	float intensity = 1.f - PULSATE * 0.5f;
	intensity = glm::clamp(intensity, 0.f, 1.f);
	
	m_flickTime += g_platformTime.lastFrameDuration();
	
	if(m_flickTime >= m_flickInterval) {
		m_flickNow = !m_flickNow;
		while(m_flickTime >= m_flickInterval) {
			m_flickTime -= m_flickInterval;
		}
	}
	
	m_slots.clear();
	
	spellsByPlayerUpdate(intensity);
	spellsOnPlayerUpdate(intensity);
	
	if(g_dualScreenLayout && player.poison > 0.f) {
		ActiveSpellIconSlot poison;
		poison.m_tc = spellicons[SPELL_POISON_PROJECTILE].tc;
		poison.m_color = Color(100, 195, 80);
		poison.spellIndex = {};
		poison.m_flicker = true;
		poison.m_abortable = false;
		m_slots.push_back(poison);
	}

	if(g_dualScreenLayout) {
		if(player.Interface & INTER_COMBATMODE) {
			const combatHud::EffectGrid grid = combatHud::effectGrid(m_slots.size(), parent.width(), parent.height(),
			                                                         m_slotSize.x * m_scale, 6.f * m_scale);
			for(size_t i = 0; i < m_slots.size(); ++i) {
				const combatHud::Cell cell = grid.atRight(i, parent.right, parent.bottom + grid.edge * .5f);
				m_slots[i].m_rect = Rectf(Vec2f(cell.left, cell.top), cell.edge, cell.edge);
			}
			return;
		}
		// The first row shares the prepared spells' centre line, growing left from the bottom right.
		const Vec2f size = m_slotSize * m_scale;
		const float gap = 6.f * m_scale;
		Vec2f pos(parent.right - size.x, parent.bottom - size.y * 0.5f);
		for(ActiveSpellIconSlot & slot : m_slots) {
			if(pos.x < parent.left) {
				pos.x = parent.right - size.x;
				pos.y -= size.y + gap;
			}
			slot.m_rect = Rectf(pos, size.x, size.y);
			pos.x -= size.x + gap;
		}
		return;
	}

	Rectf spacer = createChild(parent, Anchor_TopRight, m_spacerSize * m_scale, Anchor_TopRight);
	Rectf siblingRect = spacer;
	
	for(ActiveSpellIconSlot & slot : m_slots) {
		
		Rectf slotRect = createChild(siblingRect, Anchor_BottomLeft, m_slotSize * m_scale, Anchor_TopLeft);
		Rectf slotSpacer = createChild(slotRect, Anchor_BottomLeft, m_slotSpacerSize * m_scale, Anchor_TopLeft);
		siblingRect = slotSpacer;
		
		slot.m_rect = slotRect;
	}
}

void ActiveSpellsGui::updateInput(const Vec2f & mousePos) {
	
	for(ActiveSpellIconSlot & slot : m_slots) {
		slot.updateInput(mousePos);
	}
}

void ActiveSpellsGui::draw() {
	
	UseRenderState state(render2D().blendAdditive());
	
	for(const ActiveSpellIconSlot & slot : m_slots) {
		slot.draw();
	}
}

bool ActiveSpellsGui::containsPos(const Vec2f & pos) const {

	for(const ActiveSpellIconSlot & slot : m_slots) {
		if(slot.m_rect.contains(pos)) {
			return true;
		}
	}

	return false;
}

void ActiveSpellsGui::spellsByPlayerUpdate(float intensity) {
	
	for(const Spell & spell : spells.byCaster(EntityHandle_Player)) {
		if(spellicons[spell.m_type].m_hasDuration) {
			ManageSpellIcon(spell, intensity, false);
		}
	}
	
}

void ActiveSpellsGui::spellsOnPlayerUpdate(float intensity) {
	
	for(const Spell & spell : spells) {
		
		if(std::find(spell.m_targets.begin(), spell.m_targets.end(), EntityHandle_Player) == spell.m_targets.end()) {
			continue;
		}
		
		if(spell.m_caster != EntityHandle_Player && spellicons[spell.m_type].m_hasDuration) {
			ManageSpellIcon(spell, intensity, true);
		}
		
	}
	
}

void ActiveSpellsGui::ManageSpellIcon(const Spell & spell, float intensity, bool flag) {
	
	Color color = (flag) ? Color::rgb(intensity, 0, 0) : Color::gray(intensity);
	
	bool flicker = true;
	
	if(spell.m_hasDuration) {
		if(player.manaPool.current < 20 || spell.m_duration - spell.m_elapsed < 2s) {
			flicker = m_flickNow;
		}
	} else {
		if(player.manaPool.current < 20) {
			flicker = m_flickNow;
		}
	}
	
	if(spell.m_type >= 0 && size_t(spell.m_type) < SPELL_TYPES_COUNT) {
		ActiveSpellIconSlot slot;
		slot.m_tc = spellicons[spell.m_type].tc;
		slot.m_color = color;
		slot.spellIndex = spell.m_thisHandle;
		slot.m_flicker = flicker;
		slot.m_abortable = (!flag && !(player.Interface & INTER_COMBATMODE));
		m_slots.push_back(slot);
	}
	
}


DamagedEquipmentGui::DamagedEquipmentGui()
	: m_size(64.f, 64.f)
{
	iconequip[0] = nullptr;
	iconequip[1] = nullptr;
	iconequip[2] = nullptr;
	iconequip[3] = nullptr;
	iconequip[4] = nullptr;
}

void DamagedEquipmentGui::init() {
	iconequip[0] = TextureContainer::LoadUI("graph/interface/icons/equipment_sword");
	iconequip[1] = TextureContainer::LoadUI("graph/interface/icons/equipment_shield");
	iconequip[2] = TextureContainer::LoadUI("graph/interface/icons/equipment_helm");
	iconequip[3] = TextureContainer::LoadUI("graph/interface/icons/equipment_chest");
	iconequip[4] = TextureContainer::LoadUI("graph/interface/icons/equipment_leggings");
	arx_assert(iconequip[0]);
	arx_assert(iconequip[1]);
	arx_assert(iconequip[2]);
	arx_assert(iconequip[3]);
	arx_assert(iconequip[4]);
}

void DamagedEquipmentGui::updateRect(const Rectf & parent) {
	m_rect = createChild(parent, Anchor_BottomRight, m_size * m_scale, Anchor_BottomLeft);
	
	if(g_playerInventoryHud.rect().overlaps(m_rect + Vec2f(0.0f, indicatorVertSpacing))) {
		m_rect.move(0.0f, g_playerInventoryHud.rect().top - parent.bottom - indicatorVertSpacing);
	}
	
	if(g_secondaryInventoryHud.rect().overlaps(m_rect  + Vec2f(0.0f, -indicatorHorizSpacing))) {
		m_rect.move(g_secondaryInventoryHud.rect().right - m_rect.left + indicatorHorizSpacing, 0.0f);
	}
}

void DamagedEquipmentGui::update() {
	if(cinematicBorder.isActive() || BLOCK_PLAYER_CONTROLS) {
		return;
	}
		
	if(player.Interface & INTER_INVENTORYALL) {
		return;
	}
	
	for(long i = 0; i < 5; i++) {
		
		m_colors[i] = Color::black;
		
		long eq = -1;
		switch(i) {
			case 0: eq = EQUIP_SLOT_WEAPON; break;
			case 1: eq = EQUIP_SLOT_SHIELD; break;
			case 2: eq = EQUIP_SLOT_HELMET; break;
			case 3: eq = EQUIP_SLOT_ARMOR; break;
			case 4: eq = EQUIP_SLOT_LEGGINGS; break;
			default: arx_unreachable();
		}
		
		Entity * io = entities.get(player.equiped[eq]);
		if(io) {
			float ratio = io->durability / io->max_durability;
			if(ratio <= 0.5f) {
				m_colors[i] = Color::rgb(1.f - ratio, ratio, 0);
			}
		}
		
	}
}

void DamagedEquipmentGui::draw() {
	
	UseRenderState state(render2D().blendAdditive());
	
	for(long i = 0; i < 5; i++) {
		if(m_colors[i] == Color::black) {
			continue;
		}
		
		EERIEDrawBitmap(m_rect, 0.001f, iconequip[i], m_colors[i]);
	}
	
}

StealthGauge::StealthGauge()
	: m_texture(nullptr)
	, m_visible(false)
	, m_size(32.f, 32.f)
{ }

void StealthGauge::init() {
	m_texture = TextureContainer::LoadUI("graph/interface/icons/stealth_gauge");
	arx_assert(m_texture);
}

void StealthGauge::updateRect(const Rectf & parent) {
	m_rect = createChild(parent, Anchor_TopRight, m_size * m_scale, Anchor_BottomLeft);
	
	if(g_playerInventoryHud.rect().overlaps(m_rect + Vec2f(0.0f, indicatorVertSpacing))) {
		m_rect.move(0.0f, g_playerInventoryHud.rect().top - parent.top - indicatorVertSpacing);
	}
	
	if(g_secondaryInventoryHud.rect().overlaps(m_rect  + Vec2f(0.0f, -indicatorHorizSpacing))) {
		m_rect.move(g_secondaryInventoryHud.rect().right - m_rect.left + indicatorHorizSpacing, 0.0f);
	}
}

void StealthGauge::update() {
	
	m_visible = false;
	
	if(!cinematicBorder.isActive() && !playerHasBurningBlade()) {
		float v = GetPlayerStealth();
		
		if(CURRENT_PLAYER_COLOR < v) {
			float t = v - CURRENT_PLAYER_COLOR;
			
			if(t >= 15) {
				v = 1.f;
			} else {
				v = (t * (1.0f / 15)) * 0.9f + 0.1f;
			}
			
			m_color = Color::gray(v);
			
			m_visible = true;
		}
	}
}

void StealthGauge::draw() {
	
	if(!m_visible) {
		return;
	}
	
	UseRenderState state(render2D().blendAdditive());
	
	EERIEDrawBitmap(m_rect, 0.01f, m_texture, m_color);
}

bool PLAYER_INTERFACE_SHOW = true;

PlayerInterfaceFader::PlayerInterfaceFader()
	: m_direction(0)
	, m_current(0)
{}

void PlayerInterfaceFader::reset() {
	m_direction = 0;
	PLAYER_INTERFACE_SHOW = true;
}

void PlayerInterfaceFader::resetSlid() {
	m_current = 0;
}

void PlayerInterfaceFader::requestFade(FadeDirection showhide, long smooth) {
	if(showhide == FadeDirection_Out) {
		InventoryOpenClose(2);
		g_playerBook.close();
		ARX_INTERFACE_NoteClose();
	} else if(g_dualScreenLayout && !(player.Interface & INTER_PLAYERBOOK)) {
		// Dual screen: the bag is the default content of the touch screen, so hiding the interface for a
		// cutscene (which closes it) must not leave the player without it afterwards
		InventoryOpenClose(1);
	}
	
	PLAYER_INTERFACE_SHOW = (showhide == FadeDirection_In);
	
	if(smooth) {
		if(showhide == FadeDirection_In) {
			m_direction = -1;
		} else {
			m_direction = 1;
		}
	} else {
		if(showhide == FadeDirection_In) {
			m_current = 0;
		} else {
			m_current = 1s;
		}
		
		lSLID_VALUE = m_current / 10ms;
	}
}

PlatformInstant SLID_START = 0; // Charging Weapon

void PlayerInterfaceFader::update() {
	
	if(PLAYER_INTERFACE_SHOW && !m_direction) {
		bool bOk = true;
		
		// Dual screen: the HUD has the touch screen to itself, it does not slide away in the mouselook
		if(TRUE_PLAYER_MOUSELOOK_ON && !g_dualScreenLayout) {
			if(!(player.Interface & INTER_COMBATMODE) && player.doingmagic != 2
			   && !g_secondaryInventoryHud.containsPos(uiMouse())
			   && !g_playerInventoryHud.containsPos(uiMouse())) {
				bOk = false;
				
				PlatformInstant t = g_platformTime.frameStart();
				if(t - SLID_START > 10s) {
					m_current += g_platformTime.lastFrameDuration();
					if(m_current > 1s) {
						m_current = 1s;
					}
					lSLID_VALUE = m_current / 10ms;
				} else {
					bOk = true;
				}
				
			}
		}
		
		if(bOk) {
			m_current -= g_platformTime.lastFrameDuration();
			
			if(m_current < 0) {
				m_current = 0;
			}
			
			lSLID_VALUE = m_current / 10ms;
		}
	}
	
	if(m_direction == 1) {
		m_current += g_platformTime.lastFrameDuration();
		
		if(m_current > 1s) {
			m_current = 1s;
			m_direction = 0;
		}
		lSLID_VALUE = m_current / 10ms;
	} else if(m_direction == -1) {
		m_current -= g_platformTime.lastFrameDuration();
		
		if(m_current < 0) {
			m_current = 0;
			m_direction = 0;
		}
		lSLID_VALUE = m_current / 10ms;
	}
}

//! Dual screen: a note is open on the touch screen in place of the bag and the HUD
static bool isDualNoteOpen() {
	return g_dualScreenLayout && g_note.isOpen();
}

void HudRoot::draw() {
	
	ARX_PROFILE(HudRoot::draw);
	
	if(player.lifePool.current <= 0) {
		return;
	}
	
	// Dual screen (owner decision): an open note takes the whole touch screen like the book, without the HUD over it
	if(isDualNoteOpen()) {
		return;
	}
	
	const Vec2f mousePos = Vec2f(uiMouse());
	const bool dualCombat = g_dualScreenLayout && (player.Interface & INTER_COMBATMODE);
	
	Rectf hudSlider = Rectf(g_size);
	hudSlider.left  -= lSLID_VALUE;
	hudSlider.right += lSLID_VALUE;



	g_secondaryInventoryHud.updateFader();
	g_secondaryInventoryHud.updateRect();
	g_secondaryInventoryHud.update();
	g_playerInventoryHud.updateRect();
	g_playerInventoryHud.update();
	mecanismIcon.update();
	screenArrows.update();

	// Dual screen: the open bag covers the bottom corners of the canvas, so the gauges (and the HUD anchored to them:
	// icon column, purse texts, torch, stealth) stand on the bag, where they can be seen and tapped. They follow the
	// bag as it slides (owner decision 20.10: hidden for combat or magic, opening, closing), down to the canvas bottom
	Rectf gaugeArea = hudSlider;
	if(g_dualScreenLayout && (player.Interface & INTER_INVENTORY)) {
		gaugeArea.bottom = std::min(g_playerInventoryHud.dualFreeArea(false).bottom, hudSlider.bottom);
	}

	Rectf aimArea(g_size);
	if(dualCombat) {
		const auto layout = combatHud::layout(float(g_size.width()), float(g_size.height()), 1.f, 0.f, float(g_size.width()));
		aimArea.bottom = layout.aimBottom + gaugeArea.bottom - float(g_size.height());
	}
	hitStrengthGauge.setScale(dualCombat ? 1.f : m_scale);
	hitStrengthGauge.updateRect(aimArea);
	hitStrengthGauge.update();
	m_combatEquipmentRect = Rectf(0.f, 0.f, 0.f, 0.f);

	// Dual screen: the large icon column takes the right edge, the change level icon (and the memorized runes left of
	// it) and the active spell icons stand left of the column
	Rectf rightOfColumn = Rectf(g_size);
	if(g_dualScreenLayout) {
		rightOfColumn.right -= 32.f * m_scale * DualHudIconZoom + 4.f * m_scale;
	}
	changeLevelIconGui.update(rightOfColumn);
	memorizedRunesHud.update(changeLevelIconGui.rect());

	quickSaveIconGui.update(Rectf(g_size));

	{
		Rectf spacer;
		spacer.left = healthGauge.rect().right;
		spacer.bottom = g_dualScreenLayout ? gaugeArea.bottom : float(g_size.bottom);
		spacer.top = spacer.bottom - indicatorVertSpacing;
		spacer.right = spacer.left + indicatorHorizSpacing;
		stealthGauge.updateRect(spacer);
	}
	stealthGauge.update();
	
	damagedEquipmentGui.updateRect(stealthGauge.rect());
	if(player.torch && damagedEquipmentGui.rect().overlaps(currentTorchIconGui.rect())) {
		Vec2f offset = Vec2f(currentTorchIconGui.rect().right - stealthGauge.rect().right + indicatorHorizSpacing,
		                     0.0f);
		damagedEquipmentGui.updateRect(stealthGauge.rect() + offset);
	}
	damagedEquipmentGui.update();
	
	// Combat panels use the canvas text size even when the inventory HUD is scaled down.
	const float combatScale = 1.f;
	precastSpellsGui.setScale(dualCombat ? combatHud::preparedScale(m_scale) : m_scale);
	activeSpellsGui.setScale(m_scale * (g_dualScreenLayout ? 1.5f : 1.f));
	
	UseRenderState state(render2D());
	UseTextureState textureState(getInterfaceTextureFilter(), TextureStage::WrapClamp);
	
	if(player.Interface & INTER_COMBATMODE) {
		hitStrengthGauge.draw();
	}
	
	{
		ARX_PROFILE(HudRoot inventories);
		g_secondaryInventoryHud.draw();
		g_playerInventoryHud.draw();
		// Dual screen on the console: the frame of the D-Pad over the open inventories, on top of both
		g_dualInventoryCursor.draw();
	}

	if(FlyingOverIO  && !(player.Interface & INTER_COMBATMODE)
	   && !magicModeHeld()
	   && (!PLAYER_MOUSELOOK_ON || config.input.autoReadyWeapon != AlwaysAutoReadyWeapon)) {
		// Dual screen: the price goes into the item description on the top screen (updateDualItemHint)
		if((FlyingOverIO->ioflags & IO_ITEM) && !g_draggedEntity && !g_dualScreenLayout) {
			g_secondaryInventoryHud.drawItemPrice(m_scale);
		}
		cursorSetInteraction();
	}
	
	healthGauge.updateRect(gaugeArea);
	// Dual screen: the gauge taps are input, handled in updateInput()
	if(!g_dualScreenLayout) {
		healthGauge.updateInput(mousePos);
	}
	healthGauge.update();
	
	stealIconGui.updateRect(healthGauge.rect());
	
	damagedEquipmentGui.draw();
	
	if(!(player.Interface & INTER_COMBATMODE) && (player.Interface & INTER_MINIBACK)) {
		
		if(player.Interface & INTER_STEAL) {
			stealIconGui.draw();
		}
	}
	
	currentTorchIconGui.updateRect(stealIconGui.rect());
	currentTorchIconGui.update();
	currentTorchIconGui.draw();
	
	changeLevelIconGui.draw();
	
	quickSaveIconGui.draw();
	stealthGauge.draw();

	if((player.Interface & INTER_PLAYERBOOK) && !(player.Interface & INTER_COMBATMODE)) {
		ARX_PROFILE(HudRoot book);
		g_playerBook.manage();
	}
	
	memorizedRunesHud.draw();
	
	// Dual screen: the open book covers the bottom screen, the gauges in its lower corners would hide the page
	// corners (quest page buttons) and catch their taps
	const bool dualGaugesUnderBook = g_dualScreenLayout && (player.Interface & INTER_PLAYERBOOK);

	if(player.Interface & INTER_LIFE_MANA) {
		// The mana gauge rect is updated even while the gauge is hidden: the icon column is anchored to it
		manaGauge.update(gaugeArea);
		if(!g_dualScreenLayout) {
			manaGauge.updateInput(mousePos);
		}
		if(!dualGaugesUnderBook) {
			manaGauge.draw();
			healthGauge.draw();
		}

		if(bRenderInCursorMode) {
			if(!MAGICMODE && !(g_dualScreenLayout && magicModeHeld())) {
				mecanismIcon.draw();
			}
			screenArrows.draw();
		}
	}
	
	if(!(player.Interface & INTER_COMBATMODE) && (player.Interface & INTER_MINIBACK)) {
		
		{
			Rectf spacer = createChild(manaGauge.rect(), Anchor_TopRight, Vec2f(0, 3), Anchor_BottomRight);
			backpackIconGui.update(spacer);
		}
		
		{
			Rectf spacer = createChild(backpackIconGui.rect(), Anchor_TopRight, Vec2f(0, 3), Anchor_BottomRight);
			bookIconGui.update(spacer);
		}
		
		{
			Rectf spacer = createChild(bookIconGui.rect(), Anchor_TopRight, Vec2f(0, 3), Anchor_BottomRight);
			purseIconGui.update(spacer);
		}
		
		{
			Rectf spacer = createChild(purseIconGui.rect(), Anchor_TopRight, Vec2f(0, 3), Anchor_BottomRight);
			levelUpIconGui.update(spacer);
			if(g_dualScreenLayout && levelUpIconGui.rect().top < 0.f) {
				// Dual screen: the large icons leave no room above the purse, the level up icon goes left of it
				const Rectf purse = purseIconGui.rect();
				const Rectf levelUp = levelUpIconGui.rect();
				levelUpIconGui.setRect(Rectf(Vec2f(purse.left - 3.f * m_scale - levelUp.width(), purse.top),
				                             levelUp.width(), levelUp.height()));
			}
			if(g_dualScreenLayout) {
				// The texts of the purse go left of it, and left of the level up icon when that stands beside it
				float textRight = purseIconGui.rect().left - 6.f;
				const Rectf levelUp = levelUpIconGui.rect();
				const bool levelUpShown = player.Skill_Redistribute || player.Attribute_Redistribute;
				if(levelUpShown && levelUp.right <= purseIconGui.rect().left && levelUp.bottom > purseIconGui.rect().top
				   && levelUp.top < purseIconGui.rect().bottom) {
					textRight = levelUp.left - 6.f;
				}
				purseIconGui.setDualTextRight(textRight);
			}
		}
		
		backpackIconGui.draw();
		bookIconGui.draw();
		
		levelUpIconGui.draw();
		
		if(g_dualScreenLayout) {
			purseIconGui.drawGoldChange();
		}
		
		// Draw/Manage Gold Purse Icon
		if(player.gold > 0) {
			purseIconGui.draw();
		}
		
	}
	
	if(spellIconsVisible()) {
		// Keep the same horizontal anchors in and out of combat. The gauge/equipment
		// anchors move down with the disappearing bag, taking both groups of spells along.
		precastSpellsGui.updateRect(damagedEquipmentGui.rect());
		precastSpellsGui.update();
		Rectf activeSpellsArea = hudSlider;
		if(g_dualScreenLayout) {
			activeSpellsArea.right = std::min(activeSpellsArea.right, rightOfColumn.right);
			activeSpellsArea.left = precastSpellsGui.rect().right + 8.f * m_scale;
			activeSpellsArea.bottom = precastSpellsGui.rect().center().y;
		}
		if(dualCombat) {
			const combatHud::Layout layout = combatHud::layout(float(g_size.width()), float(g_size.height()), combatScale,
			                                                       healthGauge.rect().right, manaGauge.rect().left);
			const float slide = gaugeArea.bottom - float(g_size.height());
			if(!combatEquipmentStatus().effects.empty()) {
				m_combatEquipmentRect = Rectf(layout.split, layout.rowTop + slide, layout.right, layout.rowBottom + slide);
				drawCombatEquipmentStatus(m_combatEquipmentRect, combatScale);
			}
			activeSpellsArea.top = std::min(layout.activeTop + slide, activeSpellsArea.bottom - 36.f * m_scale);
		}
		precastSpellsGui.draw();
		activeSpellsGui.update(activeSpellsArea);
		activeSpellsGui.updateInput(mousePos);
		activeSpellsGui.draw();
	}
	
}

void HudRoot::recalcScale() {
	setScale(getInterfaceScale(config.interface.hudScale, config.interface.hudScaleInteger));
}


void HudRoot::setScale(float scale) {
	HudItem::setScale(scale);
	
	hitStrengthGauge.setScale(scale);
	healthGauge.setScale(scale);
	stealIconGui.setScale(scale);
	currentTorchIconGui.setScale(scale);
	
	manaGauge.setScale(scale);
	backpackIconGui.setScale(scale);
	bookIconGui.setScale(scale);
	purseIconGui.setScale(scale);
	levelUpIconGui.setScale(scale);
	
	changeLevelIconGui.setScale(scale);
	memorizedRunesHud.setScale(scale);
	activeSpellsGui.setScale(scale * (g_dualScreenLayout ? 1.5f : 1.f));
	
	quickSaveIconGui.setScale(scale);
	mecanismIcon.setScale(scale);
	screenArrows.setScale(scale);
	
	stealthGauge.setScale(scale);
	damagedEquipmentGui.setScale(scale);
	precastSpellsGui.setScale(scale);
	
	g_playerInventoryHud.setScale(scale);
	g_secondaryInventoryHud.setScale(scale);
	
	if(g_dualScreenLayout) {
		// Larger icons and gauges for the touch screen, see DualHudIconZoom; the HUD anchored to them (steal, torch,
		// stealth, equipment, precast) keeps its size and follows their rectangles
		backpackIconGui.setScale(scale * DualHudIconZoom);
		bookIconGui.setScale(scale * DualHudIconZoom);
		purseIconGui.setScale(scale * DualHudIconZoom);
		levelUpIconGui.setScale(scale * DualHudIconZoom);
		healthGauge.setScale(scale * DualHudGaugeZoom);
		manaGauge.setScale(scale * DualHudGaugeZoom);
	}
}

float HudRoot::getScale() {
	return m_scale;
}

void HudRoot::init() {
	
	changeLevelIconGui.init();
	currentTorchIconGui.init();
	activeSpellsGui.init();
	damagedEquipmentGui.init();
	mecanismIcon.init();
	
	stealthGauge.init();
	screenArrows.init();
	
	healthGauge.init();
	manaGauge.init();
	bookIconGui.init();
	backpackIconGui.init();
	levelUpIconGui.init();
	stealIconGui.init();
	g_secondaryInventoryHud.init();
	g_playerInventoryHud.init();
	
	purseIconGui.init();
	
	hitStrengthGauge.init();
	
}

void HudRoot::updateInput() {
	// Dual screen: the HUD is hidden under an open note (see draw()), its icons and gauges take no taps
	if(isDualNoteOpen()) {
		return;
	}
	if(!BLOCK_PLAYER_CONTROLS) {
		if(!(player.Interface & INTER_COMBATMODE)) {
			// Dual screen: the touch screen is always in cursor mode, its icons work in the mouselook too
			if(!TRUE_PLAYER_MOUSELOOK_ON || g_dualScreenLayout) {

				currentTorchIconGui.updateInput();
				levelUpIconGui.updateInput();
				purseIconGui.updateInput();
				bookIconGui.updateInput();

				backpackIconGui.updateInput();


			}
			stealIconGui.updateInput();
		}
		// Dual screen: a tap on the life or mana gauge drinks a potion (see dualGaugeDrinkPotion); with the book
		// open the gauges are hidden under it and take no input at all
		if(g_dualScreenLayout && (player.Interface & INTER_LIFE_MANA) && !(player.Interface & INTER_PLAYERBOOK)
		   && player.lifePool.current > 0.f) {
			const Vec2f mousePos = Vec2f(uiMouse());
			healthGauge.updateInput(mousePos);
			manaGauge.updateInput(mousePos);
		}
	}
}

bool HudRoot::isCurrentTorchTouchTarget(const Vec2f & pos) {
	return !isDualNoteOpen() && !(player.Interface & INTER_PLAYERBOOK) && currentTorchIconGui.containsPos(pos);
}

bool HudRoot::isDualTouchTarget(const Vec2f & pos) {

	if(isDualNoteOpen()) {
		return false;
	}

	if((player.Interface & INTER_LIFE_MANA) && !(player.Interface & INTER_PLAYERBOOK)
	   && (healthGauge.rect().contains(pos) || manaGauge.rect().contains(pos))) {
		return true;
	}

	if(!(player.Interface & INTER_COMBATMODE) && (player.Interface & INTER_MINIBACK)) {
		if(backpackIconGui.rect().contains(pos) || bookIconGui.rect().contains(pos)) {
			return true;
		}
		if(player.gold > 0 && purseIconGui.rect().contains(pos)) {
			return true;
		}
		if((player.Skill_Redistribute || player.Attribute_Redistribute) && levelUpIconGui.rect().contains(pos)) {
			return true;
		}
		if((player.Interface & INTER_STEAL) && stealIconGui.rect().contains(pos)) {
			return true;
		}
	}

	if(isCurrentTorchTouchTarget(pos)) {
		return true;
	}

	if(CHANGE_LEVEL_ICON != NoChangeLevel && changeLevelIconGui.rect().contains(pos)) {
		return true;
	}

	if(g_dualScreenLayout && (player.Interface & INTER_COMBATMODE) && m_combatEquipmentRect.contains(pos)) return true;

	return spellIconsVisible()
	       && (precastSpellsGui.rect().contains(pos) || activeSpellsGui.containsPos(pos));
}

HudRoot g_hudRoot;
