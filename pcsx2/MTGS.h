// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS.h"

#include "common/Threading.h"

#include <functional>

/////////////////////////////////////////////////////////////////////////////
// MTGS Threaded Class Declaration

namespace GSLateReads
{
	struct Read;
}

namespace MTGS
{
	using AsyncCallType = std::function<void()>;

	enum class Command : u32
	{
		VSync,
		Freeze,
		Reset, // issues a GSreset() command.
		LateSwap, // a buffer swap after the field's vsync packet
		VblankEnd, // the display registers when the vblank ends, for a vsync packet game data sent inside it
		GSPacket,
		MTVUGSPacket,
		InitAndReadFIFO,
		LateRead,
		AsyncCall,
		PaceMark,
	};

	struct FreezeData
	{
		freezeData* fdata;
		s32 retval; // value returned from the call, valid only after an mtgsWaitGS()
	};

	const Threading::ThreadHandle& GetThreadHandle();
	bool IsOpen();

	/// Starts the thread, if it hasn't already been started.
	void StartThread();

	/// Fully stops the thread, closing in the process if needed.
	void ShutdownThread();

	/// Re-presents the current frame. Call when things like window resizes happen to re-display
	/// the current frame with the correct proportions. Should only be called from the CPU thread.
	void PresentCurrentFrame();

	/// Waits for the GS to empty out the entire ring buffer contents. CPU thread only.
	void WaitGS(bool syncRegs = true);

	/// Drain queued commands without sending the field waiting for the game's register swap.
	void WaitForRingEmpty();

	/// Wakes the GS thread if it sleeps. Called by the VU1 thread, which writes path-1 data the GS thread reads
	/// at commands the EE queues without waking it.
	void NotifyOfVU1Work();
	void SendPaceMark(u32 number);
	void PaceWake();
	void ResetGS(bool hardware_reset);

	bool WaitForOpen();
	void WaitForClose();
	void Freeze(FreezeAction mode, FreezeData& data);

	int GetCurrentVsyncQueueSize();
#ifdef PCSX2_RECOMPILER_TESTS
	u32 WritePositionForTest();
#endif
	/// The vblank starts: this field's vsync packet is due, and the EE stops here while too many are queued. With
	/// wait_for_data the packet goes into the ring ahead of the next game data, reset, freeze or wait for the GS thread, so
	/// that it carries the display registers the game sets in its vblank handler, and the field may wait for its copy. A
	/// call posted with RunOnGSThread() passes it by. Otherwise it goes in now and the field is shown there.
	void PostVsyncStart(bool wait_for_data);
	/// Puts the packet that waits into the ring, if one does.
	void SendVsync();
	/// The vblank ends. A display register written inside it belongs to the field whose scanout follows: if game data
	/// sent this field's packet before then, the GS thread gets the registers as they are now and shows the field.
	void VblankEnd();
	/// GS thread: if the EE has passed the vblank end of the provisional field, and the data the game sent before its last
	/// swap has run, gives the field its registers now.
	void PollVblankEnd();
	/// GS thread: the last vsync packet no longer counts as queued. A field that waits for its copy ends here when it is
	/// shown or the game draws something else first, so that the EE gets no further ahead than when every field was shown
	/// at its packet.
	void FinishVsync();
	/// The game put another buffer on show. If this field's packet went without it and the vblank has ended, the GS
	/// thread is told: what follows is drawn into the buffer that packet has on show.
	void NoteDisplaySwap();
	void InitAndReadFIFO(u8* mem, u32 qwc);
	/// Has the GS thread make the copy of the read that its registers describe (GSLateReads).
	void SendLateRead(const GSLateReads::Read& read, bool wait);

	/// Posts a call to the GS thread, from any thread, without waiting for it. The CPU thread's call goes straight into the
	/// ring, ahead of the tasks still queued with Host::RunOnCPUThread(), and a WaitGS() after it waits for it. While the GS
	/// is closed it stays there until the GS opens. A call from any other thread, the GS thread included, is one of those
	/// tasks, and is dropped if the GS is closed when its turn comes. No WaitGS() covers it, so it must not refer to its
	/// poster's local variables. While no CPU thread is registered, before CPUThreadInitialize() and after
	/// CPUThreadShutdown(), every thread counts as the CPU thread, and only one of them may post.
	void RunOnGSThread(AsyncCallType func);
	void GameChanged();
	void ApplySettings();
	void ResizeDisplayWindow(u32 width, u32 height, float scale);
	void UpdateDisplayWindow();
	void SetVSyncMode(GSVSyncMode mode, bool allow_present_throttle);
	void UpdateVSyncMode();
	void SetSoftwareRendering(bool software, GSInterlaceMode interlace, bool display_message = true);
	void ToggleSoftwareRendering();
	bool SaveMemorySnapshot(u32 window_width, u32 window_height, bool apply_aspect, bool crop_borders,
		u32* width, u32* height, std::vector<u32>* pixels);
	void SetRunIdle(bool enabled);
#ifdef ENABLE_KOTLIN_UI
	/// Has the idle GS thread ask GSHostOverlay::TakeIdlePresent() again. Any thread.
	void WakeForIdlePresent();
#endif

	// Size of the ringbuffer as a power of 2 -- size is a multiple of simd128s.
	// (actual size is 1<<m_RingBufferSizeFactor simd vectors [128-bit values])
	// A value of 19 is a 8meg ring buffer.  18 would be 4 megs, and 20 would be 16 megs.
	// Default was 2mb, but some games with lots of MTGS activity want 8mb to run fast (rama)
	static const uint RingBufferSizeFactor = 19;

	// size of the ringbuffer in simd128's.
	static const uint RingBufferSize = 1 << RingBufferSizeFactor;

	// Mask to apply to ring buffer indices to wrap the pointer from end to
	// start (the wrapping is what makes it a ringbuffer, yo!)
	static const uint RingBufferMask = RingBufferSize - 1;
}
