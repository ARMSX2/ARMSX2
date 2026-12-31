// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include "ctx.h"
#include <vector>

struct Vif // what an unpack reads
{
	alignas(16) u32 row[4];
	u32 col[4];
	struct Tag
	{
		u32 addr, size, word;
		u16 wl, clTag;
		s32 cmd, pass, cl;
		u8 usn, start;
	} tag;
	struct Regs
	{
		u8 cl, wl, pad[2];
		u32 mode, num, mask, itop, top;
	} regs;
};
struct Stats
{
	u64 runs, calls, slow, fallbacks, tooLong, programs, bytes, nodes, pairs, irreducible, lastFallback, explored, split, largest;
};

extern Ctx g_ctx;
extern u8 g_mem[], g_micro[];
extern Vif g_vif;
extern Stats g_stats;
extern std::vector<u8> g_packets;
extern bool g_pack; // leave out what the GS doesn't look at
extern bool g_fast;
extern u32 g_round; // FPRoundMode, for g_fast
extern bool g_allFlags; // the flag hack is off
extern u32 g_stops; // at the D and T bits, one bit each

bool Execute(u32 pc); // False: it came to a block that can't be translated
extern "C" void KickFire();
void WriteMicro(u32 addr, const void* data, u32 size);
void Unpack(const u8* data);
