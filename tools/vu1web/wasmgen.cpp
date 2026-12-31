// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Turns the blocks of a VU1 program into one WebAssembly function. Every block does what the no-JIT tape's ops do
// (VuCachedInterp.cpp); the registers and flag instances are locals, read at the entry and written at the exits.
#include "wasmgen.h"
#include "graph.h"
#include <algorithm>
#include <array>
#include <bit>
#include <string>
#include <utility>

namespace gen
{
using vuaot::BlockEnd;
using vuaot::FmacKind;
using vuaot::FtForm;
using vuaot::LOp;
using vuaot::UClass;
using vuaot::UOp;

namespace
{
enum : u32 // SIMD opcodes
{
	V_LOAD = 0, V_STORE = 11, V_CONST = 12, V_SHUFFLE = 13, I32X4_SPLAT = 17, I64X2_SPLAT = 18, I32X4_EXTRACT = 27, I32X4_REPLACE = 28,
	I64X2_EXTRACT = 29, I32X4_EQ = 55, I32X4_NE = 56, I32X4_LT_U = 58, I32X4_GT_S = 59, I32X4_GE_S = 63, I32X4_GE_U = 64, V_AND = 78,
	V_ANDNOT = 79, V_OR = 80, V_XOR = 81, V_SELECT = 82, V_ANY = 83, DEMOTE = 94, PROMOTE = 95, I32X4_SHL = 171, I32X4_SHR_S = 172,
	I32X4_SHR_U = 173, I32X4_ADD = 174, I32X4_SUB = 177, I32X4_MUL = 181, I32X4_MIN_S = 182, I32X4_MIN_U = 183, I32X4_MAX_S = 184, EXT_LO_U = 201,
	EXT_HI_U = 202, I64X2_SHR_S = 204, I64X2_ADD = 206, I64X2_SUB = 209, F32X4_ADD = 228, F32X4_SUB = 229, F32X4_MUL = 230, F64X2_ADD = 240, F64X2_SUB = 241, F64X2_MUL = 242, F64X2_TRUNC = 122, TRUNC_F32 = 248,
	F64_FROM_I32 = 254,
};

using Bytes = std::vector<u8>;
static void Leb(Bytes& b, u64 v)
{
	do
	{
		const u8 x = v & 0x7F;
		v >>= 7;
		b.push_back(x | (v ? 0x80 : 0));
	} while (v);
}
static void Sleb(Bytes& b, s64 v)
{
	for (;;)
	{
		const u8 x = v & 0x7F;
		v >>= 7;
		if ((v == 0 && !(x & 0x40)) || (v == -1 && (x & 0x40)))
		{
			b.push_back(x);
			return;
		}
		b.push_back(x | 0x80);
	}
}

enum Import : u32 { F_SLOW, F_KICK, F_DIV, F_SQRT, F_RSQRT, F_EFU, F_COUNT };

constexpr s32 kLongRun = 2900000;
constexpr u32 kHi2p128 = (1023u + 128u) << 20;
constexpr u32 kHi2pm62 = (1023u - 62u) << 20;
constexpr u32 kHi2pm100 = (1023u - 100u) << 20;

// Per VF register the lanes, as in a mask, that hold what an FMAC or the like made: no more than the largest single.
using Limits = std::array<u8, 32>;

static void StepLimits(Limits& all, const vuaot::MvuOp& o, const vuaot::InstPair& p)
{
	const Limits was = all;
	const vuaot::UpperInst& u = p.upper;
	const vuaot::LowerInst& l = p.lower;
	const auto put = [&](u32 r, u32 mask, u32 ok) {
		if (r)
			all[r] = static_cast<u8>((all[r] & ~mask) | (ok & mask));
	};
	const auto lane = [&](u32 r, u32 k) { return (was[r] & (8u >> k)) ? 0xFu : 0u; };
	if (!o.lOp.isNOP && !o.uOp.iBit && !o.lOp.noWriteVF)
	{
		switch (l.op)
		{
			case LOp::LQ: case LOp::LQI: case LOp::LQD: case LOp::MFIR: case LOp::MFP: put(l.ft, l.mask, 0); break;
			case LOp::MOVE: put(l.ft, l.mask, was[l.fs]); break;
			case LOp::MR32: put(l.ft, l.mask, ((was[l.fs] << 1) | (was[l.fs] >> 3)) & 0xF); break;
			case LOp::RGET: case LOp::RNEXT: put(l.ft, l.mask, 0xF); break;
			default: break;
		}
	}
	switch (u.cls)
	{
		case UClass::FmacA: case UClass::FmacB: case UClass::FmacC: case UClass::FmacD:
			if (u.isAcc)
				break;
			if (u.kind == FmacKind::Max || u.kind == FmacKind::Mini)
				put(u.fd, u.mask, was[u.fs] & (u.form == FtForm::Reg ? was[u.ft] : u.form == FtForm::Bc ? lane(u.ft, u.bc) : 0u));
			else
				put(u.fd, u.mask, 0xF);
			break;
		case UClass::Opmsub: put(u.fd, u.mask, 0xF); break;
		case UClass::Fmac2: put(u.ft, u.mask, u.op == UOp::ABS ? was[u.fs] : u.op >= UOp::ITOF0 && u.op <= UOp::ITOF15 ? 0xFu : 0u); break;
		default: break;
	}
}

static std::vector<Limits> FindLimits(const Graph& g)
{
	std::vector<Limits> in(g.nodes.size());
	for (Limits& x : in)
		x.fill(0xF);
	in[0].fill(0);
	in[0][0] = 0xF;
	for (bool again = true; again;)
	{
		again = false;
		for (const int k : g.rpo)
		{
			if (k >= static_cast<int>(g.nodes.size()) || g.nodes[k]->fallback)
				continue;
			const Node& n = *g.nodes[k];
			Limits x = in[k];
			for (u32 i = 0; i < n.br.count; i++)
				StepLimits(x, n.br.ops[i], n.br.insts[i]);
			const auto to = [&](int next) {
				if (next < 0)
					return;
				for (int r = 0; r < 32; r++)
				{
					again |= (in[next][r] & ~x[r]) != 0;
					in[next][r] &= x[r];
				}
			};
			to(n.taken);
			to(n.fall);
			for (const Node::Jump& j : n.jumps)
				to(j.to);
		}
	}
	return in;
}

class Gen
{
public:
	Gen(const Graph& g, const Config& cfg, const std::vector<Limits>& limits, std::vector<s32>& numbers, u32 ni, u32 nv, u32 constants)
		: g(g), cfg(cfg), m_limits(limits), m_numbers(numbers), m_ni(ni), m_nv(nv), m_maxV(V_FIXED + constants), m_topV(V_FIXED + constants)
	{
	}

	Bytes Function();
	u32 Ints() const { return m_maxI; }
	u32 Vecs() const { return m_maxV; }
	u32 Constants() const { return static_cast<u32>(m_constants.size()); }
	u32 fmacs = 0, flagged = 0;
	std::vector<u32> sizes; // of the blocks, in bytes

private:
	const Graph& g;
	const Config& cfg;
	const std::vector<Limits>& m_limits;
	std::vector<s32>& m_numbers;
	Limits m_ok{}; // before the pair at hand
	Bytes c;
	u32 m_ni, m_nv; // how many i32 and v128 locals the last pass needed

	// Fixed locals. i32 first, then v128.
	enum : u32
	{
		I_VI = 0, // 16, kept with loose upper halves
		I_CLIP = 16, I_Q = 20, I_P = 22, I_I = 24, I_R, I_DIVFLAG, I_VIBACKUP, I_CYCLES, I_TAKEN, I_JUMP, I_EXIT, I_NEXTPC, I_NODE,
		I_FIXED,
	};
	enum : u32
	{
		V_VF = 0, V_ACC = 32, V_STICKY = 34, V_LASTMAC, V_STATUS_STICKY, V_STATUS_MAC = V_STATUS_STICKY + 4, V_MAC = V_STATUS_MAC + 4,
		V_BACKUP = V_MAC + 4, V_FIXED,
	};
	u32 m_maxI = I_FIXED, m_maxV;
	u32 m_topI = I_FIXED, m_topV;
	std::array<bool, 64> usedI{}, dirtyI{}, usedV{}, dirtyV{};

	// Forms of a VF register worked out earlier in the block.
	struct Form
	{
		int lo = -1, hi = -1;
	};
	std::array<int, 32> m_clamped; // the register with every lane an FMAC can take, where it may not be
	std::array<Form, 34> m_wide; // as doubles; 32 is I, 33 and up are not used
	std::array<std::array<int, 4>, 32> m_ftLane;
	std::array<Form, 32> m_ftAll;
	std::array<int, 32> m_ftLow; // what its product as ft loses by
	int m_ftI = -1, m_ftQ[2] = {-1, -1};
	int m_oddI = -1, m_oddQ[2] = {-1, -1};
	struct Odd
	{
		u32 lanes;
		int v;
	};
	std::array<int, 32> m_oddAll; // which lanes of a register are neither zero nor within 2^+-50
	std::array<std::vector<Odd>, 32> m_odd; // the same of some lanes
	// The accumulator: for which lanes it is known whether they are zero or within 2^+-100, those that are not, and
	// its upper words for some lanes.
	u32 m_accSeen = 0, m_accHiLanes = 0;
	int m_accOdd = -1, m_accHi = -1;

	struct Label
	{
		enum { Block, Loop, If, ExitE, ExitJ } kind;
		int node;
	};
	std::vector<Label> m_labels;
	std::vector<std::array<u32, 4>> m_constants;

	size_t m_lastSet = 0, m_setEnd = 0; // the local.set just written, which a local.get of the same one makes a local.tee
	u32 m_setV = 0;
	size_t m_inner = 0; // bytes of the blocks inside the one being written

	// ---- bytes
	void B(u8 x) { c.push_back(x); }
	void S(u32 op) { B(0xFD); Leb(c, op); }
	void I32(s32 v) { B(0x41); Sleb(c, v); }
	void GetI(u32 l) { Touch(l, false); B(0x20); Leb(c, l); }
	void SetI(u32 l) { Touch(l, true); B(0x21); Leb(c, l); }
	void TeeI(u32 l) { Touch(l, true); B(0x22); Leb(c, l); }
	void GetV(u32 l)
	{
		TouchV(l, false);
		if (m_lastSet && m_setV == l && m_setEnd == c.size())
		{
			c[m_lastSet] = 0x22;
			m_lastSet = 0;
			return;
		}
		B(0x20);
		Leb(c, m_ni + l);
	}
	void SetV(u32 l)
	{
		TouchV(l, true);
		m_lastSet = c.size();
		m_setV = l;
		B(0x21);
		Leb(c, m_ni + l);
		m_setEnd = c.size();
	}
	void TeeV(u32 l) { TouchV(l, true); B(0x22); Leb(c, m_ni + l); }
	void Touch(u32 l, bool w) { if (l < 64) { usedI[l] = true; dirtyI[l] = dirtyI[l] || w; } }
	void TouchV(u32 l, bool w) { if (l < 64) { usedV[l] = true; dirtyV[l] = dirtyV[l] || w; } }
	u32 NewI() { m_maxI = std::max(m_maxI, m_topI + 1); return m_topI++; }
	u32 NewV() { m_maxV = std::max(m_maxV, m_topV + 1); return m_topV++; }
	u32 SetNewV() { const u32 t = NewV(); SetV(t); return t; }
	u32 SetNewI() { const u32 t = NewI(); SetI(t); return t; }
	void Vc(u32 a, u32 b, u32 d, u32 e)
	{
		// Once per function, in a local: the constant itself is 18 bytes, and big functions are not optimized.
		const std::array<u32, 4> k = {a, b, d, e};
		size_t i = 0;
		while (i < m_constants.size() && m_constants[i] != k)
			i++;
		if (i == m_constants.size())
			m_constants.push_back(k);
		B(0x20);
		Leb(c, m_ni + V_FIXED + i);
	}
	void RawConstant(u32 a, u32 b, u32 d, u32 e)
	{
		S(V_CONST);
		for (const u32 x : {a, b, d, e})
			for (int i = 0; i < 4; i++)
				B(static_cast<u8>(x >> (8 * i)));
	}
	void Vs(u32 a) { Vc(a, a, a, a); }
	void Lanes(u32 mask, u32 bits = ~0u) { Vc(mask & 8 ? bits : 0, mask & 4 ? bits : 0, mask & 2 ? bits : 0, mask & 1 ? bits : 0); }
	void Shuffle(u32 a, u32 b, u32 d, u32 e)
	{
		S(V_SHUFFLE);
		for (const u32 x : {a, b, d, e})
			for (u32 i = 0; i < 4; i++)
				B(static_cast<u8>(x * 4 + i));
	}
	void Shift(u32 op, u32 n) { I32(static_cast<s32>(n)); S(op); }
	void Mem(u8 op, u32 align, u32 off) { B(op); Leb(c, align); Leb(c, off); }
	void SMem(u32 op, u32 off) { S(op); Leb(c, 4); Leb(c, off); }
	void Call(u32 f) { B(0x10); Leb(c, f); }
	void LoadCtx(u32 off) { I32(0); Mem(0x28, 2, cfg.ctx + off); }
	void Number(s32 v) // of Result::numbers
	{
		LoadCtx(offsetof(Ctx, numbers));
		Mem(0x28, 2, static_cast<u32>(m_numbers.size() * 4));
		m_numbers.push_back(v);
	}
	template <typename F> void StoreCtx(u32 off, F value) { I32(0); value(); Mem(0x36, 2, cfg.ctx + off); }
	void LoadCtxV(u32 off) { I32(0); SMem(V_LOAD, cfg.ctx + off); }
	template <typename F> void StoreCtxV(u32 off, F value) { I32(0); value(); SMem(V_STORE, cfg.ctx + off); }

	// ---- registers
	void VF(u32 r)
	{
		if (r)
			GetV(V_VF + r);
		else
			Vc(0, 0, 0, 0x3F800000);
	}
	void WroteVF(u32 r) { m_clamped[r] = -1; m_wide[r] = {}; m_ftLane[r] = {-1, -1, -1, -1}; m_ftAll[r] = {}; m_ftLow[r] = m_oddAll[r] = -1; m_odd[r].clear(); }
	void WroteQ(u32 l) { m_ftQ[l & 1] = m_oddQ[l & 1] = -1; }
	// What is on the stack goes to the lanes of mask.
	void SetVF(u32 r, u32 mask)
	{
		if (mask != 0xF)
		{
			VF(r);
			Lanes(mask);
			S(V_SELECT);
		}
		SetV(V_VF + r);
		WroteVF(r);
	}
	void VI(u32 r)
	{
		if (r)
			GetI(I_VI + r);
		else
			I32(0);
	}
	void VI16(u32 r) { VI(r); if (r) { I32(0xFFFF); B(0x71); } }
	void VIs(u32 r) { VI(r); if (r) B(0xC1); }
	void SetVI(u32 r) { SetI(I_VI + r); }
	void ForgetForms()
	{
		m_clamped.fill(-1);
		m_wide.fill({});
		for (auto& x : m_ftLane)
			x = {-1, -1, -1, -1};
		m_ftAll.fill({});
		m_ftI = m_ftQ[0] = m_ftQ[1] = m_oddI = m_oddQ[0] = m_oddQ[1] = m_accOdd = m_accHi = -1;
		m_accSeen = m_accHiLanes = 0;
		m_ftLow.fill(-1);
		m_oddAll.fill(-1);
		for (auto& x : m_odd)
			x.clear();
	}

	// ---- control flow
	void Tree(int node);
	void Within(int node, const std::vector<int>& follows, size_t at);
	void Body(int node);
	void Instructions(int node);
	void Go(int from, int to, int piece, u32 pc, u32 cycles);
	void Br(int kind, int node);
	void TooLong() // a program that never ends: gives up, without keeping the state for it
	{
		GetI(I_CYCLES); I32(kLongRun); B(0x4A);
		B(0x04); B(0x40);
		B(0x00);
		B(0x0B);
	}
	void LeaveJ(int node, bool before) { I32((g.ids.empty() ? node : g.ids[node]) * 2 + before); SetI(I_NODE); I32(1); SetI(I_EXIT); Br(Label::ExitJ, -1); }
	void EndE(const Node& n);

	// ---- instructions
	struct FlagUse
	{
		bool status, mac;
		u32 statusSlot, macSlot;
	};
	void Upper(const Node& n, const vuaot::MvuOp& o, const vuaot::InstPair& p);
	void Lower(const Node& n, const vuaot::MvuOp& o, const vuaot::InstPair& p);
	void Fmac(const Node& n, const vuaot::MvuOp& o, const vuaot::UpperInst& u, FmacKind kind, bool isAcc, bool cross);
	void FmacFast(const Node& n, const vuaot::MvuOp& o, const vuaot::UpperInst& u, FmacKind kind, bool isAcc, bool cross);
	template <typename M, typename T> void Commit(const Node& n, const vuaot::MvuOp& o, u32 mask, M mac, T sticky);
	void SetAcc(Form res, u32 mask);
	void Clamp();
	void Operand(u32 r, u32 lanes);
	void DivSet(const vuaot::MvuOp& o, bool immediate, bool all);
	void WithDivBits(u32 sticky);
	void StatusWord(u32 sticky, u32 mac);
	void MacWord(u32 mac);
	Form Wide(u32 r, bool lo, bool hi);
	const Form& Ft(u32 r, bool lo, bool hi);
	int OddLanes(u32 r, u32 lanes);
	u32 OddWords(u32 v);
	int OddI();
	void CrossW(u32 mask);
	u32 FtLane(u32 r, u32 lane, const vuaot::UpperInst& u, const vuaot::MvuOp& o);
	u32 FtLow(u32 b);
	void PrepareFtLanes(u32 b, u32 low, Form& f, bool lo, bool hi);
	void HiWords(Form f, bool lo, bool hi);
	void LoWords(Form f, bool lo, bool hi);
	void SignZero(); // stack: words with the sign on top -> bit 31 sign, bit 0 zero
	void Address(u32 is, s32 imm);
	void DivideFast(const vuaot::MvuOp& o, const vuaot::LowerInst& l);
	void Reciprocal(const vuaot::MvuOp& o, const vuaot::LowerInst& l);
	void BackupVI(const vuaot::MvuOp& o, u32 r)
	{
		if (o.lOp.backupVI)
		{
			VI(r);
			SetI(I_VIBACKUP);
		}
	}
	void MaskedWord(u32 ft, u32 mask) // an i32 on the stack to the lanes of mask
	{
		S(I32X4_SPLAT);
		SetVF(ft, mask);
	}
	void Word(u32 r, u32 lane)
	{
		if (r == 0)
		{
			I32(lane == 3 ? 0x3F800000 : 0);
			return;
		}
		VF(r);
		S(I32X4_EXTRACT);
		B(static_cast<u8>(lane));
	}
};

// ---------------------------------------------------------------------------------------------------------------------
//  FMAC (fmac_simd.h has the same steps, with the reasons)
// ---------------------------------------------------------------------------------------------------------------------

// A VF register for an FMAC that reads these lanes.
void Gen::Operand(u32 r, u32 lanes)
{
	if (!cfg.fast || (m_ok[r] & lanes) == lanes)
	{
		VF(r);
		return;
	}
	if (m_clamped[r] < 0)
	{
		VF(r);
		Clamp();
		m_clamped[r] = static_cast<int>(SetNewV());
	}
	GetV(static_cast<u32>(m_clamped[r]));
}

Gen::Form Gen::Wide(u32 r, bool lo, bool hi)
{
	Form& f = m_wide[r];
	const auto get = [&](u32 lanes) { Operand(r, lanes); };
	if (lo && f.lo < 0)
	{
		get(0xC);
		S(PROMOTE);
		f.lo = static_cast<int>(SetNewV());
	}
	if (hi && f.hi < 0)
	{
		get(3);
		const u32 v = SetNewV();
		GetV(v);
		GetV(v);
		Shuffle(2, 3, 2, 3);
		S(PROMOTE);
		f.hi = static_cast<int>(SetNewV());
	}
	return f;
}

// Neither zero nor within 2^+-50. What stays inside can be multiplied and added up without leaving the range where a
// double does what the PS2 does; a denormal is outside.
u32 Gen::OddWords(u32 v)
{
	GetV(v); Shift(I32X4_SHL, 1);
	const u32 twice = SetNewV();
	GetV(twice); Vs((127u - 50u) << 24); S(I32X4_SUB); Vs(100u << 24); S(I32X4_GE_U);
	GetV(twice); Vs(0); S(I32X4_NE); S(V_AND);
	return SetNewV();
}

int Gen::OddLanes(u32 r, u32 lanes)
{
	if (r == 0)
		return -1;
	if (m_oddAll[r] < 0)
	{
		VF(r);
		const u32 t = SetNewV();
		m_oddAll[r] = static_cast<int>(OddWords(t));
	}
	if (lanes == 0xF)
		return m_oddAll[r];
	for (const Odd& x : m_odd[r])
	{
		if (x.lanes == lanes)
			return x.v;
	}
	GetV(static_cast<u32>(m_oddAll[r]));
	Lanes(lanes);
	S(V_AND);
	m_odd[r].push_back({lanes, static_cast<int>(SetNewV())});
	return m_odd[r].back().v;
}

int Gen::OddI()
{
	if (m_oddI < 0)
	{
		GetI(I_I);
		S(I32X4_SPLAT);
		m_oddI = static_cast<int>(OddWords(SetNewV()));
	}
	return m_oddI;
}

// What lane w of OPMULA and OPMSUB multiplies by: I, where the lane counts.
void Gen::CrossW(u32 mask)
{
	if (mask & 1)
	{
		GetI(I_I);
		S(I32X4_SPLAT);
	}
	else
	{
		Vs(0);
	}
}

// Where the multiplier comes out one unit short, in the steps PrepareFt() of fmac_simd.h takes off.
u32 Gen::FtLow(u32 b)
{
	GetV(b); Vs(0x2000); S(I32X4_ADD); GetV(b); S(V_AND);
	GetV(b); Shift(I32X4_SHL, 4); S(V_XOR); Vs(0x8000); S(V_AND);
	GetV(b); Vs(0x2AA); S(V_AND); S(V_OR);
	Vs(0); S(I32X4_NE); Vs(16); S(V_AND);
	return SetNewV();
}

void Gen::PrepareFtLanes(u32 b, u32 low, Form& f, bool lo, bool hi)
{
	if (lo && f.lo < 0)
	{
		GetV(b); S(PROMOTE); GetV(low); S(EXT_LO_U); S(I64X2_SUB);
		f.lo = static_cast<int>(SetNewV());
	}
	if (hi && f.hi < 0)
	{
		GetV(b); GetV(b); Shuffle(2, 3, 2, 3); S(PROMOTE); GetV(low); S(EXT_HI_U); S(I64X2_SUB);
		f.hi = static_cast<int>(SetNewV());
	}
}

const Gen::Form& Gen::Ft(u32 r, bool lo, bool hi)
{
	Form& f = m_ftAll[r];
	if ((lo && f.lo < 0) || (hi && f.hi < 0))
	{
		VF(r);
		const u32 t = SetNewV();
		if (m_ftLow[r] < 0)
			m_ftLow[r] = static_cast<int>(FtLow(t));
		PrepareFtLanes(t, static_cast<u32>(m_ftLow[r]), f, lo, hi);
	}
	return f;
}

// A broadcast ft in both halves of one vector.
u32 Gen::FtLane(u32 r, u32 lane, const vuaot::UpperInst& u, const vuaot::MvuOp& o)
{
	int& kept = u.form == FtForm::I ? m_ftI : u.form == FtForm::Q ? m_ftQ[o.readQ & 1] : m_ftLane[r][lane];
	if (kept < 0)
	{
		if (!cfg.fast && u.form == FtForm::Bc)
		{
			const Form& f = Ft(r, lane < 2, lane >= 2);
			const u32 half = static_cast<u32>(lane < 2 ? f.lo : f.hi), at = (lane & 1) * 2;
			GetV(half); GetV(half); Shuffle(at, at + 1, at, at + 1);
			return static_cast<u32>(kept = static_cast<int>(SetNewV()));
		}
		if (u.form == FtForm::I)
		{
			GetI(I_I);
			S(I32X4_SPLAT);
		}
		else if (u.form == FtForm::Q)
		{
			GetI(I_Q + (o.readQ & 1));
			S(I32X4_SPLAT);
		}
		else
		{
			Operand(r, 8u >> lane);
			Operand(r, 8u >> lane);
			Shuffle(lane, lane, lane, lane);
		}
		if (cfg.fast)
		{
			if (u.form != FtForm::Bc)
				Clamp();
			S(PROMOTE);
			return static_cast<u32>(kept = static_cast<int>(SetNewV()));
		}
		const u32 t = SetNewV();
		Form f;
		PrepareFtLanes(t, FtLow(t), f, true, false);
		kept = f.lo;
	}
	return static_cast<u32>(kept);
}

void Gen::HiWords(Form f, bool lo, bool hi)
{
	GetV(static_cast<u32>(lo ? f.lo : f.hi));
	GetV(static_cast<u32>(hi ? f.hi : f.lo));
	Shuffle(1, 3, 5, 7);
}

void Gen::LoWords(Form f, bool lo, bool hi)
{
	GetV(static_cast<u32>(lo ? f.lo : f.hi));
	GetV(static_cast<u32>(hi ? f.hi : f.lo));
	Shuffle(0, 2, 4, 6);
}

void Gen::SignZero()
{
	const u32 t = SetNewV();
	GetV(t); Vs(0x80000000u); S(V_AND);
	GetV(t); Shift(I32X4_SHL, 1); Vs(0); S(I32X4_EQ); Shift(I32X4_SHR_U, 31);
	S(V_OR);
}

// The flags of an FMAC: mac and sticky both leave a vector on the stack.
template <typename M, typename T> void Gen::Commit(const Node& n, const vuaot::MvuOp& o, u32 mask, M mac, T sticky)
{
	mac();
	if (mask != 0xF)
	{
		Lanes(mask);
		S(V_AND);
	}
	const u32 m = SetNewV();
	if (o.sFlag.doFlag)
	{
		if (!n.stickySet || !n.endStickySet)
		{
			GetV(V_STICKY);
			sticky(m);
			S(V_OR);
			SetV(V_STICKY);
		}
		GetV(V_STICKY);
		SetV(V_STATUS_STICKY + (o.sFlag.write & 3));
		GetV(m);
		SetV(V_STATUS_MAC + (o.sFlag.write & 3));
	}
	if (o.mFlag.doFlag)
	{
		GetV(m);
		SetV(V_MAC + (o.mFlag.write & 3));
	}
	GetV(m);
	SetV(V_LASTMAC);
}

void Gen::SetAcc(Form res, u32 mask)
{
	const auto half = [&](int from, u32 dst, u32 m2) {
		GetV(static_cast<u32>(from));
		if (m2 != 3)
		{
			GetV(dst);
			Vc(m2 & 2 ? ~0u : 0, m2 & 2 ? ~0u : 0, m2 & 1 ? ~0u : 0, m2 & 1 ? ~0u : 0);
			S(V_SELECT);
		}
		SetV(dst);
	};
	if (mask & 0xC)
		half(res.lo, V_ACC, mask >> 2);
	if (mask & 3)
		half(res.hi, V_ACC + 1, mask & 3);
}

// Infinities and NaNs to the largest single.
void Gen::Clamp()
{
	Vs(0x7F7FFFFF); S(I32X4_MIN_S); Vs(0xFF7FFFFFu); S(I32X4_MIN_U);
}

// vu1FastMath: products and sums rounded to a single, without the multiplier's and the adder's own last bits. No
// overflow or underflow flags. The adds of VuPackedAdd.h do keep the adder's one guard bit.
void Gen::FmacFast(const Node& n, const vuaot::MvuOp& o, const vuaot::UpperInst& u, FmacKind kind, bool isAcc, bool cross)
{
	const bool flags = o.sFlag.doFlag || o.mFlag.doFlag;
	const u32 fd = isAcc ? 0 : u.fd, mask = u.mask;
	const bool lo = (mask & 0xC) || !(mask & 3), hi = mask & 3;
	const bool isReg = cross || u.form == FtForm::Reg;
	const bool accumulate = kind == FmacKind::Madd || kind == FmacKind::Msub;
	const bool isSub = kind == FmacKind::Sub || kind == FmacKind::Msub;
	const bool one = !isReg && u.form == FtForm::Bc && u.ft == 0 && u.bc == 3;
	const auto half = [&](u32 words, bool high) {
		GetV(words);
		if (high)
		{
			GetV(words);
			Shuffle(2, 3, 2, 3);
		}
		S(PROMOTE);
		return static_cast<int>(SetNewV());
	};
	const auto both = [&](int x, int y, u32 op) {
		GetV(static_cast<u32>(x)); GetV(static_cast<u32>(y)); S(op);
		if (cfg.round == 0)
		{
			S(DEMOTE); Clamp(); S(PROMOTE);
			return static_cast<int>(SetNewV());
		}
		if (cfg.round != 3)
		{
			const u32 exact = SetNewV();
			GetV(exact);
			Vc(0x1FFFFFFF, 0, 0x1FFFFFFF, 0); GetV(exact); Shift(I64X2_SHR_S, 63); S(cfg.round == 1 ? V_AND : V_ANDNOT);
			S(I64X2_ADD);
		}
		Vc(0xE0000000u, ~0u, 0xE0000000u, ~0u); S(V_AND);
		return static_cast<int>(SetNewV());
	};

	// Cuts x and y below half of the last place of the larger one, as the adder does.
	const auto guard = [&](int& x, int& y) {
		const auto expo = [&](int v) { GetV(static_cast<u32>(v)); Vc(0, 0x7FF00000, 0, 0x7FF00000); S(V_AND); };
		expo(x); expo(y); S(I32X4_MAX_S); Vc(0, (1023 - 150) << 20, 0, (1023 - 150) << 20); S(I32X4_MAX_S);
		const u32 e = SetNewV();
		GetV(e); Vc(0, 24 << 20, 0, 24 << 20); S(I32X4_SUB);
		const u32 unit = SetNewV();
		Vc(0, (2046 + 24) << 20, 0, (2046 + 24) << 20); GetV(e); S(I32X4_SUB);
		const u32 perUnit = SetNewV();
		for (int* v : {&x, &y})
		{
			GetV(static_cast<u32>(*v)); GetV(perUnit); S(F64X2_MUL); S(F64X2_TRUNC); GetV(unit); S(F64X2_MUL);
			*v = static_cast<int>(SetNewV());
		}
	};

	Form a, b;
	if (cross)
	{
		const u32 fsLanes = 0xE | (mask & 1);
		Operand(u.fs, fsLanes); Operand(u.fs, fsLanes); Shuffle(1, 2, 0, 3);
		const u32 aw = SetNewV();
		Operand(u.ft, 0xE);
		CrossW(mask);
		if (mask & 1)
			Clamp();
		Shuffle(2, 0, 1, 4);
		const u32 bw = SetNewV();
		a.lo = half(aw, false); b.lo = half(bw, false);
		if (hi)
		{
			a.hi = half(aw, true); b.hi = half(bw, true);
		}
	}
	else
	{
		a = Wide(u.fs, lo, hi);
		if (isReg)
			b = Wide(u.ft, lo, hi);
		else if (!one || kind == FmacKind::Add || kind == FmacKind::Sub)
			b.lo = b.hi = static_cast<int>(FtLane(u.ft, u.bc, u, o));
	}

	Form prod = a, res;
	const bool isMul = kind != FmacKind::Add && kind != FmacKind::Sub;
	if (isMul && !one)
	{
		if (lo) prod.lo = both(a.lo, b.lo, F64X2_MUL);
		if (hi) prod.hi = both(a.hi, b.hi, F64X2_MUL);
	}
	res = prod;
	if (kind != FmacKind::Mul)
	{
		Form x = accumulate ? Form{V_ACC, V_ACC + 1} : a, y = accumulate ? prod : b;
		if (o.uOp.packedAdd)
		{
			if (lo) guard(x.lo, y.lo);
			if (hi) guard(x.hi, y.hi);
		}
		if (lo) res.lo = both(x.lo, y.lo, isSub ? F64X2_SUB : F64X2_ADD);
		if (hi) res.hi = both(x.hi, y.hi, isSub ? F64X2_SUB : F64X2_ADD);
	}

	if (flags)
	{
		const bool sticky = o.sFlag.doFlag && (!n.stickySet || !n.endStickySet);
		int p = -1;
		if (accumulate && sticky)
		{
			HiWords(prod, lo, hi);
			SignZero();
			if (mask != 0xF)
			{
				Lanes(mask);
				S(V_AND);
			}
			p = static_cast<int>(SetNewV());
		}
		Commit(n, o, mask, [&] { HiWords(res, lo, hi); SignZero(); }, [&](u32 m) { GetV(m); if (p >= 0) { GetV(static_cast<u32>(p)); S(V_OR); } });
	}
	if (isAcc)
	{
		SetAcc(res, mask);
	}
	else if (fd)
	{
		if (lo)
		{
			GetV(static_cast<u32>(res.lo)); S(DEMOTE);
		}
		else
		{
			Vs(0);
		}
		if (hi)
		{
			GetV(static_cast<u32>(res.hi)); S(DEMOTE); Shuffle(0, 1, 4, 5);
		}
		Clamp();
		SetVF(fd, mask);
		if (mask == 0xF)
			m_wide[fd] = res;
		else if (mask == 0xE || mask == 0xC)
			m_wide[fd].lo = res.lo;
	}
}

void Gen::Fmac(const Node& n, const vuaot::MvuOp& o, const vuaot::UpperInst& u, FmacKind kind, bool isAcc, bool cross)
{
	const bool doS = o.sFlag.doFlag, doM = o.mFlag.doFlag, flags = doS || doM;
	const u32 fd = isAcc ? 0 : u.fd, mask = u.mask;
	const bool writes = isAcc || fd;
	if (!writes && !flags)
		return;
	fmacs++;
	flagged += flags;
	const bool lo = (mask & 0xC) || !(mask & 3), hi = mask & 3;
	const bool isReg = cross || u.form == FtForm::Reg;
	const bool isMul = kind != FmacKind::Add && kind != FmacKind::Sub;
	const bool accumulate = kind == FmacKind::Madd || kind == FmacKind::Msub;
	const bool isSub = kind == FmacKind::Sub || kind == FmacKind::Msub;

	const auto commit = [&](auto mac, auto sticky) { Commit(n, o, mask, mac, sticky); };

	// fs + 0
	if (kind == FmacKind::Add && u.ft == 0 && (isReg ? !(mask & 1u) : (u.form == FtForm::Bc && u.bc != 3)))
	{
		VF(u.fs);
		VF(u.fs); Shift(I32X4_SHL, 1); Vs(0x01000000); S(I32X4_GE_U);
		S(V_AND);
		const u32 res = SetNewV();
		if (flags)
			commit([&] { GetV(res); SignZero(); }, [&](u32 m) { GetV(m); });
		if (isAcc)
		{
			// Every exponent and no denormal is left, so only the bits move.
			const auto half = [&](u32 l, u32 dst, u32 m2) {
				GetV(res); Vs(0x7FFFFFFF); S(V_AND); const u32 mag = SetNewV();
				GetV(mag); Shift(I32X4_SHR_U, 3);
				GetV(mag); Vs(0); S(I32X4_NE); Vs(896u << 20); S(V_AND); S(I32X4_ADD);
				GetV(res); Vs(0x80000000u); S(V_AND); S(V_OR);
				const u32 h = SetNewV();
				GetV(res); Shift(I32X4_SHL, 29);
				GetV(h);
				if (l == 0) Shuffle(0, 4, 1, 5); else Shuffle(2, 6, 3, 7);
				if (m2 != 3)
				{
					GetV(dst);
					Vc(m2 & 2 ? ~0u : 0, m2 & 2 ? ~0u : 0, m2 & 1 ? ~0u : 0, m2 & 1 ? ~0u : 0);
					S(V_SELECT);
				}
				SetV(dst);
			};
			if (mask & 0xC)
				half(0, V_ACC, mask >> 2);
			if (mask & 3)
				half(2, V_ACC + 1, mask & 3);
			m_accSeen &= ~mask;
			m_accHiLanes &= ~mask;
		}
		else if (fd)
		{
			GetV(res);
			SetVF(fd, mask);
		}
		return;
	}

	if (cfg.fast)
	{
		FmacFast(n, o, u, kind, isAcc, cross);
		return;
	}
	const bool one = !isReg && u.form == FtForm::Bc && u.ft == 0 && u.bc == 3 && accumulate;

	// Operands: a and b as doubles, and their words for the slow path.
	Form a;
	int aWords = -1, bWords = -1;
	if (cross)
	{
		VF(u.fs); VF(u.fs); Shuffle(1, 2, 0, 3);
		aWords = static_cast<int>(SetNewV());
		VF(u.ft); CrossW(mask); Shuffle(2, 0, 1, 4);
		bWords = static_cast<int>(SetNewV());
		GetV(static_cast<u32>(aWords)); S(PROMOTE);
		a.lo = static_cast<int>(SetNewV());
		if (hi)
		{
			GetV(static_cast<u32>(aWords)); GetV(static_cast<u32>(aWords)); Shuffle(2, 3, 2, 3); S(PROMOTE);
			a.hi = static_cast<int>(SetNewV());
		}
	}
	else
	{
		a = Wide(u.fs, lo, hi);
	}

	// Every operand is looked at once, where it is first used, so what is left to settle here is the multiplier's tail.
	std::array<int, 4> odd{-1, -1, -1, -1};
	odd[0] = OddLanes(u.fs, cross ? 0xEu | (mask & 1) : mask);
	if (cross)
	{
		odd[1] = OddLanes(u.ft, 0xE);
		if (mask & 1)
			odd[3] = OddI();
	}
	else if (isReg)
	{
		odd[1] = OddLanes(u.ft, mask);
	}
	else if (u.form == FtForm::Bc)
	{
		odd[1] = OddLanes(u.ft, 8u >> u.bc);
	}
	else if (u.form == FtForm::I)
	{
		odd[1] = OddI();
	}
	else
	{
		int& kept = m_oddQ[o.readQ & 1];
		if (kept < 0)
		{
			GetI(I_Q + (o.readQ & 1));
			S(I32X4_SPLAT);
			const u32 t = SetNewV();
			kept = static_cast<int>(OddWords(t));
		}
		odd[1] = kept;
	}
	if (accumulate)
	{
		if (const u32 fresh = mask & ~m_accSeen)
		{
			HiWords({V_ACC, V_ACC + 1}, lo, hi); Vs(0x7FFFFFFF); S(V_AND);
			const u32 mag = SetNewV();
			GetV(mag); Vs((1023u - 100u) << 20); S(I32X4_SUB); Vs(200u << 20); S(I32X4_GE_U);
			GetV(mag); Vs(0); S(I32X4_NE); S(V_AND);
			if (fresh != 0xF)
			{
				Lanes(fresh);
				S(V_AND);
			}
			if (m_accOdd >= 0 && m_accSeen)
			{
				GetV(static_cast<u32>(m_accOdd));
				S(V_OR);
			}
			m_accOdd = static_cast<int>(SetNewV());
			m_accSeen |= fresh;
		}
		odd[2] = m_accOdd;
	}
	if (odd[1] == odd[0])
		odd[1] = -1;
	int range = -1;
	for (const int x : odd)
	{
		if (x < 0)
			continue;
		if (range < 0)
		{
			range = x;
			continue;
		}
		GetV(static_cast<u32>(range)); GetV(static_cast<u32>(x)); S(V_OR);
		range = static_cast<int>(SetNewV());
	}
	int bad = range;

	Form prod; // the product, or the second operand of an add
	const auto chop = [&] { Vc(0xE0000000u, ~0u, 0xE0000000u, ~0u); S(V_AND); };
	int prodHi = -1;
	if (isMul && !one)
	{
		Form b;
		if (cross)
			PrepareFtLanes(static_cast<u32>(bWords), FtLow(static_cast<u32>(bWords)), b, lo, hi);
		else if (isReg)
			b = Ft(u.ft, lo, hi);
		else
			b.lo = b.hi = static_cast<int>(FtLane(u.ft, u.bc, u, o));
		Form raw;
		if (lo) { GetV(static_cast<u32>(a.lo)); GetV(static_cast<u32>(b.lo)); S(F64X2_MUL); raw.lo = static_cast<int>(SetNewV()); }
		if (hi) { GetV(static_cast<u32>(a.hi)); GetV(static_cast<u32>(b.hi)); S(F64X2_MUL); raw.hi = static_cast<int>(SetNewV()); }
		LoWords(raw, lo, hi); Vs(0x1FFFFFFF); S(V_AND); Vs(1); S(I32X4_SUB); Vs(0x200000); S(I32X4_LT_U);
		if (mask != 0xF)
		{
			Lanes(mask);
			S(V_AND);
		}
		if (range >= 0)
		{
			GetV(static_cast<u32>(range));
			S(V_OR);
		}
		bad = static_cast<int>(SetNewV());
		if (lo) { GetV(static_cast<u32>(raw.lo)); chop(); prod.lo = static_cast<int>(SetNewV()); }
		if (hi) { GetV(static_cast<u32>(raw.hi)); chop(); prod.hi = static_cast<int>(SetNewV()); }
	}
	else if (one)
	{
		prod = a;
	}
	else if (isReg)
	{
		prod = Wide(u.ft, lo, hi);
	}
	else
	{
		// The adder's broadcast operand, unprepared.
		if (u.form == FtForm::I)
		{
			GetI(I_I);
			S(I32X4_SPLAT);
		}
		else if (u.form == FtForm::Q)
		{
			GetI(I_Q + (o.readQ & 1));
			S(I32X4_SPLAT);
		}
		else
		{
			VF(u.ft);
			VF(u.ft);
			Shuffle(u.bc, u.bc, u.bc, u.bc);
		}
		S(PROMOTE);
		prod.lo = prod.hi = static_cast<int>(SetNewV());
	}
	const auto prodWords = [&] {
		if (prodHi < 0)
		{
			HiWords(prod, lo, hi);
			prodHi = static_cast<int>(SetNewV());
		}
		return static_cast<u32>(prodHi);
	};

	Form res;
	int resHi = -1;
	if (kind == FmacKind::Mul)
	{
		res = prod;
		if (flags || isAcc)
			resHi = static_cast<int>(prodWords());
	}
	else
	{
		const Form x = accumulate ? Form{V_ACC, V_ACC + 1} : a;
		u32 ha;
		if (accumulate && m_accHi >= 0 && !(mask & ~m_accHiLanes))
		{
			ha = static_cast<u32>(m_accHi);
		}
		else
		{
			HiWords(x, lo, hi);
			ha = SetNewV();
		}
		const u32 hb = prodWords();
		Form s;
		const u32 op = isSub ? F64X2_SUB : F64X2_ADD;
		if (lo) { GetV(static_cast<u32>(x.lo)); GetV(static_cast<u32>(prod.lo)); S(op); s.lo = static_cast<int>(SetNewV()); }
		if (hi) { GetV(static_cast<u32>(x.hi)); GetV(static_cast<u32>(prod.hi)); S(op); s.hi = static_cast<int>(SetNewV()); }
		// Where the operands' signs make it a subtraction, up to the next guard step.
		Vs(0x0FFFFFFF);
		GetV(ha); Vs(0x7FF00000); S(V_AND); GetV(hb); Vs(0x7FF00000); S(V_AND); S(I32X4_MAX_S);
		HiWords(s, lo, hi); Vs(0x7FFFFFFF); S(V_AND);
		S(I32X4_GT_S); Shift(I32X4_SHL, 28); S(I32X4_SUB);
		GetV(ha); GetV(hb); S(V_XOR); Shift(I32X4_SHR_S, 31);
		S(isSub ? V_ANDNOT : V_AND);
		const u32 k = SetNewV();
		if (lo) { GetV(static_cast<u32>(s.lo)); GetV(k); S(EXT_LO_U); S(I64X2_ADD); chop(); res.lo = static_cast<int>(SetNewV()); }
		if (hi) { GetV(static_cast<u32>(s.hi)); GetV(k); S(EXT_HI_U); S(I64X2_ADD); chop(); res.hi = static_cast<int>(SetNewV()); }
		if (flags || isAcc)
		{
			HiWords(res, lo, hi);
			resHi = static_cast<int>(SetNewV());
		}
	}

	u32 words = 0;
	const auto demote = [&] {
		if (lo && hi)
		{
			GetV(static_cast<u32>(res.lo)); S(DEMOTE); GetV(static_cast<u32>(res.hi)); S(DEMOTE); Shuffle(0, 1, 4, 5);
		}
		else
		{
			GetV(static_cast<u32>(res.lo)); S(DEMOTE);
		}
	};
	if (!isAcc)
	{
		if (!lo)
		{
			GetV(static_cast<u32>(res.hi)); S(DEMOTE); const u32 t = SetNewV();
			GetV(t); GetV(t); Shuffle(0, 1, 0, 1);
		}
		else
		{
			demote();
		}
		words = SetNewV();
	}

	u32 mac = 0, sticky = 0;
	if (flags)
	{
		GetV(static_cast<u32>(resHi));
		SignZero();
		mac = SetNewV();
		if (accumulate)
		{
			if (one)
			{
				// A denormal fs is a zero product.
				VF(u.fs); Vs(0x80000000u); S(V_AND);
				VF(u.fs); Shift(I32X4_SHL, 1); Vs(0x01000000); S(I32X4_LT_U); Shift(I32X4_SHR_U, 31); S(V_OR);
			}
			else
			{
				GetV(static_cast<u32>(prodHi));
				SignZero();
			}
			GetV(mac); S(V_OR);
			if (mask != 0xF)
			{
				Lanes(mask);
				S(V_AND);
			}
			sticky = SetNewV();
		}
		else
		{
			if (mask != 0xF)
			{
				GetV(mac);
				Lanes(mask);
				S(V_AND);
				SetV(mac);
			}
			sticky = mac;
		}
	}

	// The lanes the fast way cannot settle go through the model.
	if (bad >= 0)
	{
	GetV(static_cast<u32>(bad));
	S(V_ANY);
	B(0x04); B(0x40);
	{
		I32(static_cast<s32>(static_cast<u32>(kind) | (mask << 8) | (isAcc ? 0x1000u : 0u)));
		if (cross)
			GetV(static_cast<u32>(aWords));
		else
			VF(u.fs);
		if (cross)
		{
			GetV(static_cast<u32>(bWords));
		}
		else if (isReg)
		{
			VF(u.ft);
		}
		else if (u.form == FtForm::I || u.form == FtForm::Q)
		{
			GetI(u.form == FtForm::I ? static_cast<u32>(I_I) : I_Q + (o.readQ & 1));
			S(I32X4_SPLAT);
		}
		else
		{
			VF(u.ft);
			VF(u.ft);
			Shuffle(u.bc, u.bc, u.bc, u.bc);
		}
		if (accumulate)
		{
			GetV(V_ACC);
			GetV(V_ACC + 1);
		}
		else
		{
			Vs(0);
			Vs(0);
		}
		Call(F_SLOW);
		if (isAcc)
		{
			B(0x1A);
			if (lo) { LoadCtxV(offsetof(Ctx, slowAcc)); SetV(static_cast<u32>(res.lo)); }
			if (hi) { LoadCtxV(offsetof(Ctx, slowAcc) + 16); SetV(static_cast<u32>(res.hi)); }
			HiWords(res, lo, hi);
			SetV(static_cast<u32>(resHi));
		}
		else
		{
			SetV(words);
			if (lo) { GetV(words); S(PROMOTE); SetV(static_cast<u32>(res.lo)); }
			if (hi) { GetV(words); GetV(words); Shuffle(2, 3, 2, 3); S(PROMOTE); SetV(static_cast<u32>(res.hi)); }
		}
		if (flags)
		{
			LoadCtxV(offsetof(Ctx, slowMac));
			SetV(mac);
			LoadCtxV(offsetof(Ctx, slowSticky));
			if (doS && n.stickySet && n.endStickySet)
			{
				GetV(V_STICKY);
				S(V_OR);
				SetV(V_STICKY);
			}
			else
			{
				SetV(sticky == mac ? mac : sticky);
			}
		}
	}
	B(0x0B);
	}

	if (flags)
		commit([&] { GetV(mac); }, [&](u32) { GetV(sticky); });

	if (isAcc)
	{
		SetAcc(res, mask);
		m_accSeen = accumulate ? m_accSeen : mask;
		m_accOdd = range;
		m_accHi = resHi;
		m_accHiLanes = mask;
	}
	else if (fd)
	{
		GetV(words);
		SetVF(fd, mask);
		if (mask == 0xF)
			m_wide[fd] = res;
		else if (mask == 0xE || mask == 0xC)
			m_wide[fd].lo = res.lo;
	}
}

// ---------------------------------------------------------------------------------------------------------------------
//  Flags
// ---------------------------------------------------------------------------------------------------------------------

void Gen::WithDivBits(u32 sticky)
{
	GetV(sticky); Vc(~0x30u, ~0u, ~0u, ~0u); S(V_AND);
	Vs(0); GetI(I_DIVFLAG); I32(0xC30); B(0x71); S(I32X4_REPLACE); B(0);
	S(V_OR);
}

void Gen::DivSet(const vuaot::MvuOp& o, bool immediate, bool all)
{
	const u32 write = o.sFlag.write & 3;
	const u32 from = immediate ? (o.sFlag.lastWrite & 3) : ((o.sFlag.doFlag || o.lOp.isFSSET) ? write : (o.sFlag.lastWrite & 3));
	GetV(V_STATUS_MAC + from);
	const u32 mac = SetNewV();
	WithDivBits(V_STICKY);
	SetV(V_STICKY);
	if (immediate)
	{
		for (u32 k = 0; k < 4; k++)
		{
			if (all)
			{
				GetV(V_STICKY); SetV(V_STATUS_STICKY + k);
				GetV(mac); SetV(V_STATUS_MAC + k);
			}
			else
			{
				WithDivBits(V_STATUS_STICKY + k);
				SetV(V_STATUS_STICKY + k);
			}
		}
	}
	GetV(V_STICKY); SetV(V_STATUS_STICKY + write);
	GetV(mac); SetV(V_STATUS_MAC + write);
}

void Gen::StatusWord(u32 sticky, u32 mac)
{
	const auto any = [&](u32 v) {
		GetV(v); GetV(v); GetV(v); Shuffle(2, 3, 0, 1); S(V_OR);
		const u32 h = SetNewV();
		GetV(h); GetV(h); GetV(h); Shuffle(1, 0, 3, 2); S(V_OR); S(I32X4_EXTRACT); B(0);
		const u32 x = SetNewI();
		GetI(x); I32(1); B(0x71);
		GetI(x); I32(31); B(0x76); I32(1); B(0x74); B(0x72);
		GetI(x); I32(6); B(0x71); I32(1); B(0x74); B(0x72);
	};
	any(mac);
	any(sticky);
	I32(6); B(0x74); B(0x72);
	GetV(sticky); S(I32X4_EXTRACT); B(0); I32(0xFF0); B(0x71); B(0x72);
}

void Gen::MacWord(u32 v)
{
	GetV(v); Vs(1); S(V_AND);
	GetV(v); Shift(I32X4_SHR_U, 31); Shift(I32X4_SHL, 4); S(V_OR);
	GetV(v); Vs(2); S(V_AND); Shift(I32X4_SHL, 7); S(V_OR);
	GetV(v); Vs(4); S(V_AND); Shift(I32X4_SHL, 10); S(V_OR);
	Vc(8, 4, 2, 1); S(I32X4_MUL);
	const u32 h = SetNewV();
	GetV(h); GetV(h); GetV(h); Shuffle(2, 3, 0, 1); S(V_OR);
	const u32 q = SetNewV();
	GetV(q); GetV(q); GetV(q); Shuffle(1, 0, 3, 2); S(V_OR); S(I32X4_EXTRACT); B(0);
}

// ---------------------------------------------------------------------------------------------------------------------
//  Instructions
// ---------------------------------------------------------------------------------------------------------------------

void Gen::Upper(const Node& n, const vuaot::MvuOp& o, const vuaot::InstPair& p)
{
	const vuaot::UpperInst& u = p.upper;
	switch (u.cls)
	{
		case UClass::None:
		case UClass::Bad:
			return;
		case UClass::FmacA:
		case UClass::FmacB:
		case UClass::FmacC:
		case UClass::FmacD:
		{
			if (u.kind != FmacKind::Max && u.kind != FmacKind::Mini)
			{
				Fmac(n, o, u, u.kind, u.isAcc, false);
				return;
			}
			if (u.fd == 0)
				return;
			const bool isMax = u.kind == FmacKind::Max;
			VF(u.fs);
			const u32 a = SetNewV();
			if (u.form == FtForm::Reg)
			{
				VF(u.ft);
			}
			else if (u.form == FtForm::Bc)
			{
				VF(u.ft); VF(u.ft); Shuffle(u.bc, u.bc, u.bc, u.bc);
			}
			else
			{
				GetI(I_I); S(I32X4_SPLAT);
			}
			const u32 b = SetNewV();
			GetV(a); GetV(b); S(isMax ? I32X4_MIN_S : I32X4_MAX_S);
			GetV(a); GetV(b); S(isMax ? I32X4_MAX_S : I32X4_MIN_S);
			GetV(a); GetV(b); S(V_AND); Shift(I32X4_SHR_S, 31);
			S(V_SELECT);
			SetVF(u.fd, u.mask);
			return;
		}
		case UClass::Opmula:
			Fmac(n, o, u, FmacKind::Mul, true, true);
			return;
		case UClass::Opmsub:
			Fmac(n, o, u, FmacKind::Msub, false, true);
			return;
		case UClass::Fmac2:
		{
			if (u.ft == 0)
				return;
			const auto ftoi = [&](u32 shift) {
				VF(u.fs);
				const u32 v = SetNewV();
				Vs(0x7FFFFFFF); GetV(v); Shift(I32X4_SHR_S, 31); S(V_XOR);
				GetV(v);
				if (shift)
				{
					Vs(0x3F800000 + (shift << 23)); S(F32X4_MUL);
				}
				S(TRUNC_F32);
				GetV(v); Vs(0x7FFFFFFF); S(V_AND); Vs(0x4F000000 - (shift << 23)); S(I32X4_GE_S);
				S(V_SELECT);
				SetVF(u.ft, u.mask);
			};
			const auto itof = [&](u32 shift) {
				VF(u.fs);
				const u32 v = SetNewV();
				const auto half = [&] {
					S(F64_FROM_I32);
					if (shift)
					{
						const u32 e = (1023u - shift) << 20;
						Vc(0, e, 0, e); S(F64X2_MUL);
					}
					Vc(0xE0000000u, ~0u, 0xE0000000u, ~0u); S(V_AND); S(DEMOTE);
				};
				GetV(v); half();
				GetV(v); GetV(v); Shuffle(2, 3, 2, 3); half();
				Shuffle(0, 1, 4, 5);
				SetVF(u.ft, u.mask);
			};
			switch (u.op)
			{
				case UOp::ABS: VF(u.fs); Vs(0x7FFFFFFF); S(V_AND); SetVF(u.ft, u.mask); return;
				case UOp::FTOI0: ftoi(0); return;
				case UOp::FTOI4: ftoi(4); return;
				case UOp::FTOI12: ftoi(12); return;
				case UOp::FTOI15: ftoi(15); return;
				case UOp::ITOF0: itof(0); return;
				case UOp::ITOF4: itof(4); return;
				case UOp::ITOF12: itof(12); return;
				case UOp::ITOF15: itof(15); return;
				default: return;
			}
		}
		case UClass::Clip:
		{
			if (!o.cFlag.doFlag)
				return;
			// A denormal ft.w counts as the largest denormal.
			Word(u.ft, 3);
			I32(0x7FFFFFFF); B(0x71);
			const u32 w = SetNewI();
			GetI(w); I32(0x007FFFFF); GetI(w); I32(0x00800000); B(0x4F); B(0x1B);
			S(I32X4_SPLAT);
			const u32 lim = SetNewV();
			VF(u.fs); GetV(lim); S(I32X4_GT_S); Vc(1, 4, 16, 0); S(V_AND);
			VF(u.fs); Vs(0x80000000u); S(V_XOR); GetV(lim); S(I32X4_GT_S); Vc(2, 8, 32, 0); S(V_AND);
			S(V_OR);
			const u32 h = SetNewV();
			GetV(h); GetV(h); GetV(h); Shuffle(2, 3, 0, 1); S(V_OR);
			const u32 q = SetNewV();
			GetV(q); GetV(q); GetV(q); Shuffle(1, 0, 3, 2); S(V_OR); S(I32X4_EXTRACT); B(0);
			GetI(I_CLIP + (o.cFlag.lastWrite & 3)); I32(6); B(0x74); B(0x72); I32(0xFFFFFF); B(0x71);
			SetI(I_CLIP + (o.cFlag.write & 3));
			return;
		}
	}
}

// The byte address of a quadword of data memory, from cfg.mem.
void Gen::Address(u32 is, s32 imm)
{
	if (is == 0)
	{
		I32((imm & 0x3FF) << 4);
		return;
	}
	VI(is);
	if (imm)
	{
		I32(imm);
		B(0x6A);
	}
	I32(0x3FF); B(0x71); I32(4); B(0x74);
}

// Quotients and roots chopped, which can be the lowest bit off what the divider makes. Zeros, the largest numbers and
// quotients out of range go to the exact way.
void Gen::DivideFast(const vuaot::MvuOp& o, const vuaot::LowerInst& l)
{
	const bool div = l.op == LOp::DIV, root = l.op != LOp::DIV, over = l.op != LOp::SQRT;
	u32 fs = 0;
	if (over)
	{
		Word(l.fs, l.fsf);
		fs = SetNewI();
	}
	Word(l.ft, l.ftf);
	const u32 ft = SetNewI();
	const auto exponent = [&](u32 x) { GetI(x); I32(23); B(0x76); I32(0xFF); B(0x71); };
	const auto normal = [&](u32 x) { exponent(x); I32(1); B(0x6B); I32(254); B(0x49); };
	const auto wide = [&](u32 x, bool positive) {
		GetI(x);
		if (positive)
		{
			I32(0x7FFFFFFF); B(0x71);
		}
		B(0xBE); B(0xBB);
	};
	const auto chop = [&] { B(0xBD); B(0x42); Sleb(c, ~0x1FFFFFFFll); B(0x83); B(0xBF); };

	normal(ft);
	if (over)
	{
		normal(fs);
		B(0x71);
		exponent(fs); exponent(ft);
		if (root)
		{
			I32(1); B(0x76); // the root's exponent is about half
		}
		B(0x6B); I32(div ? 125 : 60); B(0x6A); I32(div ? 253 : 250); B(0x49);
		B(0x71);
	}
	B(0x04); B(0x7F);
	{
		if (div)
		{
			wide(fs, false); wide(ft, false); B(0xA3);
		}
		else
		{
			if (over)
				wide(fs, false);
			wide(ft, true); B(0x9F);
			if (over)
			{
				chop(); B(0xA3);
			}
		}
		chop(); B(0xB6); B(0xBC);
		if (root)
		{
			GetI(ft); I32(31); B(0x76); I32(0x410); B(0x6C);
		}
		else
		{
			I32(0);
		}
		SetI(I_DIVFLAG);
	}
	B(0x05);
	{
		if (over)
			GetI(fs);
		GetI(ft);
		Call(div ? F_DIV : over ? F_RSQRT : F_SQRT);
		LoadCtx(offsetof(Ctx, divFlag));
		SetI(I_DIVFLAG);
	}
	B(0x0B);
	SetI(I_Q + (o.writeQ & 1));
	WroteQ(o.writeQ & 1);
}

// 1 / ft: chopped, and one up where the table of the divider's answers says so. What is not in it yet, and what has no
// normal answer, is left to the call.
void Gen::Reciprocal(const vuaot::MvuOp& o, const vuaot::LowerInst& l)
{
	Word(l.ft, l.ftf);
	const u32 ft = SetNewI();
	GetI(ft); I32(2); B(0x76); I32(0x1FFFFF); B(0x71);
	Mem(0x2D, 0, cfg.recip);
	GetI(ft); I32(3); B(0x71); I32(1); B(0x74); B(0x76); I32(3); B(0x71);
	const u32 up = SetNewI();
	GetI(up); I32(0); B(0x47);
	GetI(ft); I32(23); B(0x76); I32(0xFF); B(0x71); I32(1); B(0x6B); I32(250); B(0x49);
	B(0x71);
	B(0x04); B(0x7F);
	{
		B(0x44); // 1.0
		for (int i = 0; i < 6; i++)
			B(0);
		B(0xF0); B(0x3F);
		GetI(ft); B(0xBE); B(0xBB); B(0xA3);
		B(0xBD); B(0x42); Sleb(c, ~0x1FFFFFFFll); B(0x83); B(0xBF); B(0xB6); B(0xBC);
		GetI(up); B(0x6A); I32(1); B(0x6B);
		I32(0);
		SetI(I_DIVFLAG);
	}
	B(0x05);
	{
		I32(0x3F800000);
		GetI(ft);
		Call(F_DIV);
		LoadCtx(offsetof(Ctx, divFlag));
		SetI(I_DIVFLAG);
	}
	B(0x0B);
	SetI(I_Q + (o.writeQ & 1));
	WroteQ(o.writeQ & 1);
}

void Gen::Lower(const Node& n, const vuaot::MvuOp& o, const vuaot::InstPair& p)
{
	if (o.lOp.isNOP || o.uOp.iBit)
		return;
	const vuaot::LowerInst& l = p.lower;
	const auto load = [&](u32 ft) {
		SMem(V_LOAD, cfg.mem);
		SetVF(ft, l.mask);
	};
	const auto store = [&] { // the address is on the stack
		if (l.mask == 0xF)
		{
			VF(l.fs);
			SMem(V_STORE, cfg.mem);
			return;
		}
		const u32 at = SetNewI();
		GetI(at);
		VF(l.fs);
		GetI(at); SMem(V_LOAD, cfg.mem);
		Lanes(l.mask);
		S(V_SELECT);
		SMem(V_STORE, cfg.mem);
	};
	const auto stores = [&](u32 at) { // a VI register to the words of mask
		for (u32 k = 0; k < 4; k++)
		{
			if (l.mask & (8u >> k))
			{
				GetI(at);
				VI16(l.it);
				Mem(0x36, 2, cfg.mem + k * 4);
			}
		}
	};
	const u32 ilwLane = [&] {
		const u32 x = (l.word >> 24) & 1, y = (l.word >> 23) & 1, z = (l.word >> 22) & 1;
		return (x | y | z) ? ((z << 1) | y) : 3u;
	}();
	const auto flag = [&](u32 r) { SetVI(r); };

	switch (l.op)
	{
		case LOp::LQ:
			if (o.lOp.noWriteVF || l.ft == 0)
				return;
			Address(l.is, l.imm11);
			load(l.ft);
			return;
		case LOp::LQI:
		case LOp::LQD:
		{
			const u32 ft = o.lOp.noWriteVF ? 0u : l.ft;
			BackupVI(o, l.is);
			if (l.op == LOp::LQD && l.is)
			{
				VI(l.is); I32(1); B(0x6B); SetVI(l.is);
			}
			if (ft)
			{
				Address(l.is, l.op == LOp::LQD && !l.is ? -1 : 0);
				load(ft);
			}
			if (l.op == LOp::LQI && l.is)
			{
				VI(l.is); I32(1); B(0x6A); SetVI(l.is);
			}
			return;
		}
		case LOp::SQ:
			Address(l.it, l.imm11);
			store();
			return;
		case LOp::SQI:
		case LOp::SQD:
			BackupVI(o, l.it);
			if (l.op == LOp::SQD && l.it)
			{
				VI(l.it); I32(1); B(0x6B); SetVI(l.it);
			}
			Address(l.it, l.op == LOp::SQD && !l.it ? -1 : 0);
			store();
			if (l.op == LOp::SQI && l.it)
			{
				VI(l.it); I32(1); B(0x6A); SetVI(l.it);
			}
			return;
		case LOp::ILW:
		case LOp::ILWR:
			if (l.it == 0)
				return;
			BackupVI(o, l.it);
			Address(l.is, l.op == LOp::ILW ? l.imm11 : 0);
			Mem(0x2F, 1, cfg.mem + ilwLane * 4);
			SetVI(l.it);
			return;
		case LOp::ISW:
		case LOp::ISWR:
		{
			Address(l.is, l.op == LOp::ISW ? l.imm11 : 0);
			const u32 at = SetNewI();
			stores(at);
			return;
		}
		case LOp::MOVE:
			if (o.lOp.noWriteVF || l.ft == 0)
				return;
			VF(l.fs);
			SetVF(l.ft, l.mask);
			return;
		case LOp::MR32:
			if (o.lOp.noWriteVF || l.ft == 0)
				return;
			VF(l.fs); VF(l.fs); Shuffle(1, 2, 3, 0);
			SetVF(l.ft, l.mask);
			return;
		case LOp::MFIR:
			if (o.lOp.noWriteVF || l.ft == 0)
				return;
			VIs(l.is);
			MaskedWord(l.ft, l.mask);
			return;
		case LOp::MTIR:
			if (l.it == 0)
				return;
			BackupVI(o, l.it);
			Word(l.fs, l.fsf);
			SetVI(l.it);
			return;
		case LOp::IADD:
		case LOp::ISUB:
		case LOp::IAND:
		case LOp::IOR:
			if (l.id == 0)
				return;
			BackupVI(o, l.id);
			VI(l.is);
			VI(l.it);
			B(l.op == LOp::IADD ? 0x6A : l.op == LOp::ISUB ? 0x6B : l.op == LOp::IAND ? 0x71 : 0x72);
			SetVI(l.id);
			return;
		case LOp::IADDI:
		case LOp::IADDIU:
		case LOp::ISUBIU:
			if (l.it == 0)
				return;
			BackupVI(o, l.it);
			VI(l.is);
			Number(l.op == LOp::IADDI ? static_cast<s32>(l.imm5) : l.op == LOp::IADDIU ? static_cast<s32>(l.imm15) : -static_cast<s32>(l.imm15));
			B(0x6A);
			SetVI(l.it);
			return;
		case LOp::FCAND:
			GetI(I_CLIP + (o.cFlag.read & 3)); I32(static_cast<s32>(l.imm24 & 0xFFFFFF)); B(0x71); I32(0); B(0x47);
			flag(1);
			return;
		case LOp::FCEQ:
			GetI(I_CLIP + (o.cFlag.read & 3)); I32(static_cast<s32>(l.imm24)); B(0x46);
			flag(1);
			return;
		case LOp::FCOR:
			GetI(I_CLIP + (o.cFlag.read & 3)); I32(static_cast<s32>(l.imm24)); B(0x72); I32(0xFFFFFF); B(0x46);
			flag(1);
			return;
		case LOp::FCGET:
			if (l.it == 0)
				return;
			GetI(I_CLIP + (o.cFlag.read & 3)); I32(0xFFF); B(0x71);
			SetVI(l.it);
			return;
		case LOp::FCSET:
			I32(static_cast<s32>(l.imm24 & 0xFFFFFF));
			SetI(I_CLIP + (o.cFlag.write & 3));
			return;
		case LOp::FMAND:
		case LOp::FMOR:
			if (l.it == 0)
				return;
			MacWord(V_MAC + (o.mFlag.read & 3));
			VI(l.is);
			B(l.op == LOp::FMAND ? 0x71 : 0x72);
			SetVI(l.it);
			return;
		case LOp::FMEQ:
			if (l.it == 0)
				return;
			MacWord(V_MAC + (o.mFlag.read & 3));
			VI16(l.is); B(0x46);
			SetVI(l.it);
			return;
		case LOp::FSAND:
		case LOp::FSEQ:
		case LOp::FSOR:
			if (l.it == 0)
				return;
			StatusWord(V_STATUS_STICKY + (o.sFlag.read & 3), V_STATUS_MAC + (o.sFlag.read & 3));
			I32(static_cast<s32>(l.imm12));
			B(l.op == LOp::FSAND ? 0x71 : l.op == LOp::FSEQ ? 0x46 : 0x72);
			SetVI(l.it);
			return;
		case LOp::FSSET:
		{
			const u32 write = o.sFlag.write & 3;
			GetV(V_STATUS_MAC + (o.sFlag.doFlag ? write : (o.sFlag.lastWrite & 3)));
			SetV(V_STATUS_MAC + write);
			GetV(V_STICKY); Vc(0x30, 0, 0, 0); S(V_AND); Vc(l.imm12 & 0xFC0u, 0, 0, 0); S(V_OR);
			TeeV(V_STICKY);
			SetV(V_STATUS_STICKY + write);
			return;
		}
		case LOp::DIV:
		case LOp::SQRT:
		case LOp::RSQRT:
			if (cfg.fast)
			{
				DivideFast(o, l);
				return;
			}
			if (l.op == LOp::DIV && l.fs == 0 && l.fsf == 3)
			{
				Reciprocal(o, l);
				return;
			}
			if (l.op != LOp::SQRT)
				Word(l.fs, l.fsf);
			Word(l.ft, l.ftf);
			Call(l.op == LOp::DIV ? F_DIV : l.op == LOp::SQRT ? F_SQRT : F_RSQRT);
			SetI(I_Q + (o.writeQ & 1));
			LoadCtx(offsetof(Ctx, divFlag));
			SetI(I_DIVFLAG);
			WroteQ(o.writeQ & 1);
			return;
		case LOp::MFP:
			if (o.lOp.noWriteVF || l.ft == 0)
				return;
			GetI(I_P + (o.readP & 1));
			MaskedWord(l.ft, l.mask);
			return;
		case LOp::ESADD: case LOp::ERSADD: case LOp::ELENG: case LOp::ERLENG: case LOp::EATAN: case LOp::EATANxy: case LOp::EATANxz:
		case LOp::ESUM: case LOp::ERCPR: case LOp::ESQRT: case LOp::ERSQRT: case LOp::ESIN: case LOp::EEXP:
			I32(static_cast<s32>(static_cast<u32>(l.op) | (l.fsf << 8)));
			VF(l.fs);
			Call(F_EFU);
			SetI(I_P + (o.writeP & 1));
			return;
		case LOp::RINIT:
			Word(l.fs, l.fsf); I32(0x7FFFFF); B(0x71); I32(0x3F800000); B(0x72);
			SetI(I_R);
			return;
		case LOp::RXOR:
			Word(l.fs, l.fsf); GetI(I_R); B(0x73); I32(0x7FFFFF); B(0x71); I32(0x3F800000); B(0x72);
			SetI(I_R);
			return;
		case LOp::RGET:
			if (o.lOp.noWriteVF || l.ft == 0)
				return;
			GetI(I_R);
			MaskedWord(l.ft, l.mask);
			return;
		case LOp::RNEXT:
			GetI(I_R); I32(1); B(0x74);
			GetI(I_R); I32(4); B(0x76); GetI(I_R); I32(22); B(0x76); B(0x73); I32(1); B(0x71);
			B(0x73); I32(0x7FFFFF); B(0x71); I32(0x3F800000); B(0x72);
			SetI(I_R);
			if (!o.lOp.noWriteVF && l.ft)
			{
				GetI(I_R);
				MaskedWord(l.ft, l.mask);
			}
			return;
		case LOp::XTOP:
		case LOp::XITOP:
			if (l.it == 0)
				return;
			BackupVI(o, l.it);
			LoadCtx(l.op == LOp::XTOP ? offsetof(Ctx, top) : offsetof(Ctx, itop));
			if (l.op == LOp::XITOP)
			{
				I32(0x3FF); B(0x71);
			}
			SetVI(l.it);
			return;
		case LOp::XGKICK:
			LoadCtx(offsetof(Ctx, kickAddr)); I32(0); B(0x4E);
			B(0x04); B(0x40);
			Call(F_KICK);
			B(0x0B);
			StoreCtx(offsetof(Ctx, kickAddr), [&] { VI16(l.is); });
			return;
		case LOp::BAL:
			if (l.it == 0)
				return;
			BackupVI(o, l.it);
			Number(n.link >= 0 ? n.link : static_cast<s32>((p.pc + 16u) / 8u));
			SetVI(l.it);
			return;
		case LOp::JR:
		case LOp::JALR:
			VI(l.is); I32(3); B(0x74); I32(0x3FF8); B(0x71);
			SetI(I_JUMP);
			if (l.op == LOp::JALR && l.it)
			{
				BackupVI(o, l.it);
				Number(static_cast<s32>((p.pc + 16u) / 8u));
				SetVI(l.it);
			}
			return;
		case LOp::IBEQ:
		case LOp::IBNE:
		{
			const auto reg = [&](u32 r, bool old) { if (old) GetI(I_VIBACKUP); else VI(r); };
			reg(l.is, o.lOp.memReadIs);
			reg(l.it, o.lOp.memReadIt);
			B(0x73); I32(0xFFFF); B(0x71);
			if (l.op == LOp::IBEQ)
				B(0x45);
			SetI(I_TAKEN);
			return;
		}
		case LOp::IBLTZ:
		case LOp::IBGTZ:
		case LOp::IBLEZ:
		case LOp::IBGEZ:
			if (o.lOp.memReadIs)
			{
				GetI(I_VIBACKUP);
				B(0xC1);
			}
			else
			{
				VIs(l.is);
			}
			I32(0);
			B(l.op == LOp::IBLTZ ? 0x48 : l.op == LOp::IBGTZ ? 0x4A : l.op == LOp::IBLEZ ? 0x4C : 0x4E);
			SetI(I_TAKEN);
			return;
		default:
			return;
	}
}

// ---------------------------------------------------------------------------------------------------------------------
//  Blocks
// ---------------------------------------------------------------------------------------------------------------------

void Gen::EndE(const Node& n)
{
	const vuaot::BlockResult& br = n.br;
	const u32 fs = vuaot::GetLastFlagInst(br.entry, br.mFC.xStatus, 0, 1) & 3;
	const u32 fc = vuaot::GetLastFlagInst(br.entry, br.mFC.xClip, 2, 1) & 3;
	const u32 q = (br.qLane ^ (br.end.q ? 1 : 0)) & 1, p = (br.pLane ^ (br.end.p ? 1 : 0)) & 1;
	GetI(I_CYCLES); I32(static_cast<s32>(n.drain)); B(0x6A); SetI(I_CYCLES);
	StoreCtx(offsetof(Ctx, endStatus), [&] {
		StatusWord(V_STATUS_STICKY + fs, V_STATUS_MAC + fs);
		if (br.end.q > 4)
		{
			I32(0xFCF); B(0x71); GetI(I_DIVFLAG); I32(0xC30); B(0x71); B(0x72);
		}
	});
	StoreCtx(offsetof(Ctx, endMac), [&] { MacWord(V_LASTMAC); });
	StoreCtx(offsetof(Ctx, endClip), [&] { GetI(I_CLIP + fc); });
	StoreCtx(offsetof(Ctx, endQ), [&] { GetI(I_Q + q); });
	StoreCtx(offsetof(Ctx, endP), [&] { GetI(I_P + p); });
	StoreCtx(offsetof(Ctx, endTPC), [&] { I32(static_cast<s32>(br.endTPC)); });
	Br(Label::ExitE, -1);
}

void Gen::Body(int index)
{
	const size_t start = c.size(), outer = std::exchange(m_inner, 0);
	Instructions(index);
	const size_t all = c.size() - start;
	sizes.resize(g.nodes.size() + 1);
	sizes[index] = static_cast<u32>(all - m_inner);
	m_inner = outer + all;
}

void Gen::Instructions(int index)
{
	if (index == static_cast<int>(g.nodes.size()))
	{
		const auto label = [&](int node) {
			for (size_t i = m_labels.size(); i-- > 0;)
			{
				if (m_labels[i].kind == Label::Block && m_labels[i].node == node)
					return m_labels.size() - 1 - i;
			}
			__builtin_trap();
		};
		GetI(I_NODE);
		B(0x0E);
		Leb(c, g.doors.size() + 1);
		Leb(c, label(0));
		for (const int d : g.doors)
			Leb(c, label(d));
		Leb(c, label(0));
		return;
	}
	const Node& n = *g.nodes[index];
	if (n.fallback)
	{
		Number(static_cast<s32>(n.pc));
		SetI(I_NEXTPC);
		LeaveJ(index, true);
		return;
	}
	const vuaot::BlockResult& br = n.br;
	ForgetForms();
	if (cfg.fast)
		m_ok = m_limits[index];
	const u32 baseI = m_topI, baseV = m_topV;

	for (u32 i = 0; i < br.count; i++)
	{
		const vuaot::MvuOp& o = br.ops[i];
		const vuaot::InstPair& p = br.insts[i];
		const u32 div = n.div[i];
		if (div & kDivLand)
		{
			for (u32 k = 0; k < 4; k++)
			{
				if (!(div & (16u << k)))
				{
					WithDivBits(V_STATUS_STICKY + k);
					SetV(V_STATUS_STICKY + k);
				}
			}
		}
		const bool atOnce = div & kDivAtOnce, inStall = div & kDivInStall;
		if (atOnce)
			DivSet(o, true, div & kDivAll);

		const auto divSet = [&] { if (o.doDivFlag && !atOnce) DivSet(o, false, false); };
		if (o.lOp.isNOP)
		{
			Upper(n, o, p);
			divSet();
			if (o.uOp.iBit)
			{
				I32(static_cast<s32>(p.lower.word));
				SetI(I_I);
				m_ftI = m_oddI = -1;
			}
		}
		else if (!o.swapOps)
		{
			Upper(n, o, p);
			if (!o.lOp.isFSSET || inStall)
				divSet();
			Lower(n, o, p);
			if (o.lOp.isFSSET && !inStall)
				divSet();
		}
		else if (o.backupVF)
		{
			const u32 r = o.lOp.VF_write.reg;
			VF(r); SetV(V_BACKUP);
			Lower(n, o, p);
			VF(r); const u32 t = SetNewV();
			GetV(V_BACKUP); SetV(V_VF + r); WroteVF(r);
			GetV(t); SetV(V_BACKUP);
			Upper(n, o, p);
			divSet();
			GetV(V_BACKUP); SetV(V_VF + r); WroteVF(r);
		}
		else
		{
			const bool first = inStall && o.lOp.isFSSET;
			if (first)
				divSet();
			Lower(n, o, p);
			Upper(n, o, p);
			if (!first)
				divSet();
		}
		if (o.doXGKICK && (o.uOp.iBit || p.lower.op != LOp::XGKICK))
			Call(F_KICK);
		if (cfg.fast)
			StepLimits(m_ok, o, p);
	}

	if (br.endKind == BlockEnd::EBit)
	{
		EndE(n);
	}
	else
	{
		// The rings in the order the next block numbers them.
		const auto move = [&](const u8* order, auto get, auto set) {
			for (u32 k = 0; k < 4; k++)
			{
				if (order[k] != k)
					get(order[k]);
			}
			for (int k = 3; k >= 0; k--)
			{
				if (order[k] != k)
					set(static_cast<u32>(k));
			}
		};
		if (n.remap & 1)
		{
			move(n.sOrder, [&](u32 k) { GetV(V_STATUS_STICKY + k); }, [&](u32 k) { SetV(V_STATUS_STICKY + k); });
			move(n.sOrder, [&](u32 k) { GetV(V_STATUS_MAC + k); }, [&](u32 k) { SetV(V_STATUS_MAC + k); });
		}
		if (n.remap & 2)
			move(n.mOrder, [&](u32 k) { GetV(V_MAC + k); }, [&](u32 k) { SetV(V_MAC + k); });
		if (n.remap & 4)
			move(n.cOrder, [&](u32 k) { GetI(I_CLIP + k); }, [&](u32 k) { SetI(I_CLIP + k); });
		if (n.qLane) { GetI(I_Q); GetI(I_Q + 1); SetI(I_Q); SetI(I_Q + 1); }
		if (n.pLane) { GetI(I_P); GetI(I_P + 1); SetI(I_P); SetI(I_P + 1); }
		m_topI = baseI;
		m_topV = baseV;
		switch (br.endKind)
		{
			case BlockEnd::Branch:
				Go(index, n.taken, n.takenPiece, br.takenPC, n.takenCycles);
				break;
			case BlockEnd::CondBranch:
				GetI(I_TAKEN);
				B(0x04); B(0x40);
				m_labels.push_back({Label::If, -1});
				Go(index, n.taken, n.takenPiece, br.takenPC, n.takenCycles);
				B(0x05);
				Go(index, n.fall, n.fallPiece, br.fallPC, n.fallCycles);
				m_labels.pop_back();
				B(0x0B);
				B(0x00); // both arms leave
				break;
			default:
				for (const Node::Jump& j : n.jumps)
				{
					if (j.to < 0)
						continue;
					GetI(I_JUMP); Number(static_cast<s32>(j.pc)); B(0x46);
					B(0x04); B(0x40);
					m_labels.push_back({Label::If, -1});
					Go(index, j.to, j.piece, j.pc, j.cycles);
					m_labels.pop_back();
					B(0x0B);
				}
				GetI(I_JUMP);
				SetI(I_NEXTPC);
				LeaveJ(index, false);
				break;
		}
	}
	m_topI = baseI;
	m_topV = baseV;
}

void Gen::Br(int kind, int node)
{
	for (size_t i = m_labels.size(); i-- > 0;)
	{
		if (m_labels[i].kind == kind && m_labels[i].node == node)
		{
			B(0x0C);
			Leb(c, m_labels.size() - 1 - i);
			return;
		}
	}
	__builtin_trap();
}

void Gen::Go(int from, int to, int piece, u32 pc, u32 cycles)
{
	const Node* n = to >= 0 ? g.nodes[from].get() : nullptr;
	if (n && std::find(n->over.begin(), n->over.end(), to) != n->over.end())
	{
		TooLong();
		GetI(I_CYCLES); I32(static_cast<s32>(cycles)); B(0x6A); SetI(I_CYCLES);
		I32(static_cast<s32>(std::find(g.doors.begin(), g.doors.end(), to) - g.doors.begin()) + 1);
		SetI(I_NODE);
		Br(Label::Loop, g.root);
		return;
	}
	const bool back = to >= 0 && g.num[to] <= g.num[from];
	if (piece >= 0)
	{
		GetI(I_CYCLES); I32(static_cast<s32>(cycles)); B(0x6A); SetI(I_CYCLES);
		I32(piece);
		SetI(I_NODE);
		I32(2);
		SetI(I_EXIT);
		Br(Label::ExitJ, -1);
		return;
	}
	if (to < 0)
	{
		Number(static_cast<s32>(pc));
		SetI(I_NEXTPC);
		LeaveJ(from, false);
		return;
	}
	GetI(I_CYCLES); I32(static_cast<s32>(cycles)); B(0x6A); SetI(I_CYCLES);
	if (back)
	{
		Br(Label::Loop, to);
	}
	else if (g.merge[to])
	{
		Br(Label::Block, to);
	}
	else
	{
		Tree(to);
	}
}

// Structured control flow from the dominator tree, after Ramsey, "Beyond Relooper" (ICFP 2022).
void Gen::Tree(int node)
{
	std::vector<int> follows;
	for (const int k : g.rpo)
	{
		if (k != node && g.idom[k] == node && g.merge[k])
			follows.push_back(k);
	}
	std::reverse(follows.begin(), follows.end());
	if (g.header[node])
	{
		B(0x03); B(0x40);
		m_labels.push_back({Label::Loop, node});
		if (node == g.root && node == static_cast<int>(g.nodes.size()))
		{
			Within(node, follows, 0);
			m_labels.pop_back();
			B(0x0B);
			B(0x00);
			return;
		}
		TooLong();
		Within(node, follows, 0);
		m_labels.pop_back();
		B(0x0B);
		B(0x00);
		return;
	}
	Within(node, follows, 0);
}

void Gen::Within(int node, const std::vector<int>& follows, size_t at)
{
	if (at == follows.size())
	{
		Body(node);
		return;
	}
	B(0x02); B(0x40);
	m_labels.push_back({Label::Block, follows[at]});
	Within(node, follows, at + 1);
	m_labels.pop_back();
	B(0x0B);
	Tree(follows[at]);
}

Bytes Gen::Function()
{
	m_labels = {{Label::ExitJ, -1}, {Label::ExitE, -1}};
	if (g.ids.empty())
	{
		GetI(I_CYCLES); I32(static_cast<s32>(g.nodes[0]->br.cycles)); B(0x6A); SetI(I_CYCLES);
	}
	Tree(g.root);
	B(0x0B); // block ExitE
	Bytes body = std::move(c);
	c.clear();
	m_lastSet = 0;

	const auto everyI = [&](auto f) {
		for (u32 r = 1; r < 16; r++)
			f(I_VI + r, offsetof(Ctx, vi) + r * 4, true);
		for (u32 k = 0; k < 4; k++)
			f(I_CLIP + k, offsetof(Ctx, clip) + k * 4, false);
		for (u32 k = 0; k < 2; k++)
		{
			f(I_Q + k, offsetof(Ctx, q) + k * 4, false);
			f(I_P + k, offsetof(Ctx, p) + k * 4, false);
		}
		f(I_I, offsetof(Ctx, i), true);
		f(I_R, offsetof(Ctx, r), true);
		f(I_DIVFLAG, offsetof(Ctx, divFlag), false);
		f(I_VIBACKUP, offsetof(Ctx, viBackup), false);
		f(I_CYCLES, offsetof(Ctx, cycles), true);
	};
	const auto everyV = [&](auto f) {
		for (u32 r = 1; r < 32; r++)
			f(V_VF + r, offsetof(Ctx, vf) + r * 16, true);
		f(V_ACC, offsetof(Ctx, acc), true);
		f(V_ACC + 1, offsetof(Ctx, acc) + 16, true);
		for (u32 k = 0; k < 4; k++)
		{
			f(V_STATUS_STICKY + k, offsetof(Ctx, status) + k * sizeof(Status), false);
			f(V_STATUS_MAC + k, offsetof(Ctx, status) + k * sizeof(Status) + 16, false);
			f(V_MAC + k, offsetof(Ctx, mac) + k * 16, false);
		}
		f(V_STICKY, offsetof(Ctx, sticky), false);
		f(V_LASTMAC, offsetof(Ctx, lastMac), false);
	};
	const auto save = [&](bool all) {
		everyI([&](u32 l, u32 off, bool always) { if (dirtyI[l] && (all || always)) StoreCtx(off, [&] { GetI(l); if (l > 0 && l < 16) { I32(0xFFFF); B(0x71); } }); });
		everyV([&](u32 l, u32 off, bool always) { if (dirtyV[l] && (all || always)) StoreCtxV(off, [&] { GetV(l); }); });
	};
	const Bytes tail = [&] {
		save(false);
		I32(0);
		B(0x0F);
		B(0x0B); // block ExitJ
		save(true);
		StoreCtx(offsetof(Ctx, nextPC), [&] { GetI(I_NEXTPC); });
		StoreCtx(offsetof(Ctx, exit), [&] { GetI(I_NODE); });
		GetI(I_EXIT);
		B(0x0B);
		m_lastSet = 0;
		return std::exchange(c, {});
	}();
	everyI([&](u32 l, u32 off, bool) { if (usedI[l]) { LoadCtx(off); SetI(l); } });
	everyV([&](u32 l, u32 off, bool) { if (usedV[l]) { LoadCtxV(off); SetV(l); } });
	if (!g.ids.empty())
	{
		LoadCtx(offsetof(Ctx, exit)); I32(0xFFFF); B(0x71);
		SetI(I_NODE);
	}
	for (size_t i = 0; i < m_constants.size(); i++)
	{
		const auto& k = m_constants[i];
		RawConstant(k[0], k[1], k[2], k[3]);
		B(0x21);
		Leb(c, m_ni + V_FIXED + i);
	}
	B(0x02); B(0x40); B(0x02); B(0x40);
	Bytes f;
	Leb(f, 2);
	Leb(f, m_ni);
	f.push_back(0x7F);
	Leb(f, m_nv);
	f.push_back(0x7B);
	f.insert(f.end(), c.begin(), c.end());
	f.insert(f.end(), body.begin(), body.end());
	f.insert(f.end(), tail.begin(), tail.end());
	return f;
}

static void Section(Bytes& out, u8 id, const Bytes& body)
{
	out.push_back(id);
	Leb(out, body.size());
	out.insert(out.end(), body.begin(), body.end());
}
static void Name(Bytes& b, const char* s)
{
	const std::string x = s;
	Leb(b, x.size());
	b.insert(b.end(), x.begin(), x.end());
}
} // namespace

Result Translate(const u8* micro, u32 pc, const vuaot::PipeState& entry, bool stickySet, const Config& cfg)
{
	Graph g = BuildGraph(micro, pc, entry, stickySet, cfg);
	Merge(g, cfg.maxNodes);
	Order(g);
	const std::vector<Limits> limits = cfg.fast ? FindLimits(g) : std::vector<Limits>{};
	Result r;
	for (const auto& n : g.nodes)
	{
		r.nodes.push_back({n->pc, n->stickySet, n->endStickySet, n->fallback, n->entry, n->br.end, n->fallback ? ~0u : JumpPC(*n)});
		r.pairs += n->br.count;
	}
	for (size_t i = 0; i < g.nodes.size(); i++)
		r.loops += g.header[i];
	r.explored = g.explored;
	r.irreducible = g.irreducible;
	r.readMask = std::move(g.readMask);

	const auto generate = [&](const Graph& of, const std::vector<Limits>& limits, std::vector<u32>* sizes) {
		u32 ni = 0, nv = 0, constants = 0;
		{
			const size_t numbers = r.numbers.size();
			Gen first(of, cfg, limits, r.numbers, 64, 64, 0);
			first.Function();
			r.numbers.resize(numbers);
			ni = first.Ints();
			constants = first.Constants();
			nv = first.Vecs() + constants;
		}
		Gen gen(of, cfg, limits, r.numbers, ni, nv, constants);
		Bytes code = gen.Function();
		if (sizes)
			*sizes = std::move(gen.sizes);
		return code;
	};
	const u32 cyclesFirst = g.nodes[0]->br.cycles;
	std::vector<u32> sizes;
	std::vector<Bytes> functions{generate(g, limits, &sizes)};
	u32 limit = cfg.maxBytes;
	if (functions[0].size() > limit)
	{
		// The entry, the exits and the switch of each piece come on top of its blocks.
		functions.clear();
		r.numbers.clear();
		std::vector<Graph> pieces = Split(g, sizes, limit - 6000);
		for (Graph& p : pieces)
		{
			std::vector<Limits> some;
			for (const int i : p.ids)
			{
				if (cfg.fast)
					some.push_back(limits[i]);
			}
			Order(p);
			functions.push_back(generate(p, some, nullptr));
		}
	}
	r.pieces = functions.size();
	if (functions.size() > 1)
	{
		// Goes from piece to piece until one returns 0 or 1.
		Bytes d{1, 1, 0x7F};
		const auto ctx = [&](u32 off) { d.push_back(0x41); d.push_back(0); return cfg.ctx + off; };
		const auto mem = [&](u8 op, u32 at) { d.push_back(op); Leb(d, 2); Leb(d, at); };
		const u32 cycles = ctx(offsetof(Ctx, cycles));
		ctx(0);
		mem(0x28, cycles);
		d.push_back(0x41); Sleb(d, cyclesFirst); d.push_back(0x6A);
		mem(0x36, cycles);
		const u32 exit = ctx(offsetof(Ctx, exit));
		d.push_back(0x41); d.push_back(1);
		mem(0x36, exit);
		d.push_back(0x03); d.push_back(0x40);
		for (size_t i = 0; i < functions.size(); i++)
		{
			d.push_back(0x02); d.push_back(0x40);
		}
		ctx(0);
		mem(0x28, exit);
		d.push_back(0x41); d.push_back(16); d.push_back(0x76);
		d.push_back(0x0E);
		Leb(d, functions.size() - 1);
		for (size_t i = 0; i < functions.size(); i++)
			Leb(d, i);
		for (size_t i = 0; i < functions.size(); i++)
		{
			d.push_back(0x0B);
			d.push_back(0x10); Leb(d, F_COUNT + i);
			d.push_back(0x22); d.push_back(0);
			d.push_back(0x41); d.push_back(2); d.push_back(0x46);
			d.push_back(0x0D); Leb(d, functions.size() - 1 - i);
			d.push_back(0x20); d.push_back(0); d.push_back(0x0F);
		}
		d.push_back(0x0B);
		d.push_back(0x00);
		d.push_back(0x0B);
		functions.push_back(std::move(d));
	}

	Bytes& w = r.wasm;
	w = {0, 'a', 's', 'm', 1, 0, 0, 0};
	const u8 I = 0x7F, V = 0x7B;
	Section(w, 1, {6, //
		0x60, 0, 1, I, // the program
		0x60, 5, I, V, V, V, V, 1, V, // slow
		0x60, 0, 0, // kick
		0x60, 2, I, I, 1, I, // div, rsqrt
		0x60, 1, I, 1, I, // sqrt
		0x60, 2, I, V, 1, I}); // efu
	Bytes im;
	Leb(im, F_COUNT + 1);
	const char* names[] = {"slow", "kick", "div", "sqrt", "rsqrt", "efu"};
	const u8 types[] = {1, 2, 3, 4, 3, 5};
	for (u32 k = 0; k < F_COUNT; k++)
	{
		Name(im, "e");
		Name(im, names[k]);
		im.push_back(0);
		im.push_back(types[k]);
	}
	Name(im, "e");
	Name(im, "memory");
	im.push_back(2);
	im.push_back(cfg.sharedPages ? 3 : 0);
	im.push_back(1);
	if (cfg.sharedPages)
		Leb(im, cfg.sharedPages);
	Section(w, 2, im);
	Bytes types3, body, last{1, 1, 'f', 0};
	Leb(types3, functions.size());
	types3.insert(types3.end(), functions.size(), 0);
	Section(w, 3, types3);
	Leb(last, F_COUNT + functions.size() - 1);
	Section(w, 7, last);
	Leb(body, functions.size());
	for (const Bytes& code : functions)
	{
		Leb(body, code.size());
		body.insert(body.end(), code.begin(), code.end());
		r.largest = std::max<u32>(r.largest, code.size());
	}
	Section(w, 10, body);

	return r;
}
} // namespace gen
