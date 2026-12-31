// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "VuSnapshot.h"

#include "SaveState.h"
#include "VUmicro.h"
#include "VuCachedInterp.h"

#include <cstring>
#include <vector>

#include <gtest/gtest.h>

namespace recompiler_tests {

// Turns the VU interpreters' block cache on or off for the scope.
class ScopedCachedEnable
{
public:
	explicit ScopedCachedEnable(bool on)
		: m_saved(VuCachedInterp::IsEnabled())
	{
		VuCachedInterp::SetEnabled(on);
	}
	~ScopedCachedEnable() { VuCachedInterp::SetEnabled(m_saved); }

private:
	bool m_saved;
};

// Clears both VUs with their memories and runs them on the interpreters for the scope. Its end puts all of it back.
class ScopedVus
{
public:
	ScopedVus()
	{
		ResetInterpreters();
		for (u32 i = 0; i < 2; ++i)
		{
			VURegs& vu = vuRegs[i];
			m_regs[i] = vu;
			m_micro[i].assign(vu.Micro, vu.Micro + kProgSize[i]);
			m_mem[i].assign(vu.Mem, vu.Mem + kMemSize[i]);
			VuSnapshot::ZeroGlobals(i);
			std::memset(vu.Micro, 0, kProgSize[i]);
			std::memset(vu.Mem, 0, kMemSize[i]);
		}
		CpuVU0 = &CpuIntVU0;
		CpuVU1 = &CpuIntVU1;
	}

	~ScopedVus()
	{
		ResetInterpreters();
		for (u32 i = 0; i < 2; ++i)
		{
			vuRegs[i] = m_regs[i];
			std::memcpy(vuRegs[i].Micro, m_micro[i].data(), kProgSize[i]);
			std::memcpy(vuRegs[i].Mem, m_mem[i].data(), kMemSize[i]);
		}
		CpuVU0 = m_cpu_vu0;
		CpuVU1 = m_cpu_vu1;
		g_vu0MemUsesHandler = m_mem_uses_handler;
	}

	ScopedVus(const ScopedVus&) = delete;
	ScopedVus& operator=(const ScopedVus&) = delete;

	// Comes before a change of the registers, because VU0 may still owe them a run.
	static void ResetInterpreters()
	{
		CpuIntVU0.Reset();
		CpuIntVU1.Reset();
	}

private:
	static constexpr u32 kProgSize[] = {VU0_PROGSIZE, VU1_PROGSIZE};
	static constexpr u32 kMemSize[] = {VU0_MEMSIZE, VU1_MEMSIZE};

	VURegs m_regs[2];
	std::vector<u8> m_micro[2], m_mem[2];
	BaseVUmicroCPU* m_cpu_vu0 = CpuVU0;
	BaseVUmicroCPU* m_cpu_vu1 = CpuVU1;
	bool m_mem_uses_handler = g_vu0MemUsesHandler;
};

// Saves the VU parts of a savestate to a buffer, or loads them from it.
class VuSaveState final : public SaveStateBase
{
public:
	VuSaveState(VmStateBuffer& buf, bool saving)
		: SaveStateBase(buf)
		, m_saving(saving)
	{
	}

	bool FreezeVu() { return vuMicroFreeze(); }
	bool FreezeVuAndMtvu() { return vuMicroFreeze() && mtvuFreeze(); }

	void FreezeMem(void* data, int size) override
	{
		if (!size)
			return;
		if (m_saving)
		{
			if (static_cast<u32>(m_idx + size) > m_memory.size())
				m_memory.resize(static_cast<u32>(m_idx + size));
			std::memcpy(&m_memory[m_idx], data, size);
		}
		else
		{
			ASSERT_LE(static_cast<u32>(m_idx + size), m_memory.size());
			std::memcpy(data, &m_memory[m_idx], size);
		}
		m_idx += size;
	}

	bool IsSaving() const override { return m_saving; }

private:
	bool m_saving;
};

} // namespace recompiler_tests
