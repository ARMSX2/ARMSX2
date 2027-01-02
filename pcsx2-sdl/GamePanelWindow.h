// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

struct SDL_Window;
union SDL_Event;

namespace GamePanelWindow
{
	/// The Wayland window outlives the CPU thread. Only Watch runs on the graphics thread.
	void Watch(SDL_Window* game);
	bool Owns(SDL_Window* window);
	bool Handle(const SDL_Event& event);
	void Poll();
	void Shutdown();
}
