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

#include "window/CtrWindow.h"

#include "graphics/ctr/CtrRenderer.h"
#include "platform/ctr/CtrSystem.h"
#include "input/CtrInputBackend.h"
#include "io/log/Logger.h"

CtrWindow::CtrWindow()
	: m_input(nullptr)
	, m_minimizeOnFocusLost(Disabled)
	, m_destroyed(false)
{
	m_mode.resolution = Vec2i(720, 240);
	m_fullscreen = false;
	m_renderer = new CtrRenderer;
}

CtrWindow::~CtrWindow() {
	delete m_renderer;
	m_renderer = nullptr;
	delete m_input;
	m_input = nullptr;
	ctrSystemExit();
}

bool CtrWindow::initializeFramework() {
	if(!ctrSystemInit()) {
		LogCritical << "libctru or citro3d initialization failed";
		return false;
	}
	return true;
}

void CtrWindow::setTitle(const std::string & title) {
	m_title = title;
}

bool CtrWindow::setVSync(int vsync) {
	m_vsync = vsync;
	return true;
}

void CtrWindow::setFullscreenMode(const DisplayMode & mode) {
	(void)mode; // The 3DS has a fixed screen layout
}

void CtrWindow::setWindowSize(const Vec2i & size) {
	(void)size;
}

bool CtrWindow::setGamma(float gamma) {
	(void)gamma;
	return false;
}

bool CtrWindow::initialize() {
	m_input = new CtrInputBackend;
	if(!ctrRenderInit()) {
		LogCritical << "Could not create the 3DS render targets";
		return false;
	}
	ctrBeginFrame();
	m_renderer->initialize();
	m_renderer->afterResize();
	onCreate();
	onShow(true);
	onResize(m_mode.resolution); // lets AdjustUI pick the two-screen layout
	return true;
}

void CtrWindow::processEvents(bool waitForEvent) {
	(void)waitForEvent;
	if(!ctrSystemRunning() && !m_destroyed) {
		// APT closes the application (HOME menu "close", power off): not a request that may be refused, so
		// straight to onDestroy, which makes the game quit its main loop (onClose alone only asks the listeners;
		// the SDL windows follow it with onDestroy on SDL_QUIT)
		m_destroyed = true;
		onDestroy();
	}
	// The input backend is updated by Input::update() once per frame: a second update here would
	// re-scan the buttons and swallow every press/release edge before the engine reads it
}

void CtrWindow::showFrame() {
	ctrEndFrame();
	// APT is also polled here, between two frames, so that the HOME button, sleep and an exit request are seen
	// during a level load too (its loading screen calls showFrame, not processEvents). After an exit request
	// no new frame is begun, and the draws of the rest of the load are dropped.
	if(ctrSystemRunning()) {
		ctrBeginFrame();
	}
}

void CtrWindow::hide() { }

void CtrWindow::setMinimizeOnFocusLost(bool enabled) {
	m_minimizeOnFocusLost = enabled ? Enabled : Disabled;
}

Window::MinimizeSetting CtrWindow::willMinimizeOnFocusLost() {
	return m_minimizeOnFocusLost;
}

std::string CtrWindow::getClipboardText() {
	return std::string();
}

void CtrWindow::setClipboardText(const std::string & text) {
	(void)text;
}

void CtrWindow::allowScreensaver(bool allowed) {
	(void)allowed;
}

InputBackend * CtrWindow::getInputBackend() {
	return m_input;
}
