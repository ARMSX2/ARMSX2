// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "KotlinUI.h"
#include "GamePanelWindow.h"

#include "pcsx2/GS/GSHostOverlay.h"
#include "pcsx2/Host.h"
#include "pcsx2/ImGui/FullscreenUI.h"
#include "pcsx2/Input/InputManager.h"
#include "pcsx2/Input/SDLInputSource.h"
#include "pcsx2/MTGS.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <utility>
#include <vector>

namespace
{
	constexpr int SOURCE_KEYBOARD = 0x101;
	constexpr int KEYBOARD_DEVICE = 1;
	std::vector<SDL_FingerID> s_fingers;
	bool s_text_input = false;

	int KeyboardKeyCode(SDL_Scancode code)
	{
		if (code >= SDL_SCANCODE_A && code <= SDL_SCANCODE_Z)
			return 29 + (code - SDL_SCANCODE_A);
		if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_9)
			return 8 + (code - SDL_SCANCODE_1);
		if (code >= SDL_SCANCODE_F1 && code <= SDL_SCANCODE_F12)
			return 131 + (code - SDL_SCANCODE_F1);
		if (code >= SDL_SCANCODE_KP_1 && code <= SDL_SCANCODE_KP_9)
			return 145 + (code - SDL_SCANCODE_KP_1);

		switch (code)
		{
			// clang-format off
			case SDL_SCANCODE_0: return 7;
			case SDL_SCANCODE_UP: return 19;
			case SDL_SCANCODE_DOWN: return 20;
			case SDL_SCANCODE_LEFT: return 21;
			case SDL_SCANCODE_RIGHT: return 22;
			case SDL_SCANCODE_COMMA: return 55;
			case SDL_SCANCODE_PERIOD: return 56;
			case SDL_SCANCODE_LALT: return 57;
			case SDL_SCANCODE_RALT: return 58;
			case SDL_SCANCODE_LSHIFT: return 59;
			case SDL_SCANCODE_RSHIFT: return 60;
			case SDL_SCANCODE_TAB: return 61;
			case SDL_SCANCODE_SPACE: return 62;
			case SDL_SCANCODE_RETURN: return 66;
			case SDL_SCANCODE_BACKSPACE: return 67;
			case SDL_SCANCODE_GRAVE: return 68;
			case SDL_SCANCODE_MINUS: return 69;
			case SDL_SCANCODE_EQUALS: return 70;
			case SDL_SCANCODE_LEFTBRACKET: return 71;
			case SDL_SCANCODE_RIGHTBRACKET: return 72;
			case SDL_SCANCODE_BACKSLASH: return 73;
			case SDL_SCANCODE_SEMICOLON: return 74;
			case SDL_SCANCODE_APOSTROPHE: return 75;
			case SDL_SCANCODE_SLASH: return 76;
			case SDL_SCANCODE_APPLICATION: return 82;
			case SDL_SCANCODE_PAGEUP: return 92;
			case SDL_SCANCODE_PAGEDOWN: return 93;
			case SDL_SCANCODE_ESCAPE: return 111;
			case SDL_SCANCODE_DELETE: return 112;
			case SDL_SCANCODE_LCTRL: return 113;
			case SDL_SCANCODE_RCTRL: return 114;
			case SDL_SCANCODE_HOME: return 122;
			case SDL_SCANCODE_END: return 123;
			case SDL_SCANCODE_INSERT: return 124;
			case SDL_SCANCODE_KP_0: return 144;
			case SDL_SCANCODE_KP_DIVIDE: return 154;
			case SDL_SCANCODE_KP_MULTIPLY: return 155;
			case SDL_SCANCODE_KP_MINUS: return 156;
			case SDL_SCANCODE_KP_PLUS: return 157;
			case SDL_SCANCODE_KP_PERIOD: return 158;
			case SDL_SCANCODE_KP_ENTER: return 160;
			case SDL_SCANCODE_AC_BACK: return 4;
			default: return 0;
			// clang-format on
		}
	}

	/// From window coordinates to pixels of the picture.
	void WindowToPixels(SDL_WindowID window_id, float& x, float& y)
	{
		if (SDL_Window* const window = SDL_GetWindowFromID(window_id))
		{
			const float density = SDL_GetWindowPixelDensity(window);
			if (density > 0.0f)
			{
				x *= density;
				y *= density;
			}
		}
	}

	void HandleFinger(const SDL_TouchFingerEvent& ev)
	{
		int w = 0, h = 0;
		if (SDL_Window* const window = SDL_GetWindowFromID(ev.windowID))
			SDL_GetWindowSizeInPixels(window, &w, &h);
		const float x = ev.x * static_cast<float>(w);
		const float y = ev.y * static_cast<float>(h);

		// The UI wants small numbers that stay with a finger while it is down.
		auto it = std::find(s_fingers.begin(), s_fingers.end(), ev.fingerID);
		if (ev.type == SDL_EVENT_FINGER_DOWN)
		{
			if (it == s_fingers.end())
			{
				it = std::find(s_fingers.begin(), s_fingers.end(), SDL_FingerID{0});
				if (it == s_fingers.end())
					it = s_fingers.insert(s_fingers.end(), ev.fingerID);
				else
					*it = ev.fingerID;
			}
		}
		else if (it == s_fingers.end())
		{
			return;
		}

		const int id = static_cast<int>(it - s_fingers.begin());
		switch (ev.type)
		{
			case SDL_EVENT_FINGER_DOWN:
				KotlinUI::SendPointer(0, id, x, y, true, 0, 0.0f);
				break;
			case SDL_EVENT_FINGER_MOTION:
				KotlinUI::SendPointer(1, id, x, y, true, 0, 0.0f);
				break;
			default:
				*it = 0;
				KotlinUI::SendPointer(ev.type == SDL_EVENT_FINGER_UP ? 2 : 4, id, x, y, true, 0, 0.0f);
				break;
		}
	}

	// These names are shared with Qt profiles. SDL's display names differ for modifiers,
	// punctuation and the keypad, and can change with the keyboard layout.
	constexpr auto s_key_names = [] {
		std::array<std::string_view, SDL_SCANCODE_COUNT> names{};
		auto group = [&](SDL_Scancode first, std::initializer_list<std::string_view> labels) {
			std::copy(labels.begin(), labels.end(), names.begin() + first);
		};
		group(SDL_SCANCODE_A, {"A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
			"N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z"});
		group(SDL_SCANCODE_1, {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"});
		group(SDL_SCANCODE_RETURN, {"Return", "Escape", "Backspace", "Tab", "Space", "Minus", "Equal",
			"BracketLeft", "BracketRight", "Backslash", "NumberSign", "Semicolon", "Apostrophe",
			"QuoteLeft", "Comma", "Period", "Slash", "CapsLock"});
		group(SDL_SCANCODE_F1, {"F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12"});
		group(SDL_SCANCODE_F13, {"F13", "F14", "F15", "F16", "F17", "F18", "F19", "F20", "F21", "F22", "F23", "F24"});
		group(SDL_SCANCODE_PRINTSCREEN, {"Print", "ScrollLock", "Pause", "Insert", "Home", "PageUp",
			"Delete", "End", "PageDown", "Right", "Left", "Down", "Up", "NumLock"});
		group(SDL_SCANCODE_KP_DIVIDE, {"NumpadSlash", "NumpadAsterisk", "NumpadMinus", "NumpadPlus",
			"NumpadEnter", "Numpad1", "Numpad2", "Numpad3", "Numpad4", "Numpad5", "Numpad6",
			"Numpad7", "Numpad8", "Numpad9", "Numpad0", "NumpadPeriod"});
		group(SDL_SCANCODE_LCTRL, {"Control", "Shift", "Alt", "Meta"});
		names[SDL_SCANCODE_APPLICATION] = "Menu";
		names[SDL_SCANCODE_KP_EQUALS] = "NumpadEqual";
		return names;
	}();

	u32 BindingCode(u32 scan)
	{
		return scan >= SDL_SCANCODE_RCTRL && scan <= SDL_SCANCODE_RGUI ?
			scan - SDL_SCANCODE_RCTRL + SDL_SCANCODE_LCTRL : scan;
	}

	enum class Owner : u8 { None, Game, Menu };
	std::array<Owner, SDL_SCANCODE_COUNT> s_keys{};
	std::array<Owner, 32> s_mouse_buttons{};
	std::atomic_bool s_relative{false}, s_hide_cursor{false};

	void UpdateMouseMode()
	{
		if (SDL_Window* window = SDL_GetKeyboardFocus())
		{
			const bool game = !GSHostOverlay::IsVisible();
			const bool relative = game && s_relative.load();
			if (SDL_GetWindowRelativeMouseMode(window) != relative)
				SDL_SetWindowRelativeMouseMode(window, relative);
			if (game && s_hide_cursor.load())
				SDL_HideCursor();
			else
				SDL_ShowCursor();
		}
	}

	void HandleKey(SDL_Scancode scan, bool down, bool repeat)
	{
		if (scan <= SDL_SCANCODE_UNKNOWN || scan >= SDL_SCANCODE_COUNT)
			return;
		Owner& owner = s_keys[scan];
		if (down && !repeat)
			owner = GSHostOverlay::IsVisible() ? Owner::Menu : Owner::Game;
		const Owner target = down ? owner : std::exchange(owner, Owner::None);
		if (target == Owner::Menu && (!repeat || GSHostOverlay::IsVisible()))
			KotlinUI::SendKey(KEYBOARD_DEVICE, SOURCE_KEYBOARD, KeyboardKeyCode(scan), scan, down, repeat ? 1 : 0);
		else if (target == Owner::Game && !repeat)
		{
			const u32 key = BindingCode(scan);
			// Releasing one Control key while the other is down keeps Control pressed.
			if (key >= SDL_SCANCODE_LCTRL && key <= SDL_SCANCODE_LGUI &&
				s_keys[scan == key ? key + SDL_SCANCODE_RCTRL - SDL_SCANCODE_LCTRL : key] == Owner::Game)
				return;
			InputManager::InvokeEvents(InputManager::MakeHostKeyboardKey(key), down ? 1.0f : 0.0f);
		}
	}

	void ReleaseDesktopInput()
	{
		for (u32 i = 0; i < s_keys.size(); i++)
			if (s_keys[i] != Owner::None)
				HandleKey(static_cast<SDL_Scancode>(i), false, false);
		for (u32 i = 0; i < s_mouse_buttons.size(); i++)
			if (std::exchange(s_mouse_buttons[i], Owner::None) == Owner::Game)
				InputManager::InvokeEvents(InputManager::MakePointerButtonKey(0, i), 0.0f);
		if (GSHostOverlay::IsVisible())
			KotlinUI::SendPointer(4, 0, 0, 0, false, 0, 0);
	}

	void HandleWindowEvent(const SDL_Event* event)
	{
		if (GamePanelWindow::Handle(*event))
			return;
		switch (event->type)
		{
			case SDL_EVENT_QUIT:
			case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
				Host::RequestExitApplication(false);
				return;

			case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
			{
				if (MTGS::IsOpen() && event->window.data1 > 0 && event->window.data2 > 0)
				{
					SDL_Window* const window = SDL_GetWindowFromID(event->window.windowID);
					const float density = window ? SDL_GetWindowPixelDensity(window) : 1.0f;
					MTGS::ResizeDisplayWindow(static_cast<u32>(event->window.data1), static_cast<u32>(event->window.data2),
						density > 0.0f ? density : 1.0f);
				}
				return;
			}

			case SDL_EVENT_WINDOW_FOCUS_LOST:
				ReleaseDesktopInput();
				return;

			case SDL_EVENT_WINDOW_FOCUS_GAINED:
				UpdateMouseMode();
				return;

			case SDL_EVENT_KEY_DOWN:
			case SDL_EVENT_KEY_UP:
				HandleKey(event->key.scancode, event->key.down, event->key.repeat);
				return;

			case SDL_EVENT_FINGER_UP:
			case SDL_EVENT_FINGER_CANCELED:
				HandleFinger(event->tfinger);
				return;

			case SDL_EVENT_TEXT_INPUT:
				if (GSHostOverlay::IsVisible())
					KotlinUI::SendText(event->text.text);
				return;

			case SDL_EVENT_FINGER_DOWN:
			case SDL_EVENT_FINGER_MOTION:
				if (GSHostOverlay::IsVisible())
					HandleFinger(event->tfinger);
				return;

			// SDL also makes mouse events out of touches.
			case SDL_EVENT_MOUSE_BUTTON_DOWN:
			case SDL_EVENT_MOUSE_BUTTON_UP:
			{
				if (event->button.which == SDL_TOUCH_MOUSEID)
					return;
				const u32 button = event->button.button;
				const u32 id = button == SDL_BUTTON_RIGHT ? 1 : button == SDL_BUTTON_MIDDLE ? 2 : button - 1;
				if (id >= s_mouse_buttons.size())
					return;
				Owner& owner = s_mouse_buttons[id];
				if (event->button.down)
					owner = GSHostOverlay::IsVisible() ? Owner::Menu : Owner::Game;
				const Owner target = event->button.down ? owner : std::exchange(owner, Owner::None);
				if (target == Owner::Game)
					InputManager::InvokeEvents(InputManager::MakePointerButtonKey(0, id), event->button.down ? 1.0f : 0.0f);
				if (target != Owner::Menu)
					return;
				float x = event->button.x, y = event->button.y;
				WindowToPixels(event->button.windowID, x, y);
				KotlinUI::SendPointer(event->button.down ? 0 : 2, id, x, y, false,
					static_cast<int>(SDL_GetMouseState(nullptr, nullptr)), 0.0f);
				return;
			}

			case SDL_EVENT_MOUSE_MOTION:
			{
				if (event->motion.which == SDL_TOUCH_MOUSEID)
					return;
				float x = event->motion.x, y = event->motion.y;
				WindowToPixels(event->motion.windowID, x, y);
				if (GSHostOverlay::IsVisible())
					KotlinUI::SendPointer(1, 0, x, y, false, static_cast<int>(event->motion.state), 0.0f);
				else if (s_relative.load())
				{
					InputManager::UpdatePointerRelativeDelta(0, InputPointerAxis::X, event->motion.xrel);
					InputManager::UpdatePointerRelativeDelta(0, InputPointerAxis::Y, event->motion.yrel);
				}
				else
					InputManager::UpdatePointerAbsolutePosition(0, x, y);
				return;
			}

			case SDL_EVENT_MOUSE_WHEEL:
			{
				if (event->wheel.which == SDL_TOUCH_MOUSEID)
					return;
				const float sign = event->wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0f : 1.0f;
				if (!GSHostOverlay::IsVisible())
				{
					InputManager::UpdatePointerRelativeDelta(0, InputPointerAxis::WheelX, sign * event->wheel.x);
					InputManager::UpdatePointerRelativeDelta(0, InputPointerAxis::WheelY, sign * event->wheel.y);
					return;
				}
				float x = event->wheel.mouse_x, y = event->wheel.mouse_y;
				WindowToPixels(event->wheel.windowID, x, y);
				const bool horizontal = std::abs(event->wheel.x) > std::abs(event->wheel.y);
				KotlinUI::SendPointer(3, horizontal ? 1 : 0, x, y, false, static_cast<int>(SDL_GetMouseState(nullptr, nullptr)),
					sign * (horizontal ? event->wheel.x : event->wheel.y));
				return;
			}

			default:
				return;
		}
	}
} // namespace

std::optional<u32> InputManager::ConvertHostKeyboardStringToCode(const std::string_view str)
{
	if (str.empty() || !KotlinUI::IsAvailable())
		return std::nullopt;
	const auto it = std::find(s_key_names.begin(), s_key_names.end(), str);
	if (it == s_key_names.end())
		return std::nullopt;
	return static_cast<u32>(it - s_key_names.begin());
}

std::optional<std::string> InputManager::ConvertHostKeyboardCodeToString(u32 code)
{
	code = BindingCode(code);
	if (code >= s_key_names.size() || s_key_names[code].empty())
		return std::nullopt;
	return std::string(s_key_names[code]);
}

void Host::SetMouseMode(bool relative_mode, bool hide_cursor)
{
	s_relative = relative_mode;
	s_hide_cursor = hide_cursor;
}

void KotlinUI::Input::InstallWindow()
{
	SDLInputSource::SetWindowEventHandler(&HandleWindowEvent);
}

void KotlinUI::Input::PollWindow()
{
	GamePanelWindow::Poll();
	const bool visible = GSHostOverlay::IsVisible();
	// A physical keyboard's text. The UI has its own on-screen keyboard.
	if (s_text_input != visible)
	{
		int count = 0;
		SDL_Window** const windows = SDL_GetWindows(&count);
		for (int i = 0; i < count; i++)
		{
			if (!GamePanelWindow::Owns(windows[i]))
				visible ? SDL_StartTextInput(windows[i]) : SDL_StopTextInput(windows[i]);
		}
		SDL_free(windows);
		s_text_input = visible;
		UpdateMouseMode();
	}
	static bool relative = false, hidden = false;
	if (relative != s_relative.load() || hidden != s_hide_cursor.load())
	{
		relative = s_relative.load();
		hidden = s_hide_cursor.load();
		UpdateMouseMode();
	}
}
