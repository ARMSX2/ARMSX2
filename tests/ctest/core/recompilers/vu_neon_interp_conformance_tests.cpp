// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// The VU interpreters' ops against a model that works out one lane at a time with EeFpuModel and VUflags, bit for bit. The
// result may not depend on how the host rounds.

#include "harness/RecompilerTestEnvironment.h"
#include "harness/VuEncode.h"

#include "Config.h"
#include "EeFpuModel.h"
#include "VU.h"
#include "VUflags.h"
#include "VUmicro.h"
#include "VUops.h"
#include "common/FPControl.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <random>
#include <vector>

#include "autocases_vuflow.h"
#include "autocases_vusat.h"

namespace recompiler_tests {

using namespace vu;

namespace {

constexpr u32 kFs = 1;
constexpr u32 kFt = 2;
constexpr u32 kFd = 4;

using Quad = std::array<u32, 4>;
constexpr Quad kOld = {0xDEADBEEFu, 0xDEADBEEEu, 0xDEADBEEDu, 0xDEADBEECu}; // in the destination before an op

// The mask of an op has x in its highest bit.
constexpr bool IsLaneInMask(u32 xyzw, int lane)
{
	return ((xyzw >> (3 - lane)) & 1u) != 0;
}

Quad Merge(u32 xyzw, const Quad& result, const Quad& old)
{
	Quad out;
	for (int i = 0; i < 4; ++i)
		out[i] = IsLaneInMask(xyzw, i) ? result[i] : old[i];
	return out;
}

void Set(VECTOR& reg, const Quad& value)
{
	std::memcpy(reg.UL, value.data(), sizeof(reg.UL));
}

void ExpectLanes(const u32 (&got)[4], const Quad& want, const char* what)
{
	for (int i = 0; i < 4; ++i)
		EXPECT_EQ(got[i], want[i]) << what << ", lane " << i;
}

u32 RefFpMax(u32 a, u32 b)
{
	return (static_cast<s32>(a) < 0 && static_cast<s32>(b) < 0) ? std::min<s32>(a, b) : std::max<s32>(a, b);
}

u32 RefFpMin(u32 a, u32 b)
{
	return (static_cast<s32>(a) < 0 && static_cast<s32>(b) < 0) ? std::max<s32>(a, b) : std::min<s32>(a, b);
}

template <u32 Offset>
__noinline u32 RefFloatToInt(u32 uvalue)
{
	const volatile u32 v = uvalue;
	float fvalue = std::bit_cast<float>(static_cast<u32>(v));
	if constexpr (Offset != 0)
		fvalue *= std::bit_cast<float>(0x3f800000u + (Offset << 23));
	const u32 bits = std::bit_cast<u32>(fvalue);
	if ((bits & 0x7f800000u) >= 0x4f000000u)
		return (bits & 0x80000000u) ? 0x80000000u : 0x7fffffffu;
	return static_cast<u32>(static_cast<s32>(fvalue));
}

template <u32 Offset>
__noinline u32 RefIntToFloat(u32 uvalue)
{
	const volatile u32 v = uvalue;
	float fvalue = static_cast<float>(static_cast<s32>(static_cast<u32>(v)));
	if constexpr (Offset != 0)
		fvalue *= std::bit_cast<float>(0x3f800000u - (Offset << 23));
	return std::bit_cast<u32>(fvalue);
}

u32 RefClip(u32 prev_clip, const Quad& fs, u32 ft_w)
{
	s32 value = static_cast<s32>(ft_w);
	value = (value & 0x7f800000) ? (value & 0x7fffffff) : 0x007fffff;
	u32 clip = prev_clip << 6;
	if (static_cast<s32>(fs[0] ^ 0x00000000u) > value) clip |= 0x01u;
	if (static_cast<s32>(fs[0] ^ 0x80000000u) > value) clip |= 0x02u;
	if (static_cast<s32>(fs[1] ^ 0x00000000u) > value) clip |= 0x04u;
	if (static_cast<s32>(fs[1] ^ 0x80000000u) > value) clip |= 0x08u;
	if (static_cast<s32>(fs[2] ^ 0x00000000u) > value) clip |= 0x10u;
	if (static_cast<s32>(fs[2] ^ 0x80000000u) > value) clip |= 0x20u;
	return clip & 0xFFFFFFu;
}

u32 RefProductSticky(const EeFpuModel::Result& s)
{
	const u32 sign = (s.bits >> 30) & 0x2u;
	if (s.overflow)
		return sign | 0x8u;
	if (s.underflow)
		return sign | 0x5u;
	return sign | ((s.bits & 0x7FFFFFFFu) == 0 ? 0x1u : 0u);
}

struct FmacResult
{
	Quad dst;
	u32 macflag;
	u32 statusflag;
};

void ResetVuRegs(VURegs& vu, u32 init_mac, u32 init_stat)
{
	u8* live_mem = vu.Mem;
	u8* live_micro = vu.Micro;
	const uint live_idx = vu.idx;
	std::memset(&vu, 0, sizeof(VURegs));
	vu.Mem = live_mem;
	vu.Micro = live_micro;
	vu.idx = live_idx;
	vu.VF[0].i = {0u, 0u, 0u, 0x3F800000u};
	vu.macflag = init_mac;
	vu.statusflag = init_stat;
}

void ExecUpper(VURegs& vu, u32 word)
{
	vu.code = word;
	if (&vu == &VU0)
		VU0_UPPER_OPCODE[word & 0x3Fu]();
	else
		VU1_UPPER_OPCODE[word & 0x3Fu]();
}

void ExecLower(VURegs& vu, u32 word)
{
	vu.code = word;
	if (&vu == &VU0)
		VU0_LOWER_OPCODE[word >> 25]();
	else
		VU1_LOWER_OPCODE[word >> 25]();
}

enum class FmacOp
{
	Add,
	Sub,
	Mul,
	Madd,
	Msub,
	OpMula,
	OpMsub,
};

// Which part of ft an op takes, or I or Q instead.
enum class Operand
{
	X,
	Y,
	Z,
	W,
	All,
	IorQ,
};

enum class Dest
{
	Fd,
	Acc,
	Vf0,
};

struct FmacForm
{
	const char* name;
	FmacOp op;
	u32 word; // without its mask
	Operand operand = Operand::All;
	Dest dest = Dest::Fd;
};

struct FmacInput
{
	Quad acc;
	Quad fs;
	Quad ft;
	u32 xyzw = 0xFu;
	u32 mac = 0;
	u32 status = 0;
	u32 i_and_q = 0;
};

FmacResult RefFmac(const FmacForm& form, const FmacInput& in)
{
	VURegs ref_vu{};
	ref_vu.macflag = in.mac;
	ref_vu.statusflag = in.status;

	Quad a_in = in.fs;
	Quad b_in = in.ft;
	if (form.op == FmacOp::OpMula || form.op == FmacOp::OpMsub)
	{
		a_in = {in.fs[1], in.fs[2], in.fs[0], in.fs[3]};
		b_in = {in.ft[2], in.ft[0], in.ft[1], in.i_and_q};
	}
	else if (form.operand != Operand::All)
	{
		b_in.fill(form.operand == Operand::IorQ ? in.i_and_q : in.ft[static_cast<u32>(form.operand)]);
	}

	FmacResult out{};
	out.dst = form.dest == Dest::Acc ? in.acc : kOld;

	u32 sticky = 0;
	auto update_lane = [&](int lane, u32 bits, bool ov, bool uf) -> u32 {
		switch (lane)
		{
			case 0: return VU_MACx_UPDATE(&ref_vu, bits, ov, uf);
			case 1: return VU_MACy_UPDATE(&ref_vu, bits, ov, uf);
			case 2: return VU_MACz_UPDATE(&ref_vu, bits, ov, uf);
			default: return VU_MACw_UPDATE(&ref_vu, bits, ov, uf);
		}
	};
	auto clear_lane = [&](int lane) {
		switch (lane)
		{
			case 0: VU_MACx_CLEAR(&ref_vu); break;
			case 1: VU_MACy_CLEAR(&ref_vu); break;
			case 2: VU_MACz_CLEAR(&ref_vu); break;
			default: VU_MACw_CLEAR(&ref_vu); break;
		}
	};

	for (int lane = 0; lane < 4; ++lane)
	{
		if (!IsLaneInMask(in.xyzw, lane))
		{
			clear_lane(lane);
			continue;
		}

		EeFpuModel::Result r{};
		u32 mul_sticky = 0;
		switch (form.op)
		{
			case FmacOp::Add:
				r = EeFpuModel::AddSub(a_in[lane], b_in[lane], false);
				break;
			case FmacOp::Sub:
				r = EeFpuModel::AddSub(a_in[lane], b_in[lane], true);
				break;
			case FmacOp::Mul:
			case FmacOp::OpMula:
				r = EeFpuModel::Mul(a_in[lane], b_in[lane]);
				break;
			case FmacOp::Madd:
			{
				const EeFpuModel::Accumulate a = EeFpuModel::MulAccumulate(in.acc[lane], a_in[lane], b_in[lane], false);
				r = a.result;
				mul_sticky = RefProductSticky(a.product);
				break;
			}
			case FmacOp::Msub:
			case FmacOp::OpMsub:
			{
				const EeFpuModel::Accumulate a = EeFpuModel::MulAccumulate(in.acc[lane], a_in[lane], b_in[lane], true);
				r = a.result;
				mul_sticky = RefProductSticky(a.product);
				break;
			}
		}
		out.dst[lane] = update_lane(lane, r.bits, r.overflow, r.underflow);
		sticky |= mul_sticky;
	}
	VU_STAT_UPDATE(&ref_vu, sticky);
	out.macflag = ref_vu.macflag;
	out.statusflag = ref_vu.statusflag;
	return out;
}

void CheckFmac(VURegs& vu, const FmacForm& form, const FmacInput& in, const char* what)
{
	SCOPED_TRACE(::testing::Message() << form.name << ", " << what << ", mask " << in.xyzw);
	const FmacResult want = RefFmac(form, in);

	ResetVuRegs(vu, in.mac, in.status);
	Set(vu.ACC, in.acc);
	Set(vu.VF[kFs], in.fs);
	Set(vu.VF[kFt], in.ft);
	Set(vu.VF[kFd], kOld);
	vu.VI[REG_I].UL = in.i_and_q;
	vu.VI[REG_Q].UL = in.i_and_q;
	ExecUpper(vu, form.word | (in.xyzw << 21));

	switch (form.dest)
	{
		case Dest::Fd: ExpectLanes(vu.VF[kFd].UL, want.dst, "fd"); break;
		case Dest::Acc: ExpectLanes(vu.ACC.UL, want.dst, "ACC"); break;
		case Dest::Vf0: ExpectLanes(vu.VF[0].UL, {0u, 0u, 0u, 0x3F800000u}, "vf0"); break;
	}
	EXPECT_EQ(vu.macflag, want.macflag) << "macflag";
	EXPECT_EQ(vu.statusflag, want.statusflag) << "statusflag";
}

constexpr FmacForm kAdd = {"ADD", FmacOp::Add, VADD_U(0, kFd, kFs, kFt)};
constexpr FmacForm kSub = {"SUB", FmacOp::Sub, VSUB_U(0, kFd, kFs, kFt)};
constexpr FmacForm kMul = {"MUL", FmacOp::Mul, VMUL_U(0, kFd, kFs, kFt)};
constexpr FmacForm kMadd = {"MADD", FmacOp::Madd, VMADD_U(0, kFd, kFs, kFt)};
constexpr FmacForm kMsub = {"MSUB", FmacOp::Msub, VMSUB_U(0, kFd, kFs, kFt)};
constexpr FmacForm kMulx = {"MULx", FmacOp::Mul, VMULx_U(0, kFd, kFs, kFt), Operand::X};
constexpr FmacForm kMaddx = {"MADDx", FmacOp::Madd, VMADDx_U(0, kFd, kFs, kFt), Operand::X};
constexpr FmacForm kMsubx = {"MSUBx", FmacOp::Msub, VMSUBx_U(0, kFd, kFs, kFt), Operand::X};

constexpr FmacForm kForms[] = {
	kAdd,
	kSub,
	kMul,
	kMadd,
	kMsub,
	{"OPMULA", FmacOp::OpMula, VOPMULA_U(0, kFs, kFt), Operand::All, Dest::Acc},
	{"OPMSUB", FmacOp::OpMsub, VOPMSUB_U(0, kFd, kFs, kFt)},
	{"MADDA", FmacOp::Madd, VMADDA_U(0, kFs, kFt), Operand::All, Dest::Acc},
	{"MSUBA", FmacOp::Msub, VMSUBA_U(0, kFs, kFt), Operand::All, Dest::Acc},
	{"ADDi", FmacOp::Add, VADDi_U(0, kFd, kFs), Operand::IorQ},
	{"ADDq", FmacOp::Add, VADDq_U(0, kFd, kFs), Operand::IorQ},
	{"ADDx", FmacOp::Add, VADDx_U(0, kFd, kFs, kFt), Operand::X},
	{"ADDy", FmacOp::Add, VADDy_U(0, kFd, kFs, kFt), Operand::Y},
	{"ADDz", FmacOp::Add, VADDz_U(0, kFd, kFs, kFt), Operand::Z},
	{"ADDw", FmacOp::Add, VADDw_U(0, kFd, kFs, kFt), Operand::W},
	{"SUBi", FmacOp::Sub, VSUBi_U(0, kFd, kFs), Operand::IorQ},
	{"SUBq", FmacOp::Sub, VSUBq_U(0, kFd, kFs), Operand::IorQ},
	{"SUBx", FmacOp::Sub, VSUBx_U(0, kFd, kFs, kFt), Operand::X},
	{"SUBy", FmacOp::Sub, VSUBy_U(0, kFd, kFs, kFt), Operand::Y},
	{"SUBz", FmacOp::Sub, VSUBz_U(0, kFd, kFs, kFt), Operand::Z},
	{"SUBw", FmacOp::Sub, VSUBw_U(0, kFd, kFs, kFt), Operand::W},
	{"MULi", FmacOp::Mul, VMULi_U(0, kFd, kFs), Operand::IorQ},
	{"MULq", FmacOp::Mul, VMULq_U(0, kFd, kFs), Operand::IorQ},
	kMulx,
	{"MULy", FmacOp::Mul, VMULy_U(0, kFd, kFs, kFt), Operand::Y},
	{"MULz", FmacOp::Mul, VMULz_U(0, kFd, kFs, kFt), Operand::Z},
	{"MULw", FmacOp::Mul, VMULw_U(0, kFd, kFs, kFt), Operand::W},
	{"MADDi", FmacOp::Madd, VMADDi_U(0, kFd, kFs), Operand::IorQ},
	{"MADDq", FmacOp::Madd, VMADDq_U(0, kFd, kFs), Operand::IorQ},
	kMaddx,
	{"MADDy", FmacOp::Madd, VMADDy_U(0, kFd, kFs, kFt), Operand::Y},
	{"MADDz", FmacOp::Madd, VMADDz_U(0, kFd, kFs, kFt), Operand::Z},
	{"MADDw", FmacOp::Madd, VMADDw_U(0, kFd, kFs, kFt), Operand::W},
	{"MSUBi", FmacOp::Msub, VMSUBi_U(0, kFd, kFs), Operand::IorQ},
	{"MSUBq", FmacOp::Msub, VMSUBq_U(0, kFd, kFs), Operand::IorQ},
	kMsubx,
	{"MSUBy", FmacOp::Msub, VMSUBy_U(0, kFd, kFs, kFt), Operand::Y},
	{"MSUBz", FmacOp::Msub, VMSUBz_U(0, kFd, kFs, kFt), Operand::Z},
	{"MSUBw", FmacOp::Msub, VMSUBw_U(0, kFd, kFs, kFt), Operand::W},
	{"ADDA", FmacOp::Add, VADDA_U(0, kFs, kFt), Operand::All, Dest::Acc},
	{"ADDAx", FmacOp::Add, VADDAx_U(0, kFs, kFt), Operand::X, Dest::Acc},
	{"SUBA", FmacOp::Sub, VSUBA_U(0, kFs, kFt), Operand::All, Dest::Acc},
	{"SUBAy", FmacOp::Sub, VSUBAy_U(0, kFs, kFt), Operand::Y, Dest::Acc},
	{"MULA", FmacOp::Mul, VMULA_U(0, kFs, kFt), Operand::All, Dest::Acc},
	{"MULAx", FmacOp::Mul, VMULAx_U(0, kFs, kFt), Operand::X, Dest::Acc},
	{"MULAi", FmacOp::Mul, VMULAi_U(0, kFs), Operand::IorQ, Dest::Acc},
	{"MULAq", FmacOp::Mul, VMULAq_U(0, kFs), Operand::IorQ, Dest::Acc},
	{"MADDAx", FmacOp::Madd, VMADDAx_U(0, kFs, kFt), Operand::X, Dest::Acc},
	{"MSUBAz", FmacOp::Msub, VMSUBAz_U(0, kFs, kFt), Operand::Z, Dest::Acc},
	// Into vf0, which keeps its value while the flags change.
	{"ADD vf0", FmacOp::Add, VADD_U(0, 0, kFs, kFt), Operand::All, Dest::Vf0},
	{"MUL vf0", FmacOp::Mul, VMUL_U(0, 0, kFs, kFt), Operand::All, Dest::Vf0},
	{"MADD vf0", FmacOp::Madd, VMADD_U(0, 0, kFs, kFt), Operand::All, Dest::Vf0},
};

void CheckMaxOrMini(VURegs& vu, bool is_max, const Quad& fs, const Quad& ft, u32 xyzw, const char* what)
{
	Quad want;
	for (int i = 0; i < 4; ++i)
		want[i] = is_max ? RefFpMax(fs[i], ft[i]) : RefFpMin(fs[i], ft[i]);
	ResetVuRegs(vu, 0xAAAAu, 0x0555u);
	Set(vu.VF[kFs], fs);
	Set(vu.VF[kFt], ft);
	Set(vu.VF[kFd], kOld);
	ExecUpper(vu, (is_max ? VMAX_U(0, kFd, kFs, kFt) : VMINI_U(0, kFd, kFs, kFt)) | (xyzw << 21));
	ExpectLanes(vu.VF[kFd].UL, Merge(xyzw, want, kOld), what);
}

void CheckClip(VURegs& vu, u32 prev_clip, const Quad& fs, const Quad& ft)
{
	ResetVuRegs(vu, 0, 0);
	vu.clipflag = prev_clip;
	Set(vu.VF[kFs], fs);
	Set(vu.VF[kFt], ft);
	ExecUpper(vu, VCLIP_U(kFs, kFt));
	EXPECT_EQ(vu.clipflag, RefClip(prev_clip, fs, ft[3])) << "CLIP";
}

struct Conversion
{
	const char* name;
	u32 word; // without its mask
	u32 (*ref)(u32);
};

constexpr Conversion kFtoi[] = {
	{"FTOI0", VFTOI0_U(0, kFt, kFs), &RefFloatToInt<0>},
	{"FTOI4", VFTOI4_U(0, kFt, kFs), &RefFloatToInt<4>},
	{"FTOI12", VFTOI12_U(0, kFt, kFs), &RefFloatToInt<12>},
	{"FTOI15", VFTOI15_U(0, kFt, kFs), &RefFloatToInt<15>},
};

constexpr Conversion kItof[] = {
	{"ITOF0", VITOF0_U(0, kFt, kFs), &RefIntToFloat<0>},
	{"ITOF4", VITOF4_U(0, kFt, kFs), &RefIntToFloat<4>},
	{"ITOF12", VITOF12_U(0, kFt, kFs), &RefIntToFloat<12>},
	{"ITOF15", VITOF15_U(0, kFt, kFs), &RefIntToFloat<15>},
};

void CheckConversion(VURegs& vu, const Conversion& conversion, const Quad& fs, u32 xyzw = 0xFu)
{
	Quad want;
	for (int i = 0; i < 4; ++i)
		want[i] = conversion.ref(fs[i]);
	ResetVuRegs(vu, 0, 0);
	Set(vu.VF[kFs], fs);
	Set(vu.VF[kFt], kOld);
	ExecUpper(vu, conversion.word | (xyzw << 21));
	ExpectLanes(vu.VF[kFt].UL, Merge(xyzw, want, kOld), conversion.name);
}

// Runs `check` with the host rounding to zero, as the emulated CPUs set it, and to nearest with denormals.
template <typename F>
void InBothHostModes(const F& check)
{
	{
		SCOPED_TRACE("host rounds to zero");
		const FPControlRegisterBackup fpcr(EmuConfig.Cpu.FPUFPCR);
		check();
	}
	{
		SCOPED_TRACE("host rounds to nearest");
		const ScopedFpEnv env(ScopedFpEnv::IeeeNearest);
		check();
	}
}

u32 RandomFloat(std::mt19937& rng, u32 exponent)
{
	const u32 sign = (static_cast<u32>(rng()) & 1u) << 31;
	return sign | (exponent << 23) | (static_cast<u32>(rng()) & 0x7FFFFFu);
}

} // namespace

// The operands of the hardware tests in autocases_vusat.h and autocases_vuflow.h.
TEST(VuNeonInterpConformance, HardwareTestOperandsWithEveryMask)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	const auto splat = [](u32 word) { return Quad{word, word, word, word}; };
	InBothHostModes([&] {
		for (const auto& c : console_vusat::kVuSatCases)
		{
			for (u32 xyzw = 0; xyzw < 16; ++xyzw)
			{
				const FmacInput in = {splat(c.acc), splat(c.fs), splat(c.ft), xyzw, 0x1357u, 0x0246u};
				switch (c.op)
				{
					case console_vusat::VS_MAX: CheckMaxOrMini(VU0, true, in.fs, in.ft, xyzw, c.what); break;
					case console_vusat::VS_MINI: CheckMaxOrMini(VU0, false, in.fs, in.ft, xyzw, c.what); break;
					case console_vusat::VS_ADD: CheckFmac(VU0, kAdd, in, c.what); break;
					case console_vusat::VS_SUB: CheckFmac(VU0, kSub, in, c.what); break;
					case console_vusat::VS_MUL: CheckFmac(VU0, kMul, in, c.what); break;
					case console_vusat::VS_MADD: CheckFmac(VU0, kMadd, in, c.what); break;
					case console_vusat::VS_MSUB: CheckFmac(VU0, kMsub, in, c.what); break;
					default: FAIL() << "unknown op in kVuSatCases";
				}
			}
		}
		for (const auto& c : console_vuflow::kVuFlowCases)
		{
			for (u32 xyzw = 0; xyzw < 16; ++xyzw)
			{
				const FmacInput in = {splat(c.acc), splat(c.fs), splat(c.ft), xyzw, 0x8642u, 0x0500u};
				switch (c.op)
				{
					case console_vuflow::VF_ADD: CheckFmac(VU1, kAdd, in, c.what); break;
					case console_vuflow::VF_SUB: CheckFmac(VU1, kSub, in, c.what); break;
					case console_vuflow::VF_MUL: CheckFmac(VU1, kMul, in, c.what); break;
					case console_vuflow::VF_MADD: CheckFmac(VU1, kMadd, in, c.what); break;
					case console_vuflow::VF_MSUB: CheckFmac(VU1, kMsub, in, c.what); break;
					default: FAIL() << "unknown op in kVuFlowCases";
				}
			}
		}
	});
}

TEST(VuNeonInterpConformance, AbsMovesLoadsAndStoresWithEveryMask)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	const FPControlRegisterBackup fpcr(EmuConfig.Cpu.FPUFPCR);
	const Quad src = {0x80000000u, 0xBF800000u, 0x7FFFFFFFu, 0xFFFFFFFFu};
	const Quad q0 = {0x11223344u, 0x55667788u, 0x99AABBCCu, 0xDDEEFF00u};
	const Quad q1 = {0xCAFEBABEu, 0x01020304u, 0x80000001u, 0x7FFFFFFFu};

	for (u32 xyzw = 0; xyzw < 16; ++xyzw)
	{
		SCOPED_TRACE(::testing::Message() << "mask " << xyzw);
		const u32 m = xyzw << 21;

		ResetVuRegs(VU0, 0, 0);
		Set(VU0.VF[kFs], src);
		Set(VU0.VF[kFt], kOld);
		ExecUpper(VU0, VABS_U(m, kFt, kFs));
		ExpectLanes(VU0.VF[kFt].UL, Merge(xyzw, {0u, 0x3F800000u, 0x7FFFFFFFu, 0x7FFFFFFFu}, kOld), "ABS");

		ResetVuRegs(VU1, 0, 0);
		Set(VU1.VF[kFs], src);
		Set(VU1.VF[kFt], kOld);
		ExecLower(VU1, VMOVE_L(m, kFt, kFs));
		ExpectLanes(VU1.VF[kFt].UL, Merge(xyzw, src, kOld), "MOVE");

		// Into its own source.
		ExecLower(VU1, VMR32_L(m, kFs, kFs));
		ExpectLanes(VU1.VF[kFs].UL, Merge(xyzw, {src[1], src[2], src[3], src[0]}, src), "MR32");

		const auto load = [&](u16 base, u32 word, u16 base_after, const Quad& loaded, const char* what) {
			VU1.VI[1].US[0] = base;
			Set(VU1.VF[kFt], kOld);
			ExecLower(VU1, word);
			EXPECT_EQ(VU1.VI[1].US[0], base_after) << what;
			ExpectLanes(VU1.VF[kFt].UL, Merge(xyzw, loaded, kOld), what);
		};
		std::memset(VU1.Mem, 0, VU1_MEMSIZE);
		std::memcpy(VU1.Mem + 5 * 16, q0.data(), 16);
		std::memcpy(VU1.Mem + 6 * 16, q1.data(), 16);
		load(5, VLQ_L(m, kFt, 1, 1), 5, q1, "LQ");
		load(5, VLQI_L(m, kFt, 1), 6, q0, "LQI");
		load(7, VLQD_L(m, kFt, 1), 6, q1, "LQD");

		const auto store = [&](u16 base, u32 word, u16 base_after, u32 stored_to, const char* what) {
			std::memcpy(VU1.Mem + stored_to * 16, q0.data(), 16);
			VU1.VI[2].US[0] = base;
			ExecLower(VU1, word);
			EXPECT_EQ(VU1.VI[2].US[0], base_after) << what;
			u32 got[4];
			std::memcpy(got, VU1.Mem + stored_to * 16, sizeof(got));
			ExpectLanes(got, Merge(xyzw, q1, q0), what);
		};
		Set(VU1.VF[kFs], q1);
		store(9, VSQ_L(m, kFs, 2, 1), 9, 10, "SQ");
		store(12, VSQI_L(m, kFs, 2), 13, 12, "SQI");
		store(15, VSQD_L(m, kFs, 2), 14, 14, "SQD");
	}
}

TEST(VuNeonInterpConformance, MaxAndMiniOrderSignsAndDenormals)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	const FPControlRegisterBackup fpcr(EmuConfig.Cpu.FPUFPCR);
	constexpr u32 kValues[] = {
		0x00000000u, 0x80000000u, 0x00000001u, 0x80000001u,
		0x007FFFFFu, 0x807FFFFFu, 0x00800000u, 0x80800000u,
		0x3F800000u, 0xBF800000u, 0x7F7FFFFFu, 0xFF7FFFFFu,
		0x7F800000u, 0xFF800000u, 0x7FFFFFFFu, 0xFFFFFFFFu,
	};
	for (u32 a : kValues)
	{
		for (u32 b : kValues)
		{
			ResetVuRegs(VU0, 0, 0);
			Set(VU0.VF[kFs], {a, a, a, a});
			Set(VU0.VF[kFt], {b, b, b, b});
			VU0.VI[REG_I].UL = b;
			for (const u32 word : {VMAX_U(mask::xyzw, kFd, kFs, kFt), VMAXi_U(mask::xyzw, kFd, kFs), VMAXw_U(mask::xyzw, kFd, kFs, kFt)})
			{
				ExecUpper(VU0, word);
				EXPECT_EQ(VU0.VF[kFd].UL[0], RefFpMax(a, b));
			}
			for (const u32 word : {VMINI_U(mask::xyzw, kFd, kFs, kFt), VMINIi_U(mask::xyzw, kFd, kFs), VMINIx_U(mask::xyzw, kFd, kFs, kFt)})
			{
				ExecUpper(VU0, word);
				EXPECT_EQ(VU0.VF[kFd].UL[0], RefFpMin(a, b));
			}
		}
	}
}

// Every FMAC, MAX, MINI, CLIP, FTOI and ITOF against the maths written out above.
TEST(VuNeonInterpConformance, RandomOps)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	InBothHostModes([] {
		std::mt19937 rng(0x2026A640u);
		const auto random = [&rng] { return static_cast<u32>(rng()); };
		const auto random_word = [&]() -> u32 {
			constexpr u32 kBoundaries[] = {1u, 24u, 25u, 47u, 48u, 87u, 88u, 189u, 190u, 251u, 253u, 254u};
			switch (random() % 16u)
			{
				case 0: return (random() & 1u) << 31; // zero
				case 1: return RandomFloat(rng, 0);   // denormal
				case 2: return RandomFloat(rng, 255);
				case 3: return RandomFloat(rng, kBoundaries[random() % std::size(kBoundaries)]);
				default: return RandomFloat(rng, 80u + random() % 100u);
			}
		};
		const auto random_quad = [&] { return Quad{random_word(), random_word(), random_word(), random_word()}; };
		constexpr u32 kSign = 0x80000000u;
		constexpr u32 kOne = 0x3F800000u;

		for (u32 n = 0; n < 50000 && !::testing::Test::HasFailure(); ++n)
		{
			SCOPED_TRACE(::testing::Message() << "op " << n);
			VURegs& vu = (n & 1) ? VU1 : VU0;
			FmacInput in = {random_quad(), random_quad(), random_quad(), random() & 0xFu, random() & 0xFFFFu,
				random() & 0xFFFu, random_word()};
			switch (random() % 8u)
			{
				case 0: // sums that cancel
					for (int i = 0; i < 4; ++i)
						in.ft[i] = in.fs[i] ^ (random() & kSign);
					break;
				case 1: // the multiplier rounds x * 1 and 1 * x differently
					for (u32& word : (random() & 1u) ? in.fs : in.ft)
						word = kOne | (random() & kSign);
					break;
			}
			const u32 kind = n % 12u;
			const u32 round = n / 12u;
			if (kind < 8)
				CheckFmac(vu, kForms[random() % std::size(kForms)], in, "random");
			else if (kind == 8)
				CheckMaxOrMini(vu, (round & 1u) == 0, in.fs, in.ft, in.xyzw, "MAX or MINI");
			else if (kind == 9)
				CheckClip(vu, random() & 0xFFFFFFu, in.fs, in.ft);
			else if (kind == 10)
				CheckConversion(vu, kFtoi[round & 3u], in.fs, in.xyzw);
			else
				CheckConversion(vu, kItof[round & 3u], {random(), random(), random(), random()}, in.xyzw);
		}
	});
}

// Few mantissa bits in fs leave no tail below the result or a short one, where the columns that the PS2's multiplier leaves
// out decide the last bit.
TEST(VuNeonInterpConformance, ProductsOfFewMantissaBits)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	const FPControlRegisterBackup fpcr(EmuConfig.Cpu.FPUFPCR);
	std::mt19937_64 rng(0x4F2A);
	const auto word = [&](u32 mantissaBits) {
		const u64 r = rng();
		const u32 exp = (r & 7u) ? 100u + static_cast<u32>(r >> 8) % 54u : static_cast<u32>(r >> 8) & 0xFFu;
		return static_cast<u32>(r >> 63) << 31 | exp << 23 | (static_cast<u32>(r >> 16) & (0x7FFFFFu << (23u - mantissaBits)) & 0x7FFFFFu);
	};
	for (u32 n = 0; n < 50000 && !HasFailure(); ++n)
	{
		FmacInput in{};
		for (int i = 0; i < 4; ++i)
		{
			in.acc[i] = word(23);
			in.fs[i] = word(n % 13u);
			in.ft[i] = word(23);
			// Every second time each low bit of ft alone.
			if (n & 1u)
				in.ft[i] = (in.ft[i] & 0xFF800000u) | 1u << (rng() % 23u);
		}
		for (const FmacForm& form : {kMul, kMulx, kMadd, kMaddx, kMsubx})
			CheckFmac(VU1, form, in, "few mantissa bits");
	}
}

} // namespace recompiler_tests
