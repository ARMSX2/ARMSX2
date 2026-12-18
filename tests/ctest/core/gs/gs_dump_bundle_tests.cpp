// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What a GS dump leaves behind (GS/GSDumpBundle.h): one zip holding the dump, the driver report and
// the screenshot, with the loose files gone. The rule worth pinning is the failure side: when the
// zip cannot be written, every loose file is still there, because the dump is the evidence and the
// zip is only how it travels.

#include "GS/GSDumpBundle.h"

#include "common/FileSystem.h"
#include "common/Path.h"

#include "zip.h"

#include <gtest/gtest.h>

#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#ifdef _WIN32
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif

namespace
{
	class GSDumpBundleTest : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			const ::testing::TestInfo* info = ::testing::UnitTest::GetInstance()->current_test_info();
			m_dir = (std::filesystem::temp_directory_path() /
					 (std::string("gs_dump_bundle_tests_") + info->name() + "_" + std::to_string(getpid())))
						.string();
			std::filesystem::remove_all(m_dir);
			std::filesystem::create_directories(m_dir);
		}

		void TearDown() override { std::filesystem::remove_all(m_dir); }

		std::string PathOf(const std::string& name) const { return Path::Combine(m_dir, name); }

		// Bytes that do not compress, so a stored entry and a deflated one differ in size.
		static std::vector<u8> Noise(u32 seed, size_t size)
		{
			std::vector<u8> v(size);
			u32 x = seed * 2654435761u + 1;
			for (u8& b : v)
			{
				x = x * 1664525u + 1013904223u;
				b = static_cast<u8>(x >> 24);
			}
			return v;
		}

		std::string Write(const std::string& name, const std::vector<u8>& bytes) const
		{
			const std::string path = PathOf(name);
			EXPECT_TRUE(FileSystem::WriteBinaryFile(path.c_str(), bytes.data(), bytes.size()));
			return path;
		}

		static std::unique_ptr<zip_t, void (*)(zip_t*)> OpenZip(const std::string& path)
		{
			int err = 0;
			zip_t* zf = zip_open(path.c_str(), ZIP_RDONLY, &err);
			return std::unique_ptr<zip_t, void (*)(zip_t*)>(zf, [](zip_t* z) {
				if (z)
					zip_close(z);
			});
		}

		static zip_int64_t Locate(zip_t* zf, const std::string& name)
		{
			return zip_name_locate(zf, name.c_str(), ZIP_FL_ENC_UTF_8);
		}

		static std::vector<u8> Read(zip_t* zf, const std::string& name)
		{
			const zip_int64_t index = Locate(zf, name);
			zip_stat_t st;
			if (index < 0 || zip_stat_index(zf, index, 0, &st) != 0)
				return {};
			std::vector<u8> out(st.size);
			zip_file_t* file = zip_fopen_index(zf, index, 0);
			if (!file)
				return {};
			const zip_int64_t got = zip_fread(file, out.data(), out.size());
			zip_fclose(file);
			if (got < 0 || static_cast<size_t>(got) != out.size())
				return {};
			return out;
		}

		std::string m_dir;
	};
} // namespace

TEST(GSDumpBundleName, ZipPathKeepsTheDumpFamilyExtension)
{
	// ".gs.zip" sits with ".gs.zst" and ".gs.xz": a dump bundle is told from any other zip by name.
	EXPECT_EQ(GSDumpBundle::ZipPath("/snaps/Game_SLUS-20000_20260101000000"), "/snaps/Game_SLUS-20000_20260101000000.gs.zip");
}

TEST_F(GSDumpBundleTest, PacksTheThreeFilesIntoOneZipAndRemovesTheLooseOnes)
{
	const std::vector<u8> dump = Noise(1, 300000);
	const std::vector<u8> report = {'{', '"', 'a', '"', ':', '1', '}'};
	const std::vector<u8> shot = Noise(3, 40000);
	const std::string dump_path = Write("g.gs.zst", dump);
	const std::string report_path = Write("g.driver.json", report);
	const std::string shot_path = Write("g.png", shot);
	const std::string zip_path = PathOf("g.gs.zip");

	ASSERT_TRUE(GSDumpBundle::Pack(zip_path, {dump_path, report_path, shot_path}));

	EXPECT_FALSE(FileSystem::FileExists(dump_path.c_str()));
	EXPECT_FALSE(FileSystem::FileExists(report_path.c_str()));
	EXPECT_FALSE(FileSystem::FileExists(shot_path.c_str()));

	auto zf = OpenZip(zip_path);
	ASSERT_TRUE(zf);
	EXPECT_EQ(zip_get_num_entries(zf.get(), 0), 3);
	EXPECT_EQ(Read(zf.get(), "g.gs.zst"), dump);
	EXPECT_EQ(Read(zf.get(), "g.driver.json"), report);
	EXPECT_EQ(Read(zf.get(), "g.png"), shot);
}

TEST_F(GSDumpBundleTest, LeavesNothingButTheZipInTheFolder)
{
	const std::string a = Write("g.gs.zst", Noise(1, 1000));
	const std::string b = Write("g.driver.json", Noise(2, 100));
	const std::string c = Write("g.png", Noise(3, 1000));

	ASSERT_TRUE(GSDumpBundle::Pack(PathOf("g.gs.zip"), {a, b, c}));

	std::vector<std::string> left;
	for (const auto& entry : std::filesystem::directory_iterator(m_dir))
		left.push_back(entry.path().filename().string());
	EXPECT_EQ(left, std::vector<std::string>{"g.gs.zip"});
}

// The dump and the screenshot are compressed formats already: they are stored, not deflated again.
// The bytes here are zeros on purpose: libzip stores incompressible data by itself, so noise would
// pass even if the parts were handed to deflate.
TEST_F(GSDumpBundleTest, StoresTheAlreadyCompressedParts)
{
	const std::string dump_path = Write("g.gs.zst", std::vector<u8>(50000, 0));
	const std::string shot_path = Write("g.png", std::vector<u8>(50000, 0));
	const std::string xz_path = Write("h.gs.xz", std::vector<u8>(50000, 0));
	ASSERT_TRUE(GSDumpBundle::Pack(PathOf("g.gs.zip"), {dump_path, shot_path, xz_path}));

	auto zf = OpenZip(PathOf("g.gs.zip"));
	ASSERT_TRUE(zf);
	for (const char* name : {"g.gs.zst", "g.png", "h.gs.xz"})
	{
		zip_stat_t st;
		ASSERT_EQ(zip_stat(zf.get(), name, 0, &st), 0) << name;
		EXPECT_EQ(st.comp_method, ZIP_CM_STORE) << name;
		EXPECT_EQ(st.comp_size, st.size) << name;
	}
}

TEST_F(GSDumpBundleTest, ADumpWrittenUncompressedIsDeflated)
{
	// An uncompressed .gs is the one part that is not compressed already, and it is mostly zeros.
	const std::string dump_path = Write("g.gs", std::vector<u8>(200000, 0));
	ASSERT_TRUE(GSDumpBundle::Pack(PathOf("g.gs.zip"), {dump_path}));

	auto zf = OpenZip(PathOf("g.gs.zip"));
	ASSERT_TRUE(zf);
	zip_stat_t st;
	ASSERT_EQ(zip_stat(zf.get(), "g.gs", 0, &st), 0);
	EXPECT_LT(st.comp_size, st.size / 10);
}

// The screenshot can fail on its own ("Failed to render/download screenshot."). The dump and the
// report are still worth handing over.
TEST_F(GSDumpBundleTest, APartThatWasNeverWrittenIsLeftOut)
{
	const std::vector<u8> dump = Noise(1, 5000);
	const std::string dump_path = Write("g.gs.zst", dump);
	const std::string report_path = Write("g.driver.json", Noise(2, 100));

	ASSERT_TRUE(GSDumpBundle::Pack(PathOf("g.gs.zip"), {dump_path, report_path, PathOf("g.png")}));

	auto zf = OpenZip(PathOf("g.gs.zip"));
	ASSERT_TRUE(zf);
	EXPECT_EQ(zip_get_num_entries(zf.get(), 0), 2);
	EXPECT_EQ(Read(zf.get(), "g.gs.zst"), dump);
	EXPECT_LT(Locate(zf.get(), "g.png"), 0);
}

TEST_F(GSDumpBundleTest, NothingToPackWritesNoZip)
{
	EXPECT_FALSE(GSDumpBundle::Pack(PathOf("g.gs.zip"), {PathOf("g.gs.zst"), PathOf("g.png")}));
	EXPECT_FALSE(FileSystem::FileExists(PathOf("g.gs.zip").c_str()));
}

TEST_F(GSDumpBundleTest, AZipThatCannotBeWrittenKeepsEveryLooseFile)
{
	const std::vector<u8> dump = Noise(1, 5000);
	const std::vector<u8> report = Noise(2, 100);
	const std::string dump_path = Write("g.gs.zst", dump);
	const std::string report_path = Write("g.driver.json", report);

	EXPECT_FALSE(GSDumpBundle::Pack(PathOf("no_such_folder/g.gs.zip"), {dump_path, report_path}));

	EXPECT_TRUE(FileSystem::FileExists(dump_path.c_str()));
	EXPECT_TRUE(FileSystem::FileExists(report_path.c_str()));
	EXPECT_EQ(FileSystem::GetPathFileSize(dump_path.c_str()), static_cast<s64>(dump.size()));
	EXPECT_EQ(FileSystem::GetPathFileSize(report_path.c_str()), static_cast<s64>(report.size()));
	EXPECT_FALSE(FileSystem::FileExists(PathOf("no_such_folder/g.gs.zip").c_str()));
}

// Two dumps in the same second get the same base name apart from a counter, and a leftover zip from
// an earlier run must not survive underneath a new one.
TEST_F(GSDumpBundleTest, ReplacesAZipAlreadyAtThatPath)
{
	const std::string zip_path = PathOf("g.gs.zip");
	const std::vector<u8> stale = Noise(9, 777);
	Write("g.gs.zip", stale);

	const std::vector<u8> dump = Noise(1, 5000);
	ASSERT_TRUE(GSDumpBundle::Pack(zip_path, {Write("g.gs.zst", dump)}));

	auto zf = OpenZip(zip_path);
	ASSERT_TRUE(zf);
	EXPECT_EQ(zip_get_num_entries(zf.get(), 0), 1);
	EXPECT_EQ(Read(zf.get(), "g.gs.zst"), dump);
}

// Game titles are in the file name: "Ōkami", "Ratchet & Clank".
TEST_F(GSDumpBundleTest, NonAsciiNamesSurvive)
{
	const std::string name = "\xC5\x8Ckami_SLUS-21000_20260101000000.gs.zst";
	const std::vector<u8> dump = Noise(1, 5000);
	ASSERT_TRUE(GSDumpBundle::Pack(PathOf("o.gs.zip"), {Write(name, dump)}));

	auto zf = OpenZip(PathOf("o.gs.zip"));
	ASSERT_TRUE(zf);
	EXPECT_EQ(Read(zf.get(), name), dump);
}

TEST_F(GSDumpBundleTest, PartsInOtherFoldersAreNamedByTheirFileNameAlone)
{
	std::filesystem::create_directories(PathOf("sub"));
	const std::vector<u8> dump = Noise(1, 5000);
	ASSERT_TRUE(GSDumpBundle::Pack(PathOf("g.gs.zip"), {Write("sub/g.gs.zst", dump)}));

	auto zf = OpenZip(PathOf("g.gs.zip"));
	ASSERT_TRUE(zf);
	EXPECT_EQ(Read(zf.get(), "g.gs.zst"), dump);
}

// The phone's container path and host name must not leave with the report.
TEST(GSDumpBundleScrub, DropsTheHostNameAndCutsPathsToFileNames)
{
	const std::string report = R"({
		"game": {"serial": "SLUS-21672", "dump": "/var/mobile/Containers/Data/Application/0A1B2C3D-1111-2222-3333-444455556666/Documents/tmp/SLUS-21672-20261218"},
		"kernel": {"uname": {"sysname": "Darwin", "nodename": "Jeens-iPhone"}},
		"selected_driver": {"pack_path": null},
		"renderer": {"settings": {"Renderer": "17", "HWDumpDirectory": "/private/var/mobile/x/dumps", "AspectRatio": "Auto 4:3/3:2"}},
		"steps": [{"name": "game", "error": "/Users/someone/a.iso"}]
	})";

	const std::string out = GSDumpBundle::ScrubDriverReport(report);
	ASSERT_FALSE(out.empty());
	EXPECT_EQ(out.find("/var/mobile"), std::string::npos);
	EXPECT_EQ(out.find("Containers"), std::string::npos);
	EXPECT_EQ(out.find("/Users/"), std::string::npos);
	EXPECT_EQ(out.find("nodename"), std::string::npos);
	EXPECT_EQ(out.find("Jeens-iPhone"), std::string::npos);
	EXPECT_NE(out.find("\"SLUS-21672-20261218\""), std::string::npos);
	EXPECT_NE(out.find("\"dumps\""), std::string::npos);
	EXPECT_NE(out.find("\"a.iso\""), std::string::npos);
	// Not paths: a setting with a slash in it stays as it was.
	EXPECT_NE(out.find("\"Auto 4:3/3:2\""), std::string::npos);
	EXPECT_NE(out.find("\"Darwin\""), std::string::npos);
	EXPECT_NE(out.find("\"Renderer\": \"17\""), std::string::npos);
}

TEST(GSDumpBundleScrub, TextThatIsNotAnObjectComesBackEmpty)
{
	EXPECT_TRUE(GSDumpBundle::ScrubDriverReport("").empty());
	EXPECT_TRUE(GSDumpBundle::ScrubDriverReport("{\"dump\": \"/var/mobile/Containers/").empty());
	EXPECT_TRUE(GSDumpBundle::ScrubDriverReport("[\"/var/mobile\"]").empty());
}

TEST_F(GSDumpBundleTest, UnpackWritesEveryPartAndScrubsTheReport)
{
	const std::vector<u8> dump = Noise(1, 300000);
	const std::vector<u8> shot = Noise(3, 40000);
	const std::string text = R"({"game":{"dump":"/var/mobile/Containers/Data/Application/X/Documents/g"},"kernel":{"uname":{"nodename":"phone"}}})";
	const std::string dump_path = Write("g.gs.zst", dump);
	const std::string report_path = Write("g.driver.json", std::vector<u8>(text.begin(), text.end()));
	const std::string shot_path = Write("g.png", shot);
	ASSERT_TRUE(GSDumpBundle::Pack(PathOf("g.gs.zip"), {dump_path, report_path, shot_path}));

	const std::string out_dir = PathOf("out");
	const std::vector<std::string> written = GSDumpBundle::Unpack(PathOf("g.gs.zip"), out_dir);
	ASSERT_EQ(written.size(), 3u);

	std::optional<std::vector<u8>> got_dump = FileSystem::ReadBinaryFile(Path::Combine(out_dir, "g.gs.zst").c_str());
	std::optional<std::vector<u8>> got_shot = FileSystem::ReadBinaryFile(Path::Combine(out_dir, "g.png").c_str());
	std::optional<std::string> got_report = FileSystem::ReadFileToString(Path::Combine(out_dir, "g.driver.json").c_str());
	ASSERT_TRUE(got_dump && got_shot && got_report);
	EXPECT_EQ(*got_dump, dump);
	EXPECT_EQ(*got_shot, shot);
	EXPECT_EQ(got_report->find("/var/mobile"), std::string::npos);
	EXPECT_EQ(got_report->find("phone"), std::string::npos);
	EXPECT_NE(got_report->find("\"g\""), std::string::npos);
}

// An entry named "../x" lands inside the folder under its file name.
TEST_F(GSDumpBundleTest, UnpackKeepsEveryEntryInsideTheFolder)
{
	const std::string zip_path = PathOf("evil.zip");
	{
		int err = 0;
		zip_t* zf = zip_open(zip_path.c_str(), ZIP_CREATE | ZIP_TRUNCATE, &err);
		ASSERT_TRUE(zf);
		static const char payload[] = "x";
		zip_source_t* source = zip_source_buffer(zf, payload, 1, 0);
		ASSERT_GE(zip_file_add(zf, "../../escaped.gs.zst", source, ZIP_FL_ENC_UTF_8), 0);
		ASSERT_EQ(zip_close(zf), 0);
	}

	const std::string out_dir = PathOf("out");
	const std::vector<std::string> written = GSDumpBundle::Unpack(zip_path, out_dir);
	ASSERT_EQ(written.size(), 1u);
	EXPECT_EQ(written[0], Path::Combine(out_dir, "escaped.gs.zst"));
	EXPECT_FALSE(FileSystem::FileExists(PathOf("escaped.gs.zst").c_str()));
}

TEST_F(GSDumpBundleTest, UnpackOfAMissingZipWritesNothing)
{
	EXPECT_TRUE(GSDumpBundle::Unpack(PathOf("missing.gs.zip"), PathOf("out")).empty());
}
