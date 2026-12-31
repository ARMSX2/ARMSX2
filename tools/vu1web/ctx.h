// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// VU1's state as the generated code and the runtime share it.
#pragma once
#include "common/Pcsx2Defs.h"
#include <cstddef>

struct alignas(16) Vec4
{
	u32 v[4];
};

struct Status
{
	Vec4 sticky; // lane 0 also holds the bits DIV and FSSET set, at their own places (0xFF0)
	Vec4 mac;
};

struct alignas(16) Ctx
{
	Vec4 vf[32];
	Vec4 acc[2]; // the four lanes as doubles, denormals as zero
	Status status[4];
	Vec4 sticky; // of the newest status instance
	Vec4 mac[4];
	Vec4 lastMac;
	Vec4 slowMac, slowSticky, slowAcc[2]; // what the slow FMAC hands back next to its result
	u32 vi[16];
	u32 clip[4];
	u32 q[2], p[2];
	u32 i, r;
	u32 divFlag, viBackup;
	s32 kickAddr;
	u32 top, itop;
	u32 cycles;
	u32 nextPC;
	u32 numbers; // the address of the program's gen::Result::numbers
	// The node left * 2, + 1 if it was left before it ran. Or the piece of a split program to go on in << 16, + its door.
	u32 exit;
	u32 endStatus, endMac, endClip, endQ, endP, endTPC; // what an E bit leaves
};
