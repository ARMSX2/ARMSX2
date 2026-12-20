// SPDX-FileCopyrightText: 2026 PCSX2x6 contributors
// SPDX-License-Identifier: GPL-3.0+

// Arcade card reader emulation from PCSX2x6 (https://github.com/PS2Homebrew-arcade/pcsx2x6),
// contributed by Keropon (PCSX2x6 PR #169). Only reached while an arcade game runs
// (Arcade::IsActive(), common/ARCADE.h).

#include "ACMnFlash.h"
#include "ACJV.h"
#include "Config.h"
#include "common/Console.h"
#include "common/FileSystem.h"

#include <algorithm>
#include <cstring>

#define MNFLASH_LOG(fmt, ...) \
	do \
	{ \
		if (EmuConfig.Arcade.UARTVerbose) \
			Console.WriteLn(Color_Gray, "MNFLASH: " fmt __VA_OPT__(, ) __VA_ARGS__); \
	} while (0)

std::string ACMnFlash::filepath;

namespace
{
	constexpr u32 BASE = 0x14200000;
	constexpr u32 PAGE = 0x840; // 2048 data + 64 spare
	constexpr u32 PAGES_PER_BLOCK = 64;
	constexpr u32 PAGES = 1024 * PAGES_PER_BLOCK;
	constexpr u8 ID[4] = {0xEC, 0xF1, 0x00, 0x95};

	enum class Mode : u8
	{
		Idle,
		Id,
		Status,
		Read,
		Program,
		Erase,
	};

	Mode s_mode = Mode::Idle;
	u8 s_ctrl = 0;
	u8 s_addr[5] = {};
	u32 s_naddr = 0;
	u32 s_id_pos = 0;
	u32 s_col = 0;
	u8 s_page[PAGE];

	// Read/program: 2 column + 2 row cycles. Erase: 2 row cycles.
	u32 Row() { return s_mode == Mode::Erase ? (s_addr[0] | s_addr[1] << 8) : (s_addr[2] | s_addr[3] << 8); }

	void LoadPage(u32 row)
	{
		std::memset(s_page, 0xFF, PAGE);
		if (std::FILE* fp = FileSystem::OpenCFile(ACMnFlash::filepath.c_str(), "rb"))
		{
			if (FileSystem::FSeek64(fp, static_cast<s64>(row) * PAGE, SEEK_SET) == 0)
				std::fread(s_page, 1, PAGE, fp); // short read past EOF: the rest stays erased
			std::fclose(fp);
		}
	}

	// Writes `count` pages of `data` (or erased pages when null) at `row`, padding any gap past EOF with 0xFF.
	void StorePages(u32 row, const u8* data, u32 count)
	{
		std::FILE* fp = FileSystem::OpenCFile(ACMnFlash::filepath.c_str(), "r+b");
		if (!fp && !(fp = FileSystem::OpenCFile(ACMnFlash::filepath.c_str(), "w+b")))
		{
			Console.Error("MNFLASH: cannot write %s", ACMnFlash::filepath.c_str());
			return;
		}
		static u8 erased[PAGE];
		std::memset(erased, 0xFF, PAGE);
		FileSystem::FSeek64(fp, 0, SEEK_END);
		for (s64 end = FileSystem::FTell64(fp); end < static_cast<s64>(row) * PAGE; end += PAGE)
			std::fwrite(erased, 1, std::min<s64>(PAGE, static_cast<s64>(row) * PAGE - end), fp);
		FileSystem::FSeek64(fp, static_cast<s64>(row) * PAGE, SEEK_SET);
		for (u32 i = 0; i < count; i++)
			std::fwrite(data ? data : erased, 1, PAGE, fp);
		std::fclose(fp);
	}

	void Command(u8 cmd)
	{
		switch (cmd)
		{
			case 0xFF: s_mode = Mode::Idle; break;
			case 0x90: s_mode = Mode::Id; s_naddr = 0; s_id_pos = 0; break;
			case 0x70: s_mode = Mode::Status; break;
			case 0x00: s_mode = Mode::Read; s_naddr = 0; break;
			case 0x80: s_mode = Mode::Program; s_naddr = 0; std::memset(s_page, 0xFF, PAGE); break;
			case 0x60: s_mode = Mode::Erase; s_naddr = 0; break;
			case 0x30:
				s_col = (s_addr[0] | s_addr[1] << 8) % PAGE;
				LoadPage(Row() % PAGES);
				break;
			case 0x10:
				MNFLASH_LOG("program page %u", Row() % PAGES);
				StorePages(Row() % PAGES, s_page, 1);
				s_mode = Mode::Idle;
				break;
			case 0xD0:
			{
				const u32 block = Row() % PAGES / PAGES_PER_BLOCK;
				MNFLASH_LOG("erase block %u", block);
				StorePages(block * PAGES_PER_BLOCK, nullptr, PAGES_PER_BLOCK);
				s_mode = Mode::Idle;
				break;
			}
			default:
				Console.Warning("MNFLASH: unhandled command %02X", cmd);
				break;
		}
	}
} // namespace

bool ACMnFlash::IsRange(u32 addr)
{
	if ((addr & 0x1FFFFFF0) != BASE)
		return false;
	const std::string& id = ACJV::GetGameId();
	return id == "NM00019" || id == "NM00026"; // games that use acmnflash
}

bool ACMnFlash::IsDmaPort(u32 dma_target)
{
	return IsRange(dma_target & 0x1FFFFFFF);
}

u8 ACMnFlash::Read8(u32 addr)
{
	switch (addr & 0xF)
	{
		case 0x0:
			if (s_mode == Mode::Id)
				return ID[s_id_pos++ % 4];
			if (s_mode == Mode::Status)
				return 0xC0; // not write protected, ready, pass
			if (s_mode == Mode::Read)
				return s_page[s_col++ % PAGE];
			return 0xFF;
		case 0x2:
			return (s_ctrl & 0x80) | 0x50; // never busy
		default:
			return 0;
	}
}

void ACMnFlash::Write8(u32 addr, u8 value)
{
	switch (addr & 0xF)
	{
		case 0x0:
			if (s_mode == Mode::Program)
				s_page[s_col++ % PAGE] = value;
			break;
		case 0x2:
			s_ctrl = value;
			break;
		case 0x4:
			Command(value);
			break;
		case 0x6:
			if (s_naddr < sizeof(s_addr))
				s_addr[s_naddr++] = value;
			if (s_mode == Mode::Program && s_naddr == 2)
				s_col = (s_addr[0] | s_addr[1] << 8) % PAGE;
			break;
	}
}

void ACMnFlash::DmaRead(u8* dst, u32 size)
{
	for (u32 i = 0; i < size; i++)
		dst[i] = s_page[s_col++ % PAGE];
}

void ACMnFlash::DmaWrite(const u8* src, u32 size)
{
	for (u32 i = 0; i < size; i++)
		s_page[s_col++ % PAGE] = src[i];
}
