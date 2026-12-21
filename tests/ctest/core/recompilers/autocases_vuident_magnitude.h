// GENERATED from a console capture (two byte-identical runs). Do not edit by
// hand.
//
// VU0 macro mode. Each row loads vf1 (fs), vf2 (ft), vf3 and a zero vf7, writes
// Q and I with CTC2, seeds ACC with VADDA.xyzw vf3 + vf7, clears the status flag,
// then runs the op .xyzw with fd = vf4 and records vf4 (an A-form's ACC through
// a MADDw readback), the MAC flag and the status flag.
//
// kVuMagCases: one row per sub-shape of exponent-255 words the host single holds
// as Inf or NaN; `lanes` marks the lanes of that shape (bit 3 = x).
// kVuOpLaneCases: OPMULA and OPMSUB rows with an exponent-255 multiplicand times
// zero in `lane` (1 = y).
#pragma once
#include <common/Pcsx2Types.h>

namespace console_vuident_magnitude {

enum VuMagShape {
	kAddBothTop, // add: both operands exponent 255, finite answer
	kAddNearFinite, // add: exponent 255 against 231..254, finite answer
	kAddNearTop, // add: exponent 255 against 231..254, exponent-255 answer
	kAddToTop, // add: finite operands, exponent-255 answer
	kMulTopFinite, // mul: exponent-255 operand, finite answer
	kMulTopTop, // mul: exponent-255 operand and answer, other not +-1
	kMulToTop, // mul: finite operands, exponent-255 answer
	kMaddCancel, // madd: acc +- 1*x cancels, x exponent 255
	kMaddProdTopAccTop, // madd: product at or past 2^128, exponent-255 ACC
	kMaddProdTopAccFinite, // madd: product at or past 2^128, finite ACC
	kMaddMultTopAccFinite, // madd: exponent-255 multiplicand, finite product, finite ACC
	kMaddMultTopAccTop, // madd: exponent-255 multiplicand, product 231..254, exponent-255 ACC
	kMaddAccTopProdNear, // madd: exponent-255 ACC, finite multiplicands, product 231..254
	kMaddToTop, // madd: finite operands and ACC, exponent-255 answer
	kVuMagShapeCount,
};
inline constexpr const char* kVuMagShapeName[] = {
	"AddBothTop",
	"AddNearFinite",
	"AddNearTop",
	"AddToTop",
	"MulTopFinite",
	"MulTopTop",
	"MulToTop",
	"MaddCancel",
	"MaddProdTopAccTop",
	"MaddProdTopAccFinite",
	"MaddMultTopAccFinite",
	"MaddMultTopAccTop",
	"MaddAccTopProdNear",
	"MaddToTop",
};

struct VuMagCase {
	u16 row;          // row number in the capture
	u8 shape;         // VuMagShape
	u8 lanes;         // lanes of that shape, bit 3 = x
	const char* op;
	u8 funct;
	s8 sub;           // the fd field of the 0x3C-0x3F table, -1 for a primary op
	u32 fs[4], ft[4], acc[4], q, i;
	u32 out[4];
	u16 mac, stat;
};

inline constexpr VuMagCase kVuMagCases[] = {
	{3003, kAddBothTop, 0xF, "ADDz", 0x02, -1, {0xFFC00000, 0xFFC00000, 0xFFC00000, 0xFFC00000}, {0xC0400000, 0x80800000, 0x7FFFFFFE, 0x57538AFB}, {0xFFC00000, 0xC0400000, 0x80400000, 0xBF800000}, 0x00000000, 0x7F800000, {0x7EFFFFF8, 0x7EFFFFF8, 0x7EFFFFF8, 0x7EFFFFF8}, 0x0000, 0x0000},
	{2248, kAddNearFinite, 0xF, "ADDz", 0x02, -1, {0x7F800001, 0x7F800001, 0x7F800001, 0x7F800001}, {0x7FFFFFFF, 0xFFC00000, 0xFF000000, 0xFAA2E287}, {0xFF800001, 0x90DDEA8B, 0x80800000, 0x7F800000}, 0x7FC00000, 0x7F800000, {0x7F000002, 0x7F000002, 0x7F000002, 0x7F000002}, 0x0000, 0x0000},
	{2672, kAddNearTop, 0xF, "ADDz", 0x02, -1, {0x7F000000, 0x7F000000, 0x7F000000, 0x7F000000}, {0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0x7F800000}, {0x7F000000, 0x7F000000, 0x7F000000, 0x7F000000}, 0x7FFFFFFF, 0xFFFFFFFF, {0xFFBFFFFF, 0xFFBFFFFF, 0xFFBFFFFF, 0xFFBFFFFF}, 0x00F0, 0x0082},
	{1589, kAddToTop, 0xF, "ADD", 0x28, -1, {0x7F7FFFFF, 0x7F7FFFFF, 0x7F7FFFFF, 0x7F7FFFFF}, {0x7F7FFFFF, 0x7F7FFFFF, 0x7F7FFFFF, 0x7F7FFFFF}, {0xFF800000, 0x80400000, 0xFF800000, 0x80400000}, 0x7F7FFFFF, 0x7F7FFFFF, {0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF}, 0x0000, 0x0000},
	{2591, kMulTopFinite, 0xF, "MULx", 0x18, -1, {0x80800000, 0x80800000, 0x80800000, 0x80800000}, {0xFF800000, 0xEBB13887, 0xBF800000, 0x7FFFFFFE}, {0x80800000, 0x80800000, 0x80800000, 0x80800000}, 0xFF800000, 0xFF800000, {0x40800000, 0x40800000, 0x40800000, 0x40800000}, 0x0000, 0x0000},
	{1431, kMulTopTop, 0x4, "MULw", 0x1B, -1, {0x7F800001, 0xFFC00000, 0xBF800000, 0x3F547CD3}, {0xFF800001, 0x7FC00000, 0x3F800000, 0xBF547CD3}, {0x7F800000, 0x7870836C, 0x7FFFFFFE, 0xDB6EB07C}, 0xFF800001, 0xFF800001, {0xFF547CD4, 0x7F9F5D9E, 0x3F547CD2, 0xBF305EFA}, 0x0090, 0x0082},
	{1116, kMulToTop, 0x4, "MULw", 0x1B, -1, {0x7FFFFFFE, 0xFF000000, 0xFFFFFFFF, 0xC0400000}, {0x7FFFFFFE, 0xFF000000, 0xFFFFFFFF, 0xC0400000}, {0x7F800000, 0x7F800001, 0xFF800001, 0xFFFFFFFF}, 0xFFFFFFFE, 0x40400000, {0xFFFFFFFF, 0x7FC00000, 0x7FFFFFFF, 0x41100000}, 0xA080, 0x028A},
	{1430, kMaddCancel, 0xF, "MADDy", 0x09, -1, {0x3F800000, 0x3F800000, 0x3F800000, 0x3F800000}, {0x7FC00000, 0x7FC00000, 0x7FC00000, 0x7FC00000}, {0xFFC00000, 0xFFC00000, 0xFFC00000, 0xFFC00000}, 0x7FC00000, 0x7FC00000, {0x00000000, 0x00000000, 0x00000000, 0x00000000}, 0x000F, 0x0041},
	{1025, kMaddProdTopAccTop, 0xF, "MADDy", 0x09, -1, {0x3F800000, 0x3F800000, 0x3F800000, 0x3F800000}, {0x7F800000, 0xFF800001, 0x7FFFFFFE, 0x7FFFFFFE}, {0x7F800000, 0xFF800001, 0x7FFFFFFE, 0x7FFFFFFE}, 0x7F800000, 0x7F800000, {0xF4000000, 0xFFFFFFFF, 0x7F7FFFFA, 0x7F7FFFFA}, 0x40C0, 0x028A},
	{2165, kMaddProdTopAccFinite, 0xF, "MADDx", 0x08, -1, {0x7FFFFFFE, 0x7FFFFFFE, 0x7FFFFFFE, 0x7FFFFFFE}, {0x7F800001, 0x91ABCD7C, 0x7F800000, 0x7FC00000}, {0xFF7FFFFF, 0x3F800000, 0xB95B775C, 0x80000000}, 0xFFFFFFFE, 0xBF800000, {0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF}, 0xF000, 0x0208},
	{1300, kMaddMultTopAccFinite, 0xF, "MADDw", 0x0B, -1, {0x090E3661, 0x090E3661, 0x090E3661, 0x090E3661}, {0x7FFFFFFE, 0xFF800001, 0x7F800000, 0x7F800001}, {0x090E3661, 0x090E3661, 0x090E3661, 0x090E3661}, 0x7FFFFFFE, 0x7FFFFFFE, {0x490E3662, 0x490E3662, 0x490E3662, 0x490E3662}, 0x0000, 0x0000},
	{1283, kMaddMultTopAccTop, 0x6, "MSUBq", 0x25, -1, {0xB5550F2B, 0xFFFFFFFE, 0x7F800001, 0xFFC00000}, {0xB5550F2B, 0xFFFFFFFE, 0x7F800001, 0xFFC00000}, {0xFF800000, 0xFFC00000, 0x7F800001, 0xC0400000}, 0xB5550F2B, 0xFFC00000, {0xFF800000, 0xFFC0000D, 0x7F800007, 0xF59FCB60}, 0x00D0, 0x0082},
	{1733, kMaddAccTopProdNear, 0xD, "MADDz", 0x0A, -1, {0x3F800000, 0x3F800000, 0x3F800000, 0x3F800000}, {0x7F800000, 0xFF800000, 0x7F000000, 0xFFFFFFFE}, {0xFF800000, 0xFF800000, 0x7F000000, 0xFFFFFFFE}, 0x7F800000, 0xFF800000, {0xFF000000, 0xFF000000, 0x7F800000, 0xFFBFFFFE}, 0x00D0, 0x0082},
	{2238, kMaddToTop, 0xF, "MADDi", 0x23, -1, {0x3F800000, 0x3F800000, 0x3F800000, 0x3F800000}, {0xFF7FFFFF, 0xFF7FFFFF, 0xFF7FFFFF, 0xFF7FFFFF}, {0xFF7FFFFF, 0xFF7FFFFF, 0xFF7FFFFF, 0xFF7FFFFF}, 0xFF7FFFFF, 0xFF7FFFFF, {0xFFFFFFFE, 0xFFFFFFFE, 0xFFFFFFFE, 0xFFFFFFFE}, 0x00F0, 0x0082},
};

struct VuOpLaneCase {
	u16 row;
	u8 lane;          // 0 = x
	const char* op;
	u8 funct;
	s8 sub;
	u32 fs[4], ft[4], acc[4], q, i;
	u32 out[4];
	u16 mac, stat;
};

inline constexpr VuOpLaneCase kVuOpLaneCases[] = {
	{3065, 1, "OPMULA", 0x3E, 11, {0xFF800001, 0xFF800001, 0xFF800001, 0xFF800001}, {0x80000000, 0x80000000, 0x80000000, 0x80000000}, {0xFF800000, 0x40400000, 0xC0400000, 0x7F800000}, 0x80000000, 0x80000000, {0x00000000, 0x00000000, 0x00000000, 0x00000000}, 0x000F, 0x0041},
	{3448, 1, "OPMSUB", 0x2E, -1, {0x80000000, 0x80000000, 0x80000000, 0x80000000}, {0xFF800001, 0xFF800001, 0xFF800001, 0xFF800001}, {0xC0400000, 0x26DE035B, 0xFFFFFFFF, 0x80000000}, 0xFF800001, 0xFF800001, {0xC0400000, 0x26DE035B, 0xFFFFFFFF, 0x00000000}, 0x00A1, 0x00C3},
};

} // namespace console_vuident_magnitude
