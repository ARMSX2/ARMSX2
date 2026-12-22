// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-FileCopyrightText: 2026 isztld <https://isztld.com/>
// SPDX-License-Identifier: GPL-3.0

#pragma once

#include "Common.h"
#include "Vif_Dma.h"
#include "Vif_Dynarec.h"
#include "arm64/AsmHelpers.h"

#include <utility>
#include <vector>

// Shared with microVU — single definition in arm64/microVU_Misc-arm64.inl
// (mirrors x86, where newVif.h declares the helper defined in microVU_Misc.inl).
extern void mVUmergeRegs(const vixl::aarch64::VRegister& dest, const vixl::aarch64::VRegister& src, int xyzw, bool modXYZW = false);

#define xmmCol0 vixl::aarch64::q2
#define xmmCol1 vixl::aarch64::q3
#define xmmCol2 vixl::aarch64::q4
#define xmmCol3 vixl::aarch64::q5
#define xmmRow vixl::aarch64::q6
#define xmmTemp vixl::aarch64::q7

// Compiles one UNPACK shape into a routine. The unpack emitters (x*) are in
// Vif_UnpackNEON.cpp, the rest in Vif_Dynarec.cpp.
class VifUnpackNEON_Dynarec
{
public:
	VifUnpackNEON_Dynarec(const nVifStruct& vif_, const nVifBlock& vifBlock_);

	void CompileRoutine();

private:
	// (destination offset, source offset) of the rows of a straight copy,
	// collected by CompileRoutine and emitted by EmitCopyRows.
	using CopyRow = std::pair<s64, s64>;

	void ModUnpack(int upknum, bool PostOp);
	void ProcessMasks();
	void EmitCopyRows(const std::vector<CopyRow>& rows) const;
	void doMaskWrite(const vixl::aarch64::VRegister& regX) const;
	void SetMasks(int cS) const;
	void writeBackRow() const;

	void xUnpack(int upktype) const;
	void xFill(int upktype) const;
	void xMovDest() const;

	void xPMOVXX8(const vixl::aarch64::VRegister& regX) const;
	void xPMOVXX16(const vixl::aarch64::VRegister& regX) const;

	void xUPK_S_32() const;
	void xUPK_S_16() const;
	void xUPK_S_8() const;

	void xUPK_V2_32() const;
	void xUPK_V2_16() const;
	void xUPK_V2_8() const;

	void xUPK_V3_32() const;
	void xUPK_V3_16() const;
	void xUPK_V3_8() const;

	void xUPK_V4_32() const;
	void xUPK_V4_16() const;
	void xUPK_V4_8() const;
	void xUPK_V4_5() const;

	// Whether V3's W lane takes the field after an element of cs-byte components.
	bool V3KeepsW(int cs) const;

	// Byte position in its 64-bit unit of the stream of the source operand.
	int SrcUnitPos() const { return ((IsAligned & 1) * 4 + static_cast<int>(srcIndirect.GetOffset())) & 7; }

	const nVifStruct& v; // vif0 or vif1
	const nVifBlock& vB; // some pre-collected data from VifStruct
	int vCL = 0; // internal copy of vif->cl

	bool usn; // unsigned flag
	bool doMask; // masking write enable flag
	bool isFill;
	int doMode; // two bit value representing difference mode
	// Mode 3: a write-protected lane still sets its row to the value (implies
	// doMode 3). Captured for every format with one protected lane. For V4-5
	// with a row or column lane next to the protected one the console set the
	// row to 0 instead, and with X row-masked wrote 0 to Y; no rule was found
	// for those and this does not follow them.
	bool protSetsRow;
	int IsAligned;

	// Set by ProcessMasks for the current row.
	bool skipProcessing = false; // nothing of the row is written
	bool inputMasked = false; // no lane takes the data

	int UnpkLoopIteration = 0; // element of workReg the next S or V2 row takes

	vixl::aarch64::MemOperand dstIndirect{RXARG1};
	vixl::aarch64::MemOperand srcIndirect{RXARG2};
	vixl::aarch64::VRegister workReg = vixl::aarch64::q1;
	vixl::aarch64::VRegister destReg = vixl::aarch64::q0;
	vixl::aarch64::WRegister workGprW{vixl::aarch64::w4};
};
