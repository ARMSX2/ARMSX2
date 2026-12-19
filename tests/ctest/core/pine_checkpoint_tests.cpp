// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineCheckpoint.h"
#include "SaveState.h"
#include "ps2/BiosTools.h"

#include "common/Error.h"
#include "common/ScopedGuard.h"
#include "common/ZipHelpers.h"

#include <gtest/gtest.h>

#include <cstring>

#if defined(__linux__) && !defined(__ANDROID__)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace
{
	using namespace PineDebug::Checkpoint;
	constexpr std::string_view DISC = "cdrom0:\\BOOT.ELF;1";
	constexpr u32 CRC = 0x42;

	// The tests stop in preflight. They never create a VM or thaw the dummy state.
	std::vector<u8> Internals(std::string path, size_t handles)
	{
		std::vector<u8> bytes;
		memSavingState state(bytes);
		state.FreezeTag("BIOS");
		state.Freeze(BiosChecksum);
		char description[256]{};
		state.Freeze(description);
		state.Freeze(CRC);
		state.FreezeString(path);
		bool ran = true;
		state.Freeze(ran);
		state.FreezeTag("cpuRegs");
		state.FreezeTag("hostHandles");
		state.Freeze(handles);
		return bytes;
	}

	std::vector<u8> Archive(u32 version, const std::vector<u8>& internals, const char* extra = nullptr)
	{
		zip_error_t error{};
		zip_source_t* source = zip_source_buffer_create(nullptr, 0, 0, &error);
		if (!source)
			return {};
		const ScopedGuard release([source] { zip_source_free(source); });
		zip_t* zip = zip_open_from_source(source, ZIP_TRUNCATE, &error);
		if (!zip)
			return {};
		zip_source_keep(source);
		auto add = [zip](const char* name, const void* bytes, size_t size) {
			return zip_file_add(zip, name, zip_source_buffer(zip, bytes, size, 0), 0) >= 0;
		};
		u32 marker[9]{version};
		if (!add("PCSX2 Savestate Version.id", marker, sizeof(marker)) ||
			!add("PCSX2 Internal Structures.dat", internals.data(), internals.size()) ||
			(extra && !add(extra, marker, sizeof(marker))) || zip_close(zip) != 0)
		{
			zip_discard(zip);
			return {};
		}
		zip_stat_t stat{};
		if (zip_source_stat(source, &stat) != 0 || zip_source_open(source) != 0)
			return {};
		std::vector<u8> result(stat.size);
		const auto count = zip_source_read(source, result.data(), result.size());
		zip_source_close(source);
		EXPECT_EQ(count, static_cast<zip_int64_t>(result.size()));
		return result;
	}

	void Reject(const std::vector<u8>& bytes, std::string_view reason)
	{
		ASSERT_FALSE(bytes.empty());
		Error error;
		EXPECT_FALSE(SaveState_ValidateCheckpoint(bytes, DISC, CRC, &error));
		EXPECT_NE(error.GetDescription().find(reason), std::string::npos) << error.GetDescription();
	}

	TEST(PineCheckpoint, RequiresAnApprovedInput)
	{
		Error error;
		EXPECT_TRUE(Input().empty());
		EXPECT_FALSE(Reload(&error));
		EXPECT_TRUE(error.IsValid());
		EXPECT_EQ(TextRange().second, 0u);
		EXPECT_FALSE(IsOriginalCode(0x100000, 4));
	}

	TEST(PineCheckpoint, DiscPathsCannotRedirectToAHostOrParentDirectory)
	{
		EXPECT_TRUE(Internal::DiscPath(DISC));
		EXPECT_TRUE(Internal::DiscPath("cdrom:/DIR/MAIN.ELF"));
		for (const auto* path : {"", "host:/tmp/path", "file:/a", "cdrom0:", "cdrom0:/../BOOT.ELF",
				 "cdrom0:\\game\\..\\BOOT.ELF", "cdrom0:\\host:BOOT.ELF", "cdrom0:\\\\server\\BOOT.ELF"})
			EXPECT_FALSE(Internal::DiscPath(path)) << path;
		EXPECT_FALSE(Internal::DiscPath(std::string(DISC) + '\0' + "other"));
	}

	TEST(PineCheckpoint, RejectsUntrustedInternalMetadataBeforeThaw)
	{
		const auto clean = Internals(std::string(DISC), 0);
		Reject(Archive(g_SaveVersion + 1, clean), "version");
		Reject(Archive(g_SaveVersion, Internals("host:/not-approved", 0)), "executable");
		Reject(Archive(g_SaveVersion, Internals("cdrom0:\\OTHER.ELF", 0)), "executable");
		Reject(Archive(g_SaveVersion, Internals(std::string(DISC), 1)), "handles");
		auto forged = Internals(std::string(DISC), 1);
		forged.insert(forged.end(), clean.end() - (32 + sizeof(size_t)), clean.end());
		Reject(Archive(g_SaveVersion, forged), "handles");
		Reject(Archive(g_SaveVersion, clean), "missing");
	}

	TEST(PineCheckpoint, RejectsUndeclaredComponentsAndWrongMemorySizes)
	{
		const auto clean = Internals(std::string(DISC), 0);
		Reject(Archive(g_SaveVersion, clean, "../redirected"), "component");
		Reject(Archive(g_SaveVersion, clean, "eeMemory.bin"), "size");
		Reject({1, 2, 3}, "archive");
		auto oversized = Archive(g_SaveVersion, clean);
		ASSERT_GE(oversized.size(), 22u);
		// ZIP directory record count, checked before asking libzip to allocate the index.
		oversized[oversized.size() - 12] = 129;
		Reject(oversized, "archive");
	}

#if defined(__linux__) && !defined(__ANDROID__)
	TEST(PineCheckpoint, RejectsLinksSpecialFilesAndOversizeInput)
	{
		char dir[] = "/tmp/pine-checkpoint-XXXXXX";
		ASSERT_NE(mkdtemp(dir), nullptr);
		const std::string path = std::string(dir) + "/state";
		const std::string link = std::string(dir) + "/link";
		const ScopedGuard cleanup([&] {
			unlink(link.c_str());
			unlink(path.c_str());
			rmdir(dir);
		});
		const int fd = open(path.c_str(), O_CREAT | O_EXCL | O_RDWR, 0600);
		ASSERT_GE(fd, 0);
		ASSERT_EQ(ftruncate(fd, 128 * 1024 * 1024 + 1), 0);
		ASSERT_EQ(close(fd), 0);
		Error error;
		EXPECT_FALSE(Register(path, &error));
		EXPECT_NE(error.GetDescription().find("private"), std::string::npos);
		ASSERT_EQ(truncate(path.c_str(), 1), 0);
		ASSERT_EQ(symlink(path.c_str(), link.c_str()), 0);
		EXPECT_FALSE(Register(link, &error));
		EXPECT_NE(error.GetDescription().find("private"), std::string::npos);
		ASSERT_EQ(unlink(link.c_str()), 0);
		ASSERT_EQ(mkfifo(link.c_str(), 0600), 0);
		EXPECT_FALSE(Register(link, &error));
		EXPECT_NE(error.GetDescription().find("private"), std::string::npos);
		EXPECT_TRUE(Input().empty());
	}
#endif
} // namespace
