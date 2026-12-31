// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// The portable unpack for VU1, on the runtime's own state: a copy of code in Vif_Unpack.cpp, which it has to follow.
#include "runtime.h"
#include <algorithm>
#include <cstring>
#include <wasm_simd128.h>

using uint = unsigned int;
struct Row { u32 _u32[4]; };
struct vifStruct { Row MaskRow, MaskCol; struct { u32 addr; } tag; s32 cmd, cl; u8 usn, start_aligned; };
struct VIFregisters { struct { u8 cl, wl; } cycle; u32 mode, num, mask; };
static vifStruct s_vif;
static VIFregisters s_regs;
#define MTVU_VifX s_vif
#define MTVU_VifXRegs s_regs
static const u8 nVifT[16] = {4, 2, 1, 0, 8, 4, 2, 0, 12, 6, 3, 0, 16, 8, 4, 2};
static u8* getVUptr(uint, int offset) { return g_mem + (offset & 0x3ff0); }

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

// The same in one step, V4-5 too. It can read up to 16 bytes from `src`.
template <u32 upk, bool usn>
static __fi v128_t vifElement(const u8* src, u32 pos)
{
	constexpr u32 vl = upk & 3, vn = upk >> 2, cs = 4 >> vl;
	v128_t v;
	if constexpr (upk == 15)
	{
		const v128_t d = wasm_u32x4_splat(*reinterpret_cast<const u16*>(src));
		const v128_t field = wasm_v128_and(d, wasm_u32x4_const(0x1F, 0x3E0, 0x7C00, 0x8000));
		return wasm_v128_or(wasm_v128_and(wasm_i32x4_shl(field, 3), wasm_u32x4_const(~0u, 0, 0, 0)),
			wasm_v128_or(wasm_v128_and(wasm_u32x4_shr(field, 2), wasm_u32x4_const(0, ~0u, 0, 0)),
				wasm_v128_or(wasm_v128_and(wasm_u32x4_shr(field, 7), wasm_u32x4_const(0, 0, ~0u, 0)),
					wasm_v128_and(wasm_u32x4_shr(field, 8), wasm_u32x4_const(0, 0, 0, ~0u)))));
	}
	else if constexpr (vl == 0)
		v = vn == 0 ? wasm_v128_load32_splat(src) : vn == 1 ? wasm_v128_load64_zero(src) : wasm_v128_load(src);
	else if constexpr (vl == 1)
		v = usn ? wasm_u32x4_load16x4(src) : wasm_i32x4_load16x4(src);
	else
	{
		const v128_t bytes = wasm_v128_load32_zero(src);
		v = usn ? wasm_u32x4_extend_low_u16x8(wasm_u16x8_extend_low_u8x16(bytes)) : wasm_i32x4_extend_low_i16x8(wasm_i16x8_extend_low_i8x16(bytes));
	}
	if constexpr (vn == 0)
		return vl == 0 ? v : wasm_i32x4_shuffle(v, v, 0, 0, 0, 0);
	if constexpr (vn == 1)
	{
		v = wasm_i32x4_shuffle(v, v, 0, 1, 0, 1);
		return pos + cs < 8 ? v : wasm_i32x4_replace_lane(v, 3, 0);
	}
	if constexpr (vn == 2)
		return ((pos + 3 * cs) & 7) ? v : wasm_i32x4_replace_lane(v, 3, 0);
	return v;
}

// A whole skipping write. kind 0: the values as they are, 1: with the row added, 2: with a mask, or in mode 2 or 3.
template <u32 upk, bool usn, int kind>
static void vifUnpackRun(const u8* data)
{
	constexpr u32 size = upk == 15 ? 2 : (4u >> (upk & 3)) * ((upk >> 2) + 1);
	const u32 wl = g_vif.regs.wl;
	const u32 skip = (g_vif.regs.cl - wl) * 16;
	v128_t row = wasm_v128_load(g_vif.row);
	u32 addr = g_vif.tag.addr, num = g_vif.regs.num, cl = g_vif.tag.cl, pos = (g_vif.tag.start & 1) * 4;

	// Per line of the mask: the lanes that take the value, the row, the column, and that stay.
	v128_t what[4][4];
	const u32 mode = upk == 15 ? (g_vif.regs.mode & 2 ? 3 : 0) : g_vif.regs.mode & 3;
	const bool keepSetsRow = (g_vif.regs.mode & 3) == 3;
	if constexpr (kind == 2)
	{
		const u32 mask = g_vif.tag.cmd & 0x10 ? g_vif.regs.mask : 0;
		for (u32 line = 0; line < 4; line++)
		{
			const v128_t n = wasm_v128_and(wasm_u32x4_make(mask >> (line * 8), mask >> (line * 8 + 2), mask >> (line * 8 + 4), mask >> (line * 8 + 6)), wasm_u32x4_const_splat(3));
			for (u32 k = 0; k < 4; k++)
				what[line][k] = wasm_i32x4_eq(n, wasm_u32x4_splat(k));
		}
	}
	do
	{
		v128_t v = vifElement<upk, usn>(data, pos & 7);
		u8* const dest = g_mem + (addr & 0x3FF0);
		if constexpr (kind == 1)
			v = wasm_i32x4_add(v, row);
		if constexpr (kind == 2)
		{
			const u32 line = std::min(cl, 3u);
			const v128_t* const w = what[line];
			if (mode == 1 || mode == 2)
				v = wasm_i32x4_add(v, row);
			const v128_t out = wasm_v128_or(wasm_v128_or(wasm_v128_and(v, w[0]), wasm_v128_and(row, w[1])),
				wasm_v128_or(wasm_v128_and(wasm_u32x4_splat(g_vif.col[line]), w[2]), wasm_v128_and(wasm_v128_load(dest), w[3])));
			if (mode >= 2)
				row = wasm_v128_bitselect(v, row, keepSetsRow ? wasm_v128_or(w[0], w[3]) : w[0]);
			v = out;
		}
		wasm_v128_store(dest, v);
		data += size;
		pos += size;
		addr += 16;
		if (++cl >= wl)
		{
			addr += skip;
			cl = 0;
		}
	} while (--num);
	if constexpr (kind == 2)
		wasm_v128_store(g_vif.row, row);
}

typedef void (*VifRunFn)(const u8* data);
#define VifRunVN(vn, usn, kind) vifUnpackRun<vn * 4, usn, kind>, vifUnpackRun<vn * 4 + 1, usn, kind>, vifUnpackRun<vn * 4 + 2, usn, kind>
#define VifRunSet(usn, kind) { VifRunVN(0, usn, kind), nullptr, VifRunVN(1, usn, kind), nullptr, VifRunVN(2, usn, kind), nullptr, VifRunVN(3, usn, kind), vifUnpackRun<15, usn, kind> }
// [kind][usn][format], null for the formats that do not exist
static const VifRunFn VifRuns[3][2][16] = {{VifRunSet(false, 0), VifRunSet(true, 0)}, {VifRunSet(false, 1), VifRunSet(true, 1)}, {VifRunSet(false, 2), VifRunSet(true, 2)}};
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

void Unpack(const u8* data)
{
	const u32 cycles = g_vif.regs.wl ? g_vif.regs.wl : 256, upk = g_vif.tag.cmd & 15, mode = g_vif.regs.mode & 3;
	if (g_vif.regs.cl >= cycles)
	{
		// V4-5 never adds the row.
		const int kind = (g_vif.tag.cmd & 0x10) || mode > 1 ? 2 : upk == 15 ? 0 : mode;
		if (const VifRunFn run = VifRuns[kind][g_vif.tag.usn != 0][upk])
			return run(data);
	}
	std::memcpy(&s_vif.MaskRow, g_vif.row, 32);
	s_vif.tag.addr = g_vif.tag.addr;
	s_vif.cmd = g_vif.tag.cmd;
	s_vif.cl = g_vif.tag.cl;
	s_vif.usn = g_vif.tag.usn;
	s_vif.start_aligned = g_vif.tag.start;
	s_regs = {{g_vif.regs.cl, g_vif.regs.wl}, g_vif.regs.mode, g_vif.regs.num, g_vif.regs.mask};
	const bool fill = s_regs.cycle.cl < (s_regs.cycle.wl ? s_regs.cycle.wl : 256);
	if (s_regs.mode)
		fill ? _nVifUnpackLoop<1, true, true>(data) : _nVifUnpackLoop<1, true, false>(data);
	else
		fill ? _nVifUnpackLoop<1, false, true>(data) : _nVifUnpackLoop<1, false, false>(data);
	std::memcpy(g_vif.row, &s_vif.MaskRow, 16);
}
