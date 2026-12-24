// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The iOS app's one-file backup of memory cards and save states (platforms/ios/Runtime/SavesArchive.h):
// a restore never costs the player a save, and a bad zip changes nothing outside the two folders.

#ifndef _WIN32

#include "catalog_test_support.h"

#include "../../../../platforms/ios/Runtime/SavesArchive.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

using namespace SavesArchive;

namespace
{
	namespace fs = std::filesystem;

	std::string Card(char seed)
	{
		return "Sony PS2 Memory Card Format 1.2.0.0" + std::string(256 * 1024, seed);
	}

	void Put(const fs::path& path, const std::string& content)
	{
		fs::create_directories(path.parent_path());
		std::ofstream(path, std::ios::binary | std::ios::trunc) << content;
	}

	struct Phone
	{
		CatalogTest::ScopedTempDir root;
		MemcardBackup::Store store{root.File("memcards"), root.File("memcard-backups")};
		std::string states = root.File("sstates");
		std::string zip = root.File("backup.zip");
		u64 free = 1 << 30;
		int stop_after = -1;
		Watcher watcher{[](u64, u64) {}, [this] { return stop_after >= 0 && stop_after-- == 0; }};

		Phone()
		{
			fs::create_directories(root.File("memcards"));
			fs::create_directories(states);
		}

		Result Save(const std::vector<std::string>& cards) { return Write(zip, store, cards, states, free, watcher); }

		Result Load(const std::string& from)
		{
			fs::remove_all(root.File("staging"));
			return Restore(from, store, states, root.File("staging"), free, watcher);
		}

		/// Every card and state: relative path -> content.
		std::map<std::string, std::string> Saves() const
		{
			std::map<std::string, std::string> files;
			for (const char* folder : {"memcards", "sstates"})
			{
				for (const auto& entry : fs::recursive_directory_iterator(root.File(folder)))
				{
					std::stringstream content;
					content << std::ifstream(entry.path(), std::ios::binary).rdbuf();
					if (entry.is_regular_file())
						files[fs::relative(entry.path(), root.Dir()).generic_string()] = content.str();
				}
			}
			return files;
		}
	};

	void MakeZip(const std::string& path, const std::vector<std::pair<std::string, std::string>>& entries)
	{
		zip_t* zip = zip_open(path.c_str(), ZIP_CREATE | ZIP_TRUNCATE, nullptr);
		for (const auto& [name, data] : entries)
		{
			const zip_int64_t index = zip_file_add(zip, name.c_str(), zip_source_buffer(zip, data.data(), data.size(), 0), 0);
			zip_set_file_compression(zip, index, ZIP_CM_STORE, 0);
		}
		ASSERT_EQ(zip_close(zip), 0);
	}
} // namespace

TEST(SavesArchive, ANewPhoneGetsEverythingBack)
{
	Phone old;
	Put(old.root.File("memcards/Mcd001.ps2"), Card('a'));
	Put(old.root.File("memcards/NM00007.conquestcard"), "Memory Card for SoulCalibur" + std::string(256 * 1024, '\0'));
	Put(old.root.File("memcards/Folder.ps2/_pcsx2_superblock"), "super");
	Put(old.root.File("memcards/Folder.ps2/BASLUS-12345/icon.sys"), "icon");
	Put(old.root.File("sstates/SLUS-21137 (ABCDEF01).02.p2s"), "state");
	Put(old.root.File("sstates/SLUS-21137 (ABCDEF01).autosave.p2s"), "newest");
	Put(old.root.File("sstates/SLUS-21137 (ABCDEF01).autosave.p2s.backup"), "older");
	const fs::path state = old.root.File("sstates/SLUS-21137 (ABCDEF01).02.p2s");
	fs::last_write_time(state, fs::last_write_time(state) - std::chrono::hours(48));
	const auto everything = old.Saves();
	// Neither belongs to a backup.
	Put(old.root.File("memcards/Mcd002.ps2"), std::string(256 * 1024, '\xff'));
	Put(old.root.File("sstates/SLUS-21137 (ABCDEF01).02.p2s.backup"), "previous");
	Put(old.root.File("memcards/Broken.ps2"), std::string(256 * 1024, '\0'));
	const Result saved = old.Save({"Broken.ps2", "Folder.ps2", "Mcd001.ps2", "Mcd002.ps2", "NM00007.conquestcard"});
	ASSERT_EQ(saved.status, Status::Done);
	EXPECT_EQ(saved.damaged, 1);

	Phone phone;
	const Result result = phone.Load(old.zip);
	EXPECT_EQ(result.status, Status::Done);
	EXPECT_EQ(result.cards, 3);
	EXPECT_EQ(result.states, 3);
	EXPECT_EQ(phone.Saves(), everything);
	// The newest state is found by its time. A zip keeps that to 2 seconds.
	const auto off = fs::last_write_time(state) - fs::last_write_time(phone.root.File("sstates/SLUS-21137 (ABCDEF01).02.p2s"));
	EXPECT_TRUE(std::chrono::abs(off) <= std::chrono::seconds(2));
	EXPECT_TRUE(phone.store.CardsWithBackups().empty());
}

TEST(SavesArchive, NothingThePlayerHasIsLost)
{
	Phone other;
	Put(other.root.File("memcards/Mcd001.ps2"), Card('b'));
	Put(other.root.File("sstates/SLUS-21137 (ABCDEF01).01.p2s"), "b1");
	Put(other.root.File("sstates/SLUS-21137 (ABCDEF01).02.p2s"), "b2");
	Put(other.root.File("sstates/SLUS-21137 (ABCDEF01).autosave.p2s"), "b auto");
	ASSERT_EQ(other.Save({"Mcd001.ps2"}).status, Status::Done);

	Phone phone;
	Put(phone.root.File("memcards/Mcd001.ps2"), Card('a'));
	Put(phone.root.File("sstates/SLUS-21137 (ABCDEF01).01.p2s"), "a1");
	Put(phone.root.File("sstates/SLUS-21137 (ABCDEF01).autosave.p2s"), "a auto");
	const std::map<std::string, std::string> merged = {
		{"memcards/Mcd001.ps2", Card('b')},
		{"sstates/SLUS-21137 (ABCDEF01).01.p2s", "a1"},
		{"sstates/SLUS-21137 (ABCDEF01).02.p2s", "b2"},
		{"sstates/SLUS-21137 (ABCDEF01).03.p2s", "b1"},
		{"sstates/SLUS-21137 (ABCDEF01).04.p2s", "b auto"},
		{"sstates/SLUS-21137 (ABCDEF01).autosave.p2s", "a auto"},
	};
	// The second time finds everything in place.
	for (int i = 0; i < 2; i++)
	{
		EXPECT_EQ(phone.Load(other.zip).states, 3);
		EXPECT_EQ(phone.Saves(), merged);
		ASSERT_EQ(phone.store.List("Mcd001.ps2").size(), 1u);
	}
	ASSERT_TRUE(phone.store.Restore(phone.store.List("Mcd001.ps2")[0]).ok);
	EXPECT_EQ(phone.Saves().at("memcards/Mcd001.ps2"), Card('a'));

	for (int slot = 5; slot <= 8; slot++)
		Put(phone.root.File(fmt::format("sstates/SLUS-21137 (ABCDEF01).{:02d}.p2s", slot)), "a");
	Put(phone.root.File("sstates/SLUS-21137 (ABCDEF01).03.p2s"), "a");
	const auto full = phone.Saves();
	const Result result = phone.Load(other.zip);
	EXPECT_EQ(result.no_slot, 1);
	EXPECT_EQ(result.states, 2);
	EXPECT_EQ(phone.Saves().at("sstates/SLUS-21137 (ABCDEF01).03.p2s"), full.at("sstates/SLUS-21137 (ABCDEF01).03.p2s"));
}

TEST(SavesArchive, AStateThatWasCutOffWhileItWasWrittenIsStillThePlayers)
{
	const std::string state = "sstates/SLUS-21137 (ABCDEF01).0";
	Phone other;
	Put(other.root.File(state + "1.p2s.backup"), "b");
	ASSERT_EQ(other.Save({}).status, Status::Done);

	Phone phone;
	Put(phone.root.File(state + "1.p2s.backup"), "a");
	EXPECT_EQ(phone.Load(other.zip).states, 1);
	EXPECT_EQ(phone.Saves(), (std::map<std::string, std::string>{{state + "1.p2s", "a"}, {state + "2.p2s", "b"}}));
}

TEST(SavesArchive, AStateIosHasNoRowForGoesToAFreeSlot)
{
	Phone phone;
	const std::string game = "sstates/SLUS-21137 (ABCDEF01).";
	MakeZip(phone.zip, {{MANIFEST_NAME, "{}"}, {"files/" + game + "00.p2s", "quick"}, {"files/" + game + "02.p2s", "2"},
						   {"files/" + game + "autosave.p2s", "auto"}, {"files/" + game + "autosave.2.p2s", "auto 2"},
						   {"files/" + game + "resume.p2s", "resume"}, {"files/memcards/Mcd001.ps2.previous", Card('a')}});
	const std::map<std::string, std::string> shown = {{game + "00.p2s", "quick"}, {game + "01.p2s", "auto 2"},
		{game + "02.p2s", "2"}, {game + "03.p2s", "resume"}, {game + "autosave.p2s", "auto"}};
	for (int i = 0; i < 2; i++)
	{
		EXPECT_EQ(phone.Load(phone.zip).states, 5);
		EXPECT_EQ(phone.Saves(), shown);
	}
}

TEST(SavesArchive, AGameThatStartsDuringARestoreKeepsItsCard)
{
	Phone phone;
	Put(phone.root.File("memcards/Mcd001.ps2"), Card('a'));
	MakeZip(phone.zip, {{MANIFEST_NAME, "{}"}, {"files/memcards/Mcd001.ps2", Card('b')}});
	// The game starts once the snapshot is made.
	phone.watcher.stopped = [&phone] { return !phone.store.List("Mcd001.ps2").empty(); };
	EXPECT_EQ(phone.Load(phone.zip).status, Status::Stopped);
	EXPECT_EQ(phone.Saves(), (std::map<std::string, std::string>{{"memcards/Mcd001.ps2", Card('a')}}));
}

TEST(SavesArchive, OneThatCannotBeWrittenDoesNotStopTheRest)
{
	Phone phone;
	const std::string state = "sstates/SLUS-21137 (ABCDEF01).01.p2s";
	MakeZip(phone.zip, {{MANIFEST_NAME, "{}"}, {"files/memcards/" + std::string(300, 'a') + ".ps2", Card('b')},
						   {"files/memcards/empty.ps2", std::string(256 * 1024, '\xff')}, {"files/memcards/z.ps2", Card('b')},
						   {"files/sstates/" + std::string(300, 'a') + " (0).01.p2s", "x"}, {"files/" + state, "fine"}});
	const Result result = phone.Load(phone.zip);
	EXPECT_EQ(result.status, Status::Done);
	EXPECT_EQ(result.failed, 2);
	EXPECT_EQ(result.damaged, 1);
	EXPECT_EQ(phone.Saves(), (std::map<std::string, std::string>{{"memcards/z.ps2", Card('b')}, {state, "fine"}}));
}

TEST(SavesArchive, ABadZipChangesNothing)
{
	Phone phone;
	Put(phone.root.File("memcards/Mcd001.ps2"), Card('a'));
	const auto before = phone.Saves();
	const std::string state = "files/sstates/SLUS-21137 (ABCDEF01).01.p2s";

	MakeZip(phone.zip, {{"files/memcards/Mcd001.ps2", Card('b')}});
	EXPECT_EQ(phone.Load(phone.zip).status, Status::NotABackup);
	for (const char* evil : {"files/memcards/../evil.ps2", "files/memcards/a.ps2/../../evil", "files/sstates//x (0).01.p2s",
			 "files/sstates/../x (0).01.p2s", "files/memcards//etc/x"})
	{
		MakeZip(phone.zip, {{MANIFEST_NAME, "{}"}, {state, "fine"}, {evil, Card('b')}});
		EXPECT_EQ(phone.Load(phone.zip).status, Status::NotABackup) << evil;
	}

	MakeZip(phone.zip, {{MANIFEST_NAME, "{}"}, {"files/memcards/Mcd001.ps2", Card('b')}, {state, "fine"},
						   {"prefs/ARMSX2.xml", "token"}, {"files/achievements.ini", "token"}, {"files/memcards/junk.txt", "junk"}});
	phone.free = 1000;
	EXPECT_EQ(phone.Load(phone.zip).status, Status::NoSpace);
	phone.free = 1 << 30;
	phone.stop_after = 0;
	EXPECT_EQ(phone.Load(phone.zip).status, Status::Stopped);
	EXPECT_EQ(phone.Saves(), before);

	// One flipped byte costs that card only.
	std::fstream file(phone.zip, std::ios::in | std::ios::out | std::ios::binary);
	file.seekp(100'000);
	file.put('!');
	file.close();
	const Result result = phone.Load(phone.zip);
	EXPECT_EQ(result.damaged, 1);
	EXPECT_EQ(result.states, 1);
	EXPECT_EQ(phone.Saves().at("memcards/Mcd001.ps2"), Card('a'));
	EXPECT_EQ(phone.Saves().size(), 2u);

	fs::resize_file(phone.zip, 200'000);
	EXPECT_EQ(phone.Load(phone.zip).status, Status::NotABackup);
}

TEST(SavesArchive, AStoppedOrRefusedBackupLeavesNoFile)
{
	Phone phone;
	EXPECT_EQ(phone.Save({}).status, Status::Empty);
	Put(phone.root.File("memcards/Mcd001.ps2"), Card('a'));
	phone.stop_after = 1;
	EXPECT_EQ(phone.Save({"Mcd001.ps2"}).status, Status::Stopped);
	phone.stop_after = -1;
	phone.free = 1000;
	EXPECT_EQ(phone.Save({"Mcd001.ps2"}).status, Status::NoSpace);
	for (const auto& entry : fs::directory_iterator(phone.root.Dir()))
		EXPECT_TRUE(entry.is_directory()) << entry.path();
}

#endif
