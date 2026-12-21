// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace PanelSync
{
	// Why the frame limiter does not follow the panel, the first condition that fails; a problem report
	// records each change. The Eligible() conditions come in the order it tests them.
	enum class Reason : std::uint8_t
	{
		None,
		NotRunning,
		LimiterMode,
		TargetSpeed,
		Disabled,
		SyncedToHost,
		VSyncTiming,
		FrameGeneration,
		NoQueue,
		Renderer,
		FrameSkip,
		FrameCap,
		Mismatch,
		Slow,
		Incompatible,
		Count,
	};

	// The identifiers a problem report uses, in Reason order.
	inline constexpr const char* reason_names[] = {"none", "not_running", "limiter_mode", "target_speed", "panel_sync_off",
		"synced_to_host", "vsync_timing", "frame_generation", "no_vsync_queue", "renderer", "frame_skip", "frame_cap",
		"display_mismatch", "slow", "incompatible"};
	static_assert(sizeof(reason_names) / sizeof(reason_names[0]) == static_cast<std::size_t>(Reason::Count));
	constexpr const char* Name(Reason reason) { return reason_names[static_cast<std::size_t>(reason)]; }

	// Why the panel clock threw away its interval history. Only a clock that had started
	// collecting counts; waiting for the first callback is not a restart.
	enum class Restart : std::uint8_t
	{
		None,
		Late,
		Stamp,
		Deadline,
		Gap,
		Count,
	};

	inline constexpr const char* restart_names[] = {"none", "late_field", "bad_timestamp", "deadline_jump", "gap_out_of_range"};
	static_assert(sizeof(restart_names) / sizeof(restart_names[0]) == static_cast<std::size_t>(Restart::Count));
	constexpr const char* Name(Restart restart) { return restart_names[static_cast<std::size_t>(restart)]; }

	inline std::atomic<float> display_rate{0.0f};
	// The guest field rate, published by the frame limiter for readers on other threads.
	inline std::atomic<float> guest_rate{0.0f};
}
