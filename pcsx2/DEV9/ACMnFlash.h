// SPDX-FileCopyrightText: 2026 PCSX2x6 contributors
// SPDX-License-Identifier: GPL-3.0+

// Arcade card reader emulation from PCSX2x6 (https://github.com/PS2Homebrew-arcade/pcsx2x6),
// contributed by Keropon (PCSX2x6 PR #169). Only reached while an arcade game runs
// (Arcade::IsActive(), common/ARCADE.h).

#pragma once

#include "common/Pcsx2Types.h"

#include <string>

// NAND flash needed by Tekken 5 / DR, driven by mnflash.irx / mnflashnet.irx
// (module MN_FLASH_IF). The game only loads its card R/W drivers (acuart + mncardif) once this flash
// answers. A 1 Gbit, 2 KB page large-page NAND (Samsung K9F1G08: ID EC F1 00 95) behind byte registers
// at IOP 0x14200000: +0 data, +2 control/status (bit7 = the last value written, bit6 = ready), 
// +4 command, +6 address and a DMA8 port at +8 that moves a whole 0x840-byte page (data + spare).
namespace ACMnFlash
{
	extern std::string filepath; // flash image, created on the first write; unwritten pages read as erased

	bool IsRange(u32 addr); // physical IOP address; false unless the running game's cabinet has the flash
	bool IsDmaPort(u32 dma_target);
	u8 Read8(u32 addr);
	void Write8(u32 addr, u8 value);
	void DmaRead(u8* dst, u32 size);
	void DmaWrite(const u8* src, u32 size);
} // namespace ACMnFlash
