// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanelWindow.h"
#include "KotlinUI.h"
#include "common/Console.h"
#include "pcsx2/VMManager.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <string>
#include <utility>

namespace
{
	std::atomic<SDL_Window*> s_game{nullptr};
	SDL_Window* s_window = nullptr;
	SDL_DisplayID s_target = 0;
	KotlinUI::Panel s_panel;
	bool s_discover = true;
	bool s_checked = false;
	bool s_connected = false;
	bool s_redraw = false;
	bool s_presented = false;
	u64 s_next = 0;
	u64 s_press = 0;
	SDL_FingerID s_finger = 0;

	void Restore()
	{
		if (std::exchange(s_presented, false))
			s_panel.Presented(false);
	}

	void Close()
	{
		Restore();
		if (s_window)
		{
			// A disappearing output can move the fullscreen panel over the game
			// and give it focus during SDL_DestroyWindow.
			SDL_Window* const game = s_game.load(std::memory_order_acquire);
			SDL_Window* const focus = SDL_GetKeyboardFocus();
			const bool ours = focus == game || focus == s_window;
			SDL_DestroyWindow(std::exchange(s_window, nullptr));
			if (ours && SDL_GetKeyboardFocus() != game)
				SDL_RaiseWindow(game);
		}
		s_finger = 0;
		s_press = 0;
	}

	void Disconnect()
	{
		Close();
		if (std::exchange(s_connected, false))
			s_panel.Update(false);
		s_target = 0;
		s_checked = false;
	}

	void Discover(SDL_Window* game)
	{
		s_discover = false;
		Disconnect();
		int count = 0;
		SDL_DisplayID* displays = SDL_GetDisplays(&count);
		if (displays && count == 2)
		{
			const SDL_DisplayID current = SDL_GetDisplayForWindow(game);
			if (current == displays[0] || current == displays[1])
				s_target = current == displays[0] ? displays[1] : displays[0];
		}
		SDL_free(displays);
	}

	bool Create()
	{
		const SDL_PropertiesID props = SDL_CreateProperties();
		if (!props)
			return false;
		const int center = SDL_WINDOWPOS_CENTERED_DISPLAY(s_target);
		SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, "ARMSX2 Dashboard");
		SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, center);
		SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, center);
		SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, s_panel.WIDTH);
		SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, s_panel.HEIGHT);
		SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_FOCUSABLE_BOOLEAN, false);
		SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_FULLSCREEN_BOOLEAN, true);
		// On Wayland even a non-focusable window can request an activation token on show.
		const char* const hint = SDL_GetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN);
		const bool had_hint = hint != nullptr;
		const std::string previous = had_hint ? hint : "";
		SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "0");
		s_window = SDL_CreateWindowWithProperties(props);
		if (had_hint)
			SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, previous.c_str());
		else
			SDL_ResetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN);
		SDL_DestroyProperties(props);
		return s_window != nullptr;
	}

	SDL_Rect Bounds(int w, int h)
	{
		const int width = std::min(w, h * s_panel.WIDTH / s_panel.HEIGHT);
		const int height = std::min(h, w * s_panel.HEIGHT / s_panel.WIDTH);
		return {(w - width) / 2, (h - height) / 2, width, height};
	}

	bool Draw()
	{
		SDL_Surface* const out = SDL_GetWindowSurface(s_window);
		if (!out)
			return false;
		const SDL_Rect area = Bounds(out->w, out->h);
		SDL_Surface* const image = SDL_CreateSurfaceFrom(s_panel.WIDTH, s_panel.HEIGHT, SDL_PIXELFORMAT_ARGB8888,
			s_panel.pixels.data(), s_panel.WIDTH * sizeof(u32));
		if (!image)
			return false;
		const bool drawn = SDL_SetSurfaceBlendMode(image, SDL_BLENDMODE_NONE) &&
			SDL_FillSurfaceRect(out, nullptr, SDL_MapSurfaceRGB(out, 0, 0, 0)) &&
			SDL_BlitSurfaceScaled(image, nullptr, out, &area, SDL_SCALEMODE_LINEAR);
		SDL_DestroySurface(image);
		return drawn && s_panel.Current() && SDL_UpdateWindowSurface(s_window);
	}

	void Tap(float x, float y, bool normalized, u64 time)
	{
		const u64 press = std::exchange(s_press, 0);
		int w, h;
		if (!press || !s_presented || !s_panel.Current() || !SDL_GetWindowSize(s_window, &w, &h))
			return;
		if (normalized)
		{
			x *= w;
			y *= h;
		}
		const SDL_Rect area = Bounds(w, h);
		x -= area.x;
		y -= area.y;
		if (x >= 0 && x < area.w && y >= 0 && y < area.h)
			s_redraw |= s_panel.Update(true, x * s_panel.WIDTH / area.w, y * s_panel.HEIGHT / area.h, time - press >= 500000000);
	}
}

void GamePanelWindow::Watch(SDL_Window* game)
{
	s_game.store(game, std::memory_order_release);
}

bool GamePanelWindow::Owns(SDL_Window* window)
{
	return s_window && window == s_window;
}

bool GamePanelWindow::Handle(const SDL_Event& event)
{
	if (event.type == SDL_EVENT_DISPLAY_ADDED || event.type == SDL_EVENT_DISPLAY_REMOVED)
		s_discover = true;
	if (!s_window || !Owns(SDL_GetWindowFromEvent(&event)))
	{
		if (event.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED)
			s_discover = true;
		return false;
	}

	switch (event.type)
	{
		case SDL_EVENT_WINDOW_FOCUS_GAINED:
			// A compositor may still focus the new fullscreen surface or a tapped panel.
			SDL_RaiseWindow(s_game.load(std::memory_order_acquire));
			break;
		case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
			Disconnect();
			break;
		case SDL_EVENT_WINDOW_HIDDEN:
		case SDL_EVENT_WINDOW_MINIMIZED:
		case SDL_EVENT_WINDOW_OCCLUDED:
			Restore();
			break;
		case SDL_EVENT_WINDOW_EXPOSED:
		case SDL_EVENT_WINDOW_SHOWN:
		case SDL_EVENT_WINDOW_RESTORED:
		case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
		case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
			s_redraw = true;
			break;
		case SDL_EVENT_FINGER_DOWN:
			s_finger = event.tfinger.fingerID;
			s_press = event.tfinger.timestamp;
			break;
		case SDL_EVENT_FINGER_CANCELED:
			if (event.tfinger.fingerID == s_finger)
				s_press = 0;
			break;
		case SDL_EVENT_FINGER_UP:
			if (event.tfinger.fingerID == s_finger)
				Tap(event.tfinger.x, event.tfinger.y, true, event.tfinger.timestamp);
			break;
		case SDL_EVENT_MOUSE_BUTTON_DOWN:
			if (event.button.which != SDL_TOUCH_MOUSEID && event.button.button == SDL_BUTTON_LEFT)
				s_press = event.button.timestamp;
			break;
		case SDL_EVENT_MOUSE_BUTTON_UP:
			if (event.button.which != SDL_TOUCH_MOUSEID && event.button.button == SDL_BUTTON_LEFT)
				Tap(event.button.x, event.button.y, false, event.button.timestamp);
			break;
	}
	return true;
}

void GamePanelWindow::Poll()
{
	SDL_Window* const game = s_game.load(std::memory_order_acquire);
	if (!game)
		return;
	if (s_discover)
		Discover(game);
	if (!s_target)
		return;
	const u64 now = SDL_GetTicks();
	if (now < s_next)
		return;
	s_next = now + 50;
	if (!s_checked && VMManager::HasValidVM())
	{
		s_checked = true;
		KotlinUI::StartForPanel();
	}
	if (!KotlinUI::IsStarted())
		return;
	s_connected = true;
	s_redraw |= s_panel.Update(true);
	if (!s_panel.Current())
	{
		Close();
		return;
	}
	if (SDL_GetDisplayForWindow(game) == s_target)
	{
		Discover(game);
		return;
	}
	if (!s_window && !Create())
	{
		Console.WarningFmt("Second screen: could not open the window: {}", SDL_GetError());
		Disconnect();
		return;
	}
	if (SDL_GetDisplayForWindow(s_window) != s_target)
	{
		Disconnect();
		return;
	}
	if (SDL_GetWindowFlags(s_window) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED))
	{
		Restore();
		return;
	}
	if (!std::exchange(s_redraw, false))
		return;
	if (!Draw())
	{
		Restore();
		s_redraw = true;
		return;
	}
	if (!s_presented)
		Console.WriteLnFmt("Second screen: presented on display {} (game on {}).", s_target, SDL_GetDisplayForWindow(game));
	s_presented = true;
	s_panel.Presented(true);
}

void GamePanelWindow::Shutdown()
{
	Disconnect();
	s_game.store(nullptr, std::memory_order_release);
}
