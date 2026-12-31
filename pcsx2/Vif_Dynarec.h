// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "Memory.h"
#include "Vif.h"
#include "Vif_HashBucket.h"
#include "VU.h"

typedef u32 (*nVifCall)(void*, const void*);
typedef void (*nVifrecCall)(uptr dest, uptr src);

extern void _nVifUnpack(int idx, const u8* data, uint mode, bool isFill);
extern void dVifReset(int idx);
extern void dVifRelease(int idx);
#if defined(_M_X86)
extern void VifUnpackSSE_Init();
#endif

_vifT extern void dVifUnpack(const u8* data, bool isFill);

struct nVifStruct
{
	// Buffer for partial transfers (should always be first to ensure alignment)
	// Maximum buffer size is 256 (vifRegs.Num max range) * 16 (quadword), plus
	// the two words an unpack can read past its data.
	alignas(16) u8 buffer[256*16 + 16];
	u32            bSize; // Size of 'buffer'
	// Set by the unpack's setup for filling writes, which read past their data:
	// nVifUnpack tests it with bSize in one load, so the other unpacks pay
	// nothing for the words after the data.
	u32            slow;

	// VIF0 or VIF1 - provided for debugging helpfulness only, and is generally unused.
	// (templates are used for most or all VIF indexing)
	u32                     idx;

	u8*                     recWritePtr; // current write pos into the reserve
	u8*                     recEndPtr;

	HashBucket              vifBlocks;   // Vif Blocks


	nVifStruct() = default;
};

extern void resetNewVif(int idx);

alignas(16) extern nVifStruct nVif[2];
#if defined(_M_X86)
// The x86 build's generated interpreter unpackers.
alignas(16) extern nVifCall nVifUpk[(2 * 2 * 16) * 4]; // ([USN][Masking][Unpack Type]) [curCycle]
alignas(16) extern u32      nVifMask[3][4][4];         // [MaskNumber][CycleNumber][Vector]
#endif

static constexpr bool newVifDynaRec = 1; // Use code in Vif_Dynarec.inl

#ifdef PCSX2_RECOMPILER_TESTS
// Tests set this to send every unpack through the C unpacker, the path an
// unpack takes when it would run past the end of VU data memory.
extern bool g_vif_test_c_unpack;
#endif

/// Generated VIF unpackers share the VM executable-code allocation.  The
/// interpreter-only iOS path deliberately leaves that allocation absent, so
/// every VIF dispatch site must use this capability check before touching a
/// generated unpacker or its cache.
inline bool CanUseVifDynarec()
{
#ifdef PCSX2_RECOMPILER_TESTS
	if (g_vif_test_c_unpack)
		return false;
#endif
	return newVifDynaRec && SysMemory::HasCodeMemory();
}
