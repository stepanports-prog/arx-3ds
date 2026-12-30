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

#include "gui/LoadLevelScreen.h"

#include <cstdio>
#include <string>

#include "Configure.h"

#include "core/Application.h"
#include "core/Core.h"
#include "platform/Time.h"
#include "game/Levels.h"
#include "graphics/Draw.h"
#include "graphics/DrawLine.h"
#include "graphics/Renderer.h"
#include "graphics/texture/TextureStage.h"
#include "graphics/data/TextureContainer.h"
#include "gui/Menu.h"
#include "gui/Text.h"
#include "graphics/font/Font.h"
#include "window/RenderWindow.h"
#if ARX_HAVE_3DS
#include "platform/ctr/CtrSystem.h"
#endif

static float PROGRESS_BAR_TOTAL = 0;
static float PROGRESS_BAR_COUNT = 0;
static float OLD_PROGRESS_BAR_COUNT = 0;

static AreaId g_lastLoadedArea;
static TextureContainer * g_loadingScreenImage = nullptr;
static TextureContainer * pbar = nullptr;
static AreaId g_lastArea;
static std::string g_loadingScreenLabel;

void LoadLevelScreenSetLabel(std::string_view label) {
	g_loadingScreenLabel = label;
}

void progressBarReset() {
	OLD_PROGRESS_BAR_COUNT = PROGRESS_BAR_COUNT = 0;
}

void progressBarSetTotal(float total) {
	PROGRESS_BAR_TOTAL = total;
}

void progressBarAdvance(float delta) {
	PROGRESS_BAR_COUNT += delta;
}

void LoadLevelScreen(AreaId area ) {
	
	if(area) {
		g_lastArea = area;
	} else if(g_lastArea) {
		area = g_lastArea;
	} else {
		return;
	}
	
	static PlatformInstant last_progress_bar_update = platform::getTime();
	
	#if ARX_HAVE_3DS
	// A redraw costs a frame on the 3DS (with the former wait for VBlank ~14 ms): at 16 ms loading a level drew
	// 314 frames, ~4.4 s of the 14.6 s spent on its entities. Five redraws per second are enough for a progress bar.
	constexpr auto updateInterval = 200ms;
	#else
	constexpr auto updateInterval = 16ms;
	#endif
	
	// only update if time since last update to progress bar > updateInterval
	// and progress bar's value has actually changed
	PlatformInstant now = platform::getTime();
	if(now - last_progress_bar_update > updateInterval && OLD_PROGRESS_BAR_COUNT != PROGRESS_BAR_COUNT) {
		
		UseTextureState textureState(TextureStage::FilterLinear, TextureStage::WrapClamp);
		
		float ratio = (PROGRESS_BAR_TOTAL > 0.f ? PROGRESS_BAR_COUNT / PROGRESS_BAR_TOTAL : 0);
		
		ratio = glm::clamp(ratio, 0.f, 1.f);

		GRenderer->Clear(Renderer::ColorBuffer);

		UseRenderState state(render2D().noBlend());

		if(g_dualScreenLayout) {
			// Dual screen: the loading picture belongs to the top screen, the touch screen is blanked
			// (both screens get drawn so that neither keeps its previous frame)
			GRenderer->setLogical2DSize(Vec2i(640, 480));
			GRenderer->SetScissor(Rect());
			GRenderer->SetViewport(uiToWindowRect(Rect(0, 0, 640, 480)));
			EERIEDrawFill2DRectDegrad(Vec2f(0.f, 0.f), Vec2f(640.f, 480.f), 0.f, Color::black, Color::black);
			// The 640x480 title art of level 10 fills the top screen like the title of the menu (cut off above and
			// below), the 320x390 pictures of the other levels stay whole in the 4:3 middle on black
			GRenderer->SetViewport((area == AreaId(10)) ? sceneFillRect() : sceneOverlayRect());
		}

		if(area == AreaId(10)) {
			pbar = TextureContainer::LoadUI("graph/interface/menus/load_full");
		} else {
			pbar = TextureContainer::LoadUI("graph/interface/menus/load_full_level");
		}
		
		if(area != g_lastLoadedArea) {
			#if ARX_HAVE_3DS
			// A level change starts, the old level stays loaded until DanaeClearLevel: its vertex buffers give back
			// their spare and second blocks before the loading picture takes its linear memory
			ctrLinearTrim();
			#endif
			delete g_loadingScreenImage, g_loadingScreenImage = nullptr;
			// The menu's art stays out of the level's memory. Level 10 shows the title art as its loading picture,
			// freed with it at the end of the load (LoadLevelScreenDestroy).
			ARX_Menu_ReleaseArt(area == AreaId(10));
			g_lastLoadedArea = area;
			res::path image = "graph/levels/level" + std::to_string(u32(area)) + "/loading";
			g_loadingScreenImage = TextureContainer::LoadUI(image, TextureContainer::NoColorKey);
		}
		
		float scale = minSizeRatio();
		
		if(g_loadingScreenImage) {
			
			Vec2f size = (area == AreaId(10)) ? Vec2f(640, 480) : Vec2f(320, 390);
			size *= scale;
			
			Vec2f pos = Vec2f(g_size.center());
			pos += -size * 0.5f;
			
			EERIEDrawBitmap(Rectf(pos, size.x, size.y), 0.001f, g_loadingScreenImage, Color::white);
			
		}
		
		if(pbar) {
			if(g_dualScreenLayout) {
				// The bar of level 10 lies in the part of the art cut off by the fill: draw every bar in the 4:3
				// middle, where it keeps its place on the screen and the same size for all levels
				GRenderer->SetViewport(sceneOverlayRect());
			}
			Vec2f pos = Vec2f(g_size.center());
			pos += Vec2f(-100 * scale, ((area == AreaId(10)) ? 221 : 35) * scale);

			Vec2f size = Vec2f(ratio * 200 * scale, 8 * scale);
			EERIEDrawBitmap_uv(Rectf(pos, size.x, size.y), 0.f, pbar, Color::white, 0.f, 0.f, ratio, 1.f);
		}

		if(!g_loadingScreenLabel.empty() && hFontInGame) {
			// Centred under the bar, in the same viewport
			Vec2f pos = Vec2f(g_size.center());
			pos.y += ((area == AreaId(10)) ? 221 : 35) * scale + 8 * scale + 4 * scale;
			pos.x -= float(hFontInGame->getTextSize(g_loadingScreenLabel).width()) / 2.f;
			hFontInGame->draw(int(pos.x), int(pos.y), g_loadingScreenLabel, Color::white);
		}

		if(g_dualScreenLayout) {
			GRenderer->SetViewport(uiToWindowRect(Rect(0, 0, 640, 480)));
		}

		mainApp->getWindow()->showFrame();
		
		OLD_PROGRESS_BAR_COUNT = PROGRESS_BAR_COUNT;
		last_progress_bar_update = now;
	}
}

void LoadLevelScreenDestroy() {
	
	delete g_loadingScreenImage, g_loadingScreenImage = nullptr;
	g_lastLoadedArea = { };
	g_lastArea = { };
	PROGRESS_BAR_TOTAL = 0;
	
}
