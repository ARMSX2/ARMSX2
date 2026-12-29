// GamepadLayouts.h — the button mapping of each kind of controller
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <array>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>

inline constexpr int ARMSX2_GAMEPAD_MAPPING_COUNT = 17;

/// PS2 button -> SDL_GamepadButton, a trigger, or -1.
using GamepadLayout = std::array<int, ARMSX2_GAMEPAD_MAPPING_COUNT>;

/// Kept by the controller's name. The empty name is the mapping from before each kind had its own,
/// which a kind nobody has changed still follows.
class GamepadLayouts
{
public:
	explicit GamepadLayouts(const GamepadLayout& defaults) : m_defaults(defaults), m_layouts{{"", defaults}} {}

	/// `name` as the settings file can hold it.
	static std::string Key(const char* name)
	{
		std::string key = name ? name : "";
		for (char& c : key)
		{
			if (static_cast<unsigned char>(c) < ' ' || std::strchr("=;#[]", c))
				c = '_';
		}
		return key;
	}

	static std::string Text(const GamepadLayout& layout)
	{
		std::string text;
		for (int button : layout)
			text += (text.empty() ? "" : " ") + std::to_string(button);
		return text;
	}

	/// What `text` leaves out stays as in `layout`.
	static GamepadLayout Parse(const char* text, GamepadLayout layout)
	{
		for (int& button : layout)
		{
			char* end;
			const long value = std::strtol(text, &end, 10);
			if (end == text)
				break;
			button = static_cast<int>(value);
			text = end;
		}
		return layout;
	}

	const GamepadLayout& Defaults() const { return m_defaults; }

	GamepadLayout Get(const std::string& key) const
	{
		std::lock_guard lock(m_lock);
		const auto found = m_layouts.find(key);
		return found != m_layouts.end() ? found->second : m_layouts.at("");
	}

	void Set(const std::string& key, const GamepadLayout& layout)
	{
		std::lock_guard lock(m_lock);
		m_layouts[key] = layout;
	}

	void Reset()
	{
		std::lock_guard lock(m_lock);
		m_layouts = {{"", m_defaults}};
	}

private:
	const GamepadLayout m_defaults;
	mutable std::mutex m_lock;
	std::map<std::string, GamepadLayout> m_layouts;
};
