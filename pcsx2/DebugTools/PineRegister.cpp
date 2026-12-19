// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineRegister.h"

#include "DebugTools/Debug.h"
#include "R5900.h"
#include "R3000A.h"
#include "VMManager.h"
#include "VU.h"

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
			return (VU0.VI[REG_VPU_STAT].UL & 1) || VU0.branch || VU0.ebit ||
				VU0.pending_q || VU0.pending_p || VU0.fmaccount || VU0.ialucount ||
				VU0.fdiv.enable || VU0.efu.enable || VU0.VIBackupCycles;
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
		if (!Valid(cpu, bank, index) || bank == EECAT_GSPRIV || VMManager::GetState() != VMState::Paused)
			return false;
		// The debugger uses FPRreg::Word() in both host slot formats.
		value = DebugInterface::get(cpu).getRegister(bank, index);
		return true;
	}

	const char* Validate(BreakPointCpu cpu, u32 id, std::span<const u8> before, std::span<const u8> after, bool pc)
	{
		const auto info = Describe(cpu, id);
		if (!info.bits || before.size() != info.bits / 8 || after.size() != before.size())
			return "invalid";
		if (pc != (id == 32) || (info.reason && !pc))
			return "unsupported";
		if (VMManager::GetState() != VMState::Paused)
			return "unsafe";

		if (pc && ((before[0] | after[0]) & 3 ||
			(cpu == BREAKPOINT_EE ? cpuRegs.branch || cpuRegs.IsDelaySlot : iopIsDelaySlot)))
			return "unsafe";
		const u32 bank = id >> 8;
		if ((bank == EECAT_VU0F || bank == EECAT_VU0I) && VectorBusy())
			return "unsafe";
		if (bank == EECAT_VU0I && (id & 0xff) == REG_R)
		{
			u32 raw;
			std::memcpy(&raw, before.data(), sizeof(raw));
			if ((raw & 0xff800000) != 0x3f800000)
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
		DebugInterface::get(cpu).setRegister(id >> 8, id & 0xff, value);
		return Matches(cpu, id, bytes);
	}
} // namespace PineRegister
