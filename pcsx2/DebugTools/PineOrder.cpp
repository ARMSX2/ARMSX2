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
	static R5900cpu* s_provider = nullptr;
	static Evidence s_evidence{};

	bool Supported()
	{
#if defined(__linux__) && !defined(__ANDROID__)
		bool supported = Cpu == &intCpu && !CHECK_EEREC;
#ifdef ARCH_ARM64
		supported |= Cpu == &recCpu && CHECK_EEREC && SysMemory::HasCodeMemory();
#endif
		return supported && (!s_provider || (Cpu == s_provider && CHECK_FASTMEM == s_evidence.fastmem)) &&
		       !CHECK_CACHE && !THREAD_VU1 && IopThread::GetMode() == IopThreadMode::Off && Internal::MappingsSupported() &&
		       eeMem && SysMemory::IsAllocated() && SysMemory::GetDataFileHandle() && eeMem->Main == SysMemory::GetEEMem() &&
		       reinterpret_cast<u8*>(vtlb_private::vtlbdata.vmap) == SysMemory::GetVTLBVirtualMap() &&
		       Ps2MemSize::ExposedRam == Ps2MemSize::MainRam &&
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
		s_provider = Cpu;
		s_evidence.addr = addr;
		s_evidence.value = value;
		s_evidence.pageSize = __pagesize;
		s_evidence.fastmem = CHECK_FASTMEM;
		s_evidence.aliases = Internal::AliasCount();
		s_evidence.armed = true;
		return true;
	}

	bool BeginStore(u32 addr, u32 value, u64 occurrence)
	{
		if (!occurrence || !Arm(addr, value))
			return false;
		s_evidence.producer = occurrence;
		return true;
	}

	static void Gap(const char* reason)
	{
		if (s_evidence.gap)
			return;
		s_evidence.gap = true;
		s_evidence.faultOffset = Internal::FaultOffset();
		s_evidence.reason = s_evidence.faultOffset != UINT32_MAX ? "pageWrite" : reason;
	}

	bool Edit(u32 addr, u32 before, u32 after, u64 occurrence)
	{
		if (!occurrence || !s_evidence.armed || s_evidence.edited || s_evidence.observed ||
			s_evidence.producer != occurrence || s_evidence.addr != addr || s_evidence.value != before)
			return false;
		if (Result().gap || !Internal::WriteGuarded(addr, before, after))
		{
			Gap("guardLost");
			return false;
		}
		s_evidence.value = after;
		s_evidence.edited = true;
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
		if (!Internal::Release())
			Gap("guardLost");
		else if (s_evidence.producer && !s_evidence.edited)
			Gap("missingEdit");
		else if (!Supported())
			Gap("modeChanged");
		else if (value != s_evidence.value)
			Gap("valueMismatch");
		s_evidence.clean = !s_evidence.gap;
	}

	Evidence Result()
	{
		if (s_evidence.armed && !s_evidence.observed)
		{
			if (!Internal::Protected())
				Gap("guardLost");
			else if (!Supported())
				Gap("modeChanged");
		}
		return s_evidence;
	}

	void Reset()
	{
		if (s_evidence.armed)
			Internal::Release();
		s_provider = nullptr;
		s_evidence = {};
	}
} // namespace PineOrder
