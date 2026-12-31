// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>
#include "common/Threading.h"
#include "common/Timer.h"

namespace PerformanceMetrics
{
	/// Time the EE waited and the GS thread napped, in GetCPUTicks() units. The 1 Hz log line prints and clears them.
	extern std::atomic<u64> g_ee_wait_vu_ticks, g_ee_wait_ring_ticks, g_ee_wait_gs_ticks, g_gs_naps, g_gs_nap_ticks;

	enum class InternalFPSMethod
	{
		None,
		GSPrivilegedRegister,
		DISPFBBlit
	};

	class AverageFPS
	{
	private:
		static constexpr size_t FPS_BUFFER_SIZE = 16;
		std::array<float, FPS_BUFFER_SIZE> fps_buff{};
		size_t count = 0;
		size_t pos = 0;
		float avg_fps = 0.0f;

	public:
		void ClearStats()
		{
			count = 0;
			pos = 0;
			fps_buff.fill(0.0f);
			avg_fps = 0.0f;
		}

		void UpdateAvgFPS(float new_fps_val)
		{
			// If the change is quite dramatic, the user has either turned off the frame limiter or the game is dying.
			// Clear it to catch it up quickly.
			if (count > 0)
			{
				const float last_fps_val = fps_buff[(pos - 1) & (FPS_BUFFER_SIZE - 1)];
				if (std::abs(last_fps_val - new_fps_val) > last_fps_val * 0.20f)
					ClearStats();
			}

			fps_buff[pos] = new_fps_val;
			pos = (pos + 1) & (FPS_BUFFER_SIZE - 1); // if you use values which don't become all 1's, make it %.
			count = std::min(count + 1, FPS_BUFFER_SIZE);

			float avg_sum = 0.0f;

			for (size_t i = 0; i < count; i++)
			{
				avg_sum += fps_buff[i];
			}

			avg_fps = avg_sum / static_cast<float>(count);
		}

		float GetAvgFPS()
		{
			return avg_fps;
		}
	};

	static constexpr u32 NUM_FRAME_TIME_SAMPLES = 150;
	using FrameTimeHistory = std::array<float, NUM_FRAME_TIME_SAMPLES>;

	void Clear();
	void Reset();
	/// A frame was presented, or left out only by the present throttle. GS thread.
	void OnFrameShown();
	/// A field has passed: the CPU thread hands its vsync to the GS thread, at `now_ticks` (GetCPUTicks()). CPU thread.
	/// The speed is the rate of these.
	void OnFieldPassed(u64 now_ticks);
	/// Every vsync packet. GS thread. Closes a window about every 0.5 s.
	void Update(bool gs_register_write, bool fb_blit, Common::Timer::Value now = Common::Timer::GetCurrentValue());
	/// The field of the last Update() had no register write then, and has one now: written after its packet. GS thread.
	void AddRegisterWrite();
	void OnGPUPresent(float gpu_time, u64 vs_invocations, u64 ps_invocations);

	/// Logs the whole-session average framerate (frames since Clear() over
	/// wall time). Called at VM shutdown so every -logfile run records it.
	void LogSessionSummary();

	/// Swap chains created since Clear(), which runs once the game has booted, so the boot's own swap chain
	/// is not counted. Any thread.
	void OnSwapChainCreated();
	u32 GetSwapChainRebuilds();

	/// Android ADPF (PerformanceHintManager): the threads the OS ramps CPU clocks for toward the frame
	/// deadline, instead of leaving them low under emulation's bursty load. The thread placement
	/// (Placement::ApplyPlan) gives it the threads of the plan in effect; a different list ends the
	/// session and the next frame opens one over the new list. No-op on non-Android and below API 33
	/// (symbols resolved via dlsym).
	void AdpfSetThreads(const std::vector<int32_t>& tids);
	/// Enable/disable ADPF hinting at runtime (settings toggle). Default OFF (experimental).
	void AdpfSetEnabled(bool enabled);
	/// Close the ADPF session and forget registered threads (VM shutdown).
	void AdpfShutdown();

	/// The CPU thread's frame-work clock, driven by the frame limiter
	/// (VMManager::Internal::Throttle). It measures the frame's active EE/GS/VU work, excluding
	/// the deliberate limiter sleep. The limiter waits twice per frame, at vsync start and at
	/// vsync end, so a frame's work is two segments. OnFrameWorkSegmentComplete() closes the
	/// segment that just ended (called at Throttle entry, before the sleep) and returns its length
	/// in GetCPUTicks() units, or zero if no segment was open; `frame_end` marks the frame's last
	/// wait. OnFrameWorkBegin() opens the next segment after the sleep. OnFrameWorkPaused()
	/// invalidates the frame when not frame-limiting (unlimited, host-vsync pacing, execution
	/// interrupted), so no duration that includes a wait is measured.
	u64 OnFrameWorkSegmentComplete(u64 now_ticks, bool frame_end);
	void OnFrameWorkBegin();
	void OnFrameWorkPaused();

	/// The CPU (EE) thread's own CPU time, in Threading::GetThreadTicksPerSecond() units.
	/// Reads the handle SetCPUThread() registered. Zero if no CPU thread is registered.
	u64 GetCPUThreadCPUTime();

	/// Sets the EE thread for CPU usage calculations.
	void SetCPUThread(Threading::ThreadHandle thread);

	/// Sets timers for GS software threads.
	void SetGSSWThreadCount(u32 count);
	void SetGSSWThread(u32 index, Threading::ThreadHandle thread);

	/// Sets the timer for the GS back thread (exists only with GS multi-threading on). Registered by
	/// the back thread itself at entry and cleared once it has joined; an empty handle means
	/// no such thread exists, which is the default configuration. Under the pipelined split
	/// the GS work is roughly halved between this thread and the MTGS thread, so the plain
	/// "GS" figure alone reads as a ~50% drop in GS cost that never happened.
	void SetGSBackThread(Threading::ThreadHandle thread);

	/// Sets the timer for the IOP thread (exists only while the IOP runs on its own thread, concurrently
	/// with the EE). Registered by the VM when it starts the thread and cleared before it is joined; an empty
	/// handle means no such thread exists, which is the default configuration. Without it, IOP work
	/// moved off the EE thread would look like a drop in EE cost.
	void SetIOPThread(Threading::ThreadHandle thread);

	u64 GetFrameNumber();
#ifdef PCSX2_RECOMPILER_TESTS
	/// The fields counted with a display register write, since the start.
	u64 GetRegisterWriteFieldsForTest();
	/// The fields OnFieldPassed() has counted, since the start.
	u64 GetFieldsPassedForTest();
#endif

	InternalFPSMethod GetInternalFPSMethod();
	bool IsInternalFPSValid();

	float GetFPS();
	float GetAvgVPS();
	float GetInternalFPS();
	float GetSpeed();
	float GetAverageFrameTime();
	float GetMinimumFrameTime();
	float GetMaximumFrameTime();
	/// Who takes the longest frame, each with a window of its own: the thread observer, and the placement runtime at the
	/// frame sampler's window.
	enum class LongestFrameReader : u8
	{
		ThreadObserver,
		Placement,
		Count,
	};
	/// The longest frame since `reader` last took it, in ms.
	float TakeLongestFrameTime(LongestFrameReader reader);

	double GetCPUThreadUsage();
	double GetCPUThreadAverageTime();
	float GetGSThreadUsage();
	float GetGSThreadAverageTime();
	/// The GS's cost a field over the last window, in ns: the most of the GS thread's CPU time, the GS back thread's
	/// and the GPU's (where the device times it). 0 before the first window. `window` counts the windows. Any thread.
	s64 GetGSFieldCost(u32* window = nullptr);
	/// True while a GS back thread is registered. Both figures below read zero when it is not.
	bool HasGSBackThread();
	float GetGSBackThreadUsage();
	float GetGSBackThreadAverageTime();
	float GetVUThreadUsage();
	float GetVUThreadAverageTime();
	/// True while an IOP thread is registered. Both figures below read zero when it is not.
	bool HasIOPThread();
	float GetIOPThreadUsage();
	float GetIOPThreadAverageTime();

	u32 GetGSSWThreadCount();
	double GetGSSWThreadUsage(u32 index);
	double GetGSSWThreadAverageTime(u32 index);

	float GetGPUUsage();
	float GetGPUAverageTime();
	/// GPU time for the most recent present only, not a window average. Used by the
	/// per-frame stats series, where an averaged value would hide the spike.
	float GetLastGPUTime();
	double GetGPUAverageVSInvocations();
	double GetGPUAveragePSInvocations();

	const FrameTimeHistory& GetFrameTimeHistory();
	u32 GetFrameTimeHistoryPos();

	/// Whether the open GS device can time the GPU. Set by the GS thread when the device opens. Without a
	/// timer GetGPUUsage() reads zero whatever the GPU is doing, so a reader must not take that as idle.
	void SetGPUTimerSupported(bool supported);
	bool HasGPUTimer();

	/// The figures of the last window Update() closed (about every 0.5 s), copied together as one
	/// consistent set. `sequence` counts the windows closed so far and never goes back, so a reader can
	/// tell when a new window has arrived.
	struct WindowSnapshot
	{
		u32 sequence = 0;
		float seconds = 0.0f; // wall time the window covers
		float speed = 0.0f; // percent of the nominal frame rate, as GetSpeed()
		double ee_usage = 0.0; // percent of one core, as GetCPUThreadUsage()
		float gs_usage = 0.0f;
		float gs_back_usage = 0.0f;
		float vu_usage = 0.0f;
		float iop_usage = 0.0f;
		float gpu_usage = 0.0f;
		bool has_gs_back_thread = false;
		bool has_iop_thread = false;
		bool has_gpu_timer = false;
		// What each thread cost per frame over the window, in milliseconds (CPU time per frame; the GPU's own
		// time per frame). Unlike the usage figures these do not saturate at 100%, so they can show a thread
		// getting cheaper while it is still the limit.
		float ee_ms = 0.0f;
		float gs_ms = 0.0f;
		float gs_back_ms = 0.0f;
		float gpu_ms = 0.0f;
		// Times the GS thread blocked on the GPU out of turn (GSPerfMon::GpuBlockingWaits), per vsync of the window.
		float gpu_waits_per_frame = 0.0f;
	};

	/// False when no window has been closed yet or the GS thread is in the middle of closing one (try again
	/// later). Safe to call from any thread.
	bool TryGetWindowSnapshot(WindowSnapshot* out);
} // namespace PerformanceMetrics
