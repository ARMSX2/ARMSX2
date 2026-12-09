// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

// Watches the emulation threads from a low-priority thread of its own while a VM runs. Every
// 0.5 s it closes a window with, per thread, CPU time, time spent spinning in waits, time spent
// runnable without a processor, the processors the thread may use and the share of the window on
// each capacity class, plus the frame rate, the longest frame, its own processor time and the EE's
// waits on the other threads as the placement controller last measured them. A thread
// confined to one class is credited with that class without a read; only a thread whose mask spans
// classes has its last processor sampled, once a window. Nothing is formatted or logged unless a
// trace is asked for over the debug socket, or the socket asks for the record.
//
// The five threads register here, and the placement (PlacementApplier.h) sets their masks through
// SetThreadMask. The debug socket can force a thread's mask, or one mask on every other thread of
// the process; a forced mask replaces the plan's, and the sampler puts it back each window if
// anything else moved it. It can also set whether a group of waits spins or sleeps (WaitPolicy.h);
// each window record carries every group's policy.

#include "Placement/PlacementDemand.h"

#include "common/Pcsx2Defs.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace ThreadObserver
{
	enum class Role : u8
	{
		EE,
		GSFront,
		GSBack,
		VU1,
		IOP,
		Count
	};

	/// "ee", "gs", "gsback", "vu1", "iop": the names the debug socket and the record use.
	const char* RoleName(Role role);

	/// Called on the thread itself, at its start and before it exits.
	void RegisterCallingThread(Role role);
	void UnregisterCallingThread(Role role);

	class ScopedThread
	{
	public:
		explicit ScopedThread(Role role)
			: m_role(role)
		{
			RegisterCallingThread(role);
		}
		~ScopedThread() { UnregisterCallingThread(m_role); }
		ScopedThread(const ScopedThread&) = delete;
		ScopedThread& operator=(const ScopedThread&) = delete;

	private:
		Role m_role;
	};

	/// VM start and shutdown. Stop() also drops every forced mask and gives each thread back the
	/// mask it had from the app, and puts every wait group back to Spin. The sampler thread does the
	/// placement record's queued writes once a window (Placement::FlushRecordWrites); Stop() does
	/// what is left.
	void Start();
	void Stop();

	/// The placement's mask for this thread. Records it, so that a thread registering later and a
	/// forced mask being cleared both get it, and applies it (or the forced mask) to the thread if it
	/// is registered. Returns the thread's Cpus_allowed as the kernel then reports it, empty when there
	/// is no thread or it cannot be read.
	std::optional<u64> SetThreadMask(Role role, u64 mask);

	/// The thread ids of the five, 0 for one not registered.
	std::array<u32, static_cast<size_t>(Role::Count)> RegisteredThreads();
	bool IsRegistered(Role role);

	/// What the debug socket forces, if anything. A forced helper mask of 0 is none.
	std::optional<u64> ForcedMask(Role role);
	u64 ForcedHelperMask();

	/// Forces a thread's mask from inside the process, as the debug socket's "mask" does (pcsx2-gsrunner's
	/// -gspin and -gsbackpin).
	void ForceMask(Role role, u64 mask);

	/// The latest window, as numbers: what the placement controller reads. Indexed by Role.
	struct WindowRecord
	{
		u64 seq = 0;
		double seconds = 0;
		u64 frames = 0;
		double frame_ms_max = 0;
		/// Processor time of the whole process over the window.
		double process_cpu_ms = 0;
		/// Emulated cycles over the window. The VU1 and IOP counts are read while their threads write them: a count
		/// is a relaxed load of a 64-bit word, never torn on the hosts that run this, and a window's figure is only
		/// ever used as a rate.
		u64 ee_cycles = 0;
		u64 vu1_cycles = 0;
		u64 iop_cycles = 0;
		/// What the game asked for over the window, counted where the work is handed out (Placement::GuestLoad):
		/// GS primitives and VU1 microprograms started. Read as the cycle counts are.
		u64 gs_prims = 0;
		u64 vu1_programs = 0;
		/// How late each wait group's sleeping waits ran again over the window (Placement::NoteOversleep).
		std::array<Placement::Oversleep, Placement::kWaitGroupCount> overslept{};
		/// Each wait group's waits over the window that their spin caught, and that slept (Placement::TakeWaitCounts).
		std::array<Placement::WaitCounts, Placement::kWaitGroupCount> woke{};
		/// The sampler thread's own processor time over the window, and how many times it woke in it.
		double sampler_cpu_ms = 0;
		u32 sampler_wakes = 0;
		/// The placement controller's windows since the last record that it took as late (NoteControllerLate).
		u32 controller_late = 0;
		/// The shares of the controller's latest window the EE spent waiting on the GS, VU1 and IOP threads
		/// (Demand::ee_wait_share_*, NoteEeWaits); empty where not measured. Its window is the frame metrics' half
		/// second, not aligned with this one.
		std::optional<double> ee_wait_gs;
		std::optional<double> ee_wait_vu1;
		std::optional<double> ee_wait_iop;
		std::array<Placement::ThreadWindow, static_cast<size_t>(Role::Count)> threads{};
	};
	/// False before the first window of a VM.
	bool LatestWindow(WindowRecord* out);
	/// The placement controller took one of its windows as late (a paced window with a frame the limiter saw late).
	void NoteControllerLate();
	/// The EE's wait shares of the placement controller's latest window, for the record.
	void NoteEeWaits(std::optional<double> gs, std::optional<double> vu1, std::optional<double> iop);

	/// One command from the debug socket. Returns a JSON object.
	///   trace on | trace off      log a window record each window
	///   window                    the latest window record
	///   mask <thread> <hex>       force a thread's mask
	///   helpers <hex>             force every thread other than the five onto a mask
	///   clear [<thread>|helpers|waits|<group>]  drop forced masks and wait policies (all of them with no argument)
	///   wait <group|all> spin|sleep  force a wait group's policy: eeongs, gsforwork, vu1forwork, gsback, limiter,
	///                                iopforwork
	///   controller [hold|run]     the placement controller's state; hold freezes it, run lets it go again
	std::string HandleCommand(std::string_view command);
} // namespace ThreadObserver
