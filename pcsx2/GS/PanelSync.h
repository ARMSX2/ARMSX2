// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace PanelSync
{
	// Why the frame limiter does not follow the panel, the first condition that fails; a problem report
	// records each change. The Eligible() conditions come in the order it tests them. Slow: the game has not
	// shown room for the panel's rate; FellBehind: it followed the panel and could not keep up.
	enum class Reason : std::uint8_t
	{
		None,
		NotRunning,
		LimiterMode,
		TargetSpeed,
		Disabled,
		SyncedToHost,
		VSyncTiming,
		NoQueue,
		Renderer,
		PresentMode,
		FrameSkip,
		FrameCap,
		Mismatch,
		Measuring,
		Slow,
		FellBehind,
		Incompatible,
		Count,
	};

	// The identifiers a problem report uses, in Reason order.
	inline constexpr const char* reason_names[] = {"none", "not_running", "limiter_mode", "target_speed", "panel_sync_off",
		"synced_to_host", "vsync_timing", "no_vsync_queue", "renderer", "present_mode", "frame_skip", "frame_cap",
		"display_mismatch", "measuring_speed", "slow", "fell_behind", "incompatible"};
	static_assert(sizeof(reason_names) / sizeof(reason_names[0]) == static_cast<std::size_t>(Reason::Count));
	constexpr const char* Name(Reason reason) { return reason_names[static_cast<std::size_t>(reason)]; }

	// Reason::None when the frame limiter may follow the panel, else the first condition that fails. CPU thread only.
	// VMManager.cpp has it for Android, where the lock is, and for the tests.
	Reason Eligible();

	// Whether the presentation lets the lock run, from the swap chain's VkPresentModeKHR, -1 when no Vulkan chain
	// presents to the Android window (OpenGL, headless, a frontend's presentation, a chain being recovered), and
	// whether the hardware renderer draws (the software renderer presents through the Vulkan device too): only the
	// hardware renderer on a mailbox chain, where a late picture heals in one refresh. Where frame generation can run, the
	// chain is FIFO (GSLsfg::SwapChainWanted); switched on where it cannot, it leaves the chain as it is.
	constexpr Reason Chain(std::int32_t present_mode, bool hardware)
	{
		constexpr std::int32_t mailbox = 1; // VK_PRESENT_MODE_MAILBOX_KHR
		return present_mode < 0 || !hardware ? Reason::Renderer : present_mode != mailbox ? Reason::PresentMode : Reason::None;
	}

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
	// How often it changed, for a reader that may miss a change there and back.
	inline std::atomic<std::uint32_t> display_changes{0};
	// The guest field rate, published by the frame limiter for readers on other threads.
	inline std::atomic<float> guest_rate{0.0f};
	// Whether the app should ask Android for the screen's mode at the game's rate, where the lock can follow it.
	inline std::atomic<bool> wants_mode{false};
	// The game's speed while the lock follows the panel's rate, as a ratio to its own rate; 1.0
	// otherwise. Published by the frame limiter for the audio and the speed readout.
	inline std::atomic<float> followed_rate{1.0f};
	// Whether the limiter's last field followed the panel: Yes on schedule with its deadline on the phase loop's offset,
	// the only fields whose pictures the loop judges; Moving while the clock carries a move to the deadline or the
	// field was late, when the loop keeps what it has; No when the lock does not follow, when the loop starts again.
	enum class Follow : std::uint8_t
	{
		No,
		Moving,
		Yes,
	};

	// The phase loop's offset to the vsync, from the graphics thread to the frame limiter; and how the limiter's last
	// field followed the panel.
	inline std::atomic<std::int64_t> phase_offset{0};
	inline std::atomic<Follow> following{Follow::No};
}
