// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Defs.h"

#include <array>

// Decides which of the motor levels a game sets go on to a frontend that is told only what is new.
// The pads give their levels at every poll, a few times a frame.
//
// A frontend may end a vibration by itself after a few seconds (Android's vibrator does), so a level
// that is held is sent again every RESEND_SECONDS. RUMBLE_MS in NativeApp.java has to be longer.
class RumbleRelay
{
public:
	static constexpr u32 NUM_PADS = 8;
	static constexpr double RESEND_SECONDS = 2.0;

	/// The pad's levels, 0..1, at `now` in seconds. True when they have to be sent.
	bool Set(u32 pad, float large, float small, double now)
	{
		Level& last = m_last[pad];
		const bool held = last.large == large && last.small == small;
		if (held && ((large == 0.0f && small == 0.0f) || now - last.sent < RESEND_SECONDS))
			return false;
		last = {large, small, now};
		return true;
	}

	/// The game stops. True when the pad has to be told to stop its motors. The first poll after it
	/// sends the game's level again.
	bool Stop(u32 pad)
	{
		const bool running = m_last[pad].large != 0.0f || m_last[pad].small != 0.0f;
		m_last[pad] = {};
		return running;
	}

private:
	struct Level
	{
		float large = 0.0f;
		float small = 0.0f;
		double sent = 0.0; // when, in seconds
	};
	std::array<Level, NUM_PADS> m_last;
};

#ifdef __ANDROID__

// The one declaration of the JNI rumble bridge, so the core's caller and every
// frontend that has to define it agree on the signature.
//
// The Android pad is fed by the custom JNI input path rather than by an input
// source with motor bindings, so InputManager's vibration array is empty and
// its normal loop never reaches a motor. Intensity changes go straight here
// instead; the APK's native-lib.cpp routes them to that player's controller (or
// the handheld's own haptic), and a frontend with no JVM -- pcsx2-gsrunner
// under adb shell -- stubs it out.
//
// pad is the unified slot (0 = P1, 1 = P2); the motors are 0..255.
namespace Native
{
	void onPadRumble(int pad, int largeMotor, int smallMotor);
}

#endif
