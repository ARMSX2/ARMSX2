// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A disc image with nothing on it but what the core needs to take it for a game.

#pragma once

#include "CDVD/IsoReader.h"
#include "Elfheader.h"

#include <cstring>
#include <string>
#include <vector>

namespace DiscImageTest
{
	constexpr u32 SECTOR = IsoReader::SECTOR_SIZE;
	constexpr u32 ROOT_LSN = 18;
	constexpr u32 CNF_LSN = 19;
	constexpr u32 ELF_LSN = 20;
	constexpr u32 IMAGE_SECTORS = 32;

	inline std::vector<u8> MakeElf(u32 entry_point)
	{
		std::vector<u8> elf(256);
		ELF_HEADER header = {};
		std::memcpy(header.e_ident, "\177ELF", 4);
		header.e_type = 2;
		header.e_machine = 8;
		header.e_entry = entry_point;
		std::memcpy(elf.data(), &header, sizeof(header));
		return elf;
	}

	inline void AddDirectoryEntry(u8* directory, size_t* pos, const std::string& name, u32 lsn, u32 length, u8 flags)
	{
		IsoReader::ISODirectoryEntry entry = {};
		entry.entry_length = static_cast<u8>((sizeof(entry) + name.size() + 1) & ~size_t{1});
		entry.location_le = lsn;
		entry.length_le = length;
		entry.flags = static_cast<IsoReader::ISODirectoryEntryFlags>(flags);
		entry.filename_length = static_cast<u8>(name.size());
		std::memcpy(directory + *pos, &entry, sizeof(entry));
		std::memcpy(directory + *pos + sizeof(entry), name.data(), name.size());
		*pos += entry.entry_length;
	}

	// The smallest disc image the core identifies: SYSTEM.CNF and the ELF it names.
	inline std::vector<u8> MakeImage(const std::string& elf_name, u32 entry_point)
	{
		std::vector<u8> image(IMAGE_SECTORS * SECTOR);
		const std::string cnf = "BOOT2 = cdrom0:\\" + elf_name + ";1\r\nVER = 1.00\r\nVMODE = NTSC\r\n";
		const std::vector<u8> elf = MakeElf(entry_point);

		IsoReader::ISOPrimaryVolumeDescriptor pvd = {};
		pvd.header.type_code = 1;
		std::memcpy(pvd.header.standard_identifier, "CD001", 5);
		pvd.header.version = 1;
		pvd.total_sectors_le = IMAGE_SECTORS;
		pvd.block_size_le = SECTOR;
		size_t pos = 0;
		AddDirectoryEntry(pvd.root_directory_entry, &pos, std::string(1, '\0'), ROOT_LSN, SECTOR,
			IsoReader::ISODirectoryEntryFlag_Directory);
		std::memcpy(&image[16 * SECTOR], &pvd, sizeof(pvd));

		u8* root = &image[ROOT_LSN * SECTOR];
		pos = 0;
		AddDirectoryEntry(root, &pos, std::string(1, '\0'), ROOT_LSN, SECTOR, IsoReader::ISODirectoryEntryFlag_Directory);
		AddDirectoryEntry(root, &pos, std::string(1, '\1'), ROOT_LSN, SECTOR, IsoReader::ISODirectoryEntryFlag_Directory);
		AddDirectoryEntry(root, &pos, "SYSTEM.CNF;1", CNF_LSN, static_cast<u32>(cnf.size()), 0);
		AddDirectoryEntry(root, &pos, elf_name + ";1", ELF_LSN, static_cast<u32>(elf.size()), 0);

		std::memcpy(&image[CNF_LSN * SECTOR], cnf.data(), cnf.size());
		std::memcpy(&image[ELF_LSN * SECTOR], elf.data(), elf.size());
		return image;
	}
} // namespace DiscImageTest
