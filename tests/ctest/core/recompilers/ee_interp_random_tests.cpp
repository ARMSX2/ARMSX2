// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Random programs in the EE cached interpreter against the step interpreter: every kind of op, the pairs and runs that it
// joins into one, branches and calls with every kind of delay slot, exceptions, stores into the code that runs, and
// transfers to and from a VU0 program that runs beside them.

#include "harness/EeInterpTestHarness.h"
#include "harness/VuInterpTestHarness.h"

#include "Config.h"
#include "EECycleRate.h"
#include "Memory.h"
#include "R5900.h"
#include "VUmicro.h"
#include "common/FPControl.h"
#include "common/ScopedGuard.h"
#include "no-jit-improvements.h"
#include "vtlb.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <iterator>
#include <memory>
#include <random>
#include <vector>

using namespace recompiler_tests;
using namespace mips;
using namespace mips::ee;

namespace {

// The registers that stay what they are for. Random ops write only the others.
constexpr u32 kConfigReg = reg::at;   // a Config with dual issue on
constexpr u32 kData = reg::a0;        // kDataAddr
constexpr u32 kEdge = reg::a1;        // kEdgeAddr
constexpr u32 kNoPage = reg::a2;      // kUnmapped
constexpr u32 kPointers = reg::a3;    // kPointerAddr
constexpr u32 kLeaf = reg::s0;        // s0 to s3: the four leaf functions, which trade places after each lap
constexpr u32 kTimer = reg::s4;       // kRcnt0
constexpr u32 kCode = reg::s5;        // the start of the program
constexpr u32 kPatches = reg::s6;     // kPatchAddr
constexpr u32 kLink = reg::s7;        // where a leaf returns to
constexpr u32 kExceptions = reg::sp;  // a sum over EPC, Cause and Count at each exception
constexpr u32 kLaps = 30;             // s8: laps left
constexpr u32 kExit = reg::gp;        // kParkingPc
constexpr u32 kFree[] = {reg::v0, reg::v1, reg::t0, reg::t1, reg::t2, reg::t3, reg::t4, reg::t5, reg::t6, reg::t7, reg::t8, reg::t9};

constexpr u32 kDataAddr = kScratch + 0x100;     // random bytes on both sides
constexpr u32 kPointerAddr = kScratch + 0x400;  // each word points here, so a load into the base changes nothing
constexpr u32 kPatchAddr = kScratch + 0x500;    // op words that the program stores over its own
constexpr u32 kPatchCount = 16;
constexpr u32 kEdgeAddr = kScratch + 0x1000;    // the start of a page that is sometimes mapped elsewhere

const std::vector<u32> kHandler = {
	MFC0(reg::k0, kCp0Epc),
	ADDU(kExceptions, kExceptions, reg::k0),
	MFC0(reg::k1, kCp0Count),
	ADDU(kExceptions, kExceptions, reg::k1),
	MFC0(reg::k1, kCp0Cause),
	ADDU(kExceptions, kExceptions, reg::k1),
	SRA(reg::k1, reg::k1, 31), // all ones for an exception in a delay slot, where EPC is the branch
	ANDI(reg::k1, reg::k1, 4),
	ADDIU(reg::k0, reg::k0, 4),
	ADDU(reg::k0, reg::k0, reg::k1),
	MTC0(reg::k0, kCp0Epc),
	ERET,
};

class RandomProgram
{
public:
	explicit RandomProgram(u32 seed)
		: m_rng(seed)
	{
		m_entry = kProgPc + 4 * Below(0x500); // some cross a page edge
		for (u32 n = 0; n < 50; ++n)
			AddItem();
		const u32 body_end = Here();
		for (u32 i = 0; i < 4; ++i)
			words.push_back(OR(i ? kLeaf + i - 1 : u32{reg::v0}, kLeaf + i, reg::zero));
		words.push_back(OR(kLeaf + 3, reg::v0, reg::zero));
		words.push_back(ADDIU(kLaps, kLaps, -1));
		words.push_back(BGTZ(kLaps, Off(Here(), 0)));
		words.push_back(PlainOp());
		// The handler may skip two words, so a NOP stands before each exit.
		words.insert(words.end(), {NOP, JR(kExit), NOP});
		for (u32& leaf : leaves)
		{
			leaf = AddressOf(Here());
			for (u32 n = Below(4); n; --n)
				AddPlain();
			words.push_back(JR(kLink));
			AddPlain();
		}
		words.insert(words.end(), {NOP, JR(kExit), NOP}); // for an exception in the delay slot of the last leaf

		m_items.push_back(body_end);
		for (const u32 at : m_branches)
		{
			const auto next = std::upper_bound(m_items.begin(), m_items.end(), at + 1);
			const u32 target = *std::min(next + Below(4), m_items.end() - 1);
			words[at] |= static_cast<u16>(Off(at, target));
		}
		for (const u32 at : m_calls)
			words[at] = JAL(leaves[Below(4)]);
		for (const u32 at : m_patches)
			words[at] |= m_plain[Below(static_cast<u32>(m_plain.size()))] * 4;
		for (u32& patch : patches)
			patch = PlainOp();
	}

	u32 Below(u32 n) { return static_cast<u32>(m_rng() % n); }
	u32 Random() { return static_cast<u32>(m_rng()); }
	u32 Entry() const { return m_entry; }

	// Zeros, denormals, ones, the ends of the range, few mantissa bits, and numbers near enough to each other to cancel.
	u32 Float()
	{
		static constexpr u32 edges[] = {0x00000000u, 0x00000001u, 0x00800000u, 0x00800003u, 0x0C7FFFFFu, 0x0C800000u, 0x33800000u,
			0x33800001u, 0x3F800000u, 0x3F800001u, 0x3F8002AAu, 0x3FC00555u, 0x73800000u, 0x7EFFFFFFu, 0x7F7FFFFFu, 0x7F800000u,
			0x7FFFFFFFu};
		const u32 sign = Random() & 0x80000000u;
		switch (Below(4))
		{
			case 0: return sign | edges[Below(std::size(edges))];
			case 1: return sign | Random() >> 1;
			case 2: return sign | (0x3F000000u + (Below(4) << 23)) | (1u << Below(23)) | Below(8);
			default: return sign | (0x3C000000u + (Random() & 0x07FFFFFFu));
		}
	}

	// A register value: anything, a small number, or an end of the signed range.
	u64 Integer()
	{
		switch (Below(4))
		{
			case 0: return static_cast<u64>(static_cast<s64>(Below(9)) - 4);
			case 1: return static_cast<u64>(static_cast<s64>(static_cast<s32>(0x80000000u - Below(2))));
			case 2: return static_cast<u64>(static_cast<s64>(static_cast<s32>(Random())));
			default: return static_cast<u64>(Random()) << 32 | Random();
		}
	}

	// A pair for VU0 on vf1 to vf3, where each result often waits for the one before it.
	vu::VuOp VuPair()
	{
		const u32 fd = 1 + Below(3), fs = Below(4), ft = Below(4);
		const u32 upper = Below(3) ? vu::VMADD_U(vu::mask::xyzw, fd, fs, ft) : vu::VSUB_U(vu::mask::x, fd, fs, ft);
		return {Below(3) ? vu::NopPair().lower : vu::VMOVE_L(vu::mask::xyzw, 1 + Below(3), Below(4)), Below(2) ? vu::VNOP_U() : upper};
	}

	std::vector<u32> words;
	u32 leaves[4];
	u32 patches[kPatchCount];

private:
	template <size_t N>
	u32 Pick(const u32 (&list)[N])
	{
		return list[Below(N)];
	}

	// One of the bits set in `mask`.
	u32 PickBit(u32 mask)
	{
		for (;;)
		{
			const u32 bit = Below(32);
			if (mask & (1u << bit))
				return bit;
		}
	}

	u32 Here() const { return static_cast<u32>(words.size()); }
	u32 AddressOf(u32 index) const { return m_entry + index * 4; }
	u32 Source() { return Below(4) ? Pick(kFree) : Below(32); }
	u32 Target() { return Below(12) ? Pick(kFree) : u32{reg::zero}; }

	u32 FpuOp()
	{
		static constexpr u32 functs[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x16, 0x18, 0x19, 0x1A, 0x1C, 0x1D, 0x1E, 0x1F,
			0x24, 0x28, 0x29, 0x30, 0x32, 0x34, 0x36};
		const u32 fs = Below(8), ft = Below(8), fd = Below(8);
		switch (Below(12))
		{
			case 0: return MFC1(Target(), fs);
			case 1: return MTC1(Source(), fs);
			case 2: return CFC1(Target(), 31);
			case 3: return CVT_S_W(fd, fs);
			default: return (0x11u << 26) | (0x10u << 21) | (ft << 16) | (fs << 11) | (fd << 6) | Pick(functs);
		}
	}

	u32 MmiOp()
	{
		static constexpr u32 functs[] = {0x00, 0x01, 0x04, 0x10, 0x11, 0x12, 0x13, 0x18, 0x19, 0x1A, 0x1B, 0x20, 0x21, 0x30, 0x34, 0x36,
			0x37, 0x3C, 0x3E, 0x3F};
		static constexpr struct
		{
			u32 funct, subs; // a bit for each value of sa that is an op
		} groups[] = {{0x08, 0xCFFF07FFu}, {0x28, 0x0F7704FEu}, {0x09, 0xFC3F771Du}, {0x29, 0x4C0C7709u}};
		const u32 regs = (0x1Cu << 26) | (Source() << 21) | (Source() << 16) | (Target() << 11);
		if (Below(3))
		{
			const auto& group = groups[Below(4)];
			return regs | (PickBit(group.subs) << 6) | group.funct;
		}
		const u32 funct = Pick(functs);
		return regs | (Below(funct == 0x30 ? 5 : 32) << 6) | funct;
	}

	u32 IntegerOp()
	{
		static constexpr u32 functs[] = {0x00, 0x02, 0x03, 0x04, 0x06, 0x07, 0x0A, 0x0B, 0x0F, 0x10, 0x11, 0x12, 0x13, 0x14, 0x16, 0x17,
			0x18, 0x19, 0x1A, 0x1B, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2F, 0x38,
			0x3A, 0x3B, 0x3C, 0x3E, 0x3F};
		static constexpr u32 immediates[] = {0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x18, 0x19};
		if (Below(3))
			return (Source() << 21) | (Source() << 16) | (Target() << 11) | (Below(32) << 6) | Pick(functs);
		return IType(Pick(immediates), Source(), Target(), static_cast<u16>(Below(2) ? Random() : Below(5) - 2));
	}

	// The ops that a run of one base is made of. Bit 6: into or from an FPU register.
	u32 MemoryOp(bool loads_only)
	{
		static constexpr u32 ops[] = {0x23, 0x37, 0x1E, 0x71, 0x2B, 0x3F, 0x1F, 0x79, 0x20, 0x21, 0x24, 0x25, 0x27, 0x28, 0x29, 0x22,
			0x26, 0x1A, 0x1B, 0x2A, 0x2E, 0x2C, 0x2D};
		return loads_only ? ops[Below(4)] : Below(2) ? ops[Below(8)] : Pick(ops);
	}

	u32 Access(u32 op, u32 base, u32 rt, s32 offset)
	{
		return IType(op & 0x3Fu, base, (op & 0x40u) ? rt & 7u : rt, static_cast<u16>(offset));
	}

	bool IsLoad(u32 op) const { return op != 0x79 && !(op >= 0x28 && op <= 0x2E) && op != 0x3F && op != 0x1F; }

	u32 SimpleAccess(u32 base)
	{
		const u32 op = MemoryOp(false);
		const s32 offset = base == kEdge ? static_cast<s32>(Below(0x40)) - 0x20 : static_cast<s32>(Below(0x200)) - 0x100;
		return Access(op, base, IsLoad(op) ? Target() : Source(), Below(20) ? (offset & -16) | static_cast<s32>(Below(2) * 8) : offset);
	}

	u32 Cop2Transfer()
	{
		const s16 offset = static_cast<s16>(static_cast<s32>(Below(0x20)) * 16 - 0x100);
		switch (Below(9))
		{
			case 0: return LQC2(Below(4), kData, offset);
			case 1: return SQC2(Below(4), kData, offset);
			case 2: return QMFC2(Target(), Below(4));
			case 3: return QMTC2(Source(), Below(4));
			case 4: return CFC2(Target(), Below(4));
			case 5: return QMFC2_I(Target(), Below(4));
			case 6: return VCALLMS(0);
			case 7: return Below(2) ? CFC2(Target(), REG_STATUS_FLAG + Below(3)) : CTC2(Source(), REG_STATUS_FLAG);
			default: return CTC2(Source(), Below(4));
		}
	}

	u32 Throwing()
	{
		switch (Below(4))
		{
			case 0: return BREAK;
			case 1: return (Source() << 21) | (Source() << 16) | 0x34u; // TEQ
			default: return SimpleAccess(kNoPage);
		}
	}

	// An op that can stand anywhere and be stored over any other: no branch, and no write to a register with a purpose.
	u32 PlainOp()
	{
		switch (Below(16))
		{
			case 0:
			case 1: return SimpleAccess(kData);
			case 2: return SimpleAccess(kEdge);
			case 3: return Cop2Transfer();
			case 4: return Below(3) ? NOP : MFC0(Target(), kCp0Count);
			case 5:
			case 6:
			case 7: return FpuOp();
			case 8:
			case 9:
			case 10: return MmiOp();
			default: return IntegerOp();
		}
	}

	void AddPlain()
	{
		m_plain.push_back(Here());
		words.push_back(PlainOp());
	}

	void AddDelaySlot()
	{
		if (Below(8))
			AddPlain();
		else
			words.push_back(Throwing());
	}

	// One to six loads or stores of one width with the same base, often next to each other.
	void AddRun()
	{
		const u32 base = Below(4) ? kData : Below(2) ? kEdge : kPointers;
		const u32 op = MemoryOp(base == kPointers);
		const s32 step = Below(8) ? 16 : 8;
		s32 offset = base == kPointers ? 0 : static_cast<s32>(Below(4)) * 16 - 0x30;
		for (u32 n = 1 + Below(6); n; --n, offset += step)
		{
			const bool into_base = base == kPointers && !(op & 0x40u) && !Below(3);
			words.push_back(Access(op, base, into_base ? base : IsLoad(op) ? Target() : Source(), offset));
		}
	}

	// LDL with LDR, SDL with SDR or the 32-bit ones, in either order, mostly the two halves of one word.
	void AddUnalignedPair()
	{
		const bool load = Below(2), wide = Below(2);
		const u32 base = Below(2) ? kData : kEdge;
		const u32 rt = load ? Pick(kFree) : Source();
		const s32 at = static_cast<s32>(Below(0x20)) - 0x10;
		const u32 left = wide ? (load ? 0x1A : 0x2C) : (load ? 0x22 : 0x2A);
		const u32 right = wide ? left + 1 : left + 4;
		u32 pair[] = {Access(left, base, rt, at + (wide ? 7 : 3)), Access(right, base, Below(6) ? rt : Pick(kFree), at)};
		if (Below(2))
			std::swap(pair[0], pair[1]);
		words.insert(words.end(), std::begin(pair), std::end(pair));
	}

	void AddBranch()
	{
		static constexpr u32 ops[] = {0x04, 0x05, 0x06, 0x07, 0x14, 0x15, 0x16, 0x17};
		static constexpr u32 regimms[] = {0x00, 0x01, 0x02, 0x03, 0x10, 0x11, 0x12, 0x13};
		m_branches.push_back(Here());
		const u32 rs = Source();
		switch (Below(5))
		{
			case 0: words.push_back(IType(0x01, rs, Pick(regimms), 0)); break;
			case 1: words.push_back(IType(0x11, 0x08, Below(4), 0)); break; // BC1
			case 2: words.push_back(IType(0x12, 0x08, Below(4), 0)); break; // BC2
			default:
			{
				const u32 op = Pick(ops);
				words.push_back(IType(op, rs, (op & 2u) ? 0 : Below(2) ? rs : Source(), 0));
				break;
			}
		}
		AddDelaySlot();
	}

	void AddCall()
	{
		if (Below(2))
		{
			words.push_back(JALR(kLink, kLeaf + Below(4)));
			AddPlain();
			return;
		}
		m_calls.push_back(Here());
		words.insert(words.end(), {NOP, OR(kLink, reg::ra, reg::zero)});
	}

	void AddPatch()
	{
		const u32 word = Pick(kFree);
		words.push_back(LW(word, static_cast<s16>(Below(kPatchCount) * 4), kPatches));
		m_patches.push_back(Here());
		words.push_back(SW(word, 0, kCode));
	}

	void AddItem()
	{
		m_items.push_back(Here());
		switch (Below(25))
		{
			case 0:
			case 1:
			case 2: AddRun(); break;
			case 3: AddUnalignedPair(); break;
			case 4:
			case 5:
			case 6:
			case 7: AddBranch(); break;
			case 8: AddCall(); break;
			case 9:
				if (Below(2))
					words.push_back(Throwing());
				else
					words.insert(words.end(), {ADDIU(reg::v1, reg::zero, 0x7F), SYSCALL_()}); // a call that the BIOS does not have
				break;
			case 10: AddPatch(); break;
			case 24: // a talk with the VU0 program that it starts
				words.push_back(VCALLMS(0));
				for (u32 n = 2 + Below(8); n; --n)
					words.push_back(Below(3) ? Cop2Transfer() : IntegerOp());
				break;
			case 11:
				words.push_back(Below(3) ? LW(Target(), 0, kTimer) : MTC0(Below(2) ? kConfigReg : u32{reg::zero}, kCp0Config));
				break;
			default: AddPlain(); break;
		}
	}

	std::mt19937 m_rng;
	u32 m_entry;
	std::vector<u32> m_items, m_plain, m_branches, m_calls, m_patches;
};

} // namespace

TEST(EeInterpRandom, ProgramsMatchTheStepInterpreter)
{
	const ScopedInterpCacheEnv env;
	const ScopedVectorHandler tlb_guard(kTlbVector, kHandler);
	const ScopedVectorHandler common_guard(kCommonVector, kHandler);
	vtlb_VMapUnmap(kUnmapped, 0x1000);
	const ScopedGuard restore_map = [] { vtlb_VMap(kEdgeAddr, kEdgeAddr, 0x1000); };
	const ScopedVus vus;
	const std::array<VURegs, 2> cleared_vus = {vuRegs[0], vuRegs[1]};

	u64 specialized = 0, fused = 0, runs = 0, mmi = 0, fpu = 0, transfers = 0;
	for (u32 seed = 1; seed <= 2000 && !HasFailure(); ++seed)
	{
		SCOPED_TRACE(::testing::Message() << "program " << seed);
		RandomProgram program(seed);
		const auto below = [&program](u32 n) { return program.Below(n); };
		// The fast loads and stores in RAM need every page in its own place.
		vtlb_VMap(kEdgeAddr, seed % 4 ? kEdgeAddr : kEdgeAddr + 0x2000, 0x1000);

		static constexpr s8 rates[] = {0, 0, 0, 0, -3, -2, -1, 1, 2, 3};
		EmuConfig.Speedhacks.EECycleRate = rates[below(std::size(rates))];
		EECycleRate::SyncToConfigured();
		EmuConfig.Cpu.Recompiler.fpuFullMode = below(4) == 0;
		FPControlRegister fpcr = EmuConfig.Cpu.FPUFPCR;
		fpcr.SetRoundMode(below(2) ? FPRoundMode::ChopZero : static_cast<FPRoundMode>(below(4)));
		const FPControlRegisterBackup fpcr_guard(fpcr);

		auto regs = std::make_unique<cpuRegisters>();
		for (u32 r = 1; r < 32; ++r)
		{
			regs->GPR.r[r].UD[0] = program.Integer();
			regs->GPR.r[r].UD[1] = program.Integer();
		}
		const std::pair<u32, u32> fixed[] = {{kConfigReg, kConfigBase | kConfigDie}, {kData, kDataAddr}, {kEdge, kEdgeAddr},
			{kNoPage, kUnmapped + 0x200}, {kPointers, kPointerAddr}, {kTimer, kRcnt0}, {kCode, program.Entry()}, {kPatches, kPatchAddr},
			{kLaps, seed % 16 ? 3 : 100}, {kExit, kParkingPc}, {kLeaf, program.leaves[0]}, {kLeaf + 1, program.leaves[1]},
			{kLeaf + 2, program.leaves[2]}, {kLeaf + 3, program.leaves[3]}};
		for (const auto& [r, value] : fixed)
			regs->GPR.r[r].UD[0] = value;

		std::vector<u32> data(0x300 / 4), edge(0x100 / 4), floats(9);
		for (u32& word : data)
			word = below(2) ? program.Float() : program.Random();
		for (u32& word : edge)
			word = program.Random();
		for (u32& word : floats)
			word = program.Float();
		std::array<VURegs, 2> seeded_vus = cleared_vus;
		// Half the time VU1 runs the same program as VU0. It is also the condition of BC2, until it ends.
		seeded_vus[0].VI[REG_VPU_STAT].UL = below(2) << 8;
		for (u32 r = 1; r < 4; ++r)
		{
			for (u32& lane : seeded_vus[0].VF[r].UL)
				lane = program.Random();
			seeded_vus[0].VI[r].UL = program.Random() & 0xFFFFu;
			seeded_vus[1].VF[r] = seeded_vus[0].VF[r];
		}
		std::vector<vu::VuOp> micro(20 + below(100));
		for (vu::VuOp& pair : micro)
			pair = program.VuPair();
		micro.insert(micro.end(), {vu::EBitNopPair(), vu::NopPair()});
		LoadVuProgram(0, micro);
		LoadVuProgram(1, micro);

		std::vector<std::array<VURegs, 2>> vus_after;
		const auto keep_vus = [&]() {
			vu0CatchUp();
			vus_after.push_back({vuRegs[0], vuRegs[1]});
		};
		g_vu0MemUsesHandler = below(4) != 0; // when on, a transfer may go ahead of VU0
		RunAndCompareEvents(
			"random", program.words, 200 + below(3000), 30 + below(600), below(2) != 0,
			[&]() {
				keep_vus();
				ScopedVus::ResetInterpreters();
				std::copy(seeded_vus.begin(), seeded_vus.end(), vuRegs);
				LoadWords(program.Entry(), program.words);
				LoadWords(kScratch, data);
				LoadWords(kPointerAddr, std::vector<u32>(64, kPointerAddr));
				LoadWords(kPatchAddr, {std::begin(program.patches), std::end(program.patches)});
				LoadWords(kEdgeAddr - 0x80, edge);
				ResetTimer0();
				cpuRegs.GPR = regs->GPR;
				for (u32 f = 0; f < 8; ++f)
					fpuRegs.fpr[f].SetWord(floats[f]);
				fpuRegs.ACC.SetWord(floats[8]);
			},
			program.Entry(), {{kScratch, std::vector<u8>(0x300)}, {kEdgeAddr - 0x80, std::vector<u8>(0x100)}});
		keep_vus();
		specialized += NoJITImprovements::GetTapeSpecializedOpCountForTest();
		fused += NoJITImprovements::GetTapeFusedOpCountForTest();
		runs += NoJITImprovements::GetTapeRunOpCountForTest();
		mmi += NoJITImprovements::GetTapeMmiOpCountForTest();
		fpu += NoJITImprovements::GetTapeFpuOpCountForTest();
		transfers += NoJITImprovements::GetTapeCop2TransferOpCountForTest();
		for (u32 pass = 2; pass < 4; ++pass)
		{
			for (u32 i = 0; i < 2; ++i)
			{
				const VURegs &got = vus_after[pass][i], &want = vus_after[1][i];
				EXPECT_EQ(std::memcmp(got.VF, want.VF, sizeof(want.VF)), 0) << "VF of VU" << i << ", pass " << pass;
				EXPECT_EQ(std::memcmp(got.VI, want.VI, sizeof(want.VI)), 0) << "VI of VU" << i << ", pass " << pass;
			}
		}
	}
	for (const u64 count : {specialized, fused, runs, mmi, fpu, transfers})
		EXPECT_GT(count, 0u) << "a kind of fast op never ran";
}
