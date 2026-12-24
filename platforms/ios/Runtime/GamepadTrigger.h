// GamepadTrigger.h — a controller's L2 or R2 as something a mapping row can hold
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <string>

/// SDL numbers only the buttons. The settings file holds these too.
inline constexpr int GAMEPAD_LEFT_TRIGGER = 100;
inline constexpr int GAMEPAD_RIGHT_TRIGGER = 101;

/// L2 and R2 don't use Button10 and Button11: a settings file can hold a stray press there.
inline std::string GamepadMappingKey(int button)
{
	return (button == 10 || button == 11 ? "Trigger" : "Button") + std::to_string(button);
}

class GamepadTrigger
{
public:
	/// `pull` runs from 0 to 1.
	void Update(float pull)
	{
		m_pull = pull > 0.1f ? pull : 0.0f;
		// The gap keeps a finger resting near the point from tapping the button.
		m_down = pull > (m_down ? 0.35f : 0.5f);
	}

	/// The PS2's L2 and R2 follow the pull, its other buttons are only down or up.
	float Value(bool analog) const { return analog ? m_pull : (m_down ? 1.0f : 0.0f); }

private:
	float m_pull = 0.0f;
	bool m_down = false;
};
