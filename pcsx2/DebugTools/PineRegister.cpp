// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineRegister.h"

#include "DebugTools/Debug.h"
#include "DebugTools/PineEntry.h"
#include "DebugTools/PineGS.h"
#include "DebugTools/PineInspect.h"
#include "DebugTools/PineMachine.h"
#include "DebugTools/PineSession.h"
#include "COP0.h"
#include "GS.h"
#include "Hw.h"
#include "R5900.h"
#include "R3000A.h"
#include "VMManager.h"
#include "VU.h"

#include <algorithm>
#include <cstring>
#include <fmt/format.h>

namespace PineRegister
{
	namespace
	{
		struct Bank
		{
			std::string_view name;
			u32 count;
		};

		constexpr Bank banks[] = {
			{"GPR", 35}, {"CP0", 32}, {"FPR", 32}, {"FCR", 32},
			{"VU0f", 33}, {"VU0i", 32}, {"GS", 19}};
		static_assert(std::size(banks) == EECAT_COUNT && IOPCAT_COUNT == 1);

		bool Valid(BreakPointCpu cpu, u32 bank, u32 index)
		{
			return (cpu == BREAKPOINT_EE || (cpu == BREAKPOINT_IOP && bank == IOPCAT_GPR)) &&
				bank < std::size(banks) && index < banks[bank].count;
		}

		bool VectorBusy()
		{
			return (VU0.VI[REG_VPU_STAT].UL & 1) || VU0.branch || VU0.takedelaybranch || VU0.ebit ||
				VU0.pending_q || VU0.pending_p || VU0.fmaccount || VU0.ialucount ||
				VU0.fdiv.enable || VU0.efu.enable || VU0.VIBackupCycles;
		}

		bool PausedOwner()
		{
			return VMManager::Internal::IsOnCPUThread() && VMManager::GetState() == VMState::Paused;
		}

		bool IsolatedStop()
		{
			return PausedOwner() && PineDebug::Entry::Internal::IsRunner() &&
				PineDebug::OwnsPause() && !PineDebug::ExecutionActive() && PineDebug::IsolatedStorage();
		}

		bool CanSetIssueMode()
		{
			// WriteCP0Config always restores the fixed cache-size fields.
			if ((cpuRegs.CP0.n.Config & 0xfc0) != 0x440)
				return false;
#ifdef ARCH_ARM64
			if (Cpu == &recCpu)
				return Cpu->Reset != nullptr;
#endif
			return Cpu == &intCpu;
		}

		bool ReturnAddress(u32 pc)
		{
			return !(pc & 3) && PineDebug::TranslateRam(BREAKPOINT_EE, pc, 4).has_value();
		}

		u32 RawWord(std::span<const u8> bytes)
		{
			u32 word;
			std::memcpy(&word, bytes.data(), sizeof(word));
			return word;
		}

		// Match the four status instances initialized by vu0ExecMicro.
		u32 MicroStatus(u32 status)
		{
			return ((status >> 3) & 0x18) | ((status << 11) & 0x1800) | ((status << 14) & 0x3cf0000);
		}

		bool Uniform(const u32 (&lanes)[4], u32 expected)
		{
			return std::all_of(std::begin(lanes), std::end(lanes), [expected](u32 lane) { return lane == expected; });
		}

		// Undo only saves the visible word. Require every other copy we
		// would overwrite to be reconstructible from that word.
		bool CoherentVector(u32 index)
		{
			const u32 word = VU0.VI[index].UL;
			switch (index)
			{
				case REG_STATUS_FLAG:
					return word <= 0xfff && VU0.statusflag == word && Uniform(VU0.micro_statusflags, MicroStatus(word));
				case REG_CLIP_FLAG:
					return word <= 0xffffff && VU0.clipflag == word && Uniform(VU0.micro_clipflags, word);
				case REG_R:
					return (word & 0xff800000) == 0x3f800000;
				case REG_Q:
					return VU0.q.UL == word;
				case REG_CMSAR0:
					return word <= 0xffff;
				default:
					return true;
			}
		}
	} // namespace

	std::optional<u32> Id(BreakPointCpu cpu, std::string_view category, u32 index)
	{
		for (u32 bank = 0; bank < std::size(banks); ++bank)
		{
			if (banks[bank].name == category && Valid(cpu, bank, index))
				return (bank << 8) | index;
		}
		return {};
	}

	Info Describe(BreakPointCpu cpu, u32 id)
	{
		const u32 bank = id >> 8;
		const u32 index = id & 0xff;
		constexpr Info invalid{"", 0, "invalid", {}};
		if (!Valid(cpu, bank, index))
			return invalid;

		u128 wide{};
		wide.hi = wide.lo = UINT64_MAX;
		const auto word = u128::From32(UINT32_MAX);
		switch (bank)
		{
			case EECAT_GPR:
			{
				if (index == 32)
					return {"pc", 32, "setPC", u128::From32(0xfffffffc)};
				const char* name = index == 33 ? "hi" : index == 34 ? "lo" : R5900::GPR_REG[index];
				const bool ee = cpu == BREAKPOINT_EE;
				return {name, ee ? 128u : 32u, index ? nullptr : "constant", index ? (ee ? wide : word) : u128{}};
			}
			case EECAT_CP0:
				return {R5900::COP0_REG[index], 32, "systemControl", {}};
			case EECAT_FPR:
				return {R5900::COP1_REG_FP[index], 32, nullptr, word};
			case EECAT_FCR:
				// CFC1 exposes only these flags from FCR31. Preserve the rest
				// of the raw slot, including bits fixed on a guest read.
				if (index == 31)
					return {R5900::COP1_REG_FCR[index], 32, nullptr, u128::From32(0x0083c078)};
				return {R5900::COP1_REG_FCR[index], 32, index ? "alias" : "revision", {}};
			case EECAT_VU0F:
				return {index == 32 ? "ACC" : R5900::COP2_REG_FP[index], 128,
					index ? nullptr : "constant", index ? wide : u128{}};
			case EECAT_VU0I:
			{
				const char* name = R5900::COP2_REG_CTL[index];
				// A VI is shown as a raw word. CTC2 preserves its high half.
				if (index && index < REG_STATUS_FLAG)
					return {name, 32, nullptr, u128::From32(0xffff)};
				if (index == REG_I)
					return {name, 32, nullptr, word};
				if (index == REG_R)
					return {name, 32, nullptr, u128::From32(0x007fffff)};
				return {name, 32, index ? "vectorControl" : "constant", {}};
			}
			case EECAT_GSPRIV:
				return {R5900::GS_REG_PRIV[index], 64, "mmio", {}};
			default:
				return invalid;
		}
	}

	Info Policy(BreakPointCpu cpu, u32 id)
	{
		const Info info = Describe(cpu, id);
		if (!info.bits || cpu != BREAKPOINT_EE || !IsolatedStop())
			return info;
		const auto locked = [&](const char* reason) { return Info{info.name, info.bits, reason, {}}; };
		const auto writable = [&](u32 mask) { return Info{info.name, info.bits, nullptr, u128::From32(mask)}; };
		const u32 index = id & 0xff;
		switch (id >> 8)
		{
			case EECAT_CP0:
			{
				if (index == 14 || index == 30)
				{
					if (cpuRegs.branch || cpuRegs.IsDelaySlot)
						return locked("delaySlot");
					return ReturnAddress(cpuRegs.CP0.r[index]) ? writable(0xfffffffc) : locked("unmapped");
				}
				if (index == 16)
					return CanSetIssueMode() ? writable(0x40000) : locked("configState");
				constexpr const char* reasons[] = {
					"tlb", "tlb", "tlb", "tlb", "tlb", "tlb", "tlb", "reserved",
					"exception", "timer", "tlb", "timer", "interrupt", "exception", nullptr, "revision",
					nullptr, "reserved", "reserved", "reserved", "reserved", "reserved", "reserved", "reserved",
					"debug", "counter", "reserved", "reserved", "cache", "cache", nullptr, "reserved"};
				static_assert(std::size(reasons) == banks[EECAT_CP0].count);
				return locked(reasons[index]);
			}
			case EECAT_VU0F:
				return index && VectorBusy() ? locked("vectorBusy") : info;
			case EECAT_VU0I:
				if (!index)
					return info;
				if (index == REG_FBRST)
					return locked("vectorReset");
				if (index == REG_CMSAR1)
					return locked("vectorLaunch");
				if (index == REG_MAC_FLAG || index == REG_TPC || index == REG_VPU_STAT)
					return locked("vectorResult");
				if (VectorBusy())
					return locked("vectorBusy");
				if (!CoherentVector(index))
					return locked("vectorState");
				switch (index)
				{
					case REG_STATUS_FLAG: return writable(0xfc0);
					case REG_CLIP_FLAG: return writable(0xffffff);
					case REG_Q: return writable(UINT32_MAX);
					case REG_CMSAR0: return writable(0xffff);
					default: return info.reason ? locked("reserved") : info;
				}
			case EECAT_GSPRIV:
				switch (index)
				{
					case 14: return writable(0xffffff);
					case 15:
					case 16: return locked("interrupt");
					case 18: return locked("signal");
					case 0:
					case 7:
					case 8:
					case 9:
					case 10: return locked("display");
					default: return locked(index < 7 ? "timing" : "transfer");
				}
			default:
				return info;
		}
	}

	std::string Hex(u128 value, u32 bits)
	{
		switch (bits)
		{
			case 32: return fmt::format("{:08x}", value._u32[0]);
			case 64: return fmt::format("{:016x}", value.lo);
			case 128: return fmt::format("{:016x}{:016x}", value.hi, value.lo);
			default: return {};
		}
	}

	bool Read(BreakPointCpu cpu, u32 id, u128& value)
	{
		const u32 bank = id >> 8;
		const u32 index = id & 0xff;
		if (!Valid(cpu, bank, index) || !PausedOwner())
			return false;
		if (bank == EECAT_GSPRIV)
		{
			if (index != 14 || !IsolatedStop())
				return false;
			const auto snapshot = PineGS::Capture();
			if (snapshot.unavailable)
				return false;
			value = snapshot.values[index];
			return true;
		}
		// The debugger uses FPRreg::Word() in both host slot formats.
		value = DebugInterface::get(cpu).getRegister(bank, index);
		return true;
	}

	const char* Validate(BreakPointCpu cpu, u32 id, std::span<const u8> before, std::span<const u8> after, bool pc)
	{
		const auto info = Policy(cpu, id);
		if (!info.bits || before.size() != info.bits / 8 || after.size() != before.size())
			return "invalid";
		if (!PausedOwner())
			return "unsafe";
		if (pc != (id == 32) || (info.reason && !pc))
			return "unsupported";

		if (pc && ((before[0] | after[0]) & 3 ||
			(cpu == BREAKPOINT_EE ? cpuRegs.branch || cpuRegs.IsDelaySlot : iopIsDelaySlot)))
			return "unsafe";
		const u32 bank = id >> 8;
		if (bank == EECAT_CP0 && ((id & 0xff) == 14 || (id & 0xff) == 30) &&
			(!ReturnAddress(RawWord(before)) || !ReturnAddress(RawWord(after))))
			return "unmapped";
		if ((bank == EECAT_VU0F || bank == EECAT_VU0I) && VectorBusy())
			return "unsafe";
		if (bank == EECAT_VU0I && (id & 0xff) == REG_R)
		{
			if ((RawWord(before) & 0xff800000) != 0x3f800000)
				return "unsafe";
		}

		// Reject a change to a protected bit instead of silently masking it.
		for (size_t i = 0; i < before.size(); ++i)
		{
			if ((before[i] ^ after[i]) & ~info.mask._u8[i])
				return "unsafe";
		}
		return nullptr;
	}

	bool Matches(BreakPointCpu cpu, u32 id, std::span<const u8> bytes)
	{
		u128 value;
		return bytes.size() == Describe(cpu, id).bits / 8 && Read(cpu, id, value) &&
			std::memcmp(value._u8, bytes.data(), bytes.size()) == 0;
	}

	bool Store(BreakPointCpu cpu, u32 id, std::span<const u8> bytes, bool pc)
	{
		u128 current;
		if (bytes.size() > sizeof(current) || !Read(cpu, id, current) ||
			Validate(cpu, id, {current._u8, bytes.size()}, bytes, pc))
			return false;
		u128 value{};
		std::memcpy(value._u8, bytes.data(), bytes.size());
		const u32 bank = id >> 8;
		const u32 index = id & 0xff;
		const u32 word = value._u32[0];
		if (bank == EECAT_CP0)
		{
			if (index == 16)
			{
				WriteCP0Config(word);
#ifdef ARCH_ARM64
				// Each compiled block embeds the Config.DIE issue cost.
				if (Cpu == &recCpu)
					Cpu->Reset();
#endif
			}
			else if (index == 14 || index == 30)
				cpuRegs.CP0.r[index] = word; // ERET consumes the saved address later.
			else
				return false;
		}
		else if (bank == EECAT_GSPRIV)
		{
			if (index != 14)
				return false;
			gsWrite64_page_00(GS_BGCOLOR, value.lo);
		}
		else if (bank == EECAT_VU0I)
		{
			VU0.VI[index].UL = word;
			if (index == REG_Q)
				VU0.q.UL = word;
			else if (index == REG_CLIP_FLAG)
			{
				VU0.clipflag = word;
				std::fill_n(VU0.micro_clipflags, 4, word);
			}
			else if (index == REG_STATUS_FLAG)
			{
				VU0.statusflag = word;
				std::fill_n(VU0.micro_statusflags, 4, MicroStatus(word));
			}
			if (!CoherentVector(index))
				return false;
		}
		else
			DebugInterface::get(cpu).setRegister(bank, index, value);
		return Matches(cpu, id, bytes);
	}
} // namespace PineRegister
