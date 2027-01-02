// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Controllers come from SDL on both Linux frontends. The CPU thread owns
// this state and releases held axes when input moves between game and menu.

#include "KotlinUI.h"

#include "pcsx2/GS/GSHostOverlay.h"
#include "pcsx2/Host.h"
#include "pcsx2/ImGui/FullscreenUI.h"
#include "pcsx2/Input/InputManager.h"
#include "pcsx2/Input/InputSource.h"
#include "pcsx2/VMManager.h"

#include "common/Console.h"
#include "common/StringUtil.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <map>

namespace
{
	using Clock = std::chrono::steady_clock;

	// android.view.InputDevice
	constexpr int SOURCE_GAMEPAD = 0x401;

	// Android repeats a held key this way (ViewConfiguration), and the app's lists scroll by it.
	constexpr auto REPEAT_DELAY = std::chrono::milliseconds(400);
	constexpr auto REPEAT_INTERVAL = std::chrono::milliseconds(50);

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
	/// Set while OnVisibilityChanged sends events of its own.
	bool s_pass_through = false;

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

} // namespace

void KotlinUI::Input::Install()
{
	InputManager::SetHostEventHandler(&HandleControllerEvent);
}

void KotlinUI::Input::Uninstall()
{
	InputManager::SetHostEventHandler(nullptr);
	// Qt can receive the release of the button that selected Desktop Mode.
	// Finish those presses now so they cannot repeat when the library reopens.
	for (const auto& [key, button] : s_ui_buttons)
		SendKey(button.device_id, SOURCE_GAMEPAD, button.key_code, button.scan_code, false, 0);
	s_ui_buttons.clear();
	s_repeating_button = 0;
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
	InputSource* const source = InputManager::GetInputSourceInterface(InputSourceType::SDL);
	const bool nintendo = source && source->GetControllerLayout(static_cast<u32>(player)) == InputLayout::Nintendo;
	SendDevice(DeviceId(static_cast<u32>(player)), std::string(name), vendor, product, nintendo, true);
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
	SendDevice(device_id, std::string(), 0, 0, false, false);
}
