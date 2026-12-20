// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "DebugTools/Breakpoints.h"
#include "IopThread/IopThreadMode.h"

namespace PinePoint
{
#ifdef ENABLE_PINE_DEBUGGER
	bool UnskewedLockstep();
#endif

	// The same probe state can be used on either CPU while the other
	// waits for the handoff. A skewed worker can run additional slices.
	inline bool Serialized()
	{
		const auto mode = IopThread::GetMode();
#ifdef ENABLE_PINE_DEBUGGER
		return mode == IopThreadMode::Off || (mode == IopThreadMode::Lockstep && UnskewedLockstep());
#else
		return mode == IopThreadMode::Off;
#endif
	}
}

#ifdef ENABLE_PINE_DEBUGGER
#include <array>
#include <optional>
#include <span>

namespace PinePoint
{
	struct Row
	{
		u32 seq, start, end, pc, address, size, total;
		u64 cycle;
		BreakPointCpu cpu;
		MemCheckCondition access;
		bool predicateFault;
		std::string format;
		std::vector<std::optional<u64>> values;
		u32 floating = 0;
		u32 va = 0;
		bool committed = false;
		bool accessFault = false;
		bool change = false;
		u32 word = 0, successor = 0, registerSize = 0;
		std::array<u8, 16> registerBytes{};
		std::array<u8, 16> before{}, after{};
	};

	// A stopped instruction can be dispatched repeatedly while another CPU
	// runs or another point on the same instruction requests a stop.
	class Dispatch
	{
	public:
		Dispatch(BreakPointCpu cpu, u32 pc);
		~Dispatch();
		Dispatch(const Dispatch&) = delete;
		Dispatch& operator=(const Dispatch&) = delete;

	private:
		BreakPointCpu m_cpu;
	};

	void Redirect(BreakPointCpu cpu);

	// CPU owner only. Retain the first 64 records until session teardown.
	std::span<const Row> Rows();
	u32 Dropped();
	void Reset();
	const Row* Trigger();
	bool PredicateFault();
	bool Committed();
	bool SupportsChange(BreakPointCpu cpu);

	// Staged only for CPU accesses to ordinary RAM. Compare at retirement
	// boundary after the successor PC has been selected and before events.
	void PrepareEE(u32 pc, u32 word, u32 va);
	void Stage(BreakPointCpu cpu, u32 pc, u32 word, u32 va, u32 address, u32 size, MemCheckCondition access);
	void Cancel(BreakPointCpu cpu);
	bool Pending(BreakPointCpu cpu);
	bool ValidFormat(DebugInterface& cpu, std::string_view format);
} // namespace PinePoint
#endif
