// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineRegister.h"
#include "DebugTools/PineEntry.h"
#include "DebugTools/PineGS.h"
#include "DebugTools/PineMachine.h"
#include "GS.h"
#include "Hw.h"
#include "MemoryTypes.h"
#include "R5900.h"
#include "R5900OpcodeTables.h"
#include "R3000A.h"
#include "VMManager.h"
#include "VU.h"
#include "vtlb.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <gtest/gtest.h>

namespace
{
	namespace Reg = PineRegister;
	constexpr auto ee = BREAKPOINT_EE;
	constexpr auto iop = BREAKPOINT_IOP;

	constexpr u32 Key(u32 category, u32 index)
	{
		return (category << 8) | index;
	}

	u128 Wide(u64 hi, u64 lo)
	{
		u128 value{};
		value.hi = hi;
		value.lo = lo;
		return value;
	}

	class PineRegisterTest : public ::testing::Test
	{
	protected:
		const VMState saved_state = VMManager::GetState();
		const cpuRegisters saved_cpu = cpuRegs;
		const fpuRegisters saved_fpu = fpuRegs;
		const psxRegisters saved_iop = psxRegs;
		const VURegs saved_vu = VU0;
		const bool saved_format = g_eeFprSlotsRelocated;
		const bool saved_slot = iopIsDelaySlot;

		void SetUp() override
		{
			VMManager::Internal::SetStateForTests(VMState::Paused);
			cpuRegs.branch = cpuRegs.IsDelaySlot = 0;
			iopIsDelaySlot = false;
			VU0.VI[REG_VPU_STAT].UL = 0;
			VU0.branch = VU0.ebit = VU0.pending_q = VU0.pending_p = 0;
			VU0.takedelaybranch = false;
			VU0.fmaccount = VU0.ialucount = VU0.VIBackupCycles = 0;
			VU0.fdiv.enable = VU0.efu.enable = 0;
		}

		void TearDown() override
		{
			cpuRegs = saved_cpu;
			fpuRegs = saved_fpu;
			psxRegs = saved_iop;
			VU0 = saved_vu;
			g_eeFprSlotsRelocated = saved_format;
			VMManager::Internal::SetStateForTests(saved_state);
			iopIsDelaySlot = saved_slot;
		}

		static void RoundTrip(BreakPointCpu cpu, u32 id, u128 from, u128 to, bool pc = false)
		{
			const auto info = Reg::Describe(cpu, id);
			ASSERT_TRUE(info.bits == 32 || info.bits == 64 || info.bits == 128);
			const std::span<const u8> before(from._u8, info.bits / 8);
			const std::span<const u8> after(to._u8, info.bits / 8);
			ASSERT_TRUE(Reg::Matches(cpu, id, before));
			ASSERT_EQ(Reg::Validate(cpu, id, before, after, pc), nullptr);
			ASSERT_TRUE(Reg::Store(cpu, id, after, pc));
			EXPECT_FALSE(Reg::Matches(cpu, id, before));
			ASSERT_TRUE(Reg::Matches(cpu, id, after));
			u128 read{};
			ASSERT_TRUE(Reg::Read(cpu, id, read));
			EXPECT_EQ(read.hi, to.hi);
			EXPECT_EQ(read.lo, to.lo);
			ASSERT_EQ(Reg::Validate(cpu, id, after, before, pc), nullptr);
			ASSERT_TRUE(Reg::Store(cpu, id, before, pc));
			EXPECT_TRUE(Reg::Matches(cpu, id, before));
		}
#if GTEST_HAS_DEATH_TEST
		// The runner registration and its storage settings are process-wide.
		static void OnRunner(void (*check)())
		{
			GTEST_FLAG_SET(death_test_style, "threadsafe");
			EXPECT_EXIT(
				{
					Cpu = &intCpu;
					PineDebug::Entry::ConfigureRunner(false);
					EmuConfig.HostFs = EmuConfig.DEV9.EthEnable = EmuConfig.DEV9.HddEnable = false;
					EmuConfig.AutosaveOnShutdown = false;
					EmuConfig.AutosaveIntervalMinutes = 0;
					for (auto& card : EmuConfig.Mcd)
						card.Enabled = false;
					PineDebug::AdoptPausedVM();
					check();
					const auto* result = ::testing::UnitTest::GetInstance()->current_test_info()->result();
					for (int i = 0; i < result->total_part_count(); ++i)
					{
						const auto& part = result->GetTestPartResult(i);
						if (part.failed())
							std::fprintf(stderr, "line %d %s\n", part.line_number(), part.message());
					}
					std::_Exit(::testing::Test::HasFailure() ? 1 : 0);
				},
				::testing::ExitedWithCode(0), "");
		}
#endif
	};

	TEST_F(PineRegisterTest, CatalogMatchesBothDebuggerViews)
	{
		for (const auto cpu : DEBUG_CPUS)
		{
			auto& debug = DebugInterface::get(cpu);
			for (int cat = 0; cat < debug.getRegisterCategoryCount(); ++cat)
			{
				const char* category = debug.getRegisterCategoryName(cat);
				const int count = debug.getRegisterCount(cat);
				for (int i = 0; i < count; ++i)
				{
					const auto id = Reg::Id(cpu, category, i);
					ASSERT_EQ(id, Key(cat, i));
					const auto info = Reg::Describe(cpu, *id);
					EXPECT_STREQ(info.name, debug.getRegisterName(cat, i));
					EXPECT_EQ(info.bits, cat == EECAT_GPR && i == 32 ? 32 : debug.getRegisterSize(cat));
				}
				EXPECT_FALSE(Reg::Id(cpu, category, count));
			}
		}
		EXPECT_FALSE(Reg::Id(iop, "FPR", 0));
		EXPECT_FALSE(Reg::Id(ee, "GPR", UINT32_MAX));
		EXPECT_FALSE(Reg::Id(ee, "gpr", 1));
		EXPECT_FALSE(Reg::Id(BREAKPOINT_IOP_AND_EE, "GPR", 1));
		EXPECT_EQ(Reg::Describe(ee, 0x10001).bits, 0u);
		EXPECT_EQ(Reg::Describe(iop, Key(EECAT_CP0, 0)).bits, 0u);
	}

	TEST_F(PineRegisterTest, HexRetainsLeadingZerosAndHighLanes)
	{
		const auto value = Wide(0x0011223344556677, 0x8899aabbccddeeff);
		EXPECT_EQ(Reg::Hex(value, 128), "00112233445566778899aabbccddeeff");
		EXPECT_EQ(Reg::Hex(value, 64), "8899aabbccddeeff");
		EXPECT_EQ(Reg::Hex(value, 32), "ccddeeff");
		EXPECT_TRUE(Reg::Hex(value, 129).empty());
	}

	TEST_F(PineRegisterTest, FullWidthGprsAndMultiplyResultsAreReversible)
	{
		const u128 initial = Wide(0x1122334455667788, 0x99aabbccddeeff00);
		const u128 top = Wide(0xfedcba9876543210, initial.lo);
		const u128 bottom = Wide(initial.hi, 0x8877665544332211);
		cpuRegs.GPR.n.a0.UQ = cpuRegs.HI.UQ = cpuRegs.LO.UQ = initial;
		psxRegs.GPR.n.a0 = psxRegs.GPR.n.hi = psxRegs.GPR.n.lo = 0xfedcba98;
		for (u32 id : {4u, 33u, 34u})
		{
			RoundTrip(ee, id, initial, top);
			RoundTrip(ee, id, initial, bottom);
			RoundTrip(iop, id, u128::From32(0xfedcba98), u128::From32(0x76543210));
		}
		EXPECT_FALSE(Reg::Matches(ee, 4, std::span(initial._u8, 8)));
		EXPECT_FALSE(Reg::Store(ee, 4, std::span(top._u8, 8)));
		EXPECT_FALSE(Reg::Store(iop, 4, std::span(top._u8, 16)));
		EXPECT_FALSE(Reg::Store(ee, 0x10004, std::span(top._u8, 16)));
		EXPECT_EQ(cpuRegs.GPR.n.a0.UQ.hi, initial.hi);
	}

	TEST_F(PineRegisterTest, PcRequiresDedicatedRedirectOutsideASlot)
	{
		const auto before = u128::From32(0x10000);
		const auto after = u128::From32(0x20000);
		cpuRegs.pc = psxRegs.pc = before._u32[0];
		for (const auto cpu : DEBUG_CPUS)
		{
			EXPECT_FALSE(Reg::Store(cpu, 32, std::span(after._u8, 4)));
			EXPECT_FALSE(Reg::Store(cpu, 1, std::span(after._u8, 4), true));
			RoundTrip(cpu, 32, before, after, true);
			const auto bad = u128::From32(0x12345);
			EXPECT_FALSE(Reg::Store(cpu, 32, std::span(bad._u8, 4), true));
		}
		cpuRegs.branch = 1;
		EXPECT_FALSE(Reg::Store(ee, 32, std::span(after._u8, 4), true));
		cpuRegs.branch = 0;
		cpuRegs.IsDelaySlot = 1;
		EXPECT_FALSE(Reg::Store(ee, 32, std::span(after._u8, 4), true));
		iopIsDelaySlot = true;
		EXPECT_FALSE(Reg::Store(iop, 32, std::span(after._u8, 4), true));
	}

	TEST_F(PineRegisterTest, FprWritesPreserveRawBitsInBothSlotFormats)
	{
		for (bool relocated : {false, true})
		{
			g_eeFprSlotsRelocated = relocated;
			fpuRegs.fpr[3].SetWord(0x80000001);
			const u64 raw = fpuRegs.fpr[3].UD;
			RoundTrip(ee, Key(EECAT_FPR, 3), u128::From32(0x80000001), u128::From32(0xffffffff));
			EXPECT_EQ(fpuRegs.fpr[3].UD, raw);
		}
	}

	TEST_F(PineRegisterTest, Fcr31OnlyChangesWritableFlags)
	{
		const u32 id = Key(EECAT_FCR, 31);
		fpuRegs.fprc[31] = 0x01000001;
		EXPECT_EQ(Reg::Describe(ee, id).mask.lo, 0x0083c078u);
		RoundTrip(ee, id, u128::From32(0x01000001), u128::From32(0x0183c079));
		const auto invalid = u128::From32(0x01000000);
		EXPECT_FALSE(Reg::Store(ee, id, std::span(invalid._u8, 4)));
		EXPECT_EQ(fpuRegs.fprc[31], 0x01000001u);
	}

	TEST_F(PineRegisterTest, VectorWordsAndAccumulatorRequireAnIdleUnit)
	{
		const auto before = Wide(0x7fc0000180000000, 0x123456789abcdef0);
		const auto after = Wide(before.hi, 0x12345678ffffffff);
		VU0.VF[31].UQ = VU0.ACC.UQ = before;
		const u32 vf = Key(EECAT_VU0F, 31);
		RoundTrip(ee, vf, before, after);
		RoundTrip(ee, Key(EECAT_VU0F, 32), before, after);
		VU0.VI[REG_VPU_STAT].UL = 1;
		EXPECT_FALSE(Reg::Store(ee, vf, after._u8));
		VU0.VI[REG_VPU_STAT].UL = 0;
		VU0.fmaccount = 1;
		EXPECT_FALSE(Reg::Store(ee, vf, after._u8));
		EXPECT_EQ(VU0.VF[31].UQ.lo, before.lo);
	}

	TEST_F(PineRegisterTest, VectorIntegerMaskRetainsUpperBitsAndHazards)
	{
		const u32 vi = Key(EECAT_VU0I, 7);
		const auto before = u128::From32(0x1234abcd);
		const auto after = u128::From32(0x12340123);
		VU0.VI[7].UL = before._u32[0];
		EXPECT_EQ(Reg::Describe(ee, vi).mask.lo, 0xffffu);
		RoundTrip(ee, vi, before, after);
		const auto invalid = u128::From32(0xffff0123);
		EXPECT_FALSE(Reg::Store(ee, vi, std::span(invalid._u8, 4)));
		VU0.VIBackupCycles = 1;
		EXPECT_FALSE(Reg::Store(ee, vi, std::span(after._u8, 4)));
		EXPECT_EQ(VU0.VI[7].UL, before._u32[0]);
	}

	TEST_F(PineRegisterTest, IdleImmediateAndRandomDataKeepTheirFormats)
	{
		const u32 immediate = Key(EECAT_VU0I, REG_I);
		const u32 random = Key(EECAT_VU0I, REG_R);
		VU0.VI[REG_I].UL = 0xabcdef01;
		VU0.VI[REG_R].UL = 0x3f800012;
		RoundTrip(ee, immediate, u128::From32(0xabcdef01), u128::From32(0x12345678));
		RoundTrip(ee, random, u128::From32(0x3f800012), u128::From32(0x3fffffff));
		const auto invalid = u128::From32(0x7fffffff);
		EXPECT_FALSE(Reg::Store(ee, random, std::span(invalid._u8, 4)));
		VU0.VI[REG_R].UL = 0;
		const auto uninitialized = u128::From32(1);
		EXPECT_FALSE(Reg::Store(ee, random, std::span(uninitialized._u8, 4)));
	}

	TEST_F(PineRegisterTest, LiveCpuAccessRequiresAPause)
	{
		const auto data = Wide(1, 2);
		cpuRegs.GPR.n.v1.UQ = data;
		VMManager::Internal::SetStateForTests(VMState::Running);
		u128 result{};
		EXPECT_FALSE(Reg::Read(ee, 3, result));
		EXPECT_FALSE(Reg::Matches(ee, 3, data._u8));
		EXPECT_FALSE(Reg::Store(ee, 3, result._u8));
		EXPECT_STREQ(Reg::Validate(ee, 3, data._u8, result._u8), "unsafe");
		EXPECT_EQ(cpuRegs.GPR.n.v1.UQ.lo, 2u);
		EXPECT_EQ(cpuRegs.GPR.n.v1.UQ.hi, 1u);
	}

	TEST_F(PineRegisterTest, ReservedAndSideEffectRegistersNeverWrite)
	{
		const auto data = Wide(1, 2);
		for (u32 id : {0u, Key(EECAT_CP0, 12), Key(EECAT_FCR, 0), Key(EECAT_FCR, 1),
			Key(EECAT_VU0I, 0), Key(EECAT_VU0F, 0), Key(EECAT_VU0I, REG_FBRST),
			Key(EECAT_VU0I, REG_CMSAR1), Key(EECAT_GSPRIV, 15)})
		{
			const auto info = Reg::Describe(ee, id);
			ASSERT_NE(info.reason, nullptr);
			EXPECT_FALSE(Reg::Store(ee, id, std::span(data._u8, info.bits / 8)));
		}
		EXPECT_FALSE(Reg::Store(iop, 0, std::span(data._u8, 4)));
		u128 value{};
		cpuRegs.CP0.n.Status.val = 0x81abcdef;
		ASSERT_TRUE(Reg::Read(ee, Key(EECAT_CP0, 12), value));
		EXPECT_EQ(value.lo, 0x81abcdefu);
		EXPECT_FALSE(Reg::Read(ee, Key(EECAT_GSPRIV, 15), value));
		EXPECT_FALSE(Reg::Read(iop, Key(EECAT_CP0, 12), value));
	}

#if GTEST_HAS_DEATH_TEST
	TEST_F(PineRegisterTest, PolicyExplainsControlEffectsAndNoncanonicalVectorWords)
	{
		OnRunner([] {
			const auto denied = [](u32 id, const char* reason) {
				const auto info = Reg::Policy(ee, id);
				SCOPED_TRACE(info.name);
				EXPECT_STREQ(info.reason, reason);
				EXPECT_EQ(info.mask.lo, 0u);
				const auto value = u128::From64(1);
				EXPECT_FALSE(Reg::Store(ee, id, std::span(value._u8, info.bits / 8)));
			};
			denied(Key(EECAT_CP0, 2), "tlb");
			denied(Key(EECAT_CP0, 9), "timer");
			denied(Key(EECAT_CP0, 12), "interrupt");
			denied(Key(EECAT_CP0, 25), "counter");
			denied(Key(EECAT_VU0I, REG_FBRST), "vectorReset");
			denied(Key(EECAT_VU0I, REG_CMSAR1), "vectorLaunch");
			denied(Key(EECAT_GSPRIV, 15), "interrupt");
			denied(Key(EECAT_GSPRIV, 17), "transfer");
			VU0.VI[REG_R].UL = 0;
			denied(Key(EECAT_VU0I, REG_R), "vectorState");
			VU0.VI[REG_R].UL = 0x3f800000;
			EXPECT_EQ(Reg::Policy(ee, Key(EECAT_VU0I, REG_R)).mask.lo, 0x7fffffu);
			VU0.pending_q = 1;
			denied(Key(EECAT_VU0I, REG_Q), "vectorBusy");
			denied(Key(EECAT_VU0F, 2), "vectorBusy");
		});
	}

	TEST_F(PineRegisterTest, OwnerRequiresIsolatedRunnerAndOwnedPauseInBothDirections)
	{
		OnRunner([] {
			const auto id = Key(EECAT_VU0I, REG_CMSAR0);
			VU0.VI[REG_CMSAR0].UL = 0;
			const auto old = u128::From32(0);
			const auto next = u128::From32(8);
			ASSERT_TRUE(Reg::Store(ee, id, std::span(next._u8, 4)));
			EmuConfig.HostFs = true;
			EXPECT_NE(Reg::Policy(ee, id).reason, nullptr);
			EXPECT_NE(Reg::Validate(ee, id, std::span(next._u8, 4), std::span(old._u8, 4)), nullptr);
			EXPECT_FALSE(Reg::Store(ee, id, std::span(old._u8, 4)));
			EmuConfig.HostFs = false;
			PineDebug::Reset();
			EXPECT_NE(Reg::Policy(ee, id).reason, nullptr);
			EXPECT_FALSE(Reg::Store(ee, id, std::span(old._u8, 4)));
			EXPECT_EQ(VU0.VI[REG_CMSAR0].UL, 8u);
			PineDebug::AdoptPausedVM();
			EXPECT_TRUE(Reg::Store(ee, id, std::span(old._u8, 4)));
		});
	}

	TEST_F(PineRegisterTest, ConfigOnlyChangesDualIssueAndResetsCompiledCharges)
	{
		OnRunner([] {
			const auto id = Key(EECAT_CP0, 16);
			cpuRegs.CP0.n.Config = 0x10440;
			const auto before = u128::From32(0x10440);
			const auto after = u128::From32(0x50440);
			ASSERT_EQ(Reg::Policy(ee, id).mask.lo, 0x40000u);
			RoundTrip(ee, id, before, after);
#ifdef ARCH_ARM64
			static u32 seen[2]{}, resets = 0;
			Cpu = &recCpu;
			recCpu.Reset = [] {
				if (resets < std::size(seen))
					seen[resets] = cpuRegs.CP0.n.Config;
				++resets;
			};
			RoundTrip(ee, id, before, after);
			EXPECT_EQ(resets, 2u);
			EXPECT_EQ(seen[0], 0x50440u);
			EXPECT_EQ(seen[1], 0x10440u);
			recCpu.Reset = nullptr;
			EXPECT_FALSE(Reg::Store(ee, id, std::span(after._u8, 4)));
			Cpu = &intCpu;
#endif
			const auto cache = u128::From32(0x440);
			EXPECT_FALSE(Reg::Store(ee, id, std::span(cache._u8, 4)));
			EXPECT_EQ(cpuRegs.CP0.n.Config, 0x10440u);
			cpuRegs.CP0.n.Config = 0;
			const auto malformed = u128::From32(0x40000);
			EXPECT_FALSE(Reg::Store(ee, id, std::span(malformed._u8, 4)));
			EXPECT_EQ(cpuRegs.CP0.n.Config, 0u);
		});
	}

	TEST_F(PineRegisterTest, ExceptionReturnRequiresBothWordsMappedAndAligned)
	{
		OnRunner([] {
			using namespace vtlb_private;
			eeMem = new EEVM_MemoryAllocMess;
			VTLBVirtual pages[2]{VTLBVirtual::fromPointer(reinterpret_cast<uptr>(eeMem->Main), 0), {}};
			vtlbdata.vmap = pages;
			const auto before = u128::From32(0x100);
			const auto after = u128::From32(0x200);
			const auto invalid = u128::From32(VTLB_PAGE_SIZE);
			const auto unaligned = u128::From32(0x201);
			for (const u32 index : {14u, 30u})
			{
				const auto id = Key(EECAT_CP0, index);
				cpuRegs.CP0.r[index] = 0x100;
				ASSERT_EQ(Reg::Policy(ee, id).mask.lo, 0xfffffffcu);
				RoundTrip(ee, id, before, after);
				EXPECT_FALSE(Reg::Store(ee, id, std::span(invalid._u8, 4)));
				EXPECT_FALSE(Reg::Store(ee, id, std::span(unaligned._u8, 4)));
				cpuRegs.IsDelaySlot = 1;
				EXPECT_FALSE(Reg::Store(ee, id, std::span(after._u8, 4)));
				cpuRegs.IsDelaySlot = 0;
				cpuRegs.CP0.r[index] = VTLB_PAGE_SIZE;
				EXPECT_FALSE(Reg::Store(ee, id, std::span(after._u8, 4)));
				EXPECT_EQ(cpuRegs.CP0.r[index], VTLB_PAGE_SIZE);
			}
		});
	}

	TEST_F(PineRegisterTest, IdleVectorFlagsStayCoherentAcrossEditsAndUndo)
	{
		OnRunner([] {
			const auto status = Key(EECAT_VU0I, REG_STATUS_FLAG);
			const auto clip = Key(EECAT_VU0I, REG_CLIP_FLAG);
			const auto initial = u128::From32(1);
			const auto sticky = u128::From32(0xfc1);
			const auto flags = u128::From32(0xabcdef);
			VU0.statusflag = VU0.VI[REG_STATUS_FLAG].UL = 1;
			VU0.clipflag = VU0.VI[REG_CLIP_FLAG].UL = 1;
			for (auto& lane : VU0.micro_statusflags)
				lane = 0x800;
			for (auto& lane : VU0.micro_clipflags)
				lane = 1;
			ASSERT_EQ(Reg::Policy(ee, status).mask.lo, 0xfc0u);
			ASSERT_EQ(Reg::Policy(ee, clip).mask.lo, 0xffffffu);
			ASSERT_TRUE(Reg::Store(ee, status, std::span(sticky._u8, 4)));
			ASSERT_TRUE(Reg::Store(ee, clip, std::span(flags._u8, 4)));
			EXPECT_EQ(VU0.statusflag, 0xfc1u);
			EXPECT_EQ(VU0.clipflag, 0xabcdefu);
			for (auto lane : VU0.micro_statusflags)
				EXPECT_EQ(lane, 0x3c00818u);
			for (auto lane : VU0.micro_clipflags)
				EXPECT_EQ(lane, 0xabcdefu);
			cpuRegs.code = (2u << 16) | (REG_CLIP_FLAG << 11);
			CFC2();
			EXPECT_EQ(cpuRegs.GPR.r[2].UL[0], 0xabcdefu);
			ASSERT_TRUE(Reg::Store(ee, status, std::span(initial._u8, 4)));
			ASSERT_TRUE(Reg::Store(ee, clip, std::span(initial._u8, 4)));
			EXPECT_EQ(VU0.statusflag, 1u);
			EXPECT_EQ(VU0.clipflag, 1u);
			for (auto lane : VU0.micro_statusflags)
				EXPECT_EQ(lane, 0x800u);
			for (auto lane : VU0.micro_clipflags)
				EXPECT_EQ(lane, 1u);
			const auto current = u128::From32(2);
			EXPECT_FALSE(Reg::Store(ee, status, std::span(current._u8, 4)));
			VU0.micro_statusflags[3] = 0;
			VU0.clipflag = 2;
			EXPECT_FALSE(Reg::Store(ee, status, std::span(sticky._u8, 4)));
			EXPECT_FALSE(Reg::Store(ee, clip, std::span(flags._u8, 4)));
		});
	}

	TEST_F(PineRegisterTest, VectorDivisionAndStartAddressNeverRacePendingWork)
	{
		OnRunner([] {
			const auto q = Key(EECAT_VU0I, REG_Q);
			const auto start = Key(EECAT_VU0I, REG_CMSAR0);
			const auto value = u128::From32(0x3f800000);
			VU0.q.UL = VU0.VI[REG_Q].UL = 0;
			VU0.VI[REG_CMSAR0].UL = 1;
			ASSERT_EQ(Reg::Policy(ee, q).mask.lo, UINT32_MAX);
			ASSERT_EQ(Reg::Policy(ee, start).mask.lo, 0xffffu);
			RoundTrip(ee, start, u128::From32(1), u128::From32(0x1234));
			ASSERT_TRUE(Reg::Store(ee, q, std::span(value._u8, 4)));
			EXPECT_EQ(VU0.q.UL, 0x3f800000u);
			const auto zero = u128::From32(0);
			ASSERT_TRUE(Reg::Store(ee, q, std::span(zero._u8, 4)));
			EXPECT_EQ(VU0.q.UL, 0u);
			VU0.fdiv.enable = 1;
			EXPECT_FALSE(Reg::Store(ee, q, std::span(value._u8, 4)));
			VU0.fdiv.enable = 0;
			VU0.takedelaybranch = true;
			EXPECT_FALSE(Reg::Store(ee, start, std::span(zero._u8, 4)));
			VU0.takedelaybranch = false;
			VU0.q.UL = 2;
			EXPECT_FALSE(Reg::Store(ee, q, std::span(value._u8, 4)));
			EXPECT_EQ(VU0.VI[REG_Q].UL, 0u);
			EXPECT_EQ(VU0.q.UL, 2u);
			EXPECT_EQ(VU0.VI[REG_VPU_STAT].UL, 0u);
		});
	}

	TEST_F(PineRegisterTest, BackgroundColorPreservesOtherGraphicsState)
	{
		OnRunner([] {
			const auto id = Key(EECAT_GSPRIV, 14);
			const auto old = u128::From64(0xabcdef9876112233);
			const auto next = u128::From64(0xabcdef9876445566);
			gsWrite64_page_00(GS_BGCOLOR, old.lo);
			std::array<u8, Ps2MemSize::GSregs> saved;
			std::memcpy(saved.data(), PS2MEM_GS, saved.size());
			ASSERT_EQ(Reg::Policy(ee, id).mask.lo, 0xffffffu);
			ASSERT_TRUE(Reg::Store(ee, id, std::span(next._u8, 8)));
			EXPECT_EQ(PineGS::Capture().values[14].lo, next.lo);
			std::memcpy(saved.data() + 0xe0, next._u8, 8);
			EXPECT_EQ(std::memcmp(saved.data(), PS2MEM_GS, saved.size()), 0);
			const auto invalid = u128::From64(0x446677);
			EXPECT_FALSE(Reg::Store(ee, id, std::span(invalid._u8, 8)));
			ASSERT_TRUE(Reg::Store(ee, id, std::span(old._u8, 8)));
			std::memcpy(saved.data() + 0xe0, old._u8, 8);
			for (u32 i = 0; i < 19; ++i)
				if (i != 14)
					EXPECT_FALSE(Reg::Store(ee, Key(EECAT_GSPRIV, i), std::span(next._u8, 8)));
			EXPECT_EQ(std::memcmp(saved.data(), PS2MEM_GS, saved.size()), 0);
		});
	}
#endif
}
