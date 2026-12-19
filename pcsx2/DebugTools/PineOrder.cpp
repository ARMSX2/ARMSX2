// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineOrder.h"

#include "Config.h"
#include "IopThread/IopThreadMode.h"
#include "Memory.h"
#include "R5900.h"
#include "vtlb.h"
#include "common/HostSys.h"

#include <cstring>

namespace PineOrder
{
	static Evidence s_evidence{};

	bool Supported()
	{
#if defined(__linux__) && !defined(__ANDROID__)
		// Without fastmem, all virtual aliases use the same host pages as DMA.
		return Cpu == &intCpu && !CHECK_EEREC && !CHECK_CACHE && !CHECK_FASTMEM && !THREAD_VU1 &&
		       IopThread::GetMode() == IopThreadMode::Off && !Internal::HasAliases() &&
		       eeMem && vtlb_private::vtlbdata.vmap && Ps2MemSize::ExposedRam == Ps2MemSize::MainRam &&
		       !(reinterpret_cast<uptr>(eeMem->Main) & __pagemask) && HostSys::GetRuntimePageSize() == __pagesize;
#else
		return false;
#endif
	}

	bool Arm(u32 addr, u32 value)
	{
		if (s_evidence.armed || (addr & 3) || addr > Ps2MemSize::MainRam - sizeof(value) || !Supported() ||
			std::memcmp(eeMem->Main + addr, &value, sizeof(value)) != 0 || !Internal::Protect(addr))
			return false;
		s_evidence.addr = addr;
		s_evidence.value = value;
		s_evidence.pageSize = __pagesize;
		s_evidence.armed = true;
		return true;
	}

	void OnLoad(u32 addr, u32 pc, u32 value, u64 cycle)
	{
		if (!s_evidence.armed || s_evidence.observed || addr != s_evidence.addr)
			return;

		// Freeze the first observation. Later writes say nothing about this interval.
		s_evidence.observed = true;
		s_evidence.pc = pc;
		s_evidence.loaded = value;
		s_evidence.cycle = cycle;
		s_evidence.clean = Internal::Release() && Supported() && value == s_evidence.value && !s_evidence.gap;
		s_evidence.gap = !s_evidence.clean;
	}

	Evidence Result()
	{
		if (s_evidence.armed && !s_evidence.observed && (!Internal::Protected() || !Supported()))
			s_evidence.gap = true;
		return s_evidence;
	}

	void Reset()
	{
		if (s_evidence.armed)
			Internal::Release();
		s_evidence = {};
	}
} // namespace PineOrder
