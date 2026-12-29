// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "SIO/Memcard/MemoryCardFile.h"

#include "SIO/Memcard/MemcardBackup.h"
#include "SIO/Memcard/MemoryCardFolder.h"
#include "SIO/Sio.h"
#include <SIO/SioTypes.h>

#include "common/Assertions.h"
#include "common/Console.h"
#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/HostVFS.h"
#include "common/Path.h"
#include "common/ScopedGuard.h"
#include "common/StringUtil.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <utility>

#include "Config.h"
#include "Host.h"
#include "INISettingsInterface.h"
#include "IopThread/OwnerAsserts.h"
#include "VMManager.h"
#include "IconsPromptFont.h"

#include "fmt/format.h"

#include <map>
#include <set>

#ifndef _WIN32
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

static constexpr int MCD_SIZE = 1024 * 8 * 16; // Legacy PSX card default size

static constexpr int MC2_MBSIZE = 1024 * 528 * 2; // Size of a single megabyte of card data

static constexpr int MC2_ERASE_SIZE = 528 * 16;

static const char* s_folder_mem_card_id_file = "_pcsx2_superblock";

bool FileMcd_Open = false;

// ECC code ported from mymc
// https://sourceforge.net/p/mymc-opl/code/ci/master/tree/ps2mc_ecc.py
// Public domain license

static u32 CalculateECC(u8* buf)
{
	const u8 parity_table[256] = {0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1,
		0, 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0,
		1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1,
		0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0, 0,
		1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1,
		0, 1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 0,
		1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0,
		1, 0, 1, 1, 0};

	const u8 column_parity_mask[256] = {0, 7, 22, 17, 37, 34, 51, 52, 52, 51, 34, 37, 17, 22,
		7, 0, 67, 68, 85, 82, 102, 97, 112, 119, 119, 112, 97, 102, 82, 85, 68, 67, 82, 85, 68, 67, 119, 112,
		97, 102, 102, 97, 112, 119, 67, 68, 85, 82, 17, 22, 7, 0, 52, 51, 34, 37, 37, 34, 51, 52, 0, 7, 22, 17,
		97, 102, 119, 112, 68, 67, 82, 85, 85, 82, 67, 68, 112, 119, 102, 97, 34, 37, 52, 51, 7, 0, 17, 22,
		22, 17, 0, 7, 51, 52, 37, 34, 51, 52, 37, 34, 22, 17, 0, 7, 7, 0, 17, 22, 34, 37, 52, 51, 112, 119, 102,
		97, 85, 82, 67, 68, 68, 67, 82, 85, 97, 102, 119, 112, 112, 119, 102, 97, 85, 82, 67, 68, 68, 67, 82,
		85, 97, 102, 119, 112, 51, 52, 37, 34, 22, 17, 0, 7, 7, 0, 17, 22, 34, 37, 52, 51, 34, 37, 52, 51, 7, 0,
		17, 22, 22, 17, 0, 7, 51, 52, 37, 34, 97, 102, 119, 112, 68, 67, 82, 85, 85, 82, 67, 68, 112, 119, 102,
		97, 17, 22, 7, 0, 52, 51, 34, 37, 37, 34, 51, 52, 0, 7, 22, 17, 82, 85, 68, 67, 119, 112, 97, 102, 102,
		97, 112, 119, 67, 68, 85, 82, 67, 68, 85, 82, 102, 97, 112, 119, 119, 112, 97, 102, 82, 85, 68, 67,
		0, 7, 22, 17, 37, 34, 51, 52, 52, 51, 34, 37, 17, 22, 7, 0};

	u8 column_parity = 0x77;
	u8 line_parity_0 = 0x7F;
	u8 line_parity_1 = 0x7F;

	for (int i = 0; i < 128; i++)
	{
		u8 b = buf[i];
		column_parity ^= column_parity_mask[b];
		if (parity_table[b])
		{
			line_parity_0 ^= ~i;
			line_parity_1 ^= i;
		}
	}

	return column_parity | ((line_parity_0 & 0x7F) << 8) | (line_parity_1 << 16);
}

static FileSystem::ManagedCFilePtr OpenNewCardFile(const char* path)
{
	// The host VFS ignores exclusive creation. A previous session's raw card
	// may be the only copy of unsaved data.
	if (FileSystem::FileExists(path))
		return {};
#ifdef __ANDROID__
	if (!HostVFS::IsInstalled())
	{
		// On custom storage Java creates the file before FileSystem retries
		// fopen. Retrying "wbx" would then fail on our own empty file.
		FileSystem::ManagedCFilePtr file(std::fopen(path, "wbx"));
		if (!file && (errno == EACCES || errno == EPERM))
		{
			file = FileSystem::OpenManagedCFile(path, "ab");
			if (file && FileSystem::FSize64(file.get()) != 0)
				return {};
		}
		return file;
	}
#endif
	return FileSystem::OpenManagedCFile(path, "wbx");
}

// How the file of a card holds its pages.
enum class CardPages
{
	WithSpare, // the 512 bytes of data and the 16 spare bytes of each page, as the console reads them
	DataOnly, // 512 bytes a page
	Unsure,
};

// The first page of a formatted card tells: its spare bytes have the ECC of its data. Its header, which counts the clusters,
// tells with the size of the file, except when the file was cut short, or when a game formatted the card after its file was
// taken for the other kind. The ECC flag in the header does not: it is about the card, and is set in files of both kinds.
// A card that is not formatted looks that way to a game in both cases, so its name decides.
static CardPages GetCardPages(const std::string& card)
{
	const CardPages by_name = (card.ends_with(".bin") || card.ends_with(".mc2")) ? CardPages::DataOnly : CardPages::WithSpare;

	auto fp = FileSystem::OpenManagedSharedCFile(card.c_str(), "rb", FileSystem::FileShareMode::DenyNone);
	static constexpr char magic[] = "Sony PS2 Memory Card Format";
	u8 page[528];
	superblock header;
	if (!fp || std::fread(page, sizeof(page), 1, fp.get()) != 1 || std::memcmp(page, magic, sizeof(magic) - 1) != 0)
		return by_name;
	std::memcpy(&header, page, sizeof(header));

	const s64 size = FileSystem::FSize64(fp.get());
	const s64 pages = static_cast<s64>(header.clusters_per_card) * header.pages_per_cluster;
	if (size == pages * 528)
		return CardPages::WithSpare;

	// Two of the four parts have to fit, not all, as a card can have damaged bits. One can fit by chance in a file without
	// spare bytes, where the second page follows at once: it starts with the checksum that Close() writes.
	int parts = 0;
	for (int i = 0; i < 4; i++)
	{
		const u32 ecc = CalculateECC(&page[i * 128]);
		parts += std::memcmp(&page[512 + i * 3], &ecc, 3) == 0;
	}
	if (parts >= 2)
		return CardPages::WithSpare;

	// Only now, as a card with spare bytes that was cut short can have this size.
	if (size == pages * 512)
		return CardPages::DataOnly;
	// Without ECC the name is right if it says so. If it says spare bytes, the size has to fit pages that have them.
	return (by_name == CardPages::DataOnly || size % 528 == 0) ? by_name : CardPages::Unsure;
}

static bool ConvertNoECCtoRAW(const char* file_in, const char* file_out)
{
	auto fin = FileSystem::OpenManagedCFile(file_in, "rb");
	if (!fin)
		return false;

	const s64 size = FileSystem::FSize64(fin.get());
	if (size <= 0 || size % 512 != 0)
		return false;

	auto fout = OpenNewCardFile(file_out);
	if (!fout)
		return false;
	ScopedGuard cleanup([&]() {
		fout.reset();
		FileSystem::DeleteFilePath(file_out);
	});

	u8 buffer[512];

	for (s64 i = 0; i < (size / 512); i++)
	{
		if (std::fread(buffer, sizeof(buffer), 1, fin.get()) != 1 ||
			std::fwrite(buffer, sizeof(buffer), 1, fout.get()) != 1)
		{
			return false;
		}

		for (int j = 0; j < 4; j++)
		{
			u32 checksum = CalculateECC(&buffer[j * 128]);
			if (std::fwrite(&checksum, 3, 1, fout.get()) != 1)
				return false;
		}

		// unwritten spare reads back erased
		const u32 unused = 0xffffffff;
		if (std::fwrite(&unused, sizeof(unused), 1, fout.get()) != 1)
			return false;
	}

	if (std::ferror(fout.get()) || std::fclose(fout.release()) != 0)
		return false;

	cleanup.Cancel();
	return true;
}

// Reads the raw card through the stream it is played from. On an SMB share, no other descriptor can read a file
// that is locked.
static bool ConvertRAWtoNoECC(std::FILE* raw, const char* file_out, s64 expected_size)
{
	const s64 size = FileSystem::FSize64(raw);
	if (size != expected_size || size <= 0 || size % 528 != 0 || FileSystem::FSeek64(raw, 0, SEEK_SET) != 0)
		return false;

	// A .part file that is already there is from a conversion that did not finish. The raw card it was
	// made from still exists, so it holds nothing of value.
	const std::string part = std::string(file_out) + ".part";
	if (FileSystem::FileExists(part.c_str()))
		FileSystem::DeleteFilePath(part.c_str());
	auto fout = OpenNewCardFile(part.c_str());
	if (!fout)
		return false;
	ScopedGuard cleanup([&]() {
		fout.reset();
		FileSystem::DeleteFilePath(part.c_str());
	});

	u8 buffer[512];
	u8 checksum[16];

	for (s64 i = 0; i < (size / 528); i++)
	{
		if (std::fread(buffer, sizeof(buffer), 1, raw) != 1 ||
			std::fwrite(buffer, sizeof(buffer), 1, fout.get()) != 1 ||
			std::fread(checksum, sizeof(checksum), 1, raw) != 1)
		{
			return false;
		}
	}

	if (std::ferror(fout.get()) || std::fclose(fout.release()) != 0 || !FileSystem::RenamePath(part.c_str(), file_out))
		return false;

	cleanup.Cancel();
	return true;
}

// Opens a raw card to play from, or returns null if another slot or another emulator is playing from it.
// Windows refuses the second open by itself. Elsewhere a lock says so; it goes away with the process,
// so the raw card of a session that was killed is not locked.
static FileSystem::ManagedCFilePtr OpenRawCardFile(const std::string& raw)
{
	FileSystem::ManagedCFilePtr file;
#ifndef _WIN32
	// A stream of a libretro front end's file system has no descriptor to lock, so a file the OS can open is opened
	// without the front end. One that only the front end can open is played from with no lock.
	if (HostVFS::IsInstalled())
		file.reset(std::fopen(raw.c_str(), "r+b"));
#endif
	if (!file)
		file.reset(FileSystem::OpenSharedCFile(raw.c_str(), "r+b", FileSystem::FileShareMode::DenyWrite));
#ifndef _WIN32
	// Some file systems have no locks.
	if (const int fd = file ? fileno(file.get()) : -1; fd >= 0)
	{
		// An SMB share says EACCES when another machine has the lock.
		if (flock(fd, LOCK_EX | LOCK_NB) != 0 && (errno == EWOULDBLOCK || errno == EACCES))
			return {};
		// The emulator that had the lock may have deleted the file after it was opened here, and even made the next one.
		struct stat opened, named;
		if (fstat(fd, &opened) != 0 || stat(raw.c_str(), &named) != 0 || opened.st_dev != named.st_dev || opened.st_ino != named.st_ino)
			return {};
		// A program started from here must not keep the lock after the emulator is gone.
		fcntl(fd, F_SETFD, FD_CLOEXEC);
	}
#endif
	return file;
}

// Whether everything written to a raw card has reached its file. A network share may report a failed write only when a
// descriptor is closed, so a copy of the descriptor is closed here. The file stays open and locked.
static bool FlushRawCard(std::FILE* raw)
{
	if (std::fflush(raw) != 0)
		return false;
#ifndef _WIN32
	if (const int fd = fileno(raw); fd >= 0)
	{
		const int copy = fcntl(fd, F_DUPFD_CLOEXEC, 0);
		return copy >= 0 && close(copy) == 0;
	}
#endif
	return true;
}

// Deletes a raw card before it lets go of the lock, so that another emulator cannot start to play from it in between.
// Windows and some network shares do not delete a file that is open. There the file is closed first, and the second
// try fails if another emulator has opened it since.
static bool DeleteRawCard(FileSystem::ManagedCFilePtr file, const std::string& raw)
{
	if (FileSystem::DeleteFilePath(raw.c_str()))
		return true;
	file.reset();
	return FileSystem::DeleteFilePath(raw.c_str());
}

// Whether every page a raw card holds is the same as in its card. The raw card may stop early, as it
// does when the emulator is killed while making it.
static bool RawCardMatches(std::FILE* raw, const std::string& card)
{
	auto fp = FileSystem::OpenManagedCFile(card.c_str(), "rb");
	if (!fp || FileSystem::FSeek64(raw, 0, SEEK_SET) != 0)
		return false;

	u8 raw_page[528];
	u8 card_page[512];
	while (const size_t read = std::fread(raw_page, 1, sizeof(raw_page), raw))
	{
		const size_t size = std::min(read, sizeof(card_page));
		if (std::fread(card_page, size, 1, fp.get()) != 1 || std::memcmp(raw_page, card_page, size) != 0)
			return false;
	}
	return !std::ferror(raw);
}

static bool BackUpCard(const std::string& card)
{
	return MemcardBackup::Store(std::string(Path::GetDirectory(card)), MemcardBackup::Store::ForDataRoot().BackupsDir())
		.BackUpBeforeReplacing(std::string(Path::GetFileName(card)));
}

// Soul Calibur II's arcade Conquest card (SC2MAKER's format), told by its header. Rebuilding its
// player data after ALL CLEAR in the test menu, the game writes each page straight over the old one,
// with no erase command first, then reads it back. A card that ANDs writes into unerased flash gave
// back something else, so the game wrote the same pages over and over and never finished.
static constexpr char s_conquest_header[] = "Memory Card for SoulCalibur";

static bool IsConquestCard(std::FILE* fp)
{
	char head[sizeof(s_conquest_header) - 1];
	return FileSystem::FSeek64(fp, 0, SEEK_SET) == 0 && std::fread(head, sizeof(head), 1, fp) == 1 &&
		std::memcmp(head, s_conquest_header, sizeof(head)) == 0;
}

// --------------------------------------------------------------------------------------
//  FileMemoryCard
// --------------------------------------------------------------------------------------
// Provides thread-safe direct file IO mapping.
//
class FileMemoryCard
{
protected:
	std::FILE* m_file[8] = {};
	s64 m_fileSize[8] = {};
	std::string m_filenames[8] = {};
	std::vector<u8> m_currentdata;
	u64 m_chksum[8] = {};
	bool m_ispsx[8] = {};
	// Writes replace what is there, and no checksum of ours goes into the card: a PS1 card, or Soul
	// Calibur II's arcade Conquest card (IsConquestCard), whose pages the game writes over unerased.
	// At m_chkaddr our checksum would land in that card's own pages.
	bool m_overwrite[8] = {};
	// The card's file has no spare bytes. m_file is the raw card that is played from in its place, and
	// Close() writes that back.
	bool m_data_only[8] = {};
	// The mounted raw card is from an earlier session and could not be written back into its card when
	// it was opened. Close() backs that card up before it tries again.
	bool m_back_up_first[8] = {};
	u32 m_chkaddr = 0;
	// When a failed write was last shown to the player: a full disk refuses every page of a save.
	std::chrono::steady_clock::time_point m_write_failure_shown[8] = {};

public:
	FileMemoryCard();
	~FileMemoryCard();

	void Lock();
	void Unlock();

	void Open();
	void Close();
	void Flush();

	s32 IsPresent(uint slot);
	void GetSizeInfo(uint slot, McdSizeInfo& outways);
	bool IsPSX(uint slot);
	s32 Read(uint slot, u8* dest, u32 adr, int size);
	s32 Save(uint slot, const u8* src, u32 adr, int size);
	s32 EraseBlock(uint slot, u32 adr);
	u64 GetCRC(uint slot);

protected:
	std::FILE* OpenRawCard(int slot, const std::string& card);
	bool Seek(std::FILE* f, u32 adr);
	void ReportWriteFailure(uint slot);
	bool Create(const char* mcdFile, uint sizeInMB);
};

uint FileMcd_GetMtapPort(uint slot)
{
	switch (slot)
	{
		case 0:
		case 2:
		case 3:
		case 4:
			return 0;
		case 1:
		case 5:
		case 6:
		case 7:
			return 1;

			jNO_DEFAULT
	}

	return 0; // technically unreachable.
}

// Returns the multitap slot number, range 1 to 3 (slot 0 refers to the standard
// 1st and 2nd player slots).
uint FileMcd_GetMtapSlot(uint slot)
{
	switch (slot)
	{
		case 0:
		case 1:
			pxFail("Invalid parameter in call to GetMtapSlot -- specified slot is one of the base slots, not a Multitap slot.");
			break;

		case 2:
		case 3:
		case 4:
			return slot - 1;
		case 5:
		case 6:
		case 7:
			return slot - 4;

			jNO_DEFAULT
	}

	return 0; // technically unreachable.
}

bool FileMcd_IsMultitapSlot(uint slot)
{
	return (slot > 1);
}

std::string FileMcd_GetDefaultName(uint slot)
{
	if (FileMcd_IsMultitapSlot(slot))
		return StringUtil::StdStringFromFormat("Mcd-Multitap%u-Slot%02u.ps2", FileMcd_GetMtapPort(slot) + 1, FileMcd_GetMtapSlot(slot) + 1);
	else
		return StringUtil::StdStringFromFormat("Mcd%03u.ps2", slot + 1);
}

FileMemoryCard::FileMemoryCard()
{
	for (u8 slot = 0; slot < 8; slot++)
	{
		m_fileSize[slot] = -1;
	}
}

FileMemoryCard::~FileMemoryCard() = default;

void FileMemoryCard::Open()
{
	for (int slot = 0; slot < 8; ++slot)
	{
		m_filenames[slot] = {};

		if (EmuConfig.Mcd[slot].Type != MemoryCardType::File)
			continue;

		if (FileMcd_IsMultitapSlot(slot))
		{
			if (!EmuConfig.Pad.MultitapPort0_Enabled && (FileMcd_GetMtapPort(slot) == 0))
				continue;
			if (!EmuConfig.Pad.MultitapPort1_Enabled && (FileMcd_GetMtapPort(slot) == 1))
				continue;
		}

		const std::string fname = EmuConfig.FullpathToMcd(slot);

		if (!EmuConfig.Mcd[slot].Enabled || fname.empty())
		{
			Console.WriteLnFmt("McdSlot {} [File]: [disabled/empty filename]", slot);
			continue;
		}

		if (FileSystem::GetPathFileSize(fname.c_str()) <= 0)
		{
			if (!Create(fname.c_str(), 8))
			{
				Host::ReportErrorAsync(TRANSLATE_SV("MemoryCard", "Memory Card Creation Failed"),
					fmt::format(TRANSLATE_FS("MemoryCard", "Could not create the memory card:\n{}"),
						fname));
			}
		}

		const CardPages pages = GetCardPages(fname);
		if (pages == CardPages::Unsure)
		{
			// Read the wrong way, the card would look damaged to the game, which then offers to format it.
			Console.ErrorFmt("McdSlot {} [File]: {} is left out. Its size fits neither its header nor pages with spare bytes, and it has no ECC", slot, fname);
			Host::AddIconOSDMessage(fmt::format("MemoryCardUnsure{}", slot), ICON_PF_MEMORY_CARD,
				fmt::format(TRANSLATE_FS("MemoryCard", "Memory Card '{}' is not in use, so that nothing is written to it. "
													   "Its file is damaged, or of a format that is not known."),
					Path::GetFileName(fname)),
				Host::OSD_CRITICAL_ERROR_DURATION);
			continue;
		}

		m_data_only[slot] = pages == CardPages::DataOnly;
		if (m_data_only[slot] || FileSystem::FileExists((fname + 'x').c_str()))
		{
			m_file[slot] = OpenRawCard(slot, fname);
		}
		else
		{
			m_file[slot] = FileSystem::OpenSharedCFile(fname.c_str(), "r+b", FileSystem::FileShareMode::DenyWrite);
		}

		if (!m_file[slot])
		{
			Host::ReportErrorAsync(TRANSLATE_SV("MemoryCard", "Memory Card Read Failed"),
				fmt::format(TRANSLATE_FS("MemoryCard", "Unable to access memory card:\n\n{}\n\n"
													   "Another instance of PCSX2 may be using this memory card "
													   "or the memory card is stored in a write-protected folder.\n"
													   "Close any other instances of PCSX2, or restart your computer.\n"),
					fname));
		}
		else // Load checksum
		{
			m_fileSize[slot] = FileSystem::FSize64(m_file[slot]);

			Console.WriteLnFmt(Color_Green, "McdSlot {} [File]: {} [{} MB, {}]", slot, Path::GetFileName(fname),
				(m_fileSize[slot] + (MCD_SIZE + 1)) / MC2_MBSIZE,
				FileMcd_IsMemoryCardFormatted(m_file[slot]) ? "Formatted" : "UNFORMATTED");

			m_filenames[slot] = std::move(fname);
			m_ispsx[slot] = m_fileSize[slot] == 0x20000;
			m_overwrite[slot] = m_ispsx[slot] || IsConquestCard(m_file[slot]);
			m_chkaddr = 0x210;

			if (!m_overwrite[slot] && FileSystem::FSeek64(m_file[slot], m_chkaddr, SEEK_SET) == 0)
			{
				const size_t read_result = std::fread(&m_chksum[slot], sizeof(m_chksum[slot]), 1, m_file[slot]);
				if (read_result == 0)
					Host::ReportErrorAsync("Memory Card Read Failed", "Error reading memory card.");
			}
		}
	}
}

// Opens the raw card that is played from in place of a card without spare bytes. It is made from the
// card, except when the last session was killed before Close(): then its raw card is still there, and may
// be the only place that session's saves are.
// A card with spare bytes is opened itself. A raw card beside it was made while the file was taken for one without them, or
// from another card of its name, and may have saves too.
std::FILE* FileMemoryCard::OpenRawCard(int slot, const std::string& card)
{
	m_back_up_first[slot] = false;

	const std::string raw(card + 'x');
	const std::string name(Path::GetFileName(card));
	const s64 card_size = FileSystem::GetPathFileSize(card.c_str());
	if (m_data_only[slot] && (card_size <= 0 || card_size % 512 != 0))
	{
		Console.Error("Could not convert memory card %s: it is %lld bytes long", card.c_str(), static_cast<long long>(card_size));
		return nullptr;
	}

	if (FileSystem::FileExists(raw.c_str()))
	{
		auto file = OpenRawCardFile(raw);
		if (!file)
			return nullptr;

		const s64 raw_size = FileSystem::FSize64(file.get());
		const bool whole = m_data_only[slot] && raw_size == card_size / 512 * 528;
		const bool matches = RawCardMatches(file.get(), card);
		if (whole && matches)
			return file.release();

		// A card changed after the last write to the raw card was put there by the player. An
		// unformatted raw card in place of a formatted card is damage.
		if (whole && FileSystem::GetFileTimestamp(card.c_str()) <= FileSystem::GetFileTimestamp(raw.c_str()) &&
			(FileMcd_IsMemoryCardFormatted(file.get()) || !FileMcd_IsMemoryCardFormatted(card)))
		{
			// The raw card stays until Close(), so nothing is lost if this fails at any point.
			m_back_up_first[slot] = !BackUpCard(card) || !ConvertRAWtoNoECC(file.get(), card.c_str(), raw_size);
			if (m_back_up_first[slot])
			{
				Console.Error("Memory card %s was not closed. Using its raw card %s, which could not be written back", card.c_str(), raw.c_str());
				Host::AddIconOSDMessage(fmt::format("MemoryCardRecovery{}", slot), ICON_PF_MEMORY_CARD,
					fmt::format(TRANSLATE_FS("MemoryCard", "Memory Card '{}' has saves from a session that was cut short. They are in use, "
														   "but could not be written into the card. Check the free storage space."),
						name),
					Host::OSD_WARNING_DURATION);
			}
			else
			{
				Console.Warning("Memory card %s was not closed. Its saves were recovered from %s", card.c_str(), raw.c_str());
				Host::AddIconOSDMessage(fmt::format("MemoryCardRecovery{}", slot), ICON_PF_MEMORY_CARD,
					fmt::format(TRANSLATE_FS("MemoryCard", "Memory Card '{}': recovered the saves of a session that was cut short. "
														   "The card as it was before is in the memory card backups."),
						name),
					Host::OSD_INFO_DURATION);
			}
			return file.release();
		}

		if (matches)
		{
			if (!DeleteRawCard(std::move(file), raw))
				return nullptr;
		}
		else
		{
			file.reset();
			// Named as a card of its own, so that it can be chosen in the memory card settings.
			std::string aside;
			for (int n = 1; aside.empty() || FileSystem::FileExists(aside.c_str()); n++)
				aside = fmt::format("{}.leftover{}.ps2", card, n);
			if (!FileSystem::RenamePath(raw.c_str(), aside.c_str()))
				return nullptr;
			Console.Warning("Raw memory card %s does not belong to %s as it is now. Kept as %s", raw.c_str(), card.c_str(), aside.c_str());
			Host::AddIconOSDMessage(fmt::format("MemoryCardRecovery{}", slot), ICON_PF_MEMORY_CARD,
				fmt::format(TRANSLATE_FS("MemoryCard", "Memory Card '{}' is not the one a session that was cut short had in use. "
													   "That session's card was kept as '{}'."),
					name, Path::GetFileName(aside)),
				Host::OSD_WARNING_DURATION);
		}
	}

	if (!m_data_only[slot])
		return FileSystem::OpenSharedCFile(card.c_str(), "r+b", FileSystem::FileShareMode::DenyWrite);

	if (!ConvertNoECCtoRAW(card.c_str(), raw.c_str()))
	{
		Console.Error("Could not convert memory card %s to %s", card.c_str(), raw.c_str());
		return nullptr;
	}
	return OpenRawCardFile(raw).release();
}

// Write everything still buffered for every open card out to the host file system, without
// closing anything. The console keeps playing afterwards; this exists so a host that is about to
// lose the process -- Android backgrounding the app, which can then be reclaimed with no further
// callback -- can bank what has been written so far.
void FileMemoryCard::Flush()
{
	for (int slot = 0; slot < 8; ++slot)
	{
		if (!m_file[slot])
			continue;

		// Deliberately NOT the checksum store Close() does. That value is not an integrity
		// check on the card; it is a change-detector a savestate load compares to decide
		// whether the card moved under the console. Stamping it here would write to
		// m_chkaddr, which is card data rather than a header field we own, on a path
		// upstream never writes on -- and it would buy nothing, because a stale value only
		// costs one auto-eject on the next savestate load, which is the safe direction.
		std::fflush(m_file[slot]);
	}
}

void FileMemoryCard::Close()
{
	for (int slot = 0; slot < 8; ++slot)
	{
		if (!m_file[slot])
			continue;

		// Store checksum
		const bool checksum_ok = m_overwrite[slot] ||
			(FileSystem::FSeek64(m_file[slot], m_chkaddr, SEEK_SET) == 0 &&
				std::fwrite(&m_chksum[slot], sizeof(m_chksum[slot]), 1, m_file[slot]) == 1);

		const bool write_ok = checksum_ok && !std::ferror(m_file[slot]);
		FileSystem::ManagedCFilePtr file(std::exchange(m_file[slot], nullptr));

		if (m_data_only[slot])
		{
			const std::string name_in(m_filenames[slot] + 'x');
			if (write_ok && FlushRawCard(file.get()) && (!m_back_up_first[slot] || BackUpCard(m_filenames[slot])) &&
				ConvertRAWtoNoECC(file.get(), m_filenames[slot].c_str(), m_fileSize[slot]))
				DeleteRawCard(std::move(file), name_in);
			else
				Console.Error("Could not update memory card %s. Kept raw card %s", m_filenames[slot].c_str(), name_in.c_str());
		}

		m_filenames[slot] = {};
		m_fileSize[slot] = -1;
	}
}

// Returns FALSE if the seek failed (is outside the bounds of the file).
bool FileMemoryCard::Seek(std::FILE* f, u32 adr)
{
	return (FileSystem::FSeek64(f, adr, SEEK_SET) == 0);
}

// returns FALSE if an error occurred (either permission denied or disk full)
bool FileMemoryCard::Create(const char* mcdFile, uint sizeInMB)
{
	//int enc[16] = {0x77,0x7f,0x7f,0x77,0x7f,0x7f,0x77,0x7f,0x7f,0x77,0x7f,0x7f,0,0,0,0};

	Console.WriteLn("(FileMcd) Creating new %uMB memory card: %s", sizeInMB, mcdFile);

	auto fp = FileSystem::OpenManagedCFile(mcdFile, "wb");
	if (!fp)
		return false;

	u8 buf[MC2_ERASE_SIZE];
	std::memset(buf, 0xff, sizeof(buf));

	for (uint i = 0; i < (MC2_MBSIZE * sizeInMB) / sizeof(buf); i++)
	{
		if (std::fwrite(buf, sizeof(buf), 1, fp.get()) != 1)
			return false;
	}
	return true;
}

s32 FileMemoryCard::IsPresent(uint slot)
{
	return m_file[slot] != nullptr;
}

void FileMemoryCard::GetSizeInfo(uint slot, McdSizeInfo& outways)
{
	outways.SectorSize = 512; // 0x0200
	outways.EraseBlockSizeInSectors = 16; // 0x0010
	outways.Xor = 18; // 0x12, XOR 02 00 00 10

	pxAssert(m_file[slot]);
	if (m_file[slot])
		outways.McdSizeInSectors = static_cast<u32>(m_fileSize[slot]) / (outways.SectorSize + outways.EraseBlockSizeInSectors);
	else
		outways.McdSizeInSectors = 0x4000;

	u8* pdata = (u8*)&outways.McdSizeInSectors;
	outways.Xor ^= pdata[0] ^ pdata[1] ^ pdata[2] ^ pdata[3];
}

bool FileMemoryCard::IsPSX(uint slot)
{
	return m_ispsx[slot];
}

s32 FileMemoryCard::Read(uint slot, u8* dest, u32 adr, int size)
{
	std::FILE* mcfp = m_file[slot];
	if (!mcfp)
	{
		DevCon.Error("(FileMcd) Ignoring attempted read from disabled slot.");
		memset(dest, 0, size);
		return 1;
	}
	if (!Seek(mcfp, adr))
		return 0;
	return std::fread(dest, size, 1, mcfp) == 1;
}

s32 FileMemoryCard::Save(uint slot, const u8* src, u32 adr, int size)
{
	std::FILE* mcfp = m_file[slot];

	if (!mcfp)
	{
		DevCon.Error("(FileMcd) Ignoring attempted save/write to disabled slot.");
		return 1;
	}

	if (m_overwrite[slot])
	{
		if (static_cast<int>(m_currentdata.size()) < size)
			m_currentdata.resize(size);
		for (int i = 0; i < size; i++)
			m_currentdata[i] = src[i];
	}
	else
	{
		if (!Seek(mcfp, adr))
			return 0;
		if (static_cast<int>(m_currentdata.size()) < size)
			m_currentdata.resize(size);

		// A failed read-back used to fall through into the merge below. m_currentdata is only
		// ever grown, never cleared, so that merged the new data into whatever an earlier and
		// possibly unrelated write had left in the buffer, then wrote the result to the card --
		// corrupting a sector the console never asked to change. Refusing the write leaves the
		// sector as it was, which the console can retry.
		if (std::fread(m_currentdata.data(), size, 1, mcfp) != 1)
		{
			Host::ReportErrorAsync("Memory Card Read Failed", "Error reading memory card.");
			return 0;
		}

		// Once per write, not once per byte: a game writing over unerased pages (Soul Calibur II
		// rebuilding its Conquest card, before m_overwrite) would log thousands of lines a second.
		int uncleared = 0;
		for (int i = 0; i < size; i++)
		{
			if ((m_currentdata[i] & src[i]) != src[i])
				uncleared++;
			m_currentdata[i] &= src[i];
		}
		if (uncleared)
			Console.Warning("(FileMcd) Warning: writing to uncleared data. (%d) [%08X] %d of %d bytes", slot, adr, uncleared, size);

		// Checksumness
		{
			if (adr == m_chkaddr)
				Console.Warning("(FileMcd) Warning: checksum sector overwritten. (%d)", slot);

			u64* pdata = (u64*)&m_currentdata[0];
			u32 loops = size / 8;

			for (u32 i = 0; i < loops; i++)
				m_chksum[slot] ^= pdata[i];
		}
	}

	if (!Seek(mcfp, adr))
	{
		ReportWriteFailure(slot);
		return 0;
	}

	if (std::fwrite(m_currentdata.data(), size, 1, mcfp) == 1)
	{
		// Get the sector out of the stdio buffer now. Nothing else in this path flushes, so
		// the last write of a save sequence would otherwise sit in the buffer until the next
		// card access or fclose. On a host that can kill the process while the VM is paused
		// -- Android does exactly that -- losing that one sector is a half-written save. This
		// hands the bytes to the OS; it is not a disk sync, and costs nothing measurable at
		// memory card write rates.
		if (std::fflush(mcfp) != 0)
		{
			ReportWriteFailure(slot);
			return 0;
		}

		static auto last = std::chrono::time_point<std::chrono::system_clock>();

		std::chrono::duration<float> elapsed = std::chrono::system_clock::now() - last;
		if (elapsed > std::chrono::seconds(5))
		{
			Host::AddIconOSDMessage(fmt::format("MemoryCardSave{}", slot), ICON_PF_MEMORY_CARD,
				fmt::format(TRANSLATE_FS("MemoryCard", "Memory Card '{}' was saved to storage."),
					Path::GetFileName(m_filenames[slot])),
				Host::OSD_INFO_DURATION);
			last = std::chrono::system_clock::now();
		}
		return 1;
	}

	ReportWriteFailure(slot);
	return 0;
}

// The game is not told: the card protocol's ways of saying a write failed make the console's card driver
// remap the block or call the card unformatted, and the fault here is the host's, not the card's.
void FileMemoryCard::ReportWriteFailure(uint slot)
{
	const auto now = std::chrono::steady_clock::now();
	if (now - m_write_failure_shown[slot] < std::chrono::seconds(5))
		return;
	m_write_failure_shown[slot] = now;

	Console.Error("(FileMcd) Cannot write to '%s'.", m_filenames[slot].c_str());
	Host::AddIconOSDMessage(fmt::format("MemoryCardWrite{}", slot), ICON_PF_MEMORY_CARD,
		fmt::format(TRANSLATE_FS("MemoryCard", "Memory Card '{}' could not be written. The save is incomplete. Free some storage space and save again."),
			Path::GetFileName(m_filenames[slot])),
		Host::OSD_ERROR_DURATION);
}

s32 FileMemoryCard::EraseBlock(uint slot, u32 adr)
{
	std::FILE* mcfp = m_file[slot];
	if (!mcfp)
	{
		DevCon.Error("MemoryCard: Ignoring erase for disabled slot.");
		return 1;
	}

	u8 buf[MC2_ERASE_SIZE];
	std::memset(buf, 0xff, sizeof(buf));
	if (!Seek(mcfp, adr) || std::fwrite(buf, sizeof(buf), 1, mcfp) != 1)
	{
		ReportWriteFailure(slot);
		return 0;
	}
	return 1;
}

u64 FileMemoryCard::GetCRC(uint slot)
{
	std::FILE* mcfp = m_file[slot];
	if (!mcfp)
		return 0;

	u64 retval = 0;

	if (m_overwrite[slot])
	{
		if (!Seek(mcfp, 0))
			return 0;

		const s64 mcfpsize = m_fileSize[slot];
		if (mcfpsize < 0)
			return 0;

		// Process the file in 4k chunks.  Speeds things up significantly.

		u64 buffer[528 * 8]; // use 528 (sector size), ensures even divisibility

		const uint filesize = static_cast<uint>(mcfpsize) / sizeof(buffer);
		for (uint i = filesize; i; --i)
		{
			if (std::fread(buffer, sizeof(buffer), 1, mcfp) != 1)
				return 0;

			for (uint t = 0; t < std::size(buffer); ++t)
				retval ^= buffer[t];
		}
	}
	else
	{
		retval = m_chksum[slot];
	}

	return retval;
}

// --------------------------------------------------------------------------------------
//  MemoryCard Component API Bindings
// --------------------------------------------------------------------------------------
namespace Mcd
{
	FileMemoryCard impl; // class-based implementations we refer to when API is invoked
	FolderMemoryCardAggregator implFolder;
}; // namespace Mcd

uint FileMcd_ConvertToSlot(uint port, uint slot)
{
	if (slot == 0)
		return port;
	if (port == 0)
		return slot + 1; // multitap 1
	return slot + 4; // multitap 2
}

#ifndef _WIN32
static bool IsUsableCardFolder(const std::string& path)
{
	const std::string marker = Path::Combine(path, s_folder_mem_card_id_file);
	struct stat info;
	if (lstat(marker.c_str(), &info) != 0 || !S_ISREG(info.st_mode))
		return false;
	auto file = FileSystem::OpenManagedCFile(marker.c_str(), "r+b");
	if (!file)
		return false;
	// A newly created folder has an empty marker until the console formats it.
	std::array<u8, FolderMemoryCard::BlockSize> block;
	return info.st_size == 0 || std::fread(block.data(), 1, block.size(), file.get()) == block.size();
}

void FileMcd_ValidateSlots(Pcsx2Config& config, std::string_view directory, std::string_view serial)
{
	std::array<struct stat, std::extent_v<decltype(config.Mcd)>> mounted;
	size_t count = 0;
	for (uint slot = 0; slot < std::size(config.Mcd); ++slot)
	{
		auto& card = config.Mcd[slot];
		if (!card.Enabled)
			continue;
		if (FileMcd_IsMultitapSlot(slot) && !(FileMcd_GetMtapPort(slot) == 0 ?
				config.Pad.MultitapPort0_Enabled : config.Pad.MultitapPort1_Enabled))
			continue;

		const std::string path = Path::Combine(directory, card.Filename);
		const bool create = StringUtil::compareNoCase(card.Filename, FileMcd_GetDefaultName(slot)) ||
			(slot == 0 && !serial.empty() && serial.find('/') == std::string_view::npos &&
				StringUtil::compareNoCase(card.Filename, fmt::format("{}.ps2", serial)));
		struct stat info;
		if (!card.Filename.empty() && stat(path.c_str(), &info) == 0)
		{
			const bool duplicate = std::any_of(mounted.begin(), mounted.begin() + count,
				[&info](const struct stat& other) {
					return other.st_dev == info.st_dev && other.st_ino == info.st_ino;
				});
			const bool usable = S_ISDIR(info.st_mode) ? IsUsableCardFolder(path) :
				S_ISREG(info.st_mode) && (info.st_size > 0 || create);
			if (!duplicate && usable && access(path.c_str(), R_OK | W_OK) == 0)
			{
				mounted[count++] = info;
				continue;
			}
		}
		else if (create && errno == ENOENT && lstat(path.c_str(), &info) != 0 && errno == ENOENT &&
			(slot == 0 || !config.Mcd[0].Enabled || !StringUtil::compareNoCase(card.Filename, config.Mcd[0].Filename)))
		{
			// Only a genuinely absent card may be created. A dangling link is an error.
			continue;
		}

		Console.WarningFmt("Skipping duplicate or unavailable memory card in slot {}: {}", slot + 1, path);
		card.Enabled = false;
		card.Type = MemoryCardType::Empty;
	}
}
#endif

void FileMcd_SetType()
{
#if defined(__linux__) && !defined(__ANDROID__)
	// A game can inherit one slot and override another. Resolve aliases after both
	// layers are applied, before the file and folder backends open their buffers.
	std::set<std::pair<dev_t, ino_t>> mounted;
	std::set<std::string> new_cards;
#endif
	// detect inserted memory card types
	for (uint slot = 0; slot < 8; ++slot)
	{
		if (EmuConfig.Mcd[slot].Filename.empty())
		{
			EmuConfig.Mcd[slot].Type = MemoryCardType::Empty;
		}
		else if (EmuConfig.Mcd[slot].Enabled)
		{
			MemoryCardType type = MemoryCardType::File; // default to file if we can't find anything at the path so it gets auto-generated

			const std::string path(EmuConfig.FullpathToMcd(slot));
#if defined(__linux__) && !defined(__ANDROID__)
			if (FileMcd_IsMultitapSlot(slot) && !(FileMcd_GetMtapPort(slot) == 0 ?
					EmuConfig.Pad.MultitapPort0_Enabled : EmuConfig.Pad.MultitapPort1_Enabled))
			{
				EmuConfig.Mcd[slot].Type = MemoryCardType::Empty;
				continue;
			}
			// New custom cards have no inode until FileMemoryCard::Open creates them.
			struct stat info;
			const bool exists = stat(path.c_str(), &info) == 0;
			const bool unique = exists ? mounted.emplace(info.st_dev, info.st_ino).second :
										 new_cards.insert(Path::RealPath(path)).second;
			if (!unique)
			{
				Console.WarningFmt("Skipping duplicate memory card in slot {}: {}", slot + 1, path);
				Host::AddIconOSDMessage(fmt::format("DuplicateMemoryCard{}", slot), ICON_PF_MEMORY_CARD,
					fmt::format(TRANSLATE_FS("MemoryCard", "Slot {} left empty because another slot uses '{}'."),
						slot + 1, Path::GetFileName(path)),
					Host::OSD_WARNING_DURATION);
				type = MemoryCardType::Empty;
			}
			else if (exists && S_ISDIR(info.st_mode))
				type = MemoryCardType::Folder;
#else
			if (FileSystem::DirectoryExists(path.c_str()))
				type = MemoryCardType::Folder;
#endif

			EmuConfig.Mcd[slot].Type = type;
		}
	}
}

void FileMcd_EmuOpen()
{
	if (FileMcd_Open)
		return;
	FileMcd_Open = true;


	Mcd::impl.Open();
	Mcd::implFolder.SetFiltering(true);
	Mcd::implFolder.Open();
}

void FileMcd_EmuClose()
{
	if (!FileMcd_Open)
		return;
	FileMcd_Open = false;
	Mcd::implFolder.Close();
	Mcd::impl.Close();
}

void FileMcd_Flush()
{
	if (!FileMcd_Open)
		return;
	Mcd::implFolder.Flush();
	Mcd::impl.Flush();
}

void FileMcd_CancelEject()
{
	// Clears the eject ticks the IOP's SIO2 code counts down.
	IOP_SIDE_ASSERT();
	AutoEject::ClearAll();
}

void FileMcd_Reopen(std::string new_serial)
{
	IOP_SIDE_ASSERT();
	Console.WriteLn("Reopening memory cards...");
	FileMcd_EmuClose();
	MemcardBackup::WaitForRestore(); // a restore may still be swapping a card when a game boots
	FileMcd_SetType();
	sioSetGameSerial(new_serial);
	MemcardBackup::OnCardsReopening(); // snapshot while no card is open
	FileMcd_EmuOpen();
}

bool FileMcd_IsAutoEjecting()
{
	for (size_t port = 0; port < SIO::PORTS; ++port)
	{
		for (size_t slot = 0; slot < SIO::SLOTS; ++slot)
		{
			if (mcds[port][slot].autoEjectTicks > 0)
			{
				return true; // Auto-eject is active
			}
		}
	}
	return false; // No auto-eject active
}

void FileMcd_Swap()
{
	IOP_SIDE_ASSERT();
	if (MemcardBusy::IsBusy())
	{
		Host::AddIconOSDMessage("MemoryCardSwap_Busy", ICON_PF_MEMORY_CARD, TRANSLATE_SV("MemoryCardSwap_Busy", "Memory cards are busy. Can't swap right now."));
		return;
	}

	// Check if auto-eject is active
	if (FileMcd_IsAutoEjecting())
	{
		Host::AddIconOSDMessage("MemoryCardSwap_AutoEject", ICON_PF_MEMORY_CARD, TRANSLATE_SV("MemoryCardSwap_AutoEject", "Memory cards are being auto-ejected. Can't swap right now."));
		return;
	}

	const std::string card1Filename = Host::GetStringSettingValue("MemoryCards", "Slot1_Filename");
	const std::string card2Filename = Host::GetStringSettingValue("MemoryCards", "Slot2_Filename");

	if (!EmuConfig.Mcd[0].Enabled || !EmuConfig.Mcd[1].Enabled || card1Filename.empty() || card2Filename.empty())
	{
		Host::AddIconOSDMessage("MemoryCardSwap_EmptySlot", ICON_PF_MEMORY_CARD, TRANSLATE_SV("MemoryCard_EmptySlot", "Both slots must have a card selected to swap."));
		return;
	}

	const auto store_swapped = [&](SettingsInterface& settings) {
		settings.SetStringValue("MemoryCards", "Slot1_Filename", card2Filename.c_str());
		settings.SetStringValue("MemoryCards", "Slot2_Filename", card1Filename.c_str());
	};

	// A game with a card of its own has both names stored in its own settings, so that no other game gets that card.
	bool per_game;
	bool stored = true;
	{
		const auto lock = Host::GetSettingsLock();
		// This layer is VMManager's copy of the game's settings file.
		INISettingsInterface* const game = static_cast<INISettingsInterface*>(Host::Internal::GetGameSettingsLayer());
		per_game = game && (game->ContainsValue("MemoryCards", "Slot1_Filename") ||
							   game->ContainsValue("MemoryCards", "Slot2_Filename"));
		if (per_game)
		{
			// Auto-tune and the settings screens write the file too, and the copy can be older. So the names go into what the
			// file holds now, and the copy takes over the result. When the file cannot be read or saved, both stay as they are.
			INISettingsInterface file(game->GetFileName());
			stored = file.Reload();
			store_swapped(file);
			stored = stored && file.Save() && game->Reload();
		}
		else
		{
			store_swapped(*Host::Internal::GetBaseSettingsLayer());
		}
	}
	if (!stored)
	{
		Host::AddIconOSDMessage("MemoryCardSwap_NotStored", ICON_PF_MEMORY_CARD, TRANSLATE_SV("MemoryCardSwap_NotStored", "The game's settings could not be saved. The memory cards were not swapped."), Host::OSD_WARNING_DURATION);
		return;
	}
	if (!per_game)
		Host::CommitBaseSettingChanges();

	// Ejects both cards and opens them in their new slots.
	VMManager::ApplySettings();
	Host::AddIconOSDMessage("MemoryCardSwap", ICON_PF_MEMORY_CARD, fmt::format(TRANSLATE_FS("MemoryCardSwap", "Memory Cards have been swapped.\nSlot 1: {}\nSlot 2: {}"), EmuConfig.Mcd[0].Filename, EmuConfig.Mcd[1].Filename), Host::OSD_INFO_DURATION);
}

s32 FileMcd_IsPresent(uint port, uint slot)
{
	const uint combinedSlot = FileMcd_ConvertToSlot(port, slot);
	switch (EmuConfig.Mcd[combinedSlot].Type)
	{
		case MemoryCardType::File:
			return Mcd::impl.IsPresent(combinedSlot);
		case MemoryCardType::Folder:
			return Mcd::implFolder.IsPresent(combinedSlot);
		default:
			return false;
	}
}

void FileMcd_GetSizeInfo(uint port, uint slot, McdSizeInfo* outways)
{
	const uint combinedSlot = FileMcd_ConvertToSlot(port, slot);
	switch (EmuConfig.Mcd[combinedSlot].Type)
	{
		case MemoryCardType::File:
			Mcd::impl.GetSizeInfo(combinedSlot, *outways);
			break;
		case MemoryCardType::Folder:
			Mcd::implFolder.GetSizeInfo(combinedSlot, *outways);
			break;
		default:
			return;
	}
}

bool FileMcd_IsPSX(uint port, uint slot)
{
	const uint combinedSlot = FileMcd_ConvertToSlot(port, slot);
	switch (EmuConfig.Mcd[combinedSlot].Type)
	{
		case MemoryCardType::File:
			return Mcd::impl.IsPSX(combinedSlot);
		case MemoryCardType::Folder:
			return Mcd::implFolder.IsPSX(combinedSlot);
		default:
			return false;
	}
}

s32 FileMcd_Read(uint port, uint slot, u8* dest, u32 adr, int size)
{
	const uint combinedSlot = FileMcd_ConvertToSlot(port, slot);
	switch (EmuConfig.Mcd[combinedSlot].Type)
	{
		case MemoryCardType::File:
			return Mcd::impl.Read(combinedSlot, dest, adr, size);
		case MemoryCardType::Folder:
			return Mcd::implFolder.Read(combinedSlot, dest, adr, size);
		default:
			return 0;
	}
}

s32 FileMcd_Save(uint port, uint slot, const u8* src, u32 adr, int size)
{
	const uint combinedSlot = FileMcd_ConvertToSlot(port, slot);
	switch (EmuConfig.Mcd[combinedSlot].Type)
	{
		case MemoryCardType::File:
			return Mcd::impl.Save(combinedSlot, src, adr, size);
		case MemoryCardType::Folder:
			return Mcd::implFolder.Save(combinedSlot, src, adr, size);
		default:
			return 0;
	}
}

s32 FileMcd_EraseBlock(uint port, uint slot, u32 adr)
{
	const uint combinedSlot = FileMcd_ConvertToSlot(port, slot);
	switch (EmuConfig.Mcd[combinedSlot].Type)
	{
		case MemoryCardType::File:
			return Mcd::impl.EraseBlock(combinedSlot, adr);
		case MemoryCardType::Folder:
			return Mcd::implFolder.EraseBlock(combinedSlot, adr);
		default:
			return 0;
	}
}

u64 FileMcd_GetCRC(uint port, uint slot)
{
	const uint combinedSlot = FileMcd_ConvertToSlot(port, slot);
	switch (EmuConfig.Mcd[combinedSlot].Type)
	{
		case MemoryCardType::File:
			return Mcd::impl.GetCRC(combinedSlot);
		case MemoryCardType::Folder:
			return Mcd::implFolder.GetCRC(combinedSlot);
		default:
			return 0;
	}
}

void FileMcd_NextFrame(uint port, uint slot)
{
	const uint combinedSlot = FileMcd_ConvertToSlot(port, slot);
	switch (EmuConfig.Mcd[combinedSlot].Type)
	{
		//case MemoryCardType::MemoryCard_File:
		//	Mcd::impl.NextFrame( combinedSlot );
		//	break;
		case MemoryCardType::Folder:
			Mcd::implFolder.NextFrame(combinedSlot);
			break;
		default:
			return;
	}
}

int FileMcd_ReIndex(uint port, uint slot, const std::string& filter)
{
	const int combinedSlot = FileMcd_ConvertToSlot(port, slot);

	switch (EmuConfig.Mcd[combinedSlot].Type)
	{
		//case MemoryCardType::File:
		//	return Mcd::impl.ReIndex( combinedSlot, filter );
		//	break;
		case MemoryCardType::Folder:
			if (!Mcd::implFolder.ReIndex(combinedSlot, true, filter))
				return -1;
			break;
		default:
			return -1;
			break;
	}

	return combinedSlot;
}

// --------------------------------------------------------------------------------------
//  Library API Implementations
// --------------------------------------------------------------------------------------

static MemoryCardFileType GetMemoryCardFileTypeFromSize(s64 size)
{
	// Handle both ecc and non ecc versions
	if (size == (8 * MC2_MBSIZE) || size == _8mb)
		return MemoryCardFileType::PS2_8MB;
	else if (size == (16 * MC2_MBSIZE) || size == _16mb)
		return MemoryCardFileType::PS2_16MB;
	else if (size == (32 * MC2_MBSIZE) || size == _32mb)
		return MemoryCardFileType::PS2_32MB;
	else if (size == (64 * MC2_MBSIZE) || size == _64mb)
		return MemoryCardFileType::PS2_64MB;
	else if (size == MCD_SIZE)
		return MemoryCardFileType::PS1;
	else
		return MemoryCardFileType::Unknown;
}

bool FileMcd_CopyToFolder(FolderMemoryCard& target, std::span<const u8> source, const std::function<void(u32)>& progress)
{
	const MemoryCardFileType type = GetMemoryCardFileTypeFromSize(source.size());
	if (!target.IsPresent() || type == MemoryCardFileType::Unknown || type == MemoryCardFileType::PS1)
		return false;

	// Folder cards regenerate ECC on reads. Only the source stride depends on the file format.
	const u32 stride = (source.size() % FolderMemoryCard::PageSizeRaw == 0) ?
		FolderMemoryCard::PageSizeRaw : FolderMemoryCard::PageSize;
	for (u32 offset = 0, address = 0; offset < source.size(); offset += stride, address += FolderMemoryCard::PageSizeRaw)
	{
		if (!target.Save(source.data() + offset, address, FolderMemoryCard::PageSize))
			return false;
		if ((offset + stride) % (stride * 16) == 0)
			progress(offset + stride);
	}
	// Save only caches pages. Both conversion passes must check for an interrupted block rewrite.
	return target.FlushNow();
}

static bool FileMcd_IsFolder(const std::string& path)
{
	const std::string superblock_path(Path::Combine(path, s_folder_mem_card_id_file));
	return FileSystem::FileExists(superblock_path.c_str());
}

bool FileMcd_IsMemoryCardFormatted(const std::string& path)
{
	auto fp = FileSystem::OpenManagedSharedCFile(path.c_str(), "rb", FileSystem::FileShareMode::DenyNone);
	if (!fp)
		return false;

	return FileMcd_IsMemoryCardFormatted(fp.get());
}

bool FileMcd_IsMemoryCardFormatted(std::FILE* fp)
{
	static const char formatted_psx[] = "MC";
	static const char formatted_string[] = "Sony PS2 Memory Card Format";
	static constexpr size_t read_length = sizeof(formatted_string) - 1;
	static_assert(sizeof(s_conquest_header) == sizeof(formatted_string));

	const s64 pos = FileSystem::FTell64(fp);

	u8 data[read_length];
	const bool okay = (FileSystem::FSeek64(fp, 0, SEEK_SET) == 0 && std::fread(data, read_length, 1, fp) == 1);
	FileSystem::FSeek64(fp, pos, SEEK_SET);
	if (!okay)
		return false;

	return (std::memcmp(data, formatted_string, sizeof(formatted_string) - 1) == 0 ||
			std::memcmp(data, formatted_psx, sizeof(formatted_psx) - 1) == 0 ||
			std::memcmp(data, s_conquest_header, sizeof(s_conquest_header) - 1) == 0);
}

std::vector<AvailableMcdInfo> FileMcd_GetAvailableCards(bool include_in_use_cards)
{
	std::vector<FILESYSTEM_FIND_DATA> files;
	FileSystem::FindFiles(EmuFolders::MemoryCards.c_str(), "*",
		FILESYSTEM_FIND_FILES | FILESYSTEM_FIND_FOLDERS | FILESYSTEM_FIND_HIDDEN_FILES, &files);

	std::vector<AvailableMcdInfo> mcds;
	mcds.reserve(files.size());

	for (FILESYSTEM_FIND_DATA& fd : files)
	{
		std::string basename(Path::GetFileName(fd.FileName));
		if (!include_in_use_cards)
		{
			bool in_use = false;
			for (size_t i = 0; i < std::size(EmuConfig.Mcd); i++)
			{
				if (EmuConfig.Mcd[i].Filename == basename)
				{
					in_use = true;
					break;
				}
			}
			if (in_use)
				continue;
		}

		// We only want relevant file types.
		if (!(fd.FileName.ends_with(".ps2") || fd.FileName.ends_with(".mcr") ||
				fd.FileName.ends_with(".mcd") || fd.FileName.ends_with(".bin") ||
				fd.FileName.ends_with(".mc2") || fd.FileName.ends_with(".conquestcard"))) // Soul Calibur II arcade card
			continue;

		if (fd.Attributes & FILESYSTEM_FILE_ATTRIBUTE_DIRECTORY)
		{
			if (!FileMcd_IsFolder(fd.FileName))
				continue;

			FolderMemoryCard sourceFolderMemoryCard;
			Pcsx2Config::McdOptions config;
			config.Enabled = true;
			config.Type = MemoryCardType::Folder;
			sourceFolderMemoryCard.Open(fd.FileName, config, (8 * 1024 * 1024) / FolderMemoryCard::ClusterSize, true, "");

			mcds.push_back({std::move(basename), std::move(fd.FileName), fd.ModificationTime,
				MemoryCardType::Folder, MemoryCardFileType::Unknown, 0u, sourceFolderMemoryCard.IsFormatted()});
			sourceFolderMemoryCard.Close(false);
		}
		else
		{
			if (fd.Size < MCD_SIZE)
				continue;

			const bool formatted = FileMcd_IsMemoryCardFormatted(fd.FileName);
			mcds.push_back({std::move(basename), std::move(fd.FileName), fd.ModificationTime,
				MemoryCardType::File, GetMemoryCardFileTypeFromSize(fd.Size),
				static_cast<u32>(fd.Size), formatted});
		}
	}

	std::sort(mcds.begin(), mcds.end(), [](auto& a, auto& b) { return a.name < b.name; });
	return mcds;
}

std::optional<AvailableMcdInfo> FileMcd_GetCardInfo(const std::string_view name)
{
	std::optional<AvailableMcdInfo> ret;

	std::string basename(name);
	std::string path(Path::Combine(EmuFolders::MemoryCards, basename));

	FILESYSTEM_STAT_DATA sd;
	if (!FileSystem::StatFile(path.c_str(), &sd))
		return ret;

	if (sd.Attributes & FILESYSTEM_FILE_ATTRIBUTE_DIRECTORY)
	{
		if (FileMcd_IsFolder(path))
		{
			ret = {std::move(basename), std::move(path), sd.ModificationTime,
				MemoryCardType::Folder, MemoryCardFileType::Unknown, 0u, true};
		}
	}
	else
	{
		if (sd.Size >= MCD_SIZE)
		{
			const bool formatted = FileMcd_IsMemoryCardFormatted(path);
			ret = {std::move(basename), std::move(path), sd.ModificationTime,
				MemoryCardType::File, GetMemoryCardFileTypeFromSize(sd.Size),
				static_cast<u32>(sd.Size), formatted};
		}
	}

	return ret;
}

bool FileMcd_CreateNewCard(const std::string_view name, MemoryCardType type, MemoryCardFileType file_type)
{
	const std::string full_path(Path::Combine(EmuFolders::MemoryCards, name));

	if (type == MemoryCardType::Folder)
	{
		Console.WriteLn("(FileMcd) Creating new PS2 folder memory card: '%.*s'", static_cast<int>(name.size()), name.data());

		Error error;
		if (!FileSystem::CreateDirectoryPath(full_path.c_str(), false, &error))
		{
			Host::ReportErrorAsync("Memory Card Creation Failed",
				fmt::format("Failed to create directory. The error was:\n{}", error.GetDescription()));
			return false;
		}

		// write the superblock
		auto fp = FileSystem::OpenManagedCFile(Path::Combine(full_path, s_folder_mem_card_id_file).c_str(), "wb", &error);
		if (!fp)
		{
			Host::ReportErrorAsync("Memory Card Creation Failed", fmt::format("Failed to create superblock. The error was:\n{}", error.GetDescription()));
			return false;
		}

		return true;
	}

	if (type == MemoryCardType::File)
	{
		if (file_type <= MemoryCardFileType::Unknown || file_type >= MemoryCardFileType::MaxCount)
			return false;

		static constexpr std::array<u32, static_cast<size_t>(MemoryCardFileType::MaxCount)> sizes = {{0, 8 * MC2_MBSIZE, 16 * MC2_MBSIZE, 32 * MC2_MBSIZE, 64 * MC2_MBSIZE, MCD_SIZE}};

		const bool isPSX = (type == MemoryCardType::File && file_type == MemoryCardFileType::PS1);
		const u32 size = sizes[static_cast<u32>(file_type)];
		if (!isPSX && size == 0)
			return false;

		Error error;
		auto fp = FileSystem::OpenManagedCFile(full_path.c_str(), "wb", &error);
		if (!fp)
		{
			Host::ReportErrorAsync(TRANSLATE_SV("MemoryCard", "Memory Card Creation Failed"),
				fmt::format(TRANSLATE_FS("MemoryCard", "Failed to create memory card. The error was:\n{}"), error.GetDescription()));
			return false;
		}

		if (!isPSX)
		{
			Console.WriteLn("(FileMcd) Creating new PS2 %uMB memory card: '%s'", size / MC2_MBSIZE, full_path.c_str());

			// PS2 Memory Card
			u8 buf[MC2_ERASE_SIZE];
			std::memset(buf, 0xff, sizeof(buf));

			const u32 count = size / sizeof(buf);
			for (uint i = 0; i < count; i++)
			{
				if (std::fwrite(buf, sizeof(buf), 1, fp.get()) != 1)
				{
					Host::ReportErrorAsync("Memory Card Creation Failed",
						fmt::format("Failed to write memory card file:\n{}", full_path));
					return false;
				}
			}

			return true;
		}
		else
		{
			Console.WriteLn("(FileMcd) Creating new PSX 128 KiB memory card: '%s'", full_path.c_str());

			// PSX Memory Card; 8192 is the size in bytes of a single block of a PSX memory card (8 KiB).
			u8 buf[8192];
			std::memset(buf, 0xff, sizeof(buf));

			// PSX cards consist of 16 blocks, each 8 KiB in size.
			for (uint i = 0; i < 16; i++)
			{
				if (std::fwrite(buf, sizeof(buf), 1, fp.get()) != 1)
				{
					Host::ReportErrorAsync("Memory Card Creation Failed",
						fmt::format("Failed to write memory card file:\n{}", full_path));
					return false;
				}
			}

			return true;
		}
	}

	return false;
}

bool FileMcd_RenameCard(const std::string_view name, const std::string_view new_name)
{
	const std::string name_path(Path::Combine(EmuFolders::MemoryCards, name));
	const std::string new_name_path(Path::Combine(EmuFolders::MemoryCards, new_name));

	FILESYSTEM_STAT_DATA sd, new_sd;
	if (!FileSystem::StatFile(name_path.c_str(), &sd) || FileSystem::StatFile(new_name_path.c_str(), &new_sd))
	{
		Console.Error("(FileMcd) New name already exists, or old name does not");
		return false;
	}

	Console.WriteLn("(FileMcd) Renaming memory card '%.*s' to '%.*s'",
		static_cast<int>(name.size()), name.data(),
		static_cast<int>(new_name.size()), new_name.data());

	if (!FileSystem::RenamePath(name_path.c_str(), new_name_path.c_str()))
	{
		Console.Error("(FileMcd) Failed to rename '%s' to '%s'", name_path.c_str(), new_name_path.c_str());
		return false;
	}

	return true;
}

bool FileMcd_DeleteCard(const std::string_view name)
{
	const std::string name_path(Path::Combine(EmuFolders::MemoryCards, name));

	FILESYSTEM_STAT_DATA sd;
	if (!FileSystem::StatFile(name_path.c_str(), &sd))
	{
		Console.Error("(FileMcd) Can't stat '%s' for deletion", name_path.c_str());
		return false;
	}

	Console.WriteLn("(FileMcd) Deleting memory card '%.*s'", static_cast<int>(name.size()), name.data());

	if (sd.Attributes & FILESYSTEM_FILE_ATTRIBUTE_DIRECTORY)
	{
		// must be a folder memcard, so do a recursive delete (scary)
		if (!FileSystem::RecursiveDeleteDirectory(name_path.c_str()))
		{
			Console.Error("(FileMcd) Failed to recursively delete '%s'", name_path.c_str());
			return false;
		}
	}
	else
	{
		if (!FileSystem::DeleteFilePath(name_path.c_str()))
		{
			Console.Error("(FileMcd) Failed to delete file '%s'", name_path.c_str());
			return false;
		}
	}

	return true;
}
