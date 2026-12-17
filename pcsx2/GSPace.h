// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

namespace GSPace
{
	// EE thread. Keep checking the limiter at vblank while pacing is configured
	// but suspended (for example, during fast boot).
	extern bool g_configured;
	extern bool g_running;
	inline bool Active() { return g_configured; }
	inline bool PacingOn() { return g_running; }

	void OnBoot();
	void OnShutdown();
	void OnStateLoaded();
	void OnSettingsChanged();
	void OnVSyncStart(u64 cycle);
	void OnVSyncEnd(u64 cycle);
	void OnLimiterDone();
	bool OnThrottle(bool vsync_start, s64 delta, s64 work_delta, s64 ticks_per_frame, u64 expected_end, u64* frame_start);

	void OnDataCommand(u32 path);
	void OnEventTest(bool iop_off);
	void OnIntcSkip();
	void OnD1Start();
	void OnD2Start();
	void NoteFinishPath(u32 path);

	// Returning true defers completion until the next scheduled EE event.
	bool HoldD1End();
	bool HoldD2End();
	bool HoldFinish();
	bool FinishPoll();
	void CancelFinish();
	bool OnHeldChannelWrite(u32 channel, bool start);
	void OnHeldRegRead(u32 mem);
	bool GifStatRead(u32 stat, u32* value);
	bool QueueStop(int queued_before);

	// Graphics thread. Marks arrive in order with their GIF packets.
	bool ChainSubmitEnabled();
	void GSOnMark(u32 number);

#ifdef PCSX2_RECOMPILER_TESTS
	void SeedD2DelayForTest(bool graphics, u32 outstanding = 1);
	void SeedHoldsForTest();
	u32 HeldSignalsForTest();
	u32 PassedMarkForTest();
#endif
} // namespace GSPace
