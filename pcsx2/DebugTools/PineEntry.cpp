// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineEntry.h"

#include "Config.h"
#include "DebugTools/PineRetire.h"
#include "DebugTools/PineSession.h"
#include "Memory.h"
#include "R5900.h"
#include "VMManager.h"
#include "vtlb.h"

#include "common/Path.h"
#include "common/SHA256.h"

#include <atomic>
#include <cstring>
#include <utility>

namespace PineDebug::Entry
{
	bool Internal::Gate::Arm(std::string path, u32 crc, bool already_loaded)
	{
		if (m_state != State::Idle || already_loaded || path.empty() || !crc)
			return false;
		m_path = std::move(path);
		m_entry.crc = crc;
		m_state = State::Waiting;
		return true;
	}

	void Internal::Gate::Bind(std::string_view path, u32 crc, u32 entry, std::optional<BootWords> boot)
	{
		if (!Waiting())
			return;
		m_entry.pc = entry;
		m_entry.boot = boot;
		m_state = path == m_path && crc == m_entry.crc && entry && !(entry & 3) && entry < Ps2MemSize::ExposedRam ?
			State::Bound : State::Failed;
	}

	bool Internal::Gate::AllowDispatch(const Evidence& current)
	{
		if (m_state == State::Bound)
		{
			if (current.pc != m_entry.pc || current.crc != m_entry.crc ||
				(m_entry.boot && (m_entry.boot->pc != current.pc || m_entry.boot->after != current.word)))
				m_state = State::Failed;
			else
			{
				m_entry.word = current.word;
				m_entry.compiled = current.compiled;
				m_entry.cycle = current.cycle;
				m_state = State::Hit;
			}
			return false;
		}
		return m_state != State::Failed;
	}

	const Evidence* Internal::Gate::Get() const
	{
		return m_state == State::Hit ? &m_entry : nullptr;
	}

	namespace
	{
		// One boot per runner process. Discard storage even if boot fails.
		enum class Boot : u8 { Disabled, Checkpoint, Entry };
		std::atomic<Boot> s_boot{Boot::Disabled};
		bool s_ready = false;
		Internal::Gate s_gate;

		bool ReadEntry(u32 pc, u32& word)
		{
			using namespace vtlb_private;
			if (!eeMem || !vtlbdata.vmap || (pc & 3) || pc >= Ps2MemSize::ExposedRam)
				return false;
			const auto page = vtlbdata.vmap[pc >> VTLB_PAGE_BITS];
			if (page.isHandler(pc) || page.assumePtr(pc) != reinterpret_cast<uptr>(eeMem->Main + pc))
				return false;
			std::memcpy(&word, eeMem->Main + pc, sizeof(word));
			return true;
		}

		bool BeforeDispatch()
		{
			if (s_gate.Waiting())
				return true;
			const u32 pc = cpuRegs.pc;
			u32 word;
			return ReadEntry(pc, word) && (Cpu != &intCpu || word == cpuRegs.code) &&
				s_gate.AllowDispatch({pc, word, VMManager::GetCurrentCRC(), cpuRegs.cycle, Cpu != &intCpu});
		}
	} // namespace

	static std::string s_binary;

	std::string_view Binary()
	{
		return s_binary;
	}

	void ConfigureRunner(bool stop_at_entry)
	{
#if defined(__linux__) && !defined(__ANDROID__)
		// A source revision cannot identify a locally built runner with uncommitted changes.
		if (s_binary.empty())
			SHA256Digest::HashFile("/proc/self/exe", &s_binary);
#endif
		s_boot.store(stop_at_entry ? Boot::Entry : Boot::Checkpoint, std::memory_order_release);
	}

	bool Internal::IsRunner()
	{
		return s_boot.load(std::memory_order_acquire) != Boot::Disabled;
	}

	bool Internal::Requested()
	{
		return s_boot.load(std::memory_order_acquire) == Boot::Entry;
	}

	void Internal::ApplySettings()
	{
		if (!Internal::Requested())
			return;

		// Game settings can override the runner's base settings at ELF load.
		if (!s_ready)
			EmuConfig.EnablePINE = false;
		EmuConfig.HostFs = false;
		EmuConfig.DEV9.EthEnable = false;
		EmuConfig.DEV9.HddEnable = false;
		EmuConfig.AutosaveOnShutdown = false;
		EmuConfig.AutosaveIntervalMinutes = 0;
		for (auto& card : EmuConfig.Mcd)
			card.Enabled = false;
	}

	bool Arm()
	{
		if (!Internal::Requested() || s_ready || VMManager::GetState() != VMState::Paused ||
			!VMManager::Internal::IsFastBootInProgress() || !IsolatedStorage() || CHECK_CACHE || PineRetire::Guarded())
			return false;
		const std::string& override_path = VMManager::Internal::GetELFOverride();
		std::string path = override_path.empty() ? VMManager::GetDiscELF() :
			"host:" + std::string(Path::GetFileName(override_path));
		if (!s_gate.Arm(std::move(path), VMManager::GetDiscCRC(), VMManager::GetCurrentCRC() != 0))
			return false;

		// The interpreter selects the guarded loop once, before running the BIOS.
		if (Cpu == &intCpu)
			PineRetire::GuardCode(BeforeDispatch);
		return true;
	}

	std::optional<u32> Internal::EntryWord()
	{
		u32 word;
		if (s_gate.Waiting() && ReadEntry(VMManager::Internal::GetCurrentELFEntryPoint(), word))
			return word;
		return {};
	}

	bool Internal::OnEntryCompiling(std::optional<BootWords> boot)
	{
		if (!s_gate.Waiting())
			return false;
		s_gate.Bind(VMManager::GetCurrentELF(), VMManager::GetCurrentCRC(), VMManager::Internal::GetCurrentELFEntryPoint(), boot);
		// The VM has just invalidated the recompilers. Only the new entry block
		// needs a runtime guard. Compiling it alone cannot establish a stop.
		if (Cpu != &intCpu)
			PineRetire::GuardCode(BeforeDispatch);
		return true;
	}

	bool Finish()
	{
		if (!Internal::Requested() || s_ready)
			return false;
		const bool stopped = PineRetire::GuardTripped();
		PineRetire::GuardCode(nullptr);
		if (Cpu != &intCpu)
			Cpu->Reset();
		const Evidence* hit = s_gate.Get();
		u32 word;
		s_ready = stopped && hit && VMManager::GetState() == VMState::Paused && IsolatedStorage() &&
			VMManager::Internal::HasBootedELF() && VMManager::GetDiscCRC() == hit->crc &&
			VMManager::GetCurrentCRC() == hit->crc && cpuRegs.pc == hit->pc && ReadEntry(hit->pc, word) && word == hit->word;
		return s_ready;
	}

	const Evidence* Get()
	{
		return s_ready ? s_gate.Get() : nullptr;
	}

	void Clear()
	{
		if (s_ready)
			s_gate = {};
	}
} // namespace PineDebug::Entry
