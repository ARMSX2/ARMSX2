// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A small hard disk image, and the register writes with which the console's driver uses the disk.

#pragma once

#include "Config.h"
#include "DEV9/ATA/ATA.h"
#include "DEV9/DEV9.h"
#include "IopDma.h"

#include "common/FileSystem.h"

#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace HardDiskTest
{
	constexpr u32 kSectorSize = 512;
	constexpr u32 kImageSectors = 2048;
	constexpr u8 kImageSeed = 1;

	// `count` sectors of data, with no byte 0. Sectors beside each other differ, and so does the same one of another seed.
	inline std::vector<u8> Data(u8 seed, u32 count, u32 first = 0)
	{
		std::vector<u8> data(count * kSectorSize);
		for (u32 i = 0; i < data.size(); i++)
			data[i] = static_cast<u8>(1 + (seed * 61 + (first + i / kSectorSize) * 7 + i % kSectorSize) % 255);
		return data;
	}

	inline bool CreateImage(const std::string& path)
	{
		const std::vector<u8> data = Data(kImageSeed, kImageSectors);
		return FileSystem::WriteBinaryFile(path.c_str(), data.data(), data.size());
	}

	// What the image holds in `count` sectors from `first`. Empty when it cannot be read.
	inline std::vector<u8> ReadImage(const std::string& path, u32 first, u32 count)
	{
		const std::optional<std::vector<u8>> image = FileSystem::ReadBinaryFile(path.c_str());
		if (!image.has_value() || image->size() != kImageSectors * kSectorSize)
			return {};
		return std::vector<u8>(image->begin() + first * kSectorSize, image->begin() + (first + count) * kSectorSize);
	}

	// Gives the disk a command.
	inline void Command(u8 command, u32 sector, u32 count)
	{
		DEV9write16(ATA_R_SELECT, 0x40); // the sector is a number, not a cylinder and a head
		DEV9write16(ATA_R_NSECTOR, static_cast<u16>(count));
		DEV9write16(ATA_R_SECTOR, sector & 0xff);
		DEV9write16(ATA_R_LCYL, (sector >> 8) & 0xff);
		DEV9write16(ATA_R_HCYL, (sector >> 16) & 0xff);
		DEV9write16(ATA_R_CMD, command);
	}

	// Empties the FIFO, sets the direction and gives the disk the command for a transfer by DMA.
	inline void StartTransfer(bool write, u32 sector, u32 count)
	{
		DEV9write16(SPD_R_DBUF_STAT, SPD_DBUF_RESET_READ_CNT | SPD_DBUF_RESET_WRITE_CNT);
		DEV9write16(SPD_R_IF_CTRL, SPD_IF_HDD_RESET | SPD_IF_ATA_DMAEN | (write ? 0 : SPD_IF_READ));
		DEV9write16(SPD_R_XFR_CTRL, SPD_XFR_DMAEN | (write ? SPD_XFR_WRITE : 0));
		Command(write ? 0xca : 0xc8, sector, count);
	}

	// Moves `count` sectors between IOP memory and the FIFO. The driver moves at most the FIFO's 16 at a time.
	inline void Dma(bool write, u32 address, u32 count)
	{
		psxDma8(address, (count << 16) | (kSectorSize / sizeof(u32)), write ? 0x01000201 : 0x01000200);
	}
} // namespace HardDiskTest
