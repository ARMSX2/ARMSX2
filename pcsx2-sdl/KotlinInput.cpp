// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Input for the Kotlin UI: turns SDL's controllers, keyboard, mouse and touch screen into the Android key codes
// and motion values its code expects. While the UI is visible the game gets no input, except the release of what
// was held when the UI opened. Everything here runs on the CPU thread, where SDL is polled.

#include "KotlinUI.h"

#include "pcsx2/GS/GSHostOverlay.h"
#include "pcsx2/Host.h"
#include "pcsx2/ImGui/FullscreenUI.h"
#include "pcsx2/Input/InputManager.h"
#include "pcsx2/Input/SDLInputSource.h"
#include "pcsx2/MTGS.h"
#include "pcsx2/VMManager.h"

#include "common/Console.h"
#include "common/StringUtil.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <map>
#include <vector>

namespace
{
	using Clock = std::chrono::steady_clock;

	// android.view.InputDevice
	constexpr int SOURCE_KEYBOARD = 0x101;
	constexpr int SOURCE_GAMEPAD = 0x401;

	// Android repeats a held key this way (ViewConfiguration), and the app's lists scroll by it.
	constexpr auto REPEAT_DELAY = std::chrono::milliseconds(400);
	constexpr auto REPEAT_INTERVAL = std::chrono::milliseconds(50);

	/// SDL's keyboard. Controllers are numbered from FIRST_CONTROLLER by player.
	constexpr int KEYBOARD_DEVICE = 1;
	constexpr int FIRST_CONTROLLER = 100;

	constexpr u32 NUM_AXES = SDL_GAMEPAD_AXIS_COUNT;

	struct HeldButton
	{
		int device_id;
		int key_code;
		int scan_code;
		int repeat;
		Clock::time_point next_repeat;
	};

	struct Sticks
	{
		/// Where the controller's axes are.
		std::array<float, NUM_AXES> now{};
		/// What the game and the UI were last told.
		std::array<float, NUM_AXES> game{};
		std::array<float, NUM_AXES> ui{};
	};

	/// Buttons whose press went to the UI. Their release goes there too, even if it has been hidden since.
	std::map<u64, HeldButton> s_ui_buttons;
	/// The one pressed last, which is the only one Android would repeat.
	u64 s_repeating_button = 0;
	std::map<u32, Sticks> s_sticks;
	std::vector<SDL_FingerID> s_fingers;
	/// Set while OnVisibilityChanged sends events of its own.
	bool s_pass_through = false;
	bool s_text_input = false;

	int DeviceId(u32 player)
	{
		return FIRST_CONTROLLER + static_cast<int>(player);
	}

	/// By position, as Android names them: the button at the bottom is A whatever is printed on it.
	int GamepadKeyCode(u32 button)
	{
		switch (button)
		{
			// clang-format off
			case SDL_GAMEPAD_BUTTON_SOUTH: return 96;
			case SDL_GAMEPAD_BUTTON_EAST: return 97;
			case SDL_GAMEPAD_BUTTON_WEST: return 99;
			case SDL_GAMEPAD_BUTTON_NORTH: return 100;
			case SDL_GAMEPAD_BUTTON_BACK: return 109;
			case SDL_GAMEPAD_BUTTON_GUIDE: return 110;
			case SDL_GAMEPAD_BUTTON_START: return 108;
			case SDL_GAMEPAD_BUTTON_LEFT_STICK: return 106;
			case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return 107;
			case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return 102;
			case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return 103;
			case SDL_GAMEPAD_BUTTON_DPAD_UP: return 19;
			case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return 20;
			case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return 21;
			case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return 22;
			default: return 0;
			// clang-format on
		}
	}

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

	bool HandleButton(InputBindingKey key, float value)
	{
		const bool down = (value != 0.0f);
		if (!down)
		{
			const auto it = s_ui_buttons.find(key.bits);
			if (it == s_ui_buttons.end())
				return false;

			KotlinUI::SendKey(it->second.device_id, SOURCE_GAMEPAD, it->second.key_code, it->second.scan_code, false, 0);
			s_ui_buttons.erase(it);
			return true;
		}

		if (GSHostOverlay::IsVisible())
		{
			if (s_ui_buttons.contains(key.bits))
				return true;

			const HeldButton button = {DeviceId(key.source_index), GamepadKeyCode(key.data), static_cast<int>(key.data), 0,
				Clock::now() + REPEAT_DELAY};
			s_ui_buttons.emplace(key.bits, button);
			s_repeating_button = key.bits;
			KotlinUI::SendKey(button.device_id, SOURCE_GAMEPAD, button.key_code, button.scan_code, true, 0);
			return true;
		}

		if (key.data == SDL_GAMEPAD_BUTTON_GUIDE && VMManager::HasValidVM() && !InputManager::HasAnyBindingsForKey(key))
		{
			KotlinUI::OpenPauseMenu();
			return true;
		}

		return false;
	}

	void SendSticks(u32 player, Sticks& sticks, const std::array<float, NUM_AXES>& values)
	{
		if (sticks.ui == values)
			return;

		sticks.ui = values;
		const float axes[6] = {values[SDL_GAMEPAD_AXIS_LEFTX], values[SDL_GAMEPAD_AXIS_LEFTY],
			values[SDL_GAMEPAD_AXIS_RIGHTX], values[SDL_GAMEPAD_AXIS_RIGHTY], values[SDL_GAMEPAD_AXIS_LEFT_TRIGGER],
			values[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER]};
		KotlinUI::SendAxes(DeviceId(player), axes);
	}

	bool HandleAxis(InputBindingKey key, float& value)
	{
		if (key.data >= NUM_AXES)
			return GSHostOverlay::IsVisible();

		Sticks& sticks = s_sticks[key.source_index];
		sticks.now[key.data] = value;
		if (!GSHostOverlay::IsVisible())
		{
			sticks.game[key.data] = value;
			return false;
		}

		SendSticks(key.source_index, sticks, sticks.now);
		return true;
	}

	bool HandleControllerEvent(InputBindingKey key, float& value)
	{
		if (s_pass_through || key.source_type != InputSourceType::SDL)
			return false;

		switch (key.source_subtype)
		{
			case InputSubclass::ControllerButton:
				return HandleButton(key, value);
			case InputSubclass::ControllerAxis:
				return HandleAxis(key, value);
			default:
				// Hats of joysticks SDL has no mapping for. The UI cannot use them.
				return GSHostOverlay::IsVisible() && value != 0.0f;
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

	void HandleWindowEvent(const SDL_Event* event)
	{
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

			// A release is passed on even when the UI has been hidden since the press; it knows which it had.
			case SDL_EVENT_KEY_UP:
				if (const int code = KeyboardKeyCode(event->key.scancode); code != 0)
					KotlinUI::SendKey(KEYBOARD_DEVICE, SOURCE_KEYBOARD, code, event->key.raw, false, 0);
				return;

			case SDL_EVENT_FINGER_UP:
			case SDL_EVENT_FINGER_CANCELED:
				HandleFinger(event->tfinger);
				return;

			default:
				break;
		}

		if (!GSHostOverlay::IsVisible())
			return;

		switch (event->type)
		{
			case SDL_EVENT_KEY_DOWN:
			{
				static int s_repeat = 0;
				s_repeat = event->key.repeat ? (s_repeat + 1) : 0;
				if (const int code = KeyboardKeyCode(event->key.scancode); code != 0)
					KotlinUI::SendKey(KEYBOARD_DEVICE, SOURCE_KEYBOARD, code, event->key.raw, true, s_repeat);
				return;
			}

			case SDL_EVENT_TEXT_INPUT:
				KotlinUI::SendText(event->text.text);
				return;

			case SDL_EVENT_FINGER_DOWN:
			case SDL_EVENT_FINGER_MOTION:
				HandleFinger(event->tfinger);
				return;

			// SDL also makes mouse events out of touches.
			case SDL_EVENT_MOUSE_BUTTON_DOWN:
			case SDL_EVENT_MOUSE_BUTTON_UP:
			{
				if (event->button.which == SDL_TOUCH_MOUSEID)
					return;
				float x = event->button.x, y = event->button.y;
				WindowToPixels(event->button.windowID, x, y);
				KotlinUI::SendPointer(event->button.down ? 0 : 2, 0, x, y, false,
					static_cast<int>(SDL_GetMouseState(nullptr, nullptr)), 0.0f);
				return;
			}

			case SDL_EVENT_MOUSE_MOTION:
			{
				if (event->motion.which == SDL_TOUCH_MOUSEID)
					return;
				float x = event->motion.x, y = event->motion.y;
				WindowToPixels(event->motion.windowID, x, y);
				KotlinUI::SendPointer(1, 0, x, y, false, static_cast<int>(event->motion.state), 0.0f);
				return;
			}

			case SDL_EVENT_MOUSE_WHEEL:
			{
				float x = event->wheel.mouse_x, y = event->wheel.mouse_y;
				WindowToPixels(event->wheel.windowID, x, y);
				KotlinUI::SendPointer(3, 0, x, y, false, static_cast<int>(SDL_GetMouseState(nullptr, nullptr)),
					event->wheel.y);
				return;
			}

			default:
				return;
		}
	}
} // namespace

void KotlinUI::Input::Install()
{
	InputManager::SetHostEventHandler(&HandleControllerEvent);
	SDLInputSource::SetWindowEventHandler(&HandleWindowEvent);
}

void KotlinUI::Input::OnVisibilityChanged(bool visible)
{
	s_pass_through = true;
	for (auto& [player, sticks] : s_sticks)
	{
		for (u32 axis = 0; axis < NUM_AXES; axis++)
		{
			const float value = visible ? 0.0f : sticks.now[axis];
			if (sticks.game[axis] == value)
				continue;

			sticks.game[axis] = value;
			InputManager::InvokeEvents(
				InputSource::MakeGenericControllerAxisKey(InputSourceType::SDL, player, static_cast<s32>(axis)), value);
		}

		if (!visible)
			SendSticks(player, sticks, {});
	}
	s_pass_through = false;

	// A physical keyboard's text. The UI has its own on-screen keyboard.
	if (s_text_input != visible)
	{
		int count = 0;
		SDL_Window** const windows = SDL_GetWindows(&count);
		for (int i = 0; i < count; i++)
			visible ? SDL_StartTextInput(windows[i]) : SDL_StopTextInput(windows[i]);
		SDL_free(windows);
		s_text_input = visible;
	}
}

void KotlinUI::Input::Poll()
{
	if (s_ui_buttons.empty() || !GSHostOverlay::IsVisible())
		return;

	const auto it = s_ui_buttons.find(s_repeating_button);
	if (it == s_ui_buttons.end())
		return;

	HeldButton& button = it->second;
	const Clock::time_point now = Clock::now();
	if (now < button.next_repeat)
		return;

	button.next_repeat = now + REPEAT_INTERVAL;
	KotlinUI::SendKey(button.device_id, SOURCE_GAMEPAD, button.key_code, button.scan_code, true, ++button.repeat);
}

void KotlinUI::Input::SendDevices()
{
	for (const auto& [identifier, name] : InputManager::EnumerateDevices())
		KotlinUI::OnDeviceConnected(identifier, name);
}

/// The controller's number in "SDL-0", or -1 for anything else.
static int PlayerFromIdentifier(std::string_view identifier)
{
	return identifier.starts_with("SDL-") ? StringUtil::FromChars<int>(identifier.substr(4)).value_or(-1) : -1;
}

void KotlinUI::OnDeviceConnected(std::string_view identifier, std::string_view name)
{
	const int player = PlayerFromIdentifier(identifier);
	if (player < 0)
		return;

	int vendor = 0, product = 0, count = 0;
	SDL_JoystickID* const joysticks = SDL_GetJoysticks(&count);
	for (int i = 0; i < count; i++)
	{
		const char* const joystick_name =
			SDL_IsGamepad(joysticks[i]) ? SDL_GetGamepadNameForID(joysticks[i]) : SDL_GetJoystickNameForID(joysticks[i]);
		if (joystick_name && name == joystick_name)
		{
			vendor = SDL_GetJoystickVendorForID(joysticks[i]);
			product = SDL_GetJoystickProductForID(joysticks[i]);
			break;
		}
	}
	SDL_free(joysticks);
	SendDevice(DeviceId(static_cast<u32>(player)), std::string(name), vendor, product, true);
}

void KotlinUI::OnDeviceDisconnected(std::string_view identifier)
{
	const int player = PlayerFromIdentifier(identifier);
	if (player < 0)
		return;

	// Its buttons send no release any more.
	const int device_id = DeviceId(static_cast<u32>(player));
	std::erase_if(s_ui_buttons, [device_id](const auto& it) {
		if (it.second.device_id != device_id)
			return false;
		SendKey(device_id, SOURCE_GAMEPAD, it.second.key_code, it.second.scan_code, false, 0);
		return true;
	});
	s_sticks.erase(static_cast<u32>(player));
	SendDevice(device_id, std::string(), 0, 0, false);
}
