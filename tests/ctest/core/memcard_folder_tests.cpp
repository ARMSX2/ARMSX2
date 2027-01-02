// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Folder memory cards (pcsx2/SIO/Memcard/MemoryCardFolder.h) on a small card built in a temp
// folder. The tests act as the console's card driver: they write raw pages through Save(), in a
// chosen order, flush at chosen points, and check what lands in the host files.

#include "SIO/Memcard/MemcardBackup.h"
#include "SIO/Memcard/MemoryCardFile.h"
#include "SIO/Memcard/MemoryCardFolder.h"

#include "Config.h"
#include "ImGui/ImGuiManager.h"

#include "common/FileSystem.h"
#include "common/HostVFS.h"

#include "fmt/format.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <csignal>
#include <sys/file.h>
#include <sys/resource.h>
#endif

#ifdef __linux__
#include <cerrno>
#include <fcntl.h>
#include <functional>
#include <sys/syscall.h>
#include <unistd.h>

// Each takes the place of the next flock(), close() or unlink() in this program: for what another emulator does just
// before one, and for the answers of a network share.
static std::function<int(int fd, int operation)> s_next_flock;
static std::function<int(int fd)> s_next_close;
static std::function<int(const char* path)> s_next_unlink;

static int RealFlock(int fd, int operation)
{
	return static_cast<int>(syscall(SYS_flock, fd, operation));
}

static int RealUnlink(const char* path)
{
	return static_cast<int>(syscall(SYS_unlinkat, AT_FDCWD, path, 0));
}

// The three below are called in place of the C library's.
extern "C" int flock(int fd, int operation) noexcept
{
	return s_next_flock ? std::exchange(s_next_flock, nullptr)(fd, operation) : RealFlock(fd, operation);
}

extern "C" int close(int fd)
{
	const int result = static_cast<int>(syscall(SYS_close, fd));
	return s_next_close ? std::exchange(s_next_close, nullptr)(fd) : result;
}

extern "C" int unlink(const char* path) noexcept
{
	return s_next_unlink ? std::exchange(s_next_unlink, nullptr)(path) : RealUnlink(path);
}
#endif

namespace
{
	namespace fs = std::filesystem;

	class ScopedTempDir
	{
	public:
		ScopedTempDir()
		{
			static std::atomic<unsigned> counter{0};
			const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
			m_path = fs::temp_directory_path() / ("armsx2-mcdfolder-test-" + std::to_string(stamp) + "-" + std::to_string(counter++));
			fs::create_directories(m_path);
		}
		~ScopedTempDir()
		{
			std::error_code ec;
			fs::permissions(m_path, fs::perms::owner_all, fs::perm_options::add, ec);
			for (auto it = fs::recursive_directory_iterator(m_path, ec); it != fs::recursive_directory_iterator(); it.increment(ec))
				fs::permissions(it->path(), fs::perms::owner_all, fs::perm_options::add, ec);
			fs::remove_all(m_path, ec);
		}
		const fs::path& Path() const { return m_path; }

	private:
		fs::path m_path;
	};

	void WriteHostFile(const fs::path& path, const std::string& content)
	{
		fs::create_directories(path.parent_path());
		std::ofstream(path, std::ios::binary | std::ios::trunc) << content;
	}

	std::string ReadHostFile(const fs::path& path)
	{
		std::ifstream in(path, std::ios::binary);
		std::stringstream ss;
		ss << in.rdbuf();
		return ss.str();
	}

	// An 8 MB card's superblock, as the BIOS formats it.
	std::string FormattedSuperblock()
	{
		std::string raw(FolderMemoryCard::BlockSize, '\xff');
		superblock sb;
		std::memset(&sb, 0xFF, sizeof(sb));
		std::memcpy(sb.magic, "Sony PS2 Memory Card Format ", sizeof(sb.magic));
		std::memset(sb.version, 0, sizeof(sb.version));
		std::memcpy(sb.version, "1.2.0.0", 7);
		sb.page_len = 512;
		sb.pages_per_cluster = 2;
		sb.pages_per_block = 16;
		sb.unused = 0xFF00;
		sb.clusters_per_card = 8192;
		sb.alloc_offset = 41;
		sb.alloc_end = 8135;
		sb.rootdir_cluster = 0;
		sb.backup_block1 = 1023;
		sb.backup_block2 = 1022;
		sb.padding0x48 = 0;
		std::memset(sb.ifc_list, 0, sizeof(sb.ifc_list));
		sb.ifc_list[0] = 8;
		sb.card_type = 2;
		sb.card_flags = 0x52;
		std::memcpy(raw.data(), &sb, sizeof(sb));
		return raw;
	}

	std::string PageString(const u8* page) { return std::string(reinterpret_cast<const char*>(page), FolderMemoryCard::PageSize); }

#ifndef _WIN32
	// While one of these lives, no file can be written: a write to it fails as it does on a full disk.
	class NoFileCanGrow
	{
	public:
		NoFileCanGrow()
		{
			m_handler = std::signal(SIGXFSZ, SIG_IGN);
			EXPECT_EQ(getrlimit(RLIMIT_FSIZE, &m_limit), 0);
			rlimit none = m_limit;
			none.rlim_cur = 0;
			EXPECT_EQ(setrlimit(RLIMIT_FSIZE, &none), 0);
		}
		~NoFileCanGrow()
		{
			EXPECT_EQ(setrlimit(RLIMIT_FSIZE, &m_limit), 0);
			std::signal(SIGXFSZ, m_handler);
		}

	private:
		rlimit m_limit;
		void (*m_handler)(int);
	};
#endif

	constexpr const char* SAVE_DIR = "BESLES-00001";
	constexpr u32 FILE_SIZE = FolderMemoryCard::ClusterSize; // one cluster

	// Exposes the card's internals so a test can play the console's card driver.
	class TestCard : public FolderMemoryCard
	{
	public:
		void OpenAt(const fs::path& folder)
		{
			Pcsx2Config::McdOptions options;
			options.Enabled = true;
			options.Type = MemoryCardType::Folder;
			Open(folder.string(), options, 0, false, "");
			ASSERT_TRUE(IsPresent());
			ASSERT_TRUE(IsFormatted());
		}

		// The flush the card makes by itself once it has been idle.
		void RegularFlush() { Flush(); }

		u32 DataPage(u32 cluster, u32 page) const { return (cluster + m_superBlock.data.alloc_offset) * 2 + page; }
		u32 BlockOfDataCluster(u32 cluster) const { return (cluster + m_superBlock.data.alloc_offset) / 8; }
		bool IsPageCached(u32 absPage) const { return m_cache.find(absPage) != m_cache.end(); }

		void ReadPage(u32 absPage, u8* out) { Read(out, absPage * PageSizeRaw, PageSize); }
		void WritePage(u32 absPage, const u8* in) { Save(in, absPage * PageSizeRaw, PageSize); }
		void FillPage(u32 absPage, u8 value)
		{
			u8 page[PageSize];
			std::memset(page, value, sizeof(page));
			WritePage(absPage, page);
		}
		void FillCluster(u32 cluster, u8 value)
		{
			FillPage(DataPage(cluster, 0), value);
			FillPage(DataPage(cluster, 1), value);
		}

		void SetFat(u32 cluster, u32 value)
		{
			const u32 fatCluster = m_indirectFat.data[0][cluster / (ClusterSize / 4)];
			const u32 absPage = fatCluster * 2 + (cluster % (ClusterSize / 4)) / (PageSize / 4);
			u8 page[PageSize];
			ReadPage(absPage, page);
			std::memcpy(page + (cluster % (PageSize / 4)) * 4, &value, sizeof(value));
			WritePage(absPage, page);
		}

		MemoryCardFileEntry ReadEntry(u32 cluster, u32 index)
		{
			MemoryCardFileEntry entry;
			ReadPage(DataPage(cluster, index), entry.entry.raw);
			return entry;
		}

		void WriteEntry(u32 cluster, u32 index, const MemoryCardFileEntry& entry) { WritePage(DataPage(cluster, index), entry.entry.raw); }

		u32 FreeDataCluster() const { return GetFreeDataCluster(); }
		u32 NextCluster(u32 cluster) const { return m_fat.data[0][0][cluster] & NextDataClusterMask; }
		// Closes the host files the card keeps open, so the next access opens them again.
		void CloseHostFiles() { m_lastAccessedFile.CloseAll(); }
		size_t ReportedFailures() const { return m_lastAccessedFile.GetReportedFailureCount(); }
	};

	// A card with one save directory holding one file, a.bin, of 0x11 bytes.
	// Layout after indexing: root entries in data clusters 0 and 1, the save directory's
	// "." and ".." in cluster 2, a.bin's entry in cluster 3 slot 0, a.bin's data from cluster 4.
	class FolderCardTest : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			m_card_dir = m_temp.Path() / "Mcd001.ps2";
			WriteHostFile(m_card_dir / "_pcsx2_superblock", FormattedSuperblock());
			WriteHostFile(m_card_dir / SAVE_DIR / "a.bin", std::string(m_file_size, '\x11'));
			Reopen();
		}

		void TearDown() override { m_card.Close(); }

		void Reopen()
		{
			m_card.Close();
			m_card.OpenAt(m_card_dir);
			// The layout the comment above describes.
			ASSERT_EQ(m_card.NextCluster(0), 1u);
			ASSERT_EQ(m_card.ReadEntry(1, 0).entry.data.cluster, kDirCluster);
			ASSERT_EQ(m_card.NextCluster(kDirCluster), kDirEntryCluster);
			ASSERT_EQ(m_card.ReadEntry(kDirEntryCluster, 0).entry.data.cluster, kFileCluster);
		}

		fs::path SaveDir() const { return m_card_dir / SAVE_DIR; }

		// Sets the save directory's file count, in the root's entry for it and in its own "." entry.
		void SetDirLength(u32 length)
		{
			MemoryCardFileEntry dir = m_card.ReadEntry(1, 0);
			dir.entry.data.length = length;
			m_card.WriteEntry(1, 0, dir);
			MemoryCardFileEntry dot = m_card.ReadEntry(kDirCluster, 0);
			dot.entry.data.length = length;
			m_card.WriteEntry(kDirCluster, 0, dot);
		}

		MemoryCardFileEntry FileEntry(const char* name, u32 cluster, u32 length)
		{
			MemoryCardFileEntry entry = m_card.ReadEntry(kDirEntryCluster, 0); // a.bin's, for its times
			entry.entry.data.mode = MemoryCardFileEntry::DefaultFileMode;
			std::memset(entry.entry.data.name, 0, sizeof(entry.entry.data.name));
			std::strncpy(reinterpret_cast<char*>(entry.entry.data.name), name, sizeof(entry.entry.data.name) - 1);
			entry.entry.data.cluster = cluster;
			entry.entry.data.length = length;
			return entry;
		}

		static constexpr u32 kDirCluster = 2;
		static constexpr u32 kDirEntryCluster = 3;
		static constexpr u32 kFileCluster = 4;
		static constexpr u32 kUsedLast = FolderMemoryCard::LastDataCluster | FolderMemoryCard::DataClusterInUseMask;

		u32 m_file_size = FILE_SIZE;
		ScopedTempDir m_temp;
		fs::path m_card_dir;
		TestCard m_card;
	};
} // namespace

TEST_F(FolderCardTest, ImportsCompactAndRawCards)
{
	for (const u32 stride : {512u, 528u})
	{
		const u32 size = FolderMemoryCard::TotalPages * stride;
		std::vector<u8> source(size, 0xff);
		for (u32 page = 0; page < FolderMemoryCard::TotalPages; page++)
			m_card.ReadPage(page, source.data() + page * stride);

		const fs::path dest = m_temp.Path() / std::to_string(stride);
		TestCard imported;
		imported.Open(dest.string(), {"", true, MemoryCardType::Folder}, 0, false, "", true);
		ASSERT_TRUE(FileMcd_CopyToFolder(imported, source, [](u32) {}));
		imported.Close();
		EXPECT_FALSE(fs::exists(dest));

		imported.Open(dest.string(), {"", true, MemoryCardType::Folder}, 0, false, "");
		ASSERT_TRUE(imported.IsPresent());
		u32 copied = 0;
		ASSERT_TRUE(FileMcd_CopyToFolder(imported, source, [&](u32 n) { copied = n; }));
		EXPECT_EQ(copied, size);
		imported.Close();
		EXPECT_EQ(ReadHostFile(dest / SAVE_DIR / "a.bin"), std::string(FILE_SIZE, '\x11'));
	}
}

TEST_F(FolderCardTest, RejectsImportDuringABlockRewrite)
{
	std::vector<u8> source(FolderMemoryCard::TotalSizeRaw, 0xff);
	for (u32 page = 0; page < FolderMemoryCard::TotalPages; page++)
		m_card.ReadPage(page, source.data() + page * FolderMemoryCard::PageSizeRaw);

	const u32 block = m_card.BlockOfDataCluster(kFileCluster);
	constexpr u32 backup2 = 1022;
	std::memcpy(source.data() + backup2 * FolderMemoryCard::BlockSizeRaw, &block, sizeof(block));

	const fs::path dest = m_temp.Path() / "interrupted";
	TestCard imported;
	for (const bool simulate : {true, false})
	{
		imported.Open(dest.string(), {"", true, MemoryCardType::Folder}, 0, false, "", simulate);
		ASSERT_TRUE(imported.IsPresent());
		EXPECT_FALSE(FileMcd_CopyToFolder(imported, source, [](u32) {})) << "simulate = " << simulate;
		imported.Close(false);
		if (simulate)
			EXPECT_FALSE(fs::exists(dest));
	}
}

TEST_F(FolderCardTest, RejectsPartialImportBeforeWriting)
{
	const std::vector<u8> source(2 * 528 - 1);
	EXPECT_FALSE(FileMcd_CopyToFolder(m_card, source, [](u32) {}));
	EXPECT_FALSE(m_card.IsPageCached(0));
	m_card.Close(false);
}

// A new file's data written before the FAT and directory entry that place it, with a flush in
// between, reaches the host file once the entry is written.
TEST_F(FolderCardTest, DataWrittenBeforeItsFileEntrySurvivesAFlush)
{
	const u32 cluster = m_card.FreeDataCluster();
	ASSERT_EQ(cluster, 5u);
	m_card.FillCluster(cluster, 0x5A);

	m_card.FlushNow();

	m_card.SetFat(cluster, kUsedLast);
	m_card.WriteEntry(kDirEntryCluster, 1, FileEntry("b.bin", cluster, FILE_SIZE));
	SetDirLength(4);
	m_card.FlushNow();
	m_card.Close();

	EXPECT_EQ(ReadHostFile(SaveDir() / "b.bin"), std::string(FILE_SIZE, '\x5A'));
}

// A file entry that already names its cluster but not yet its length: the data flushed before the
// length arrives is kept and written once it does.
TEST_F(FolderCardTest, DataPastTheFileLengthSurvivesAFlush)
{
	const u32 cluster = m_card.FreeDataCluster();
	m_card.SetFat(cluster, kUsedLast);
	m_card.WriteEntry(kDirEntryCluster, 1, FileEntry("b.bin", cluster, 0));
	SetDirLength(4);
	m_card.FillCluster(cluster, 0x5A);

	m_card.FlushNow();

	m_card.WriteEntry(kDirEntryCluster, 1, FileEntry("b.bin", cluster, FILE_SIZE));
	m_card.FlushNow();
	m_card.Close();

	EXPECT_EQ(ReadHostFile(SaveDir() / "b.bin"), std::string(FILE_SIZE, '\x5A'));
}

// An unplaced page that holds what the card reads without it, such as an erased page of a free
// cluster, is dropped by the flush; one that holds data is kept.
TEST_F(FolderCardTest, UnplacedPageIsDroppedOnlyWhenTheCardReadsTheSameBytes)
{
	const u32 cluster = m_card.FreeDataCluster();
	m_card.FillPage(m_card.DataPage(cluster, 0), 0xFF);
	m_card.FillPage(m_card.DataPage(cluster, 1), 0x5A);

	m_card.FlushNow();

	EXPECT_FALSE(m_card.IsPageCached(m_card.DataPage(cluster, 0)));
	EXPECT_TRUE(m_card.IsPageCached(m_card.DataPage(cluster, 1)));
}

// A flush with nothing written since the last one does nothing, even with a page still waiting
// for a place: the directory index it would rewrite is left alone.
TEST_F(FolderCardTest, FlushWithNothingWrittenSinceTheLastOneDoesNothing)
{
	m_card.FillCluster(m_card.FreeDataCluster(), 0x5A);
	m_card.FlushNow();
	ASSERT_TRUE(fs::exists(SaveDir() / "_pcsx2_index"));
	fs::remove(SaveDir() / "_pcsx2_index");

	m_card.FlushNow();

	EXPECT_FALSE(fs::exists(SaveDir() / "_pcsx2_index"));
}

// A deleted file's cluster reused by a new file whose entry is not written yet: the data must not
// go to the deleted file's name, and must reach the new file.
TEST_F(FolderCardTest, ReusedClusterOfADeletedFileGoesToTheNewFile)
{
	MemoryCardFileEntry a = m_card.ReadEntry(kDirEntryCluster, 0);
	a.entry.data.mode &= ~MemoryCardFileEntry::Mode_Used;
	m_card.WriteEntry(kDirEntryCluster, 0, a);
	m_card.SetFat(kFileCluster, FolderMemoryCard::LastDataCluster);
	m_card.RegularFlush();
	ASSERT_FALSE(fs::exists(SaveDir() / "a.bin"));

	ASSERT_EQ(m_card.FreeDataCluster(), kFileCluster);
	m_card.SetFat(kFileCluster, kUsedLast);
	m_card.FillCluster(kFileCluster, 0xC3);
	m_card.RegularFlush();

	m_card.WriteEntry(kDirEntryCluster, 1, FileEntry("c.bin", kFileCluster, FILE_SIZE));
	SetDirLength(4);
	m_card.RegularFlush();
	m_card.Close();

	EXPECT_FALSE(fs::exists(SaveDir() / "a.bin"));
	EXPECT_EQ(ReadHostFile(SaveDir() / "c.bin"), std::string(FILE_SIZE, '\xC3'));
}

// A FAT chain that loops back on itself: a flush walks no further than the file's length, so it
// finishes, and the file's data lands where its length puts it.
TEST_F(FolderCardTest, LoopingFatChainEndsAtTheFileLength)
{
	const u32 first = m_card.FreeDataCluster();
	const u32 second = first + 1;
	m_card.SetFat(first, second | FolderMemoryCard::DataClusterInUseMask);
	m_card.SetFat(second, first | FolderMemoryCard::DataClusterInUseMask);
	m_card.WriteEntry(kDirEntryCluster, 1, FileEntry("b.bin", first, 2 * FILE_SIZE));
	SetDirLength(4);
	m_card.FillCluster(first, 0x5A);
	m_card.FillCluster(second, 0xA5);

	m_card.RegularFlush();
	m_card.Close();

	EXPECT_EQ(ReadHostFile(SaveDir() / "b.bin"), std::string(FILE_SIZE, '\x5A') + std::string(FILE_SIZE, '\xA5'));
}

// A save of two clusters.
class TwoClusterFolderCardTest : public FolderCardTest
{
protected:
	TwoClusterFolderCardTest() { m_file_size = 2 * FILE_SIZE; }
};

// While a flush cannot place a live file's cluster (here the FAT link to it briefly ends the
// chain), a write of part of a page there still starts from the file's bytes, not from 0xFF.
TEST_F(TwoClusterFolderCardTest, PartialWriteToAClusterTheFlushCouldNotPlaceKeepsTheFilesBytes)
{
	const u32 second = m_card.NextCluster(kFileCluster);
	const u32 last = FolderMemoryCard::LastDataCluster;
	ASSERT_NE(second, last);
	m_card.SetFat(kFileCluster, kUsedLast);
	m_card.RegularFlush();

	const u8 patch[16] = {0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99};
	m_card.Save(patch, m_card.DataPage(second, 0) * FolderMemoryCard::PageSizeRaw, sizeof(patch));
	m_card.SetFat(kFileCluster, second | FolderMemoryCard::DataClusterInUseMask);
	m_card.RegularFlush();
	m_card.Close();

	std::string expected(2 * FILE_SIZE, '\x11');
	expected.replace(FILE_SIZE, sizeof(patch), sizeof(patch), '\x99');
	EXPECT_EQ(ReadHostFile(SaveDir() / "a.bin"), expected);
}

// A save directory of six one-cluster files, f0.bin to f5.bin, each filled with its own byte. Its
// entries fill data clusters 3, 6 and 9, so the last of them lies in a different erase block from
// the root directory's.
class SixFileFolderCardTest : public FolderCardTest
{
protected:
	static constexpr int kFiles = 6;

	void SetUp() override
	{
		m_card_dir = m_temp.Path() / "Mcd001.ps2";
		WriteHostFile(m_card_dir / "_pcsx2_superblock", FormattedSuperblock());
		for (int i = 0; i < kFiles; ++i)
			WriteHostFile(SaveDir() / FileName(i), std::string(FILE_SIZE, FileByte(i)));
		m_card.OpenAt(m_card_dir);
	}

	static std::string FileName(int i) { return "f" + std::to_string(i) + ".bin"; }
	static char FileByte(int i) { return static_cast<char>(0x20 + i); }

	void ExpectEveryFileOnTheHost()
	{
		for (int i = 0; i < kFiles; ++i)
		{
			EXPECT_EQ(ReadHostFile(SaveDir() / FileName(i)), std::string(FILE_SIZE, FileByte(i))) << FileName(i);
			EXPECT_FALSE(fs::exists(SaveDir() / ("_pcsx2_deleted_" + FileName(i)))) << FileName(i);
		}
	}
};

// The console rewrites a block by copying it to backup block 1, writing the block's number into
// backup block 2, erasing it and writing it again, then erasing backup block 2. A pause flush while
// the block holding some of a directory's entries reads erased must neither delete those files nor
// write the erased data into the others.
TEST_F(SixFileFolderCardTest, PauseFlushDuringABlockRewriteKeepsTheFiles)
{
	constexpr u32 pagesPerBlock = FolderMemoryCard::BlockSize / FolderMemoryCard::PageSize;
	const u32 last = FolderMemoryCard::LastDataCluster;
	u32 entryCluster = kDirCluster;
	while (m_card.NextCluster(entryCluster) != last)
		entryCluster = m_card.NextCluster(entryCluster);
	const u32 block = m_card.BlockOfDataCluster(entryCluster);
	ASSERT_NE(block, m_card.BlockOfDataCluster(0));
	const u32 backup1 = 1023;
	const u32 backup2 = 1022;

	std::vector<std::vector<u8>> saved(pagesPerBlock, std::vector<u8>(FolderMemoryCard::PageSize));
	for (u32 i = 0; i < pagesPerBlock; ++i)
	{
		m_card.ReadPage(block * pagesPerBlock + i, saved[i].data());
		m_card.WritePage(backup1 * pagesPerBlock + i, saved[i].data());
	}
	u8 marker[FolderMemoryCard::PageSize];
	std::memset(marker, 0xFF, sizeof(marker));
	std::memcpy(marker, &block, sizeof(block));
	m_card.WritePage(backup2 * pagesPerBlock, marker);
	m_card.EraseBlock(block * FolderMemoryCard::BlockSizeRaw);

	// What the host holds if the app is killed here.
	m_card.FlushNow();
	ExpectEveryFileOnTheHost();

	for (u32 i = 0; i < pagesPerBlock; ++i)
		m_card.WritePage(block * pagesPerBlock + i, saved[i].data());
	m_card.EraseBlock(backup2 * FolderMemoryCard::BlockSizeRaw);
	m_card.FlushNow();
	m_card.Close();

	ExpectEveryFileOnTheHost();
}

// Save files the host has under names the card would not give them, as an import writes them: GTA III's end in dots.
class HostNamedFilesTest : public FolderCardTest
{
protected:
	static constexpr const char* NAME = "1 'S.A.M.'...";
	static constexpr const char* HOST_NAME = "1 'S.A.M.'___";

	// Mounts the card anew and reads each file in the save directory as the console does.
	std::vector<std::pair<std::string, std::string>> FilesOnTheCard()
	{
		m_card.Close();
		m_card.OpenAt(m_card_dir);
		std::vector<std::pair<std::string, std::string>> files;
		const MemoryCardFileEntry dir = m_card.ReadEntry(1, 0);
		u32 cluster = dir.entry.data.cluster;
		for (u32 i = 0; i < dir.entry.data.length; i++)
		{
			if (i != 0 && i % 2 == 0)
				cluster = m_card.NextCluster(cluster);
			const MemoryCardFileEntry entry = m_card.ReadEntry(cluster, i % 2);
			if (!entry.IsFile())
				continue;
			std::string content;
			for (u32 at = entry.entry.data.cluster; content.size() < entry.entry.data.length; at = m_card.NextCluster(at))
			{
				u8 page[FolderMemoryCard::PageSize];
				for (u32 half : {0u, 1u})
				{
					m_card.ReadPage(m_card.DataPage(at, half), page);
					content += PageString(page);
				}
			}
			content.resize(entry.entry.data.length);
			files.emplace_back(reinterpret_cast<const char*>(entry.entry.data.name), std::move(content));
		}
		std::sort(files.begin(), files.end());
		return files;
	}

	const std::string m_imported = std::string(3000, '\x22');
	const std::pair<std::string, std::string> m_other{"a.bin", std::string(FILE_SIZE, '\x11')};
};

TEST_F(HostNamedFilesTest, AreReadUnderTheirOwnNames)
{
	WriteHostFile(SaveDir() / NAME, m_imported);
	const decltype(FilesOnTheCard()) expected{{NAME, m_imported}, m_other};
	EXPECT_EQ(FilesOnTheCard(), expected);
	EXPECT_EQ(FilesOnTheCard(), expected) << "the second time";
	EXPECT_EQ(ReadHostFile(SaveDir() / HOST_NAME), m_imported);
	EXPECT_FALSE(fs::exists(SaveDir() / NAME));
}

// The empty file an older version made when it opened such a card does not hide the save.
TEST_F(HostNamedFilesTest, TakeThePlaceOfAnEmptyFile)
{
	WriteHostFile(SaveDir() / NAME, m_imported);
	WriteHostFile(SaveDir() / HOST_NAME, "");
	const decltype(FilesOnTheCard()) expected{{NAME, m_imported}, m_other};
	EXPECT_EQ(FilesOnTheCard(), expected);
}

// What a game has saved there since is newer. The imported file stays on the host.
TEST_F(HostNamedFilesTest, DoNotReplaceWhatAGameSaved)
{
	WriteHostFile(SaveDir() / HOST_NAME, std::string(2000, '\x33'));
	WriteHostFile(SaveDir() / NAME, m_imported);
	const decltype(FilesOnTheCard()) expected{{HOST_NAME, std::string(2000, '\x33')}, m_other};
	EXPECT_EQ(FilesOnTheCard(), expected);
	EXPECT_EQ(ReadHostFile(SaveDir() / NAME), m_imported);
}

// A save file the host lets us read but not write.
class ReadOnlyFolderCardTest : public FolderCardTest
{
protected:
	void SetUp() override
	{
		FolderCardTest::SetUp();
		m_card.Close();
		const fs::path file = SaveDir() / "a.bin";
		fs::permissions(file, fs::perms::owner_read | fs::perms::group_read | fs::perms::others_read, fs::perm_options::replace);
		if (std::FILE* fp = std::fopen(file.string().c_str(), "r+b"))
		{
			std::fclose(fp);
			GTEST_SKIP() << "file permissions are not enforced for this user";
		}
		Reopen();
	}
};

// Its real contents are what the card reads.
TEST_F(ReadOnlyFolderCardTest, ReadsItsContents)
{
	u8 page[FolderMemoryCard::PageSize];
	m_card.ReadPage(m_card.DataPage(kFileCluster, 0), page);
	EXPECT_EQ(PageString(page), std::string(sizeof(page), '\x11'));
}

// A write to it is reported once, however often it is tried, and does not reach the host. The
// page written reads back as written; the page not written still reads the file's bytes.
TEST_F(ReadOnlyFolderCardTest, WriteIsReportedOnceAndTheRestStillReads)
{
	m_card.FillPage(m_card.DataPage(kFileCluster, 0), 0x77);
	m_card.RegularFlush();
	m_card.FillPage(m_card.DataPage(kFileCluster, 0), 0x78);
	m_card.RegularFlush();

	EXPECT_EQ(m_card.ReportedFailures(), 1u);
	u8 page[FolderMemoryCard::PageSize];
	m_card.ReadPage(m_card.DataPage(kFileCluster, 0), page);
	EXPECT_EQ(PageString(page), std::string(sizeof(page), '\x78'));
	m_card.ReadPage(m_card.DataPage(kFileCluster, 1), page);
	EXPECT_EQ(PageString(page), std::string(sizeof(page), '\x11'));
	EXPECT_EQ(ReadHostFile(SaveDir() / "a.bin"), std::string(FILE_SIZE, '\x11'));
}

// A save file that cannot be opened at all is reported once and not tried again on every page; the
// next flush clears that, so a file that has become readable is read.
TEST_F(FolderCardTest, FailedOpenIsReportedOnceAndRetriedAfterTheNextFlush)
{
	const fs::path file = SaveDir() / "a.bin";
	m_card.CloseHostFiles();
	fs::permissions(file, fs::perms::none, fs::perm_options::replace);
	if (std::FILE* fp = std::fopen(file.string().c_str(), "rb"))
	{
		std::fclose(fp);
		GTEST_SKIP() << "file permissions are not enforced for this user";
	}

	u8 page[FolderMemoryCard::PageSize];
	m_card.ReadPage(m_card.DataPage(kFileCluster, 0), page);
	EXPECT_EQ(PageString(page), std::string(sizeof(page), '\xFF'));

	fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace);
	m_card.ReadPage(m_card.DataPage(kFileCluster, 1), page);
	EXPECT_EQ(PageString(page), std::string(sizeof(page), '\xFF'));
	EXPECT_EQ(m_card.ReportedFailures(), 1u);

	m_card.FillPage(m_card.DataPage(m_card.FreeDataCluster(), 0), 0x5A);
	m_card.RegularFlush();
	m_card.ReadPage(m_card.DataPage(kFileCluster, 1), page);
	EXPECT_EQ(PageString(page), std::string(sizeof(page), '\x11'));
}

#ifndef _WIN32
// A write the disk refuses stays in the card's memory and goes out with a later flush.
TEST_F(FolderCardTest, AWriteTheDiskRefusesIsKeptAndWrittenLater)
{
	const u32 page = m_card.DataPage(kFileCluster, 0);
	m_card.FillPage(page, 0x77);
	{
		const NoFileCanGrow full;
		m_card.RegularFlush();
	}
	EXPECT_EQ(m_card.ReportedFailures(), 1u);
	u8 read[FolderMemoryCard::PageSize];
	m_card.ReadPage(page, read);
	EXPECT_EQ(PageString(read), std::string(sizeof(read), '\x77'));

	m_card.FillPage(m_card.DataPage(kFileCluster, 1), 0x78);
	m_card.RegularFlush();
	EXPECT_EQ(ReadHostFile(SaveDir() / "a.bin"), std::string(FolderMemoryCard::PageSize, '\x77') + std::string(FolderMemoryCard::PageSize, '\x78'));
}
#endif

class FileCardConversion : public testing::Test
{
protected:
	ScopedTempDir dir;
	const fs::path card = dir.Path() / "card.bin";
	const fs::path raw = dir.Path() / "card.binx";
	const fs::path backups = dir.Path() / "data" / "memcard-backups";
	decltype(EmuConfig.Mcd) slots{};
	std::string previousDirectory;
	std::string previousDataRoot;

	void SetUp() override
	{
		std::swap(slots, EmuConfig.Mcd);
		previousDirectory = std::exchange(EmuFolders::MemoryCards, dir.Path().string());
		previousDataRoot = std::exchange(EmuFolders::DataRoot, (dir.Path() / "data").string());
		fs::create_directories(dir.Path() / "data");
		EmuConfig.Mcd[0] = {"card.bin", true, MemoryCardType::File};
	}

	void TearDown() override
	{
#ifdef __linux__
		s_next_flock = nullptr;
		s_next_close = nullptr;
		s_next_unlink = nullptr;
#endif
		FileMcd_EmuClose();
		EmuFolders::MemoryCards = previousDirectory;
		EmuFolders::DataRoot = previousDataRoot;
		std::swap(slots, EmuConfig.Mcd);
	}

	// Leaves the files a killed session leaves: the card as it was, an hour old, and the raw card
	// with `value` saved over the first page.
	void SaveThenKill(char value)
	{
		const std::string before = ReadHostFile(card);
		FileMcd_EmuOpen();
		ASSERT_TRUE(FileMcd_IsPresent(0, 0));
		const std::string page(512, value);
		ASSERT_TRUE(FileMcd_Save(0, 0, reinterpret_cast<const u8*>(page.data()), 0, 512));
		const std::string left = ReadHostFile(raw);
		FileMcd_EmuClose();
		WriteHostFile(card, before);
		WriteHostFile(raw, left);
		SetAgeInHours(card, 1);
	}

	static void SetAgeInHours(const fs::path& path, int hours)
	{
		fs::last_write_time(path, fs::file_time_type::clock::now() - std::chrono::hours(hours));
	}

	static std::string FirstPageOfTheMountedCard()
	{
		u8 page[512] = {};
		EXPECT_TRUE(FileMcd_Read(0, 0, page, 0, sizeof(page)));
		return PageString(page);
	}

	// The contents of the raw cards that were moved out of the way, in the order that happened.
	std::vector<std::string> KeptAside() const
	{
		std::vector<std::string> contents;
		for (int n = 1; fs::exists(dir.Path() / ("card.bin.leftover" + std::to_string(n) + ".ps2")); n++)
			contents.push_back(ReadHostFile(dir.Path() / ("card.bin.leftover" + std::to_string(n) + ".ps2")));
		return contents;
	}

	std::vector<MemcardBackup::Snapshot> Backups() const
	{
		return MemcardBackup::Store(dir.Path().string(), backups.string()).List("card.bin");
	}
};

#ifdef __linux__
TEST_F(FileCardConversion, SlotsCannotMountTheSameCard)
{
	// New custom cards can still be created, but only by one slot.
	EmuConfig.Mcd[1] = EmuConfig.Mcd[0];
	FileMcd_SetType();
	EXPECT_EQ(EmuConfig.Mcd[0].Type, MemoryCardType::File);
	EXPECT_EQ(EmuConfig.Mcd[1].Type, MemoryCardType::Empty);

	WriteHostFile(card, "save");
	fs::create_hard_link(card, dir.Path() / "alias.bin");
	EmuConfig.Mcd[1].Filename = "alias.bin";
	FileMcd_SetType();
	EXPECT_EQ(EmuConfig.Mcd[1].Type, MemoryCardType::Empty);

	EmuConfig.Mcd[0].Enabled = false;
	FileMcd_SetType();
	EXPECT_EQ(EmuConfig.Mcd[1].Type, MemoryCardType::File);

	EmuConfig.Mcd[0] = {"data", true, MemoryCardType::Folder};
	fs::create_directory_symlink(dir.Path() / "data", dir.Path() / "linked");
	EmuConfig.Mcd[1].Filename = "linked";
	FileMcd_SetType();
	EXPECT_EQ(EmuConfig.Mcd[0].Type, MemoryCardType::Folder);
	EXPECT_EQ(EmuConfig.Mcd[1].Type, MemoryCardType::Empty);

	const auto saved_pad = EmuConfig.Pad;
	EmuConfig.Pad.MultitapPort0_Enabled = false;
	EmuConfig.Pad.MultitapPort1_Enabled = true;
	EmuConfig.Mcd[2] = {"card.bin", true, MemoryCardType::File};
	EmuConfig.Mcd[5] = {"alias.bin", true, MemoryCardType::File};
	FileMcd_SetType();
	EXPECT_EQ(EmuConfig.Mcd[5].Type, MemoryCardType::File);
	EmuConfig.Pad.MultitapPort0_Enabled = true;
	FileMcd_SetType();
	EXPECT_EQ(EmuConfig.Mcd[5].Type, MemoryCardType::Empty);
	EmuConfig.Pad = saved_pad;
}
#endif

TEST_F(FileCardConversion, GeneratesParityAndPreservesBothPages)
{
	std::string data(1024, '\0');
	data[0] = 1;
	data[511] = 1;
	data[1023] = 42;
	WriteHostFile(dir.Path() / "card.bin", data);
	FileMcd_EmuOpen();
	ASSERT_TRUE(FileMcd_IsPresent(0, 0));
	u8 raw[2 * 528];
	ASSERT_TRUE(FileMcd_Read(0, 0, raw, 0, sizeof(raw)));
	// A single low bit in byte i gives column parity 0x70 and seven-bit lines i and ~i.
	const u8 spare[] = {0x70, 0x00, 0x7f, 0x77, 0x7f, 0x7f, 0x77, 0x7f, 0x7f, 0x70, 0x7f, 0x00, 0xff, 0xff, 0xff, 0xff};
	for (size_t i = 0; i < sizeof(spare); i++)
		EXPECT_EQ(raw[512 + i], spare[i]) << i;
	EXPECT_EQ(std::memcmp(raw + 528, data.data() + 512, 512), 0);
	FileMcd_EmuClose();
	EXPECT_EQ(ReadHostFile(dir.Path() / "card.bin"), data);
	EXPECT_FALSE(fs::exists(dir.Path() / "card.binx"));
}

#ifndef _WIN32
TEST_F(FileCardConversion, AWriteTheDiskRefusesIsShownToThePlayer)
{
	static std::string s_shown;
	s_shown.clear();
	WriteHostFile(card, std::string(1024, '\xff'));
	FileMcd_EmuOpen();
	ASSERT_TRUE(FileMcd_IsPresent(0, 0));

	ImGuiManager::SetOSDMessageHook([](std::string_view, std::string_view text, float) { s_shown.append(text).append("\n"); });
	const std::string page(512, 'S');
	s32 saved;
	{
		const NoFileCanGrow full;
		saved = FileMcd_Save(0, 0, reinterpret_cast<const u8*>(page.data()), 0, 512);
	}
	ImGuiManager::SetOSDMessageHook(nullptr);

	EXPECT_EQ(saved, 0);
	EXPECT_NE(s_shown.find("could not be written"), std::string::npos) << s_shown;
}
#endif

TEST_F(FileCardConversion, SavesOfAKilledSessionComeBack)
{
	const std::string before(1024, '\xff');
	const std::string saved = std::string(512, 'S') + std::string(512, '\xff');
	WriteHostFile(card, before);
	SaveThenKill('S');

	FileMcd_EmuOpen();
	ASSERT_TRUE(FileMcd_IsPresent(0, 0));
	EXPECT_EQ(FirstPageOfTheMountedCard(), std::string(512, 'S'));
	EXPECT_EQ(ReadHostFile(card), saved);
	FileMcd_EmuClose();
	EXPECT_EQ(ReadHostFile(card), saved);
	EXPECT_FALSE(fs::exists(raw));
	EXPECT_TRUE(KeptAside().empty());

	// The card it replaced can be put back.
	const auto kept = Backups();
	ASSERT_EQ(kept.size(), 1u);
	EXPECT_TRUE(MemcardBackup::Store(dir.Path().string(), backups.string()).Restore(kept[0]).ok);
	EXPECT_EQ(ReadHostFile(card), before);
}

// Soul Calibur II's Conquest card has a header of its own, and the game can leave the raw card without one.
TEST_F(FileCardConversion, ADamagedRawCardDoesNotReplaceAConquestCard)
{
	std::string conquest = "Memory Card for SoulCalibur";
	conquest.resize(1024, '\xff');
	WriteHostFile(card, conquest);
	EXPECT_TRUE(FileMcd_IsMemoryCardFormatted(card.string()));
	SaveThenKill('S');

	FileMcd_EmuOpen();
	ASSERT_TRUE(FileMcd_IsPresent(0, 0));
	FileMcd_EmuClose();
	EXPECT_EQ(ReadHostFile(card), conquest);
}

TEST_F(FileCardConversion, SavesOfAKilledSessionComeBackOnAConquestCard)
{
	std::string conquest = "Memory Card for SoulCalibur";
	conquest.resize(1024, '\xff');
	WriteHostFile(card, conquest);
	FileMcd_EmuOpen();
	ASSERT_TRUE(FileMcd_IsPresent(0, 0));
	const std::string page(512, 'S');
	ASSERT_TRUE(FileMcd_Save(0, 0, reinterpret_cast<const u8*>(page.data()), 528, 512));
	const std::string left = ReadHostFile(raw);
	FileMcd_EmuClose();
	const std::string saved = ReadHostFile(card);
	ASSERT_NE(saved, conquest);
	WriteHostFile(card, conquest);
	WriteHostFile(raw, left);
	SetAgeInHours(card, 1);

	FileMcd_EmuOpen();
	ASSERT_TRUE(FileMcd_IsPresent(0, 0));
	FileMcd_EmuClose();
	EXPECT_EQ(ReadHostFile(card), saved);
}

TEST_F(FileCardConversion, SessionsKilledOneAfterTheOtherLoseNothing)
{
	WriteHostFile(card, std::string(1024, '\xff'));
	for (const char value : {'\x7f', '\x3f', '\x1f'})
	{
		SaveThenKill(value);
		FileMcd_EmuOpen();
		ASSERT_TRUE(FileMcd_IsPresent(0, 0));
		EXPECT_EQ(FirstPageOfTheMountedCard(), std::string(512, value));
		FileMcd_EmuClose();
	}
	EXPECT_EQ(ReadHostFile(card), std::string(512, '\x1f') + std::string(512, '\xff'));
	EXPECT_EQ(Backups().size(), 3u);
}

TEST_F(FileCardConversion, RawCardWithNothingNewIsUsedAsItIs)
{
	const std::string data(1024, 'x');
	WriteHostFile(card, data);
	FileMcd_EmuOpen();
	const std::string whole = ReadHostFile(raw);
	FileMcd_EmuClose();

	// The short ones are what an interrupted expansion leaves.
	for (const size_t size : {size_t(0), size_t(100), size_t(528), size_t(700), whole.size()})
	{
		WriteHostFile(raw, whole.substr(0, size));
		SetAgeInHours(raw, 1);
		FileMcd_EmuOpen();
		EXPECT_TRUE(FileMcd_IsPresent(0, 0)) << size;
		EXPECT_EQ(ReadHostFile(raw), whole) << size;
		FileMcd_EmuClose();
		EXPECT_EQ(ReadHostFile(card), data) << size;
		EXPECT_FALSE(fs::exists(raw)) << size;
	}
	EXPECT_TRUE(KeptAside().empty());
	EXPECT_TRUE(Backups().empty());
}

TEST_F(FileCardConversion, RawCardOfAnotherSizeIsKeptAside)
{
	const std::string data(1024, 'x');
	WriteHostFile(card, data);
	const std::vector<std::string> leftovers = {"unsaved data", std::string(3 * 528, 'y'), std::string(2 * 528 - 1, 'z')};
	for (const std::string& leftover : leftovers)
	{
		WriteHostFile(raw, leftover);
		SetAgeInHours(card, 1);
		FileMcd_EmuOpen();
		EXPECT_TRUE(FileMcd_IsPresent(0, 0));
		EXPECT_EQ(FirstPageOfTheMountedCard(), std::string(512, 'x'));
		FileMcd_EmuClose();
		EXPECT_EQ(ReadHostFile(card), data);
	}
	EXPECT_EQ(KeptAside(), leftovers);
}

TEST_F(FileCardConversion, RawCardOlderThanTheCardIsKeptAside)
{
	WriteHostFile(card, std::string(1024, '\xff'));
	SaveThenKill('S');
	const std::string left = ReadHostFile(raw);
	const std::string replacement(1024, 'r');
	WriteHostFile(card, replacement);
	SetAgeInHours(raw, 1);

	FileMcd_EmuOpen();
	ASSERT_TRUE(FileMcd_IsPresent(0, 0));
	EXPECT_EQ(FirstPageOfTheMountedCard(), std::string(512, 'r'));
	FileMcd_EmuClose();
	EXPECT_EQ(ReadHostFile(card), replacement);
	EXPECT_EQ(KeptAside(), std::vector<std::string>{left});
}

TEST_F(FileCardConversion, UnformattedRawCardDoesNotReplaceAFormattedCard)
{
	std::string data(1024, '\xff');
	data.replace(0, 28, "Sony PS2 Memory Card Format ");
	WriteHostFile(card, data);
	const std::string blank(2 * 528, '\0');
	WriteHostFile(raw, blank);
	SetAgeInHours(card, 1);

	FileMcd_EmuOpen();
	EXPECT_TRUE(FileMcd_IsPresent(0, 0));
	FileMcd_EmuClose();
	EXPECT_EQ(ReadHostFile(card), data);
	EXPECT_EQ(KeptAside(), std::vector<std::string>{blank});
}

TEST_F(FileCardConversion, RawCardStaysWhenTheCardItselfCannotBeExpanded)
{
	WriteHostFile(card, std::string(1025, 'x'));
	WriteHostFile(raw, "unsaved data");
	FileMcd_EmuOpen();
	EXPECT_FALSE(FileMcd_IsPresent(0, 0));
	FileMcd_EmuClose();
	EXPECT_EQ(ReadHostFile(raw), "unsaved data");
	EXPECT_EQ(ReadHostFile(card), std::string(1025, 'x'));
}

TEST_F(FileCardConversion, SavesOfAKilledSessionAreUsedEvenIfTheyCannotBeWrittenBack)
{
	const std::string before(1024, '\xff');
	const std::string saved = std::string(512, 'S') + std::string(512, '\xff');
	// First the conversion cannot write, then the backup cannot.
	for (const fs::path& blocked : {fs::path(dir.Path() / "card.bin.part"), backups})
	{
		WriteHostFile(card, before);
		SaveThenKill('S');
		fs::remove_all(backups);
		if (blocked == backups)
			WriteHostFile(blocked, "a file where the folder should be");
		else
			WriteHostFile(blocked / "file", "a folder where the file should be");

		FileMcd_EmuOpen();
		ASSERT_TRUE(FileMcd_IsPresent(0, 0));
		EXPECT_EQ(FirstPageOfTheMountedCard(), std::string(512, 'S'));
		EXPECT_EQ(ReadHostFile(card), before);
		FileMcd_EmuClose();
		EXPECT_EQ(ReadHostFile(card), before);
		EXPECT_TRUE(fs::exists(raw));

		fs::remove_all(blocked);
		FileMcd_EmuOpen();
		ASSERT_TRUE(FileMcd_IsPresent(0, 0));
		EXPECT_EQ(ReadHostFile(card), saved);
		FileMcd_EmuClose();
		EXPECT_EQ(ReadHostFile(card), saved);
		EXPECT_FALSE(fs::exists(raw));
		EXPECT_EQ(Backups().size(), 1u);
	}
	EXPECT_TRUE(KeptAside().empty());
}

TEST_F(FileCardConversion, SameCardInTwoSlotsIsMountedOnce)
{
	WriteHostFile(card, std::string(1024, '\xff'));
	EmuConfig.Mcd[1] = EmuConfig.Mcd[0];
	FileMcd_EmuOpen();
	ASSERT_TRUE(FileMcd_IsPresent(0, 0));
	EXPECT_FALSE(FileMcd_IsPresent(1, 0));
	const std::string page(512, 'S');
	ASSERT_TRUE(FileMcd_Save(0, 0, reinterpret_cast<const u8*>(page.data()), 0, 512));
	FileMcd_EmuClose();
	EXPECT_EQ(ReadHostFile(card), page + std::string(512, '\xff'));
	EXPECT_FALSE(fs::exists(raw));
}

TEST_F(FileCardConversion, RejectsPartialPageWithoutTruncatingSource)
{
	const std::string data(1025, 'x');
	WriteHostFile(dir.Path() / "card.bin", data);
	FileMcd_EmuOpen();
	EXPECT_FALSE(FileMcd_IsPresent(0, 0));
	FileMcd_EmuClose();
	EXPECT_EQ(ReadHostFile(dir.Path() / "card.bin").size(), data.size());
}

TEST_F(FileCardConversion, PreservesBothCardsWhenWritebackCannotStart)
{
	const std::string data(1024, 'x');
	WriteHostFile(card, data);
	FileMcd_EmuOpen();
	ASSERT_TRUE(FileMcd_IsPresent(0, 0));
	WriteHostFile(dir.Path() / "card.bin.part" / "file", "a folder where the file should be");
	FileMcd_EmuClose();
	EXPECT_EQ(ReadHostFile(card), data);
	EXPECT_TRUE(fs::exists(raw));
}

TEST_F(FileCardConversion, UnfinishedWritebackDoesNotStopTheNextOne)
{
	WriteHostFile(card, std::string(1024, '\xff'));
	FileMcd_EmuOpen();
	ASSERT_TRUE(FileMcd_IsPresent(0, 0));
	const std::string page(512, 'S');
	ASSERT_TRUE(FileMcd_Save(0, 0, reinterpret_cast<const u8*>(page.data()), 0, 512));
	WriteHostFile(dir.Path() / "card.bin.part", "half a card");
	FileMcd_EmuClose();
	EXPECT_EQ(ReadHostFile(card), page + std::string(512, '\xff'));
	EXPECT_FALSE(fs::exists(dir.Path() / "card.bin.part"));
	EXPECT_FALSE(fs::exists(raw));
}

#ifndef _WIN32
TEST_F(FileCardConversion, RawCardAnotherEmulatorHasOpenIsLeftAlone)
{
	const std::string before(1024, '\xff');
	WriteHostFile(card, before);
	SaveThenKill('S');
	const std::string left = ReadHostFile(raw);
	std::FILE* const other = std::fopen(raw.c_str(), "r+b");
	ASSERT_NE(other, nullptr);
	ASSERT_EQ(flock(fileno(other), LOCK_EX | LOCK_NB), 0);

	FileMcd_EmuOpen();
	EXPECT_FALSE(FileMcd_IsPresent(0, 0));
	FileMcd_EmuClose();
	EXPECT_EQ(ReadHostFile(card), before);
	EXPECT_EQ(ReadHostFile(raw), left);
	EXPECT_TRUE(KeptAside().empty());

	std::fclose(other);
	FileMcd_EmuOpen();
	EXPECT_TRUE(FileMcd_IsPresent(0, 0));
	EXPECT_EQ(FirstPageOfTheMountedCard(), std::string(512, 'S'));
}

#ifdef __linux__
// An emulator that gets hold of the raw card before it is written back and deleted plays on from it, and what is saved
// there is lost with it.
TEST_F(FileCardConversion, RawCardStaysLockedUntilItIsWrittenBackAndDeleted)
{
	const std::string page(512, 'S');
	std::FILE* other = nullptr;
	std::string card_when_deleted;
	const auto try_to_lock = [&](const char* path) {
		EXPECT_EQ(path, raw.string());
		EXPECT_NE(RealFlock(fileno(other), LOCK_EX | LOCK_NB), 0);
		card_when_deleted = ReadHostFile(card);
		return RealUnlink(path);
	};

	WriteHostFile(card, std::string(1024, '\xff'));
	FileMcd_EmuOpen();
	ASSERT_TRUE(FileMcd_IsPresent(0, 0));
	ASSERT_TRUE(FileMcd_Save(0, 0, reinterpret_cast<const u8*>(page.data()), 0, 512));
	ASSERT_NE(other = std::fopen(raw.c_str(), "r+b"), nullptr);
	s_next_unlink = try_to_lock;
	FileMcd_EmuClose();
	std::fclose(other);
	EXPECT_FALSE(s_next_unlink);
	EXPECT_EQ(card_when_deleted, page + std::string(512, '\xff'));
	EXPECT_FALSE(fs::exists(raw));

	// One that was cut short while it was made is deleted before the next is made.
	WriteHostFile(raw, page);
	ASSERT_NE(other = std::fopen(raw.c_str(), "r+b"), nullptr);
	s_next_unlink = try_to_lock;
	FileMcd_EmuOpen();
	std::fclose(other);
	EXPECT_FALSE(s_next_unlink);
	EXPECT_TRUE(FileMcd_IsPresent(0, 0));
}

// Some network shares do not delete a file that is open.
TEST_F(FileCardConversion, RawCardThatCannotBeDeletedWhileOpenIsDeletedAfter)
{
	WriteHostFile(card, std::string(1024, '\xff'));
	FileMcd_EmuOpen();
	ASSERT_TRUE(FileMcd_IsPresent(0, 0));
	const std::string page(512, 'S');
	ASSERT_TRUE(FileMcd_Save(0, 0, reinterpret_cast<const u8*>(page.data()), 0, 512));
	s_next_unlink = [](const char*) {
		errno = EBUSY;
		return -1;
	};
	FileMcd_EmuClose();
	EXPECT_FALSE(s_next_unlink);
	EXPECT_EQ(ReadHostFile(card), page + std::string(512, '\xff'));
	EXPECT_FALSE(fs::exists(raw));
}

// The emulator that closes the card may delete the raw card, and even make the next one, between the open and the lock
// of this one. The file that is open here then has no name, and what is saved to it is lost.
TEST_F(FileCardConversion, RawCardDeletedBeforeItCouldBeLockedIsNotPlayedFrom)
{
	for (const bool next_one_is_there : {false, true})
	{
		SCOPED_TRACE(next_one_is_there);
		WriteHostFile(card, std::string(1024, '\xff'));
		SaveThenKill('S');
		WriteHostFile(card, std::string(512, 'S') + std::string(512, '\xff')); // written back already
		const std::string next = ReadHostFile(raw);
		s_next_flock = [&](int fd, int operation) {
			fs::remove(raw);
			if (next_one_is_there)
				WriteHostFile(raw, next);
			return RealFlock(fd, operation);
		};
		FileMcd_EmuOpen();
		EXPECT_FALSE(s_next_flock);
		EXPECT_FALSE(FileMcd_IsPresent(0, 0));
		FileMcd_EmuClose();
		EXPECT_EQ(fs::exists(raw), next_one_is_there);
		if (next_one_is_there)
			EXPECT_EQ(ReadHostFile(raw), next);

		// Nothing is in the way of the next try.
		FileMcd_EmuOpen();
		EXPECT_TRUE(FileMcd_IsPresent(0, 0));
		FileMcd_EmuClose();
	}
}

// On an SMB share only the descriptor that holds the lock can read the file. Here the raw card can no longer be opened
// once it is locked, which comes to the same.
TEST_F(FileCardConversion, LockedRawCardIsReadOnlyThroughTheDescriptorThatHoldsTheLock)
{
	WriteHostFile(card, std::string(1024, '\xff'));
	SaveThenKill('S');
	s_next_flock = [&](int fd, int operation) {
		fs::permissions(raw, fs::perms::none);
		return RealFlock(fd, operation);
	};
	FileMcd_EmuOpen();
	EXPECT_FALSE(s_next_flock);
	ASSERT_TRUE(FileMcd_IsPresent(0, 0));
	if (std::FILE* const other = std::fopen(raw.c_str(), "rb"))
	{
		std::fclose(other);
		GTEST_SKIP() << "file permissions are not enforced for this user";
	}
	EXPECT_EQ(ReadHostFile(card), std::string(512, 'S') + std::string(512, '\xff'));

	const std::string page(512, 'C');
	ASSERT_TRUE(FileMcd_Save(0, 0, reinterpret_cast<const u8*>(page.data()), 0, 512));
	FileMcd_EmuClose();
	EXPECT_EQ(ReadHostFile(card), page + std::string(512, '\xff'));
	EXPECT_FALSE(fs::exists(raw));
}

// An SMB share answers EACCES, not EWOULDBLOCK, when another machine holds the lock.
TEST_F(FileCardConversion, RawCardLockedOverTheNetworkIsLeftAlone)
{
	const std::string before(1024, '\xff');
	WriteHostFile(card, before);
	SaveThenKill('S');
	const std::string left = ReadHostFile(raw);
	s_next_flock = [](int, int) {
		errno = EACCES;
		return -1;
	};
	FileMcd_EmuOpen();
	EXPECT_FALSE(s_next_flock);
	EXPECT_FALSE(FileMcd_IsPresent(0, 0));
	FileMcd_EmuClose();
	EXPECT_EQ(ReadHostFile(card), before);
	EXPECT_EQ(ReadHostFile(raw), left);
	EXPECT_TRUE(KeptAside().empty());
}

// A network share may say only on close that a write did not get there. The raw card then stays, and so does the card.
TEST_F(FileCardConversion, RawCardWithAWriteThatFailedLateIsNotWrittenBack)
{
	const std::string before(1024, '\xff');
	WriteHostFile(card, before);
	FileMcd_EmuOpen();
	ASSERT_TRUE(FileMcd_IsPresent(0, 0));
	const std::string page(512, 'S');
	ASSERT_TRUE(FileMcd_Save(0, 0, reinterpret_cast<const u8*>(page.data()), 0, 512));
	s_next_close = [](int) {
		errno = EIO;
		return -1;
	};
	FileMcd_EmuClose();
	EXPECT_FALSE(s_next_close);
	EXPECT_EQ(ReadHostFile(card), before);
	EXPECT_TRUE(fs::exists(raw));
}
#endif

TEST_F(FileCardConversion, WritebackThatStopsHalfWayLosesNothing)
{
	constexpr size_t SIZE = 8 * 1024 * 1024;
	const std::string before(SIZE, '\xff');
	WriteHostFile(card, before);
	SaveThenKill('S');

	// No file can grow past half a card.
	const auto old_handler = std::signal(SIGXFSZ, SIG_IGN);
	rlimit old_limit;
	ASSERT_EQ(getrlimit(RLIMIT_FSIZE, &old_limit), 0);
	rlimit limit = old_limit;
	limit.rlim_cur = SIZE / 2;
	ASSERT_EQ(setrlimit(RLIMIT_FSIZE, &limit), 0);
	FileMcd_EmuOpen();
	EXPECT_EQ(setrlimit(RLIMIT_FSIZE, &old_limit), 0);
	std::signal(SIGXFSZ, old_handler);

	ASSERT_TRUE(FileMcd_IsPresent(0, 0));
	EXPECT_EQ(FirstPageOfTheMountedCard(), std::string(512, 'S'));
	EXPECT_TRUE(ReadHostFile(card) == before);
	EXPECT_FALSE(fs::exists(dir.Path() / "card.bin.part"));
	FileMcd_EmuClose();
	EXPECT_TRUE(ReadHostFile(card) == std::string(512, 'S') + before.substr(512));
	EXPECT_FALSE(fs::exists(raw));
	EXPECT_EQ(Backups().size(), 1u);
}

TEST_F(FileCardConversion, RejectsMissingRawPageWithoutReplacingSource)
{
	const std::string data(3 * 512, 'x');
	WriteHostFile(dir.Path() / "card.bin", data);
	FileMcd_EmuOpen();
	ASSERT_TRUE(FileMcd_IsPresent(0, 0));
	fs::resize_file(dir.Path() / "card.binx", 2 * 528);
	FileMcd_EmuClose();
	EXPECT_EQ(ReadHostFile(dir.Path() / "card.bin"), data);
	EXPECT_TRUE(fs::exists(dir.Path() / "card.binx"));
}

TEST_F(FileCardConversion, RejectsPartialRawPageWithoutReplacingSource)
{
	const std::string data(1536, 'x');
	WriteHostFile(dir.Path() / "card.bin", data);
	FileMcd_EmuOpen();
	ASSERT_TRUE(FileMcd_IsPresent(0, 0));
	fs::resize_file(dir.Path() / "card.binx", 3 * 528 - 1);
	FileMcd_EmuClose();
	EXPECT_EQ(ReadHostFile(dir.Path() / "card.bin").size(), data.size());
	EXPECT_TRUE(fs::exists(dir.Path() / "card.binx"));
}

// A card's file holds each page either with its 16 spare bytes or without them. Its name does not tell which.
class FileCardKind : public FileCardConversion
{
protected:
	static constexpr u32 PAGES = 16384; // of an 8 MB card

	// A card of `pages` pages whose header counts `clusters` clusters. Page n is full of the letter LetterOf(n).
	static std::string Card(bool spare, u32 pages, u32 clusters)
	{
		std::string image;
		image.reserve(pages * 528ull);
		for (u32 n = 0; n < pages; n++)
		{
			std::string page(512, LetterOf(n));
			if (n == 0)
			{
				page = FormattedSuperblock().substr(0, 512);
				std::memcpy(page.data() + offsetof(superblock, clusters_per_card), &clusters, sizeof(clusters));
			}
			if (spare)
			{
				page.resize(528, '\0');
				for (int part = 0; part < 4; part++)
				{
					FolderMemoryCard::CalculateECC(reinterpret_cast<u8*>(&page[512 + part * 3]),
						reinterpret_cast<const u8*>(&page[part * 128]));
				}
			}
			image += page;
		}
		return image;
	}

	static char LetterOf(u32 page) { return static_cast<char>('a' + page % 23); }

	void Insert(const std::string& name, const std::string& contents)
	{
		FileMcd_EmuClose();
		EmuConfig.Mcd[0] = {name, true, MemoryCardType::File};
		WriteHostFile(dir.Path() / name, contents);
		FileMcd_EmuOpen();
	}

	static u32 PagesOfTheMountedCard()
	{
		McdSizeInfo info = {};
		FileMcd_GetSizeInfo(0, 0, &info);
		return info.McdSizeInSectors;
	}

	static std::string DataOfPage(u32 n)
	{
		u8 page[512] = {};
		EXPECT_TRUE(FileMcd_Read(0, 0, page, n * 528, sizeof(page)));
		return PageString(page);
	}
};

TEST_F(FileCardKind, IsToldByTheHeaderAndNotByTheName)
{
	for (const bool spare : {true, false})
	{
		const std::string contents = Card(spare, PAGES, PAGES / 2);
		for (const char* const name : {"card.ps2", "card.mcd", "card.bin", "card.mc2"})
		{
			SCOPED_TRACE(fmt::format("{} {} spare bytes", name, spare ? "with" : "without"));
			Insert(name, contents);
			ASSERT_TRUE(FileMcd_IsPresent(0, 0));
			EXPECT_EQ(PagesOfTheMountedCard(), PAGES);
			for (const u32 page : {2u, 3u, PAGES - 1})
				EXPECT_EQ(DataOfPage(page), std::string(512, LetterOf(page))) << page;

			// What the game writes goes into the same page of the file, and the rest of the file stays.
			const std::string zeros(512, '\0');
			ASSERT_TRUE(FileMcd_Save(0, 0, reinterpret_cast<const u8*>(zeros.data()), 5 * 528, 512));
			FileMcd_EmuClose();
			std::string expected = contents;
			const size_t stride = spare ? 528 : 512;
			expected.replace(5 * stride, 512, zeros);
			std::string after = ReadHostFile(dir.Path() / name);
			ASSERT_EQ(after.size(), expected.size());
			// The card keeps a checksum of what was written at the start of its second page.
			after.replace(stride, 8, 8, '\0');
			expected.replace(stride, 8, 8, '\0');
			EXPECT_TRUE(after == expected);
			EXPECT_FALSE(fs::exists(dir.Path() / (std::string(name) + "x")));
		}
	}
}

// Such cards exist: a game formatted them for the number of pages that the name made of the file's size.
TEST_F(FileCardKind, ACardFormattedForAnotherSizeStaysAsItIs)
{
	std::string contents = Card(true, PAGES, 7936).substr(0, 8 * 1024 * 1024);
	for (const bool damaged : {false, true})
	{
		if (damaged)
			contents[300] ^= 1;
		Insert("card.ps2", contents);
		ASSERT_TRUE(FileMcd_IsPresent(0, 0)) << damaged;
		EXPECT_EQ(PagesOfTheMountedCard(), 15887u);
		EXPECT_EQ(DataOfPage(3), std::string(512, LetterOf(3)));
	}

	for (const u32 clusters : {8448u, 8192u + 1})
	{
		Insert("card.bin", Card(false, 16896, clusters));
		ASSERT_TRUE(FileMcd_IsPresent(0, 0));
		EXPECT_EQ(PagesOfTheMountedCard(), 16896u);
		EXPECT_EQ(DataOfPage(3), std::string(512, LetterOf(3)));
	}

	// Of the header only the name of the format is left, and the size says the same as the name of the file.
	contents = Card(true, PAGES, ~0u);
	contents.replace(512, 16, 16, '\0');
	Insert("card.ps2", contents);
	ASSERT_TRUE(FileMcd_IsPresent(0, 0));
	EXPECT_EQ(PagesOfTheMountedCard(), PAGES);
	EXPECT_EQ(DataOfPage(3), std::string(512, LetterOf(3)));
}

// An 8 MB card with spare bytes that has lost its last 256 KB is as long as one without them. Its ECC tells, also with
// damage in two of the four parts of its first page.
TEST_F(FileCardKind, ACutCardWithSpareBytesIsReadWithThem)
{
	std::string contents = Card(true, PAGES, PAGES / 2).substr(0, PAGES * 512);
	for (const bool damaged : {false, true})
	{
		if (damaged)
		{
			contents[300] ^= 1;
			contents[400] ^= 1;
		}
		for (const char* const name : {"card.ps2", "card.bin"})
		{
			SCOPED_TRACE(fmt::format("{} {}", name, damaged ? "damaged" : "whole"));
			Insert(name, contents);
			ASSERT_TRUE(FileMcd_IsPresent(0, 0));
			EXPECT_EQ(PagesOfTheMountedCard(), 15887u);
			EXPECT_EQ(DataOfPage(3), std::string(512, LetterOf(3)));

			FileMcd_EmuClose();
			std::string after = ReadHostFile(dir.Path() / name);
			after.replace(528, 8, contents, 528, 8); // the checksum of what was written
			EXPECT_TRUE(after == contents);
		}
	}
}

// Without spare bytes the second page stands where the ECC would be. It starts with a checksum of eight bytes, in which any
// of the first parts of an ECC can turn up.
TEST_F(FileCardKind, OnePartThatLooksLikeEccDoesNotMakeSpareBytes)
{
	for (const int part : {0, 1})
	{
		SCOPED_TRACE(part);
		std::string contents = Card(false, PAGES, PAGES / 2);
		FolderMemoryCard::CalculateECC(reinterpret_cast<u8*>(&contents[512 + part * 3]), reinterpret_cast<const u8*>(&contents[part * 128]));
		Insert("card.ps2", contents);
		ASSERT_TRUE(FileMcd_IsPresent(0, 0));
		EXPECT_EQ(PagesOfTheMountedCard(), PAGES);
		EXPECT_EQ(DataOfPage(3), std::string(512, LetterOf(3)));
	}
}

TEST_F(FileCardKind, ACardThatIsNotFormattedGoesByItsName)
{
	constexpr size_t MB = 1024 * 1024;
	const std::pair<const char*, std::pair<size_t, u32>> cards[] = {
		{"card.ps2", {8 * MB, 15887}},
		{"card.ps2", {PAGES * 528, PAGES}},
		{"card.bin", {8 * MB, PAGES}},
		{"card.bin", {PAGES * 528, 16896}},
	};
	for (const auto& [name, card] : cards)
	{
		SCOPED_TRACE(fmt::format("{} {}", name, card.first));
		Insert(name, std::string(card.first, '\xff'));
		ASSERT_TRUE(FileMcd_IsPresent(0, 0));
		EXPECT_EQ(PagesOfTheMountedCard(), card.second);
	}
	Insert("card.mcr", std::string(128 * 1024, '\xff'));
	ASSERT_TRUE(FileMcd_IsPresent(0, 0));
	EXPECT_TRUE(FileMcd_IsPSX(0, 0));
}

// The name says spare bytes. The size fits no number of pages with them, and there is no ECC.
TEST_F(FileCardKind, ACardOfNoKnownKindIsNotUsed)
{
	const std::string contents = Card(false, PAGES + 1, PAGES / 2);
	Insert("card.ps2", contents);
	EXPECT_FALSE(FileMcd_IsPresent(0, 0));
	const std::string page(512, '\0');
	FileMcd_Save(0, 0, reinterpret_cast<const u8*>(page.data()), 5 * 528, 512);
	FileMcd_EraseBlock(0, 0, 0);
	FileMcd_EmuClose();
	EXPECT_TRUE(ReadHostFile(dir.Path() / "card.ps2") == contents);
	EXPECT_FALSE(fs::exists(dir.Path() / "card.ps2x"));
}

// A raw card beside a card that needs none has saves of a session that was cut short, unless it is a plain copy.
TEST_F(FileCardKind, RawCardOfACardWithSpareBytesIsKeptAside)
{
	const std::string contents = Card(true, PAGES, PAGES / 2);
	const std::string saved = Card(true, 16896, 8448);
	WriteHostFile(raw, saved);
	Insert("card.bin", contents);
	ASSERT_TRUE(FileMcd_IsPresent(0, 0));
	EXPECT_EQ(PagesOfTheMountedCard(), PAGES);
	FileMcd_EmuClose();
	EXPECT_FALSE(fs::exists(raw));
	ASSERT_EQ(KeptAside().size(), 1u);
	EXPECT_TRUE(KeptAside()[0] == saved);
	EXPECT_EQ(ReadHostFile(card).size(), contents.size());
}

// The card on the file system of the host application, as in RetroArch: its files are streams with no descriptor.
// Some of its paths are paths of the OS, others only it can open.
class FileCardOnHostFileSystem : public FileCardConversion
{
protected:
	static inline std::string s_host_only_dir; // what HOST_ONLY stands for
	static constexpr std::string_view HOST_ONLY = "hostonly:";

	static std::string RealPath(const char* path)
	{
		const std::string_view view(path);
		return view.starts_with(HOST_ONLY) ? s_host_only_dir + std::string(view.substr(HOST_ONLY.size())) : std::string(view);
	}

	void SetUp() override
	{
		FileCardConversion::SetUp();
		s_host_only_dir = dir.Path().string();
		HostVFS::Ops ops = {};
		ops.open = [](const char* path, unsigned mode, unsigned) -> void* {
			return std::fopen(RealPath(path).c_str(), (mode & 4) ? "r+b" : (mode == 1) ? "rb" : (mode == 2) ? "wb" : "w+b");
		};
		ops.close = [](void* file) { return std::fclose(static_cast<std::FILE*>(file)); };
		ops.size = [](void* file) -> s64 { return FileSystem::FSize64(static_cast<std::FILE*>(file)); };
		ops.tell = [](void* file) -> s64 { return FileSystem::FTell64(static_cast<std::FILE*>(file)); };
		ops.seek = [](void* file, s64 offset, int whence) -> s64 {
			return FileSystem::FSeek64(static_cast<std::FILE*>(file), offset, whence);
		};
		ops.read = [](void* file, void* buffer, u64 size) -> s64 { return std::fread(buffer, 1, size, static_cast<std::FILE*>(file)); };
		ops.write = [](void* file, const void* buffer, u64 size) -> s64 {
			return std::fwrite(buffer, 1, size, static_cast<std::FILE*>(file));
		};
		ops.remove = [](const char* path) { return std::remove(RealPath(path).c_str()); };
		ops.rename = [](const char* from, const char* to) { return std::rename(RealPath(from).c_str(), RealPath(to).c_str()); };
		ops.stat = [](const char* path, s32* size) {
			std::error_code ec;
			const fs::file_status status = fs::status(RealPath(path), ec);
			return !fs::exists(status) ? 0 : fs::is_directory(status) ? 3 : 1;
		};
		HostVFS::Install(ops);
	}

	void TearDown() override
	{
		FileMcd_EmuClose();
		HostVFS::Install({});
		FileCardConversion::TearDown();
	}

	void SaveAndCloseWritesTheCardBack()
	{
		const std::string page(512, 'S');
		ASSERT_TRUE(FileMcd_Save(0, 0, reinterpret_cast<const u8*>(page.data()), 0, 512));
		FileMcd_EmuClose();
		EXPECT_EQ(ReadHostFile(card), page + std::string(512, '\xff'));
		EXPECT_FALSE(fs::exists(raw));
	}
};

TEST_F(FileCardOnHostFileSystem, RawCardIsLockedWhileItIsPlayedFrom)
{
	WriteHostFile(card, std::string(1024, '\xff'));
	FileMcd_EmuOpen();
	ASSERT_TRUE(FileMcd_IsPresent(0, 0));
	std::FILE* const other = std::fopen(raw.c_str(), "r+b");
	ASSERT_NE(other, nullptr);
	EXPECT_NE(flock(fileno(other), LOCK_EX | LOCK_NB), 0);
	std::fclose(other);
	SaveAndCloseWritesTheCardBack();
}

TEST_F(FileCardOnHostFileSystem, RawCardAnotherEmulatorHasOpenIsLeftAlone)
{
	const std::string before(1024, '\xff');
	WriteHostFile(card, before);
	SaveThenKill('S');
	const std::string left = ReadHostFile(raw);
	std::FILE* const other = std::fopen(raw.c_str(), "r+b");
	ASSERT_NE(other, nullptr);
	ASSERT_EQ(flock(fileno(other), LOCK_EX | LOCK_NB), 0);
	FileMcd_EmuOpen();
	EXPECT_FALSE(FileMcd_IsPresent(0, 0));
	FileMcd_EmuClose();
	std::fclose(other);
	EXPECT_EQ(ReadHostFile(card), before);
	EXPECT_EQ(ReadHostFile(raw), left);
}

// It has no lock there, but it is played from and written back like any other.
TEST_F(FileCardOnHostFileSystem, CardThatOnlyTheHostCanOpenIsWrittenBack)
{
	EmuFolders::MemoryCards = std::string(HOST_ONLY);
	WriteHostFile(card, std::string(1024, '\xff'));
	FileMcd_EmuOpen();
	ASSERT_TRUE(FileMcd_IsPresent(0, 0));
	EXPECT_TRUE(fs::exists(raw));
	SaveAndCloseWritesTheCardBack();
}

TEST(CardMounts, FirstEnabledSlotOwnsTheFile)
{
	ScopedTempDir dir;
	WriteHostFile(dir.Path() / "first.ps2", "save");
	fs::create_hard_link(dir.Path() / "first.ps2", dir.Path() / "second.ps2");
	fs::create_symlink("first.ps2", dir.Path() / "alias.ps2");
	for (const char* other : {"first.ps2", "./first.ps2", "alias.ps2", "second.ps2"})
	{
		Pcsx2Config config;
		config.Mcd[0].Filename = "first.ps2";
		config.Mcd[1].Filename = other;
		FileMcd_ValidateSlots(config, dir.Path().string(), "");
		EXPECT_TRUE(config.Mcd[0].Enabled);
		EXPECT_FALSE(config.Mcd[1].Enabled);
		EXPECT_EQ(config.Mcd[1].Type, MemoryCardType::Empty);
		config.Mcd[0].Enabled = false;
		config.Mcd[1].Enabled = true;
		FileMcd_ValidateSlots(config, dir.Path().string(), "");
		EXPECT_TRUE(config.Mcd[1].Enabled);
	}
}

TEST(CardMounts, OnlyActiveMultitapSlotsCanOwnACard)
{
	ScopedTempDir dir;
	WriteHostFile(dir.Path() / "card.ps2", "save");
	fs::create_hard_link(dir.Path() / "card.ps2", dir.Path() / "alias.ps2");
	for (const bool first_port : {false, true})
	{
		Pcsx2Config config;
		config.Mcd[0].Enabled = config.Mcd[1].Enabled = false;
		config.Pad.MultitapPort0_Enabled = first_port;
		config.Pad.MultitapPort1_Enabled = true;
		config.Mcd[2].Enabled = config.Mcd[5].Enabled = config.Mcd[7].Enabled = true;
		config.Mcd[2].Filename = "card.ps2";
		config.Mcd[5].Filename = "alias.ps2";
		config.Mcd[7].Filename = "missing.ps2";
		FileMcd_ValidateSlots(config, dir.Path().string(), "");
		EXPECT_TRUE(config.Mcd[2].Enabled);
		EXPECT_EQ(config.Mcd[5].Enabled, !first_port);
		EXPECT_FALSE(config.Mcd[7].Enabled);
	}
}

TEST(CardMounts, FailedLookupIsNotFirstRun)
{
	ScopedTempDir dir;
	fs::create_symlink("mcd001.ps2", dir.Path() / "mcd001.ps2");
	Pcsx2Config config;
	config.Mcd[0].Filename = "mcd001.ps2";
	FileMcd_ValidateSlots(config, dir.Path().string(), "");
	EXPECT_FALSE(config.Mcd[0].Enabled);
	EXPECT_TRUE(config.Mcd[1].Enabled);
}

TEST(CardMounts, CreateOnlyFactoryAndSerialCards)
{
	ScopedTempDir dir;
	Pcsx2Config config;
	config.Mcd[0].Filename = "mcd001.ps2";
	config.Mcd[1].Filename = "custom.ps2";
	FileMcd_ValidateSlots(config, dir.Path().string(), "");
	EXPECT_TRUE(config.Mcd[0].Enabled);
	EXPECT_FALSE(config.Mcd[1].Enabled);
	EXPECT_EQ(config.Mcd[1].Filename, "custom.ps2");

	WriteHostFile(dir.Path() / "mcd001.ps2", "");
	WriteHostFile(dir.Path() / "custom.ps2", "restored");
	config.Mcd[1].Enabled = true;
	FileMcd_ValidateSlots(config, dir.Path().string(), "");
	EXPECT_TRUE(config.Mcd[0].Enabled);
	EXPECT_TRUE(config.Mcd[1].Enabled);

	config.Mcd[0].Filename = "SLUS-12345.ps2";
	FileMcd_ValidateSlots(config, dir.Path().string(), "SLUS-12345");
	EXPECT_TRUE(config.Mcd[0].Enabled);
	fs::create_symlink("gone", dir.Path() / "SLUS-12345.ps2");
	FileMcd_ValidateSlots(config, dir.Path().string(), "SLUS-12345");
	EXPECT_FALSE(config.Mcd[0].Enabled);
}
#endif

#ifndef _WIN32
TEST(CardMounts, RequireReadableFolderMarker)
{
	ScopedTempDir dir;
	fs::create_directory(dir.Path() / "card");
	const auto marker = dir.Path() / "card" / "_pcsx2_superblock";
	const auto usable = [&] {
		Pcsx2Config config;
		config.Mcd[0].Filename = "card";
		FileMcd_ValidateSlots(config, dir.Path().string(), "");
		return config.Mcd[0].Enabled;
	};
	EXPECT_FALSE(usable());
	WriteHostFile(marker, "");
	EXPECT_TRUE(usable());
	WriteHostFile(marker, "truncated");
	EXPECT_FALSE(usable());
	WriteHostFile(marker, FormattedSuperblock());
	EXPECT_TRUE(usable());
}
#endif
