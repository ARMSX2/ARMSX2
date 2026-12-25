// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// The VU1 loops written by hand (vuaot/VuAotKernels.h) against microVU.
//
// microVU runs a whole program with the loop in it. Then it runs it again a block at a time, by
// giving it one cycle a dispatch, up to a head of the loop. There the routine takes the loop further,
// and microVU finishes the program from the same block. The two runs must agree on every register, on
// all of VU1 memory, and on the flags the code after the loop reads. Sticky STATUS bits are left out:
// a routine does not compute flags.

#include "harness/VuTestHarness.h"

#include "Config.h"
#include "common/FPControl.h"
#include "VU.h"
#include "VUmicro.h"
#include "arm64/vuaot/VuAotKernels.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <bit>
#include <cstring>
#include <random>
#include <string>
#include <vector>

namespace recompiler_tests {

using namespace vu;
using vuaot::kernels::FastForwardVertexLoop;
using vuaot::kernels::VertexLoop;

namespace {

constexpr u32 kMemBytes = 0x4000;
constexpr u32 kMemQwords = kMemBytes / 16;

// Our own allocation of the loop's registers.
constexpr VertexLoop kLoop = {
	.matrix = {12, 13, 14}, .translate = 15,
	.pos = 17, .clip = {18, 19}, .rawUv = 20, .uv = {21, 22}, .screen = 23, .stq = 24,
	.viIn = 6, .viOut = 7, .viStride = 8, .viCount = 9,
	.passCycles = 10,
};
constexpr u32 kRawPos = 16, kFixed = 25;
constexpr u32 kLowerNop = 0x8000033C; // MOVE vf0, vf0

constexpr u32 kPassPairs = 10;
constexpr u32 kStatusNow = 0x3f; // STATUS without its sticky bits

enum class Entry
{
	DivideInFlight, // the pair before the loop starts a divide
	NoDivide,       // no divide since the program started
};

// What the code after the loop reads first: the four values MAC or STATUS has in the four cycles
// after the last pass.
enum class ReadFirst
{
	Mac,
	Status,
};

struct Program
{
	std::vector<VuOp> pairs;
	u32 head[2]; // the pairs the loop's two halves start at
};

// One pass. The divide is in the last pair, so its flags and its quotient both arrive in the
// next pass, the quotient in the cycle that reads it.
void PushPass(std::vector<VuOp>& p, u32 block, s16 branch)
{
	const VertexLoop& l = kLoop;
	const u32 mine = block, other = block ^ 1;
	p.push_back({VISUBIU_L(l.viCount, l.viCount, 1), VFTOI4_U(mask::xyz, kFixed, l.screen)});
	p.push_back({VLQ_L(mask::x | mask::y, l.rawUv, l.viIn, 1), VITOF12_U(mask::x | mask::y, l.uv[mine], l.rawUv)});
	p.push_back({VIADD_L(l.viIn, l.viIn, l.viStride), VNOP_U()});
	p.push_back({VLQ_L(mask::xyz, kRawPos, l.viIn, 0), VMADDAx_U(mask::xyzw, l.matrix[0], l.pos)});
	p.push_back({VSQ_L(mask::xyz, l.stq, l.viOut, 1), VMADDAy_U(mask::xyzw, l.matrix[1], l.pos)});
	p.push_back({VIADD_L(l.viOut, l.viOut, l.viStride), VMADDz_U(mask::xyzw, l.clip[mine], l.matrix[2], l.pos)});
	p.push_back({VSQ_L(mask::xyz, kFixed, l.viOut, 0), VMULq_U(mask::xyz, l.screen, l.clip[other])});
	p.push_back({kLowerNop, VITOF4_U(mask::xyz, l.pos, kRawPos)});
	p.push_back({VIBNE_L(l.viCount, vi::vi0, branch), VADDAx_U(mask::xyzw, l.translate, vf::vf0)});
	p.push_back({VDIV_L(vf::vf0, 3, l.clip[mine], 3), VMULq_U(mask::xyz, l.stq, l.uv[other])});
}

void PushFlagReads(std::vector<VuOp>& p, ReadFirst first)
{
	const auto mac = [&](u32 to) {
		for (u32 n = 0; n < 4; n++)
			p.push_back({VFMAND_L(to + n, vi::vi15), VNOP_U()});
	};
	const auto status = [&](u32 to) {
		for (u32 n = 0; n < 4; n++)
			p.push_back({VFSAND_L(to + n, kStatusNow), VNOP_U()});
	};
	if (first == ReadFirst::Mac)
		mac(vi::vi1), status(vi::vi10);
	else
		status(vi::vi1), mac(vi::vi10);
}

// The loop is entered as a game resumes it: by a register jump, to either half.
constexpr u32 kEntryVi = vi::vi5;

Program Build(Entry entry, ReadFirst first)
{
	Program p;
	p.pairs.push_back({VJR_L(kEntryVi), VNOP_U()});
	p.pairs.push_back({entry == Entry::DivideInFlight ? VDIV_L(vf::vf0, 3, vf::vf1, 3) : kLowerNop, VNOP_U()});

	const auto exit = [&] {
		PushFlagReads(p.pairs, first);
		p.pairs.push_back(EBit({kLowerNop, VNOP_U()}));
		p.pairs.push_back({kLowerNop, VNOP_U()});
	};
	constexpr u32 kExitPairs = 10;
	constexpr u32 kBranchPair = 8; // in a pass
	// Half 0 jumps over its exit to half 1, and half 1 goes back to it.
	p.head[0] = static_cast<u32>(p.pairs.size());
	p.head[1] = p.head[0] + kPassPairs + kExitPairs;
	PushPass(p.pairs, 0, static_cast<s16>(kPassPairs + kExitPairs - kBranchPair - 1));
	exit();
	EXPECT_EQ(p.pairs.size(), p.head[1]);
	PushPass(p.pairs, 1, static_cast<s16>(-static_cast<s32>(kPassPairs + kExitPairs + kBranchPair + 1)));
	exit();
	p.pairs.pop_back(); // LoadProgram adds the pair after the last E bit
	return p;
}

class VuAotKernel : public ::testing::Test
{
protected:
	VuTestHarness h{1};
	std::mt19937 rng{20261224};
	FPControlRegister saved_fpcr = FPControlRegister::GetCurrent();
	const bool saved_flag_hack = EmuConfig.Speedhacks.vuFlagHack;
	Program program;

	void SetUp() override { FPControlRegister::SetCurrent(EmuConfig.Cpu.VU1FPCR); }
	void TearDown() override
	{
		FPControlRegister::SetCurrent(saved_fpcr);
		EmuConfig.Speedhacks.vuFlagHack = saved_flag_hack;
	}

	void Use(Entry entry, ReadFirst first, bool flagHack = false)
	{
		EmuConfig.Speedhacks.vuFlagHack = flagHack;
		program = Build(entry, first);
		h.LoadProgram(program.pairs);
		RecompilerTestEnvironment::ResetVuBlockCache(1);
	}

	static VURegs& Vu() { return vuRegs[1]; }

	u32 Random() { return rng(); }
	u32 Below(u32 n) { return rng() % n; }

	float RandomFloat(int minExp, int maxExp)
	{
		const u32 exp = 127 + minExp + Below(maxExp - minExp + 1);
		return std::bit_cast<float>((Random() & 0x807FFFFF) | exp << 23);
	}

	// A word that is as likely to be a special one as not.
	u32 AnyWord()
	{
		static constexpr u32 kSpecial[] = {0, 0x80000000, 1, 0x807FFFFF, 0x00800000, 0x7F7FFFFF, 0xFF7FFFFF, 0x7F800000,
			0xFF800000, 0x7FFFFFFF, 0xFFFFFFFF, 0x7F800001, 0xFFA00000, 0x3F800000, 0x7E800000, 0x00FFFFFF};
		return (Random() & 1) ? kSpecial[Below(std::size(kSpecial))] : Random();
	}

	void SetVf(u32 reg, u32 x, u32 y, u32 z, u32 w)
	{
		Vu().VF[reg].UL[0] = x, Vu().VF[reg].UL[1] = y, Vu().VF[reg].UL[2] = z, Vu().VF[reg].UL[3] = w;
	}
	void SetVf(u32 reg, float x, float y, float z, float w)
	{
		SetVf(reg, std::bit_cast<u32>(x), std::bit_cast<u32>(y), std::bit_cast<u32>(z), std::bit_cast<u32>(w));
	}

	// Registers and memory of an ordinary draw: a perspective matrix, small integers.
	void SeedOrdinary()
	{
		VuSnapshot::ZeroGlobals(1);
		for (u32 r = 1; r < 32; r++)
			SetVf(r, RandomFloat(-8, 8), RandomFloat(-8, 8), RandomFloat(-8, 8), RandomFloat(-8, 8));
		for (u32 q = 0; q < kMemQwords; q++)
		{
			u32 words[4];
			for (u32& w : words)
				w = static_cast<u32>(static_cast<s32>(Random()) >> 16);
			std::memcpy(Vu().Mem + q * 16, words, 16);
		}
		for (u32 lane = 0; lane < 4; lane++)
			Vu().ACC.F[lane] = RandomFloat(-8, 8);
		Vu().VI[REG_Q].F = RandomFloat(-8, 8);
		Vu().pending_q = std::bit_cast<u32>(RandomFloat(-8, 8));
		Vu().VI[vi::vi15].UL = 0xffff;
	}

	// w is the integer z over 16, so a zero z divides by zero, and a few z are zero.
	void SeedZeroDivisors()
	{
		SeedOrdinary();
		Vu().VF[kLoop.matrix[0]].f.w = 0;
		Vu().VF[kLoop.matrix[1]].f.w = 0;
		Vu().VF[kLoop.matrix[2]].f.w = (Random() & 1) ? 1.0f : -1.0f;
		Vu().VF[kLoop.translate].f.w = 0;
		for (u32 q = 0; q < kMemQwords; q++)
			if (Below(3) == 0)
				std::memset(Vu().Mem + q * 16 + 8, 0, 4);
	}

	// Any words at all. An exponent of 255 in what the sums start from is refused, so those have one
	// only now and then.
	void SeedAnything()
	{
		SeedOrdinary();
		for (u32 r = 1; r < 32; r++)
			SetVf(r, AnyWord(), AnyWord(), AnyWord(), AnyWord());
		for (u32 lane = 0; lane < 4; lane++)
			Vu().ACC.UL[lane] = AnyWord();
		if (Below(8))
		{
			for (VECTOR* v : {&Vu().VF[kLoop.translate], &Vu().ACC, &Vu().VF[kLoop.pos]})
				for (u32& w : v->UL)
					if ((w & 0x7F800000) == 0x7F800000)
						w &= ~0x00800000;
		}
		for (u32 q = 0; q < kMemQwords; q++)
			for (u32 w = 0; w < 4; w++)
			{
				const u32 v = AnyWord();
				std::memcpy(Vu().Mem + q * 16 + w * 4, &v, 4);
			}
		Vu().VI[REG_Q].UL = AnyWord();
		Vu().pending_q = AnyWord();
	}

	void SetLoop(u32 half, u32 in, u32 out, u32 stride, u32 passes)
	{
		Vu().VI[kEntryVi].UL = program.head[half];
		Vu().VI[kLoop.viIn].UL = in;
		Vu().VI[kLoop.viOut].UL = out;
		Vu().VI[kLoop.viStride].UL = stride;
		Vu().VI[kLoop.viCount].UL = passes;
	}

	static VuSnapshot Take() { return VuSnapshot::Capture(1, {VuMemWindow{0, std::vector<u8>(kMemBytes)}}); }

	static void Dispatch(u32 cycles) { CpuMicroVU1.Execute(cycles); }
	static bool Busy() { return (vuRegs[0].VI[REG_VPU_STAT].UL & 0x100) != 0; }
	static u32 Pc() { return Vu().VI[REG_TPC].UL; }

	static void Begin(const VuSnapshot& start)
	{
		start.Restore();
		Vu().VI[REG_TPC].UL = 0;
		Vu().start_pc = 0;
		CpuMicroVU1.SetStartPC(0);
		vuRegs[0].VI[REG_VPU_STAT].UL |= 0x100;
		Vu().VI[REG_VPU_STAT].UL = vuRegs[0].VI[REG_VPU_STAT].UL;
	}

	static void Finish()
	{
		for (u32 n = 0; n < 200000 && Busy(); n++)
			Dispatch(100000);
		ASSERT_FALSE(Busy());
	}

	// Runs microVU a block at a time to the head of a pass of the loop: pass `before`, from 0.
	void StepTo(const VuSnapshot& start, u32 half, u32 before)
	{
		Begin(start);
		for (u32 n = 0; n <= before; n++)
		{
			Dispatch(1);
			ASSERT_TRUE(Busy()) << "the program ended before pass " << before;
			ASSERT_EQ(Pc(), program.head[(half + n) & 1]) << "pass " << n;
		}
	}

	static constexpr s32 kPlentyOfCycles = 3000000;

	struct Result
	{
		u32 passes = 0; // that the routine ran
		std::vector<std::string> diff;
	};

	// The lane of Q the block at the head of pass `before` reads.
	static float* QLane(Entry entry, u32 before)
	{
		return (before || entry == Entry::DivideInFlight) ? reinterpret_cast<float*>(&Vu().pending_q) : &Vu().VI[REG_Q].F;
	}

	// The two runs from `start`. `extra` makes the routine leave that many fewer passes than it means to.
	Result Compare(const VuSnapshot& start, u32 half, u32 before, Entry entry, u32 extra = 0)
	{
		Result r;
		Begin(start);
		Finish();
		const VuSnapshot whole = Take();

		StepTo(start, half, before);
		if (HasFatalFailure())
			return r;
		const VuSnapshot atEntry = Take();
		Vu().VI[kLoop.viCount].US[0] += extra;
		r.passes = FastForwardVertexLoop(Vu(), kLoop, (half + before) & 1, kPlentyOfCycles, QLane(entry, before));
		Vu().VI[kLoop.viCount].US[0] -= extra;
		if (!r.passes)
		{
			EXPECT_TRUE(DiffVu(atEntry, Take(), VuDiffMode::Strict).empty()) << "a refusal must change nothing";
		}
		Finish();
		r.diff = DiffVu(whole, Take(), VuDiffMode::PipelinePermissive, {REG_STATUS_FLAG});
		if ((whole.regs.VI[REG_STATUS_FLAG].UL ^ Vu().VI[REG_STATUS_FLAG].UL) & kStatusNow)
			r.diff.push_back("STATUS");
		return r;
	}
};

constexpr u32 kTail = vuaot::kernels::kVertexLoopTail;
constexpr u32 kMinPasses = vuaot::kernels::kVertexLoopMinPasses;

} // namespace

TEST_F(VuAotKernel, VertexLoopMatchesMicroVU)
{
	u32 ran = 0, refused = 0;
	for (u32 variant = 0; variant < 8; variant++)
	{
		const Entry entry = (variant & 1) ? Entry::NoDivide : Entry::DivideInFlight;
		Use(entry, (variant & 2) ? ReadFirst::Status : ReadFirst::Mac, (variant & 4) != 0);
		for (u32 n = 0; n < 4000; n++)
		{
			const u32 seed = n % 3;
			if (seed == 0)
				SeedOrdinary();
			else if (seed == 1)
				SeedZeroDivisors();
			else
				SeedAnything();

			// Mostly a visit's usual length, now and then up to what memory holds.
			const u32 stride = 2 + Below(4);
			const u32 longest = std::min<u32>(300, kMemQwords / stride - 4);
			const u32 passes = 1 + Below(n % 8 == 0 ? longest : 64);
			const u32 before = Below(4) ? 0 : Below(std::min(passes, 4u));
			const u32 half = Below(2);
			// In place, apart, or anywhere: ranges that wrap and that overlap in every way.
			const u32 length = passes * stride;
			const u32 where = Below(4);
			u32 in = Random() & 0xffff, out = in + Below(10 * stride) - 6 * stride;
			if (where == 0 && length + 3 * stride < kMemQwords)
			{
				out = Below(kMemQwords - length - 3 * stride);
				in = out + 3 * stride;
			}
			else if (where != 3 && 2 * length < kMemQwords)
			{
				in = Below(kMemQwords - 2 * length);
				out = in + length + Below(kMemQwords - 2 * length - in);
				if (Below(2))
					std::swap(in, out);
			}
			SetLoop(half, in, out & 0xffff, stride, passes);
			const VuSnapshot start = Take();

			const Result r = Compare(start, half, before, entry);
			if (HasFatalFailure())
				return;
			ASSERT_TRUE(r.diff.empty()) << "variant " << variant << " case " << n << ": " << r.diff.front() << "\npasses " << passes
				<< " before " << before << " half " << half << " in " << in << " out " << out << " stride " << stride << " ran " << r.passes;
			if (r.passes)
			{
				EXPECT_EQ(r.passes & 1, 0u);
				EXPECT_GE(passes - before - r.passes, kTail);
				EXPECT_LE(passes - before - r.passes, kTail + 1);
			}
			(r.passes ? ran : refused)++;
		}
	}
	EXPECT_GT(ran, 16000u);
	EXPECT_GT(refused, 4000u);
}

// The longest visit there is room for: 256 vertices of two quadwords, in one half of memory and out to the
// other.
TEST_F(VuAotKernel, VertexLoopRunsAVisitThatFillsMemory)
{
	Use(Entry::DivideInFlight, ReadFirst::Mac);
	SeedOrdinary();
	SetLoop(0, 1023, 511, 2, 256);
	const Result r = Compare(Take(), 0, 0, Entry::DivideInFlight);
	EXPECT_EQ(r.passes, 254u);
	EXPECT_TRUE(r.diff.empty()) << r.diff.front();
}

// The tail is as short as it can be. Leave the compiled loop one pass instead of two, and the code after
// the loop reads the I and D bits of STATUS from a divide older than the last but one. Everything else
// is right after one pass, whatever the numbers.
TEST_F(VuAotKernel, VertexLoopNeedsATailOfTwoPasses)
{
	constexpr u32 kDivideBits = 0x30;
	u32 wrongStatus = 0;
	for (const ReadFirst first : {ReadFirst::Mac, ReadFirst::Status})
	{
		Use(Entry::DivideInFlight, first);
		for (u32 n = 0; n < 1000; n++)
		{
			if (n & 1)
				SeedZeroDivisors();
			else
				SeedOrdinary();
			const u32 half = Below(2);
			const u32 passes = kMinPasses + 1 + 2 * Below(12); // odd: the routine leaves three
			SetLoop(half, 8, 500, 3, passes);
			const VuSnapshot start = Take();
			const Result enough = Compare(start, half, 0, Entry::DivideInFlight);
			ASSERT_EQ(passes - enough.passes, 3u);
			ASSERT_TRUE(enough.diff.empty()) << enough.diff.front();

			Result one = Compare(start, half, 0, Entry::DivideInFlight, /*extra=*/1);
			ASSERT_EQ(passes - one.passes, 1u);
			wrongStatus += !one.diff.empty();
			// Take the divide bits out of what the program read, and nothing is left.
			const u32 statusVi = (first == ReadFirst::Status) ? vi::vi1 : vi::vi10;
			Begin(start);
			Finish();
			const VURegs whole = Vu();
			StepTo(start, half, 0);
			Vu().VI[kLoop.viCount].US[0] += 1;
			FastForwardVertexLoop(Vu(), kLoop, half, kPlentyOfCycles, QLane(Entry::DivideInFlight, 0));
			Vu().VI[kLoop.viCount].US[0] -= 1;
			Finish();
			for (u32 r = 0; r < 4; r++)
				ASSERT_EQ(Vu().VI[statusVi + r].UL & ~kDivideBits, whole.VI[statusVi + r].UL & ~kDivideBits);
			std::erase_if(one.diff, [&](const std::string& d) {
				for (u32 r = 0; r < 4; r++)
					if (d.starts_with("vi" + std::to_string(statusVi + r) + ":"))
						return true;
				return d == "STATUS";
			});
			ASSERT_TRUE(one.diff.empty()) << one.diff.front();
		}
	}
	EXPECT_GT(wrongStatus, 100u);
}

// A tail of two is enough: the routine leaves two when the count is even.
TEST_F(VuAotKernel, VertexLoopIsRightWithATailOfTwoPasses)
{
	for (const ReadFirst first : {ReadFirst::Mac, ReadFirst::Status})
	{
		Use(Entry::DivideInFlight, first);
		for (u32 n = 0; n < 1000; n++)
		{
			SeedZeroDivisors();
			const u32 half = Below(2);
			const u32 passes = kMinPasses + 2 * Below(12);
			SetLoop(half, 8, 500, 3, passes);
			const VuSnapshot start = Take();
			const Result r = Compare(start, half, 0, Entry::DivideInFlight);
			ASSERT_EQ(passes - r.passes, 2u);
			ASSERT_TRUE(r.diff.empty()) << r.diff.front();
		}
	}
}

// Each reason to refuse, one step to either side of its limit.
TEST_F(VuAotKernel, VertexLoopRefusals)
{
	struct Case
	{
		const char* what;
		u32 in, out, stride, passes;
		s32 cycles;
		bool runs;
	};
	static constexpr s32 kLots = kPlentyOfCycles;
	static constexpr Case kCases[] = {
		{"enough passes", 0, 512, 3, kMinPasses, kLots, true},
		{"too few passes", 0, 512, 3, kMinPasses - 1, kLots, false},
		{"a count of 0, which is 65536 passes", 0, 512, 3, 0, kLots, false},
		{"enough cycles", 0, 512, 3, 20, 200, true},
		{"too few cycles", 0, 512, 3, 20, 199, false},
		{"no cycles", 0, 512, 3, 20, -1, false},
		{"stride 2", 0, 512, 2, 20, kLots, true},
		{"stride 1", 0, 512, 1, 20, kLots, false},
		{"stride 0", 0, 512, 0, 20, kLots, false},
		{"stride -3", 512, 0, 0xfffd, 20, kLots, false},
		{"stride -32768", 512, 0, 0x8000, 20, kLots, false},
		{"input up to the end of memory", 1023 - 60, 100, 3, 20, kLots, true},
		{"input over the end of memory", 1024 - 60, 100, 3, 20, kLots, false},
		{"output up to the end of memory", 100, 1023 - 60, 3, 20, kLots, true},
		{"output over the end of memory", 100, 1024 - 60, 3, 20, kLots, false},
		{"addresses above VU1 memory", 0x4000, 0x8200, 3, 20, kLots, true},
		{"output right after input", 100, 160, 3, 20, kLots, true},
		{"output one into input", 100, 159, 3, 20, kLots, false},
		{"output right before input", 160, 100, 3, 20, kLots, true},
		{"in place, output three vertices behind", 109, 100, 3, 20, kLots, true},
		{"output less than three vertices behind", 108, 100, 3, 20, kLots, false},
		{"output on the vertex being loaded", 100, 100, 3, 20, kLots, false},
	};
	Use(Entry::DivideInFlight, ReadFirst::Mac);
	const auto run = [&](s32 cycles) {
		const VuSnapshot before = Take();
		const u32 passes = FastForwardVertexLoop(Vu(), kLoop, 0, cycles, QLane(Entry::DivideInFlight, 0));
		if (!passes)
			EXPECT_TRUE(DiffVu(before, Take(), VuDiffMode::Strict).empty()) << "a refusal must change nothing";
		return passes != 0;
	};
	for (const Case& c : kCases)
	{
		SeedOrdinary();
		SetLoop(0, c.in, c.out, c.stride, c.passes);
		EXPECT_EQ(run(c.cycles), c.runs) << c.what;
		// The upper half of a VI is not part of the register.
		SeedOrdinary();
		SetLoop(0, c.in | 0x10000, c.out | 0x30000, c.stride | 0x50000, c.passes | 0x70000);
		EXPECT_EQ(run(c.cycles), c.runs) << c.what << ", junk above the VIs";
	}

	// A number the sums start from that is not finite.
	for (u32 lane = 0; lane < 4; lane++)
		for (const u32 word : {0x7F7FFFFFu, 0x7F800000u, 0xFF800000u, 0x7FFFFFFFu, 0xFFFFFFFFu, 0x7F800001u})
			for (u32 where = 0; where < 3; where++)
			{
				SeedOrdinary();
				SetLoop(0, 0, 512, 3, 20);
				VECTOR& v = where == 0 ? Vu().VF[kLoop.translate] : where == 1 ? Vu().ACC : Vu().VF[kLoop.pos];
				v.UL[lane] = word;
				const bool runs = word == 0x7F7FFFFF || (where == 2 && lane == 3); // the position's w is not used
				EXPECT_EQ(run(kLots), runs) << std::hex << word << " in lane " << lane << " of " << where;
			}
}

} // namespace recompiler_tests
