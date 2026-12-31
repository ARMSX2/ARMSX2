// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Common.h"
#include "DebugTools/PinePacket.h"
#include "Vif.h"
#include "Vif_Dma.h"
#include "Vif_Dynarec.h"
#include "MTVU.h"

enum UnpackOffset {
	OFFSET_X = 0,
	OFFSET_Y = 1,
	OFFSET_Z = 2,
	OFFSET_W = 3
};

static __fi u32 setVifRow(vifStruct& vif, u32 reg, u32 data) {
	vif.MaskRow._u32[reg] = data;
	return data;
}

// cycle derives from vif.cl
// mode derives from vifRegs.mode
// protSetsRow: a write-protected lane sets its row to the value (mode 3). The
// console does so for every format with one protected lane; for V4-5 with a
// row or column lane next to the protected one it set the row to 0 instead (and
// with X row-masked wrote 0 to Y), which this does not follow: no rule was found.
template< uint idx, uint mode, bool doMask, bool protSetsRow = (mode == 3) >
static __ri void writeXYZW(u32 offnum, u32 &dest, u32 data) {
	int n = 0;

	vifStruct& vif = MTVU_VifX;

	if (doMask) {
		const VIFregisters& regs = MTVU_VifXRegs;
		switch (vif.cl) {
			case 0:  n = (regs.mask >> (offnum * 2)) & 0x3;		break;
			case 1:  n = (regs.mask >> ( 8 + (offnum * 2))) & 0x3;	break;
			case 2:  n = (regs.mask >> (16 + (offnum * 2))) & 0x3;	break;
			default: n = (regs.mask >> (24 + (offnum * 2))) & 0x3;	break;
		}
	}

	// Four possible types of masking are handled below:
	//   0 - Data
	//   1 - MaskRow
	//   2 - MaskCol
	//   3 - Write protect

	switch (n) {
		case 0:
			switch (mode) {
				case 1:  dest = data + vif.MaskRow._u32[offnum]; break;
				case 2:  dest = setVifRow(vif, offnum, vif.MaskRow._u32[offnum] + data); break;
				case 3:  dest = setVifRow(vif, offnum, data); break;
				default: dest = data; break;
			}
			break;
		case 1: dest = vif.MaskRow._u32[offnum]; break;
		case 2: dest = vif.MaskCol._u32[std::min(vif.cl,3)]; break;
		case 3:
			if (protSetsRow)
				setVifRow(vif, offnum, data);
			break;
	}
}
// Writes one element's four values through mode and mask.
template < uint idx, uint mode, bool doMask >
static void UNPACK_V4(u32* dest, const void* src)
{
	const u32* v = static_cast<const u32*>(src);
	writeXYZW<idx,mode,doMask>(OFFSET_X, *(dest+0), v[0]);
	writeXYZW<idx,mode,doMask>(OFFSET_Y, *(dest+1), v[1]);
	writeXYZW<idx,mode,doMask>(OFFSET_Z, *(dest+2), v[2]);
	writeXYZW<idx,mode,doMask>(OFFSET_W, *(dest+3), v[3]);
}

// V4-5 never adds the row. On the console mode 1 writes the value as mode 0
// does, and modes 2 and 3 both write the value and set the row to it, as
// mode 3 does.
template< uint idx, uint mode, bool doMask >
static void UNPACK_V4_5(u32 *dest, const void* src)
{
	constexpr uint m = (mode >= 2) ? 3 : 0;
	constexpr bool p = (mode == 3);
	u16 data;
	std::memcpy(&data, src, sizeof(data));

	writeXYZW<idx,m,doMask,p>(OFFSET_X, *(dest+0),	((data & 0x001f) << 3));
	writeXYZW<idx,m,doMask,p>(OFFSET_Y, *(dest+1),	((data & 0x03e0) >> 2));
	writeXYZW<idx,m,doMask,p>(OFFSET_Z, *(dest+2),	((data & 0x7c00) >> 7));
	writeXYZW<idx,m,doMask,p>(OFFSET_W, *(dest+3),	((data & 0x8000) >> 8));
}

typedef void (*VifCWriteFn)(u32* dest, const void* src);

#define VifCModeSet(fn, idx, mode) { fn<idx, mode, false>, fn<idx, mode, true> }
#define VifCIdxSet(fn, idx) { VifCModeSet(fn, idx, 0), VifCModeSet(fn, idx, 1), VifCModeSet(fn, idx, 2), VifCModeSet(fn, idx, 3) }

// [idx][mode][doMask]
static const VifCWriteFn VifCWrite[2][4][2] = { VifCIdxSet(UNPACK_V4, 0), VifCIdxSet(UNPACK_V4, 1) };
static const VifCWriteFn VifCWriteV45[2][4][2] = { VifCIdxSet(UNPACK_V4_5, 0), VifCIdxSet(UNPACK_V4_5, 1) };

#undef VifCIdxSet
#undef VifCModeSet

// One component of an element: 32 bits, or 16 or 8 bits sign- or zero-extended.
static __fi u32 vifComponent(const u8* p, u32 vl, bool usn)
{
	switch (vl)
	{
		case 0: { u32 v; std::memcpy(&v, p, 4); return v; }
		case 1: { u16 v; std::memcpy(&v, p, 2); return usn ? v : static_cast<u32>(static_cast<s32>(static_cast<s16>(v))); }
		default: return usn ? *p : static_cast<u32>(static_cast<s32>(static_cast<s8>(*p)));
	}
}

// The values one element of any format but V4-5 writes before mode and mask.
// `pos` is the element's byte position in its 64-bit unit of the stream. As on
// the console: S writes x to all four lanes; V2 writes (x, y, x, w) with w = y
// when y lies in x's 64-bit unit, else 0; V3's W is the next component-sized
// field of the stream when it lies in the 64-bit unit of the element's last
// byte, else 0.
static __fi void vifElementValues(u32* out, const u8* src, u32 upk, bool usn, u32 pos)
{
	const u32 vl = upk & 3;
	const u32 vn = (upk >> 2) & 3;
	const u32 cs = 4 >> vl;
	const u32 x = vifComponent(src, vl, usn);
	switch (vn)
	{
		case 0:
			out[0] = out[1] = out[2] = out[3] = x;
			break;
		case 1:
		{
			const u32 y = vifComponent(src + cs, vl, usn);
			out[0] = x;
			out[1] = y;
			out[2] = x;
			out[3] = (pos + cs) < 8 ? y : 0;
			break;
		}
		case 2:
			out[0] = x;
			out[1] = vifComponent(src + cs, vl, usn);
			out[2] = vifComponent(src + 2 * cs, vl, usn);
			out[3] = ((pos + 3 * cs) & 7) ? vifComponent(src + 3 * cs, vl, usn) : 0;
			break;
		default:
			out[0] = x;
			out[1] = vifComponent(src + cs, vl, usn);
			out[2] = vifComponent(src + 2 * cs, vl, usn);
			out[3] = vifComponent(src + 3 * cs, vl, usn);
			break;
	}
}

//----------------------------------------------------------------------------
// Unpack Setup Code
//----------------------------------------------------------------------------

_vifT void vifUnpackSetup(const u32 *data) {

	vifStruct& vifX = GetVifX;

	GetVifX.unpackcalls++;

	if (GetVifX.unpackcalls > 3)
	{
		vifExecQueue(idx);
	}
	//if (!idx) vif0FLUSH(); // Only VU0?

	vifX.usn   = (vifXRegs.code >> 14) & 0x01;
	int vifNum = (vifXRegs.code >> 16) & 0xff;

	if (vifNum == 0) vifNum = 256;
	vifXRegs.num =  vifNum;

	// This is for use when XGKick is synced as VIF can overwrite XG Kick data as it's transferring out
	// Test with Aggressive Inline Skating, or K-1 Premium 2005 Dynamite!
	// VU currently flushes XGKICK on VU1 end so no need for this, yet
	/*if (idx == 1 && VU1.xgkickenable && !(VU0.VI[REG_TPC].UL & 0x100))
	{
		// Catch up first, then the unpack cycles
		_vuXGKICKTransfer(cpuRegs.cycle - VU1.xgkicklastcycle, false);
		_vuXGKICKTransfer(vifNum * 2, false);
	}*/

	// Traditional-style way of calculating the gsize, based on VN/VL parameters.
	// Useful when VN/VL are known template params, but currently they are not so we use
	// the LUT instead (for now).
	//uint vl = vifX.cmd & 0x03;
	//uint vn = (vifX.cmd >> 2) & 0x3;
	//uint gsize = ((32 >> vl) * (vn+1)) / 8;

	const u8& gsize = nVifT[vifX.cmd & 0x0f];

	uint wl = vifXRegs.cycle.wl ? vifXRegs.cycle.wl : 256;

	if (wl <= vifXRegs.cycle.cl) { //Skipping write
		vifX.tag.size = ((vifNum * gsize) + 3) / 4;
		nVif[idx].slow = 0;
	}
	else { //Filling write
		int n = vifXRegs.cycle.cl * (vifNum / wl) +
		        _limit(vifNum % wl, vifXRegs.cycle.cl);

		vifX.tag.size = ((n * gsize) + 3) >> 2;
		nVif[idx].slow = 1;
	}

	u32 addr = vifXRegs.code;
	if (idx && ((addr>>15)&1)) addr += vif1Regs.tops;
	vifX.tag.addr = (addr<<4) & (idx ? 0x3ff0 : 0xff0);

	VIF_LOG("Unpack VIF%x, QWC %x tagsize %x", idx, vifNum, vifX.tag.size);

	vifX.cl			 = 0;
	vifX.tag.cmd	 = vifX.cmd;
	GetVifX.pass	 = 1;

	//Ugh things are never easy.
	//Alright, in most cases with V2 and V3 we only need to know if its offset 32bits.
	//However in V3-16 if the data it requires ends on a QW boundary of the source data
	//the W vector becomes 0, so we need to know how far through the current QW the data begins.
	//same happens with V3 8
	vifX.start_aligned = 4-((vifX.vifpacketsize-1) & 0x3);
	//DevCon.Warning("Aligned %d packetsize at data start %d", vifX.start_aligned, vifX.vifpacketsize - 1);
}

template void vifUnpackSetup<0>(const u32 *data);
template void vifUnpackSetup<1>(const u32 *data);

alignas(16) nVifStruct nVif[2];

#ifdef PCSX2_RECOMPILER_TESTS
bool g_vif_test_c_unpack = false;
#endif

// Interpreter-style SSE unpacks.  Array layout matches the interpreter C unpacks.
//  ([USN][Masking][Unpack Type]) [curCycle]
#if defined(_M_X86)
alignas(16) nVifCall nVifUpk[(2 * 2 * 16) * 4];

// This is used by the interpreted SSE unpacks only.  Recompiled SSE unpacks
// and the interpreted C unpacks use the vif.MaskRow/MaskCol members directly.
//  [MaskNumber][CycleNumber][Vector]
alignas(16) u32 nVifMask[3][4][4] = {};
#endif

// Number of bytes of data in the source stream needed for each vector.
// [equivalent to ((32 >> VL) * (VN+1)) / 8]
alignas(16) const u8 nVifT[16] = {
	4, // S-32
	2, // S-16
	1, // S-8
	0, // ----
	8, // V2-32
	4, // V2-16
	2, // V2-8
	0, // ----
	12,// V3-32
	6, // V3-16
	3, // V3-8
	0, // ----
	16,// V4-32
	8, // V4-16
	4, // V4-8
	2, // V4-5
};

// ----------------------------------------------------------------------------
template <int idx, bool doMode, bool isFill>
__ri void _nVifUnpackLoop(const u8* data);

typedef void FnType_VifUnpackLoop(const u8* data);
typedef FnType_VifUnpackLoop* Fnptr_VifUnpackLoop;

// Unpacks Until 'Num' is 0
alignas(16) static const Fnptr_VifUnpackLoop UnpackLoopTable[2][2][2] = {
	{
		{_nVifUnpackLoop<0, 0, 0>, _nVifUnpackLoop<0, 0, 1>},
		{_nVifUnpackLoop<0, 1, 0>, _nVifUnpackLoop<0, 1, 1>},
	},
	{
		{_nVifUnpackLoop<1, 0, 0>, _nVifUnpackLoop<1, 0, 1>},
		{_nVifUnpackLoop<1, 1, 0>, _nVifUnpackLoop<1, 1, 1>},
	},
};
// ----------------------------------------------------------------------------

void resetNewVif(int idx)
{
	// Safety Reset : Reassign all VIF structure info, just in case the VU1 pointers have
	// changed for some reason.

	nVif[idx].idx   = idx;
	nVif[idx].bSize = 0;
	nVif[idx].slow = 0;
	std::memset(nVif[idx].buffer, 0, sizeof(nVif[idx].buffer));

	if (CanUseVifDynarec())
		dVifReset(idx);
}

void releaseNewVif(int idx)
{
}

static __fi u8* getVUptr(uint idx, int offset)
{
	return (u8*)(vuRegs[idx].Mem + (offset & (idx ? 0x3ff0 : 0xff0)));
}


// V3 and filling writes read up to two words past an unpack's data: V3's W
// lane is the next field when it lies in the element's 64-bit unit, and a
// filling write takes the first two components of the next, unconsumed
// element. On the console both read the stream as it arrives, padding in the
// data's last word included.
//
// Captured, normal-mode DMA: when the unpack's last write is a fill whose next
// element would begin past the end of the transfer, the VIF does not wait for
// more data and does not read past the transfer; the fill reads as if the next
// element began two components (V2, V4), one component (V3, S) or two bytes
// (V4-5) before the end of the data (all 13 formats, the data ending at a
// 64-bit boundary). When the next element begins inside the padding of the
// data's last word, the fill reads the padding as usual (V3-16, V3-8, V2-8,
// S-8 captured), and so does V3's W.
//
// Beyond the capture: the emulator takes the end of every transfer it is
// handed as such an end. That covers each chain tag's data (REF with the
// UNPACK in the tag included), TTE tag words, each half of an MFIFO wrap and
// each FIFO write, where the console may have the next data in its FIFO. The
// console also repeated the end of the data mid-transfer when the next
// quadword had not yet arrived, a timing race the emulator does not model.
//
// This puts those bytes at the end of the data, `end` bytes into `buf`,
// followed by zeros; `buf` must hold 8 bytes past `end`.
void vifFillFromDataEnd(u8* buf, u32 end, u32 upk)
{
	const u32 vl = upk & 3;
	const u32 vn = (upk >> 2) & 3;
	const u32 back = (vl == 3) ? 2 : ((4u >> vl) << (vn & 1));
	if (end < back)
		return;
	u8 bytes[8] = {};
	std::memcpy(bytes, buf + end - back, back);
	std::memcpy(buf + end, bytes, sizeof(bytes));
}

// Where the data of an unpack ends when its last write is a fill whose next
// element would begin past the end of the transfer (`bytes` of data, padding
// included, end it); 0 otherwise.
static u32 vifTransferEndFill(const vifStruct& vif, const VIFregisters& vifRegs, uint wl, u32 bytes)
{
	uint num = (vifRegs.code >> 16) & 0xff;
	if (!num)
		num = 256;
	const uint cl = vifRegs.cycle.cl;
	const uint r = num % wl;
	if (r != 0 && r <= cl)
		return 0; // the last write is data
	const uint n = cl * (num / wl) + std::min(r, cl);
	const u32 end = n * nVifT[vif.cmd & 0x0f];
	return (end == bytes) ? end : 0; // else it begins in the padding, which the transfer holds
}

// The unpack of a full transfer that reads past its data (V3, filling
// writes) or whose data was gathered from earlier transfers. Out of line, so
// that the other unpacks run as they did before V3's W lane and the fills
// followed the console: V3 and fill unpacks need the words after the data,
// which the transfer may not hold, and a last fill whose next element would
// begin past the end of the transfer reads the end of the data instead.
template <int idx>
static __noinline void nVifUnpackTail(const u8* data, s32 size, u32 rest, bool isFill, uint wl)
{
	nVifStruct&   v       = nVif[idx];
	vifStruct&    vif     = GetVifX;
	VIFregisters& vifRegs = vifXRegs;

	const u32* const after = reinterpret_cast<const u32*>(data + size);
	u32 tail[2] = {rest ? after[0] : 0u, rest >= 2 ? after[1] : 0u};

	if (v.bSize) // Last transfer was partial
	{
		memcpy(&v.buffer[v.bSize], data, size);
		v.bSize += size;
		size = v.bSize;
		data = v.buffer;

		vif.cl = 0;
		vifRegs.num = (vifXRegs.code >> 16) & 0xff; // grab NUM form the original VIFcode input.
		if (!vifRegs.num)
			vifRegs.num = 256;
	}

	// The data goes in the buffer, followed by the words after it, when it was
	// gathered there or a last fill reads past the end of the transfer.
	const u32 fill_end = (isFill && !rest) ? vifTransferEndFill(vif, vifRegs, wl, size) : 0;
	if (data == v.buffer || fill_end)
	{
		if (data != v.buffer)
			memcpy(v.buffer, data, size);
		data = v.buffer;
		memcpy(&v.buffer[size], tail, sizeof(tail));
		if (fill_end)
			vifFillFromDataEnd(v.buffer, fill_end, vif.cmd);
		memcpy(tail, &v.buffer[size], sizeof(tail));
	}

	if (!idx || !THREAD_VU1)
	{
		if (CanUseVifDynarec())
			dVifUnpack<idx>(data, isFill);
		else
			_nVifUnpack(idx, data, vifRegs.mode, isFill);
	}
	else
		vu1Thread.VifUnpack(vif, vifRegs, data, size, tail[0], tail[1]);
}

template <int idx, bool readsPast>
int nVifUnpack(const u8* data)
{
	nVifStruct&   v       = nVif[idx];
	vifStruct&    vif     = GetVifX;
	VIFregisters& vifRegs = vifXRegs;

	const uint wl     = vifRegs.cycle.wl ? vifRegs.cycle.wl : 256;
	const uint ret    = std::min(vif.vifpacketsize, vif.tag.size);
	const bool isFill = (vifRegs.cycle.cl < wl);
	// Leave room for the words appended by nVifUnpackTail and vifFillFromDataEnd.
	constexpr u32 payload = 256 * 16;
	static_assert(sizeof(v.buffer) >= payload + 2 * sizeof(u32));
	if (v.bSize > payload || ret > (payload - v.bSize) / sizeof(u32)) [[unlikely]]
	{
		Console.Warning("VIF%d UNPACK buffer overflow: offset %u, transfer %u words", idx, v.bSize, ret);
		vif.pass = 0;
		vif.tag.size = 0;
		vif.cmd = 0;
		vifRegs.num = 0;
		v.bSize = 0;
		return ret;
	}
	const s32 size = ret << 2;
	if (idx && PinePacket::Active()) [[unlikely]]
		PinePacket::Upload(data, size, vifRegs.code, vif.tag.addr, v.bSize, false);

	if (ret == vif.tag.size) // Full Transfer
	{
		// Filling writes read up to two words past the data and may read past
		// the end of the transfer (see vifFillFromDataEnd), and gathered data
		// is not where it lies: one load tests both. V3, which reads at most
		// the words after the data, is its own instance (readsPast).
		static_assert(offsetof(nVifStruct, slow) == offsetof(nVifStruct, bSize) + 4 && offsetof(nVifStruct, bSize) % 8 == 0);
		u64 gathered_or_slow;
		std::memcpy(&gathered_or_slow, &v.bSize, sizeof(gathered_or_slow));
		if (gathered_or_slow) [[unlikely]]
			nVifUnpackTail<idx>(data, size, vif.vifpacketsize - ret, isFill, wl);
		else if (!idx || !THREAD_VU1)
		{
			if (CanUseVifDynarec())
				dVifUnpack<idx>(data, isFill);
			else
				_nVifUnpack(idx, data, vifRegs.mode, isFill);
		}
		else if constexpr (readsPast)
		{
			const u32 rest = vif.vifpacketsize - ret;
			const u32* const after = reinterpret_cast<const u32*>(data + size);
			vu1Thread.VifUnpack(vif, vifRegs, data, size, rest ? after[0] : 0u, rest >= 2 ? after[1] : 0u);
		}
		else
			vu1Thread.VifUnpack(vif, vifRegs, data, size);

		vif.pass     = 0;
		vif.tag.size = 0;
		vif.cmd      = 0;
		vifRegs.num  = 0;
		v.bSize      = 0;
	}
	else // Partial Transfer
	{
		memcpy(&v.buffer[v.bSize], data, size);
		v.bSize += size;
		vif.tag.size -= ret;

		const u8& vSize = nVifT[vif.cmd & 0x0f];

		// We need to provide accurate accounting of the NUM register, in case games decided
		// to read back from it mid-transfer.  Since so few games actually use partial transfers
		// of VIF unpacks, this code should not be any bottleneck.

		if (!isFill)
		{
			vifRegs.num -= (size / vSize);
		}
		else
		{
			int dataSize = (size / vSize);
			vifRegs.num = vifRegs.num - (((dataSize / vifRegs.cycle.cl) * (vifRegs.cycle.wl - vifRegs.cycle.cl)) + dataSize);
		}
	}

	return ret;
}

template int nVifUnpack<0, false>(const u8* data);
template int nVifUnpack<1, false>(const u8* data);
template int nVifUnpack<0, true>(const u8* data);
template int nVifUnpack<1, true>(const u8* data);

// ----------------------------------------------------------------------------
//  Unpacking Optimization notes:
// ----------------------------------------------------------------------------
// Some games send a LOT of single-cycle packets (God of War, SotC, TriAce games, etc),
// so we always need to be weary of keeping loop setup code optimized.  It's not always
// a "win" to move code outside the loop, like normally in most other loop scenarios.
//
// The biggest bottleneck of the current code is the call/ret needed to invoke the SSE
// unpackers.  A better option is to generate the entire vifRegs.num loop code as part
// of the SSE template, and inline the SSE code into the heart of it.  This both avoids
// the call/ret and opens the door for resolving some register dependency chains in the
// current emitted functions.  (this is what zero's SSE does to get it's final bit of
// speed advantage over the new vif). --air
//
// The BEST optimizatin strategy here is to use data available to us from the UNPACK dispatch
// -- namely the unpack type and mask flag -- in combination mode and usn values -- to
// generate ~600 special versions of this function.  But since it's an interpreter, who gives
// a crap?  Really? :p
//

// What a filling write holds before mode and mask: (a, b, a, b), a the next
// element's first component, b its second when that lies in the same 64-bit
// unit of the stream (`pos` is the element's byte position in its unit), else
// 0. S gives (a, a, a, a).
static void vifFillValues(u32* out, const u8* src, u32 upk, bool usn, u32 pos)
{
	const u32 vl = upk & 3;
	const u32 vn = (upk >> 2) & 3;
	const u32 cs = 4 >> vl;
	const u32 a = vifComponent(src, vl, usn);
	const u32 b = (vn == 0) ? a : ((pos + cs) < 8 ? vifComponent(src + cs, vl, usn) : 0);
	out[0] = a;
	out[1] = b;
	out[2] = a;
	out[3] = b;
}

// A whole skipping write without a mask, in mode 0 or 1: most unpacks. Any format but V4-5.
template <u32 upk, bool usn, bool addRow>
static void vifUnpackRun(u8* mem, u32 addrMask, vifStruct& vif, VIFregisters& vifRegs, const u8* data)
{
	constexpr u32 size = (4u >> (upk & 3)) * ((upk >> 2) + 1);
	const u32 wl = vifRegs.cycle.wl;
	const u32 skip = (vifRegs.cycle.cl - wl) * 16;
	const u32 row[4] = {vif.MaskRow._u32[0], vif.MaskRow._u32[1], vif.MaskRow._u32[2], vif.MaskRow._u32[3]};
	u32 addr = vif.tag.addr, num = vifRegs.num, cl = 0, pos = (vif.start_aligned & 1) * 4;
	do
	{
		alignas(16) u32 v[4];
		vifElementValues(v, data, upk, usn, pos & 7);
		if constexpr (addRow)
		{
			for (int i = 0; i < 4; i++)
				v[i] += row[i];
		}
		std::memcpy(mem + (addr & addrMask), v, sizeof(v));
		data += size;
		pos += size;
		addr += 16;
		if (++cl >= wl)
		{
			addr += skip;
			cl = 0;
		}
	} while (--num);
	vif.tag.addr = addr;
	vif.cl = cl;
	vifRegs.num = 0;
}

typedef void (*VifRunFn)(u8* mem, u32 addrMask, vifStruct& vif, VIFregisters& vifRegs, const u8* data);
#define VifRunVN(vn, usn, row) vifUnpackRun<vn * 4, usn, row>, vifUnpackRun<vn * 4 + 1, usn, row>, vifUnpackRun<vn * 4 + 2, usn, row>, nullptr
#define VifRunSet(usn, row) { VifRunVN(0, usn, row), VifRunVN(1, usn, row), VifRunVN(2, usn, row), VifRunVN(3, usn, row) }
// [mode][usn][format], null for V4-5 and the formats that do not exist
static const VifRunFn VifRuns[2][2][16] = {{VifRunSet(false, false), VifRunSet(true, false)}, {VifRunSet(false, true), VifRunSet(true, true)}};
#undef VifRunSet
#undef VifRunVN

// size - size of the packet fragment incoming from DMAC.
template <int idx, bool doMode, bool isFill>
__ri void _nVifUnpackLoop(const u8* data)
{
	vifStruct& vif = MTVU_VifX;
	VIFregisters& vifRegs = MTVU_VifXRegs;

	// skipSize used for skipping writes only
	const int skipSize = (vifRegs.cycle.cl - vifRegs.cycle.wl) * 16;

	const bool usn = !!vif.usn;
	const u32 upk = vif.cmd & 0x0f;
	const bool doMask = !!(vif.cmd & 0x10);
	const uint mode = doMode ? (vifRegs.mode & 3) : 0;
	const u8 vSize = nVifT[upk];
	const bool v45 = upk == 0xf;
	const VifCWriteFn write = (v45 ? VifCWriteV45 : VifCWrite)[idx][mode][doMask];

	// Byte position of the data in its 64-bit unit of the stream.
	const u8* const start = data;
	const u32 startPos = (vif.start_aligned & 1) * 4;

	pxAssume(vif.cl == 0);

	if constexpr (!isFill)
	{
		const VifRunFn run = (doMask || mode > 1) ? nullptr : VifRuns[mode][usn][upk];
		if (run)
		{
			run(vuRegs[idx].Mem, idx ? 0x3ff0 : 0xff0, vif, vifRegs, data);
			return;
		}
	}

	do
	{
		u8* dest = getVUptr(idx, vif.tag.addr);

		if (v45)
		{
			// A V4-5 fill decodes its next element as data.
			write(reinterpret_cast<u32*>(dest), data);
		}
		else
		{
			alignas(16) u32 values[4];
			const u32 pos = (startPos + static_cast<u32>(data - start)) & 7;
			if (isFill && vif.cl >= vifRegs.cycle.cl)
				vifFillValues(values, data, upk, usn, pos);
			else
				vifElementValues(values, data, upk, usn, pos);
			write(reinterpret_cast<u32*>(dest), values);
		}

		vif.tag.addr += 16;
		--vifRegs.num;
		++vif.cl;

		if (isFill)
		{
			if (vif.cl <= vifRegs.cycle.cl)
				data += vSize;
			else if (vif.cl == vifRegs.cycle.wl)
				vif.cl = 0;
		}
		else
		{
			data += vSize;

			if (vif.cl >= vifRegs.cycle.wl)
			{
				vif.tag.addr += skipSize;
				vif.cl = 0;
			}
		}
	} while (vifRegs.num);
}

__fi void _nVifUnpack(int idx, const u8* data, uint mode, bool isFill)
{
	UnpackLoopTable[idx][!!mode][isFill](data);
}
