/*
 * Copyright 2026 the Arx Libertatis 3DS port authors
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

#include "gui/MenuScene.h"

#include <array>
#include <cmath>
#include <memory>

#include "animation/Animation.h"
#include "core/Core.h"
#include "core/Config.h"
#include "core/GameTime.h"
#include "core/Localisation.h"
#include "game/Camera.h"
#include "game/Entity.h"
#include "game/EntityManager.h"
#include "game/Player.h"
#include "graphics/Draw.h"
#include "graphics/Math.h"
#include "graphics/RenderBatcher.h"
#include "graphics/Renderer.h"
#include "graphics/data/TextureContainer.h"
#include "graphics/particle/ParticleEffects.h"
#include "graphics/particle/ParticleManager.h"
#include "graphics/particle/ParticleTextures.h"
#include "graphics/texture/Texture.h"
#include "graphics/font/Font.h"
#include "gui/LoadLevelScreen.h"
#include "gui/Menu.h"
#include "gui/Speech.h"
#include "gui/Text.h"
#include "io/log/Logger.h"
#include "io/resource/PakReader.h"
#include "math/Random.h"
#include "scene/Interactive.h"
#include "scene/Light.h"
#include "scene/LinkedObject.h"
#include "scene/LoadLevel.h"
#include "scene/Scene.h"
#include "scene/GameSound.h"
#if ARX_HAVE_3DS
#include "platform/ctr/CtrSystem.h"
#endif

namespace {
bool campAttempted = false;
bool campActive = false;
unsigned campFrames = 0;
Camera campCamera;
float campElapsed = 0.f;
GameTime campSavedTime;
std::unique_ptr<TextureContainer> campStill;
GameInstant campNextSpeech = 0;
size_t campLine = 0;
int campConversation = -1;
int campLastConversation = -1;
EERIE_LIGHT * campFireLight = nullptr;

void animate(Entity & entity, const char * name) {
	res::path path = std::string("graph/obj3d/anims/npc/") + name + ".tea";
	if(ANIM_HANDLE * anim = EERIE_ANIMMANAGER_Load(path)) {
		entity.anims[ANIM_DEFAULT] = anim;
		changeAnimation(&entity, anim, EA_LOOP, true);
	}
	entity.gameFlags |= GFLAG_ISINTREATZONE;
	ResetVVPos(&entity);
}

bool load() {
	campAttempted = true;
	if(g_currentArea || !g_resources->getFile("graph/levels/menu/level15.dlf")) {
		return false;
	}
	campSavedTime = g_gameTime;
	campFrames = 0;
	campElapsed = 0.f;
	campConversation = campLastConversation = -1;
	campLine = 0;
	#if ARX_HAVE_3DS
	ctrAdaptiveQualityReset();
	#endif
	if(!DanaeLoadLevel(AreaId(15), true, true)) {
		DanaeClearLevel();
		g_requestLevelInit = false;
		g_gameTime = campSavedTime;
		LogWarning << "Menu camp could not be loaded";
		return false;
	}
	g_requestLevelInit = false;
	RestoreLastLoadedLightning();
	for(EERIE_LIGHT & light : g_staticLights) {
		if((light.extras & EXTRAS_FIREPLACE)
		   && glm::distance(light.pos, Vec3f(4995.f, 892.f, 7123.f)) < 200.f) {
			light.m_ignitionStatus = true;
			light.extras &= ~EXTRAS_STARTEXTINGUISHED;
			light.rgb = Color3f(1.f, 0.43f, 0.11f);
			light.fallstart = 130.f;
			light.fallend = 1050.f;
			light.intensity = 1.9f;
			light.ex_flicker = Color3f(0.12f, 0.18f, 0.25f);
			RecalcLight(&light);
			campFireLight = &light;
		}
	}
	g_particleTextures.init();
	g_renderBatcher.reset();
	campCamera.focal = 470.f;
	// Room culling uses half the camera depth (fZFogEnd), also on the 3DS.
	campCamera.cdepth = 6400.f;
	for(const char * id : { "goblin_base_0061", "goblin_base_0062" }) {
		if(Entity * actor = entities.getById(id)) {
			animate(*actor, std::string_view(id) == "goblin_base_0061"
							? "goblin_misc_fishing" : "goblin_misc_barbecue");
			actor->anims[ANIM_TALK_NEUTRAL] = EERIE_ANIMMANAGER_Load(
				"graph/obj3d/anims/npc/goblin_normal_talk_neutral_headonly.tea");
			if(std::string_view(id) == "goblin_base_0062") {
				actor->anims[ANIM_TALK_ANGRY] = EERIE_ANIMMANAGER_Load(
					"graph/obj3d/anims/npc/goblin_normal_talk_angry_headonly.tea");
			}
		}
	}
	if(Entity * fisher = entities.getById("goblin_base_0061")) {
		if(Entity * pole = entities.getById("pole_0003")) {
			linkEntities(*fisher, "primary_attach", *pole, "action point");
		}
	}
	// Visual part of goblin_base_0027's BARBECUE script, without its quest/timer logic.
	if(Entity * cook = entities.getById("goblin_base_0062")) {
		if(Entity * fire = entities.getById("fire_camp_0004")) {
			cook->pos = fire->pos + Vec3f(161.f, 8.f, -31.f);
			cook->lastpos = cook->initpos = cook->pos;
			cook->angle = Camera::getLookAtAngle(cook->pos, fire->pos);
			cook->angle.setPitch(0.f);
			ResetVVPos(cook);
		}
		Entity * fish = LoadInter_Ex("graph/obj3d/interactive/items/provisions/pole_with_fish/pole_with_fish",
									9001, cook->pos, cook->angle);
		if(fish && fish->obj && cook->obj) {
			fish->show = SHOW_FLAG_IN_SCENE;
			linkEntities(*cook, "primary_attach", *fish, "action point");
		}
	}
	LoadLevelScreenDestroy();
	// The preview has its own temporary timeline; intro/user pause flags must not freeze it.
	g_gameTime.reset(0);
	g_gameTime.resume(GameTime::PauseInitial | GameTime::PauseMenu);
	campNextSpeech = g_gameTime.now() + 3s;
	campActive = true;
	LogInfo << "Menu camp loaded (cropped level15, original fishing camp, no quest scripts)";
	return true;
}

// Draw at half scale across the entire top screen, including its right edge.
void drawMenuSupport() {
#if ARX_HAVE_3DS
	if(!g_dualScreenLayout) return;
	GRenderer->setLogical2DSize(Vec2i(800, 480));
	GRenderer->SetViewport(sceneViewportRect());
	GRenderer->SetScissor(Rect());
	UseRenderState state(render2D());
	UseTextureState textureState(TextureStage::FilterNearest, TextureStage::WrapClamp);
	// The existing 111 px QR has 37 modules including its quiet zone: 74 screen
	// pixels keeps every module exactly two pixels wide, without interpolation.
	if(TextureContainer * qr = TextureContainer::LoadUI("graph/interface/misc/qr_boosty")) {
		EERIEDrawBitmap(Rectf(Vec2f(636.f, 316.f), 148.f, 148.f), 0.001f, qr, Color::white);
	}
	const Color color(232, 204, 142);
	const std::string_view lines[] = {
		getLocalised("system_menu_support_news", "News, suggestions"),
		getLocalised("system_menu_support_project", "and project support"),
		"boosty.to/stepan_ports"
	};
	float y = 350.f;
	for(std::string_view line : lines) {
		const float x = 620.f - hFontInGame->getTextSize(line).width();
		ARX_UNICODE_DrawTextInRect(hFontInGame, Vec2f(x, y), 622.f, line, color);
		y += hFontInGame->getLineHeight();
	}
	GRenderer->setLogical2DSize(Vec2i(640, 480));
#endif
}

void capture() {
	Image image;
	#if ARX_HAVE_3DS
	image.create(400, 240, Image::Format_R8G8B8);
	if(!ctrCopyTopScreenRGB(image.getData(), 400, 240)) {
		return;
	}
	#else
	Image screen;
	if(!GRenderer->getSnapshot(screen)) {
		return;
	}
	image.create(400, 240, screen.getFormat());
	if(!image.copy(screen, 0, 0, 0, 0, 400, 240)) return;
	#endif
	if(!campStill) {
		campStill = std::make_unique<TextureContainer>("menu/camp-campStill", TextureContainer::NoInsert);
		campStill->m_pTexture = GRenderer->createTexture();
	}
	if(campStill->m_pTexture->create(image, 0)) {
		campStill->m_pTexture->upload();
		campStill->m_size = Vec2i(400, 240);
		campStill->uv = Vec2f(400, 240) / Vec2f(campStill->m_pTexture->getStoredSize());
	}
}
}

bool menuSceneActive() { return campActive; }

void menuSceneForgetLevel(bool allowReload) {
	if(!campActive) return;
	campActive = false;
	if(allowReload) campAttempted = false;
	campFireLight = nullptr;
	ARX_SPEECH_Reset();
	ARX_PARTICLES_ClearAll();
	g_particleManager.Clear();
	g_gameTime = campSavedTime;
	SetActiveCamera(&g_playerCamera);
}

void menuSceneShutdown() {
	menuSceneForgetLevel();
	campStill.reset();
}

bool menuSceneRender() {
	if(!campAttempted && !g_canResumeGame && ARXmenu.mode() == Mode_MainMenu) load();
	GRenderer->setLogical2DSize(Vec2i(640, 480));
	GRenderer->SetViewport(sceneViewportRect());
	GRenderer->SetScissor(Rect());
	if(!campActive) {
		if(!campStill || !campStill->m_pTexture || !campStill->m_pTexture->isUploaded()) return false;
		UseRenderState state(render2D().noBlend());
		EERIEDrawBitmap(Rectf(Vec2f(0.f), 640.f, 480.f), 0.001f, campStill.get(), Color::white);
		drawMenuSupport();
		return true;
	}
	// Capture a completed frame before drawing: the 3DS display transfer is asynchronous.
	if(campFrames == 30) capture();
	campFrames++;
	g_gameTime.resume(GameTime::PauseInitial | GameTime::PauseMenu
					  | GameTime::PauseCinematic | GameTime::PauseUser);
	g_gameTime.update(g_platformTime.lastFrameDuration());
	const float previousFrameDelay = g_framedelay;
	g_framedelay = toMsf(g_gameTime.lastFrameDuration());
	campElapsed += toMsf(g_platformTime.lastFrameDuration()) * 0.001f;
	if(campFireLight) {
		// Coherent, time-based firelight: the whole pool of light breathes together.
		campFireLight->intensity = 1.9f + 0.38f * std::sin(campElapsed * 7.1f)
									  + 0.22f * std::sin(campElapsed * 13.7f)
									  + 0.12f * std::sin(campElapsed * 3.3f);
	}
	// A slow out-and-back dolly, without a discontinuity at the loop seam.
	// Beside the water outlet, moved 15% toward the camp without changing the viewing direction.
	const Vec3f target(4900.f, 895.f, 7080.f);
	campCamera.m_pos = Vec3f(4645.f + 20.f * std::sin(campElapsed * 0.07f), 801.5f,
						   6544.5f + 15.f * std::cos(campElapsed * 0.07f));
	campCamera.lookAt(target);
	SetActiveCamera(&campCamera);
	PrepareCamera(&campCamera, sceneViewportRect());
	player.pos = campCamera.m_pos;
	g_renderBatcher.clear();
	for(Entity & entity : entities.inScene()) entity.gameFlags |= GFLAG_ISINTREATZONE;
	PrecalcIOLighting(campCamera.m_pos, campCamera.cdepth);
	// The extracted camp is one room with no portals or navigation.
	const bool collisions = USE_PLAYERCOLLISIONS;
	USE_PLAYERCOLLISIONS = false;
	ARX_SCENE_Update();
	USE_PLAYERCOLLISIONS = collisions;
	TreatBackgroundActions();
	GRenderer->Clear(Renderer::ColorBuffer | Renderer::DepthBuffer, Color::black);
	GRenderer->SetFogColor(Color::black);
	GRenderer->SetFogParams(2500.f, 3200.f);
	ARX_SCENE_Render();
	g_particleManager.Update(g_gameTime.lastFrameDuration());
	g_particleManager.Render();
	ARX_PARTICLES_Update();
	g_renderBatcher.render();
	const auto orientation = angleToFrontUpVec(campCamera.angle);
	ARX_SOUND_SetListener(campCamera.m_pos, orientation.first, orientation.second);
	ARX_SPEECH_Update();
	if(config.interface.showSubtitles) {
		for(const char * id : { "goblin_base_0061", "goblin_base_0062" }) {
			if(Entity * actor = entities.getById(id)) {
				if(Speech * speech = getSpeechForEntity(*actor)) {
					if(!speech->text.empty()) {
						GRenderer->SetViewport(sceneOverlayRect());
						g_textClipOnScene = true;
						ARX_UNICODE_DrawTextInRect(hFontInGame, Vec2f(20.f, 220.f), 620.f,
												  speech->text, Color::white);
						g_textClipOnScene = false;
						break;
					}
				}
			}
		}
	}
	if(g_gameTime.now() >= campNextSpeech) {
		struct Line {
			const char * actor;
			const char * text;
			long mood = ANIM_TALK_NEUTRAL;
			bool variants = false;
		};
		// Complete original JOKE_ZONE exchange, 0008 starts and 0007 replies.
		static constexpr Line prisonJoke[] = {
			{ "goblin_base_0061", "goblin_you_lost" },
			{ "goblin_base_0062", "goblin_you_lucky" },
			{ "goblin_base_0061", "goblin_here_joke" },
			{ "goblin_base_0062", "goblin_likes_joke" },
			{ "goblin_base_0061", "goblin_grey_gob" },
			{ "goblin_base_0062", "goblin_grrr_no", ANIM_TALK_ANGRY },
			{ "goblin_base_0061", "goblin_free_oxygen" },
			{ "goblin_base_0062", "goblin_not_really", ANIM_TALK_ANGRY },
			{ "goblin_base_0061", "goblin_sorry" }
		};
		// City guards 0024/0023: coded goblin chatter, laughter, the toilet joke.
		static constexpr Line cityBanter[] = {
			{ "goblin_base_0062", "goblin_chat" },
			{ "goblin_base_0061", "goblin_laugh", ANIM_TALK_NEUTRAL, true },
			{ "goblin_base_0062", "goblin_here_it_comes_again_laugh", ANIM_TALK_NEUTRAL, true }
		};
		static constexpr Line fishingBanter[] = {
			{ "goblin_base_0061", "goblin_big_fish" },
			{ "goblin_base_0062", "goblin_eat_rats_other" },
			{ "goblin_base_0061", "goblin_eat_rats_other2" },
			{ "goblin_base_0062", "goblin_eat_rats_other3" }
		};
		static constexpr Line idleBanter[] = {
			{ "goblin_base_0061", "goblin_misc", ANIM_TALK_NEUTRAL, true },
			{ "goblin_base_0062", "goblin_misc", ANIM_TALK_NEUTRAL, true }
		};
		struct Conversation { const Line * lines; size_t count; };
		static constexpr Conversation conversations[] = {
			{ prisonJoke, std::size(prisonJoke) },
			{ cityBanter, std::size(cityBanter) },
			{ fishingBanter, std::size(fishingBanter) },
			{ idleBanter, std::size(idleBanter) }
		};
		if(campConversation < 0) {
			int selection;
			do {
				const int roll = Random::get(0, 7);
				selection = roll < 3 ? 0 : roll < 5 ? 1 : roll < 7 ? 2 : 3;
			} while(selection == campLastConversation);
			campConversation = campLastConversation = selection;
			campLine = 0;
		}
		const Conversation & conversation = conversations[size_t(campConversation)];
		const Line & current = conversation.lines[campLine++];
		GameDuration duration = 2s;
		if(Entity * actor = entities.getById(current.actor)) {
			const SpeechFlags flags = current.variants ? SpeechFlags(ARX_SPEECH_FLAG_NOTEXT) : SpeechFlags();
			if(Speech * speech = ARX_SPEECH_AddSpeech(*actor, current.text, current.mood, flags)) {
				// Native sample selection records the chosen variant on the speaker.
				// Match subtitles to that exact sample, including after a language change.
				if(current.variants) {
					speech->text = std::string(getLocalisedVariant(current.text, actor->lastspeechflag));
					speech->flags &= ~ARX_SPEECH_FLAG_NOTEXT;
				}
				duration = speech->duration;
			}
		}
		const bool finished = campLine == conversation.count;
		const GameDuration gap = finished ? GameDuration(Random::get(6s, 12s)) : GameDuration(500ms);
		campNextSpeech = g_gameTime.now() + duration + gap;
		if(finished) campConversation = -1;
	}
	drawMenuSupport();
	// Menu pause is restored without advancing gameplay or running quest scripts.
	g_gameTime.pause(GameTime::PauseMenu);
	g_framedelay = previousFrameDelay;
	SetActiveCamera(&g_playerCamera);
	return true;
}
