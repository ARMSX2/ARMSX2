// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

// Watches the emulation threads from a low-priority thread of its own while a VM runs. Every
// 20 ms it reads the processor each thread last ran on; every 0.5 s it closes a window with,
// per thread, CPU time, time spent spinning in waits, time spent runnable without a processor,
// the processors the thread may use and the share of samples on each capacity class, plus the
// frame rate and the longest frame. Nothing is logged unless a trace is asked for over the debug
// socket.
//
// The debug socket can also force a thread's mask, or one mask on every other thread of the
// process. A forced mask replaces whatever the app's own placement asks for (VMManager routes
// every placement of the five threads through GetForcedMask), and the sampler puts it back each
// window if anything else moved it. Only the debug socket forces a mask; nothing else here
// changes how a thread is placed.

#include "common/Pcsx2Defs.h"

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
	/// mask it had from the app.
	void Start();
	void Stop();

	/// The app's placement asks for `mask` (0 = any processor) for this thread. Returns the mask to
	/// apply: the forced one, if the debug socket set one, else `mask`.
	u64 PlaceMask(Role role, u64 mask);

	/// For placement code that reads a thread's mask back to decide something: `actual` while the
	/// thread is not forced, else the mask the app last asked for, so a forced mask does not leak into
	/// the app's own decisions.
	u64 AppView(Role role, u64 actual);

	/// One command from the debug socket. Returns a JSON object.
	///   trace on | trace off      log a window record each window
	///   window                    the latest window record
	///   mask <thread> <hex>       force a thread's mask
	///   helpers <hex>             force every thread other than the five onto a mask
	///   clear [<thread>|helpers]  drop forced masks (all of them with no argument)
	std::string HandleCommand(std::string_view command);
} // namespace ThreadObserver
