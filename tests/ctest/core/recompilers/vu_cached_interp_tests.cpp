// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// The VUs' cached interpreter against the uncached one: a program must end in the same state in both, whole or in slices.

#include "harness/RecompilerTestEnvironment.h"
#include "harness/VuEncode.h"
#include "harness/VuInterpTestHarness.h"
#include "harness/VuSnapshot.h"

#include "Config.h"
#include "Gif_Unit.h"
#include "VU.h"
#include "VUmicro.h"
#include "VuCachedInterp.h"
#include "vu_packed_add_programs.h"

#include "common/ScopedGuard.h"

#include <array>
#include <cstring>
#include <functional>
#include <gtest/gtest.h>
#include <random>
#include <vector>

namespace recompiler_tests
{
namespace
{
using namespace vu;

constexpr u32 kNopL = VIADD_L(vi::vi0, vi::vi0, vi::vi0);
constexpr u32 kIBit = 0x80000000u;

// Sets Fast VU1 Math for the scope. The test may change it again.
struct ScopedVu1FastMath
{
	explicit ScopedVu1FastMath(bool on) { EmuConfig.Speedhacks.vu1FastMath = on; }
	~ScopedVu1FastMath() { EmuConfig.Speedhacks.vu1FastMath = saved; }
	const bool saved = EmuConfig.Speedhacks.vu1FastMath;
};

BaseVUmicroCPU& GetInterp(int vuIdx)
{
	return vuIdx == 0 ? static_cast<BaseVUmicroCPU&>(CpuIntVU0)
	                  : static_cast<BaseVUmicroCPU&>(CpuIntVU1);
}

u32 ProgSize(int vuIdx) { return vuIdx == 0 ? VU0_PROGSIZE : VU1_PROGSIZE; }
u32 MemSize(int vuIdx) { return vuIdx == 0 ? VU0_MEMSIZE : VU1_MEMSIZE; }
u32 RunBit(int vuIdx) { return vuIdx == 0 ? 0x1u : 0x100u; }

void ResetVuFresh(int vuIdx)
{
	VuSnapshot::ZeroGlobals(vuIdx);
	std::memset(vuRegs[vuIdx].Mem, 0, MemSize(vuIdx));
	vuRegs[vuIdx].q.F = 1.0f;
	vuRegs[vuIdx].VI[REG_Q].F = 1.0f;
	vuRegs[vuIdx].p.F = 0.0f;
	vuRegs[vuIdx].VI[REG_P].F = 0.0f;
	vuRegs[vuIdx].VI[REG_TPC].UL = 0;
	vuRegs[vuIdx].start_pc = 0;

	constexpr u32 kXgkickInFlight = 1u << 12;
	vuRegs[0].VI[REG_VPU_STAT].UL =
		(vuRegs[0].VI[REG_VPU_STAT].UL & ~(0xFFFu | kXgkickInFlight)) | RunBit(vuIdx);
	vuRegs[vuIdx].VI[REG_VPU_STAT].UL = vuRegs[0].VI[REG_VPU_STAT].UL;
}

void UploadProgram(int vuIdx, u32 basePc, const std::vector<VuOp>& ops, bool zeroAll = true)
{
	u8* micro = vuRegs[vuIdx].Micro;
	if (zeroAll)
		std::memset(micro, 0, ProgSize(vuIdx));
	const u32 mask = ProgSize(vuIdx) - 1u;
	for (size_t i = 0; i < ops.size(); ++i)
	{
		const u32 off = (basePc + static_cast<u32>(i * 8u)) & mask;
		std::memcpy(micro + off + 0, &ops[i].lower, 4);
		std::memcpy(micro + off + 4, &ops[i].upper, 4);
	}
}

void WriteQuad(int vuIdx, u32 qwordIdx, float x, float y, float z, float w)
{
	const float q[4] = {x, y, z, w};
	std::memcpy(vuRegs[vuIdx].Mem + qwordIdx * 16u, q, sizeof(q));
}

void WriteQuadU32(int vuIdx, u32 qwordIdx, u32 x, u32 y, u32 z, u32 w)
{
	const u32 q[4] = {x, y, z, w};
	std::memcpy(vuRegs[vuIdx].Mem + qwordIdx * 16u, q, sizeof(q));
}

struct EndState
{
	VURegs regs;
	std::vector<u8> mem;
	std::vector<u8> path1;
	u32 vpuStat = 0;
};

EndState CaptureState(int vuIdx)
{
	return {vuRegs[vuIdx], std::vector<u8>(vuRegs[vuIdx].Mem, vuRegs[vuIdx].Mem + MemSize(vuIdx)), {},
		vuRegs[0].VI[REG_VPU_STAT].UL};
}

struct RunOptions
{
	bool cached = true;
	bool flagHack = false; // only the cached interpreter has it
	u32 slice = 20000;     // cycles for each Execute()
	u32 maxSlices = 1;
};

EndState RunProgram(int vuIdx, const std::vector<VuOp>& prog, const std::function<void()>& seedFn, const RunOptions& options)
{
	const ScopedCachedEnable mode(options.cached);
	const bool savedEnableVu1 = EmuConfig.Cpu.Recompiler.EnableVU1;
	const bool savedFlagHack = EmuConfig.Speedhacks.vuFlagHack;
	EmuConfig.Cpu.Recompiler.EnableVU1 = false;
	EmuConfig.Speedhacks.vuFlagHack = options.flagHack;

	std::vector<u8> path1Sink;
	gif_test_hooks::g_path1_sink = &path1Sink;

	ResetVuFresh(vuIdx);
	UploadProgram(vuIdx, 0, prog);
	GetInterp(vuIdx).Reset();
	GetInterp(vuIdx).SetStartPC(0);
	if (seedFn)
		seedFn();
	for (u32 n = 0; n < options.maxSlices && (VU0.VI[REG_VPU_STAT].UL & RunBit(vuIdx)); ++n)
		GetInterp(vuIdx).Execute(options.slice);

	EndState end = CaptureState(vuIdx);
	end.path1 = std::move(path1Sink);

	gif_test_hooks::g_path1_sink = nullptr;
	EmuConfig.Speedhacks.vuFlagHack = savedFlagHack;
	EmuConfig.Cpu.Recompiler.EnableVU1 = savedEnableVu1;
	return end;
}

void ExpectSameState(int vuIdx, const EndState& got, const EndState& want)
{
	EXPECT_EQ(got.regs.cycle, want.regs.cycle) << "cycle";
	EXPECT_EQ(got.vpuStat & RunBit(vuIdx), want.vpuStat & RunBit(vuIdx)) << "running bit";
	for (int r = 0; r < 32; ++r)
	{
		for (int l = 0; l < 4; ++l)
			EXPECT_EQ(got.regs.VF[r].UL[l], want.regs.VF[r].UL[l]) << "VF[" << r << "].lane" << l;
	}
	for (int l = 0; l < 4; ++l)
		EXPECT_EQ(got.regs.ACC.UL[l], want.regs.ACC.UL[l]) << "ACC.lane" << l;

	for (int r = 0; r < 16; ++r)
		EXPECT_EQ(got.regs.VI[r].US[0], want.regs.VI[r].US[0]) << "VI[" << r << "]";

	EXPECT_EQ(got.regs.VI[REG_STATUS_FLAG].UL, want.regs.VI[REG_STATUS_FLAG].UL) << "STATUS";
	EXPECT_EQ(got.regs.VI[REG_MAC_FLAG].UL, want.regs.VI[REG_MAC_FLAG].UL) << "MAC";
	EXPECT_EQ(got.regs.VI[REG_CLIP_FLAG].UL, want.regs.VI[REG_CLIP_FLAG].UL) << "CLIP";
	EXPECT_EQ(got.regs.clipflag, want.regs.clipflag) << "clipflag";
	EXPECT_EQ(got.regs.VI[REG_Q].UL, want.regs.VI[REG_Q].UL) << "Q";
	if (vuIdx == 1)
		EXPECT_EQ(got.regs.VI[REG_P].UL, want.regs.VI[REG_P].UL) << "P";
	EXPECT_EQ(got.regs.VI[REG_I].UL, want.regs.VI[REG_I].UL) << "I";
	EXPECT_EQ(got.regs.VI[REG_R].UL, want.regs.VI[REG_R].UL) << "R";
	EXPECT_EQ(got.regs.VI[REG_TPC].UL, want.regs.VI[REG_TPC].UL) << "TPC";
	EXPECT_EQ(got.mem, want.mem) << "VU data memory";
	EXPECT_EQ(got.path1, want.path1) << "XGKICK packet on path 1";
}

// Runs prog in both interpreters, and with a slice also on the tape in slices of that many cycles.
void CompareWithUncached(int vuIdx, const char* label, const std::vector<VuOp>& prog, const std::function<void()>& seedFn,
	u32 slice = 0)
{
	SCOPED_TRACE(::testing::Message() << label << " on VU" << vuIdx);
	const EndState want = RunProgram(vuIdx, prog, seedFn, {.cached = false});
	ExpectSameState(vuIdx, RunProgram(vuIdx, prog, seedFn, {}), want);
	if (slice != 0)
	{
		SCOPED_TRACE(::testing::Message() << "in slices of " << slice);
		ExpectSameState(vuIdx, RunProgram(vuIdx, prog, seedFn, {.slice = slice, .maxSlices = 2000}), want);
	}
}

// Runs `op` as many times as `trips` says, then stores vf5 and ends.
std::vector<VuOp> LoopProgram(s32 trips, u32 op = VADD_U(mask::xyzw, vf::vf5, vf::vf5, vf::vf2))
{
	return {
		{VIADDIU_L(vi::vi1, vi::vi0, trips), VNOP_U()},
		{kNopL, VNOP_U()},
		{kNopL, VNOP_U()},
		{VIADDI_L(vi::vi1, vi::vi1, -1), op},
		{kNopL, VNOP_U()},
		{VIBNE_L(vi::vi1, vi::vi0, -3), VNOP_U()},
		{kNopL, VNOP_U()},
		{VSQ_L(mask::xyzw, vf::vf5, vi::vi0, 0), VNOP_U()},
		EBitNopPair(),
		NopPair(),
	};
}

void SeedLoop()
{
	ResetVuFresh(1);
	VU1.VF[2].f = {1.5f, -2.0f, 0.25f, 4.0f};
	VU1.VF[3].f = {2.0f, 0.5f, 2.0f, 1.0f};
	VU1.VF[5].f = {1.0f, 1.0f, 1.0f, 1.0f};
}

// The VIF and MTVU upload paths clear before they copy the new words in.
void ClearThenUpload(const std::vector<VuOp>& prog)
{
	CpuIntVU1.Clear(0, static_cast<u32>(prog.size() * 8u));
	UploadProgram(1, 0, prog, false);
}

void SeedPackedVu1()
{
	ResetVuFresh(1);
	for (u32 l = 0; l < 4; l++)
	{
		VU1.VF[31].UL[l] = packed::kBias;
		VU1.VF[6].UL[l] = packed::kColour[l];
	}
}

using Pick = std::function<u32(u32)>; // a random number below its argument

u32 RandomMask(const Pick& pick)
{
	const u32 m = 1u + pick(15);
	return (m & 1u ? mask::x : 0u) | (m & 2u ? mask::y : 0u) | (m & 4u ? mask::z : 0u) | (m & 8u ? mask::w : 0u);
}

struct Program
{
	const char* name;
	std::vector<VuOp> ops;
	std::function<void(int vuIdx)> seed;
};

// Branches, register hazards and flags that the tape has to work out ahead.
std::vector<Program> HazardPrograms()
{
	return {
		{"branch in the delay slot of a branch",
			{
				{VIADDIU_L(vi::vi1, vi::vi0, 1), VNOP_U()},
				{VIADDIU_L(vi::vi2, vi::vi0, 2), VNOP_U()},
				{VIBNE_L(vi::vi1, vi::vi2, 2), VNOP_U()},      // 0x10: taken, to 0x28
				{VB_L(3), VNOP_U()},                           // 0x18: to 0x38
				{VIADDIU_L(vi::vi5, vi::vi0, 0x11), VNOP_U()}, // 0x20: skipped
				{VIADDIU_L(vi::vi6, vi::vi0, 0x22), VNOP_U()}, // 0x28: the delay slot of the second branch
				{VIADDIU_L(vi::vi7, vi::vi0, 0x33), VNOP_U()}, // 0x30: skipped
				{VIADDIU_L(vi::vi8, vi::vi0, 0x44), VNOP_U()}, // 0x38
				EBitNopPair(),
				NopPair(),
			},
			nullptr},
		{"VF hazards in a pair",
			{
				// The lower op reads what the upper one writes, and gets the old value.
				{VMOVE_L(mask::xyzw, vf::vf4, vf::vf3), VADD_U(mask::xyzw, vf::vf3, vf::vf1, vf::vf2)},
				// Each op reads what the other one writes.
				{VMOVE_L(mask::xyzw, vf::vf6, vf::vf5), VADD_U(mask::xyzw, vf::vf5, vf::vf6, vf::vf1)},
				// Both write vf7, and the upper op wins.
				{VLQ_L(mask::xyzw, vf::vf7, vi::vi0, 0), VMUL_U(mask::xyzw, vf::vf7, vf::vf1, vf::vf2)},
				// The store gets the old vf8.
				{VSQ_L(mask::xyzw, vf::vf8, vi::vi0, 1), VSUB_U(mask::xyzw, vf::vf8, vf::vf2, vf::vf1)},
				EBitNopPair(),
				NopPair(),
			},
			[](int vuIdx) {
				WriteQuad(vuIdx, 0, 99.0f, 88.0f, 77.0f, 66.0f);
				vuRegs[vuIdx].VF[1].f = {1.5f, -2.5f, 3.0f, 0.5f};
				vuRegs[vuIdx].VF[2].f = {4.0f, 1.0f, -2.0f, 8.0f};
				vuRegs[vuIdx].VF[3].f = {10.0f, 20.0f, 30.0f, 40.0f};
				vuRegs[vuIdx].VF[5].f = {5.0f, 6.0f, 7.0f, 8.0f};
				vuRegs[vuIdx].VF[6].f = {-1.0f, -2.0f, -3.0f, -4.0f};
				vuRegs[vuIdx].VF[8].f = {11.0f, 22.0f, 33.0f, 44.0f};
			}},
		{"branch right after a VI write",
			{
				{VIADDIU_L(vi::vi1, vi::vi0, 3), VNOP_U()},
				{kNopL, VNOP_U()},
				{kNopL, VNOP_U()},
				// The IBNE sees vi1 as it was before the IADDI.
				{VIADDI_L(vi::vi1, vi::vi1, -1), VADD_U(mask::xyzw, vf::vf5, vf::vf5, vf::vf1)},
				{VIBNE_L(vi::vi1, vi::vi0, -2), VNOP_U()},
				{VIADDIU_L(vi::vi2, vi::vi2, 1), VNOP_U()},
				EBitNopPair(),
				NopPair(),
			},
			[](int vuIdx) { vuRegs[vuIdx].VF[1].f = {1.0f, 2.0f, 3.0f, 4.0f}; }},
		{"divides and their flags",
			{
				{VDIV_L(vf::vf1, 0, vf::vf2, 0), VNOP_U()},
				{VWAITQ_L(), VNOP_U()},
				{kNopL, VADDq_U(mask::xyzw, vf::vf4, vf::vf1)},
				// A division by zero sets D and its sticky bit.
				{VDIV_L(vf::vf1, 0, vf::vf3, 0), VNOP_U()},
				{VWAITQ_L(), VNOP_U()},
				{VFSAND_L(vi::vi4, 0xFFF), VADD_U(mask::xyzw, vf::vf5, vf::vf1, vf::vf2)},
				// The root of a negative number sets I and its sticky bit.
				{VSQRT_L(vf::vf2, 1), VNOP_U()},
				{VWAITQ_L(), VNOP_U()},
				{VFSAND_L(vi::vi5, 0xFFF), VNOP_U()},
				// Clears D and I but not the sticky bits. The program ends before the result is there.
				{VRSQRT_L(vf::vf1, 0, vf::vf2, 0), VNOP_U()},
				EBitNopPair(),
				NopPair(),
			},
			[](int vuIdx) {
				vuRegs[vuIdx].VF[1].f = {6.0f, -3.0f, 2.0f, 1.0f};
				vuRegs[vuIdx].VF[2].f = {4.0f, -9.0f, 1.0f, 2.0f};
			}},
		{"CLIP, MAC and STATUS readers",
			{
				{VFSSET_L(0), VCLIP_U(vf::vf1, vf::vf2)},
				{kNopL, VOPMULA_U(mask::xyz, vf::vf1, vf::vf2)},
				{kNopL, VOPMSUB_U(mask::xyz, vf::vf3, vf::vf2, vf::vf1)},
				{kNopL, VABS_U(mask::xyzw, vf::vf4, vf::vf1)},
				{VFCGET_L(vi::vi1), VFTOI4_U(mask::xyzw, vf::vf5, vf::vf3)},
				{VFMOR_L(vi::vi2, vi::vi0), VITOF4_U(mask::xyzw, vf::vf6, vf::vf5)},
				{VFSAND_L(vi::vi3, 0xFFF), VMAX_U(mask::xyzw, vf::vf7, vf::vf1, vf::vf2)},
				{VMR32_L(mask::xyzw, vf::vf8, vf::vf7), VMINI_U(mask::xyzw, vf::vf9, vf::vf1, vf::vf2)},
				EBitNopPair(),
				NopPair(),
			},
			[](int vuIdx) {
				vuRegs[vuIdx].VF[1].f = {-5.25f, 3.5f, -1.75f, 2.0f};
				vuRegs[vuIdx].VF[2].f = {2.0f, -4.0f, 6.0f, 3.0f};
			}},
	};
}

} // namespace

TEST(VuCachedInterp, NewCodeOverTheSameAddressesRuns)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	ScopedCachedEnable mode(true);

	const std::vector<VuOp> progA = LoopProgram(8);
	const std::vector<VuOp> progB = LoopProgram(8, VMUL_U(mask::xyzw, vf::vf5, vf::vf5, vf::vf3));

	CpuIntVU1.Reset();
	VuCachedInterp::ResetStats(1);

	UploadProgram(1, 0, progA);
	SeedLoop();
	CpuIntVU1.Execute(4096);
	EXPECT_FLOAT_EQ(VU1.VF[5].f.x, 1.0f + 8.0f * 1.5f);
	EXPECT_FLOAT_EQ(VU1.VF[5].f.y, 1.0f + 8.0f * -2.0f);

	const auto statsAfterA1 = VuCachedInterp::GetStats(1);
	EXPECT_GT(statsAfterA1.blockCompiles, 0u) << "the loop must run on the tape";
	EXPECT_GT(statsAfterA1.cacheHits, 0u) << "later laps must find their blocks";

	SeedLoop();
	CpuIntVU1.Execute(4096);
	const auto statsAfterA2 = VuCachedInterp::GetStats(1);
	EXPECT_EQ(statsAfterA2.blockCompiles, statsAfterA1.blockCompiles)
		<< "nothing changed, so nothing may be built again";
	EXPECT_GT(statsAfterA2.cacheHits, statsAfterA1.cacheHits);

	UploadProgram(1, 0, progB, false);
	CpuIntVU1.Clear(0, static_cast<u32>(progB.size() * 8u));
	const auto statsAfterClear = VuCachedInterp::GetStats(1);
	EXPECT_GT(statsAfterClear.invalidations, 0u);

	SeedLoop();
	CpuIntVU1.Execute(4096);
	EXPECT_FLOAT_EQ(VU1.VF[5].f.x, 256.0f);
	EXPECT_FLOAT_EQ(VU1.VF[5].f.y, 1.0f / 256.0f);
	EXPECT_FLOAT_EQ(VU1.VF[5].f.z, 256.0f);
	EXPECT_FLOAT_EQ(VU1.VF[5].f.w, 1.0f);

	const auto statsAfterB1 = VuCachedInterp::GetStats(1);
	EXPECT_GT(statsAfterB1.blockCompiles, statsAfterA2.blockCompiles);
	EXPECT_GT(statsAfterB1.cacheHits, statsAfterA2.cacheHits);
}

TEST(VuCachedInterp, AProgramThatDiffersInOneWordIsBuiltAgain)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	ScopedCachedEnable mode(true);

	CpuIntVU1.Reset();
	VuCachedInterp::ResetStats(1);

	UploadProgram(1, 0, LoopProgram(8));
	SeedLoop();
	CpuIntVU1.Execute(4096);
	EXPECT_FLOAT_EQ(VU1.VF[5].f.x, 1.0f + 8.0f * 1.5f);

	// Only the word with the number of trips changes.
	for (s32 trips : {5, 8, 5})
	{
		SCOPED_TRACE(trips);
		ClearThenUpload(LoopProgram(trips));
		SeedLoop();
		CpuIntVU1.Execute(4096);
		EXPECT_FLOAT_EQ(VU1.VF[5].f.x, 1.0f + static_cast<float>(trips) * 1.5f);
		EXPECT_FLOAT_EQ(VU1.VF[5].f.w, 1.0f + static_cast<float>(trips) * 4.0f);
		std::array<float, 4> stored;
		std::memcpy(stored.data(), VU1.Mem, sizeof(stored));
		EXPECT_FLOAT_EQ(stored[0], 1.0f + static_cast<float>(trips) * 1.5f);
	}
}

TEST(VuCachedInterp, EfuResultsReachP)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	const std::vector<VuOp> prog = {
		{VESADD_L(vf::vf1), VNOP_U()},
		{VWAITP_L(), VNOP_U()},
		{VMFP_L(mask::xyzw, vf::vf4), VNOP_U()},
		{VELENG_L(vf::vf1), VNOP_U()},
		{VWAITP_L(), VNOP_U()},
		{VMFP_L(mask::x, vf::vf5), VNOP_U()},
		{VERSQRT_L(vf::vf2, 0), VNOP_U()},
		{VWAITP_L(), VNOP_U()},
		{VMFP_L(mask::y, vf::vf5), VNOP_U()},
		// The program ends before the ESIN is done.
		{VESIN_L(vf::vf2, 1), VNOP_U()},
		EBitNopPair(),
		NopPair(),
	};
	CompareWithUncached(1, "EFU ops", prog, []() {
		VU1.VF[1].f = {3.0f, 4.0f, 0.0f, 1.0f};
		VU1.VF[2].f = {9.0f, 0.5f, 1.0f, 2.0f};
	});
}

namespace
{
struct SliceSnap
{
	VURegs r;
	std::vector<u8> mem;
};

SliceSnap TakeSliceSnap()
{
	VuCachedInterp::SettleVu0();
	return {VU0, std::vector<u8>(VU0.Mem, VU0.Mem + VU0_MEMSIZE)};
}

// Runs prog on VU0 in slices of `slice` cycles until the E-bit, and returns the state after each slice.
std::vector<SliceSnap> RunVu0Slices(const std::vector<VuOp>& prog, const std::function<void(int)>& seed, u32 slice,
	bool cached)
{
	ScopedCachedEnable mode(cached);
	ResetVuFresh(0);
	UploadProgram(0, 0, prog);
	CpuIntVU0.Reset();
	CpuIntVU0.SetStartPC(0);
	if (seed)
		seed(0);
	std::vector<SliceSnap> snaps;
	for (int n = 0; n < 400 && (VU0.VI[REG_VPU_STAT].UL & 0x1u); ++n)
	{
		CpuIntVU0.Execute(slice);
		snaps.push_back(TakeSliceSnap());
	}
	return snaps;
}

void ExpectSlicesEqual(const std::vector<SliceSnap>& got, const std::vector<SliceSnap>& want)
{
	ASSERT_EQ(got.size(), want.size()) << "slice count";
	for (size_t n = 0; n < got.size(); ++n)
	{
		const VURegs& g = got[n].r;
		const VURegs& w = want[n].r;
		SCOPED_TRACE(::testing::Message() << "after slice " << n);
#define SLICE_EQ(field) EXPECT_EQ(g.field, w.field) << #field
		for (int r = 0; r < 32; ++r)
		{
			for (int c = 0; c < 4; ++c)
				SLICE_EQ(VF[r].UL[c]) << " r=" << r << " c=" << c;
			SLICE_EQ(VI[r].UL) << " r=" << r;
		}
		for (int c = 0; c < 4; ++c)
		{
			SLICE_EQ(ACC.UL[c]);
			SLICE_EQ(micro_macflags[c]);
			SLICE_EQ(micro_clipflags[c]);
			SLICE_EQ(micro_statusflags[c]);
		}
		// A branch reads the backup only while VIBackupCycles is above VI_BACKUP_BRANCH, so the rest may differ.
		EXPECT_EQ(g.VIBackupCycles > 2, w.VIBackupCycles > 2) << "VIBackupCycles above VI_BACKUP_BRANCH";
		if (w.VIBackupCycles > 2)
		{
			SLICE_EQ(VIBackupCycles);
			SLICE_EQ(VIOldValue);
			SLICE_EQ(VIRegNumber);
		}
		SLICE_EQ(q.UL);
		SLICE_EQ(p.UL);
		SLICE_EQ(cycle);
		SLICE_EQ(flags);
		SLICE_EQ(start_pc);
		SLICE_EQ(branch);
		if (w.branch != 0)
			SLICE_EQ(branchpc);
		SLICE_EQ(takedelaybranch);
		if (w.takedelaybranch)
			SLICE_EQ(delaybranchpc);
		SLICE_EQ(ebit);
		SLICE_EQ(pending_q);
		SLICE_EQ(pending_p);
		SLICE_EQ(macflag);
		SLICE_EQ(statusflag);
		SLICE_EQ(clipflag);
		SLICE_EQ(nextBlockCycles);
		SLICE_EQ(fmaccount);
		SLICE_EQ(fdiv.enable);
		if (w.fdiv.enable)
		{
			SLICE_EQ(fdiv.reg.UL);
			SLICE_EQ(fdiv.statusflag);
			EXPECT_EQ(g.fdiv.sCycle + g.fdiv.Cycle, w.fdiv.sCycle + w.fdiv.Cycle) << "fdiv end";
		}
		SLICE_EQ(efu.enable);
		if (w.efu.enable)
		{
			SLICE_EQ(efu.reg.UL);
			EXPECT_EQ(g.efu.sCycle + g.efu.Cycle, w.efu.sCycle + w.efu.Cycle) << "efu end";
		}
		SLICE_EQ(ialucount);
		// The rings may start at different slots, so the slots in use are compared in order from each read position.
		// Every reader of a slot uses its end cycle.
		for (u32 i = 0; i < w.fmaccount && i < 4; ++i)
		{
			const fmacPipe& gp = g.fmac[(g.fmacreadpos + i) & 3u];
			const fmacPipe& wp = w.fmac[(w.fmacreadpos + i) & 3u];
			SCOPED_TRACE(::testing::Message() << "fmac slot " << i);
			EXPECT_EQ(gp.regupper, wp.regupper);
			EXPECT_EQ(gp.reglower, wp.reglower);
			EXPECT_EQ(gp.flagreg, wp.flagreg);
			// Without a VF to write, the lanes are never set and never read.
			if (wp.regupper)
				EXPECT_EQ(gp.xyzwupper, wp.xyzwupper);
			if (wp.reglower)
				EXPECT_EQ(gp.xyzwlower, wp.xyzwlower);
			EXPECT_EQ(gp.sCycle + gp.Cycle, wp.sCycle + wp.Cycle);
			EXPECT_EQ(gp.macflag, wp.macflag);
			EXPECT_EQ(gp.statusflag, wp.statusflag);
			EXPECT_EQ(gp.clipflag, wp.clipflag);
		}
		for (u32 i = 0; i < w.ialucount && i < 4; ++i)
		{
			const ialuPipe& gp = g.ialu[(g.ialureadpos + i) & 3u];
			const ialuPipe& wp = w.ialu[(w.ialureadpos + i) & 3u];
			SCOPED_TRACE(::testing::Message() << "ialu slot " << i);
			EXPECT_EQ(gp.reg, wp.reg);
			EXPECT_EQ(gp.sCycle + gp.Cycle, wp.sCycle + wp.Cycle);
		}
#undef SLICE_EQ
		EXPECT_EQ(got[n].mem, want[n].mem) << "VU0 data memory";
		if (::testing::Test::HasFailure())
			return;
	}
}
} // namespace

// VU0 may step a few pairs and then go back to the tape in the same slice.
TEST(VuCachedInterp, Vu0MatchesAfterEverySlice)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	std::vector<Program> programs = HazardPrograms();
	programs.insert(programs.end(), {
		{"vi1 written before and after vi2",
			{
				{VIADDIU_L(vi::vi1, vi::vi0, 3), VNOP_U()},
				{VIADDIU_L(vi::vi2, vi::vi0, 7), VNOP_U()},
				{VIADDIU_L(vi::vi1, vi::vi0, 9), VNOP_U()},
				{VIBNE_L(vi::vi1, vi::vi0, 2), VNOP_U()},
				{kNopL, VNOP_U()},
				{VIADDIU_L(vi::vi4, vi::vi0, 1), VNOP_U()},
				{VIADDIU_L(vi::vi5, vi::vi0, 1), VNOP_U()},
				EBitNopPair(),
				NopPair(),
			},
			nullptr},
		{"vi1 written again right before a branch",
			{
				{VIADDIU_L(vi::vi2, vi::vi0, 7), VNOP_U()},
				{VIADDIU_L(vi::vi1, vi::vi0, 9), VNOP_U()},
				{kNopL, VNOP_U()},
				{kNopL, VNOP_U()},
				{VIADDIU_L(vi::vi1, vi::vi0, 5), VNOP_U()},
				{VIBNE_L(vi::vi1, vi::vi0, 2), VNOP_U()},
				{kNopL, VNOP_U()},
				{VIADDIU_L(vi::vi4, vi::vi0, 1), VNOP_U()},
				{VIADDIU_L(vi::vi5, vi::vi0, 1), VNOP_U()},
				EBitNopPair(),
				NopPair(),
			},
			nullptr},
		{"loop with a VI write every two pairs",
			{
				{VIADDIU_L(vi::vi1, vi::vi0, 10), VNOP_U()},
				{VIADDI_L(vi::vi2, vi::vi2, 1), VADD_U(mask::xyzw, vf::vf3, vf::vf3, vf::vf1)},
				{kNopL, VMUL_U(mask::xyzw, vf::vf4, vf::vf4, vf::vf2)},
				{VIADDI_L(vi::vi3, vi::vi3, 3), VSUB_U(mask::xyzw, vf::vf5, vf::vf5, vf::vf1)},
				{kNopL, VNOP_U()},
				{VIADDI_L(vi::vi1, vi::vi1, -1), VNOP_U()},
				{VIBNE_L(vi::vi1, vi::vi0, -6), VNOP_U()},
				{VIADDIU_L(vi::vi4, vi::vi4, 1), VNOP_U()},
				EBitNopPair(),
				NopPair(),
			},
			[](int) {
				VU0.VF[1].f = {0.5f, -0.25f, 1.25f, 0.75f};
				VU0.VF[2].f = {1.1f, 0.9f, -1.2f, 1.0f};
				VU0.VF[3].f = {1.0f, 2.0f, 3.0f, 4.0f};
			}},
	});

	const u64 before = InterpVU0TapeReentriesForTest();
	for (const Program& p : programs)
	{
		for (u32 slice = 1; slice <= 40; ++slice)
		{
			SCOPED_TRACE(::testing::Message() << p.name << ", slice " << slice);
			const std::vector<SliceSnap> want = RunVu0Slices(p.ops, p.seed, slice, false);
			const std::vector<SliceSnap> got = RunVu0Slices(p.ops, p.seed, slice, true);
			ExpectSlicesEqual(got, want);
			ASSERT_FALSE(HasFailure());
		}
	}
	EXPECT_GT(InterpVU0TapeReentriesForTest() - before, 0u) << "no slice went back to the tape after a step";
}

TEST(VuCachedInterp, AProgramGoesOnFromASavestate)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());

	const std::vector<VuOp> prog = {
		{VIADDIU_L(vi::vi1, vi::vi0, 16), VNOP_U()},
		{VDIV_L(vf::vf1, 0, vf::vf2, 0), VNOP_U()},
		{VWAITQ_L(), VNOP_U()},
		{VIADDI_L(vi::vi1, vi::vi1, -1), VMULAq_U(mask::xyzw, vf::vf3)},
		{kNopL, VMADD_U(mask::xyzw, vf::vf3, vf::vf1, vf::vf2)},
		{VFMOR_L(vi::vi4, vi::vi4), VCLIP_U(vf::vf3, vf::vf2) | mask::xyz},
		{VIBNE_L(vi::vi1, vi::vi0, -4), VADD_U(mask::xyzw, vf::vf4, vf::vf4, vf::vf3)},
		{VSQI_L(mask::xyzw, vf::vf4, vi::vi2), VNOP_U()},
		EBitNopPair(),
		NopPair(),
	};

	for (int vuIdx : {1, 0})
	{
		SCOPED_TRACE(::testing::Message() << "VU" << vuIdx);
		auto seed = [vuIdx]() {
			vuRegs[vuIdx].VF[1].f = {3.0f, -1.5f, 2.5f, 1.0f};
			vuRegs[vuIdx].VF[2].f = {2.0f, 0.5f, -1.0f, 4.0f};
			vuRegs[vuIdx].VF[3].f = {0.25f, 0.5f, 0.75f, 1.0f};
			vuRegs[vuIdx].VF[4].f = {0.0f, 0.0f, 0.0f, 0.0f};
			vuRegs[vuIdx].VI[2].US[0] = 0;
			vuRegs[vuIdx].VI[4].US[0] = 0;
		};

		const EndState want = RunProgram(vuIdx, prog, seed, {.cached = false});

		const ScopedCachedEnable on(true);
		ResetVuFresh(vuIdx);
		UploadProgram(vuIdx, 0, prog);
		GetInterp(vuIdx).Reset();
		GetInterp(vuIdx).SetStartPC(0);
		seed();

		GetInterp(vuIdx).Execute(40);
		ASSERT_NE(vuRegs[0].VI[REG_VPU_STAT].UL & RunBit(vuIdx), 0u)
			<< "40 cycles must end inside the loop";

		SaveStateBase::VmStateBuffer stateBuf;
		{
			VuSaveState saver(stateBuf, true);
			ASSERT_TRUE(saver.FreezeVu());
		}
		std::vector<u8> savedMem(vuRegs[vuIdx].Mem, vuRegs[vuIdx].Mem + MemSize(vuIdx));
		std::vector<u8> savedMicro(vuRegs[vuIdx].Micro, vuRegs[vuIdx].Micro + ProgSize(vuIdx));
		const u32 savedVpuStat = vuRegs[0].VI[REG_VPU_STAT].UL;

		ResetVuFresh(vuIdx);
		std::memset(vuRegs[vuIdx].Micro, 0xCC, ProgSize(vuIdx));
		std::memset(vuRegs[vuIdx].Mem, 0xDD, MemSize(vuIdx));
		GetInterp(vuIdx).Reset();

		{
			VuSaveState loader(stateBuf, false);
			ASSERT_TRUE(loader.FreezeVu());
		}
		std::memcpy(vuRegs[vuIdx].Mem, savedMem.data(), savedMem.size());
		std::memcpy(vuRegs[vuIdx].Micro, savedMicro.data(), savedMicro.size());
		vuRegs[0].VI[REG_VPU_STAT].UL = savedVpuStat;

		GetInterp(vuIdx).Execute(20000);
		EXPECT_EQ(vuRegs[0].VI[REG_VPU_STAT].UL & RunBit(vuIdx), 0u)
			<< "the program must end";
		ExpectSameState(vuIdx, CaptureState(vuIdx), want);
	}
}

// Random programs of FMACs with a loop, flag readers, FSSET, DIV or both, and other writes to the operands. The tape may
// skip an FMAC's flags when only the sticky bits are read, and works out a broadcast operand once for all its readers.
// The operands include zeros, denormals, the largest exponents, and mantissas of a few bits.
TEST(VuCachedInterp, FmacsWithOnlyStickyFlagsReadKeepTheStatus)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	std::mt19937 rng(0x57A7u);
	const auto pick = [&rng](u32 n) { return static_cast<u32>(rng() % n); };
	const auto operand = [&]() -> u32 {
		const u32 r = rng();
		switch (pick(10))
		{
			case 0: return r & 0x80000000u;
			case 1: return r & 0x807FFFFFu;
			case 2: return r | 0x7F000000u;
			case 3: return (r & 0x80FFFFFFu) | 0x01000000u;
			case 4: return (r & 0x80000000u) | 0x3F800000u | (1u << pick(23)) | (1u << pick(23));
			default: return (r & 0x83FFFFFFu) | 0x3C000000u;
		}
	};
	u32 often = 0; // an operand that comes back all the time in one program
	const auto fmac = [&]() -> u32 {
		static constexpr u8 kOps[] = {0x00, 0x04, 0x08, 0x0C, 0x10, 0x14, 0x18, 0x1C, 0x1D, 0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25,
			0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2F};
		static constexpr u8 kAccOps[][2] = {{0, 0}, {1, 1}, {2, 2}, {3, 3}, {6, 0}, {7, 0}, {7, 2}, {8, 0}, {8, 1},
			{8, 2}, {8, 3}, {9, 0}, {9, 1}, {9, 2}, {9, 3}, {10, 0}, {10, 1}, {10, 2}, {11, 0}, {11, 1}};
		const u32 fs = pick(21), ft = pick(3) ? pick(21) : often, fd = pick(13);
		const u32 mask = RandomMask(pick);
		switch (pick(12))
		{
			case 0: return VOPMULA_U(mask::xyz, fs, ft);
			case 1: return VOPMSUB_U(mask::xyz, fd, fs, ft);
			case 2: case 3: case 4: case 5:
			{
				const auto& op = kAccOps[pick(std::size(kAccOps))];
				return UpperFD(mask, ft, fs, op[0], op[0] < 7 ? pick(4) : op[1]);
			}
			default:
			{
				const u32 op = kOps[pick(std::size(kOps))];
				return Upper(mask, ft, fs, fd, op < 0x1C ? op + pick(4) : op);
			}
		}
	};
	const auto lower = [&](u32 reads, u32 kind) -> u32 {
		const u32 it = 4u + pick(8);
		const bool div = (kind == 2) ? pick(2) : kind;
		if (pick(100) >= reads)
		{
			const u32 ft = pick(3) ? 13u + pick(8) : often;
			switch (pick(16))
			{
				case 0: return VLQI_L(RandomMask(pick), ft, vi::vi3);
				case 1: return VMOVE_L(RandomMask(pick), ft, pick(21));
				case 2: return VMR32_L(RandomMask(pick), ft, pick(21));
				case 3: return VMFIR_L(RandomMask(pick), ft, vi::vi3);
				case 4: case 5: return VLQ_L(mask::xyzw, ft, vi::vi0, static_cast<s16>(pick(64)));
				default: return kNopL;
			}
		}
		switch (pick(10))
		{
			case 0: case 1: case 2: return VFSAND_L(it, 0xFFF);
			case 3: return VFSEQ_L(it, pick(0x1000));
			case 4: return VFSOR_L(it, pick(0x1000));
			case 5: return VFMAND_L(it, vi::vi2);
			case 6: case 7: return div ? VDIV_L(13u + pick(8), pick(4), 13u + pick(8), pick(4)) : VFSSET_L(pick(0x1000));
			case 8: return div ? VSQRT_L(13u + pick(8), pick(4)) : VFSSET_L(0);
			default: return VWAITQ_L();
		}
	};

	VuCachedInterp::ResetStats(0);
	VuCachedInterp::ResetStats(1);
	for (u32 n = 0; n < 2000; ++n)
	{
		const u32 reads = std::array{0u, 5u, 15u, 40u}[n & 3u];
		const u32 kind = (n >> 2) % 3u; // FSSET, DIV, both
		often = 13u + pick(8);
		std::vector<VuOp> prog = {{VIADDIU_L(vi::vi1, vi::vi0, 3), VNOP_U()}, {VIADDIU_L(vi::vi2, vi::vi0, 0x7FFF), VNOP_U()}};
		const u32 body = 4u + pick(30);
		for (u32 i = 0; i < body; ++i)
			prog.push_back(pick(40) ? VuOp{lower(reads, kind), pick(5) ? fmac() : VNOP_U()} : VuOp{operand(), fmac() | kIBit});
		prog.push_back({VIADDI_L(vi::vi1, vi::vi1, -1), fmac()});
		prog.push_back({kNopL, VNOP_U()});
		prog.push_back({VIBNE_L(vi::vi1, vi::vi0, -static_cast<s32>(body) - 3), fmac()});
		prog.push_back({lower(reads, kind), fmac()});
		for (u32 i = pick(8); i > 0; --i)
			prog.push_back({lower(reads, kind), fmac()});
		prog.push_back(EBitNopPair());
		prog.push_back(NopPair());

		std::array<u32, 64 * 4> quads;
		for (u32& q : quads)
			q = operand();
		const u32 status = pick(0x1000) | (pick(2) ? 0xC0u : 0u); // the tape has handlers for sticky Z and S set
		for (int vuIdx : {1, 0})
		{
			const auto seed = [&] {
				VURegs& vu = vuRegs[vuIdx];
				std::memcpy(vu.Mem, quads.data(), sizeof(quads));
				std::memcpy(&vu.VF[1], quads.data() + 4, 20 * 16);
				std::memcpy(&vu.ACC, quads.data() + 100, 16);
				vu.VI[REG_I].UL = quads[104];
				vu.VI[REG_STATUS_FLAG].UL = vu.statusflag = status;
			};
			CompareWithUncached(vuIdx, "random FMACs", prog, seed, 5u + n % 60u);
			ASSERT_FALSE(HasFailure()) << "program " << n << " on VU" << vuIdx;
		}
	}
	EXPECT_GT(VuCachedInterp::GetStats(0).stickyFmacs, 0u);
	EXPECT_GT(VuCachedInterp::GetStats(1).stickyFmacs, 0u);
}

// A divide, then an FMAC that waits for the one before it. The divide's flags can come in during the wait, and the status
// reads after it must see them, without leaving the tape.
TEST(VuCachedInterp, ADivideThatEndsInAStallStaysOnTheTape)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	std::mt19937 rng(0xD1F1u);
	const auto pick = [&rng](u32 n) { return static_cast<u32>(rng() % n); };
	const auto read = [&]() -> u32 {
		const u32 it = 4u + pick(8);
		switch (pick(5))
		{
			case 0: return VFSEQ_L(it, pick(0x1000));
			case 1: return VFSOR_L(it, pick(0x1000));
			case 2: return VFSSET_L(pick(0x1000));
			default: return VFSAND_L(it, 0xFFF);
		}
	};
	const auto divide = [&]() -> u32 {
		const u32 fs = 13u + pick(4), ft = 13u + pick(4);
		switch (pick(3))
		{
			case 0: return VSQRT_L(ft, pick(4));
			case 1: return VRSQRT_L(fs, pick(4), ft, pick(4));
			default: return VDIV_L(fs, pick(4), ft, pick(4));
		}
	};

	u64 fallbacks = 0;
	for (u32 n = 0; n < 3000; ++n)
	{
		std::vector<VuOp> prog;
		u32 last = 1u + pick(8);
		for (u32 round = 1u + pick(4); round > 0; --round)
		{
			// An FMAC in the divide's pair, then up to two pairs, then one that waits for the FMAC.
			prog.push_back({divide(), VADD_U(RandomMask(pick), last, 1u + pick(8), 1u + pick(8))});
			for (u32 gap = pick(3); gap > 0; --gap)
				prog.push_back({pick(2) ? read() : kNopL, pick(2) ? VMUL_U(RandomMask(pick), 9u + pick(3), 1u + pick(8), 1u + pick(8)) : VNOP_U()});
			const u32 next = 1u + pick(8);
			prog.push_back({pick(2) ? read() : kNopL, VMUL_U(mask::xyzw, next, last, 1u + pick(8))});
			last = next;
			for (u32 tail = pick(6); tail > 0; --tail)
				prog.push_back({pick(3) ? read() : kNopL, pick(3) ? VMADDq_U(RandomMask(pick), 9u + pick(3), 1u + pick(8)) : VNOP_U()});
		}
		for (u32 i = 0; i < 6; ++i)
			prog.push_back({read(), VNOP_U()});
		prog.push_back(EBitNopPair());
		prog.push_back(NopPair());

		std::array<u32, 20 * 4> quads;
		for (u32& q : quads)
		{
			const u32 r = rng();
			q = pick(4) ? (r & 0x807FFFFFu) | 0x3F000000u : (pick(2) ? 0u : r & 0x80000000u);
		}
		const u32 status = pick(0x1000);
		for (int vuIdx : {1, 0})
		{
			const auto seed = [&] {
				VURegs& vu = vuRegs[vuIdx];
				std::memcpy(&vu.VF[1], quads.data(), sizeof(quads));
				vu.VI[REG_STATUS_FLAG].UL = vu.statusflag = status;
			};
			VuCachedInterp::ResetStats(vuIdx);
			CompareWithUncached(vuIdx, "divides and stalls", prog, seed, 3u + n % 40u);
			fallbacks += VuCachedInterp::GetStats(vuIdx).scalarFallbacks;
			ASSERT_FALSE(HasFailure()) << "program " << n << " on VU" << vuIdx;
		}
	}
	EXPECT_EQ(fallbacks, 0u);
}

// The round modes of the GameDB are for the recompilers. 1 + 0.75 ulp must round down here.
TEST(VuCachedInterp, RoundsTowardZeroInEveryRoundMode)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	const std::vector<VuOp> prog = {{kNopL, VMADD_U(mask::xyzw, vf::vf3, vf::vf1, vf::vf2)}, EBitNopPair(), NopPair()};
	for (int vuIdx : {0, 1})
	{
		FPControlRegister& fpcr = vuIdx ? EmuConfig.Cpu.VU1FPCR : EmuConfig.Cpu.VU0FPCR;
		const ScopedGuard restore = [&fpcr, saved = fpcr] { fpcr = saved; };
		for (const FPRoundMode mode : {FPRoundMode::Nearest, FPRoundMode::PositiveInfinity, FPRoundMode::ChopZero})
		{
			fpcr.SetRoundMode(mode);
			const auto seed = [&] {
				vuRegs[vuIdx].ACC.f = {1.0f, 1.0f, 1.0f, 1.0f};
				vuRegs[vuIdx].VF[1].f = {0.75f, 0.75f, 0.75f, 0.75f};
				for (u32& lane : vuRegs[vuIdx].VF[2].UL)
					lane = 0x34000000u; // 2^-23
			};
			for (const bool tape : {false, true})
				EXPECT_EQ(RunProgram(vuIdx, prog, seed, {.cached = tape}).regs.VF[3].UL[0], 0x3F800000u) << "VU" << vuIdx << " tape " << tape;
		}
	}
}

// Fast VU1 Math clamps a product to the largest finite float, as the JIT does. The PS2 gives 0x7FFFFFFF, and so does VU0.
TEST(VuCachedInterp, Vu1FastMathClampsOnVu1Only)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	const std::vector<VuOp> prog = {{kNopL, VMUL_U(mask::xyzw, vf::vf3, vf::vf1, vf::vf2)}, EBitNopPair(), NopPair()};
	const ScopedVu1FastMath fastMath(true);
	const auto product = [&prog](int vuIdx) {
		return RunProgram(vuIdx, prog, [vuIdx] {
			for (u32& lane : vuRegs[vuIdx].VF[1].UL)
				lane = 0x7F7FFFFFu;
			vuRegs[vuIdx].VF[2].f = {2.0f, 2.0f, 2.0f, 2.0f};
		}, {}).regs.VF[3].UL[0];
	};
	EXPECT_EQ(product(1), 0x7F7FFFFFu);
	EXPECT_EQ(product(0), 0x7FFFFFFFu);
	EmuConfig.Speedhacks.vu1FastMath = false;
	EXPECT_EQ(product(1), 0x7FFFFFFFu);
}

// An add that packs an integer into a float keeps the PS2's guard bit under Fast VU1 Math too, in every form and round
// mode. The other adds give the host's sum.
TEST(VuCachedInterp, Vu1FastMathPacksIntegersAsThePS2Does)
{
	using namespace packed;
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	const ScopedVu1FastMath fastMath(true);
	const auto limited = [](std::vector<VuOp> p, u32 limit) {
		p.insert(p.end(), {LoadI(limit), U(VMINIi_U(mask::xyzw, 8, 7)), EBit(Nop())});
		return p;
	};
	const std::vector<VuOp> sums[] = {
		{U(VADD_U(mask::xyzw, 7, 31, 6))},
		{U(VADD_U(mask::xyzw, 7, 6, 31))},
		{U(VSUB_U(mask::xyzw, 7, 31, 16))},
		{U(VADDAx_U(mask::xyzw, 31, 0)), U(VMADD_U(mask::xyzw, 7, 30, 6))},
		{U(VADDAx_U(mask::xyzw, 31, 0)), U(VMSUB_U(mask::xyzw, 7, 30, 16))},
		{U(VADDAx_U(mask::xyzw, 31, 0)), U(VMADDw_U(mask::xyzw, 7, 6, 0))},
	};
	for (const std::vector<VuOp>& sum : sums)
	{
		SCOPED_TRACE(::testing::Message() << "sum " << (&sum - sums));
		for (const u32 limit : {kLimit, kPlain})
		{
			VuTestHarness h(1);
			SeedPacked(h);
			h.LoadProgram(limited(sum, limit));
			h.RunInterpOnly();
			for (u32 l = 0; l < 4; l++)
				EXPECT_EQ(h.GetVfBitsInterp(7, "xyzw"[l]), limit == kLimit ? kSum[l] : kSumTowardZero - (l == 3)) << "lane " << l << " limit " << std::hex << limit;
		}
	}
	{
		const ScopedGuard restoreRoundMode = [saved = EmuConfig.Cpu.VU1FPCR] { EmuConfig.Cpu.VU1FPCR = saved; };
		for (const FPRoundMode mode : {FPRoundMode::Nearest, FPRoundMode::PositiveInfinity, FPRoundMode::ChopZero})
		{
			EmuConfig.Cpu.VU1FPCR.SetRoundMode(mode);
			VuTestHarness h(1);
			SeedPacked(h);
			h.LoadProgram(limited(sums[0], kLimit));
			h.RunInterpOnly();
			EXPECT_EQ(h.GetVfBitsInterp(7, 'x'), kBias);
		}
	}

	for (const auto& build : {+[](u32 n) { return PipelinedLoop(n); }, +[](u32 n) { return ConstantFromAnEarlierBlock(n); },
			 +[](u32 n) { return ConstantFromTheEndOfTheLoop(n + 1); }})
	{
		for (const u32 passes : {1u, 2u, 3u, 9u})
		{
			std::vector<u32> words[2];
			for (const bool fast : {false, true})
			{
				EmuConfig.Speedhacks.vu1FastMath = fast;
				VuTestHarness h(1);
				SeedPacked(h);
				h.LoadProgram(build(passes));
				h.RunInterpOnly();
				for (u32 at = 0x200; at < 0x300; at += 4)
					words[fast].push_back(h.GetMemU32Interp(at));
			}
			EXPECT_EQ(words[0], words[1]) << "passes " << passes;
		}
	}
}

// Only a constant in the next block changes: the limit that makes the add pack an integer comes and goes.
TEST(VuCachedInterp, Vu1FastMathFollowsTheLimitOfTheNextBlock)
{
	using namespace packed;
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	ScopedCachedEnable mode(true);
	const ScopedVu1FastMath fastMath(true);
	std::vector<VuOp> prog = {U(VADD_U(mask::xyzw, 7, 31, 6)), L(VB_L(20 - 1 - 1)), Nop()};
	prog.resize(20, Nop());
	prog.insert(prog.end(), {LoadI(kPlain), U(VMINIi_U(mask::xyzw, 8, 7)), EBit(Nop()), Nop()});
	CpuIntVU1.Reset();
	ClearThenUpload(prog);
	for (const u32 limit : {kPlain, kLimit, kPlain, kLimit})
	{
		CpuIntVU1.Clear(20 * 8, 8);
		UploadProgram(1, 20 * 8, {LoadI(limit)}, false);
		SeedPackedVu1();
		CpuIntVU1.Execute(4096);
		EXPECT_EQ(VU1.VF[7].UL[0], limit == kLimit ? kBias : kSumTowardZero) << std::hex << limit;
	}
	CpuIntVU1.Reset();
}

// The limit is loaded in the block before the add, and a slice may end anywhere between them.
TEST(VuCachedInterp, Vu1FastMathPacksIntegersInSlices)
{
	using namespace packed;
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	ScopedCachedEnable mode(true);
	const ScopedVu1FastMath fastMath(true);
	std::vector<VuOp> prog = {LoadI(kLimit), L(VB_L(1)), Nop()};
	prog.resize(20, Nop());
	prog.insert(prog.end(), {U(VADD_U(mask::xyzw, 7, 31, 6)), Nop(), Nop(), Nop(), U(VMINIi_U(mask::xyzw, 8, 7)), EBit(Nop()), Nop()});
	for (u32 slice = 2; slice < 40; slice++)
	{
		CpuIntVU1.Reset();
		ClearThenUpload(prog);
		SeedPackedVu1();
		for (u32 i = 0; i < 100; i++)
			CpuIntVU1.Execute(slice);
		EXPECT_EQ(VU1.VF[7].UL[0], kBias) << "slice " << slice;
	}
	CpuIntVU1.Reset();
}

// With and without Fast VU1 Math.
TEST(VuCachedInterp, OuterProductsMultiplyLaneWByI)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	const ScopedVu1FastMath fastMath(false);
	const std::vector<VuOp> prog = {{0, VOPMULA_U(mask::xyzw, vf::vf1, vf::vf2)}, {0, VOPMSUB_U(mask::xyzw, vf::vf3, vf::vf2, vf::vf1)}, EBitNopPair(), NopPair()};
	const auto run = [&](int vuIdx, bool tape) {
		return RunProgram(vuIdx, prog, [vuIdx] {
			vuRegs[vuIdx].VF[1].f = {2.0f, 3.0f, 5.0f, 7.0f};
			vuRegs[vuIdx].VF[2].f = {11.0f, 13.0f, 17.0f, 19.0f};
			vuRegs[vuIdx].VI[REG_I].F = 3.0f;
		}, {.cached = tape});
	};
	for (const bool fast : {false, true})
	{
		EmuConfig.Speedhacks.vu1FastMath = fast;
		for (int vuIdx : {0, 1})
		{
			for (const bool tape : {false, true})
			{
				const auto r = run(vuIdx, tape);
				EXPECT_EQ(r.regs.ACC.F[3], 21.0f) << "VU" << vuIdx << " fast " << fast << " tape " << tape;
				EXPECT_EQ(r.regs.VF[3].F[3], 21.0f - 57.0f) << "VU" << vuIdx << " fast " << fast << " tape " << tape;
				EXPECT_EQ(r.regs.VF[3].F[0], 3.0f * 17.0f - 13.0f * 5.0f);
			}
		}
	}
}

// An XGKICK sends its packet over many cycles, so a store after it still changes the quadwords that have not been sent.
TEST(VuCachedInterp, AStoreDuringAKickChangesOnlyWhatIsNotSentYet)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	for (const s16 quad : {s16(1), s16(19)})
	{
		for (const u32 store : {VSQ_L(mask::xyzw, vf::vf1, vi::vi0, quad), VSQ_L(mask::x, vf::vf1, vi::vi0, quad),
				 VSQI_L(mask::xyzw, vf::vf1, vi::vi2), VSQD_L(mask::xyzw, vf::vf1, vi::vi3),
				 VISW_L(mask::xyzw, vi::vi3, vi::vi0, quad), VISWR_L(mask::xyzw, vi::vi3, vi::vi2)})
		{
			const std::vector<VuOp> prog = {
				{VIADDIU_L(vi::vi2, vi::vi0, quad), VNOP_U()},
				{VIADDIU_L(vi::vi3, vi::vi0, quad + 1), VNOP_U()},
				{VIADDIU_L(vi::vi1, vi::vi0, 3), VNOP_U()},
				{VXGKICK_L(vi::vi0), VNOP_U()},
				{VIADDI_L(vi::vi1, vi::vi1, -1), VNOP_U()},
				{kNopL, VNOP_U()},
				{VIBNE_L(vi::vi1, vi::vi0, -3), VNOP_U()},
				{kNopL, VNOP_U()},
				{store, VNOP_U()},
				EBitNopPair(),
				NopPair(),
			};
			CompareWithUncached(1, "store", prog, [] {
				// An A+D packet of 20 quadwords.
				WriteQuadU32(1, 0, 0x00008014u, (1u << 28), 0x0000000Eu, 0u);
				for (u32 i = 1; i <= 20; ++i)
					WriteQuadU32(1, i, i, i, 0x0000000Fu, 0u);
				VU1.VF[1].f = {1.0f, 2.0f, 3.0f, 4.0f};
			});
			ASSERT_FALSE(HasFailure()) << std::hex << store << " to quadword " << quad;
		}
	}
}

// A game can skip random numbers this way.
TEST(VuCachedInterp, RnextIntoVf00MovesR)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	const auto run = [](int vuIdx, u32 ft, bool cached) {
		const VuOp rnext = {BuildLowerT3(0x3C, 0x10, ft, 0, mask::xyzw), VNOP_U()};
		const std::vector<VuOp> prog = {rnext, rnext, rnext, EBitNopPair(), NopPair()};
		const EndState got = RunProgram(vuIdx, prog, [&] { vuRegs[vuIdx].VI[REG_R].UL = 0x3F923456u; }, {.cached = cached});
		EXPECT_EQ(got.regs.VF[0].UL[0], 0u);
		return got.regs.VI[REG_R].UL;
	};
	for (int vuIdx : {0, 1})
	{
		for (bool cached : {true, false})
			EXPECT_EQ(run(vuIdx, vf::vf0, cached), run(vuIdx, vf::vf4, cached)) << "VU" << vuIdx << " cached=" << cached;
	}
}

// Random short blocks joined by every kind of branch, with flag readers that often read flags from before their block,
// divides, and lower ops that read and write what the upper op of their pair does.
TEST(VuCachedInterp, ShortBlocksReadTheFlagsOfEarlierBlocks)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	std::mt19937 rng(0xB10Cu);
	const auto pick = [&rng](u32 n) { return static_cast<u32>(rng() % n); };
	const auto upper = [&]() -> u32 {
		const u32 fs = 1u + pick(8), ft = 1u + pick(8), fd = 1u + pick(8);
		const u32 mask = std::array{mask::xyzw, mask::x, mask::xyz, mask::w}[pick(4)];
		switch (pick(7))
		{
			case 0: return VNOP_U();
			case 1: return VCLIP_U(fs, ft) | mask::xyz;
			case 2: return VSUB_U(mask, fd, fs, ft);
			case 3: return VMUL_U(mask, fd, fs, ft);
			case 4: return VADDq_U(mask, fd, fs);
			default: return VADD_U(mask, fd, fs, ft);
		}
	};
	constexpr u32 kBlocks = 7; // vi10 to vi15 hold the starts of blocks 1 to 6
	std::array<u32, kBlocks + 1> start;
	const auto lower = [&]() -> u32 {
		const u32 it = 4u + pick(6);
		switch (pick(16))
		{
			case 0: return VFSAND_L(it, 0xFFF);
			case 1: return VFSEQ_L(it, pick(0x1000));
			case 2: return VFSOR_L(it, pick(0x1000));
			case 3: return VFCGET_L(it);
			case 4: return VFCAND_L(rng() & 0xFFFFFFu);
			case 5: return VFCOR_L(rng() & 0xFFFFFFu);
			case 6: return VIADD_L(it, it, vi::vi1);
			case 7: case 8: return VFMAND_L(it, vi::vi12 + pick(3));
			case 9:
			{
				const u32 b = 1u + pick(kBlocks - 1);
				return VIADDIU_L(9 + b, vi::vi0, start[std::min(b + pick(2), kBlocks - 1)]); // the next jump goes elsewhere
			}
			case 10: return pick(2) ? VDIV_L(1u + pick(8), pick(4), 1u + pick(8), pick(4)) : VSQRT_L(1u + pick(8), pick(4));
			case 11: return VWAITQ_L();
			case 12: return VMOVE_L(mask::xyzw, 1u + pick(8), 1u + pick(8));
			case 13: return VSQ_L(mask::xyzw, 1u + pick(8), vi::vi0, static_cast<s16>(pick(8)));
			default: return kNopL;
		}
	};

	for (u32 n = 0; n < 3000; ++n)
	{
		std::array<u32, kBlocks> body;
		start[0] = 9;
		for (u32 b = 0; b < kBlocks; ++b)
		{
			body[b] = pick(5);
			start[b + 1] = start[b] + body[b] + 2;
		}
		std::vector<VuOp> prog = {{VIADDIU_L(vi::vi3, vi::vi0, 6), VNOP_U()}};
		for (u32 b = 1; b < kBlocks; ++b)
			prog.push_back({VIADDIU_L(9 + b, vi::vi0, start[b]), VNOP_U()});
		prog.push_back({VB_L(1), VNOP_U()});
		prog.push_back({kNopL, VNOP_U()});
		for (u32 b = 0; b < kBlocks; ++b)
		{
			for (u32 i = 0; i < body[b]; ++i)
				prog.push_back({lower(), upper()});
			const u32 next = std::min(b + 1 + pick(3), kBlocks - 1);
			const s16 skip = static_cast<s16>(static_cast<s32>(start[std::max(next, b + 1)]) - static_cast<s32>(prog.size()) - 1);
			u32 branch = VIBNE_L(vi::vi4 + pick(6), vi::vi0, skip);
			const u32 kind = pick(5);
			if (kind == 0)
				branch = VB_L(skip);
			else if (kind <= 2 && b + 1 < kBlocks)
				branch = VJR_L(9 + std::max(next, b + 1));
			prog.push_back({branch, upper()});
			// Sometimes a branch in the delay slot, but none past the count of the laps.
			prog.push_back({pick(16) || b + 1 == kBlocks ? lower() : VB_L(1 + pick(2)), upper()});
		}
		prog.push_back({VIADDI_L(vi::vi3, vi::vi3, -1), upper()});
		prog.push_back({lower(), upper()});
		prog.push_back({lower(), upper()});
		prog.push_back({VIBGTZ_L(vi::vi3, static_cast<s16>(static_cast<s32>(start[0]) - static_cast<s32>(prog.size()) - 1)), upper()});
		prog.push_back({lower(), upper()});
		prog.push_back(EBitNopPair());
		prog.push_back(NopPair());

		std::array<float, 8 * 4> regs;
		for (float& f : regs)
			f = std::array{0.0f, 1.0f, -1.0f, 2.5f, -0.5f, 1.0e30f, -1.0e-30f, 3.0f}[pick(8)];
		for (int vuIdx : {1, 0})
		{
			const auto seed = [&] { std::memcpy(&vuRegs[vuIdx].VF[1], regs.data(), sizeof(regs)); };
			CompareWithUncached(vuIdx, "short blocks", prog, seed, 3u + n % 40u);
			ASSERT_FALSE(HasFailure()) << "program " << n << " on VU" << vuIdx;
		}
	}
}

// Blocks that the tape cannot run are kept too, and must not fill the memory when a game changes them all the time.
TEST(VuCachedInterp, BlocksThatCannotRunOnTheTapeStayBounded)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	const ScopedCachedEnable cached(true);
	const auto vu0_saved = std::make_unique<VURegs>(vuRegs[0]);
	const auto vu1_saved = std::make_unique<VURegs>(vuRegs[1]);
	const bool saved_enable_vu1 = EmuConfig.Cpu.Recompiler.EnableVU1;
	const bool saved_vu_thread = EmuConfig.Speedhacks.vuThread;
	EmuConfig.Cpu.Recompiler.EnableVU1 = false;
	EmuConfig.Speedhacks.vuThread = false;
	CpuIntVU1.Reset();
	VuCachedInterp::ResetStats(1);

	for (u32 i = 0; i < 8500; ++i)
	{
		const VuOp pair = {VFCSET_L(i & 0xFFFFFFu), VCLIP_U(vf::vf1, vf::vf2)};
		std::memcpy(VU1.Micro, &pair.lower, 4);
		std::memcpy(VU1.Micro + 4, &pair.upper, 4);
		const VuOp ebit = EBitNopPair();
		std::memcpy(VU1.Micro + 8, &ebit.lower, 4);
		std::memcpy(VU1.Micro + 12, &ebit.upper, 4);
		CpuIntVU1.Clear(0, 16);
		VU1.VI[REG_TPC].UL = 0;
		VU0.VI[REG_VPU_STAT].UL = 0x100u;
		VU1.flags = 0;
		VU1.cycle = 0;
		CpuIntVU1.Execute(10);
	}

	EXPECT_GE(VuCachedInterp::GetStats(1).scalarFallbacks, 8500u);
	EXPECT_LE(VuCachedInterp::GetCachedBlockCountForTest(1), 8192u);
	CpuIntVU1.Reset();
	EmuConfig.Speedhacks.vuThread = saved_vu_thread;
	EmuConfig.Cpu.Recompiler.EnableVU1 = saved_enable_vu1;
	vuRegs[1] = *vu1_saved;
	vuRegs[0] = *vu0_saved;
}

TEST(VuCachedInterp, LoadingAStateDropsWhatVu0WorkedOutAhead)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	const auto vu0_saved = std::make_unique<VURegs>(vuRegs[0]);
	const auto vu1_saved = std::make_unique<VURegs>(vuRegs[1]);
	const bool saved_uses_handler = g_vu0MemUsesHandler;
	const u64 saved_ee_cycle = cpuRegs.cycle;
	BaseVUmicroCPU* const saved_vu0_cpu = CpuVU0;
	CpuVU0 = &CpuIntVU0;
	g_vu0MemUsesHandler = true;

	const auto write_micro = [](const std::vector<VuOp>& ops) {
		std::memset(VU0.Micro, 0, VU0_PROGSIZE);
		for (size_t i = 0; i < ops.size(); ++i)
		{
			std::memcpy(VU0.Micro + i * 8, &ops[i].lower, 4);
			std::memcpy(VU0.Micro + i * 8 + 4, &ops[i].upper, 4);
		}
	};

	// Program B writes vf4 in its first pair, and is saved with an FMAC in the pipe.
	const std::vector<VuOp> progB = {
		{VMOVE_L(mask::xyzw, vf::vf4, vf::vf3), VNOP_U()},
		NopPair(),
		NopPair(),
		EBitNopPair(),
		NopPair(),
	};
	CpuIntVU0.Reset();
	write_micro(progB);
	VU0.VI[REG_TPC].UL = 0;
	VU0.VI[REG_VPU_STAT].UL = 1;
	VU0.flags = 0;
	VU0.cycle = 100;
	VU0.fmaccount = 1;
	VU0.fmacreadpos = 0;
	VU0.fmacwritepos = 1;
	VU0.fmac[0] = {98, 4, 5, 0, 0};
	for (u32 k = 0; k < 4; ++k)
	{
		VU0.VF[3].F[k] = 9.0f;
		VU0.VF[4].F[k] = 1.0f;
	}
	SaveStateBase::VmStateBuffer stateBuf;
	{
		VuSaveState saver(stateBuf, true);
		ASSERT_TRUE(saver.FreezeVu());
	}

	// Program A is only NOPs, so the sync for a transfer finds nothing to wait for and leaves VU0 where it is.
	const std::vector<VuOp> progA = {
		NopPair(),
		NopPair(),
		NopPair(),
		EBitNopPair(),
		NopPair(),
	};
	CpuIntVU0.Reset();
	write_micro(progA);
	VU0.VI[REG_TPC].UL = 0;
	VU0.VI[REG_VPU_STAT].UL = 1;
	VU0.flags = 0;
	VU0.cycle = 100;
	cpuRegs.cycle = 102;
	vu0SyncForTransfer(4, false);

	write_micro(progB);
	{
		VuSaveState loader(stateBuf, false);
		ASSERT_TRUE(loader.FreezeVu());
	}
	EXPECT_EQ(VU0.fmaccount, 1u);

	// What was worked out for program A must not stop the sync from running B's VMOVE.
	cpuRegs.cycle = 102;
	vu0SyncForTransfer(4, false);
	EXPECT_EQ(VU0.VF[4].F[0], 9.0f);

	CpuIntVU0.Reset();
	CpuVU0 = saved_vu0_cpu;
	g_vu0MemUsesHandler = saved_uses_handler;
	cpuRegs.cycle = saved_ee_cycle;
	vuRegs[1] = *vu1_saved;
	vuRegs[0] = *vu0_saved;
}

// VU Flag Hack skips flags that nothing in the block reads. When a slice ends in the middle of a block, the FSAND after it
// still has to see the sign that a SUB set five pairs before.
TEST(VuCachedInterp, ABlockCutByASliceKeepsStickyFlagsUnderFlagHack)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	const std::vector<VuOp> prog = {
		{VIADDIU_L(vi::vi2, vi::vi0, 40), VNOP_U()},
		{VFSSET_L(0), VNOP_U()},
		{kNopL, VSUB_U(mask::w, vf::vf0, vf::vf0, vf::vf1)}, // 1 - 2, negative
		{kNopL, VADD_U(mask::x, vf::vf4, vf::vf2, vf::vf3)},
		{kNopL, VADD_U(mask::x, vf::vf5, vf::vf2, vf::vf3)},
		{kNopL, VADD_U(mask::x, vf::vf6, vf::vf2, vf::vf3)},
		{kNopL, VADD_U(mask::x, vf::vf7, vf::vf2, vf::vf3)},
		{VFSAND_L(vi::vi1, 0x80), VNOP_U()},
		{VIADD_L(vi::vi3, vi::vi3, vi::vi1), VNOP_U()},
		{VIADDI_L(vi::vi2, vi::vi2, -1), VNOP_U()},
		{VIBNE_L(vi::vi2, vi::vi0, -10), VNOP_U()},
		NopPair(),
		EBitNopPair(),
		NopPair(),
	};
	const auto seed = [](int) {
		VU0.VF[1].f = {1.0f, 1.0f, 1.0f, 2.0f};
		VU0.VF[2].f = {1.0f, 1.0f, 1.0f, 1.0f};
		VU0.VF[3].f = {0.5f, 0.5f, 0.5f, 0.5f};
	};
	const ScopedGuard restoreFlagHack = [saved = EmuConfig.Speedhacks.vuFlagHack] { EmuConfig.Speedhacks.vuFlagHack = saved; };
	for (u32 slice = 3; slice <= 12; ++slice)
	{
		SCOPED_TRACE(::testing::Message() << "slice " << slice);
		EmuConfig.Speedhacks.vuFlagHack = false;
		const std::vector<SliceSnap> want = RunVu0Slices(prog, seed, slice, false);
		EmuConfig.Speedhacks.vuFlagHack = true;
		const std::vector<SliceSnap> got = RunVu0Slices(prog, seed, slice, true);
		ASSERT_EQ(got.size(), want.size());
		ASSERT_FALSE(want.empty());
		EXPECT_EQ(want.back().r.VI[3].US[0] % 0x80u, 0u);
		EXPECT_GT(want.back().r.VI[3].US[0], 0u) << "the sign was never seen";
		for (size_t n = 0; n < got.size(); ++n)
		{
			EXPECT_EQ(got[n].r.VI[1].US[0], want[n].r.VI[1].US[0]) << "vi1 after slice " << n;
			EXPECT_EQ(got[n].r.VI[3].US[0], want[n].r.VI[3].US[0]) << "vi3 after slice " << n;
		}
		ASSERT_FALSE(HasFailure());
	}
}

} // namespace recompiler_tests
