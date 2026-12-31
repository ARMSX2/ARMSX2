// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Defs.h"

// The messages between the VU thread and the translator that runs VU1 in a web engine (see VuWeb.h). Both are built from
// this file, so a change here needs a new engine.wasm (tools/vu1web/README.md). All of it is little endian and in words.

enum MTVU_EVENT // The items of the VU thread's ring, which the translator reads as they are
{
	MTVU_VU_EXECUTE, // Execute VU program
	MTVU_VU_WRITE_MICRO, // Write to VU micro-mem
	MTVU_VU_WRITE_DATA, // Write to VU data-mem
	MTVU_VIF_WRITE_COL, // Write to Vif col reg
	MTVU_VIF_WRITE_ROW, // Write to Vif row reg
	MTVU_VIF_WRITE_ROW_PAIR, // Write two words of the Vif row reg
	MTVU_VIF_UNPACK, // Execute Vif Unpack
	MTVU_NULL_PACKET, // Go back to beginning of buffer
	MTVU_RESET
};

// An unpack: vifStruct from its tag up to StructEnd, then these, in words after the event.
static constexpr u32 MTVU_UNPACK_VIF_BYTES = 30;
static constexpr u32 MTVU_UNPACK_REGS = 8; // VIFregistersMTVU
static constexpr u32 MTVU_UNPACK_REGS_BYTES = 24;
static constexpr u32 MTVU_UNPACK_SIZE = 14; // of the data, in bytes
static constexpr u32 MTVU_UNPACK_DATA = 15;

struct VuWebState // VU1 between two programs
{
	u32 vf[32][4];
	u32 vi[24]; // VI0-15, then the control registers up to P
	u32 acc[4];
	u32 row[4], col[4]; // of VIF1
	u32 tpc;
	s32 kick; // VU_Thread::kickAddr
	u32 pad[2];
	u8 mem[0x4000];
};

enum : u32
{
	VU_WEB_FAST = 1, // the host's own math, as the fast VU1 math setting
	VU_WEB_ALL_FLAGS = 2, // the VU flag hack is off
	VU_WEB_ROUND_SHIFT = 2, // FPRoundMode of the fast math, two bits
};

/// To the translator: this, then a VuWebState and the micro memory if hasState, then the ring's items.
struct VuWebRequest
{
	u32 number, hasState, mode, words;
};

/// Back: this, then the packets, VuWebProgram[programs], a VuWebState, and the micro memory if hasMicro.
struct VuWebReply
{
	u32 number, programs, hasMicro, failed;
};

struct VuWebProgram // With VU_WEB_FAST, its packets are packed
{
	u32 cycles, packetBytes;
};

/// By register descriptor, the bytes the GS reads of a PACKED quadword, a bit each. Packed packets leave out the others.
static constexpr u16 VU_WEB_GIF_BYTES[16] = {
	0x0003, // PRIM
	0x1111, // RGBAQ
	0x0FFF, // ST
	0x0033, // UV
	0x3F33, // XYZF2
	0x3F33, // XYZ2
	0x00FF, 0x00FF, // TEX0
	0x00FF, 0x00FF, // CLAMP
	0x3000, // FOG
	0x0000,
	0x3F33, // XYZF3
	0x3F33, // XYZ3
	0x01FF, // A+D
	0x0000, // NOP
};
