// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// What runs around the translated programs: reads the VU thread's ring items, unpacks, starts programs, gathers packets.
#include "runtime.h"
#include "EeFpuModel.h"
#include "VuEfuModel.h"
#include "fmac_simd.h"
#include "wasmgen.h"
#include "VuWebLink.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <map>
#include <memory>
#include <utility>

using vuaot::LOp;

extern "C" __attribute__((import_module("host"), import_name("compile"))) int HostCompile(const void* wasm, u32 size);
extern "C" __attribute__((import_module("host"), import_name("forget"))) void HostForget();

Ctx g_ctx;
alignas(16) u8 g_mem[0x4000 + 16];
alignas(16) u8 g_micro[0x4000 + 16];
Vif g_vif;
Stats g_stats;
std::vector<u8> g_packets;
bool g_pack;
bool g_fast = false;
u32 g_round = 3;
u32 g_stops = 0;
bool g_allFlags = false;

// ---- called by the generated code

static u32 LaneFlags(const EeFpuModel::Result& r)
{
	const u32 sign = r.bits & 0x80000000u;
	return sign | (r.overflow ? 4u : r.underflow ? 3u : (r.bits << 1) == 0 ? 1u : 0u);
}

extern "C" __attribute__((export_name("slow"))) v128_t Slow(u32 desc, v128_t a, v128_t b, v128_t accLo, v128_t accHi)
{
	const auto kind = static_cast<vuaot::FmacKind>(desc & 0xFF);
	const u32 mask = (desc >> 8) & 0xF;
	const bool accumulate = kind == vuaot::FmacKind::Madd || kind == vuaot::FmacKind::Msub;
	const bool isSub = kind == vuaot::FmacKind::Sub || kind == vuaot::FmacKind::Msub;
	const fs::Full r = fs::FmacFull(a, b, {accLo, accHi}, accumulate || kind == vuaot::FmacKind::Mul, accumulate, isSub);
	const v128_t lanes = wasm_i32x4_ne(wasm_v128_and(wasm_i32x4_splat(mask), wasm_i32x4_const(8, 4, 2, 1)), wasm_i32x4_splat(0));
	const v128_t mac = wasm_v128_and(r.mac, lanes);
	wasm_v128_store(&g_ctx.slowMac, mac);
	wasm_v128_store(&g_ctx.slowSticky, wasm_v128_or(mac, wasm_v128_and(r.product, lanes)));
	const v128_t out = wasm_v128_and(r.bits, lanes);
	if (desc & 0x1000)
	{
		const fs::Pair p = fs::WidenAcc(out);
		wasm_v128_store(&g_ctx.slowAcc[0], p.lo);
		wasm_v128_store(&g_ctx.slowAcc[1], p.hi);
	}
	g_stats.slow++;
	return out;
}

struct Tag
{
	u32 loops, eop, regs, data; // data: bytes after the tag
	u64 descriptors;
	bool packed;

	explicit Tag(const u8* p)
	{
		u32 w[4];
		std::memcpy(w, p, 16);
		const u32 format = (w[1] >> 26) & 3;
		loops = w[0] & 0x7FFF;
		eop = w[0] & 0x8000;
		regs = (((w[1] >> 28) - 1) & 15) + 1;
		descriptors = w[2] | static_cast<u64>(w[3]) << 32;
		packed = format == 0;
		data = format == 0 ? regs * loops * 16 : format == 1 ? ((regs * loops + 1) >> 1) * 16 : loops * 16;
	}
};

static u32 PacketSize(u32 addr)
{
	u32 size = 0;
	for (;;)
	{
		const Tag tag(&g_mem[addr & 0x3FF0]);
		addr += 16 + tag.data;
		size += 16 + tag.data;
		if (size >= 0x4000)
			return 0;
		if (tag.eop)
			return size;
	}
}

struct Squeeze
{
	alignas(16) u8 shuffle[16];
	u32 bytes;
};

static constexpr auto s_squeeze = [] {
	std::array<Squeeze, 16> t{};
	for (u32 i = 0; i < 16; i++)
		for (u32 b = 0; b < 16; b++)
			if (VU_WEB_GIF_BYTES[i] >> b & 1)
				t[i].shuffle[t[i].bytes++] = b;
	return t;
}();

// Without the bytes the GS doesn't look at. Returns where it ends.
static u8* PackPacket(u8* to, const u8* p)
{
	for (;;)
	{
		const Tag tag(p);
		std::memcpy(to, p, 16);
		to += 16;
		p += 16;
		if (tag.packed)
		{
			const Squeeze* order[16];
			for (u32 i = 0; i < tag.regs; i++)
				order[i] = &s_squeeze[tag.descriptors >> (i * 4) & 15];
			for (u32 loop = 0; loop < tag.loops; loop++)
			{
				for (u32 i = 0; i < tag.regs; i++, p += 16)
				{
					wasm_v128_store(to, wasm_i8x16_swizzle(wasm_v128_load(p), wasm_v128_load(order[i]->shuffle)));
					to += order[i]->bytes;
				}
			}
		}
		else
		{
			std::memcpy(to, p, tag.data);
			to += tag.data;
			p += tag.data;
		}
		if (tag.eop)
			return to;
	}
}

extern "C" __attribute__((export_name("kick"))) void KickFire()
{
	const s32 at = std::exchange(g_ctx.kickAddr, -1);
	if (at < 0)
		return;
	if (g_packets.size() > 64 * 1024 * 1024) // of a program that never ends
		__builtin_trap();
	const u32 addr = (at & 0x3FF) * 16, size = PacketSize(addr), first = std::min(size, 0x4000 - addr);
	if (g_pack && size)
	{
		static u8 whole[0x4000], packed[0x4000 + 16];
		const u8* p = g_mem + addr;
		if (first < size)
		{
			std::memcpy(whole, p, first);
			std::memcpy(whole + first, g_mem, size - first);
			p = whole;
		}
		g_packets.insert(g_packets.end(), packed, PackPacket(packed, p));
		return;
	}
	g_packets.insert(g_packets.end(), g_mem + addr, g_mem + addr + first);
	g_packets.insert(g_packets.end(), g_mem, g_mem + (size - first));
}

extern "C" __attribute__((export_name("div"))) u32 Div(u32 fs, u32 ft)
{
	const u32 es = (fs >> 23) & 0xFF, et = (ft >> 23) & 0xFF;
	if (es - 1 < 254 && et - 1 < 254 && es - et + 125 < 253)
	{
		const u64 up = EeFpuModel::Kept::DivideUp((fs & 0x7FFFFF) | 0x800000, (ft & 0x7FFFFF) | 0x800000);
		if (up <= 1)
		{
			g_ctx.divFlag = 0;
			const double q = static_cast<double>(std::bit_cast<float>(fs)) / static_cast<double>(std::bit_cast<float>(ft));
			return std::bit_cast<u32>(static_cast<float>(std::bit_cast<double>(std::bit_cast<u64>(q) & fs::kChop))) + static_cast<u32>(up);
		}
	}
	u32 cause = 0, q;
	if (et == 0)
	{
		cause = es == 0 ? 0x10 : 0x20;
		q = ((fs ^ ft) & 0x80000000u) | 0x7FFFFFFFu;
	}
	else
	{
		q = EeFpuModel::Divide(fs, ft);
	}
	g_ctx.divFlag = cause | (cause << 6);
	return q;
}

extern "C" __attribute__((export_name("sqrt"))) u32 Sqrt(u32 ft)
{
	g_ctx.divFlag = (ft >> 31) ? 0x410 : 0;
	return EeFpuModel::SqrtBits(ft);
}

extern "C" __attribute__((export_name("rsqrt"))) u32 Rsqrt(u32 fs, u32 ft)
{
	u32 cause = (ft >> 31) ? 0x10 : 0, q;
	if (((ft >> 23) & 0xFF) == 0)
	{
		cause |= ((fs >> 23) & 0xFF) == 0 ? 0x10 : 0x20;
		q = (fs & 0x80000000u) | 0x7FFFFFFFu;
	}
	else
	{
		q = EeFpuModel::RecipSqrt(fs, ft);
	}
	g_ctx.divFlag = cause | (cause << 6);
	return q;
}

// x*x + y*y + z*z where the squares stay well inside the normal numbers. Nothing is subtracted, so the adder only chops.
static u32 SquareSum(v128_t v)
{
	const fs::Pair p = fs::MulFull(v, v);
	if (!wasm_v128_any_true(wasm_v128_and(fs::Outside(fs::Hi(p), fs::kHi2pm100), wasm_i32x4_const(-1, -1, -1, 0))))
	{
		const auto chop = [](double d) { return std::bit_cast<double>(std::bit_cast<u64>(d) & fs::kChop); };
		const double sum = chop(chop(wasm_f64x2_extract_lane(p.lo, 0) + wasm_f64x2_extract_lane(p.lo, 1)) + wasm_f64x2_extract_lane(p.hi, 0));
		if (sum < 0x1p127)
			return std::bit_cast<u32>(static_cast<float>(sum));
	}
	return VuEfuModel::SquareSum(wasm_i32x4_extract_lane(v, 0), wasm_i32x4_extract_lane(v, 1), wasm_i32x4_extract_lane(v, 2));
}

static u32 Reciprocal(u32 x)
{
	return (x & 0x7F800000) ? EeFpuModel::Divide(0x3F800000, x) : (x & 0x80000000) | 0x7FFFFFFF;
}

extern "C" __attribute__((export_name("efu"))) u32 Efu(u32 desc, v128_t v)
{
	alignas(16) u32 s[4];
	wasm_v128_store(s, v);
	const u32 one = s[(desc >> 8) & 3];
	if (g_fast)
	{
		// The same steps, each chopped. Whatever leaves the normal numbers goes the exact way.
		const auto chop = [](double d) { return std::bit_cast<double>(std::bit_cast<u64>(d) & fs::kChop); };
		const auto wide = [](u32 x) { return static_cast<double>(std::bit_cast<float>(x)); };
		const auto square = [&] {
			const double x = wide(s[0]), y = wide(s[1]), z = wide(s[2]);
			return chop(chop(chop(x * x) + chop(y * y)) + chop(z * z));
		};
		double d = 0;
		switch (static_cast<LOp>(desc & 0xFF))
		{
			case LOp::ESADD: d = square(); break;
			case LOp::ERSADD: d = chop(1 / square()); break;
			case LOp::ELENG: d = chop(__builtin_sqrt(square())); break;
			case LOp::ERLENG: d = chop(1 / chop(__builtin_sqrt(square()))); break;
			case LOp::ERCPR: d = chop(1 / wide(one)); break;
			case LOp::ESQRT: d = chop(__builtin_sqrt(wide(one))); break;
			case LOp::ERSQRT: d = chop(1 / chop(__builtin_sqrt(wide(one)))); break;
			default: break;
		}
		const double m = d < 0 ? -d : d;
		if (m >= 0x1p-60 && m < 0x1p60)
			return std::bit_cast<u32>(static_cast<float>(d));
	}
	switch (static_cast<LOp>(desc & 0xFF))
	{
		case LOp::ESADD: return SquareSum(v);
		case LOp::ERSADD: return Reciprocal(SquareSum(v));
		case LOp::ELENG: return EeFpuModel::SqrtBits(SquareSum(v));
		case LOp::ERLENG: return Reciprocal(EeFpuModel::SqrtBits(SquareSum(v)));
		case LOp::EATAN: return VuEfuModel::Atan(one);
		case LOp::EATANxy: return VuEfuModel::AtanRatio(s[0], s[1]);
		case LOp::EATANxz: return VuEfuModel::AtanRatio(s[0], s[2]);
		case LOp::ESUM: return VuEfuModel::Sum(s[0], s[1], s[2], s[3]);
		case LOp::ERCPR: return VuEfuModel::Recip(one);
		case LOp::ESQRT: return VuEfuModel::Sqrt(one);
		case LOp::ERSQRT: return VuEfuModel::RecipSqrt(one);
		case LOp::ESIN: return VuEfuModel::Sin(one);
		case LOp::EEXP: return VuEfuModel::Exp(one);
		default: return 0;
	}
}

// ---- programs

// A program is first made up to its jumps through registers. Where those go is then known, and it is made again with them inside.
struct Program
{
	u32 pc;
	bool stickySet;
	vuaot::PipeState entry;
	std::vector<gen::NodeEnd> nodes;
	std::vector<std::pair<u16, u16>> reads; // runs of 8-byte lines
	std::vector<u8> src;
	u32 checked; // the micro memory generation it was last known to match
	bool matches;
	int (*fn)();
	std::vector<s32> numbers; // of fn

	struct Next
	{
		u32 at; // the address of the JR or JALR, or ~0
		Program* to;
		bool operator==(const Next&) const = default;
	};
	std::vector<Next> next; // where it was left for
	u32 left = 0, worth; // how often it was left since the last look at `next`, and when to look again
	bool learned = false; // there is something new to see
	gen::Targets inside; // of the newest whole one
	std::vector<Program*> whole; // with the jumps inside
	Program* base = nullptr; // what this one is the whole of
	struct Link
	{
		u32 exit, pc, epoch;
		Program* to;
	} links[16] = {};
};
static std::vector<std::unique_ptr<Program>> s_made;
static std::vector<Program*> s_programs[64][2048]; // by Mode()
static u32 Mode() { return g_fast | g_allFlags << 1 | (g_fast ? g_round << 2 : 0) | g_stops << 4; }
static std::map<std::vector<u8>, int> s_functions; // the code made, and its place in the table
static size_t s_shared = 0; // bytes of it
static size_t s_code = 0; // bytes as if every program had code of its own, which bounds the programs too
static u32 s_generation = 1, s_epoch = 1; // the second one also counts the programs made again
static constexpr size_t kMaxNext = 256, kMaxWhole = 8;
static constexpr size_t kMaxCode = 48 << 20; // the browser engine makes several times as much of it
static constexpr u32 kWorthIt = 100; // hand-overs that cost about what making a block does

static bool Same(const u8* a, const u8* b, u32 size) // of whole pairs
{
	v128_t d = wasm_i32x4_const_splat(0);
	u32 i = 0;
	for (; i + 16 <= size; i += 16)
	{
		d = wasm_v128_or(d, wasm_v128_xor(wasm_v128_load(a + i), wasm_v128_load(b + i)));
		if ((i & 112) == 112 && wasm_v128_any_true(d))
			return false;
	}
	if (i < size)
		d = wasm_v128_or(d, wasm_v128_xor(wasm_v128_load64_zero(a + i), wasm_v128_load64_zero(b + i)));
	return !wasm_v128_any_true(d);
}

static bool Matches(Program& p)
{
	if (p.checked == s_generation)
		return p.matches;
	p.checked = s_generation;
	const u8* src = p.src.data();
	p.matches = true;
	for (const auto [at, n] : p.reads)
	{
		if (!Same(src, g_micro + at * 8, n * 8))
		{
			p.matches = false;
			break;
		}
		src += n * 8;
	}
	return p.matches;
}

static Program* Make(u32 pc, const vuaot::PipeState& entry, bool stickySet, const gen::Targets* targets)
{
	Program* const p = s_made.emplace_back(std::make_unique<Program>()).get();
	p->pc = pc;
	p->stickySet = stickySet;
	p->entry = entry;
	p->checked = s_generation;
	p->matches = true;
	gen::Config cfg;
	cfg.fast = g_fast;
	cfg.round = g_round;
	cfg.flagHack = !g_allFlags;
	cfg.ctx = static_cast<u32>(reinterpret_cast<uptr>(&g_ctx));
	cfg.mem = static_cast<u32>(reinterpret_cast<uptr>(g_mem));
	cfg.recip = static_cast<u32>(reinterpret_cast<uptr>(EeFpuModel::Kept::g_recip));
	cfg.stopAtD = g_stops & 1;
	cfg.stopAtT = g_stops & 2;
	cfg.targets = targets;
	gen::Result r = gen::Translate(g_micro, pc, entry, stickySet, cfg);
	p->nodes = std::move(r.nodes);
	for (u32 line = 0; line < 2048; line++)
	{
		if (!r.readMask[line * 2] && !r.readMask[line * 2 + 1])
			continue;
		if (!p->reads.empty() && p->reads.back().first + p->reads.back().second == line)
			p->reads.back().second++;
		else
			p->reads.push_back({static_cast<u16>(line), 1});
		p->src.insert(p->src.end(), g_micro + line * 8, g_micro + line * 8 + 8);
	}
	p->worth = kWorthIt * p->nodes.size();
	p->numbers = std::move(r.numbers);
	s_code += r.wasm.size();
	auto function = s_functions.find(r.wasm);
	if (function == s_functions.end())
	{
		const int place = HostCompile(r.wasm.data(), r.wasm.size());
		s_shared += r.wasm.size();
		g_stats.bytes += r.wasm.size();
		function = s_functions.emplace(std::move(r.wasm), place).first;
	}
	p->fn = reinterpret_cast<int (*)()>(static_cast<uptr>(function->second));
	g_stats.programs++;
	g_stats.nodes += p->nodes.size();
	g_stats.pairs += r.pairs;
	g_stats.explored += r.explored;
	g_stats.split += r.pieces > 1;
	g_stats.largest = std::max<u64>(g_stats.largest, r.largest);
	g_stats.irreducible += r.irreducible;
	return p;
}

struct Whole
{
	gen::Targets targets;
	std::vector<const Program*> seen;
	size_t limit, blocks = 0;
};

// Games keep some of their code in place and load the rest over and over. What a jump has found other code at stays
// outside: with it inside the program would have to be made again all the time.
static bool Stays(const Program& p, const Program::Next& to)
{
	return std::none_of(p.next.begin(), p.next.end(), [&](const Program::Next& n) { return n.at == to.at && n.to->pc == to.to->pc && !Matches(*n.to); });
}

// Whether many different programs are loaded at this address in turn.
static bool ComesAndGoes(const Program& p)
{
	const auto& list = s_programs[Mode()][p.pc >> 3 & 2047];
	return std::count_if(list.begin(), list.end(), [&](const Program* o) { return o->stickySet == p.stickySet && o->entry == p.entry; }) > 4;
}

static void Gather(const Program& p, Whole& w)
{
	w.seen.push_back(&p);
	w.blocks += p.nodes.size();
	for (const Program::Next& next : p.next)
	{
		const auto [at, n] = next;
		if (!Stays(p, next))
			continue;
		if (std::find(w.seen.begin(), w.seen.end(), n) == w.seen.end())
		{
			if (w.blocks + n->nodes.size() > w.limit)
				continue;
			Gather(*n, w);
		}
		if (auto& to = w.targets[at]; std::find(to.begin(), to.end(), n->pc) == to.end())
			to.push_back(n->pc);
	}
}

static Program* MakeWhole(Program* p)
{
	Whole w;
	w.limit = ComesAndGoes(*p) ? p->nodes.size() + 4 : 1000;
	Gather(*p, w);
	if (p->left < kWorthIt * w.blocks)
	{
		p->worth = kWorthIt * w.blocks;
		return nullptr;
	}
	p->left = 0;
	p->learned = false;
	w.targets.erase(~0u);
	for (auto& [at, to] : w.targets)
		std::sort(to.begin(), to.end());
	if (w.targets.empty() || w.targets == p->inside)
	{
		p->worth *= 2;
		return nullptr;
	}
	Program* const whole = Make(p->pc, p->entry, p->stickySet, &w.targets);
	whole->base = p;
	p->inside = std::move(w.targets);
	p->whole.insert(p->whole.begin(), whole);
	if (p->whole.size() > kMaxWhole)
		p->whole.pop_back();
	s_epoch++;
	return whole;
}

static Program* Lookup(u32 pc, const vuaot::PipeState& entry, bool stickySet)
{
	auto& list = s_programs[Mode()][(pc >> 3) & 2047];
	for (size_t i = 0; i < list.size(); i++)
	{
		Program* p = list[i];
		if (p->stickySet == stickySet && p->entry == entry && Matches(*p))
		{
			if (i)
				std::swap(list[i], list[0]);
			for (Program* w : p->whole)
			{
				if (Matches(*w))
					return w;
			}
			if (p->left >= p->worth && p->learned)
			{
				if (Program* const w = MakeWhole(p))
					return w;
			}
			return p;
		}
	}
	Program* p = Make(pc, entry, stickySet, nullptr);
	list.insert(list.begin(), p);
	return p;
}

// Empties the cache when it is full. Programs still in use are translated again on their next run.
static void Forget()
{
	for (auto& lists : s_programs)
		for (auto& list : lists)
			list.clear();
	s_made.clear();
	if (s_shared > kMaxCode / 2) // else the code stays: new code is slow at first
	{
		s_functions.clear();
		s_shared = 0;
		HostForget();
	}
	s_code = 0;
}

static Vec4 LanesFromMac(u32 mac)
{
	Vec4 v;
	for (u32 i = 0; i < 4; i++)
	{
		const u32 m = mac >> (3 - i);
		v.v[i] = (m & 1) | ((m & 0x10) << 27) | ((m & 0x100) >> 7) | ((m & 0x1000) >> 10);
	}
	return v;
}

bool Execute(u32 pc)
{
	Ctx& c = g_ctx;
	const Vec4 sticky = {{c.endStatus & 0xFF0, 0, 0, 0}};
	const Vec4 mac = {{(c.endStatus & 1) | ((c.endStatus & 2) << 30) | ((c.endStatus & 0xC) >> 1), 0, 0, 0}};
	const Vec4 lanes = LanesFromMac(c.endMac);
	for (int i = 0; i < 4; i++)
	{
		c.status[i] = {sticky, mac};
		c.mac[i] = lanes;
		c.clip[i] = c.endClip & 0xFFFFFF;
	}
	c.sticky = sticky;
	c.lastMac = lanes;
	c.q[0] = c.q[1] = c.endQ;
	c.p[0] = c.p[1] = c.endP;
	c.divFlag = c.viBackup = c.cycles = 0;
	vuaot::PipeState state{};
	state.needExactMatch = 7;
	state.xgkick = c.kickAddr >= 0;
	state.packLimit = g_fast && ((c.i >> 23) & 0xFF) == 0x96; // I still holds a packing limit (VuPackedAdd.h)
	bool set = (c.endStatus & 0xC0) == 0xC0;
	g_stats.runs++;
	if (s_code > kMaxCode || s_shared > kMaxCode)
		Forget();
	Program* p = Lookup(pc, state, set);
	for (;;)
	{
		if (p->nodes[0].fallback)
		{
			g_stats.fallbacks++;
			g_stats.lastFallback = pc;
			return false;
		}
		g_stats.calls++;
		c.numbers = static_cast<u32>(reinterpret_cast<uptr>(p->numbers.data()));
		if (!p->fn())
			break;
		pc = c.nextPC;
		Program::Link& link = p->links[(c.exit ^ (pc >> 3)) & 15];
		Program* const base = p->base ? p->base : p;
		if (++base->left == base->worth && base->learned)
			s_epoch++; // so that it is looked up again
		if (link.exit == c.exit && link.pc == pc && link.epoch == s_epoch)
		{
			p = link.to;
			continue;
		}
		const gen::NodeEnd& n = p->nodes[c.exit >> 1];
		const bool before = c.exit & 1;
		state = before ? n.entry : n.end;
		set = before ? n.stickySet : n.endStickySet;
		Program* const to = Lookup(pc, state, set);
		const Program::Next next = {before ? ~0u : n.jumpPC, to->base ? to->base : to};
		if (base->next.size() < kMaxNext && std::find(base->next.begin(), base->next.end(), next) == base->next.end())
		{
			base->next.push_back(next);
			base->learned = true;
			if (base->left >= base->worth)
				s_epoch++;
		}
		link = {c.exit, pc, s_epoch, to};
		p = to;
	}
	KickFire();
	return true;
}

// ---- ring items

void WriteMicro(u32 addr, const void* data, u32 size)
{
	if (std::memcmp(g_micro + addr, data, size) == 0)
		return;
	std::memcpy(g_micro + addr, data, size);
	s_generation++;
	s_epoch++;
}
