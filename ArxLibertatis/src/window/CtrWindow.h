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

#ifndef ARX_WINDOW_CTRWINDOW_H
#define ARX_WINDOW_CTRWINDOW_H

#include "window/RenderWindow.h"

class CtrInputBackend;

/*!
 * Window for the Nintendo 3DS.
 *
 * The two screens form one 720x240 surface: the top screen is x 0..400 and the
 * bottom (touch) screen is x 400..720. This keeps the coordinate scheme of the
 * desktop dual-screen test mode, so the UI code does not need a second path.
 */
class CtrWindow final : public RenderWindow {

public:

	CtrWindow();
	~CtrWindow() override;

	bool initializeFramework() override;
	void setTitle(const std::string & title) override;
	bool setVSync(int vsync) override;
	void setFullscreenMode(const DisplayMode & mode) override;
	void setWindowSize(const Vec2i & size) override;
	bool setGamma(float gamma = 1.f) override;
	bool initialize() override;
	void processEvents(bool waitForEvent) override;
	void showFrame() override;
	void hide() override;
	void setMinimizeOnFocusLost(bool enabled) override;
	MinimizeSetting willMinimizeOnFocusLost() override;

	std::string getClipboardText() override;
	void setClipboardText(const std::string & text) override;

	void allowScreensaver(bool allowed) override;

	InputBackend * getInputBackend() override;

private:

	CtrInputBackend * m_input;
	MinimizeSetting m_minimizeOnFocusLost;
	bool m_destroyed; //!< onDestroy() was sent for an APT exit request

};

#endif // ARX_WINDOW_CTRWINDOW_H
