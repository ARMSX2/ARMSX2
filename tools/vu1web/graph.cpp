// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// The blocks a program reaches from one entry, as the no-JIT tape (VuCachedInterp.cpp) would build them.
#include "graph.h"
#include <algorithm>
#include <array>
#include <map>
#include <unordered_map>

namespace gen
{
using vuaot::BlockEnd;
using vuaot::LOp;

static void Finish(Node& n, const Config& cfg)
{
	const vuaot::BlockResult& br = n.br;
	bool fallback = br.count == 0 || br.endKind == BlockEnd::EvilJump || br.endKind == BlockEnd::MBit || br.endKind == BlockEnd::Cut ||
	                br.eBitOnBranch;
	n.endStickySet = n.stickySet;
	u32 qRem = n.entry.q, cyc = 0, landAt = 0, landSkip = 0;
	n.div.assign(br.count, 0);
	for (u32 i = 0; i < br.count; i++)
	{
		const vuaot::MvuOp& o = br.ops[i];
		const vuaot::InstPair& p = br.insts[i];
		const bool lower = !o.lOp.isNOP && !o.uOp.iBit;
		if ((o.uOp.dBit && cfg.stopAtD) || (o.uOp.tBit && cfg.stopAtT))
			fallback = true;
		if (o.isBadOp || o.lOp.badBranch || o.lOp.evilBranch || (o.uOp.eBit && o.isBdelay))
			fallback = true;
		if (lower && p.lower.op == LOp::Unknown)
			fallback = true;
		if (lower && o.lOp.noWriteVF && o.uOp.VF_write.reg != 0 && o.uOp.VF_write.reg == o.lOp.VF_write.reg)
			fallback = true;
		if (p.upper.op == vuaot::UOp::CLIP && lower && p.lower.op == LOp::FCSET)
			fallback = true;
		if (lower && p.lower.op == LOp::FSSET && (p.lower.imm12 & 0xC0u) != 0xC0u)
			n.endStickySet = false;

		const u32 step = 1u + o.stall, before = qRem;
		qRem = qRem > step ? qRem - step : 0u;
		cyc += step;
		u8& div = n.div[i];
		if (landAt && cyc >= landAt)
		{
			div |= kDivLand | (landSkip << 4);
			landAt = 0;
		}
		if (o.doDivFlag && before > 4u && qRem == 0u)
			div |= kDivAtOnce | (step >= 4u ? kDivAll : 0);
		if (o.doDivFlag && before > 4u && qRem > 0u && qRem < 4u)
		{
			div |= kDivInStall;
			landAt = cyc + qRem;
			landSkip = 0;
		}
		if (landAt && (o.sFlag.doFlag || o.lOp.isFSSET || o.doDivFlag))
			landSkip |= 1u << (o.sFlag.write & 3u);
		if (lower)
			qRem = (p.lower.op == LOp::DIV || p.lower.op == LOp::SQRT) ? 7u : p.lower.op == LOp::RSQRT ? 13u : qRem;
	}
	// A block that ends before a divide's flags land leaves no pair to carry them.
	n.fallback = fallback || landAt != 0;
	n.qLane = br.qLane & 1;
	n.pLane = br.pLane & 1;
	if (n.fallback)
		return;
	if (br.endKind == BlockEnd::EBit)
	{
		const u32 q = (br.end.q == 0 && br.qLane != br.ops.back().readQ) ? 1u : br.end.q;
		const u32 p = (br.end.p == 0 && br.pLane != br.ops.back().readP) ? 1u : br.end.p;
		n.drain = std::max(q, p);
		return;
	}
	n.remap = br.end.needExactMatch & 7u;
	const auto sort = [&](const int* flags, u8* out) {
		int order[4];
		vuaot::SortFlag(flags, order, br.mFC.cycles);
		for (int k = 0; k < 4; k++)
			out[k] = static_cast<u8>(order[k] & 3);
	};
	if (n.remap & 1u)
		sort(br.mFC.xStatus, n.sOrder);
	if (n.remap & 2u)
		sort(br.mFC.xMac, n.mOrder);
	if (n.remap & 4u)
		sort(br.mFC.xClip, n.cOrder);
	// Where the next block needs only the newest instance, all four become that one, so that it can be the block that
	// wants them all: microVU keeps up to 32 kinds of every block, for what is needed and where the newest is.
	const auto fill = [](u8* out, u32 from) { out[0] = out[1] = out[2] = out[3] = static_cast<u8>(from & 3); };
	if (!(n.remap & 1))
		fill(n.sOrder, (n.br.end.flagInfo >> 2) - 1);
	if (!(n.remap & 2))
		fill(n.mOrder, 0); // where a read of a flag nobody set looks
	if (!(n.remap & 4))
		fill(n.cOrder, (n.br.end.flagInfo >> 6) - 1);
	n.remap = 7;
	n.br.end.needExactMatch = 7;
	n.br.end.flagInfo = 0;
}

static bool IsBranch(LOp op)
{
	switch (op)
	{
		case LOp::B:
		case LOp::BAL:
		case LOp::JR:
		case LOp::JALR:
		case LOp::IBEQ:
		case LOp::IBNE:
		case LOp::IBLTZ:
		case LOp::IBGTZ:
		case LOp::IBLEZ:
		case LOp::IBGEZ:
			return true;
		default:
			return false;
	}
}

// The jump is the lower half of the last pair but one.
u32 JumpPC(const Node& n)
{
	return n.br.endKind == BlockEnd::Jump ? n.br.insts[n.br.count - 2].pc : ~0u;
}

Graph BuildGraph(const u8* micro, u32 pc, const vuaot::PipeState& entry, bool stickySet, const Config& cfg)
{
	Graph g;
	g.readMask.assign(4096, 0);
	vuaot::PipeConfig pc_cfg;
	pc_cfg.vuIndex = 1;
	pc_cfg.flagHack = cfg.flagHack;
	pc_cfg.splitBranches = true;
	pc_cfg.packedAdds = cfg.fast;
	vuaot::PipeAnalyzer an(micro, pc_cfg);
	vuaot::g_pipeReadMask = g.readMask.data();

	std::unordered_multimap<u64, int> known;
	const auto key = [](u32 at, const vuaot::PipeState& state, bool set) {
		u64 h = at * 2 + set;
		for (const u64 v : state.full64)
			h = (h ^ (h >> 29) ^ v) * 0x9E3779B97F4A7C15ull;
		return h;
	};
	const auto find = [&](u32 at, const vuaot::PipeState& state, bool set) {
		const auto [b, e] = known.equal_range(key(at, state, set));
		for (auto it = b; it != e; ++it)
		{
			const Node& n = *g.nodes[it->second];
			if (n.pc == at && n.stickySet == set && n.entry == state)
				return it->second;
		}
		return -1;
	};
	std::vector<std::pair<int, int>> work; // node, successor (0 fall, 1 taken, from 2 on the known targets of a jump)
	const auto make = [&](u32 at, const vuaot::PipeState& state, bool set, u32 pairs = ~0u) {
		auto n = std::make_unique<Node>();
		n->pc = at;
		n->stickySet = set;
		n->entry = state;
		n->br = an.Analyze(at, state, pairs);
		return n;
	};
	// A B or BAL in the delay slot of a branch. If the first one is not taken, the second is like any other. If it is,
	// one pair runs where it goes to, and then what the second one goes to.
	const auto splitBranches = [&](Node& n) {
		const u32 count = n.br.count, slot = n.br.insts[count - 1].pc, target = n.br.takenPC;
		const vuaot::BlockEnd kind = n.br.endKind;
		const vuaot::LOp op = n.br.insts[count - 1].lower.op;
		if ((kind != BlockEnd::Branch && kind != BlockEnd::CondBranch) || (op != LOp::B && op != LOp::BAL))
			return false;
		n.br = an.Analyze(n.pc, n.entry, count - 1);
		n.br.endKind = kind;
		n.br.takenPC = n.br.fallPC = slot;
		Finish(n, cfg);
		auto second = make(slot, n.br.end, n.endStickySet, 1);
		second->delayed = true;
		second->link = (target + 8) / 8;
		second->br.endKind = BlockEnd::Branch;
		const u32 last = (slot + 8 + second->br.insts[0].lower.imm11 * 8) & 0x3FF8;
		second->br.takenPC = target;
		Finish(*second, cfg);
		auto one = make(target, second->br.end, second->endStickySet, 1);
		const vuaot::LOp there = one->br.insts[0].lower.op;
		one->delayed = true;
		one->br.endKind = BlockEnd::Branch;
		one->br.takenPC = last;
		Finish(*one, cfg);
		if (n.fallback || second->fallback || one->fallback || second->br.ops[0].uOp.eBit || one->br.ops[0].uOp.eBit || (!one->br.ops[0].uOp.iBit && IsBranch(there)))
			return false;
		const int at = static_cast<int>(g.nodes.size());
		n.taken = at;
		n.takenCycles = second->br.cycles;
		second->taken = at + 1;
		second->takenCycles = one->br.cycles;
		g.nodes.push_back(std::move(second));
		g.nodes.push_back(std::move(one));
		work.push_back({at + 1, 1});
		return true;
	};
	const auto add = [&](u32 at, const vuaot::PipeState& state, bool set) {
		g.nodes.push_back(make(at, state, set));
		const int i = static_cast<int>(g.nodes.size() - 1);
		Node& n = *g.nodes[i];
		known.emplace(key(at, state, set), i);
		if (n.br.count < 2 || !n.br.ops[n.br.count - 2].lOp.badBranch)
			Finish(n, cfg);
		else if (!splitBranches(n))
			n.fallback = true;
		return i;
	};

	// Depth first, the path not taken before the taken one, as microVU compiles.
	const auto queue = [&](int i) {
		Node& n = *g.nodes[i];
		if (n.fallback)
			return;
		if (n.br.endKind == BlockEnd::Jump && cfg.targets)
		{
			if (const auto it = cfg.targets->find(JumpPC(n)); it != cfg.targets->end())
			{
				for (const u32 at : it->second)
				{
					work.push_back({i, static_cast<int>(n.jumps.size()) + 2});
					n.jumps.push_back({at, -1, 0});
				}
			}
		}
		if ((n.br.endKind == BlockEnd::Branch || n.br.endKind == BlockEnd::CondBranch) && n.taken < 0)
			work.push_back({i, 1});
		if (n.br.endKind == BlockEnd::CondBranch)
			work.push_back({i, 0});
	};
	queue(add(pc, entry, stickySet));
	while (!work.empty())
	{
		const auto [i, which] = work.back();
		work.pop_back();
		Node& n = *g.nodes[i];
		const u32 at = which > 1 ? n.jumps[which - 2].pc : which ? n.br.takenPC : n.br.fallPC;
		int to = find(at, n.br.end, n.endStickySet);
		if (to < 0 && g.nodes.size() < cfg.explore)
		{
			to = add(at, n.br.end, n.endStickySet);
			queue(to);
		}
		(which > 1 ? n.jumps[which - 2].to : which ? n.taken : n.fall) = to;
		if (to >= 0)
			(which > 1 ? n.jumps[which - 2].cycles : which ? n.takenCycles : n.fallCycles) = g.nodes[to]->br.cycles;
	}
	vuaot::g_pipeReadMask = nullptr;
	return g;
}

// Everything of a block the generator reads, next to the instructions themselves. The cycles are the edges'.
static std::vector<u32> Signature(const Node& n)
{
	const vuaot::BlockResult& br = n.br;
	std::vector<u32> s = {n.pc, static_cast<u32>(n.stickySet | (n.endStickySet << 1) | (n.fallback << 2) | (n.delayed << 3)), br.count, static_cast<u32>(br.endKind), static_cast<u32>(n.link), n.delayed ? br.takenPC : 0};
	const auto state = [&](const vuaot::PipeState& x) {
		for (const u64 v : x.full64)
		{
			s.push_back(static_cast<u32>(v));
			s.push_back(static_cast<u32>(v >> 32));
		}
	};
	if (n.fallback)
	{
		state(n.entry);
		return s;
	}
	for (u32 i = 0; i < br.count; i++)
	{
		const vuaot::MvuOp& o = br.ops[i];
		const auto flag = [](const vuaot::MvuFlagInst& f) {
			return static_cast<u32>(f.doFlag | ((f.write & 3) << 1) | ((f.lastWrite & 3) << 3) | ((f.read & 3) << 5));
		};
		s.push_back(flag(o.sFlag) | (flag(o.mFlag) << 7) | (flag(o.cFlag) << 14) | (n.div[i] << 21) | (o.doDivFlag << 29) | (o.doXGKICK << 30));
		s.push_back((o.readQ & 1) | ((o.writeQ & 1) << 1) | ((o.readP & 1) << 2) | ((o.writeP & 1) << 3) | (o.swapOps << 4) | (o.backupVF << 5) | (o.uOp.iBit << 6) |
		            (o.lOp.isNOP << 7) | (o.lOp.isFSSET << 8) | (o.lOp.noWriteVF << 9) | (o.lOp.backupVI << 10) | (o.lOp.memReadIs << 11) | (o.lOp.memReadIt << 12) |
		            (o.lOp.VF_write.reg << 16) | (o.uOp.packedAdd << 21));
	}
	if (br.endKind == BlockEnd::EBit)
	{
		const u32 status = vuaot::GetLastFlagInst(br.entry, br.mFC.xStatus, 0, 1) & 3, clip = vuaot::GetLastFlagInst(br.entry, br.mFC.xClip, 2, 1) & 3;
		const u32 q = (br.qLane ^ (br.end.q ? 1 : 0)) & 1, p = (br.pLane ^ (br.end.p ? 1 : 0)) & 1;
		s.push_back(status | (clip << 2) | (q << 4) | (p << 5) | ((br.end.q > 4) << 6) | (n.drain << 8));
		s.push_back(br.endTPC);
		return s;
	}
	u32 rings = n.remap | (n.qLane << 3) | (n.pLane << 4);
	for (int k = 0; k < 4; k++)
		rings |= (n.sOrder[k] << (8 + 2 * k)) | (n.mOrder[k] << (16 + 2 * k)) | (n.cOrder[k] << (24 + 2 * k));
	s.push_back(rings);
	if (br.endKind == BlockEnd::Jump || n.taken < 0 || (br.endKind == BlockEnd::CondBranch && n.fall < 0))
		state(br.end);
	return s;
}

// The pipe state tells apart many blocks that do the same and lead to the same: these become one.
void Merge(Graph& g, u32 maxNodes)
{
	const int n = static_cast<int>(g.nodes.size());
	g.explored = n;
	std::vector<int> cls(n);
	size_t count;
	{
		std::map<std::vector<u32>, int> ids;
		for (int i = 0; i < n; i++)
			cls[i] = ids.emplace(Signature(*g.nodes[i]), static_cast<int>(ids.size())).first->second;
		count = ids.size();
	}
	for (;;)
	{
		std::map<std::vector<int>, int> ids;
		std::vector<int> next(n);
		for (int i = 0; i < n; i++)
		{
			const Node& x = *g.nodes[i];
			std::vector<int> k = {cls[i], x.taken < 0 ? -1 : cls[x.taken], static_cast<int>(x.takenCycles), x.fall < 0 ? -1 : cls[x.fall], static_cast<int>(x.fallCycles)};
			for (const Node::Jump& j : x.jumps)
			{
				k.push_back(j.to < 0 ? -1 : cls[j.to]);
				k.push_back(static_cast<int>(j.cycles));
			}
			next[i] = ids.emplace(k, static_cast<int>(ids.size())).first->second;
		}
		cls = std::move(next);
		if (ids.size() == count)
			break;
		count = ids.size();
	}
	// The first of each class stays, from the entry on, nearest first.
	std::vector<int> first(count, -1), place(count, -1), order;
	for (int i = n; i-- > 0;)
		first[cls[i]] = i;
	const auto visit = [&](int i) {
		if (i >= 0 && place[cls[i]] < 0 && (order.size() < maxNodes || g.nodes[i]->delayed))
		{
			place[cls[i]] = static_cast<int>(order.size());
			order.push_back(cls[i] == cls[0] ? 0 : first[cls[i]]);
		}
	};
	visit(0);
	for (size_t k = 0; k < order.size(); k++)
	{
		visit(g.nodes[order[k]]->fall);
		visit(g.nodes[order[k]]->taken);
		for (const Node::Jump& j : g.nodes[order[k]]->jumps)
			visit(j.to);
	}
	for (const int i : order)
	{
		Node& x = *g.nodes[i];
		x.taken = x.taken < 0 ? -1 : place[cls[x.taken]];
		x.fall = x.fall < 0 ? -1 : place[cls[x.fall]];
		for (Node::Jump& j : x.jumps)
			j.to = j.to < 0 ? -1 : place[cls[j.to]];
	}
	std::vector<std::unique_ptr<Node>> kept;
	for (const int i : order)
		kept.push_back(std::move(g.nodes[i]));
	g.nodes = std::move(kept);
}

// Reverse postorder, dominators (Cooper, Harvey, Kennedy), and which edges go back. An edge back to a block that does not
// dominate its source cannot be a WebAssembly loop: it goes over the switch, which dominates everything.
void Order(Graph& g)
{
	const int n = static_cast<int>(g.nodes.size());
	g.root = 0;
	const auto isDoor = [&](int i) { return std::find(g.doors.begin(), g.doors.end(), i) != g.doors.end(); };
	for (;;)
	{
		std::vector<std::vector<int>> succ(n + 1), preds(n + 1);
		for (int i = 0; i < n; i++)
		{
			const Node& x = *g.nodes[i];
			const auto edge = [&](int s) {
				if (s >= 0)
					succ[i].push_back(isDoor(s) && std::find(x.over.begin(), x.over.end(), s) != x.over.end() ? n : s);
			};
			edge(x.taken);
			edge(x.fall);
			for (const Node::Jump& j : x.jumps)
				edge(j.to);
		}
		if (!g.doors.empty())
		{
			g.root = n;
			succ[n] = g.doors;
			if (!isDoor(0))
				succ[n].insert(succ[n].begin(), 0);
		}
		std::vector<int> post;
		std::vector<bool> seen(n + 1);
		std::vector<std::pair<int, size_t>> stack{{g.root, 0}};
		seen[g.root] = true;
		while (!stack.empty())
		{
			auto& [i, k] = stack.back();
			if (k == succ[i].size())
			{
				post.push_back(i);
				stack.pop_back();
				continue;
			}
			const int s = succ[i][k++];
			if (!seen[s])
			{
				seen[s] = true;
				stack.push_back({s, 0});
			}
		}
		g.rpo.assign(post.rbegin(), post.rend());
		g.num.assign(n + 1, -1);
		for (size_t i = 0; i < g.rpo.size(); i++)
			g.num[g.rpo[i]] = static_cast<int>(i);
		for (const int i : g.rpo)
		{
			for (const int s : succ[i])
				preds[s].push_back(i);
		}
		g.idom.assign(n + 1, -1);
		g.idom[g.root] = g.root;
		for (bool changed = true; changed;)
		{
			changed = false;
			for (const int i : g.rpo)
			{
				if (i == g.root)
					continue;
				int d = -1;
				for (int p : preds[i])
				{
					if (g.idom[p] < 0)
						continue;
					if (d < 0)
					{
						d = p;
						continue;
					}
					while (p != d)
					{
						while (g.num[p] > g.num[d])
							p = g.idom[p];
						while (g.num[d] > g.num[p])
							d = g.idom[d];
					}
				}
				if (g.idom[i] != d)
				{
					g.idom[i] = d;
					changed = true;
				}
			}
		}
		g.header.assign(n + 1, false);
		g.merge.assign(n + 1, false);
		std::vector<int> forward(n + 1, 0);
		bool again = false;
		for (const int i : g.rpo)
		{
			for (const int s : succ[i])
			{
				if (g.num[s] > g.num[i])
				{
					forward[s] += i == n ? 2 : 1; // what the switch leads to is a label
				}
				else if (Dominates(g, s, i))
				{
					g.header[s] = true;
				}
				else
				{
					g.nodes[i]->over.push_back(s);
					if (!isDoor(s))
						g.doors.push_back(s);
					g.irreducible++;
					again = true;
				}
			}
		}
		for (int i = 0; i <= n; i++)
			g.merge[i] = forward[i] > 1;
		if (!again)
			return;
	}
}

// Blocks in an order that keeps loops together: a loop that fits stays whole, of a larger one only the first block and
// then what is left of it.
static void Atoms(const Graph& g, const std::vector<u32>& weights, u32 limit, const std::vector<int>& of, std::vector<std::vector<int>>& out)
{
	const int n = static_cast<int>(g.nodes.size());
	std::vector<char> in(n);
	for (const int i : of)
		in[i] = 1;
	const auto next = [&](int i) {
		std::vector<int> to;
		const Node& x = *g.nodes[i];
		for (const int s : {x.fall, x.taken})
		{
			if (s >= 0 && in[s])
				to.push_back(s);
		}
		for (const Node::Jump& j : x.jumps)
		{
			if (j.to >= 0 && in[j.to])
				to.push_back(j.to);
		}
		return to;
	};
	// Tarjan; the components come out last first
	std::vector<int> index(n, -1), low(n), open;
	std::vector<char> isOpen(n);
	std::vector<std::vector<int>> found;
	int count = 0;
	struct Frame
	{
		int node;
		std::vector<int> to;
		size_t at;
	};
	for (const int start : of)
	{
		if (index[start] >= 0)
			continue;
		std::vector<Frame> stack;
		const auto enter = [&](int i) {
			index[i] = low[i] = count++;
			open.push_back(i);
			isOpen[i] = 1;
			stack.push_back({i, next(i), 0});
		};
		enter(start);
		while (!stack.empty())
		{
			Frame& f = stack.back();
			if (f.at < f.to.size())
			{
				const int s = f.to[f.at++];
				if (index[s] < 0)
					enter(s);
				else if (isOpen[s])
					low[f.node] = std::min(low[f.node], index[s]);
				continue;
			}
			const int i = f.node;
			stack.pop_back();
			if (!stack.empty())
				low[stack.back().node] = std::min(low[stack.back().node], low[i]);
			if (low[i] != index[i])
				continue;
			std::vector<int> c;
			for (int k = -1; k != i;)
			{
				k = open.back();
				open.pop_back();
				isOpen[k] = 0;
				c.push_back(k);
			}
			found.push_back(std::move(c));
		}
	}
	for (size_t k = found.size(); k-- > 0;)
	{
		std::vector<int>& c = found[k];
		std::sort(c.begin(), c.end(), [&](int a, int b) { return g.num[a] < g.num[b]; });
		u32 size = 0;
		for (const int i : c)
			size += weights[i];
		if (c.size() == 1 || size <= limit)
		{
			out.push_back(std::move(c));
			continue;
		}
		out.push_back({c[0]});
		c.erase(c.begin());
		Atoms(g, weights, limit, c, out);
	}
}

std::vector<Graph> Split(Graph& g, const std::vector<u32>& weights, u32 limit)
{
	std::vector<int> all;
	for (const int i : g.rpo)
	{
		if (i < static_cast<int>(g.nodes.size()))
			all.push_back(i);
	}
	std::vector<std::vector<int>> atoms;
	Atoms(g, weights, limit, all, atoms);

	std::vector<Graph> pieces;
	std::vector<std::pair<int, int>> at(g.nodes.size()); // piece, place
	u32 size = 0;
	for (const auto& a : atoms)
	{
		u32 w = 0;
		for (const int i : a)
			w += weights[i];
		if (pieces.empty() || size + w > limit)
		{
			pieces.emplace_back();
			size = 0;
		}
		size += w;
		for (const int i : a)
		{
			at[i] = {static_cast<int>(pieces.size() - 1), static_cast<int>(pieces.back().ids.size())};
			pieces.back().ids.push_back(i);
		}
	}
	const auto door = [&](int to) {
		Graph& p = pieces[at[to].first];
		auto it = std::find(p.doors.begin(), p.doors.end(), at[to].second);
		if (it == p.doors.end())
			it = p.doors.insert(p.doors.end(), at[to].second);
		p.entries = p.doors.size();
		return (at[to].first << 16) | static_cast<int>(it - p.doors.begin() + 1);
	};
	door(0);
	for (size_t i = 0; i < g.nodes.size(); i++)
	{
		Node& x = *g.nodes[i];
		x.over.clear();
		const auto edge = [&](int& to, int& piece) {
			if (to < 0)
				return;
			if (at[to].first == at[i].first)
			{
				to = at[to].second;
				return;
			}
			piece = door(to);
			to = -1;
		};
		edge(x.taken, x.takenPiece);
		edge(x.fall, x.fallPiece);
		for (Node::Jump& j : x.jumps)
			edge(j.to, j.piece);
	}
	for (Graph& p : pieces)
	{
		for (const int i : p.ids)
			p.nodes.push_back(std::move(g.nodes[i]));
	}
	return pieces;
}

bool Dominates(const Graph& g, int a, int b)
{
	while (b != a && b != g.root)
		b = g.idom[b];
	return a == b;
}
} // namespace gen
