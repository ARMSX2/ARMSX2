// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Autosave rotation (pcsx2/Autosave.h): the file moves, every step failing in turn, the save
// failing in each way, the interval timer and the listing. No VM is needed: the rotation works on
// file names and the save itself is a function the test supplies.

#include "catalog_test_support.h"

#include "Autosave.h"
#include "Config.h"

#include "common/MemorySettingsInterface.h"
#include "common/SettingsWrapper.h"

#include <gtest/gtest.h>
#include <zip.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

using CatalogTest::ScopedTempDir;

namespace
{
	namespace fs = std::filesystem;

	void Write(const std::string& path, const std::string& content)
	{
		std::ofstream(path, std::ios::binary | std::ios::trunc) << content;
	}

	std::string Read(const std::string& path)
	{
		std::ifstream in(path, std::ios::binary);
		std::stringstream ss;
		ss << in.rdbuf();
		return ss.str();
	}

	// Everything in the folder: name -> content.
	std::map<std::string, std::string> Snapshot(const std::string& dir)
	{
		std::map<std::string, std::string> files;
		for (const auto& entry : fs::directory_iterator(dir))
			files[entry.path().filename().string()] = Read(entry.path().string());
		return files;
	}

	// The real file system, except that the Nth rename fails (0 = none fail).
	class FailingOps final : public Catalog::FileOps
	{
	public:
		explicit FailingOps(int fail_rename)
			: m_fail(fail_rename)
		{
		}

		bool Exists(const std::string& path) override { return m_real.Exists(path); }
		bool Remove(const std::string& path) override { return m_real.Remove(path); }
		bool Rename(const std::string& from, const std::string& to) override
		{
			m_renames++;
			if (m_renames == m_fail)
				return false;
			return m_real.Rename(from, to);
		}

		int Renames() const { return m_renames; }

	private:
		Catalog::RealFileOps m_real;
		int m_fail;
		int m_renames = 0;
	};

	// The real file system until `steps` files were renamed or deleted. After that nothing changes any more, as
	// when the program is ended there.
	class EndedOps final : public Catalog::FileOps
	{
	public:
		explicit EndedOps(int steps)
			: m_steps(steps)
		{
		}

		bool Exists(const std::string& path) override { return m_real.Exists(path); }
		bool Remove(const std::string& path) override { return Step() && m_real.Remove(path); }
		bool Rename(const std::string& from, const std::string& to) override { return Step() && m_real.Rename(from, to); }

		bool Ended() const { return m_steps < 0; }

	private:
		bool Step() { return --m_steps >= 0; }

		Catalog::RealFileOps m_real;
		int m_steps;
	};

	// Writes a file that is a complete save state, as far as that can be told without a VM.
	void WriteState(const std::string& path, const std::string& content)
	{
		int zip_error = 0;
		zip_t* const zip = zip_open(path.c_str(), ZIP_CREATE | ZIP_TRUNCATE, &zip_error);
		ASSERT_TRUE(zip);
		for (const char* name : {"PCSX2 Savestate Version.id", "eeMemory.bin"})
		{
			const zip_int64_t index = zip_file_add(zip, name, zip_source_buffer(zip, content.data(), content.size(), 0), 0);
			ASSERT_GE(index, 0);
			ASSERT_EQ(zip_set_file_compression(zip, index, ZIP_CM_STORE, 0), 0);
		}
		ASSERT_EQ(zip_close(zip), 0);
	}

	// The content of a file made by WriteState(), or of any other as it is.
	std::string ReadState(const std::string& path)
	{
		int zip_error = 0;
		zip_t* const zip = zip_open(path.c_str(), ZIP_RDONLY, &zip_error);
		if (!zip)
			return Read(path);
		std::string content(10000, '\0');
		zip_file_t* const file = zip_fopen(zip, "eeMemory.bin", 0);
		content.resize(file ? std::max<zip_int64_t>(zip_fread(file, content.data(), content.size()), 0) : 0);
		if (file)
			zip_fclose(file);
		zip_discard(zip);
		return content;
	}

	// What the autosaves hold, in the order they are listed.
	using Contents = std::vector<std::string>;
	Contents Listed(const std::string& newest)
	{
		Contents contents;
		for (const Autosave::Entry& entry : Autosave::List(newest))
			contents.push_back(ReadState(entry.path));
		return contents;
	}

	struct Fixture
	{
		ScopedTempDir dir;
		const std::string newest = dir.File("SLUS-12345 (ABCD1234).autosave.p2s");

		std::string At(int n) const { return Autosave::FileNameAt(newest, n); }
		std::string Drop(int n) const { return At(n) + ".drop"; }
		std::string New() const { return newest + ".new"; }
		bool Has(const std::string& path) const { return fs::exists(path); }

		// Autosaves 1..count, with content "gen<n>".
		void Populate(int count)
		{
			for (int n = 1; n <= count; n++)
				Write(At(n), "gen" + std::to_string(n));
		}
	};
} // namespace

TEST(Autosave, NamesTheNewestAndTheOlderOnes)
{
	const std::string newest = "/sstates/SLUS-12345 (ABCD1234).autosave.p2s";
	EXPECT_EQ(Autosave::FileNameAt(newest, 1), newest);
	EXPECT_EQ(Autosave::FileNameAt(newest, 0), newest);
	EXPECT_EQ(Autosave::FileNameAt(newest, 2), "/sstates/SLUS-12345 (ABCD1234).autosave.2.p2s");
	EXPECT_EQ(Autosave::FileNameAt(newest, 5), "/sstates/SLUS-12345 (ABCD1234).autosave.5.p2s");
	// Not a .p2s name: there are no numbered neighbours.
	EXPECT_EQ(Autosave::FileNameAt("/x/state.bin", 3), "/x/state.bin");
}

TEST(AutosaveRotation, FirstAutosaveMovesNothing)
{
	Fixture f;
	Autosave::Rotation rotation(f.newest, 3);
	ASSERT_TRUE(rotation.Begin());
	Write(f.newest, "new");
	rotation.Commit();
	EXPECT_EQ(Snapshot(f.dir.Dir()).size(), 1u);
	EXPECT_EQ(Read(f.newest), "new");
}

TEST(AutosaveRotation, ShiftsEveryAutosaveOnePlaceOlderAndDropsTheOldest)
{
	Fixture f;
	f.Populate(3); // gen1 newest, gen2, gen3 oldest

	Autosave::Rotation rotation(f.newest, 3);
	ASSERT_TRUE(rotation.Begin());
	// The oldest is set aside, not deleted, until the save is known to have worked.
	EXPECT_FALSE(f.Has(f.newest));
	EXPECT_EQ(Read(f.At(2)), "gen1");
	EXPECT_EQ(Read(f.At(3)), "gen2");
	EXPECT_EQ(Read(f.Drop(3)), "gen3");

	Write(f.newest, "new");
	rotation.Commit();

	EXPECT_EQ(Read(f.newest), "new");
	EXPECT_EQ(Read(f.At(2)), "gen1");
	EXPECT_EQ(Read(f.At(3)), "gen2");
	EXPECT_FALSE(f.Has(f.Drop(3)));
	EXPECT_EQ(Snapshot(f.dir.Dir()).size(), 3u);
}

TEST(AutosaveRotation, ShorterHistoryThanKeepJustGrows)
{
	Fixture f;
	f.Populate(1);

	Autosave::Rotation rotation(f.newest, 4);
	ASSERT_TRUE(rotation.Begin());
	Write(f.newest, "new");
	rotation.Commit();

	EXPECT_EQ(Read(f.newest), "new");
	EXPECT_EQ(Read(f.At(2)), "gen1");
	EXPECT_EQ(Snapshot(f.dir.Dir()).size(), 2u);
}

TEST(AutosaveRotation, AGapInTheHistoryIsKept)
{
	Fixture f;
	Write(f.newest, "gen1");
	Write(f.At(3), "gen3");

	Autosave::Rotation rotation(f.newest, 4);
	ASSERT_TRUE(rotation.Begin());
	Write(f.newest, "new");
	rotation.Commit();

	EXPECT_EQ(Read(f.newest), "new");
	EXPECT_EQ(Read(f.At(2)), "gen1");
	EXPECT_FALSE(f.Has(f.At(3)));
	EXPECT_EQ(Read(f.At(4)), "gen3");
}

TEST(AutosaveRotation, KeepOneReplacesTheOnlyAutosaveWithoutLeavingABackup)
{
	Fixture f;
	f.Populate(1);

	Autosave::Rotation rotation(f.newest, 1);
	ASSERT_TRUE(rotation.Begin());
	EXPECT_FALSE(f.Has(f.newest));
	EXPECT_EQ(Read(f.Drop(1)), "gen1");
	Write(f.newest, "new");
	rotation.Commit();

	EXPECT_EQ(Read(f.newest), "new");
	EXPECT_EQ(Snapshot(f.dir.Dir()).size(), 1u);
}

TEST(AutosaveRotation, CommitDeletesAutosavesPastTheKeepCountButBeginDoesNot)
{
	Fixture f;
	f.Populate(5);

	Autosave::Rotation rotation(f.newest, 2);
	ASSERT_TRUE(rotation.Begin());
	// Still there: a save that fails must not have cost the user states.
	EXPECT_TRUE(f.Has(f.At(4)));
	EXPECT_TRUE(f.Has(f.At(5)));
	Write(f.newest, "new");
	rotation.Commit();

	EXPECT_EQ(Read(f.newest), "new");
	EXPECT_EQ(Read(f.At(2)), "gen1");
	EXPECT_FALSE(f.Has(f.At(3)));
	EXPECT_FALSE(f.Has(f.At(4)));
	EXPECT_FALSE(f.Has(f.At(5)));
	EXPECT_EQ(Snapshot(f.dir.Dir()).size(), 2u);
}

TEST(AutosaveRotation, KeepIsClampedToOneThroughFive)
{
	Fixture f;
	f.Populate(5);
	{
		Autosave::Rotation rotation(f.newest, 99);
		ASSERT_TRUE(rotation.Begin());
		Write(f.newest, "new");
		rotation.Commit();
	}
	EXPECT_EQ(Read(f.At(5)), "gen4");
	EXPECT_EQ(Snapshot(f.dir.Dir()).size(), 5u);

	Fixture g;
	g.Populate(3);
	{
		Autosave::Rotation rotation(g.newest, -4);
		ASSERT_TRUE(rotation.Begin());
		Write(g.newest, "new");
		rotation.Commit();
	}
	// Keep 1: only the new autosave remains.
	EXPECT_EQ(Snapshot(g.dir.Dir()).size(), 1u);
	EXPECT_EQ(Read(g.newest), "new");
}

TEST(AutosaveRotation, AStaleSetAsideFileFromAnInterruptedRunIsRemoved)
{
	// Their slots are filled again (the run got as far as moving the next autosave up), so what they hold
	// was already due to be dropped.
	Fixture f;
	f.Populate(3);
	Write(f.At(5), "gen5");
	Write(f.Drop(3), "stale");
	Write(f.Drop(5), "stale");

	Autosave::Rotation rotation(f.newest, 3);
	ASSERT_TRUE(rotation.Begin());
	EXPECT_FALSE(f.Has(f.Drop(5)));
	EXPECT_EQ(Read(f.At(5)), "gen5"); // past keep, but only a Commit removes it
	Write(f.newest, "new");
	rotation.Commit();
	EXPECT_FALSE(f.Has(f.Drop(3)));
	EXPECT_EQ(Snapshot(f.dir.Dir()).size(), 3u);
}

TEST(AutosaveRotation, TheOnlyAutosaveSetAsideByACrashedRunComesBack)
{
	// keep 1: the run set the autosave aside as .drop and died before the new one took its place. Nothing is at
	// the newest name, so the .drop is the only autosave there is.
	Fixture f;
	Write(f.Drop(1), "the only autosave");

	Autosave::Rotation rotation(f.newest, 1);
	ASSERT_TRUE(rotation.Begin());
	rotation.Rollback(); // this run's save failed too
	EXPECT_EQ(Read(f.newest), "the only autosave");
	EXPECT_FALSE(f.Has(f.Drop(1)));
}

TEST(AutosaveRotation, ASetAsideFileWhoseSlotIsEmptyIsPutBackWhateverTheKeepCount)
{
	// keep 3: the oldest was set aside and the run died before anything moved up into its place.
	Fixture f;
	f.Populate(2);
	Write(f.Drop(3), "gen3");

	Autosave::Rotation rotation(f.newest, 3);
	ASSERT_TRUE(rotation.Begin());
	Write(f.newest, "new");
	rotation.Commit();

	// Nothing was lost: the three newest are the new one, gen1 and gen2, and gen3 was due to go.
	EXPECT_EQ(Read(f.At(1)), "new");
	EXPECT_EQ(Read(f.At(2)), "gen1");
	EXPECT_EQ(Read(f.At(3)), "gen2");
	EXPECT_EQ(Snapshot(f.dir.Dir()).size(), 3u);

	Fixture g;
	g.Populate(2);
	Write(g.Drop(3), "gen3");
	Autosave::Rotation rolled_back(g.newest, 3);
	ASSERT_TRUE(rolled_back.Begin());
	rolled_back.Rollback();
	EXPECT_EQ(Read(g.At(3)), "gen3");
	EXPECT_EQ(Snapshot(g.dir.Dir()).size(), 3u);
}

TEST(AutosaveRotation, ACrashedKeepOneSaveThatFailsAgainLosesNothing)
{
	Fixture f;
	Write(f.Drop(1), "the only autosave");

	std::string error;
	const auto result = Autosave::RotatedSave(
		f.newest, 1, [](const std::string&, std::string* why) {
			*why = "disk full";
			return false;
		},
		&error);
	EXPECT_EQ(result, Autosave::SaveResult::SaveFailed);
	EXPECT_EQ(Read(f.newest), "the only autosave");
	EXPECT_EQ(Snapshot(f.dir.Dir()).size(), 1u);
}

TEST(AutosaveRotation, RollbackPutsEverythingBackAndRemovesTheHalfWrittenFile)
{
	Fixture f;
	f.Populate(3);
	const auto before = Snapshot(f.dir.Dir());

	Autosave::Rotation rotation(f.newest, 3);
	ASSERT_TRUE(rotation.Begin());
	Write(f.newest, "half a sta");
	rotation.Rollback();

	EXPECT_EQ(Snapshot(f.dir.Dir()), before);
	EXPECT_FALSE(rotation.IsOpen());
}

TEST(AutosaveRotation, RollbackWithKeepOneRestoresThePreviousAutosave)
{
	Fixture f;
	f.Populate(1);

	Autosave::Rotation rotation(f.newest, 1);
	ASSERT_TRUE(rotation.Begin());
	Write(f.newest, "half");
	rotation.Rollback();

	EXPECT_EQ(Read(f.newest), "gen1");
	EXPECT_EQ(Snapshot(f.dir.Dir()).size(), 1u);
}

TEST(AutosaveRotation, RollbackWithNoPreviousAutosaveRemovesTheNewFile)
{
	Fixture f;
	Autosave::Rotation rotation(f.newest, 3);
	ASSERT_TRUE(rotation.Begin());
	Write(f.newest, "half");
	rotation.Rollback();
	EXPECT_TRUE(Snapshot(f.dir.Dir()).empty());
}

TEST(AutosaveRotation, RollbackKeepsAutosavesPastTheKeepCount)
{
	Fixture f;
	f.Populate(5);
	const auto before = Snapshot(f.dir.Dir());

	Autosave::Rotation rotation(f.newest, 2);
	ASSERT_TRUE(rotation.Begin());
	rotation.Rollback();
	EXPECT_EQ(Snapshot(f.dir.Dir()), before);
}

TEST(AutosaveRotation, DestroyedWithoutCommitIsARollback)
{
	Fixture f;
	f.Populate(3);
	const auto before = Snapshot(f.dir.Dir());
	{
		Autosave::Rotation rotation(f.newest, 3);
		ASSERT_TRUE(rotation.Begin());
		Write(f.newest, "half");
	}
	EXPECT_EQ(Snapshot(f.dir.Dir()), before);
}

TEST(AutosaveRotation, CommitAfterRollbackAndRollbackAfterCommitDoNothing)
{
	Fixture f;
	f.Populate(2);
	Autosave::Rotation rotation(f.newest, 3);
	ASSERT_TRUE(rotation.Begin());
	Write(f.newest, "new");
	rotation.Commit();
	const auto after = Snapshot(f.dir.Dir());
	rotation.Rollback();
	rotation.Commit();
	EXPECT_EQ(Snapshot(f.dir.Dir()), after);
}

// Fails each rename of Begin() in turn; the folder must come back exactly as it was.
TEST(AutosaveRotation, AFailedStepUndoesTheStepsBeforeIt)
{
	for (const int keep : {1, 2, 3, 4, 5})
	{
		// Count the renames of a clean run.
		int total_renames = 0;
		{
			Fixture f;
			f.Populate(keep);
			FailingOps ops(0);
			Autosave::Rotation rotation(f.newest, keep, ops);
			ASSERT_TRUE(rotation.Begin());
			total_renames = ops.Renames();
			rotation.Rollback();
		}
		ASSERT_GE(total_renames, 1);

		for (int fail_at = 1; fail_at <= total_renames; fail_at++)
		{
			Fixture f;
			f.Populate(keep);
			const auto before = Snapshot(f.dir.Dir());

			FailingOps ops(fail_at);
			Autosave::Rotation rotation(f.newest, keep, ops);
			EXPECT_FALSE(rotation.Begin()) << "keep " << keep << " failing rename " << fail_at;
			EXPECT_FALSE(rotation.IsOpen());
			EXPECT_EQ(Snapshot(f.dir.Dir()), before) << "keep " << keep << " failing rename " << fail_at;
		}
	}
}

TEST(AutosaveRotation, AFailedStepWithAGapInTheHistoryUndoesToo)
{
	Fixture f;
	Write(f.newest, "gen1");
	Write(f.At(3), "gen3");
	Write(f.At(5), "gen5");
	const auto before = Snapshot(f.dir.Dir());

	// keep 5: oldest->drop, 4 absent, 3->4, 2 absent, newest->2.
	for (int fail_at = 1; fail_at <= 3; fail_at++)
	{
		FailingOps ops(fail_at);
		Autosave::Rotation rotation(f.newest, 5, ops);
		EXPECT_FALSE(rotation.Begin()) << fail_at;
		EXPECT_EQ(Snapshot(f.dir.Dir()), before) << fail_at;
	}
}

TEST(AutosaveRotation, ANameThatCannotBeRotatedIsRefused)
{
	ScopedTempDir dir;
	Autosave::Rotation rotation(dir.File("state.bin"), 3);
	EXPECT_FALSE(rotation.Begin());
	Autosave::Rotation empty("", 3);
	EXPECT_FALSE(empty.Begin());
}

TEST(AutosaveSave, SavesAndRotates)
{
	Fixture f;
	f.Populate(2);
	int calls = 0;
	std::string error;
	const auto result = Autosave::RotatedSave(
		f.newest, 3,
		[&](const std::string& path, std::string*) {
			calls++;
			Write(path, "new");
			return true;
		},
		&error);

	EXPECT_EQ(result, Autosave::SaveResult::Saved);
	EXPECT_EQ(calls, 1);
	EXPECT_EQ(Read(f.newest), "new");
	EXPECT_EQ(Read(f.At(2)), "gen1");
	EXPECT_EQ(Read(f.At(3)), "gen2");
}

TEST(AutosaveSave, ASaveThatFailsWithAnErrorLosesNothing)
{
	Fixture f;
	f.Populate(3);
	const auto before = Snapshot(f.dir.Dir());
	std::string error;
	const auto result = Autosave::RotatedSave(
		f.newest, 3,
		[](const std::string&, std::string* why) {
			*why = "disk full";
			return false;
		},
		&error);

	EXPECT_EQ(result, Autosave::SaveResult::SaveFailed);
	EXPECT_EQ(error, "disk full");
	EXPECT_EQ(Snapshot(f.dir.Dir()), before);
}

TEST(AutosaveSave, ASaveThatLeavesHalfAFileLosesNothingAndLeavesNoJunk)
{
	Fixture f;
	f.Populate(3);
	const auto before = Snapshot(f.dir.Dir());
	const auto result = Autosave::RotatedSave(f.newest, 3, [](const std::string& path, std::string* why) {
		Write(path, "half");
		*why = "write error";
		return false;
	});

	EXPECT_EQ(result, Autosave::SaveResult::SaveFailed);
	EXPECT_EQ(Snapshot(f.dir.Dir()), before);
}

TEST(AutosaveSave, ASaveThatClaimsSuccessButWritesNothingIsAFailure)
{
	Fixture f;
	f.Populate(3);
	const auto before = Snapshot(f.dir.Dir());
	std::string error;
	const auto result = Autosave::RotatedSave(
		f.newest, 3, [](const std::string&, std::string*) { return true; }, &error);

	EXPECT_EQ(result, Autosave::SaveResult::SaveFailed);
	EXPECT_FALSE(error.empty());
	EXPECT_EQ(Snapshot(f.dir.Dir()), before);
}

// Fails each move in turn, the new autosave's own into its place included.
TEST(AutosaveSave, AFailedMoveLosesNothingAndLeavesNoJunk)
{
	// keep 3: oldest->drop, 2->3, newest->2, the new one->newest.
	for (int fail_at = 1; fail_at <= 4; fail_at++)
	{
		Fixture f;
		f.Populate(3);
		const auto before = Snapshot(f.dir.Dir());
		FailingOps ops(fail_at);
		std::string error;
		const auto result = Autosave::RotatedSave(
			f.newest, 3,
			[](const std::string& path, std::string*) {
				Write(path, "new");
				return true;
			},
			&error, ops);

		EXPECT_EQ(result, Autosave::SaveResult::RotationFailed) << fail_at;
		EXPECT_FALSE(error.empty()) << fail_at;
		EXPECT_EQ(Snapshot(f.dir.Dir()), before) << fail_at;
	}
}

// The program can be ended while the save is written, which takes a second or more on a phone.
TEST(AutosaveSave, TheOthersStayWhereTheyAreUntilTheNewOneIsWritten)
{
	for (const int keep : {1, 3})
	{
		Fixture f;
		f.Populate(3);
		const auto before = Snapshot(f.dir.Dir());
		std::map<std::string, std::string> during;
		const auto result = Autosave::RotatedSave(f.newest, keep, [&](const std::string& path, std::string*) {
			Write(path, "new");
			during = Snapshot(f.dir.Dir());
			during.erase(fs::path(path).filename().string());
			return true;
		});

		EXPECT_EQ(during, before) << "keep " << keep;
		EXPECT_EQ(result, Autosave::SaveResult::Saved);
		EXPECT_EQ(Read(f.newest), "new");
		EXPECT_EQ(Snapshot(f.dir.Dir()).size(), static_cast<size_t>(keep));
	}
}

TEST(AutosaveSave, DeletesTheUnfinishedFilesOfARunThatEndedDuringASave)
{
	Fixture f;
	f.Populate(1);
	Write(f.newest + ".a1b2c3.part", "half");
	Write(f.newest + ".new.d4e5f6.part", "half");
	const std::string slot = f.dir.File("SLUS-12345 (ABCD1234).01.p2s.a1b2c3.part");
	Write(slot, "a numbered slot that may be being written");

	ASSERT_EQ(Autosave::RotatedSave(f.newest, 3,
				  [](const std::string& path, std::string*) {
					  Write(path, "new");
					  return true;
				  }),
		Autosave::SaveResult::Saved);
	EXPECT_TRUE(f.Has(slot));
	EXPECT_EQ(Snapshot(f.dir.Dir()).size(), 3u); // that one, the new autosave and the one before it
}

TEST(AutosaveSave, NoGameNameIsNoGame)
{
	EXPECT_EQ(Autosave::RotatedSave("", 3, [](const std::string&, std::string*) { return true; }), Autosave::SaveResult::NoGame);
}

TEST(AutosaveSave, WorksTwentyTimesInARowKeepingTheLastThree)
{
	Fixture f;
	for (int i = 1; i <= 20; i++)
	{
		const std::string content = "gen" + std::to_string(i);
		ASSERT_EQ(Autosave::RotatedSave(f.newest, 3,
					  [&](const std::string& path, std::string*) {
						  Write(path, content);
						  return true;
					  }),
			Autosave::SaveResult::Saved);
	}
	EXPECT_EQ(Read(f.newest), "gen20");
	EXPECT_EQ(Read(f.At(2)), "gen19");
	EXPECT_EQ(Read(f.At(3)), "gen18");
	EXPECT_EQ(Snapshot(f.dir.Dir()).size(), 3u);
}

namespace
{
	// Plays `seconds` of one second frames; true if the timer was due at the last of them.
	bool Play(Autosave::IntervalTimer& timer, int seconds, int interval_minutes)
	{
		bool due = false;
		for (int i = 0; i < seconds; i++)
			due = timer.Advance(1.0, interval_minutes);
		return due;
	}
} // namespace

TEST(AutosaveTimer, IsOffAtZeroMinutes)
{
	Autosave::IntervalTimer timer;
	for (int i = 0; i < 100000; i++)
		ASSERT_FALSE(timer.Advance(1.0, 0));
	EXPECT_EQ(timer.Elapsed(), 0.0);
}

TEST(AutosaveTimer, IsDueOnceTheIntervalHasPassed)
{
	Autosave::IntervalTimer timer;
	EXPECT_FALSE(Play(timer, 119, 2));
	EXPECT_FALSE(timer.Advance(0.5, 2));
	EXPECT_TRUE(timer.Advance(0.5, 2));
}

TEST(AutosaveTimer, TimeNotRunningDoesNotCount)
{
	Autosave::IntervalTimer timer;
	// A ten minute pause before the first frame back counts for nothing.
	EXPECT_FALSE(timer.Advance(600.0, 1));
	EXPECT_EQ(timer.Elapsed(), 0.0);
	EXPECT_FALSE(Play(timer, 59, 1));
	// None of these is a frame gap.
	EXPECT_FALSE(timer.Advance(Autosave::IntervalTimer::MAX_COUNTED_GAP_SECONDS + 0.001, 1));
	EXPECT_FALSE(timer.Advance(3600.0, 1));
	EXPECT_FALSE(timer.Advance(-5.0, 1));
	EXPECT_TRUE(timer.Advance(1.0, 1));
}

TEST(AutosaveTimer, AFinishedSaveRestartsTheInterval)
{
	Autosave::IntervalTimer timer;
	ASSERT_TRUE(Play(timer, 300, 5));
	timer.OnResult(Autosave::SaveResult::Saved, 5);
	EXPECT_EQ(timer.Elapsed(), 0.0);
	EXPECT_FALSE(Play(timer, 299, 5));
	EXPECT_TRUE(Play(timer, 1, 5));
}

TEST(AutosaveTimer, AFailedSaveWaitsAWholeInterval)
{
	Autosave::IntervalTimer timer;
	for (const auto result : {Autosave::SaveResult::SaveFailed, Autosave::SaveResult::RotationFailed, Autosave::SaveResult::NoGame})
	{
		Play(timer, 100, 5);
		timer.OnResult(result, 5);
		EXPECT_EQ(timer.Elapsed(), 0.0);
	}
}

TEST(AutosaveTimer, ARefusedSaveBecauseTheCardIsBusyRetriesAfterThirtySeconds)
{
	Autosave::IntervalTimer timer;
	ASSERT_TRUE(Play(timer, 600, 10));
	timer.OnResult(Autosave::SaveResult::CardBusy, 10);
	// Not another 10 minutes: due again after 30 more seconds of play.
	EXPECT_FALSE(Play(timer, 29, 10));
	EXPECT_TRUE(Play(timer, 1, 10));

	// And again every 30 seconds while the card stays busy.
	timer.OnResult(Autosave::SaveResult::CardBusy, 10);
	EXPECT_FALSE(Play(timer, 29, 10));
	EXPECT_TRUE(Play(timer, 1, 10));
}

TEST(AutosaveTimer, ABusyRetryNeverWaitsLongerThanTheInterval)
{
	Autosave::IntervalTimer timer;
	// A one minute interval and a thirty second retry: due thirty seconds on.
	timer.OnResult(Autosave::SaveResult::CardBusy, 1);
	EXPECT_FALSE(Play(timer, 29, 1));
	EXPECT_TRUE(Play(timer, 1, 1));
}

TEST(AutosaveTimer, ChangingTheIntervalTakesEffectAtOnce)
{
	Autosave::IntervalTimer timer;
	EXPECT_FALSE(Play(timer, 100, 30));
	// Lowered to one minute while 100 seconds have already run: due now.
	EXPECT_TRUE(timer.Advance(1.0, 1));
}

namespace
{
	void SetFileTime(const std::string& path, std::time_t t)
	{
		const auto system_now = std::chrono::system_clock::now();
		const auto file_now = fs::file_time_type::clock::now();
		fs::last_write_time(path, file_now + (std::chrono::system_clock::from_time_t(t) - system_now));
	}
} // namespace

TEST(AutosaveList, ListsWhatExistsNewestFirstWithTimes)
{
	Fixture f;
	Write(f.newest, "a");
	Write(f.At(2), "bb");
	Write(f.At(4), "cccc");
	Write(f.Drop(4), "not listed");
	Write(f.dir.File("SLUS-12345 (ABCD1234).01.p2s"), "a numbered slot is not an autosave");
	const std::time_t base = 1'700'000'000;
	SetFileTime(f.newest, base);
	SetFileTime(f.At(2), base - 600);
	SetFileTime(f.At(4), base - 1800);

	const auto entries = Autosave::List(f.newest);
	ASSERT_EQ(entries.size(), 3u);
	EXPECT_EQ(entries[0].index, 1);
	EXPECT_EQ(entries[0].path, f.newest);
	EXPECT_EQ(entries[0].size, 1);
	EXPECT_EQ(entries[1].index, 2);
	EXPECT_EQ(entries[1].path, f.At(2));
	EXPECT_EQ(entries[2].index, 4);
	EXPECT_EQ(entries[2].size, 4);
	EXPECT_NEAR(static_cast<double>(entries[0].modified), static_cast<double>(base), 2.0);
	EXPECT_NEAR(static_cast<double>(entries[1].modified), static_cast<double>(base - 600), 2.0);
	EXPECT_NEAR(static_cast<double>(entries[2].modified), static_cast<double>(base - 1800), 2.0);
}

TEST(AutosaveList, ASetAsideAutosaveWhoseSlotIsEmptyIsPutBackAndListed)
{
	Fixture f;
	Write(f.Drop(1), "the only autosave");
	Write(f.Drop(2), "older");
	Write(f.At(2), "slot two is filled, so its .drop is not an autosave");

	const auto entries = Autosave::List(f.newest);
	ASSERT_EQ(entries.size(), 2u);
	EXPECT_EQ(entries[0].index, 1);
	EXPECT_EQ(Read(entries[0].path), "the only autosave");
	EXPECT_EQ(entries[1].index, 2);
	EXPECT_EQ(Read(entries[1].path), "slot two is filled, so its .drop is not an autosave");
	EXPECT_FALSE(f.Has(f.Drop(1)));
	EXPECT_TRUE(f.Has(f.Drop(2))); // a read-only listing never deletes
}

TEST(AutosaveList, LeavesTheFilesOfARotationThatIsRunningAlone)
{
	// While the autosaves move, one sits at .drop with its slot empty, which is not a crash.
	Fixture f;
	Write(f.newest, "previous");
	Autosave::Rotation rotation(f.newest, 1);
	ASSERT_TRUE(rotation.Begin());

	EXPECT_TRUE(Autosave::List(f.newest).empty());
	EXPECT_TRUE(f.Has(f.Drop(1)));
	EXPECT_FALSE(f.Has(f.newest));

	rotation.Rollback();
	EXPECT_EQ(Read(f.newest), "previous");
	ASSERT_EQ(Autosave::List(f.newest).size(), 1u);
}

TEST(AutosaveList, AFolderIsRecoveredForEveryGameInIt)
{
	ScopedTempDir dir;
	const std::string one = dir.File("SLUS-12345 (ABCD1234).autosave.p2s");
	const std::string other = dir.File("SLES-54321 (1234ABCD).autosave.p2s");
	const std::string slot = dir.File("SLUS-12345 (ABCD1234).01.p2s.backup");
	WriteState(one + ".new", "one");
	Write(Autosave::FileNameAt(other, 3) + ".drop", "other");
	Write(slot, "a numbered slot's");

	Autosave::RecoverFolder(dir.Dir());
	EXPECT_EQ(ReadState(one), "one");
	EXPECT_EQ(Read(Autosave::FileNameAt(other, 3)), "other");
	EXPECT_EQ(Read(slot), "a numbered slot's");
	EXPECT_EQ(Snapshot(dir.Dir()).size(), 3u);
}

// The program was ended after the older ones had moved and before the new one did.
TEST(AutosaveList, ANewAutosaveWhosePlaceIsEmptyIsPutThere)
{
	Fixture f;
	WriteState(f.New(), "new");
	Write(f.At(2), "gen1");
	Write(f.At(3), "gen2");
	Write(f.Drop(3), "gen3");

	EXPECT_EQ(Listed(f.newest), (Contents{"new", "gen1", "gen2"}));
	EXPECT_TRUE(f.Has(f.newest));
	EXPECT_FALSE(f.Has(f.New()));
	EXPECT_TRUE(f.Has(f.Drop(3))); // a listing never deletes
}

// The program was ended before the older ones had all made room.
TEST(AutosaveList, ANewAutosaveComesBeforeTheOnesStillInPlace)
{
	Fixture f;
	WriteState(f.New(), "new");
	f.Populate(3);
	EXPECT_EQ(Listed(f.newest), (Contents{"new", "gen1", "gen2", "gen3"}));

	Fixture gap; // 3 is the one that was at 2
	WriteState(gap.New(), "new");
	gap.Populate(1);
	Write(gap.At(3), "gen2");
	Write(gap.Drop(3), "gen3");
	EXPECT_EQ(Listed(gap.newest), (Contents{"new", "gen1", "gen2"}));

	Fixture one; // keep 1
	WriteState(one.New(), "new");
	Write(one.Drop(1), "gen1");
	EXPECT_EQ(Listed(one.newest), (Contents{"new", "gen1"}));

	Fixture full;
	WriteState(full.New(), "new");
	full.Populate(5);
	EXPECT_EQ(Listed(full.newest), (Contents{"new", "gen1", "gen2", "gen3", "gen4"}));
	EXPECT_EQ(Read(full.Drop(5)), "gen5"); // until the next save
}

// A power cut can leave the name and not all of what was written. That file is no state, and stays as it is.
TEST(AutosaveList, ANewAutosaveThatIsNotCompleteIsNotOne)
{
	Fixture f;
	WriteState(f.New(), std::string(5000, 'x') + "end");
	const std::string state = Read(f.New());
	std::string damaged = state;
	const size_t end = state.rfind("xend");
	ASSERT_NE(end, std::string::npos);
	damaged[end] = 'y';
	f.Populate(2);

	for (const std::string& content : {std::string(), state.substr(0, state.size() / 2), state.substr(0, state.size() - 1), damaged})
	{
		Write(f.New(), content);
		EXPECT_EQ(Listed(f.newest), (Contents{"gen1", "gen2"})) << content.size();
		EXPECT_EQ(Read(f.New()), content);
	}
	Write(f.New(), state);
	EXPECT_EQ(Listed(f.newest).size(), 3u);
}

// Once the new autosave is complete, the program can be ended at any step, and once more at any step of putting it in
// place. The new one is always the newest after that, and only one that was due to go is gone.
TEST(AutosaveList, EndedAtAnyStepTheNewAutosaveIsTheNewest)
{
	for (const int keep : {1, 2, 3, 4, 5})
	{
		bool ended = true;
		for (int steps = 0; ended; steps++)
		{
			bool ended_again = true;
			for (int more_steps = 0; ended_again; more_steps++)
			{
				Fixture f;
				f.Populate(keep);
				EndedOps ops(steps);
				Autosave::RotatedSave(
					f.newest, keep,
					[](const std::string& path, std::string*) {
						WriteState(path, "new");
						return true;
					},
					nullptr, ops);
				ended = ops.Ended();

				// The next run ends too, after it tidied up and before it wrote anything.
				EndedOps again(more_steps);
				Autosave::RotatedSave(
					f.newest, keep, [](const std::string&, std::string*) { return false; }, nullptr, again);
				ended_again = again.Ended();

				Contents expected{"new"};
				for (int n = 1; n < keep; n++)
					expected.push_back("gen" + std::to_string(n));
				Contents listed = Listed(f.newest);
				ASSERT_GE(listed.size(), expected.size()) << "keep " << keep << " ended after " << steps << " and " << more_steps;
				listed.resize(expected.size());
				EXPECT_EQ(listed, expected) << "keep " << keep << " ended after " << steps << " and " << more_steps;
			}
		}
	}
}

TEST(AutosaveSave, ANewAutosaveLeftByARunThatEndedIsNotWrittenOver)
{
	Fixture f;
	WriteState(f.New(), "left");
	f.Populate(2);
	EXPECT_EQ(Autosave::RotatedSave(f.newest, 2, [](const std::string&, std::string*) { return false; }),
		Autosave::SaveResult::SaveFailed);
	EXPECT_EQ(Listed(f.newest), (Contents{"left", "gen1", "gen2"}));

	Fixture g;
	WriteState(g.New(), "left");
	g.Populate(2);
	EXPECT_EQ(Autosave::RotatedSave(g.newest, 3,
				  [](const std::string& path, std::string*) {
					  WriteState(path, "new");
					  return true;
				  }),
		Autosave::SaveResult::Saved);
	EXPECT_EQ(Listed(g.newest), (Contents{"new", "left", "gen1"}));
	EXPECT_EQ(Snapshot(g.dir.Dir()).size(), 3u);
}

// Then nothing is written either, which would be over the one that is complete.
TEST(AutosaveSave, ANewAutosaveThatCannotBePutInPlaceIsKept)
{
	for (int fail_at = 1; fail_at <= 3; fail_at++) // 2->3, newest->2, the new one->newest
	{
		Fixture f;
		WriteState(f.New(), "left");
		f.Populate(2);
		FailingOps ops(fail_at);
		std::string error;
		EXPECT_EQ(Autosave::RotatedSave(
					  f.newest, 3, [](const std::string&, std::string*) { return false; }, &error, ops),
			Autosave::SaveResult::RotationFailed)
			<< fail_at;
		EXPECT_FALSE(error.empty()) << fail_at;
		EXPECT_EQ(Read(f.newest), "gen1") << fail_at;
		EXPECT_EQ(ReadState(f.New()), "left") << fail_at;
		EXPECT_EQ(Listed(f.newest), (Contents{"left", "gen1", "gen2"})) << fail_at;
	}
}

// Complete and not yet in place is also how the new one looks for a moment in every save.
TEST(AutosaveSave, AListingLeavesTheNewAutosaveToTheSaveThatWritesIt)
{
	Fixture f;
	f.Populate(2);
	Contents during;
	EXPECT_EQ(Autosave::RotatedSave(f.newest, 3,
				  [&](const std::string& path, std::string*) {
					  WriteState(path, "new");
					  during = Listed(f.newest);
					  return true;
				  }),
		Autosave::SaveResult::Saved);
	EXPECT_EQ(during, (Contents{"gen1", "gen2"}));
	EXPECT_EQ(Listed(f.newest), (Contents{"new", "gen1", "gen2"}));

	// Once the save is over, also one that failed, a listing puts back what it finds.
	Autosave::RotatedSave(f.newest, 3, [](const std::string&, std::string*) { return false; });
	WriteState(f.New(), "left");
	EXPECT_EQ(Listed(f.newest), (Contents{"left", "new", "gen1", "gen2"}));
}

namespace
{
	// A run of a game whose autosaves hold what the test gives them.
	struct GameRun
	{
		explicit GameRun(Fixture& fixture)
			: f(fixture)
		{
		}

		Autosave::SaveResult Save(const std::string& content, int keep, bool interim, u32 frame,
			Catalog::FileOps& ops = Catalog::GetRealFileOps())
		{
			return session.Save(
				f.newest, keep, interim, frame,
				[&](const std::string& path, std::string*) {
					writes++;
					WriteState(path, content);
					return true;
				},
				nullptr, ops);
		}

		Fixture& f;
		Autosave::Session session;
		int writes = 0;
	};
	constexpr bool INTERIM = true;
	constexpr bool LASTING = false;
} // namespace

// The app goes out of sight again and again while a game is open.
TEST(AutosaveSession, LooksAtAnotherAppCostNoOlderAutosave)
{
	for (const int keep : {1, 2, 3, 4})
	{
		Fixture f;
		f.Populate(keep);
		Contents older;
		for (int n = 1; n <= keep; n++)
			older.push_back("gen" + std::to_string(n));
		const auto with_older = [&](Contents contents) {
			contents.insert(contents.end(), older.begin(), older.end());
			return contents;
		};

		GameRun run(f);
		for (const u32 look : {1, 2, 3, 4, 5, 6})
		{
			const std::string content = "look" + std::to_string(look);
			EXPECT_EQ(run.Save(content, keep, INTERIM, look * 1000), Autosave::SaveResult::Saved);
			EXPECT_EQ(Listed(f.newest), with_older({content})) << "keep " << keep;
		}

		// Closing the game writes the autosave it would have written without them.
		EXPECT_EQ(run.Save("exit", keep, LASTING, 9000), Autosave::SaveResult::Saved);
		EXPECT_EQ(Listed(f.newest), with_older({"exit"})) << "keep " << keep;

		// That one is not replaced, and the count is kept again.
		EXPECT_EQ(run.Save("next", keep, LASTING, 10000), Autosave::SaveResult::Saved);
		Contents expected{"next", "exit"};
		expected.insert(expected.end(), older.begin(), older.end());
		expected.resize(keep);
		EXPECT_EQ(Listed(f.newest), expected) << "keep " << keep;
	}
}

TEST(AutosaveSession, NothingIsWrittenUntilTheGameHasRun)
{
	Fixture f;
	f.Populate(2);
	GameRun run(f);
	EXPECT_EQ(run.Save("interval", 3, LASTING, 500), Autosave::SaveResult::Saved);
	EXPECT_EQ(run.Save("look", 3, INTERIM, 500), Autosave::SaveResult::Saved);
	EXPECT_EQ(run.writes, 1);
	EXPECT_EQ(run.Save("next", 3, LASTING, 501), Autosave::SaveResult::Saved);
	EXPECT_EQ(run.writes, 2);
	EXPECT_EQ(Listed(f.newest), (Contents{"next", "interval", "gen1"})); // the look did not make it interim

	// One that was deleted meanwhile is not there to be left as it is.
	fs::remove(f.newest);
	EXPECT_EQ(run.Save("again", 3, LASTING, 501), Autosave::SaveResult::Saved);
	EXPECT_EQ(ReadState(f.newest), "again");

	// The frame count of another game says nothing about this one.
	Fixture other;
	EXPECT_EQ(run.session.Save(other.newest, 3, LASTING, 501,
				  [](const std::string& path, std::string*) {
					  WriteState(path, "other");
					  return true;
				  }),
		Autosave::SaveResult::Saved);
	EXPECT_EQ(Listed(other.newest), Contents{"other"});
}

// The player comes back only to close the game: the autosave from when he left is the one of the exit.
TEST(AutosaveSession, AnInterimAutosaveThatIsTheLastOneStays)
{
	Fixture closed;
	closed.Populate(1);
	GameRun run(closed);
	run.Save("look", 3, INTERIM, 700);
	EXPECT_EQ(run.Save("exit", 3, LASTING, 700), Autosave::SaveResult::Saved);
	EXPECT_EQ(run.writes, 1);
	run.Save("later", 3, LASTING, 800);
	EXPECT_EQ(Listed(closed.newest), (Contents{"later", "look", "gen1"}));

	// The next run of the game does not write over it either.
	Fixture ended;
	GameRun first(ended);
	first.Save("look", 3, INTERIM, 700);
	first.session.End();
	first.Save("next run", 3, INTERIM, 700);
	EXPECT_EQ(Listed(ended.newest), (Contents{"next run", "look"}));
}

// Another game was put in the drive.
TEST(AutosaveSession, AnotherGamesAutosaveIsNotReplaced)
{
	Fixture f;
	Fixture other;
	other.Populate(2);
	GameRun run(f);
	run.Save("look", 3, INTERIM, 100);
	EXPECT_EQ(run.session.Save(other.newest, 3, INTERIM, 200,
				  [](const std::string& path, std::string*) {
					  WriteState(path, "other");
					  return true;
				  }),
		Autosave::SaveResult::Saved);
	EXPECT_EQ(Listed(other.newest), (Contents{"other", "gen1", "gen2"}));
	EXPECT_EQ(Listed(f.newest), Contents{"look"});
}

TEST(AutosaveSession, AnAutosaveThatFailsLeavesTheInterimOne)
{
	Fixture f;
	f.Populate(2);
	GameRun run(f);
	run.Save("look", 3, INTERIM, 100);

	EXPECT_EQ(run.session.Save(f.newest, 3, INTERIM, 200, [](const std::string& path, std::string*) {
		Write(path, "half");
		return false;
	}),
		Autosave::SaveResult::SaveFailed);
	EXPECT_EQ(Listed(f.newest), (Contents{"look", "gen1", "gen2"}));

	FailingOps ops(1);
	EXPECT_EQ(run.Save("lost", 3, INTERIM, 200, ops), Autosave::SaveResult::RotationFailed);
	EXPECT_EQ(Listed(f.newest), (Contents{"look", "gen1", "gen2"}));
	EXPECT_FALSE(f.Has(f.New()));

	// Neither counts as saved, and the interim one is still the one to replace.
	EXPECT_EQ(run.Save("later", 3, INTERIM, 200), Autosave::SaveResult::Saved);
	EXPECT_EQ(Listed(f.newest), (Contents{"later", "gen1", "gen2"}));
}

// The program is ended at any step of an autosave that takes the place of an interim one.
TEST(AutosaveSession, EndedAtAnyStepNoOlderAutosaveIsLost)
{
	bool ended = true;
	int steps = 0;
	for (; ended; steps++)
	{
		Fixture f;
		f.Populate(2);
		GameRun run(f);
		run.Save("look", 2, INTERIM, 100);
		EndedOps ops(steps);
		run.Save("later", 2, INTERIM, 200, ops);
		ended = ops.Ended();

		Contents listed = Listed(f.newest);
		ASSERT_GE(listed.size(), 3u) << steps;
		EXPECT_EQ(listed.front(), "later") << steps;
		listed.erase(listed.begin(), listed.end() - 2);
		EXPECT_EQ(listed, (Contents{"gen1", "gen2"})) << steps;
	}
	EXPECT_GT(steps, 1);
}

TEST(AutosaveList, IsEmptyWithoutFilesOrAName)
{
	Fixture f;
	EXPECT_TRUE(Autosave::List(f.newest).empty());
	EXPECT_TRUE(Autosave::List(std::string()).empty());
}

TEST(AutosaveList, ANameWithoutP2sListsItselfOnce)
{
	ScopedTempDir dir;
	Write(dir.File("state.bin"), "x");
	const auto entries = Autosave::List(dir.File("state.bin"));
	ASSERT_EQ(entries.size(), 1u);
	EXPECT_EQ(entries[0].index, 1);
}

TEST(AutosaveList, AGameWithoutASerialHasNoAutosaves)
{
	EXPECT_TRUE(Autosave::List("", 0).empty());
}

namespace
{
	Pcsx2Config LoadConfig(MemorySettingsInterface& si)
	{
		Pcsx2Config config;
		SettingsLoadWrapper wrap(si);
		config.LoadSaveCore(wrap);
		return config;
	}
} // namespace

TEST(AutosaveSettings, DefaultsAreOffThreeKeptNothingOnShutdown)
{
	MemorySettingsInterface si;
	const Pcsx2Config config = LoadConfig(si);
	EXPECT_EQ(config.AutosaveIntervalMinutes, 0);
	EXPECT_EQ(config.AutosaveKeep, 3);
	EXPECT_FALSE(config.AutosaveOnShutdown);
	EXPECT_EQ(Pcsx2Config().AutosaveIntervalMinutes, 0);
	EXPECT_EQ(Pcsx2Config().AutosaveKeep, 3);
}

TEST(AutosaveSettings, ReadFromTheEmuCoreSection)
{
	MemorySettingsInterface si;
	si.SetIntValue("EmuCore", "AutosaveIntervalMinutes", 15);
	si.SetIntValue("EmuCore", "AutosaveKeep", 5);
	si.SetBoolValue("EmuCore", "AutosaveOnShutdown", true);
	const Pcsx2Config config = LoadConfig(si);
	EXPECT_EQ(config.AutosaveIntervalMinutes, 15);
	EXPECT_EQ(config.AutosaveKeep, 5);
	EXPECT_TRUE(config.AutosaveOnShutdown);
}

TEST(AutosaveSettings, SaveStateOnShutdownIsIndependent)
{
	MemorySettingsInterface si;
	si.SetBoolValue("EmuCore", "SaveStateOnShutdown", true);
	Pcsx2Config config = LoadConfig(si);
	EXPECT_TRUE(config.SaveStateOnShutdown);
	EXPECT_FALSE(config.AutosaveOnShutdown);

	MemorySettingsInterface other;
	other.SetBoolValue("EmuCore", "AutosaveOnShutdown", true);
	config = LoadConfig(other);
	EXPECT_TRUE(config.AutosaveOnShutdown);
	EXPECT_FALSE(config.SaveStateOnShutdown);
}
