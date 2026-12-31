// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include "wasmgen.h"

namespace gen
{
struct Graph
{
	std::vector<std::unique_ptr<Node>> nodes; // 0 is the entry
	std::vector<u8> readMask;
	std::vector<int> rpo, num, idom;
	std::vector<bool> header, merge;
	std::vector<int> doors; // blocks a loop is entered at besides its first: reached through a switch at the very top
	int root = 0; // the switch, a node after the last, or block 0 without one
	u32 irreducible = 0, explored = 0;
	std::vector<int> ids; // of a piece of a split program: the blocks' numbers in the whole one
	size_t entries = 0; // and how many of the doors other pieces enter it at
};
u32 JumpPC(const Node& n); // or ~0
Graph BuildGraph(const u8* micro, u32 pc, const vuaot::PipeState& entry, bool stickySet, const Config& cfg);
void Merge(Graph& g, u32 maxNodes);
void Order(Graph& g); // doors already there stay
std::vector<Graph> Split(Graph& g, const std::vector<u32>& weights, u32 limit);
bool Dominates(const Graph& g, int a, int b);
} // namespace gen
