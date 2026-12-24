// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A reset or a save state asked for while the game runs. The request arrives in the message pump at vsync, with guest
// code on the CPU thread's stack, so the reset has to wait until that code has returned, and it has to be done by the
// time VMManager::Execute() returns.
//
// And what a change of settings, patches or folders does to a game: the shape of a video, the patch's deinterlacing and
// the pack's textures. The last part is what it does to a VU1 program that runs, and what a save state does to one.
//
// The "guest" is a function that VMManager::Execute() runs as the EE. The reset is the real one, of the whole machine,
// with the null renderer. Each test runs in a child process, because the reset clears what the other tests set up.

#include "harness/RecompilerTestEnvironment.h"
#include "harness/VuEncode.h"

#include "DiscImageTestSupport.h"
#include "HardDiskTestSupport.h"
#include "StubHostTasks.h"

#include "Achievements.h"
#include "AutoTune/AutoTuneApplier.h"
#include "Autosave.h"
#include "CDVD/CDVDcommon.h"
#include "COP0.h"
#include "Config.h"
#include "Counters.h"
#include "DEV9/DEV9.h"
#include "DebugTools/PineSession.h"
#include "GS/Renderers/Common/GSRenderer.h"
#include "GS/Renderers/HW/GSTextureReplacements.h"
#include "GameDatabase.h"
#include "GameList.h"
#include "GSPace.h"
#include "Gif_Unit.h"
#include "Host.h"
#include "INISettingsInterface.h"
#include "IPU/IPU.h"
#include "ImGui/ImGuiManager.h"
#include "Input/InputManager.h"
#include "IopHw.h"
#include "IopMem.h"
#include "IopThread/IopThreadVm.h"
#include "MTGS.h"
#include "MTVU.h"
#include "Memory.h"
#include "PINE.h"
#include "Placement/HostView.h"
#include "Placement/PlacementRuntime.h"
#include "R3000A.h"
#include "R5900.h"
#include "Recording/InputRecording.h"
#include "SIO/Memcard/MemoryCardFile.h"
#include "SIO/Pad/Pad.h"
#include "SIO/Sio.h"
#include "SPU2/defs.h"
#include "SPU2/regs.h"
#include "SPU2/spu2.h"
#include "SaveState.h"
#include "Sif.h"
#include "USB/USB.h"
#include "VMManager.h"
#include "VUmicro.h"
#include "Vif.h"
#include "Vif_Dma.h"
#include "storage_out.h"
#include "arm64/microVU_Persist-arm64.h"
#include "arm64/vuaot/VuAotLive.h"
#include "ps2/BiosTools.h"
#include "ps2/HwInternal.h"
#include "vtlb.h"

#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/HostVFS.h"
#include "common/MemorySettingsInterface.h"
#include "common/Path.h"

#include "fmt/format.h"

#include <gtest/gtest.h>
#include <zip.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#ifdef PCSX2_RECOMPILER_TESTS
namespace
{
	constexpr u32 kGamePc = recompiler_tests::RecompilerTestEnvironment::kProgramPc;
	constexpr u32 kResetPc = 0xbfc00000;

	std::function<void()> s_guest;
	bool s_exit_requested = false;
	bool s_guest_left = false; // the EE leaves at the end of the frame, as VSyncStart() decides it

	// Ends the child, and names what was wrong in the parent's failure message.
#define CHECK_IN_CHILD(condition) \
	do \
	{ \
		if (!(condition)) \
		{ \
			std::fprintf(stderr, "line %d: %s (state %d, pc %08x)\n", __LINE__, #condition, \
				static_cast<int>(VMManager::GetState()), cpuRegs.pc); \
			std::_Exit(1); \
		} \
	} while (0)

	// Runs one frame, with `guest` as the EE.
	void RunFrame(VMState state, std::function<void()> guest)
	{
		s_guest = std::move(guest);
		s_exit_requested = false;
		cpuRegs.pc = kGamePc;
		VMManager::Internal::SetStateForTests(state);
		VMManager::Execute();
	}

	// A VM whose EE is `guest`. Execute() runs one frame of it.
	void RunGuest(VMState state, std::function<void()> guest)
	{
		static R5900cpu cpu = intCpu;
		cpu.Execute = []() {
			s_guest();
			s_guest_left = s_exit_requested || VMManager::Internal::IsExecutionInterrupted();
		};
		cpu.ExitExecution = []() { s_exit_requested = true; };
		Cpu = &cpu;

		static MemorySettingsInterface settings;
		Host::Internal::SetBaseSettingsLayer(&settings);
		CDVD = &CDVDapi_NoDisc;
		CHECK_IN_CHILD(DEV9init() == 0);
		CHECK_IN_CHILD(USBopen());
		EmuConfig.GS.Renderer = GSRendererType::Null;
		EmuFolders::Resources = ARMSX2_SOURCE_RESOURCES;
		CHECK_IN_CHILD(MTGS::WaitForOpen());

		RunFrame(state, std::move(guest));
	}

	[[noreturn]] void Pass()
	{
		std::_Exit(0);
	}

	// A name for the files of this child, in the test's folder. It is short because a socket's path has to fit in 104 bytes.
	std::string ChildFolder()
	{
		return ::testing::TempDir() + std::to_string(getpid());
	}

	enum class StateFile
	{
		NewerVersion, // refused by its version
		PartMissing,  // refused because it has no GS part
		Broken,       // accepted, and then its first part cannot be read
		PartShort,    // accepted, its first part is loaded, and then the sound part ends early
	};

	bool LoadStateFile(StateFile kind)
	{
		const std::string path = ChildFolder() + ".p2s";
		int zip_error = 0;
		zip_t* zip = zip_open(path.c_str(), ZIP_CREATE | ZIP_TRUNCATE, &zip_error);
		CHECK_IN_CHILD(zip);

		static constexpr u8 filler[64] = {};
		u32 version[9] = {kind == StateFile::NewerVersion ? g_SaveVersion + 1 : g_SaveVersion};
		const auto add = [zip](const char* name, const void* data, size_t size) {
			CHECK_IN_CHILD(zip_file_add(zip, name, zip_source_buffer(zip, data, size, 0), 0) >= 0);
		};
		add("PCSX2 Savestate Version.id", version, sizeof(version));

		std::vector<u8> internals(filler, filler + sizeof(filler));
		if (kind == StateFile::PartShort)
		{
			internals.clear();
			memSavingState saver(internals);
			CHECK_IN_CHILD(saver.FreezeBios() && saver.FreezeInternals(nullptr));
		}
		add("PCSX2 Internal Structures.dat", internals.data(), internals.size());
		for (const char* name : {"eeMemory.bin", "iopMemory.bin", "eeHwRegs.bin", "iopHwRegs.bin", "Scratchpad.bin", "vu0Memory.bin",
				 "vu1Memory.bin", "vu0MicroMem.bin", "vu1MicroMem.bin", "SPU2.bin", "PAD.bin"})
			add(name, filler, sizeof(filler));
		if (kind != StateFile::PartMissing)
			add("GS.bin", filler, sizeof(filler));
		CHECK_IN_CHILD(zip_close(zip) == 0);

		Error error;
		const bool loaded = VMManager::LoadState(path.c_str(), &error);
		FileSystem::DeleteFilePath(path.c_str());
		CHECK_IN_CHILD(loaded || error.IsValid());
		CHECK_IN_CHILD((error.GetDescription().find("SPU2.bin") != std::string::npos) == (kind == StateFile::PartShort));
		return loaded;
	}

	// A paused VM that can be saved. Its game has a name, so it has save slots, in a folder of their own.
	void PauseSavableGame()
	{
		RunGuest(VMState::Running, []() {});
		VMManager::Internal::SetStateForTests(VMState::Paused);
		VMManager::Internal::SetCPUThreadForTests(true);
		Pad::LoadConfig(MemorySettingsInterface());

		EmuFolders::Savestates = ChildFolder();
		CHECK_IN_CHILD(FileSystem::CreateDirectoryPath(EmuFolders::Savestates.c_str(), false));
		BiosSerial = "TEST-00001";
		CHECK_IN_CHILD(VMManager::ChangeDisc(CDVD_SourceType::NoDisc, {}));
		CHECK_IN_CHILD(VMManager::GetDiscSerial() == BiosSerial);

		// Memory that takes the compressor some time and still gets smaller.
		for (u32 i = 0; i < Ps2MemSize::MainRam; i += sizeof(u32))
			*reinterpret_cast<u32*>(&eeMem->Main[i]) = (i * 2654435761u) & 0x00ff0fffu;
	}

	[[noreturn]] void PassAndDeleteStates()
	{
		FileSystem::RecursiveDeleteDirectory(EmuFolders::Savestates.c_str());
		Pass();
	}

	std::string SlotPath(s32 slot)
	{
		return VMManager::GetSaveStateFileName(VMManager::GetDiscSerial().c_str(), VMManager::GetDiscCRC(), slot);
	}

	// The names of the files in the folder of the save slots.
	std::vector<std::string> StateFiles()
	{
		FileSystem::FindResultsArray files;
		FileSystem::FindFiles(EmuFolders::Savestates.c_str(), "*", FILESYSTEM_FIND_FILES | FILESYSTEM_FIND_HIDDEN_FILES, &files);
		std::vector<std::string> names;
		for (const FILESYSTEM_FIND_DATA& file : files)
			names.emplace_back(Path::GetFileName(file.FileName));
		std::sort(names.begin(), names.end());
		return names;
	}

	// Writes the machine to `path`. Returns why it could not, or an empty string.
	std::string SaveTo(const std::string& path)
	{
		std::string why;
		VMManager::SaveState(path.c_str(), false, false, [&why](const std::string& error) { why = error; });
		return why;
	}

	enum class Damage
	{
		OneBit,     // everything unpacks, to the wrong bytes
		LastBit,    // the same, with the wrong bit in the last byte
		SecondHalf, // that half cannot be unpacked
	};

	// Damages the packed bytes of one part of a state.
	void DamagePart(const std::string& path, std::string_view part, Damage damage)
	{
		int zip_error = 0;
		zip_t* const zip = zip_open(path.c_str(), ZIP_RDONLY, &zip_error);
		CHECK_IN_CHILD(zip);
		zip_stat_t stat;
		CHECK_IN_CHILD(zip_stat(zip, std::string(part).c_str(), 0, &stat) == 0);
		zip_discard(zip);

		std::optional<std::vector<u8>> file = FileSystem::ReadBinaryFile(path.c_str());
		CHECK_IN_CHILD(file.has_value());
		// The name is in the part's header, the last thing but the extra field before its bytes.
		constexpr size_t header_size = 30;
		const auto name = std::search(file->begin(), file->end(), part.begin(), part.end());
		CHECK_IN_CHILD(name - file->begin() >= static_cast<ptrdiff_t>(header_size));
		u16 extra_size;
		std::memcpy(&extra_size, &name[-2], sizeof(extra_size));
		const auto start = name + part.size() + extra_size;
		const auto middle = start + stat.comp_size / 2;
		if (damage == Damage::OneBit)
			*middle ^= 0x10;
		else if (damage == Damage::LastBit)
			start[stat.comp_size - 1] ^= 0x10;
		else
			std::fill(middle, middle + stat.comp_size / 2, 0xff);
		CHECK_IN_CHILD(FileSystem::WriteBinaryFile(path.c_str(), file->data(), file->size()));
	}

	void ResetFromTheGuest()
	{
		VMManager::Reset();
		CHECK_IN_CHILD(cpuRegs.pc == kGamePc); // nothing is reset under the running code
	}

	SettingsInterface& Settings()
	{
		return *Host::Internal::GetBaseSettingsLayer();
	}

	void SetGSString(const char* key, const char* value)
	{
		Settings().SetStringValue("EmuCore/GS", key, value);
	}

	// A paused VM with the settings above applied, and a folder of its own for its patches and textures.
	void PauseGameWithSettings()
	{
		RunGuest(VMState::Running, []() {});
		VMManager::Internal::SetStateForTests(VMState::Paused);
		VMManager::Internal::SetCPUThreadForTests(true);

		EmuFolders::DataRoot = ChildFolder();
		CHECK_IN_CHILD(FileSystem::CreateDirectoryPath(EmuFolders::DataRoot.c_str(), false));
		VMManager::Internal::UpdateEmuFolders();

		Settings().SetIntValue("EmuCore/GS", "Renderer", static_cast<int>(GSRendererType::Null));
		VMManager::ApplySettings();
	}

	[[noreturn]] void PassAndDeleteData()
	{
		FileSystem::RecursiveDeleteDirectory(EmuFolders::DataRoot.c_str());
		Pass();
	}

	// The next vblank, `cycles` from now, with everything the emulator does there.
	void NextVblank(u32 cycles)
	{
		cpuRegs.cycle += cycles;
		vsyncCounter = {MODE_VRENDER, cpuRegs.cycle, 0};
		rcntUpdate_vSync<IopThreadMode::Off>();
	}

	// What the IPU sets while the game decodes a video.
	void StartVideo()
	{
		FMVstarted = true;
		EnableFMV = true;
		eecount_on_last_vdec = cpuRegs.cycle;
		NextVblank(1);
	}

	// Long enough after the last decoded picture that the video counts as over.
	void EndVideo()
	{
		NextVblank(60000001);
	}

	// Its children have a temporary folder of their own. The test's process makes it, and deletes it when the test is over with
	// what is left of a child that failed or was killed. If that process is killed, the child deletes the folder and ends.
	class VMTest : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			GTEST_FLAG_SET(death_test_style, "threadsafe");
			const char* const outer_folder = std::getenv(kTempDirVariable);
			if (::testing::internal::InDeathTestChild())
			{
				std::thread([parent = getppid(), folder = std::string(outer_folder)]() {
					while (getppid() == parent)
						std::this_thread::sleep_for(std::chrono::milliseconds(200));
					FileSystem::RecursiveDeleteDirectory(folder.c_str());
					std::_Exit(1);
				}).detach();
				return;
			}
			if (outer_folder)
				m_outer_folder = outer_folder;
			std::string folder = ::testing::TempDir() + "vm_test_XXXXXX";
			ASSERT_TRUE(mkdtemp(folder.data())) << folder;
			m_folder = std::move(folder);
			setenv(kTempDirVariable, m_folder.c_str(), 1);
		}

		void TearDown() override
		{
			if (m_folder.empty())
				return;
			if (m_outer_folder)
				setenv(kTempDirVariable, m_outer_folder->c_str(), 1);
			else
				unsetenv(kTempDirVariable);
			EXPECT_TRUE(FileSystem::RecursiveDeleteDirectory(m_folder.c_str())) << m_folder;
		}

	private:
		static constexpr const char* kTempDirVariable = "TEST_TMPDIR"; // what TempDir() reads first
		std::optional<std::string> m_outer_folder;
		std::string m_folder;
	};

	class VMSettings : public VMTest
	{
	};

	class VMReset : public VMTest
	{
	};
} // namespace

// The list offers a game the states that are named by the serial and CRC it had while it ran.
TEST_F(VMReset, AProgramFileHasTheSerialInTheListThatItRunsWith)
{
	EXPECT_EXIT(
		{
			PauseSavableGame();
			const std::string elf = EmuFolders::Savestates + "/Homebrew.elf";
			CHECK_IN_CHILD(FileSystem::WriteStringToFile(elf.c_str(), std::string(256, '\1') + "abcd"));
			CHECK_IN_CHILD(VMManager::SetELFOverride(elf));

			std::string serial;
			u32 crc = 0;
			CHECK_IN_CHILD(GameList::GetSerialAndCRCForFilename(elf.c_str(), &serial, &crc));
			CHECK_IN_CHILD(crc != 0 && crc == VMManager::GetDiscCRC());
			CHECK_IN_CHILD(serial == VMManager::GetDiscSerial());
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

// The snapshots folder and the window go by the title of the running game.
TEST_F(VMSettings, AGameRunsUnderTheTitleItHasInTheList)
{
	EXPECT_EXIT(
		{
			PauseGameWithSettings();
			EmuFolders::Settings = EmuFolders::DataRoot;
			const GameDatabaseSchema::GameEntry* const game = GameDatabase::findGame("SLPS-20001");
			CHECK_IN_CHILD(game && !game->name_en.empty() && game->name != game->name_en);

			const std::string games = EmuFolders::DataRoot + "/games";
			const std::string disc = games + "/Game.iso";
			const std::vector<u8> image = DiscImageTest::MakeImage("SLPS_200.01", 0x100000);
			CHECK_IN_CHILD(FileSystem::CreateDirectoryPath(games.c_str(), false));
			CHECK_IN_CHILD(FileSystem::WriteBinaryFile(disc.c_str(), image.data(), image.size()));
			Settings().SetStringList("GameList", "Paths", {games});
			GameList::Refresh(true);

			const auto runs_as = [&disc](const std::string& title, const std::string& title_en) {
				const auto lock = GameList::GetLock();
				const GameList::Entry* const entry = GameList::GetEntryForPath(disc.c_str());
				CHECK_IN_CHILD(entry && entry->GetTitle(false) == title && entry->GetTitle(true) == title_en);
				CHECK_IN_CHILD(VMManager::ChangeDisc(CDVD_SourceType::NoDisc, {}));
				CHECK_IN_CHILD(VMManager::ChangeDisc(CDVD_SourceType::Iso, disc));
				return VMManager::GetTitle(false) == title && VMManager::GetTitle(true) == title_en;
			};
			CHECK_IN_CHILD(runs_as(game->name, game->name_en));
			// The player has given it a title, which may be the original one, or hold it.
			for (const std::string& title : {std::string("My Title"), game->name, game->name + " (My Copy)"})
			{
				GameList::SaveCustomTitleForPath(disc, title);
				CHECK_IN_CHILD(runs_as(title, title));
			}
			GameList::SaveCustomTitleForPath(disc, "");
			CHECK_IN_CHILD(runs_as(game->name, game->name_en));
			PassAndDeleteData();
		},
		::testing::ExitedWithCode(0), "");
}

TEST_F(VMReset, IsDoneWhenExecuteReturns)
{
	EXPECT_EXIT(
		{
			RunGuest(VMState::Running, &ResetFromTheGuest);
			CHECK_IN_CHILD(s_guest_left);
			CHECK_IN_CHILD(cpuRegs.pc == kResetPc);
			CHECK_IN_CHILD(VMManager::GetState() == VMState::Running);
			Pass();
		},
		::testing::ExitedWithCode(0), "");
}

TEST_F(VMReset, APauseAfterItInTheSameFrameKeepsIt)
{
	EXPECT_EXIT(
		{
			RunGuest(VMState::Running, []() {
				ResetFromTheGuest();
				VMManager::Internal::SetStateForTests(VMState::Paused);
			});
			CHECK_IN_CHILD(cpuRegs.pc == kResetPc);
			CHECK_IN_CHILD(VMManager::GetState() == VMState::Paused);
			Pass();
		},
		::testing::ExitedWithCode(0), "");
}

TEST_F(VMReset, AfterAPauseInTheSameFrameStillWaitsForTheGuest)
{
	EXPECT_EXIT(
		{
			RunGuest(VMState::Running, []() {
				VMManager::Internal::SetStateForTests(VMState::Paused);
				ResetFromTheGuest();
			});
			CHECK_IN_CHILD(cpuRegs.pc == kResetPc);
			CHECK_IN_CHILD(VMManager::GetState() == VMState::Paused);
			Pass();
		},
		::testing::ExitedWithCode(0), "");
}

TEST_F(VMReset, AStopInTheSameFrameWins)
{
	EXPECT_EXIT(
		{
			RunGuest(VMState::Running, []() {
				ResetFromTheGuest();
				VMManager::Internal::SetStateForTests(VMState::Stopping);
			});
			CHECK_IN_CHILD(cpuRegs.pc == kGamePc);
			CHECK_IN_CHILD(VMManager::GetState() == VMState::Stopping);
			Pass();
		},
		::testing::ExitedWithCode(0), "");
}

// With no guest code on the stack there is nothing to wait for. The VM can be running then too: a task posted with
// RunAtExecutionBoundary() runs between two calls of Execute().
TEST_F(VMReset, OutsideExecuteIsDoneAtOnce)
{
	for (const VMState state : {VMState::Paused, VMState::Running})
	{
		EXPECT_EXIT(
			{
				RunGuest(VMState::Running, []() {});
				VMManager::Internal::SetStateForTests(state);
				VMManager::Reset();
				CHECK_IN_CHILD(cpuRegs.pc == kResetPc);
				CHECK_IN_CHILD(VMManager::GetState() == state);
				Pass();
			},
			::testing::ExitedWithCode(0), "");
	}
}

// Nothing of the machine has been touched when a state is refused, so the game goes on.
TEST_F(VMReset, ARefusedStateLeavesARunningGameAlone)
{
	for (const StateFile kind : {StateFile::NewerVersion, StateFile::PartMissing})
	{
		EXPECT_EXIT(
			{
				RunGuest(VMState::Running, [kind]() { CHECK_IN_CHILD(!LoadStateFile(kind)); });
				CHECK_IN_CHILD(cpuRegs.pc == kGamePc);
				CHECK_IN_CHILD(VMManager::GetState() == VMState::Running);
				CHECK_IN_CHILD(!s_guest_left);
				Pass();
			},
			::testing::ExitedWithCode(0), "");
	}
}

TEST_F(VMReset, ARefusedStateLeavesAPausedGameAlone)
{
	for (const StateFile kind : {StateFile::NewerVersion, StateFile::PartMissing})
	{
		EXPECT_EXIT(
			{
				RunGuest(VMState::Running, []() {});
				VMManager::Internal::SetStateForTests(VMState::Paused);
				CHECK_IN_CHILD(!LoadStateFile(kind));
				CHECK_IN_CHILD(cpuRegs.pc == kGamePc);
				CHECK_IN_CHILD(VMManager::GetState() == VMState::Paused);
				Pass();
			},
			::testing::ExitedWithCode(0), "");
	}
}

// A state that fails part way has overwritten some of the machine, so the game has to start again.
TEST_F(VMReset, ABrokenStateResetsTheGameOnceItHasStopped)
{
	for (const StateFile kind : {StateFile::Broken, StateFile::PartShort})
	{
		EXPECT_EXIT(
			{
				RunGuest(VMState::Running, [kind]() {
					CHECK_IN_CHILD(!LoadStateFile(kind));
					CHECK_IN_CHILD(cpuRegs.pc == kGamePc);
				});
				CHECK_IN_CHILD(s_guest_left);
				CHECK_IN_CHILD(cpuRegs.pc == kResetPc);
				CHECK_IN_CHILD(VMManager::GetState() == VMState::Running);
				Pass();
			},
			::testing::ExitedWithCode(0), "");
	}
}

// Memory that cannot be unpacked is not memory that ends early: the machine would go on with the memory of the game
// that ran, or with garbage, under the registers of the state. The same goes for the sound, the pads and the GS.
TEST_F(VMReset, AStateWithADamagedPartResetsTheGame)
{
	struct Case
	{
		SavestateCompressionMethod compression;
		const char* part;
		Damage damage;
	};
	for (const Case& c : {Case{SavestateCompressionMethod::Uncompressed, "eeMemory.bin", Damage::OneBit},
			 Case{SavestateCompressionMethod::Uncompressed, "vu1Memory.bin", Damage::OneBit},
			 Case{SavestateCompressionMethod::Uncompressed, "SPU2.bin", Damage::OneBit},
			 Case{SavestateCompressionMethod::Uncompressed, "SPU2VoiceBlocks.bin", Damage::OneBit},
			 Case{SavestateCompressionMethod::Uncompressed, "PAD.bin", Damage::LastBit},
			 Case{SavestateCompressionMethod::Uncompressed, "GS.bin", Damage::OneBit},
			 Case{SavestateCompressionMethod::Deflate, "eeMemory.bin", Damage::SecondHalf},
			 Case{SavestateCompressionMethod::Zstandard, "eeMemory.bin", Damage::SecondHalf}})
	{
		SCOPED_TRACE(c.part);
		EXPECT_EXIT(
			{
				PauseSavableGame();
				EmuConfig.Savestate.CompressionType = c.compression;
				const std::string path = SlotPath(1);
				CHECK_IN_CHILD(SaveTo(path).empty());
				CHECK_IN_CHILD(VMManager::LoadState(path.c_str()));
				CHECK_IN_CHILD(cpuRegs.pc == kGamePc);

				DamagePart(path, c.part, c.damage);
				Error error;
				CHECK_IN_CHILD(!VMManager::LoadState(path.c_str(), &error));
				CHECK_IN_CHILD(error.GetDescription().find(c.part) != std::string::npos);
				CHECK_IN_CHILD(cpuRegs.pc == kResetPc);
				PassAndDeleteStates();
			},
			::testing::ExitedWithCode(0), "");
	}
}

// The registers are read before anything is overwritten, so the game goes on when they are damaged.
TEST_F(VMReset, AStateWithDamagedRegistersLeavesTheGameAlone)
{
	struct Case
	{
		SavestateCompressionMethod compression;
		Damage damage;
	};
	for (const Case& c : {Case{SavestateCompressionMethod::Uncompressed, Damage::OneBit},
			 Case{SavestateCompressionMethod::Deflate, Damage::SecondHalf}})
	{
		EXPECT_EXIT(
			{
				constexpr u32 running_pc = kGamePc + 0x100;
				PauseSavableGame();
				EmuConfig.Savestate.CompressionType = c.compression;
				const std::string path = SlotPath(1);
				CHECK_IN_CHILD(SaveTo(path).empty());
				DamagePart(path, "PCSX2 Internal Structures.dat", c.damage);

				cpuRegs.pc = running_pc;
				eeMem->Main[0] ^= 0xff;
				const u8 running_byte = eeMem->Main[0];
				Error error;
				CHECK_IN_CHILD(!VMManager::LoadState(path.c_str(), &error));
				CHECK_IN_CHILD(error.GetDescription().find("internal structures") != std::string::npos);
				CHECK_IN_CHILD(cpuRegs.pc == running_pc);
				CHECK_IN_CHILD(eeMem->Main[0] == running_byte);
				CHECK_IN_CHILD(VMManager::GetState() == VMState::Paused);
				CHECK_IN_CHILD(SaveTo(path).empty());
				PassAndDeleteStates();
			},
			::testing::ExitedWithCode(0), "");
	}
}

// The game can go on without the USB devices of a state: they are reset, as they are for a state that has none.
TEST_F(VMReset, AStateWithDamagedUsbDevicesLoads)
{
	EXPECT_EXIT(
		{
			PauseSavableGame();
			EmuConfig.Savestate.CompressionType = SavestateCompressionMethod::Uncompressed;
			const std::string path = SlotPath(1);
			CHECK_IN_CHILD(SaveTo(path).empty());
			DamagePart(path, "USB.bin", Damage::OneBit);
			cpuRegs.pc = kGamePc + 0x100;
			CHECK_IN_CHILD(VMManager::LoadState(path.c_str()));
			CHECK_IN_CHILD(cpuRegs.pc == kGamePc);
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

// The reset is for the machine that the broken state left. A whole one loaded before the reset is kept, with the memory
// mappings of its own state and none of the game that ran before both.
TEST_F(VMReset, AStateLoadedRightAfterABrokenOneIsKept)
{
	EXPECT_EXIT(
		{
			constexpr u32 state_pc = kGamePc + 0x100;
			constexpr u32 mapped_address = 0x40000000;
			PauseSavableGame();
			EmuConfig.Savestate.CompressionType = SavestateCompressionMethod::Uncompressed;
			const std::string whole = SlotPath(1);
			const std::string broken = SlotPath(2);
			cpuRegs.pc = state_pc;
			CHECK_IN_CHILD(SaveTo(whole).empty());
			CHECK_IN_CHILD(SaveTo(broken).empty());
			DamagePart(broken, "eeMemory.bin", Damage::OneBit);

			const auto mapping = [&]() { return vtlb_private::vtlbdata.vmap[mapped_address >> vtlb_private::VTLB_PAGE_BITS].raw(); };
			const uptr unmapped = mapping();
			cpuRegs.CP0.n.PageMask = 0;
			cpuRegs.CP0.n.EntryHi = mapped_address;
			cpuRegs.CP0.n.EntryLo0 = (0x00100000 >> 12 << 6) | 0x1f; // the page at 1 MB, cached, writable, valid, global
			cpuRegs.CP0.n.EntryLo1 = 1;
			WriteTLB(5);
			CHECK_IN_CHILD(mapping() != unmapped);

			RunFrame(VMState::Running, [&]() {
				CHECK_IN_CHILD(!VMManager::LoadState(broken.c_str()));
				CHECK_IN_CHILD(VMManager::LoadState(whole.c_str()));
			});
			CHECK_IN_CHILD(cpuRegs.pc == state_pc);
			CHECK_IN_CHILD(VMManager::GetState() == VMState::Running);
			CHECK_IN_CHILD(mapping() == unmapped);

			// The other way round the machine is not whole, so it is reset.
			RunFrame(VMState::Running, [&]() {
				CHECK_IN_CHILD(VMManager::LoadState(whole.c_str()));
				CHECK_IN_CHILD(!VMManager::LoadState(broken.c_str()));
			});
			CHECK_IN_CHILD(cpuRegs.pc == kResetPc);
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

// Until the reset the machine is part one game and part another. Nothing may be saved from it, whoever asks: the
// autosaves that are there would be replaced with a state that cannot be played.
TEST_F(VMReset, NothingIsSavedBetweenABrokenStateAndTheReset)
{
	EXPECT_EXIT(
		{
			PauseSavableGame();
			const std::string autosave = SlotPath(VMManager::SAVESTATE_SLOT_AUTOSAVE);
			const std::string manual = SlotPath(1);
			CHECK_IN_CHILD(Autosave::SaveNow(3) == Autosave::SaveResult::Saved);

			RunFrame(VMState::Running, [&]() {
				CHECK_IN_CHILD(!LoadStateFile(StateFile::PartShort));
				CHECK_IN_CHILD(Autosave::SaveNow(3) == Autosave::SaveResult::NoGame);
				CHECK_IN_CHILD(!SaveTo(manual).empty());
			});
			CHECK_IN_CHILD(cpuRegs.pc == kResetPc);
			CHECK_IN_CHILD(FileSystem::FileExists(autosave.c_str()));
			CHECK_IN_CHILD(!FileSystem::FileExists(Autosave::FileNameAt(autosave, 2).c_str()));
			CHECK_IN_CHILD(!FileSystem::FileExists(manual.c_str()));

			// The reset machine is whole, and so is one that another state was loaded into.
			CHECK_IN_CHILD(SaveTo(manual).empty());
			RunFrame(VMState::Running, [&]() {
				CHECK_IN_CHILD(!LoadStateFile(StateFile::PartShort));
				CHECK_IN_CHILD(VMManager::LoadState(manual.c_str()));
				CHECK_IN_CHILD(SaveTo(manual).empty());
			});
			CHECK_IN_CHILD(Autosave::SaveNow(3) == Autosave::SaveResult::Saved);
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

// Asked for again, an autosave is written only if the game is at another place by then: it has run, or a state was loaded.
TEST_F(VMReset, AnAutosaveIsNotWrittenAgainBeforeTheGameHasMoved)
{
	EXPECT_EXIT(
		{
			PauseSavableGame();
			const auto autosaves = []() { return Autosave::ListForRunningGame().size(); };
			const std::string manual = SlotPath(1);
			CHECK_IN_CHILD(SaveTo(manual).empty());

			g_FrameCount += 100;
			CHECK_IN_CHILD(Autosave::SaveNow(5) == Autosave::SaveResult::Saved);
			CHECK_IN_CHILD(Autosave::SaveNow(5) == Autosave::SaveResult::Saved);
			CHECK_IN_CHILD(autosaves() == 1);
			g_FrameCount++;
			CHECK_IN_CHILD(Autosave::SaveNow(5) == Autosave::SaveResult::Saved);
			CHECK_IN_CHILD(autosaves() == 2);
			RunFrame(VMState::Running, [&]() { CHECK_IN_CHILD(VMManager::LoadState(manual.c_str())); });
			CHECK_IN_CHILD(Autosave::SaveNow(5) == Autosave::SaveResult::Saved);
			CHECK_IN_CHILD(autosaves() == 3);

			// One from an app that goes out of sight, and one after the player came back and played on.
			g_FrameCount++;
			CHECK_IN_CHILD(Autosave::SaveNow(5, nullptr, true) == Autosave::SaveResult::Saved);
			CHECK_IN_CHILD(autosaves() == 4);
			g_FrameCount++;
			CHECK_IN_CHILD(Autosave::SaveNow(5, nullptr, true) == Autosave::SaveResult::Saved);
			CHECK_IN_CHILD(autosaves() == 4);

			// The game is closed. The next run of it leaves the last one alone.
			Autosave::OnShutdown(true);
			CHECK_IN_CHILD(Autosave::SaveNow(5, nullptr, true) == Autosave::SaveResult::Saved);
			CHECK_IN_CHILD(autosaves() == 5);
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

// A stop asked for in the same frame wins over the reset, and closing the game saves too.
TEST_F(VMReset, NothingIsSavedOnAStopAfterABrokenState)
{
	EXPECT_EXIT(
		{
			PauseSavableGame();
			const std::string manual = SlotPath(1);
			RunFrame(VMState::Running, [&]() {
				CHECK_IN_CHILD(!LoadStateFile(StateFile::PartShort));
				VMManager::Internal::SetStateForTests(VMState::Stopping);
			});
			CHECK_IN_CHILD(cpuRegs.pc == kGamePc);
			CHECK_IN_CHILD(!SaveTo(manual).empty());
			CHECK_IN_CHILD(!FileSystem::FileExists(manual.c_str()));
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

// A state is packed and written on a thread of its own. A load asked for meanwhile gets the new state, not the one the
// slot had before and not an empty slot.
TEST_F(VMReset, ALoadWaitsForTheSaveBeforeIt)
{
	enum class LoadBy
	{
		File,
		Slot,
		Hotkey,
	};
	for (const LoadBy load_by : {LoadBy::File, LoadBy::Slot, LoadBy::Hotkey})
	{
		for (const bool keep_backup : {false, true})
		{
			EXPECT_EXIT(
				{
					constexpr u32 old_pc = kGamePc + 0x100;
					constexpr u32 new_pc = kGamePc + 0x200;
					PauseSavableGame();
					EmuConfig.BackupSavestate = keep_backup;
					cpuRegs.pc = old_pc;
					CHECK_IN_CHILD(SaveTo(SlotPath(1)).empty());

					cpuRegs.pc = new_pc;
					VMManager::SaveStateToSlot(1, true, [](const std::string&) { CHECK_IN_CHILD(!"saved"); });
					cpuRegs.pc = kGamePc;
					if (load_by == LoadBy::File)
					{
						CHECK_IN_CHILD(VMManager::LoadState(SlotPath(1).c_str()));
					}
					else if (load_by == LoadBy::Slot)
					{
						CHECK_IN_CHILD(VMManager::LoadStateFromSlot(1));
					}
					else
					{
						const HotkeyInfo* hotkey = g_common_hotkeys;
						while (hotkey->name && std::string_view(hotkey->name) != "LoadStateFromSlot1")
							hotkey++;
						CHECK_IN_CHILD(hotkey->name);
						hotkey->handler(0);
						for (const StubHost::CpuThreadTask& task : StubHost::TakeCpuThreadTasks())
							task.function();
					}
					CHECK_IN_CHILD(cpuRegs.pc == new_pc);
					VMManager::WaitForSaveStateFlush();
					PassAndDeleteStates();
				},
				::testing::ExitedWithCode(0), "");
		}
	}
}

namespace
{
	constexpr u32 kDmaSectors = SPD_DBUF_AVAIL_MAX;
	constexpr u32 kDmaBytes = kDmaSectors * HardDiskTest::kSectorSize;
	constexpr u32 kOldBuffer = 0x20000;
	constexpr u32 kNewBuffer = 0x40000;
	constexpr u32 kOldSector = 100;
	constexpr u32 kNewSector = 500;
	constexpr u16 kDiskInterrupts = ATA_INTR_INTRQ | SPD_INTR_ATA_FIFO_DATA | SPD_INTR_ATA_FIFO_FULL | SPD_INTR_ATA_FIFO_EMPTY;

	// A paused VM that can be saved, with a hard disk. Returns the path of the disk's image.
	std::string PauseSavableGameWithHardDisk()
	{
		PauseSavableGame();
		const std::string image = EmuFolders::Savestates + "/disk.raw";
		EmuConfig.DEV9.HddEnable = true;
		CHECK_IN_CHILD(HardDiskTest::CreateImage(image));
		CHECK_IN_CHILD(dev9.ata->Open(image) == 0);
		std::memset(&iopMem->Main[kOldBuffer], 0, kDmaBytes);
		return image;
	}

	enum class DiskTransfer
	{
		DmaOnly,   // IOP memory waits for the disk, which has no command yet
		Read,      // the first of three parts has been read
		Write,     // the first of three parts has been written
		ReadByCpu, // one sector and a half of three have been read, without DMA
	};

	constexpr DiskTransfer kEveryDiskTransfer[] = {
		DiskTransfer::DmaOnly, DiskTransfer::Read, DiskTransfer::Write, DiskTransfer::ReadByCpu};

	void StartDiskTransfer(DiskTransfer transfer)
	{
		if (transfer == DiskTransfer::ReadByCpu)
		{
			HardDiskTest::Command(0x20, kOldSector, 3);
			for (u32 i = 0; i < HardDiskTest::kSectorSize * 3 / 2; i += sizeof(u16))
				DEV9read16(ATA_R_DATA);
			return;
		}
		const bool write = transfer == DiskTransfer::Write;
		if (transfer == DiskTransfer::DmaOnly)
			DEV9write16(SPD_R_XFR_CTRL, SPD_XFR_DMAEN);
		else
			HardDiskTest::StartTransfer(write, kOldSector, kDmaSectors * 3);
		if (write)
			std::memcpy(&iopMem->Main[kOldBuffer], HardDiskTest::Data(2, kDmaSectors).data(), kDmaBytes);
		HardDiskTest::Dma(write, kOldBuffer, kDmaSectors);
	}

	// Starts another game, by a reset or with the state in `state`.
	void ChangeGame(bool load_state, const std::string& state)
	{
		if (load_state)
			CHECK_IN_CHILD(VMManager::LoadState(state.c_str()));
		else
			VMManager::Reset();
	}
} // namespace

// The game that runs after a reset or a loaded state knows nothing of the hard disk transfer that the game before it was
// in the middle of. That transfer ends there: it writes neither into memory nor into the transfers that follow.
TEST_F(VMReset, AHardDiskTransferEndsWithTheGameThatStartedIt)
{
	using namespace HardDiskTest;
	for (const bool load_state : {false, true})
	{
		for (const DiskTransfer before : kEveryDiskTransfer)
		{
			for (const bool write : {false, true})
			{
				EXPECT_EXIT(
					{
						const std::string image = PauseSavableGameWithHardDisk();
						const std::string state = SlotPath(1);
						CHECK_IN_CHILD(SaveTo(state).empty());
						StartDiskTransfer(before);
						ChangeGame(load_state, state);
						if (!load_state)
							DEV9write16(SPD_R_IF_CTRL, 0); // the console's driver resets the disk when it starts

						const std::vector<u8> in_memory = Data(3, kDmaSectors);
						const std::vector<u8> on_disk = Data(kImageSeed, kDmaSectors, kNewSector);
						std::memcpy(&iopMem->Main[kNewBuffer], in_memory.data(), kDmaBytes);
						StartTransfer(write, kNewSector, kDmaSectors);
						Dma(write, kNewBuffer, kDmaSectors);
						dev9.ata->Close();

						const u8* const old_buffer = &iopMem->Main[kOldBuffer];
						CHECK_IN_CHILD(std::all_of(old_buffer, old_buffer + kDmaBytes, [](u8 v) { return v == 0; }));
						const std::vector<u8>& moved = write ? in_memory : on_disk;
						CHECK_IN_CHILD(std::memcmp(&iopMem->Main[kNewBuffer], moved.data(), kDmaBytes) == 0);
						CHECK_IN_CHILD(ReadImage(image, kNewSector, kDmaSectors) == moved);
						CHECK_IN_CHILD(ReadImage(image, 0, kNewSector) == Data(kImageSeed, kNewSector));
						PassAndDeleteStates();
					},
					::testing::ExitedWithCode(0), "")
					<< (load_state ? "state loaded" : "reset") << " in transfer " << static_cast<int>(before) << ", then a "
					<< (write ? "write" : "read");
			}
		}
	}
}

// The disk has nothing to do and nothing to say then. The driver of a loaded game has set the disk up already, so what
// it set stays: which interrupts it gets, and that the disk raises them.
TEST_F(VMReset, TheHardDiskIsIdleAfterItAndKeepsItsSettingsForALoadedGame)
{
	using namespace HardDiskTest;
	for (const bool load_state : {false, true})
	{
		for (const DiskTransfer before : kEveryDiskTransfer)
		{
			EXPECT_EXIT(
				{
					PauseSavableGameWithHardDisk();
					const std::string state = SlotPath(1);
					CHECK_IN_CHILD(SaveTo(state).empty());
					DEV9write16(SPD_R_INTR_MASK, ATA_INTR_INTRQ);
					DEV9write16(ATA_R_CONTROL, 0); // interrupts on
					StartTransfer(false, kNewSector, 1); // done, and nobody has looked
					StartDiskTransfer(before);
					ChangeGame(load_state, state);

					CHECK_IN_CHILD((DEV9read16(SPD_R_INTR_STAT) & kDiskInterrupts) == 0);
					DEV9write16(ATA_R_CONTROL, 2); // off and on: an interrupt that waits is raised
					DEV9write16(ATA_R_CONTROL, 0);
					CHECK_IN_CHILD((DEV9read16(SPD_R_INTR_STAT) & kDiskInterrupts) == 0);
					CHECK_IN_CHILD(!dev9.ata->dmaReady);
					CHECK_IN_CHILD(dev9.fifo_bytes_read == dev9.fifo_bytes_write);
					CHECK_IN_CHILD((DEV9read16(ATA_R_ALT_STATUS) & (ATA_STAT_BUSY | ATA_STAT_DRQ)) == 0);
					if (load_state)
					{
						CHECK_IN_CHILD(DEV9read16(SPD_R_INTR_MASK) == ATA_INTR_INTRQ);
						StartTransfer(false, kNewSector, kDmaSectors);
						Dma(false, kNewBuffer, kDmaSectors);
						CHECK_IN_CHILD(DEV9irqHandler() == 1);
					}
					PassAndDeleteStates();
				},
				::testing::ExitedWithCode(0), "")
				<< (load_state ? "state loaded" : "reset") << " in transfer " << static_cast<int>(before);
		}
	}
}

// What the disk has all of is written to the image, although the game that wrote it is gone.
TEST_F(VMReset, AFinishedHardDiskWriteReachesTheImageAfterIt)
{
	using namespace HardDiskTest;
	for (const bool load_state : {false, true})
	{
		EXPECT_EXIT(
			{
				const std::string image = PauseSavableGameWithHardDisk();
				const std::string state = SlotPath(1);
				CHECK_IN_CHILD(SaveTo(state).empty());
				const std::vector<u8> data = Data(2, kDmaSectors);
				std::memcpy(&iopMem->Main[kOldBuffer], data.data(), kDmaBytes);
				for (u32 i = 0; i < 4; i++)
				{
					StartTransfer(true, kOldSector + i * kDmaSectors, kDmaSectors);
					Dma(true, kOldBuffer, kDmaSectors);
				}
				ChangeGame(load_state, state);
				dev9.ata->Close();
				for (u32 i = 0; i < 4; i++)
					CHECK_IN_CHILD(ReadImage(image, kOldSector + i * kDmaSectors, kDmaSectors) == data);
				PassAndDeleteStates();
			},
			::testing::ExitedWithCode(0), "")
			<< (load_state ? "state loaded" : "reset");
	}
}

namespace
{
	constexpr u32 kSpu2 = 0x1F900000;
	constexpr u32 kSample = 0x5000; // where the game keeps a sample in sound memory, which counts in halfwords
	constexpr u32 kSampleSize = 0x20;
	constexpr u32 kSampleBuffer = 0x20000; // in IOP memory

	void WriteSoundAddress(u32 reg, u32 address)
	{
		SPU2write(kSpu2 | reg, static_cast<u16>(address >> 16));
		SPU2write(kSpu2 | (reg + 2), static_cast<u16>(address));
	}

	// Runs the sound chip for `samples` samples. Returns how loud voice 0 was.
	s32 RunSound(u32 samples)
	{
		s32 peak = 0;
		for (u32 i = 0; i < samples; i++)
		{
			psxRegs.cycle += 768;
			SPU2async();
			peak = std::max(peak, std::abs(Cores[0].Voices[0].OutX));
		}
		return peak;
	}

	// The IOP sends a sample to sound memory. It has four blocks and is loud.
	void SendSample()
	{
		u16* const sample = reinterpret_cast<u16*>(&iopMem->Main[kSampleBuffer]);
		std::fill_n(sample, kSampleSize, 0x7777);
		for (u32 block = 0; block < 4; block++)
			sample[block * 8] = block == 3 ? 0x0100 : 0; // the last block ends the sample
		WriteSoundAddress(REG_A_TSA, kSample);
		SPU2writeDMA4Mem(sample, kSampleSize);
	}

	// Voice 0 plays from kSample. Returns how loud it was.
	s32 PlaySample()
	{
		SPU2write(kSpu2 | REG_VP_PITCH, 0x1000);
		SPU2write(kSpu2 | REG_VP_ADSR1, 0x000F);
		WriteSoundAddress(REG_VA_SSA, kSample);
		SPU2write(kSpu2 | REG_S_KON, 1);
		return RunSound(100);
	}

	// Has a core ask for an interrupt when `address` is reached, and takes back one that was raised.
	void WatchSoundAddress(u32 core, u32 address)
	{
		const u32 regs = core * 0x400;
		WriteSoundAddress(regs + REG_A_IRQA, address);
		SPU2write(kSpu2 | (regs + REG_C_ATTR), 0);
		SPU2write(kSpu2 | (regs + REG_C_ATTR), 1u << 6);
	}

	bool SoundInterruptRaised()
	{
		return (SPU2read(kSpu2 | SPDIF_IRQINFO) & 0xC) != 0;
	}

	// A paused VM that can be saved, with sound that nobody hears.
	void PauseSavableGameWithSound()
	{
		PauseSavableGame();
		EmuConfig.SPU2.Backend = AudioBackend::Null;
		CHECK_IN_CHILD(SPU2::Open());
	}
} // namespace

// Sound memory is empty after a reset, so a voice that plays from it is silent. It does not play what the game before
// had there.
TEST_F(VMReset, SamplesOfTheGameBeforeAreNotHeardAfterIt)
{
	for (const bool load_state : {false, true})
	{
		EXPECT_EXIT(
			{
				PauseSavableGameWithSound();
				const std::string state = SlotPath(1);
				CHECK_IN_CHILD(SaveTo(state).empty());
				SendSample();
				CHECK_IN_CHILD(PlaySample() > 0x1000);
				ChangeGame(load_state, state);
				CHECK_IN_CHILD(PlaySample() == 0);
				SendSample();
				CHECK_IN_CHILD(PlaySample() > 0x1000);
				PassAndDeleteStates();
			},
			::testing::ExitedWithCode(0), "")
			<< (load_state ? "state loaded" : "reset");
	}
}

// A transfer to sound memory that passes the address the game watches raises an interrupt when it is done. When the
// game ends before that, the next one does not get the interrupt with a transfer of its own.
TEST_F(VMReset, ASoundInterruptThatWaitsEndsWithTheGameThatAskedForIt)
{
	for (const bool load_state : {false, true})
	{
		for (const u32 core : {0u, 1u})
		{
			EXPECT_EXIT(
				{
					PauseSavableGameWithSound();
					const std::string state = SlotPath(1);
					CHECK_IN_CHILD(SaveTo(state).empty());
					WatchSoundAddress(core, kSample + 8);
					SendSample();
					CHECK_IN_CHILD(!SoundInterruptRaised());
					ChangeGame(load_state, state);

					WatchSoundAddress(core, kSample + 0x1000);
					SendSample();
					RunSound(10);
					CHECK_IN_CHILD(!SoundInterruptRaised());

					WatchSoundAddress(core, kSample + 8);
					SendSample();
					CHECK_IN_CHILD(!SoundInterruptRaised());
					RunSound(10);
					CHECK_IN_CHILD(SoundInterruptRaised());
					PassAndDeleteStates();
				},
				::testing::ExitedWithCode(0), "")
				<< (load_state ? "state loaded" : "reset") << ", core " << core;
		}
	}
}

// Memory that packs in a moment, for a save that overtakes the one of PauseSavableGame()'s memory.
static void ClearMemory()
{
	std::memset(eeMem->Main, 0, Ps2MemSize::MainRam);
}

// Two saves to one slot are written one after the other, so the slot ends with the newer one, whichever packs faster.
TEST_F(VMReset, ASlotEndsWithTheNewerOfTwoSaves)
{
	for (const bool second_on_thread : {true, false})
	{
		for (const bool keep_backup : {false, true})
		{
			EXPECT_EXIT(
				{
					constexpr u32 old_pc = kGamePc + 0x100;
					constexpr u32 new_pc = kGamePc + 0x200;
					const auto failed = [](const std::string&) { CHECK_IN_CHILD(!"saved"); };
					PauseSavableGame();
					EmuConfig.BackupSavestate = keep_backup;
					EmuConfig.Savestate.CompressionType = SavestateCompressionMethod::Deflate;
					EmuConfig.Savestate.CompressionRatio = SavestateCompressionLevel::VeryHigh;

					cpuRegs.pc = old_pc;
					VMManager::SaveStateToSlot(1, true, failed);
					ClearMemory();
					cpuRegs.pc = new_pc;
					VMManager::SaveStateToSlot(1, second_on_thread, failed);
					// Another slot at the same time.
					VMManager::SaveStateToSlot(2, false, failed);
					CHECK_IN_CHILD(FileSystem::FileExists(SlotPath(2).c_str()));

					cpuRegs.pc = kGamePc;
					CHECK_IN_CHILD(VMManager::LoadStateFromSlot(1));
					CHECK_IN_CHILD(cpuRegs.pc == new_pc);
					PassAndDeleteStates();
				},
				::testing::ExitedWithCode(0), "");
		}
	}
}

// Lets the saves that HoldSavesForTests() holds go on after a moment, in which the caller begins to wait for them.
static std::thread LetSavesGoOnSoon()
{
	return std::thread([]() {
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		VMManager::Internal::HoldSavesForTests(false);
	});
}

// Everyone who waits for the saves waits until the files are there, however many wait at once.
TEST_F(VMReset, EveryWaitForASaveLastsUntilItIsWritten)
{
	EXPECT_EXIT(
		{
			PauseSavableGame();
			EmuConfig.Savestate.CompressionType = SavestateCompressionMethod::Deflate;
			EmuConfig.Savestate.CompressionRatio = SavestateCompressionLevel::VeryHigh;
			VMManager::Internal::HoldSavesForTests(true);
			VMManager::SaveStateToSlot(1, true, [](const std::string&) { CHECK_IN_CHILD(!"saved"); });

			std::thread other(&VMManager::WaitForSaveStateFlush);
			std::this_thread::sleep_for(std::chrono::milliseconds(50));
			CHECK_IN_CHILD(!FileSystem::FileExists(SlotPath(1).c_str()));
			std::thread go_on = LetSavesGoOnSoon();
			VMManager::WaitForSaveStateFlush();
			CHECK_IN_CHILD(FileSystem::FileExists(SlotPath(1).c_str()));
			other.join();
			go_on.join();

			// Nobody waits for ever for one that failed.
			std::string why;
			VMManager::SaveState((EmuFolders::Savestates + "/missing/state.p2s").c_str(), true, false,
				[&why](const std::string& error) { why = error; });
			VMManager::WaitForSaveStateFlush();
			CHECK_IN_CHILD(!why.empty());
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

// Each save keeps the one before it as the backup of the slot, also when both were asked for before either was written.
TEST_F(VMReset, TheBackupOfASlotIsTheSaveBeforeTheLast)
{
	EXPECT_EXIT(
		{
			constexpr u32 first_pc = kGamePc + 0x100;
			constexpr u32 second_pc = kGamePc + 0x200;
			constexpr u32 third_pc = kGamePc + 0x300;
			const auto failed = [](const std::string&) { CHECK_IN_CHILD(!"saved"); };
			PauseSavableGame();
			EmuConfig.BackupSavestate = true;
			cpuRegs.pc = first_pc;
			VMManager::SaveStateToSlot(1, false, failed);

			VMManager::Internal::HoldSavesForTests(true);
			cpuRegs.pc = second_pc;
			VMManager::SaveStateToSlot(1, true, failed);
			cpuRegs.pc = third_pc;
			VMManager::SaveStateToSlot(1, true, failed);
			// If the program ended here, the slot would still have its state.
			CHECK_IN_CHILD(FileSystem::FileExists(SlotPath(1).c_str()));
			VMManager::Internal::HoldSavesForTests(false);

			CHECK_IN_CHILD(VMManager::LoadStateFromSlot(1));
			CHECK_IN_CHILD(cpuRegs.pc == third_pc);
			CHECK_IN_CHILD(VMManager::LoadStateFromSlot(1, true));
			CHECK_IN_CHILD(cpuRegs.pc == second_pc);
			CHECK_IN_CHILD(StateFiles().size() == 2);
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

// A save that fails leaves the slot and its backup as they were, and nothing beside them.
TEST_F(VMReset, ASaveThatFailsChangesNoState)
{
	enum class Failure
	{
		StorageFull,
		BackupInTheWay, // a folder has the name of the backup
		SlotInTheWay,   // a folder has the name of the slot
		NewStateStays,  // the new state cannot be moved into the slot after the older one was moved out
	};
	for (const Failure failure : {Failure::StorageFull, Failure::BackupInTheWay, Failure::SlotInTheWay, Failure::NewStateStays})
	{
		SCOPED_TRACE(static_cast<int>(failure));
		EXPECT_EXIT(
			{
				constexpr u32 older_pc = kGamePc + 0x100;
				constexpr u32 newer_pc = kGamePc + 0x200;
				PauseSavableGame();
				EmuConfig.BackupSavestate = true;
				const std::string slot = SlotPath(1);
				const std::string backup = slot + ".backup";
				const bool has_newer = failure != Failure::SlotInTheWay;
				const bool has_older = failure == Failure::StorageFull || failure == Failure::SlotInTheWay;
				cpuRegs.pc = older_pc;
				CHECK_IN_CHILD(!has_older || SaveTo(backup).empty());
				cpuRegs.pc = newer_pc;
				CHECK_IN_CHILD(!has_newer || SaveTo(slot).empty());
				CHECK_IN_CHILD(failure != Failure::BackupInTheWay || FileSystem::CreateDirectoryPath((backup + "/folder").c_str(), true));
				CHECK_IN_CHILD(has_newer || FileSystem::CreateDirectoryPath((slot + "/folder").c_str(), true));
				const std::vector<std::string> before = StateFiles();
				CHECK_IN_CHILD(before.size() == static_cast<size_t>(has_older) + static_cast<size_t>(has_newer));

				if (failure == Failure::StorageFull)
				{
					// No file can grow past a part of a state.
					std::signal(SIGXFSZ, SIG_IGN);
					rlimit limit;
					CHECK_IN_CHILD(getrlimit(RLIMIT_FSIZE, &limit) == 0);
					limit.rlim_cur = 64 * 1024;
					CHECK_IN_CHILD(setrlimit(RLIMIT_FSIZE, &limit) == 0);
				}
				if (failure == Failure::NewStateStays)
				{
					HostVFS::Ops ops = {};
					ops.open = [](const char* path, unsigned, unsigned) -> void* { return std::fopen(path, "rb"); };
					ops.close = [](void* file) { return std::fclose(static_cast<std::FILE*>(file)); };
					ops.read = [](void* file, void* buffer, u64 size) -> s64 { return std::fread(buffer, 1, size, static_cast<std::FILE*>(file)); };
					ops.rename = [](const char* from, const char* to) {
						return std::string_view(from).ends_with(".new") ? -1 : std::rename(from, to);
					};
					HostVFS::Install(ops);
				}
				cpuRegs.pc = kGamePc;
				std::string why;
				VMManager::SaveStateToSlot(1, true, [&why](const std::string& error) { why = error; });
				VMManager::WaitForSaveStateFlush();
				HostVFS::Install({});
				CHECK_IN_CHILD(!why.empty());
				// The player knows the file of the slot, and not the one that was to take its place.
				CHECK_IN_CHILD(why.find(".new") == std::string::npos);
				CHECK_IN_CHILD(failure != Failure::StorageFull || why.find(slot) != std::string::npos);
				CHECK_IN_CHILD(StateFiles() == before);
				CHECK_IN_CHILD(!has_newer || (VMManager::LoadStateFromSlot(1) && cpuRegs.pc == newer_pc));
				CHECK_IN_CHILD(!has_older || (VMManager::LoadStateFromSlot(1, true) && cpuRegs.pc == older_pc));
				PassAndDeleteStates();
			},
			::testing::ExitedWithCode(0), "");
	}
}

// If the program ends while a save takes its place in the slot, the new state stays beside it under a name of its own.
TEST_F(VMReset, DeletingTheStatesOfAGameLeavesNothingOfThem)
{
	for (const bool also_backups : {false, true})
	{
		EXPECT_EXIT(
			{
				PauseSavableGame();
				const std::string slot = SlotPath(1);
				const std::string backup = slot + ".backup";
				const std::string other_game = EmuFolders::Savestates + "/SLUS-00000 (00000000).01.p2s.new";
				for (const std::string& path : {slot, slot + ".new", backup, SlotPath(-1) + ".new", other_game})
					CHECK_IN_CHILD(FileSystem::WriteStringToFile(path.c_str(), "a state"));

				CHECK_IN_CHILD(VMManager::DeleteSaveStates(VMManager::GetDiscSerial().c_str(), VMManager::GetDiscCRC(), also_backups) ==
							   (also_backups ? 4u : 3u));
				CHECK_IN_CHILD(FileSystem::FileExists(other_game.c_str()));
				CHECK_IN_CHILD(FileSystem::FileExists(backup.c_str()) != also_backups);
				CHECK_IN_CHILD(StateFiles().size() == (also_backups ? 1u : 2u));
				PassAndDeleteStates();
			},
			::testing::ExitedWithCode(0), "");
	}
}

// A menu that asks while the state is still being written offers the slot. Loading it waits for the file.
TEST_F(VMReset, ASlotThatIsBeingWrittenHasAState)
{
	EXPECT_EXIT(
		{
			const auto has_state = [](s32 slot) {
				return VMManager::HasSaveStateInSlot(VMManager::GetDiscSerial().c_str(), VMManager::GetDiscCRC(), slot);
			};
			PauseSavableGame();
			CHECK_IN_CHILD(!has_state(1));
			VMManager::Internal::HoldSavesForTests(true);
			VMManager::SaveStateToSlot(1, true, [](const std::string&) { CHECK_IN_CHILD(!"saved"); });
			CHECK_IN_CHILD(has_state(1));
			CHECK_IN_CHILD(!FileSystem::FileExists(SlotPath(1).c_str()));
			CHECK_IN_CHILD(!has_state(2));
			VMManager::Internal::HoldSavesForTests(false);
			VMManager::WaitForSaveStateFlush();
			CHECK_IN_CHILD(has_state(1));
			CHECK_IN_CHILD(FileSystem::DeleteFilePath(SlotPath(1).c_str()));
			CHECK_IN_CHILD(!has_state(1));
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

// A recording that starts from a state can be played as soon as it has been made.
TEST_F(VMReset, ARecordingPlaysFromTheStateThatIsBeingWritten)
{
	EXPECT_EXIT(
		{
			constexpr u32 state_pc = kGamePc + 0x100;
			PauseSavableGame();
			const std::string path = EmuFolders::Savestates + "/recording.p2m2";
			const std::string state = path + "_SaveState.p2s";
			cpuRegs.pc = state_pc;
			VMManager::Internal::HoldSavesForTests(true);
			CHECK_IN_CHILD(g_InputRecording.create(path, true, "author"));
			g_InputRecording.stop();
			CHECK_IN_CHILD(!g_InputRecording.isActive());
			CHECK_IN_CHILD(!FileSystem::FileExists(state.c_str()));

			cpuRegs.pc = kGamePc;
			std::thread go_on = LetSavesGoOnSoon();
			CHECK_IN_CHILD(g_InputRecording.play(path));
			CHECK_IN_CHILD(cpuRegs.pc == state_pc);
			g_InputRecording.stop();
			go_on.join();
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

// A new recording with the name of an older one keeps a copy of the older one's state.
TEST_F(VMReset, ARecordingKeepsTheOlderStateThatIsBeingWritten)
{
	EXPECT_EXIT(
		{
			constexpr u32 old_pc = kGamePc + 0x100;
			PauseSavableGame();
			const std::string path = EmuFolders::Savestates + "/recording.p2m2";
			const std::string state = path + "_SaveState.p2s";
			cpuRegs.pc = old_pc;
			VMManager::Internal::HoldSavesForTests(true);
			CHECK_IN_CHILD(g_InputRecording.create(path, true, "author"));
			g_InputRecording.stop();
			CHECK_IN_CHILD(!FileSystem::FileExists(state.c_str()));

			cpuRegs.pc = kGamePc;
			std::thread go_on = LetSavesGoOnSoon();
			CHECK_IN_CHILD(g_InputRecording.create(path, true, "author"));
			g_InputRecording.stop();
			go_on.join();
			CHECK_IN_CHILD(VMManager::LoadState((state + ".bak").c_str()));
			CHECK_IN_CHILD(cpuRegs.pc == old_pc);
			CHECK_IN_CHILD(VMManager::LoadState(state.c_str()));
			CHECK_IN_CHILD(cpuRegs.pc == kGamePc);
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

// The IOP thread runs beside the EE. It has to stand still while a state reads what it owns.
TEST_F(VMReset, TheIopStandsStillWhileAStateIsSaved)
{
	for (const bool in_memory : {false, true})
	{
		SCOPED_TRACE(in_memory);
		EXPECT_EXIT(
			{
				PauseSavableGame();
				// The state asks the GS thread for its part. That thread is busy here until it has seen the hold.
				static std::atomic<bool> held = false;
				MTGS::RunOnGSThread([]() {
					for (int i = 0; i < 200 && !held; i++)
					{
						held = IopThread::g_thread.HoldDepth() > 0;
						std::this_thread::sleep_for(std::chrono::milliseconds(10));
					}
				});
				std::vector<u8> state;
				if (in_memory)
					CHECK_IN_CHILD(VMManager::SaveStateToBuffer(&state, nullptr));
				else
					CHECK_IN_CHILD(SaveTo(SlotPath(1)).empty());
				CHECK_IN_CHILD(held);
				CHECK_IN_CHILD(IopThread::g_thread.HoldDepth() == 0);
				PassAndDeleteStates();
			},
			::testing::ExitedWithCode(0), "");
	}
}

// A card that is being written would be left half written by a load, and a state saved then would write to it again later.
TEST_F(VMReset, AStateInMemoryWaitsForTheMemoryCard)
{
	EXPECT_EXIT(
		{
			constexpr u32 running_pc = kGamePc + 0x100;
			PauseSavableGame();
			std::vector<u8> state;
			CHECK_IN_CHILD(VMManager::SaveStateToBuffer(&state, nullptr));
			const std::vector<u8> saved = state;

			cpuRegs.pc = running_pc;
			MemcardBusy::SetBusy();
			Error save_error;
			CHECK_IN_CHILD(!VMManager::SaveStateToBuffer(&state, &save_error));
			CHECK_IN_CHILD(save_error.GetDescription().find("memory card is busy") != std::string::npos);
			CHECK_IN_CHILD(state == saved);
			Error load_error;
			CHECK_IN_CHILD(!VMManager::LoadStateFromBuffer(state, &load_error));
			CHECK_IN_CHILD(load_error.GetDescription().find("memory card is busy") != std::string::npos);
			CHECK_IN_CHILD(cpuRegs.pc == running_pc);

			MemcardBusy::ClearBusy();
			CHECK_IN_CHILD(VMManager::LoadStateFromBuffer(state, nullptr));
			CHECK_IN_CHILD(cpuRegs.pc == kGamePc);
			CHECK_IN_CHILD(VMManager::SaveStateToBuffer(&state, nullptr));
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

// What the pacing holds back belongs to the game that ran before the load.
TEST_F(VMReset, AStateFromMemoryLeavesNothingOfTheGameBefore)
{
	EXPECT_EXIT(
		{
			PauseSavableGame();
			std::vector<u8> state;
			CHECK_IN_CHILD(VMManager::SaveStateToBuffer(&state, nullptr));
			GSPace::SeedHoldsForTest();
			CHECK_IN_CHILD(GSPace::HeldSignalsForTest() != 0);
			CHECK_IN_CHILD(VMManager::LoadStateFromBuffer(state, nullptr));
			CHECK_IN_CHILD(GSPace::HeldSignalsForTest() == 0);
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

namespace
{
	template <u32 addr>
	void HwWrite(u32 value)
	{
		hwWrite32<(addr >> 12) & 0xf>(addr, value);
	}

	void SuspendDmac() { HwWrite<DMAC_ENABLEW>(0x00011201); }
	void ResumeDmac() { HwWrite<DMAC_ENABLEW>(0x00001201); }

	constexpr u32 kDmaData = 0x00100000;

	struct DmaChannel
	{
		const char* name;
		EE_EventType event;
		DMACh& regs;
		void (*start)(); // as the game does it, with a write to CHCR
	};

	const DmaChannel kDmaChannels[] = {
		{"VIF0", DMAC_VIF0, vif0ch, []() { HwWrite<D0_CHCR>(0x101); }},
		{"VIF1", DMAC_VIF1, vif1ch, []() { HwWrite<D1_CHCR>(0x101); }},
		{"GIF", DMAC_GIF, gifch, []() { HwWrite<D2_CHCR>(0x101); }},
		{"IPU0", DMAC_FROM_IPU, ipu0ch, []() { HwWrite<D3_CHCR>(0x100); }},
		{"IPU1", DMAC_TO_IPU, ipu1ch, []() { HwWrite<D4_CHCR>(0x101); }},
		{"SIF0", DMAC_SIF0, sif0ch, []() { HwWrite<D5_CHCR>(0x184); }},
		{"SIF1", DMAC_SIF1, sif1ch, []() { HwWrite<D6_CHCR>(0x100); }},
		{"SPR0", DMAC_FROM_SPR, spr0ch, []() { HwWrite<D8_CHCR>(0x100); }},
		{"SPR1", DMAC_TO_SPR, spr1ch, []() { HwWrite<D9_CHCR>(0x100); }},
	};

	// A machine out of reset with the DMAC on, and a transfer of `qwc` quadwords of zeros set up on every channel.
	void ResetForDma(u32 qwc)
	{
		VMManager::Reset();
		std::memset(&eeMem->Main[kDmaData], 0, 0x10000);
		HwWrite<DMAC_CTRL>(1);
		for (const DmaChannel& ch : kDmaChannels)
		{
			ch.regs.madr = kDmaData;
			ch.regs.qwc = (&ch.regs == &sif0ch) ? 0 : qwc;
		}
	}

	// What can be seen of a channel from outside: its registers, and whether it has an event to come or waits.
	std::string DmaState(const DmaChannel& ch)
	{
		return fmt::format("{} chcr {:x} madr {:x} qwc {:x} event {} at {}+{} waits {} sif {}{}", ch.name, ch.regs.chcr._u32, ch.regs.madr,
			ch.regs.qwc, (cpuRegs.interrupt >> ch.event) & 1, cpuRegs.sCycle[ch.event], cpuRegs.eCycle[ch.event],
			(cpuRegs.dmastall >> ch.event) & 1, sif0.ee.busy, sif1.ee.busy);
	}

	void CheckSame(const std::string& now, const std::string& expected)
	{
		if (now != expected)
			std::fprintf(stderr, "now:      %s\nexpected: %s\n", now.c_str(), expected.c_str());
		CHECK_IN_CHILD(now == expected);
	}
} // namespace

// A game suspends the DMAC, starts a transfer and lets the DMAC go on. A state saved in between and loaded later, when the
// transfer it holds has long been forgotten, still starts it.
TEST_F(VMReset, ADmaThatWaitsForTheDmacStartsAfterALoad)
{
	EXPECT_EXIT(
		{
			PauseSavableGame();
			for (const DmaChannel& ch : kDmaChannels)
			{
				ResetForDma(4);
				SuspendDmac();
				ch.start();
				const std::string waiting = DmaState(ch);
				std::vector<u8> state;
				CHECK_IN_CHILD(VMManager::SaveStateToBuffer(&state, nullptr));
				ResumeDmac();
				const std::string started = DmaState(ch);
				CHECK_IN_CHILD(started != waiting);

				CHECK_IN_CHILD(VMManager::LoadStateFromBuffer(state, nullptr));
				CheckSame(DmaState(ch), waiting);
				ResumeDmac();
				CheckSame(DmaState(ch), started);
			}
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

namespace
{
	// Takes the channel's events, as the event test does, until it has none and waits.
	void RunVif1UntilItWaits()
	{
		constexpr u32 events = (1 << DMAC_VIF1) | (1 << DMAC_MFIFO_VIF);
		for (int i = 0; i < 100 && (cpuRegs.interrupt & events); i++)
		{
			const bool mfifo = (cpuRegs.interrupt & (1 << DMAC_MFIFO_VIF)) != 0;
			cpuClearInt(mfifo ? DMAC_MFIFO_VIF : DMAC_VIF1);
			mfifo ? vifMFIFOInterrupt() : vif1Interrupt();
		}
		CHECK_IN_CHILD(!(cpuRegs.interrupt & events));
	}

	void EmptyMfifo(int drain)
	{
		dmacRegs.ctrl.MFD = drain;
		dmacRegs.rbor.ADDR = kDmaData;
		dmacRegs.rbsr._u32 = 0x3ff0;
		spr0ch.madr = kDmaData;
	}

	struct BegunDma
	{
		const char* name;
		const DmaChannel& channel;
		void (*start)();
	};

	// Transfers that have begun and have no event to come, beside those of kDmaChannels.
	const BegunDma kWaitingDmas[] = {
		{"VIF0 stopped", kDmaChannels[0], []() {
			 vif0Regs.stat.VSS = true;
			 kDmaChannels[0].start();
		 }},
		{"VIF1 stopped", kDmaChannels[1], []() {
			 vif1Regs.stat.VSS = true;
			 kDmaChannels[1].start();
		 }},
		{"VIF1 with an empty MFIFO", kDmaChannels[1], []() {
			 EmptyMfifo(MFD_VIF1);
			 vif1ch.qwc = 0;
			 vif1ch.tadr = kDmaData;
			 HwWrite<D1_CHCR>(0x105);
			 RunVif1UntilItWaits();
		 }},
		{"GIF with path 3 masked", kDmaChannels[2], []() {
			 gifRegs.stat.M3R = true;
			 kDmaChannels[2].start();
			 CHECK_IN_CHILD(!(cpuRegs.interrupt & (1 << DMAC_GIF)));
		 }},
		{"GIF with an empty MFIFO", kDmaChannels[2], []() {
			 EmptyMfifo(MFD_GIF);
			 gifch.qwc = 0;
			 gifch.tadr = kDmaData;
			 HwWrite<D2_CHCR>(0x105);
			 CHECK_IN_CHILD(!(cpuRegs.interrupt & ((1 << DMAC_GIF) | (1 << DMAC_MFIFO_GIF))));
		 }},
		{"SIF1 at the stall address", kDmaChannels[6], []() {
			 dmacRegs.ctrl.STD = STD_SIF1;
			 kDmaChannels[6].start();
		 }},
	};
} // namespace

// A transfer that had begun when the game suspended the DMAC goes on from where it was. Started again, it would lose or
// repeat a part.
TEST_F(VMReset, ADmaSuspendedHalfWayIsNotStartedAgainAfterALoad)
{
	EXPECT_EXIT(
		{
			PauseSavableGame();
			std::vector<BegunDma> begun(std::begin(kWaitingDmas), std::end(kWaitingDmas));
			for (const DmaChannel& ch : kDmaChannels)
				begun.push_back({ch.name, ch, ch.start});
			for (const BegunDma& dma : begun)
			{
				ResetForDma(0x800);
				dma.start();
				SuspendDmac();
				if (!dma.channel.regs.chcr.STR || dmacQueuedForTest() != 0)
					std::fprintf(stderr, "%s is not under way\n", dma.name);
				CHECK_IN_CHILD(dma.channel.regs.chcr.STR && dmacQueuedForTest() == 0);
				const std::string suspended = DmaState(dma.channel);
				std::vector<u8> state;
				CHECK_IN_CHILD(VMManager::SaveStateToBuffer(&state, nullptr));

				VMManager::Reset();
				CHECK_IN_CHILD(VMManager::LoadStateFromBuffer(state, nullptr));
				if (dmacQueuedForTest() != 0)
					std::fprintf(stderr, "%s would start again: %x\n", dma.name, dmacQueuedForTest());
				CHECK_IN_CHILD(dmacQueuedForTest() == 0);
				CheckSame(DmaState(dma.channel), suspended);
				ResumeDmac();
				CheckSame(DmaState(dma.channel), suspended);
			}
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

// The same with the whole DMAC switched off instead of suspended.
TEST_F(VMReset, ADmaThatWaitsForTheDmacToBeSwitchedOnStartsAfterALoad)
{
	EXPECT_EXIT(
		{
			PauseSavableGame();
			ResetForDma(4);
			HwWrite<DMAC_CTRL>(0);
			HwWrite<D9_CHCR>(0x100);
			std::vector<u8> state;
			CHECK_IN_CHILD(VMManager::SaveStateToBuffer(&state, nullptr));
			HwWrite<DMAC_CTRL>(1);
			CHECK_IN_CHILD(spr1ch.qwc == 0);
			CHECK_IN_CHILD(VMManager::LoadStateFromBuffer(state, nullptr));
			CHECK_IN_CHILD(spr1ch.qwc == 4);
			HwWrite<DMAC_CTRL>(1);
			CHECK_IN_CHILD(spr1ch.qwc == 0);
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

// The machine after a reset knows nothing of a transfer that waited before it. Left over, it would run a step of the
// channel's next transfer a second time.
TEST_F(VMReset, AResetForgetsADmaThatWaitedForTheDmac)
{
	EXPECT_EXIT(
		{
			PauseSavableGame();
			ResetForDma(4);
			SuspendDmac();
			HwWrite<D9_CHCR>(0x100);

			ResetForDma(0x800);
			HwWrite<D9_CHCR>(0x100);
			CHECK_IN_CHILD(spr1ch.qwc == 0x400); // a step is as much as the scratchpad holds
			SuspendDmac();
			ResumeDmac();
			CHECK_IN_CHILD(spr1ch.qwc == 0x400);
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

// The stall flag of SIF1 is in no state. A chain that the stall control has no say in goes on after a load, whatever was
// held before it.
TEST_F(VMReset, AStateDoesNotLoadIntoTheSif1StallOfTheGameBefore)
{
	EXPECT_EXIT(
		{
			PauseSavableGame();
			ResetForDma(0);
			u32* const tags = reinterpret_cast<u32*>(&eeMem->Main[kDmaData]);
			tags[0] = 64 | (TAG_CNT << 28);
			dmacRegs.ctrl.STD = STD_SIF1; // the stall address is 0
			sif1ch.tadr = kDmaData;
			HwWrite<D6_CHCR>(0x104);
			CHECK_IN_CHILD(sif1ch.qwc == 32); // the rest waits for room
			std::vector<u8> state;
			CHECK_IN_CHILD(VMManager::SaveStateToBuffer(&state, nullptr));

			HwWrite<D6_CHCR>(0);
			sif1ch.madr = kDmaData;
			sif1ch.qwc = 64;
			sif1.fifo.clear();
			HwWrite<D6_CHCR>(0x100);
			CHECK_IN_CHILD(sif1ch.qwc == 64); // held

			CHECK_IN_CHILD(VMManager::LoadStateFromBuffer(state, nullptr));
			sif1.fifo.clear();
			SIF1Dma();
			CHECK_IN_CHILD(sif1ch.qwc == 0);
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

// A stalled transfer has told the game so once, with the stall interrupt. It does not tell it again after a load.
TEST_F(VMReset, ASif1TransferThatStallsIsStillHeldAfterALoad)
{
	EXPECT_EXIT(
		{
			PauseSavableGame();
			ResetForDma(64);
			dmacRegs.ctrl.STD = STD_SIF1;
			dmacRegs.stadr.ADDR = kDmaData;
			HwWrite<D6_CHCR>(0x100);
			CHECK_IN_CHILD(sif1ch.qwc == 64);
			constexpr u32 stall = 1 << DMAC_STALL_SIS;
			CHECK_IN_CHILD(psHu32(DMAC_STAT) & stall);
			HwWrite<DMAC_STAT>(stall);
			CHECK_IN_CHILD(!(psHu32(DMAC_STAT) & stall));
			std::vector<u8> state;
			CHECK_IN_CHILD(VMManager::SaveStateToBuffer(&state, nullptr));

			dmacRegs.stadr.ADDR = kDmaData + 0x10000;
			SIF1Dma();
			CHECK_IN_CHILD(sif1ch.qwc == 32);

			CHECK_IN_CHILD(VMManager::LoadStateFromBuffer(state, nullptr));
			SIF1Dma();
			CHECK_IN_CHILD(sif1ch.qwc == 64);
			CHECK_IN_CHILD(!(psHu32(DMAC_STAT) & stall));
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

// VU1's thread leaves a LABEL for the EE to take in. A reset drops one that was not taken: the next LABEL is merged with it.
TEST_F(VMReset, ALabelOfTheVu1ThreadEndsWithTheMachine)
{
	EXPECT_EXIT(
		{
			PauseSavableGame();
			vu1Thread.gsLabel = 0xffffffff'12345678;
			vu1Thread.gsSignal = 0xffffffff'12345678;
			VMManager::Reset();
			CHECK_IN_CHILD(vu1Thread.gsLabel.load() == 0);
			CHECK_IN_CHILD(vu1Thread.gsSignal.load() == 0);
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

// The console's clock is set from the time zone in the BIOS's own memory, at every reset and not only at the first.
TEST_F(VMReset, TheClockSettingsAreReadAgain)
{
	EXPECT_EXIT(
		{
			PauseSavableGame();
			VMManager::Reset();
			const int offset = configParams1.timezoneOffset;
			// A game that starts without the BIOS's intro reads them, and can change its copy.
			ReadOSDConfigParames();
			configParams1.timezoneOffset = offset + 60;
			VMManager::Reset();
			CHECK_IN_CHILD(configParams1.timezoneOffset == offset);
			// And the BIOS can change them before the game reads them.
			CHECK_IN_CHILD(!ParamsRead);
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

// A BIOS that does not fill the ROM, as an arcade board's 2 MB, leaves the rest of it empty, whichever BIOS ran before.
TEST_F(VMReset, AShortBiosHasNothingOfTheBiosBefore)
{
	EXPECT_EXIT(
		{
			PauseSavableGame();
			EmuFolders::Bios = EmuFolders::Savestates;
			// A ROM directory with the version in it, as LoadBiosVersion() reads it.
			const auto write = [](const char* name, size_t size) {
				std::vector<u8> image(size, 0xaa);
				std::memset(image.data(), 0, 0x100);
				const auto record = [&image](size_t index, const char* file, u32 file_size) {
					std::memcpy(&image[index * 16], file, std::strlen(file));
					std::memcpy(&image[index * 16 + 12], &file_size, sizeof(file_size));
				};
				record(0, "RESET", 0x10);
				record(1, "ROMDIR", 0x40);
				record(2, "ROMVER", 0x10);
				std::memcpy(&image[0x50], "0190AC20030623", 14);
				if (size > 3 * _1mb)
					image[3 * _1mb] = 0x55; // the checksum is an XOR of words, which cancels equal ones
				CHECK_IN_CHILD(FileSystem::WriteBinaryFile(Path::Combine(EmuFolders::Bios, name).c_str(), image.data(), image.size()));
			};
			write("long.bin", 4 * _1mb);
			write("short.bin", 2 * _1mb);

			EmuConfig.BaseFilenames.Bios = "short.bin";
			CHECK_IN_CHILD(LoadBIOS() == BIOSLoadResult::Loaded);
			const u32 checksum = BiosChecksum;
			EmuConfig.BaseFilenames.Bios = "long.bin";
			CHECK_IN_CHILD(LoadBIOS() == BIOSLoadResult::Loaded);
			CHECK_IN_CHILD(BiosChecksum != checksum);
			EmuConfig.BaseFilenames.Bios = "short.bin";
			CHECK_IN_CHILD(LoadBIOS() == BIOSLoadResult::Loaded);
			CHECK_IN_CHILD(BiosChecksum == checksum);
			CHECK_IN_CHILD(BiosRom[3 * _1mb] == 0);
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

// The warning that the game was not saved to a card for a long time comes with every state that the player saves or loads.
// A frontend that rewinds takes one every frame.
TEST_F(VMReset, AStateInMemoryShowsNoWarningAboutTheCard)
{
	EXPECT_EXIT(
		{
			static int warnings = 0;
			PauseSavableGame();
			g_FrameCount = NUM_FRAMES_BEFORE_SAVESTATE_DEPENDENCY_WARNING + 1;
			ImGuiManager::SetOSDMessageHook([](std::string_view key, std::string_view, float) { warnings += (key == "MemcardBusy"); });
			CHECK_IN_CHILD(SaveTo(SlotPath(1)).empty());
			CHECK_IN_CHILD(warnings == 1);
			CHECK_IN_CHILD(VMManager::LoadState(SlotPath(1).c_str()));
			CHECK_IN_CHILD(warnings == 2);

			std::vector<u8> state;
			CHECK_IN_CHILD(VMManager::SaveStateToBuffer(&state, nullptr));
			CHECK_IN_CHILD(VMManager::LoadStateFromBuffer(state, nullptr));
			CHECK_IN_CHILD(warnings == 2);
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

namespace
{
	// Hardcore mode, on. The login it needs is one that never succeeds: no server has a name that ends in .invalid.
	void StartHardcoreMode()
	{
		static MemorySettingsInterface secrets;
		Host::Internal::SetSecretsSettingsLayer(&secrets);
		secrets.SetStringValue("Achievements", "Token", "token");
		Settings().SetStringValue("Achievements", "Username", "player");
		Settings().SetStringValue("Achievements", "Host", "http://achievements.invalid");
		Settings().SetBoolValue("Achievements", "Enabled", true);
		Settings().SetBoolValue("Achievements", "ChallengeMode", true);
		EmuFolders::Cache = ::testing::TempDir();
		EmuConfig.Achievements.Enabled = true;
		EmuConfig.Achievements.HardcoreMode = true;
		CHECK_IN_CHILD(Achievements::Initialize());
		CHECK_IN_CHILD(Achievements::ResetHardcoreMode(true));
		CHECK_IN_CHILD(Achievements::IsHardcoreModeActive());
	}
} // namespace

TEST_F(VMReset, AStateFromMemoryIsRefusedInHardcoreMode)
{
	EXPECT_EXIT(
		{
			PauseSavableGame();
			std::vector<u8> state;
			CHECK_IN_CHILD(VMManager::SaveStateToBuffer(&state, nullptr));
			cpuRegs.pc = kGamePc + 0x100;
			StartHardcoreMode();
			CHECK_IN_CHILD(VMManager::SaveStateToBuffer(&state, nullptr));
			CHECK_IN_CHILD(!VMManager::LoadStateFromBuffer(state, nullptr));
			Achievements::DisableHardcoreMode();
			CHECK_IN_CHILD(VMManager::LoadStateFromBuffer(state, nullptr));
			PassAndDeleteStates();
		},
		::testing::ExitedWithCode(0), "");
}

namespace
{
	// A game with the PINE server on, for tools outside the emulator.
	void PauseGameWithPine()
	{
		PauseGameWithSettings();
		setenv("XDG_RUNTIME_DIR", EmuFolders::DataRoot.c_str(), 1);
		Settings().SetBoolValue("EmuCore", "EnablePINE", true);
		VMManager::ApplySettings();
		CHECK_IN_CHILD(PINEServer::IsInitialized());
	}

	// Whether the server takes a request that reads memory.
	bool PineAnswers()
	{
		const bool answers = PineDebug::BeginLegacy();
		if (answers)
			PineDebug::EndLegacy();
		return answers;
	}

	void RunPostedTasks()
	{
		for (const StubHost::CpuThreadTask& task : StubHost::TakeCpuThreadTasks())
			task.function();
	}
} // namespace

TEST_F(VMSettings, PineAnswersNothingInHardcoreMode)
{
	EXPECT_EXIT(
		{
			PauseGameWithPine();
			CHECK_IN_CHILD(PineAnswers());
			StartHardcoreMode();
			CHECK_IN_CHILD(!PineAnswers());
			RunPostedTasks();
			VMManager::ApplySettings();
			CHECK_IN_CHILD(!PineAnswers());
			CHECK_IN_CHILD(!PINEServer::IsInitialized());
			PassAndDeleteData();
		},
		::testing::ExitedWithCode(0), "");
}

TEST_F(VMSettings, PineIsBackWhenThePlayerEndsHardcoreMode)
{
	EXPECT_EXIT(
		{
			PauseGameWithPine();
			StartHardcoreMode();
			VMManager::ApplySettings();
			Settings().SetBoolValue("Achievements", "ChallengeMode", false);
			VMManager::ApplySettings();
			CHECK_IN_CHILD(!Achievements::IsHardcoreModeActive());
			CHECK_IN_CHILD(PINEServer::IsInitialized());
			CHECK_IN_CHILD(PineAnswers());
			PINEServer::Deinitialize();
			PassAndDeleteData();
		},
		::testing::ExitedWithCode(0), "");
}

// As for a game that turns out to have no achievements.
TEST_F(VMSettings, PineIsBackWhenHardcoreModeEndsByItself)
{
	EXPECT_EXIT(
		{
			PauseGameWithPine();
			StartHardcoreMode();
			VMManager::ApplySettings();
			Achievements::DisableHardcoreMode();
			RunPostedTasks();
			CHECK_IN_CHILD(PINEServer::IsInitialized());
			CHECK_IN_CHILD(PineAnswers());
			PINEServer::Deinitialize();
			PassAndDeleteData();
		},
		::testing::ExitedWithCode(0), "");
}

// The end of the CPU thread ends hardcore mode too. On a phone the next game starts another CPU thread.
TEST_F(VMSettings, PineStaysClosedFromTheEndOfTheCpuThreadToTheNext)
{
	struct Case
	{
		const char* name;
		bool hardcore;
		bool at_once;
	};
	for (const auto& [name, hardcore, at_once] : {
			 Case{"no hardcore mode", false, false},
			 Case{"hardcore mode, posted tasks run after the CPU thread", true, false},
			 Case{"hardcore mode, posted tasks run at once", true, true},
		 })
	{
		SCOPED_TRACE(name);
		EXPECT_EXIT(
			{
				PauseGameWithPine();
				if (hardcore)
					StartHardcoreMode();
				VMManager::ApplySettings();
				RunPostedTasks();
				CHECK_IN_CHILD(PINEServer::IsInitialized() == !hardcore);
				StubHost::SetRunCpuThreadTasksAtOnce(at_once);

				VMManager::Internal::SetStateForTests(VMState::Shutdown);
				recompiler_tests::RecompilerTestEnvironment::Shutdown();
				VMManager::Internal::CPUThreadShutdown();
				CHECK_IN_CHILD(!Achievements::IsHardcoreModeActive());
				RunPostedTasks();
				CHECK_IN_CHILD(!PINEServer::IsInitialized());

				CHECK_IN_CHILD(VMManager::Internal::CPUThreadInitialize());
				CHECK_IN_CHILD(PINEServer::IsInitialized());
				PINEServer::Deinitialize();
				PassAndDeleteData();
			},
			::testing::ExitedWithCode(0), "");
	}
}

TEST_F(VMSettings, AChangeDuringAVideoKeepsTheShapeChosenForVideos)
{
	EXPECT_EXIT(
		{
			PauseGameWithSettings();
			SetGSString("AspectRatio", "16:9");
			SetGSString("FMVAspectRatioSwitch", "4:3");
			VMManager::ApplySettings();
			CHECK_IN_CHILD(EmuConfig.CurrentAspectRatio == AspectRatioType::R16_9);
			StartVideo();
			CHECK_IN_CHILD(EmuConfig.CurrentAspectRatio == AspectRatioType::R4_3);

			Settings().SetIntValue("EmuCore/GS", "OsdScale", 150);
			VMManager::ApplySettings();
			CHECK_IN_CHILD(EmuConfig.GS.OsdScale == 150.0f);
			CHECK_IN_CHILD(EmuConfig.CurrentAspectRatio == AspectRatioType::R4_3);

			// Another shape for videos shows at once.
			SetGSString("FMVAspectRatioSwitch", "Custom");
			VMManager::ApplySettings();
			CHECK_IN_CHILD(EmuConfig.CurrentAspectRatio == AspectRatioType::Custom);
			SetGSString("FMVAspectRatioSwitch", "Off");
			VMManager::ApplySettings();
			CHECK_IN_CHILD(EmuConfig.CurrentAspectRatio == AspectRatioType::R16_9);
			SetGSString("FMVAspectRatioSwitch", "Auto 4:3/3:2");
			VMManager::ApplySettings();
			CHECK_IN_CHILD(EmuConfig.CurrentAspectRatio == AspectRatioType::RAuto4_3_3_2);

			// After the video the game has its own shape, and keeps it.
			EndVideo();
			CHECK_IN_CHILD(!FMVstarted);
			CHECK_IN_CHILD(EmuConfig.CurrentAspectRatio == AspectRatioType::R16_9);
			VMManager::ApplySettings();
			CHECK_IN_CHILD(EmuConfig.CurrentAspectRatio == AspectRatioType::R16_9);
			PassAndDeleteData();
		},
		::testing::ExitedWithCode(0), "");
}

// With no shape chosen for videos, a video leaves alone what the player picked with the hotkey.
TEST_F(VMSettings, AVideoWithNoShapeOfItsOwnChangesNothing)
{
	EXPECT_EXIT(
		{
			PauseGameWithSettings();
			SetGSString("AspectRatio", "16:9");
			VMManager::ApplySettings();
			EmuConfig.CurrentAspectRatio = AspectRatioType::R10_7;
			StartVideo();
			CHECK_IN_CHILD(EmuConfig.CurrentAspectRatio == AspectRatioType::R10_7);
			EndVideo();
			CHECK_IN_CHILD(EmuConfig.CurrentAspectRatio == AspectRatioType::R10_7);
			PassAndDeleteData();
		},
		::testing::ExitedWithCode(0), "");
}

// A video that was playing when the machine was reset or stopped is not playing in what runs next.
TEST_F(VMSettings, AVideoEndsWithTheMachine)
{
	for (const bool stop : {false, true})
	{
		EXPECT_EXIT(
			{
				PauseGameWithSettings();
				SetGSString("AspectRatio", "16:9");
				SetGSString("FMVAspectRatioSwitch", "4:3");
				VMManager::ApplySettings();
				StartVideo();
				CHECK_IN_CHILD(EmuConfig.CurrentAspectRatio == AspectRatioType::R4_3);

				// A game whose videos are drawn in software goes back to its renderer, if there still is one.
				EmuConfig.Gamefixes.SoftwareRendererFMVHack = true;
				EmuConfig.GS.Renderer = GSRendererType::VK;
				if (stop)
					VMManager::Shutdown(false);
				else
					VMManager::Reset();
				CHECK_IN_CHILD(!FMVstarted);
				CHECK_IN_CHILD(EmuConfig.CurrentAspectRatio == AspectRatioType::R16_9);
				VMManager::ApplySettings();
				CHECK_IN_CHILD(EmuConfig.CurrentAspectRatio == AspectRatioType::R16_9);
				PassAndDeleteData();
			},
			::testing::ExitedWithCode(0), "");
	}
}

// A state from before a video takes the EE's clock back behind the last picture. The video still counts as over 0.2 seconds
// later, and a state from the middle of a video does not end it.
TEST_F(VMSettings, AVideoEndsAfterALoadThatTakesTheClockBack)
{
	EXPECT_EXIT(
		{
			PauseGameWithSettings();
			cpuRegs.cycle += 1000000000;
			StartVideo();
			cpuRegs.cycle -= 1000000000; // what the load does
			NextVblank(1);
			CHECK_IN_CHILD(FMVstarted);
			NextVblank(30000000);
			CHECK_IN_CHILD(FMVstarted);
			EndVideo();
			CHECK_IN_CHILD(!FMVstarted);
			PassAndDeleteData();
		},
		::testing::ExitedWithCode(0), "");
}

// The hotkey's choice is not stored. It outlasts a change of another setting, and ends when the stored choice changes.
TEST_F(VMSettings, AChangeKeepsTextureDumpingAsTheHotkeySetIt)
{
	for (const bool stored : {false, true})
	{
		EXPECT_EXIT(
			{
				PauseGameWithSettings();
				const auto store = [](bool dumping) {
					Settings().SetBoolValue("EmuCore/GS", "DumpReplaceableTextures", dumping);
					VMManager::ApplySettings();
				};
				const auto dumps = []() {
					MTGS::WaitGS(false);
					CHECK_IN_CHILD(GSConfig.DumpReplaceableTextures == EmuConfig.GS.DumpReplaceableTextures);
					return GSConfig.DumpReplaceableTextures;
				};
				store(stored);
				CHECK_IN_CHILD(VMManager::ToggleTextureDumping() == !stored);
				CHECK_IN_CHILD(dumps() == !stored);

				for (const int scale : {2, 3})
				{
					Settings().SetFloatValue("EmuCore/GS", "upscale_multiplier", static_cast<float>(scale));
					VMManager::ApplySettings();
					CHECK_IN_CHILD(EmuConfig.GS.UpscaleMultiplier == static_cast<float>(scale));
					CHECK_IN_CHILD(dumps() == !stored);
				}

				// Pressed again it is back at the stored choice, and a change of that counts at once.
				CHECK_IN_CHILD(VMManager::ToggleTextureDumping() == stored);
				store(!stored);
				CHECK_IN_CHILD(dumps() == !stored);
				store(stored);
				CHECK_IN_CHILD(dumps() == stored);

				// So does one made while the hotkey's choice stands.
				CHECK_IN_CHILD(VMManager::ToggleTextureDumping() == !stored);
				store(!stored);
				CHECK_IN_CHILD(dumps() == !stored);
				store(stored);
				CHECK_IN_CHILD(dumps() == stored);
				PassAndDeleteData();
			},
			::testing::ExitedWithCode(0), "");
	}
}

// The next game starts with the stored choice.
TEST_F(VMSettings, TextureDumpingFromTheHotkeyEndsWithTheGame)
{
	EXPECT_EXIT(
		{
			PauseGameWithSettings();
			Settings().SetBoolValue("EmuCore/GS", "DumpReplaceableTextures", false);
			CHECK_IN_CHILD(VMManager::ToggleTextureDumping());
			VMManager::ApplySettings();
			CHECK_IN_CHILD(EmuConfig.GS.DumpReplaceableTextures);

			VMManager::Shutdown(false);
			CHECK_IN_CHILD(!EmuConfig.GS.DumpReplaceableTextures);
			CHECK_IN_CHILD(!VMManager::ToggleTextureDumping());
			VMManager::Internal::SetStateForTests(VMState::Paused);
			VMManager::ApplySettings();
			CHECK_IN_CHILD(!EmuConfig.GS.DumpReplaceableTextures);
			PassAndDeleteData();
		},
		::testing::ExitedWithCode(0), "");
}

// The deinterlacing a patch asks for is what the picture is made with, on the GS thread, as soon as the patch is on.
TEST_F(VMSettings, APatchSwitchedOnOrOffChangesTheDeinterlacing)
{
	EXPECT_EXIT(
		{
			PauseGameWithSettings();
			const std::string patch = "[Weave]\ngsinterlacemode=2\npatch=0,EE,00100000,word,00000000\n";
			CHECK_IN_CHILD(FileSystem::WriteStringToFile((EmuFolders::Patches + "/00000000.pnach").c_str(), patch));
			MTGS::WaitGS(false);
			CHECK_IN_CHILD(GSConfig.InterlaceMode == GSInterlaceMode::Automatic);

			Settings().SetStringList("Patches", "Enable", {"Weave"});
			VMManager::ReloadPatches(true, true, false, false);
			MTGS::WaitGS(false);
			CHECK_IN_CHILD(EmuConfig.GS.InterlaceMode == GSInterlaceMode::WeaveTFF);
			CHECK_IN_CHILD(GSConfig.InterlaceMode == GSInterlaceMode::WeaveTFF);

			Settings().SetStringList("Patches", "Enable", {});
			VMManager::ReloadPatches(false, true, false, false);
			MTGS::WaitGS(false);
			CHECK_IN_CHILD(EmuConfig.GS.InterlaceMode == GSInterlaceMode::Automatic);
			CHECK_IN_CHILD(GSConfig.InterlaceMode == GSInterlaceMode::Automatic);
			PassAndDeleteData();
		},
		::testing::ExitedWithCode(0), "");
}

// The textures of the old folder's pack are on the GPU. They go with the list of its files.
TEST_F(VMSettings, AnotherTextureFolderDropsTheTexturesOfTheOldOne)
{
	EXPECT_EXIT(
		{
			static int sources_and_hashes = 0;
			static int others = 0;
			class Renderer final : public GSRenderer
			{
				GSTexture* GetOutput(int, float&, int&) override { return nullptr; }
				void Draw() override {}
				void PurgeTextureCache(bool sources, bool targets, bool hash_cache) override
				{
					((sources && !targets && hash_cache) ? sources_and_hashes : others)++;
				}
			};

			PauseGameWithSettings();
			Settings().SetBoolValue("EmuCore/GS", "LoadTextureReplacements", true);
			VMManager::ApplySettings();
			BiosSerial = "TEST-00001";
			CHECK_IN_CHILD(VMManager::ChangeDisc(CDVD_SourceType::NoDisc, {}));
			MTGS::RunOnGSThread([]() { g_gs_renderer = std::make_unique<Renderer>(); });
			VMManager::Internal::UpdateEmuFolders();
			MTGS::WaitGS(false);
			CHECK_IN_CHILD(sources_and_hashes == 0);
			CHECK_IN_CHILD(!GSTextureReplacements::HasAnyReplacementTextures());

			const std::string pack = EmuFolders::DataRoot + "/other_textures/TEST-00001/replacements";
			CHECK_IN_CHILD(FileSystem::CreateDirectoryPath(pack.c_str(), true));
			CHECK_IN_CHILD(FileSystem::WriteStringToFile((pack + "/0123456789abcdef-00005500.png").c_str(), "a picture"));
			Settings().SetStringValue("Folders", "Textures", "other_textures");
			VMManager::Internal::UpdateEmuFolders();
			MTGS::WaitGS(false);
			CHECK_IN_CHILD(sources_and_hashes == 1);
			CHECK_IN_CHILD(others == 0);
			CHECK_IN_CHILD(GSTextureReplacements::HasAnyReplacementTextures());
			PassAndDeleteData();
		},
		::testing::ExitedWithCode(0), "");
}

// What the thread placement may switch can change without a settings load, as by the PS1 mode of a game, in which the IOP
// has no thread of its own. The first load to see that can be the one that switches a thread for a trial.
TEST_F(VMSettings, AThreadIsSwitchedForATrialThoughWhatIsAllowedHasChanged)
{
	if (Placement::ConfiguredProcessorCount() == 0)
		GTEST_SKIP() << "the thread placement does not know this host's processors";
	for (const bool on : {false, true})
	{
		EXPECT_EXIT(
			{
				IopThread::SetRecompilerTestHarness(false); // it forbids the IOP thread
				PauseGameWithSettings();
				const Placement::Plan before = {.vu1_thread = !on};
				Placement::ApplyPlanForTests(before);
				CHECK_IN_CHILD(EmuConfig.Speedhacks.vuThread == !on);

				psxHu32(HW_ICFG) |= 1 << 3; // PS1 mode
				const Placement::Plan trial = {.vu1_thread = on};
				Placement::ApplyPlanForTests(trial);
				CHECK_IN_CHILD(EmuConfig.Speedhacks.vuThread == on);
				Placement::ApplyPlanForTests(before);
				CHECK_IN_CHILD(EmuConfig.Speedhacks.vuThread == !on);

				// When the player has forced the thread and leaves it to Auto again, nothing of the trial is left.
				Placement::ApplyPlanForTests(trial);
				for (const ThreadSetting choice : {on ? ThreadSetting::On : ThreadSetting::Off, ThreadSetting::Auto})
				{
					Settings().SetIntValue("EmuCore/Speedhacks", "VU1ThreadChoice", static_cast<int>(choice));
					VMManager::ApplySettings();
				}
				CHECK_IN_CHILD(EmuConfig.Speedhacks.vuThread == VMManager::Internal::VU1ThreadDefaultForHost());
				PassAndDeleteData();
			},
			::testing::ExitedWithCode(0), "");
	}
}

// ---- the hotkey that swaps the memory cards ----

namespace
{
	constexpr const char* kCardKeys[] = {"Slot1_Filename", "Slot2_Filename"};

	// A card whose first byte is `id`, which no other card of the test has.
	void CreateCard(const char* name, u8 id)
	{
		CHECK_IN_CHILD(FileMcd_CreateNewCard(name, MemoryCardType::File, MemoryCardFileType::PS2_8MB));
		const std::string path = Path::Combine(EmuFolders::MemoryCards, name);
		const auto file = FileSystem::OpenManagedCFile(path.c_str(), "r+b");
		CHECK_IN_CHILD(file && std::fwrite(&id, 1, 1, file.get()) == 1);
	}

	// The game finds the cards `first` and `second` in the console's slots.
	bool CardsInSlots(u8 first, u8 second)
	{
		for (u32 port = 0; port < 2; port++)
		{
			u8 id = 0;
			if (!FileMcd_Read(port, 0, &id, 0, 1) || id != (port == 0 ? first : second))
				return false;
		}
		return true;
	}

	bool StoresCards(const SettingsInterface& settings, const char* first, const char* second)
	{
		return settings.GetStringValue("MemoryCards", kCardKeys[0]) == first &&
			   settings.GetStringValue("MemoryCards", kCardKeys[1]) == second;
	}

	// Presses the hotkey. The game sees both cards leave their slots.
	void SwapCards()
	{
		FileMcd_CancelEject();
		FileMcd_Swap();
		for (u32 port = 0; port < 2; port++)
			CHECK_IN_CHILD(mcds[port][0].autoEjectTicks > 0);
	}

	// A paused game with the cards 1 and 2 in the global settings.
	void PauseGameWithCards()
	{
		PauseGameWithSettings();
		CreateCard("one.ps2", 1);
		CreateCard("two.ps2", 2);
		CreateCard("game.ps2", 3);
		Settings().SetStringValue("MemoryCards", kCardKeys[0], "one.ps2");
		Settings().SetStringValue("MemoryCards", kCardKeys[1], "two.ps2");
		VMManager::ApplySettings();
		CHECK_IN_CHILD(CardsInSlots(1, 2));
		StubHost::TakeBaseSettingCommits();
	}

	// The running game's settings, stored in its file.
	void SetGameSettings(INISettingsInterface& game)
	{
		CHECK_IN_CHILD(game.Save());
		{
			auto lock = Host::GetSettingsLock();
			Host::Internal::SetGameSettingsLayer(&game, lock);
		}
		VMManager::ApplySettings();
	}
} // namespace

// A game with a card of its own has the swap in its own settings. The cards of every other game stay as they are.
TEST_F(VMSettings, SwappingTheCardsOfAGameLeavesTheGlobalCardsAlone)
{
	for (const u32 own_slot : {0u, 1u})
	{
		EXPECT_EXIT(
			{
				PauseGameWithCards();
				INISettingsInterface game(EmuFolders::DataRoot + "/game.ini");
				game.SetStringValue("MemoryCards", kCardKeys[own_slot], "game.ps2");
				SetGameSettings(game);
				const char* const first = own_slot == 0 ? "game.ps2" : "one.ps2";
				const char* const second = own_slot == 0 ? "two.ps2" : "game.ps2";
				const u8 first_id = own_slot == 0 ? 3 : 1;
				const u8 second_id = own_slot == 0 ? 2 : 3;
				CHECK_IN_CHILD(CardsInSlots(first_id, second_id));

				const auto stored = [&game](const char* slot1, const char* slot2) {
					INISettingsInterface file(game.GetFileName());
					return file.Load() && StoresCards(file, slot1, slot2) && StoresCards(Settings(), "one.ps2", "two.ps2");
				};
				SwapCards();
				CHECK_IN_CHILD(CardsInSlots(second_id, first_id));
				CHECK_IN_CHILD(stored(second, first));
				Settings().SetIntValue("EmuCore/GS", "OsdScale", 150);
				VMManager::ApplySettings(); // another setting changes, and the cards stay
				CHECK_IN_CHILD(CardsInSlots(second_id, first_id));

				SwapCards();
				CHECK_IN_CHILD(CardsInSlots(first_id, second_id));
				CHECK_IN_CHILD(stored(first, second));
				CHECK_IN_CHILD(StubHost::TakeBaseSettingCommits() == 0);
				PassAndDeleteData();
			},
			::testing::ExitedWithCode(0), "")
			<< "the game's own card is in slot " << own_slot + 1;
	}
}

// Auto-tune and the settings screens write the game's file while it runs, and the settings in use can be older than that.
TEST_F(VMSettings, SwappingTheCardsOfAGameKeepsWhatWasStoredForItMeanwhile)
{
	EXPECT_EXIT(
		{
			PauseGameWithCards();
			INISettingsInterface game(EmuFolders::DataRoot + "/game.ini");
			game.SetStringValue("MemoryCards", kCardKeys[0], "game.ps2");
			game.SetStringValue("EmuCore", "DiscPath", "old.iso");
			game.SetBoolValue("EmuCore", "EnableCheats", true);
			SetGameSettings(game);
			{
				INISettingsInterface other(game.GetFileName());
				CHECK_IN_CHILD(other.Load());
				other.SetStringValue("AutoTune", "Rejected0", "Blending|0");
				other.SetStringValue("EmuCore", "DiscPath", "new.iso");
				other.DeleteValue("EmuCore", "EnableCheats");
				CHECK_IN_CHILD(other.Save());
			}
			SwapCards();
			CHECK_IN_CHILD(CardsInSlots(2, 3));
			INISettingsInterface file(game.GetFileName());
			CHECK_IN_CHILD(file.Load());
			for (const INISettingsInterface* settings : {&file, &game})
			{
				CHECK_IN_CHILD(StoresCards(*settings, "two.ps2", "game.ps2"));
				CHECK_IN_CHILD(settings->GetStringValue("AutoTune", "Rejected0") == "Blending|0");
				CHECK_IN_CHILD(settings->GetStringValue("EmuCore", "DiscPath") == "new.iso");
				CHECK_IN_CHILD(!settings->ContainsValue("EmuCore", "EnableCheats"));
			}
			PassAndDeleteData();
		},
		::testing::ExitedWithCode(0), "");
}

TEST_F(VMSettings, CardsOfAGameWhoseSettingsCannotBeSavedAreNotSwapped)
{
	EXPECT_EXIT(
		{
			PauseGameWithCards();
			INISettingsInterface game(EmuFolders::DataRoot + "/game.ini");
			game.SetStringValue("MemoryCards", kCardKeys[0], "game.ps2");
			SetGameSettings(game);
			// No file can take the place of a folder.
			CHECK_IN_CHILD(FileSystem::DeleteFilePath(game.GetFileName().c_str()));
			CHECK_IN_CHILD(FileSystem::CreateDirectoryPath(game.GetFileName().c_str(), false));

			static std::string s_messages;
			ImGuiManager::SetOSDMessageHook([](std::string_view key, std::string_view, float) { s_messages.append(key).append(";"); });
			FileMcd_CancelEject();
			FileMcd_Swap();
			CHECK_IN_CHILD(s_messages == "MemoryCardSwap_NotStored;");
			CHECK_IN_CHILD(!FileMcd_IsAutoEjecting());
			VMManager::ApplySettings(); // nor with the next change of a setting
			CHECK_IN_CHILD(CardsInSlots(3, 2));
			CHECK_IN_CHILD(StoresCards(Settings(), "one.ps2", "two.ps2"));
			CHECK_IN_CHILD(StubHost::TakeBaseSettingCommits() == 0);
			PassAndDeleteData();
		},
		::testing::ExitedWithCode(0), "");
}

TEST_F(VMSettings, CardsOfAGameWhoseSettingsCannotBeReadAreNotSwapped)
{
	EXPECT_EXIT(
		{
			PauseGameWithCards();
			INISettingsInterface game(EmuFolders::DataRoot + "/game.ini");
			game.SetStringValue("MemoryCards", kCardKeys[0], "game.ps2");
			SetGameSettings(game);
			CHECK_IN_CHILD(chmod(game.GetFileName().c_str(), 0) == 0);
			if (FileSystem::ReadFileToString(game.GetFileName().c_str()).has_value())
				PassAndDeleteData(); // this user may read every file

			FileMcd_CancelEject();
			FileMcd_Swap();
			CHECK_IN_CHILD(CardsInSlots(3, 2));
			CHECK_IN_CHILD(chmod(game.GetFileName().c_str(), 0600) == 0);
			INISettingsInterface file(game.GetFileName());
			CHECK_IN_CHILD(file.Load());
			CHECK_IN_CHILD(file.GetStringValue("MemoryCards", kCardKeys[0]) == "game.ps2");
			CHECK_IN_CHILD(!file.ContainsValue("MemoryCards", kCardKeys[1]));
			PassAndDeleteData();
		},
		::testing::ExitedWithCode(0), "");
}

// Auto-tune stores what it has learned beside what the player chose for the game.
TEST_F(VMSettings, AutoTuneDoesNotReplaceAGamesSettingsThatCannotBeRead)
{
	EXPECT_EXIT(
		{
			PauseGameWithSettings();
			const std::string disc = EmuFolders::DataRoot + "/Game.iso";
			const std::vector<u8> image = DiscImageTest::MakeImage("SLUS_999.12", 0xc00000);
			CHECK_IN_CHILD(FileSystem::WriteBinaryFile(disc.c_str(), image.data(), image.size()));
			CHECK_IN_CHILD(VMManager::ChangeDisc(CDVD_SourceType::Iso, disc));
			INISettingsInterface file(VMManager::GetGameSettingsPath("SLUS-99912", VMManager::GetDiscCRC()));
			const auto auto_tune_stores = [](float resolution) {
				return AutoTune::EditRunningGameFile(
					[resolution](SettingsInterface& ini) { ini.SetFloatValue("EmuCore/GS", "upscale_multiplier", resolution); });
			};

			// A game that has no file yet gets one.
			CHECK_IN_CHILD(auto_tune_stores(4.0f));
			CHECK_IN_CHILD(file.Load() && file.GetFloatValue("EmuCore/GS", "upscale_multiplier", 0.0f) == 4.0f);
			file.SetBoolValue("EmuCore", "EnableCheats", true);
			CHECK_IN_CHILD(file.Save());

			CHECK_IN_CHILD(chmod(file.GetFileName().c_str(), 0) == 0);
			if (FileSystem::ReadFileToString(file.GetFileName().c_str()).has_value())
				PassAndDeleteData(); // this user may read every file
			CHECK_IN_CHILD(!auto_tune_stores(3.0f));
			CHECK_IN_CHILD(chmod(file.GetFileName().c_str(), 0600) == 0);
			CHECK_IN_CHILD(file.Reload() && file.GetBoolValue("EmuCore", "EnableCheats", false));
			CHECK_IN_CHILD(file.GetFloatValue("EmuCore/GS", "upscale_multiplier", 0.0f) == 4.0f);

			CHECK_IN_CHILD(auto_tune_stores(2.0f));
			CHECK_IN_CHILD(file.Reload() && file.GetBoolValue("EmuCore", "EnableCheats", false));
			CHECK_IN_CHILD(file.GetFloatValue("EmuCore/GS", "upscale_multiplier", 0.0f) == 2.0f);
			PassAndDeleteData();
		},
		::testing::ExitedWithCode(0), "");
}

// Every change of a setting reads the game's files again, also a change that could not be stored.
TEST_F(VMSettings, AGameKeepsItsSettingsWhileItsFilesCannotBeRead)
{
	EXPECT_EXIT(
		{
			PauseGameWithSettings();
			const auto resolution = []() { return EmuConfig.GS.UpscaleMultiplier; };
			const auto in_layers = [](const char* key) { return Host::GetStringSettingValue("Test", key, "none"); };
			const auto insert = [](const char* serial) {
				const std::string disc = EmuFolders::DataRoot + "/" + serial + ".iso";
				const std::vector<u8> image = DiscImageTest::MakeImage(serial, 0xc00000);
				CHECK_IN_CHILD(FileSystem::WriteBinaryFile(disc.c_str(), image.data(), image.size()));
				CHECK_IN_CHILD(VMManager::ChangeDisc(CDVD_SourceType::Iso, disc));
			};
			CHECK_IN_CHILD(FileSystem::CreateDirectoryPath(EmuFolders::InputProfiles.c_str(), true));
			INISettingsInterface profile(VMManager::GetInputProfilePath("Pad"));
			profile.SetStringValue("Test", "Binding", "first");
			CHECK_IN_CHILD(profile.Save());

			insert("SLUS_999.12");
			CHECK_IN_CHILD(resolution() == 1.0f);
			INISettingsInterface file(VMManager::GetGameSettingsPath("SLUS-99912", VMManager::GetDiscCRC()));
			file.SetFloatValue("EmuCore/GS", "upscale_multiplier", 4.0f);
			file.SetStringValue("EmuCore", "InputProfileName", "Pad");
			CHECK_IN_CHILD(file.Save());
			CHECK_IN_CHILD(VMManager::ReloadGameSettings());
			CHECK_IN_CHILD(resolution() == 4.0f && in_layers("Binding") == "first");

			CHECK_IN_CHILD(chmod(file.GetFileName().c_str(), 0) == 0);
			if (FileSystem::ReadFileToString(file.GetFileName().c_str()).has_value())
				PassAndDeleteData(); // this user may read every file
			VMManager::ReloadGameSettings();
			CHECK_IN_CHILD(resolution() == 4.0f && in_layers("Binding") == "first");

			// The input profile is a file of its own.
			profile.SetStringValue("Test", "Binding", "second");
			CHECK_IN_CHILD(profile.Save());
			VMManager::ReloadGameSettings();
			CHECK_IN_CHILD(resolution() == 4.0f && in_layers("Binding") == "second");
			CHECK_IN_CHILD(chmod(profile.GetFileName().c_str(), 0) == 0);
			VMManager::ReloadGameSettings();
			CHECK_IN_CHILD(resolution() == 4.0f && in_layers("Binding") == "second");

			// Another game does not get them.
			insert("SLUS_999.13");
			CHECK_IN_CHILD(resolution() == 1.0f && in_layers("Binding") == "none");
			insert("SLUS_999.12");
			CHECK_IN_CHILD(resolution() == 1.0f && in_layers("Binding") == "none");

			CHECK_IN_CHILD(chmod(file.GetFileName().c_str(), 0600) == 0);
			CHECK_IN_CHILD(chmod(profile.GetFileName().c_str(), 0600) == 0);
			VMManager::ReloadGameSettings();
			CHECK_IN_CHILD(resolution() == 4.0f && in_layers("Binding") == "second");
			PassAndDeleteData();
		},
		::testing::ExitedWithCode(0), "");
}

// The card with the emulator's folders is taken out in the middle of a game, and put back.
TEST_F(VMSettings, AGameKeepsItsSettingsWhileTheirCardIsOut)
{
	for (const StorageOut how : TakenOut::Ways())
	{
		for (const bool old_name : {false, true}) // of the settings file, without the serial
		{
			EXPECT_EXIT(
				{
					PauseGameWithSettings();
					const auto resolution = []() { return EmuConfig.GS.UpscaleMultiplier; };
					const auto binding = []() { return Host::GetStringSettingValue("Test", "Binding", "none"); };
					EmuFolders::Settings = EmuFolders::DataRoot + "/inis";
					CHECK_IN_CHILD(FileSystem::CreateDirectoryPath(EmuFolders::Settings.c_str(), true));
					INISettingsInterface profile(VMManager::GetInputProfilePath("Pad"));
					profile.SetStringValue("Test", "Binding", "first");
					CHECK_IN_CHILD(profile.Save());

					const std::string disc = EmuFolders::DataRoot + "/Game.iso";
					const std::vector<u8> image = DiscImageTest::MakeImage("SLUS_999.12", 0xc00000);
					CHECK_IN_CHILD(FileSystem::WriteBinaryFile(disc.c_str(), image.data(), image.size()));
					CHECK_IN_CHILD(VMManager::ChangeDisc(CDVD_SourceType::Iso, disc));
					INISettingsInterface file(VMManager::GetGameSettingsPath(old_name ? "" : "SLUS-99912", VMManager::GetDiscCRC()));
					file.SetFloatValue("EmuCore/GS", "upscale_multiplier", 4.0f);
					file.SetStringValue("EmuCore", "InputProfileName", "Pad");
					CHECK_IN_CHILD(file.Save());
					CHECK_IN_CHILD(VMManager::ReloadGameSettings());
					CHECK_IN_CHILD(resolution() == 4.0f && binding() == "first");
					{
						TakenOut out(EmuFolders::DataRoot, how);
						VMManager::ReloadGameSettings();
						CHECK_IN_CHILD(resolution() == 4.0f && binding() == "first");
						CHECK_IN_CHILD(!AutoTune::EditRunningGameFile(
							[](SettingsInterface& ini) { ini.SetFloatValue("EmuCore/GS", "upscale_multiplier", 3.0f); }));
						VMManager::ReloadGameSettings();
						CHECK_IN_CHILD(resolution() == 4.0f && binding() == "first");

						// The folders are looked at again when one is changed.
						VMManager::Internal::UpdateEmuFolders();
						CHECK_IN_CHILD(!out.SomethingWasMade());
					}
					VMManager::ReloadGameSettings();
					CHECK_IN_CHILD(resolution() == 4.0f && binding() == "first");
					CHECK_IN_CHILD(AutoTune::EditRunningGameFile(
						[](SettingsInterface& ini) { ini.SetFloatValue("EmuCore/GS", "upscale_multiplier", 3.0f); }));
					VMManager::ReloadGameSettings();
					CHECK_IN_CHILD(resolution() == 3.0f && binding() == "first");

					// Deleting them is something else.
					CHECK_IN_CHILD(FileSystem::DeleteFilePath(profile.GetFileName().c_str()));
					VMManager::ReloadGameSettings();
					CHECK_IN_CHILD(resolution() == 3.0f && binding() == "none");
					CHECK_IN_CHILD(FileSystem::DeleteFilePath(file.GetFileName().c_str()));
					VMManager::ReloadGameSettings();
					CHECK_IN_CHILD(resolution() == 1.0f && binding() == "none");
					PassAndDeleteData();
				},
				::testing::ExitedWithCode(0), "")
				<< StorageOutName(how) << (old_name ? ", settings file of the old name" : "");
		}
	}
}

// Only this folder is on a card.
TEST_F(VMSettings, TheFolderOfTheGameSettingsIsNotMadeAgainInPlaceOfItsCard)
{
	for (const StorageOut how : TakenOut::Ways())
	{
		EXPECT_EXIT(
			{
				PauseGameWithSettings();
				EmuFolders::Settings = EmuFolders::DataRoot + "/inis";
				const std::string card = EmuFolders::DataRoot + "/card";
				CHECK_IN_CHILD(FileSystem::CreateDirectoryPath(card.c_str(), false));
				Settings().SetStringValue("Folders", "GameSettings", "card/gamesettings");
				CHECK_IN_CHILD(FileSystem::CreateDirectoryPath(EmuFolders::Settings.c_str(), true));
				VMManager::Internal::UpdateEmuFolders();
				CHECK_IN_CHILD(FileSystem::DirectoryExists((card + "/gamesettings").c_str()));
				{
					TakenOut out(card, how);
					VMManager::Internal::UpdateEmuFolders();
					CHECK_IN_CHILD(!out.SomethingWasMade());

					// Another one is, when it was chosen.
					Settings().SetStringValue("Folders", "GameSettings", "chosen");
					VMManager::Internal::UpdateEmuFolders();
					CHECK_IN_CHILD(FileSystem::DirectoryExists((EmuFolders::DataRoot + "/chosen").c_str()));
				}
				PassAndDeleteData();
			},
			::testing::ExitedWithCode(0), "")
			<< StorageOutName(how);
	}
}

// Without one the swap is for every game, and a game's settings get no cards from it.
TEST_F(VMSettings, SwappingTheGlobalCardsIsForEveryGame)
{
	for (const bool game_settings : {false, true})
	{
		EXPECT_EXIT(
			{
				PauseGameWithCards();
				INISettingsInterface game(EmuFolders::DataRoot + "/game.ini");
				game.SetBoolValue("EmuCore", "EnableCheats", false);
				if (game_settings)
					SetGameSettings(game);
				SwapCards();
				CHECK_IN_CHILD(CardsInSlots(2, 1));
				CHECK_IN_CHILD(StoresCards(Settings(), "two.ps2", "one.ps2"));
				CHECK_IN_CHILD(StubHost::TakeBaseSettingCommits() == 1);
				CHECK_IN_CHILD(!game.ContainsValue("MemoryCards", kCardKeys[0]));
				CHECK_IN_CHILD(!game.ContainsValue("MemoryCards", kCardKeys[1]));
				PassAndDeleteData();
			},
			::testing::ExitedWithCode(0), "")
			<< (game_settings ? "the game has settings" : "the game has no settings");
	}
}

// ---- a VU1 program that runs ----

namespace
{
	// VU1 programs, by their address in instruction pairs. kCount loops for some thousand cycles and jumps to kTail by
	// a register, so that kTail is compiled when VU1 gets there. kTail counts its runs in vi2, reads TOP into vi6, sends
	// a packet to the GS and ends. What follows its end counts in vi3, which must stay 0. Its product in vf3 is too large
	// for a host float and depends on the clamp mode. kNext counts in vi7.
	constexpr u32 kCount = 0, kTail = 64, kNext = 80, kEndless = 96;
	constexpr u32 kPacketQw = 0x3F0;
	constexpr u32 kTop = 0x155;
	constexpr u32 kMaxFloat = 0x7F7FFFFF;

	constexpr u32 kBusy = 0x100; // VPU_STAT: VU1 runs
	constexpr u32 kTStop = 0x400; // VPU_STAT: VU1 has stopped on a T bit

	constexpr u32 VifBase(u32 v) { return 0x03000000u | v; }
	constexpr u32 VifMscal(u32 pc) { return 0x14000000u | pc; }
	constexpr u32 VifMark(u32 v) { return 0x07000000u | v; }
	constexpr u32 kVifOffset0 = 0x02000000u;

	// What runs VU1's programs.
	enum class Vu1
	{
		MicroVu,
		AheadOfTime,
	};

	u32 Vi(u32 reg)
	{
		vu1Thread.WaitVU();
		return VU1.VI[reg].UL & 0xFFFF;
	}
	bool Vu1Busy() { return (VU0.VI[REG_VPU_STAT].UL & kBusy) != 0; }

	// The EE stores a quadword to VIF1's FIFO.
	void StoreToVif1(u32 x, u32 y, u32 z, u32 w)
	{
		alignas(16) mem128_t v;
		v._u32[0] = x;
		v._u32[1] = y;
		v._u32[2] = z;
		v._u32[3] = w;
		memWrite128(VIF1_FIFO, v);
	}
	void StartVu1(u32 pc) { StoreToVif1(VifBase(kTop), kVifOffset0, VifMscal(pc), 0); }

	// The EE's clock and event tests for `cycles`, or until `done`. The IOP and the counters stand still.
	bool RunEe(u32 cycles, const std::function<bool()>& done = nullptr)
	{
		EEoCycle = cpuRegs.cycle;
		EEsCycle = -1000000;
		nextStartCounter = cpuRegs.cycle;
		nextDeltaCounter = 0x7FFFFFFF;
		cpuRegs.nextEventCycle = cpuRegs.cycle;
		for (u32 i = 0; i < cycles; i++)
		{
			if (done && done())
				return true;
			cpuRegs.cycle++;
			if (static_cast<s64>(cpuRegs.cycle - cpuRegs.nextEventCycle) >= 0)
				_cpuEventTest_Shared();
		}
		return false;
	}
	bool RunVu1ToItsEnd()
	{
		return RunEe(20000, []() { return !Vu1Busy(); });
	}

	void ApplySettings()
	{
		VMManager::ApplySettings();
		EmuConfig.Gamefixes.InstantDMAHack = false; // on until a game has started, and then no event keeps to its time
	}
	void SetVu1Thread(bool on)
	{
		Settings().SetIntValue("EmuCore/Speedhacks", "VU1ThreadChoice", static_cast<int>(on ? ThreadSetting::On : ThreadSetting::Off));
		ApplySettings();
		CHECK_IN_CHILD(EmuConfig.Speedhacks.vuThread == on);
	}

	void SetEeRounding(FPRoundMode mode) { Settings().SetIntValue("EmuCore/CPU", "FPU.Roundmode", static_cast<int>(mode)); }
	void SetVu1Clamp(bool on) { Settings().SetBoolValue("EmuCore/CPU/Recompiler", "vu1Overflow", on); }

	// A paused game with the programs above in VU1 and Instant VU1 off. With `cache` VU1's code is kept in files.
	void PauseGameWithVu1(Vu1 compiler, bool thread, bool cache = false)
	{
		using namespace vu;
		alarm(20); // a VIF1 that waits for ever can keep one event test busy
		PauseGameWithSettings();
		mVUPersist::SetTestManualRecording(!cache);
		Pad::LoadConfig(MemorySettingsInterface()); // a save state has the pads
		CpuVU1 = &CpuMicroVU1;
		const bool aot = compiler == Vu1::AheadOfTime;
		vuaot::live::SetSynchronous(aot);
		vuaot::live::SetTierUpRuns(aot ? 2 : vuaot::live::kTierUpRuns);
		Settings().SetIntValue("EmuCore/Speedhacks", "IOPThreadChoice", static_cast<int>(ThreadSetting::Off));
		Settings().SetBoolValue("EmuCore/Speedhacks", "vu1Instant", false);
		Settings().SetBoolValue("EmuCore/CPU/Recompiler", "EnableVUAot", aot);
		Settings().SetBoolValue("EmuCore/CPU/Recompiler", "EnableVUProgramCache", cache);
		SetVu1Thread(thread);

		const auto lower = [](u32 op) { return VuOp{op, VNOP_U()}; };
		std::vector<VuOp> p(VU1_PROGSIZE / 8, NopPair());
		p[kCount + 0] = lower(VIADDIU_L(vi::vi1, vi::vi0, 1000));
		p[kCount + 1] = lower(VIADDIU_L(vi::vi5, vi::vi0, kTail));
		p[kCount + 5] = lower(VISUBIU_L(vi::vi1, vi::vi1, 1));
		p[kCount + 6] = lower(VIBNE_L(vi::vi1, vi::vi0, -2)); // back to kCount + 5
		p[kCount + 8] = lower(VJR_L(vi::vi5));
		p[kTail + 0] = VuOp{VIADDIU_L(vi::vi2, vi::vi2, 1), VMUL_U(mask::xyzw, vf::vf3, vf::vf1, vf::vf2)};
		p[kTail + 1] = lower(VXTOP_L(vi::vi6));
		p[kTail + 2] = lower(VIADDIU_L(vi::vi4, vi::vi0, kPacketQw));
		p[kTail + 3] = lower(VXGKICK_L(vi::vi4));
		p[kTail + 5] = EBitNopPair();
		p[kTail + 7] = lower(VIADDIU_L(vi::vi3, vi::vi3, 1));
		p[kTail + 8] = EBitNopPair();
		p[kNext + 0] = lower(VIADDIU_L(vi::vi7, vi::vi7, 1));
		p[kNext + 1] = EBitNopPair();
		p[kEndless + 0] = lower(VIBEQ_L(vi::vi0, vi::vi0, -1));
		for (u32 i = 0; i < p.size(); i++)
		{
			std::memcpy(VU1.Micro + i * 8, &p[i].lower, 4);
			std::memcpy(VU1.Micro + i * 8 + 4, &p[i].upper, 4);
		}
		const u32 packet[8] = {1u | (1u << 15), 1u << 28, 0xE, 0, 0x80808080u, 0, 0x01, 0}; // one A+D write of RGBAQ
		std::memcpy(VU1.Mem + kPacketQw * 16, packet, sizeof(packet));
		std::memset(VU1.VI, 0, sizeof(VU1.VI));
		VU1.VF[1].UL[0] = VU1.VF[1].UL[1] = VU1.VF[1].UL[2] = VU1.VF[1].UL[3] = 0x7F800000;
		VU1.VF[2].UL[0] = VU1.VF[2].UL[1] = VU1.VF[2].UL[2] = VU1.VF[2].UL[3] = 0x3F800000;
		VU0.VI[REG_VPU_STAT].UL = 0;
		VU0.VI[REG_FBRST].UL = 0;
		cpuRegs.interrupt = 0;
		cpuRegs.cycle = 100000000; // well past the length of a program, as in a game
		dmacRegs.ctrl.DMAE = true;
		CpuVU1->Reset();
	}

	// VU1 has run kCount three times, which with the ahead-of-time compiler is long enough for its code, and is in the
	// fourth run.
	void StartTheFourthRun()
	{
		const u64 tier_ups = vuaot::live::GetStats().tierUps;
		for (u32 run = 1; run <= 3; run++)
		{
			StartVu1(kCount);
			CHECK_IN_CHILD(Vu1Busy());
			CHECK_IN_CHILD(RunVu1ToItsEnd());
			CHECK_IN_CHILD(Vi(2) == run);
		}
		CHECK_IN_CHILD((vuaot::live::GetStats().tierUps > tier_ups) == EmuConfig.Cpu.Recompiler.EnableVUAot);
		VU1.VI[6].UL = 0;
		StartVu1(kCount);
		RunEe(100);
		CHECK_IN_CHILD(Vu1Busy());
		CHECK_IN_CHILD(Vi(2) == (EmuConfig.Speedhacks.vuThread ? 4 : 3));
	}

	u32 Vpu1Stat() { return VU0.VI[REG_VPU_STAT].UL & 0xFF00; }

	void ClearEeInterrupts()
	{
		psHu32(INTC_STAT) = 0;
		psHu32(INTC_MASK) = 0;
		CSRreg._u32 = 0;
		GSIMR._u32 = 0;
		GSSIGLBLID.SIGID = 0;
		GSSIGLBLID.LBLID = 0;
	}

	// As the VU1 thread does when a program has sent these to the GS.
	void LeaveGsInterrupts()
	{
		alignas(16) u32 signal[4] = {0x1234, 0xFFFFFFFF, GIF_A_D_REG_SIGNAL, 0};
		alignas(16) u32 finish[4] = {0, 0, GIF_A_D_REG_FINISH, 0};
		alignas(16) u32 label[4] = {0x5678, 0xFFFFFFFF, GIF_A_D_REG_LABEL, 0};
		for (u32* const packet : {signal, finish, label})
			Gif_HandlerAD_MTVU(reinterpret_cast<u8*>(packet));
	}
	bool EeHasGsInterrupts()
	{
		return CSRreg.SIGNAL && CSRreg.FINISH && GSSIGLBLID.SIGID == 0x1234 && GSSIGLBLID.LBLID == 0x5678 &&
			(psHu32(INTC_STAT) & (1u << INTC_GS)) != 0;
	}

	constexpr Vu1 kEveryVu1[] = {Vu1::MicroVu, Vu1::AheadOfTime};
} // namespace

// The VU1 thread is switched on while VU1 is in a program that was started without it. The program is over at once, as
// it would have been without the switch: it reads its own TOP and its packet goes to the GS before anything else.
TEST_F(VMSettings, SwitchingTheVu1ThreadOnFinishesTheProgram)
{
	for (const Vu1 compiler : kEveryVu1)
	{
		EXPECT_EXIT(
			{
				PauseGameWithVu1(compiler, false);
				SetEeRounding(FPRoundMode::Nearest);
				ApplySettings();
				StartTheFourthRun();
				SetEeRounding(FPRoundMode::ChopZero);
				std::vector<gif_test_hooks::GsPacket> packets;
				MTGS::WaitGS(false);
				gif_test_hooks::g_gs_packet_sink = &packets;
				SetVu1Thread(true);
				gif_test_hooks::g_gs_packet_sink = nullptr;
				CHECK_IN_CHILD(FPControlRegister::GetCurrent().GetRoundMode() == FPRoundMode::ChopZero);
				CHECK_IN_CHILD(!Vu1Busy());
				CHECK_IN_CHILD(Vi(2) == 4);
				CHECK_IN_CHILD(Vi(3) == 0);
				CHECK_IN_CHILD(Vi(6) == kTop);
				CHECK_IN_CHILD(packets.size() == 1);

				const u32 ends = vu1Thread.m_ato_ends.load();
				StartVu1(kCount);
				CHECK_IN_CHILD(RunVu1ToItsEnd());
				CHECK_IN_CHILD(Vi(2) == 5);
				CHECK_IN_CHILD(Vi(3) == 0);
				CHECK_IN_CHILD(vu1Thread.m_ato_ends.load() == ends + 1); // its code is made for the thread now
				PassAndDeleteData();
			},
			::testing::ExitedWithCode(0), "");
	}
}

// With VU1 idle the switch runs nothing, and a program without an end does not keep VU1 busy: with the thread on
// nothing would end that, and VIF1 would wait for good.
TEST_F(VMSettings, SwitchingTheVu1ThreadOnWithVu1IdleOrInAnEndlessProgram)
{
	EXPECT_EXIT(
		{
			PauseGameWithVu1(Vu1::MicroVu, false);
			VU1.VI[REG_TPC].UL = kNext;
			SetVu1Thread(true);
			CHECK_IN_CHILD(Vi(7) == 0);

			SetVu1Thread(false);
			StartVu1(kEndless);
			RunEe(100);
			CHECK_IN_CHILD(Vu1Busy());
			SetVu1Thread(true);
			CHECK_IN_CHILD(!Vu1Busy());
			PassAndDeleteData();
		},
		::testing::ExitedWithCode(0), "");
}

// The code of a program that is finished at the switch goes to the cache of the settings it was started with. Code made
// for the VU1 thread does not tell the EE that a program has ended, and the clamp mode changes with the thread here.
TEST_F(VMSettings, SwitchingTheVu1ThreadOnKeepsTheCodeCachesApart)
{
	for (const Vu1 compiler : kEveryVu1)
	{
		EXPECT_EXIT(
			{
				PauseGameWithVu1(compiler, false, true);
				CHECK_IN_CHILD(mVUPersist::IsRecordingEnabled());
				StartVu1(kCount);
				RunEe(100);
				CHECK_IN_CHILD(Vu1Busy());
				SetVu1Clamp(false);
				SetVu1Thread(true);
				CHECK_IN_CHILD(Vi(2) == 1);
				SetVu1Clamp(true);
				SetVu1Thread(false);
				for (u32 run = 2; run <= 6; run++)
				{
					StartVu1(kCount);
					CHECK_IN_CHILD(RunVu1ToItsEnd());
					CHECK_IN_CHILD(Vi(3) == 0);
					CHECK_IN_CHILD(Vi(2) == run);
					CHECK_IN_CHILD(VU1.VF[3].UL[0] == kMaxFloat);
				}

				SetVu1Clamp(false);
				ApplySettings();
				StartVu1(kCount);
				CHECK_IN_CHILD(RunVu1ToItsEnd());
				CHECK_IN_CHILD(VU1.VF[3].UL[0] != kMaxFloat); // or the clamp mode shows nothing
				PassAndDeleteData();
			},
			::testing::ExitedWithCode(0), "");
	}
}

// The VU1 thread runs a program to its end, and with Instant VU1 off VU1 stays busy for the EE for as long as the last
// ones took. Switched off in that time the thread leaves nothing to run: VU1 is idle, whatever runs its programs now,
// and the end of the busy time does not cut the next program short.
TEST_F(VMSettings, SwitchingTheVu1ThreadOffEndsTheBusyTime)
{
	for (const Vu1 compiler : kEveryVu1)
	{
		for (const bool to_interpreter : {false, true})
		{
			EXPECT_EXIT(
				{
					PauseGameWithVu1(compiler, true);
					StartTheFourthRun();
					Settings().SetBoolValue("EmuCore/CPU/Recompiler", "EnableVU1", !to_interpreter);
					SetVu1Thread(false);
					CHECK_IN_CHILD(vu1Thread.m_ends_seen == vu1Thread.m_ato_ends.load()); // none left for a later program
					if (to_interpreter)
						CpuVU1 = &CpuIntVU1; // as VMManager::Execute() does next
					RunEe(50);
					CHECK_IN_CHILD(Vi(3) == 0);
					CHECK_IN_CHILD(!Vu1Busy());
					CHECK_IN_CHILD(Vi(2) == 4);

					StartVu1(kCount);
					CHECK_IN_CHILD(RunVu1ToItsEnd());
					CHECK_IN_CHILD(Vi(2) == 5);
					RunEe(20000);
					CHECK_IN_CHILD(Vi(3) == 0);
					PassAndDeleteData();
				},
				::testing::ExitedWithCode(0), "");
		}
	}
}

// Another CPU setting changes and the VU1 thread stays as it is. The program goes on, and VU1 is busy until its end.
TEST_F(VMSettings, AnotherCpuSettingLeavesTheVu1ProgramAlone)
{
	for (const Vu1 compiler : kEveryVu1)
	{
		for (const bool thread : {false, true})
		{
			EXPECT_EXIT(
				{
					PauseGameWithVu1(compiler, thread);
					StartTheFourthRun();
					Settings().SetBoolValue("EmuCore/Speedhacks", "WaitLoop", !EmuConfig.Speedhacks.WaitLoop);
					ApplySettings();
					CHECK_IN_CHILD(Vu1Busy());
					CHECK_IN_CHILD(Vi(2) == (thread ? 4 : 3));
					CHECK_IN_CHILD(((cpuRegs.interrupt >> VU_MTVU_BUSY) & 1) == thread);
					CHECK_IN_CHILD(RunVu1ToItsEnd());
					CHECK_IN_CHILD(Vi(2) == 4);
					CHECK_IN_CHILD(Vi(6) == kTop);
					RunEe(20000);
					CHECK_IN_CHILD(Vi(3) == 0);
					PassAndDeleteData();
				},
				::testing::ExitedWithCode(0), "");
		}
	}
}

// A state saved while VU1 is busy and VIF1 waits for it, loaded with the VU1 thread as it was then or the other way.
// The program is run to its end once, and VIF1 goes on with what waits.
TEST_F(VMSettings, AStateSavedInAVu1ProgramLoadsWithTheVu1ThreadOnOrOff)
{
	for (const Vu1 compiler : kEveryVu1)
	{
		for (const bool saved_with_thread : {false, true})
		{
			for (const bool loaded_with_thread : {false, true})
			{
				EXPECT_EXIT(
					{
						PauseGameWithVu1(compiler, saved_with_thread);
						StartTheFourthRun();
						StoreToVif1(VifMark(1), VifMscal(kNext), VifMark(2), 0);
						CHECK_IN_CHILD(vif1Regs.mark == 1);
						const std::string path = EmuFolders::DataRoot + "/state.p2s";
						CHECK_IN_CHILD(SaveTo(path).empty());

						CHECK_IN_CHILD(RunEe(20000, []() { return vif1Regs.mark == 2 && !Vu1Busy(); }));
						SetVu1Thread(loaded_with_thread);
						CHECK_IN_CHILD(VMManager::LoadState(path.c_str()));
						CHECK_IN_CHILD(vif1Regs.mark == 1);
						CHECK_IN_CHILD(Vu1Busy() == (loaded_with_thread || !saved_with_thread));
						CHECK_IN_CHILD(loaded_with_thread || vu1Thread.m_ends_seen == vu1Thread.m_ato_ends.load());
						CHECK_IN_CHILD(RunEe(20000, []() { return vif1Regs.mark == 2 && !Vu1Busy(); }));
						CHECK_IN_CHILD(Vi(2) == 4);
						CHECK_IN_CHILD(Vi(3) == 0);
						CHECK_IN_CHILD(Vi(6) == kTop);
						CHECK_IN_CHILD(Vi(7) == 1);
						RunEe(20000);
						CHECK_IN_CHILD(Vi(3) == 0);
						CHECK_IN_CHILD(Vi(7) == 1);
						PassAndDeleteData();
					},
					::testing::ExitedWithCode(0), "");
			}
		}
	}
}

// A state can have VU1 busy after a program on the VU1 thread and no event that ends it: AetherSX2's older ones do, in
// games that let VU1 stop on the T bit. The program is over all the same. VU1 runs nothing, and VIF1 goes on.
TEST_F(VMSettings, AStateWithVu1BusyBehindTheThreadsProgramRunsNothing)
{
	for (const Vu1 compiler : kEveryVu1)
	{
		for (const bool loaded_with_thread : {false, true})
		{
			for (const bool instant : {false, true})
			{
				EXPECT_EXIT(
					{
						PauseGameWithVu1(compiler, true);
						StartTheFourthRun();
						StoreToVif1(VifMark(1), VifMscal(kNext), VifMark(2), 0);
						CHECK_IN_CHILD(vif1Regs.mark == 1);
						cpuClearInt(VU_MTVU_BUSY);
						// The thread is idle. Whether the EE has seen the end of the program depends on which of them was faster.
						vu1Thread.m_ends_seen = vu1Thread.m_ato_ends.load() - 1;
						const std::string path = EmuFolders::DataRoot + "/state.p2s";
						CHECK_IN_CHILD(SaveTo(path).empty());

						Settings().SetBoolValue("EmuCore/Speedhacks", "vu1Instant", instant);
						SetVu1Thread(loaded_with_thread);
						CHECK_IN_CHILD(VMManager::LoadState(path.c_str()));
						CHECK_IN_CHILD(vif1Regs.mark == 1);
						CHECK_IN_CHILD(RunEe(20000, []() { return vif1Regs.mark == 2 && !Vu1Busy(); }));
						RunEe(20000);
						CHECK_IN_CHILD(Vi(2) == 4);
						CHECK_IN_CHILD(Vi(3) == 0);
						CHECK_IN_CHILD(Vi(7) == 1);
						PassAndDeleteData();
					},
					::testing::ExitedWithCode(0), "");
			}
		}
	}
}

// The same, with the program stopped on the T bit and the EE not told yet. VU1 stays where it stopped, the EE gets its
// interrupt and VIF1 waits for the EE.
TEST_F(VMSettings, AStateWithVu1BusyAtATStopOfTheThreadLeavesVu1Stopped)
{
	for (const bool instant : {false, true})
	{
		EXPECT_EXIT(
			{
				PauseGameWithVu1(Vu1::MicroVu, true);
				StartTheFourthRun();
				StoreToVif1(VifMark(1), VifMscal(kNext), VifMark(2), 0);
				cpuClearInt(VU_MTVU_BUSY);
				vu1Thread.m_ends_seen = vu1Thread.m_ato_ends.load();
				vu1Thread.mtvuInterrupts.fetch_or(VU_Thread::InterruptFlagVUTBit);
				const std::string path = EmuFolders::DataRoot + "/state.p2s";
				CHECK_IN_CHILD(SaveTo(path).empty());

				Settings().SetBoolValue("EmuCore/Speedhacks", "vu1Instant", instant);
				SetVu1Thread(true);
				CHECK_IN_CHILD(VMManager::LoadState(path.c_str()));
				psHu32(INTC_STAT) = 0;
				RunEe(20000);
				CHECK_IN_CHILD(Vi(3) == 0);
				CHECK_IN_CHILD((VU0.VI[REG_VPU_STAT].UL & 0xFF00) == 0x400);
				CHECK_IN_CHILD((psHu32(INTC_STAT) & (1u << INTC_VU1)) != 0);
				CHECK_IN_CHILD(vif1Regs.mark == 1);
				PassAndDeleteData();
			},
			::testing::ExitedWithCode(0), "");
	}
}

// A state saved without the thread can hold an end or a T stop of a program that the thread ran earlier. The program that
// VU1 is in now is not over: it is run to its end.
TEST_F(VMSettings, AStateSavedWithoutTheVu1ThreadIgnoresAnEndOfTheThread)
{
	for (const Vu1 compiler : kEveryVu1)
	{
		for (const bool loaded_with_thread : {false, true})
		{
			for (const bool instant : {false, true})
			{
				EXPECT_EXIT(
					{
						PauseGameWithVu1(compiler, false);
						StartTheFourthRun();
						vu1Thread.CountVU1End();
						vu1Thread.mtvuInterrupts.fetch_or(VU_Thread::InterruptFlagVUTBit);
						const std::string path = EmuFolders::DataRoot + "/state.p2s";
						CHECK_IN_CHILD(SaveTo(path).empty());

						CHECK_IN_CHILD(RunVu1ToItsEnd());
						Settings().SetBoolValue("EmuCore/Speedhacks", "vu1Instant", instant);
						SetVu1Thread(loaded_with_thread);
						CHECK_IN_CHILD(VMManager::LoadState(path.c_str()));
						CHECK_IN_CHILD(RunVu1ToItsEnd());
						CHECK_IN_CHILD(Vi(2) == 4);
						CHECK_IN_CHILD(Vi(3) == 0);
						CHECK_IN_CHILD(Vi(6) == kTop);
						CHECK_IN_CHILD((Vpu1Stat() & kTStop) == 0);
						PassAndDeleteData();
					},
					::testing::ExitedWithCode(0), "");
			}
		}
	}
}

// What VU1's programs sent on the VU1 thread and the EE has not seen: SIGNAL, FINISH and LABEL for the GS and a T stop. A
// state saved then has it, and the EE gets it after the load with the thread on or off.
TEST_F(VMSettings, AStateKeepsWhatTheVu1ThreadHasForTheEe)
{
	for (const bool loaded_with_thread : {false, true})
	{
		EXPECT_EXIT(
			{
				PauseGameWithVu1(Vu1::MicroVu, true);
				ClearEeInterrupts();
				StartVu1(kNext);
				CHECK_IN_CHILD(RunVu1ToItsEnd());
				LeaveGsInterrupts();
				vu1Thread.mtvuInterrupts.fetch_or(VU_Thread::InterruptFlagVUTBit);
				const std::string path = EmuFolders::DataRoot + "/state.p2s";
				CHECK_IN_CHILD(SaveTo(path).empty());

				SetVu1Thread(loaded_with_thread);
				CHECK_IN_CHILD(VMManager::LoadState(path.c_str()));
				RunEe(100);
				CHECK_IN_CHILD(EeHasGsInterrupts());
				CHECK_IN_CHILD((psHu32(INTC_STAT) & (1u << INTC_VU1)) != 0);
				CHECK_IN_CHILD(Vpu1Stat() == kTStop);
				CHECK_IN_CHILD(vu1Thread.mtvuInterrupts.load() == 0);
				PassAndDeleteData();
			},
			::testing::ExitedWithCode(0), "");
	}
}

// The VU1 thread has run a program and is switched off, or a state of that moment is loaded without it. VU1 stays stopped
// on a T bit if the stop is that program's own, and VIF1 waits for the EE. The start of the program was the end of an
// older stop. This holds whether or not the EE has had an event test since the program, and with VU1 busy for the EE or
// with Instant VU1, which goes off with the thread.
TEST_F(VMSettings, SwitchingTheVu1ThreadOffKeepsOnlyTheProgramsOwnTStop)
{
	for (u32 order = 0; order < 16; order++)
	{
		const bool own = order & 1, event_test = order & 2, instant = order & 4, load = order & 8;
		SCOPED_TRACE(::testing::Message() << "own stop " << own << ", event test " << event_test << ", instant " << instant
										  << ", load " << load);
		EXPECT_EXIT(
			{
				const auto stop = []() { vu1Thread.mtvuInterrupts.fetch_or(VU_Thread::InterruptFlagVUTBit); };
				PauseGameWithVu1(Vu1::MicroVu, true);
				Settings().SetBoolValue("EmuCore/Speedhacks", "vu1Instant", instant);
				ApplySettings();
				ClearEeInterrupts();
				StartVu1(kNext);
				CHECK_IN_CHILD(RunVu1ToItsEnd());
				CHECK_IN_CHILD(Vi(7) == 1);
				if (!own)
					stop();
				StartVu1(kCount);
				CHECK_IN_CHILD(Vi(2) == 1);
				if (own)
					stop();
				if (event_test)
					RunEe(1);
				const u32 busy = instant ? 0 : kBusy;
				if (own)
					CHECK_IN_CHILD(Vpu1Stat() == (event_test ? kTStop : busy));
				else // with Instant VU1 the older stop is gone once the EE has seen the program's end
					CHECK_IN_CHILD(instant || Vpu1Stat() == (kBusy | kTStop));
				CHECK_IN_CHILD(((cpuRegs.interrupt >> VU_MTVU_BUSY) & 1) == !instant);
				const std::string path = EmuFolders::DataRoot + "/state.p2s";
				if (load)
					CHECK_IN_CHILD(SaveTo(path).empty());

				Settings().SetBoolValue("EmuCore/Speedhacks", "vu1Instant", false);
				SetVu1Thread(false);
				if (load)
					CHECK_IN_CHILD(VMManager::LoadState(path.c_str()));
				CHECK_IN_CHILD(Vpu1Stat() == (own ? kTStop : 0));
				CHECK_IN_CHILD((psHu32(INTC_STAT) & (1u << INTC_VU1)) != 0);
				StartVu1(kNext);
				RunEe(20000);
				CHECK_IN_CHILD(Vi(7) == (own ? 1 : 2));
				CHECK_IN_CHILD(Vi(3) == 0);
				PassAndDeleteData();
			},
			::testing::ExitedWithCode(0), "");
	}
}

namespace
{
	// Writes the internals of a state in one of AetherSX2's formats, with the VU1 thread on. The parts that have not
	// changed since are written by the emulator's own code from the machine as it is, and so are VU0 and VU1. The rest is
	// zero but for what WriteAll() sets.
	class OldStateWriter final : public SaveStateBase
	{
	public:
		static constexpr u32 kPc = 0x00123458, kIopPc = 0x00054320, kT0 = 0xCAFE0001;

		OldStateWriter(std::vector<u8>& out, u32 major)
			: SaveStateBase(out)
			, m_old(major == 0x9A2C)
		{
		}

		bool IsSaving() const override { return true; }
		void FreezeMem(void* data, int size) override
		{
			m_memory.insert(m_memory.end(), static_cast<u8*>(data), static_cast<u8*>(data) + size);
		}

		bool WriteAll()
		{
			FreezeBios();

			FreezeTag("cpuRegs");
			std::vector<u32> cpu((m_old ? 984 : 1008) / 4);
			cpu[8 * 4] = kT0;
			const size_t cp0 = sizeof(GPRregs) / 4 + 2 * 4;
			const size_t pc = cp0 + sizeof(CP0regs) / 4 + 2;
			cpu[pc] = kPc;
			const size_t cycle = pc + 2 + sizeof(PERFregs) / 4 + 2 * 32;
			cpu[cycle] = static_cast<u32>(cpuRegs.cycle);
			Put(cpu);
			std::vector<u32> iop((m_old ? 796 : 808) / 4);
			iop[(sizeof(GPRRegs) + sizeof(CP0Regs) + sizeof(CP2Data) + sizeof(CP2Ctrl)) / 4] = kIopPc;
			Put(iop);
			Zero(sizeof(fpuRegistersWire) + 48 * 48 + 2 + 2 + 4 + 256);
			FreezeTag("Cycles");
			Zero(m_old ? 48 : 24);

			FreezeTag("EE-Subsystems");
			for (u32 i = 0; i < 4; i++)
				Put({0, 0, 0, 0, 1, 0, 0}); // the counter's rate
			Zero(2 * 12 + 2 * 4 + 40);
			Freeze(gsVideoMode);
			Freeze(gsIsInterlaced);
			Zero(4);
			gsFreeze();
			FreezeTag("vuMicroRegs");
			WriteVu(VU0);
			WriteVu(VU1);
			Zero(2 * (m_old ? 176 : 160));
			for (const char* const vif : {"VIF0dma", "VIF1dma"})
			{
				FreezeTag(vif);
				Zero(4 + 144 + 4);
			}
			sifFreeze();
			FreezeTag("IPU");
			Zero(288 + 48 + 32 + 4 + 4 + 3028 + 32);
			FreezeTag("IPUdma");
			Zero(m_old ? 3 : 4);
			FreezeTag("Gif Unit");
			bool vu1_thread = true;
			Freeze(vu1_thread);
			Zero(4 + 12 + 1);
			Freeze(gifUnit.lastTranType);
			for (const u32 path : {GIF_PATH_1, GIF_PATH_2, GIF_PATH_3})
				gifPathFreeze(path);
			gifDmaFreeze();
			sprFreeze();
			mtvuFreeze();

			FreezeTag("IOP-Subsystems");
			Zero(256);
			FreezeTag("iopCounters");
			for (u32 i = 0; i < 8; i++)
				Put({0, 0, 0, 0, 0, 1, 0, 0, 0, 0}); // the counter's rate
			Zero(4 + 4 + 2);
			FreezeTag(m_old ? "sio" : "sio0");
			Zero(m_old ? 540 + 2 * 8 * 8 : 32);
			FreezeTag("sio2");
			Zero(m_old ? 8640 : 176 + 2 * 4 + 2 * 4 * 8);
			cdrFreeze();
			FreezeTag("cdvd");
			Zero(65764);
			deci2Freeze();
			if (!m_old)
				InputRecordingFreeze();
			return IsOkay();
		}

	private:
		void Zero(size_t size)
		{
			std::vector<u8> zero(size);
			FreezeMem(zero.data(), static_cast<int>(size));
		}
		void Put(std::vector<u32> words) { FreezeMem(words.data(), static_cast<int>(words.size() * sizeof(u32))); }
		void WriteVu(VURegs& vu)
		{
			Freeze(vu.ACC);
			Freeze(vu.VF);
			Freeze(vu.VI);
			Freeze(vu.q);
			if (vu.IsVU1())
				Freeze(vu.p);
			Put({static_cast<u32>(vu.cycle)});
			Freeze(vu.flags);
			Freeze(vu.code);
			Freeze(vu.start_pc);
			Freeze(vu.branch);
			Freeze(vu.branchpc);
			Freeze(vu.delaybranchpc);
			Freeze(vu.takedelaybranch);
			Freeze(vu.ebit);
			Freeze(vu.pending_q);
			Freeze(vu.pending_p);
			Zero(4);
			Freeze(vu.micro_macflags);
			Freeze(vu.micro_clipflags);
			Freeze(vu.micro_statusflags);
			Freeze(vu.macflag);
			Freeze(vu.statusflag);
			Freeze(vu.clipflag);
			Zero(4);
			if (vu.IsVU1())
			{
				Freeze(vu.xgkickaddr);
				Freeze(vu.xgkickdiff);
				Freeze(vu.xgkicksizeremaining);
				Zero(4);
				Freeze(vu.xgkickcyclecount);
				Freeze(vu.xgkickenable);
				Freeze(vu.xgkickendpacket);
			}
			Freeze(vu.VIBackupCycles);
			Freeze(vu.VIOldValue);
			Freeze(vu.VIRegNumber);
			Zero(4 * 40);
			Freeze(vu.fmacreadpos);
			Freeze(vu.fmacwritepos);
			Freeze(vu.fmaccount);
			Zero(32 + 28 + 4 * 12);
			Freeze(vu.ialureadpos);
			Freeze(vu.ialuwritepos);
			Freeze(vu.ialucount);
		}

		const bool m_old;
	};

	// Saves the machine to `path` as AetherSX2 did, in the format 0x9A2C or 0x9A34. The memories and the GS come from a
	// state of today.
	void SaveOldStateTo(const std::string& path, u32 major)
	{
		CHECK_IN_CHILD(SaveTo(path).empty());
		std::vector<u8> internals;
		CHECK_IN_CHILD(OldStateWriter(internals, major).WriteAll());
		const u32 version[9] = {major << 16};
		std::vector<u8> spu2(2172280);
		constexpr u32 spu2_id = 0x1227521, spu2_version = 0xe;
		std::memcpy(&spu2[0], &spu2_id, sizeof(spu2_id));
		std::memcpy(&spu2[0x210004], &spu2_version, sizeof(spu2_version));

		int zip_error = 0;
		zip_t* const zip = zip_open(path.c_str(), 0, &zip_error);
		CHECK_IN_CHILD(zip);
		const auto replace = [zip](const char* name, const void* data, size_t size) {
			CHECK_IN_CHILD(zip_file_add(zip, name, zip_source_buffer(zip, data, size, 0), ZIP_FL_OVERWRITE) >= 0);
		};
		replace("PCSX2 Savestate Version.id", version, sizeof(version));
		replace("PCSX2 Internal Structures.dat", internals.data(), internals.size());
		replace("SPU2.bin", spu2.data(), spu2.size());
		CHECK_IN_CHILD(zip_close(zip) == 0);
	}
} // namespace

// A whole state in each of AetherSX2's formats. It loads, VU1 runs nothing after the program that the VU1 thread had
// finished, and the EE gets the interrupts it had not seen.
TEST_F(VMSettings, AnAetherSX2StateLoads)
{
	for (const u32 major : {0x9A2Cu, 0x9A34u})
	{
		for (const bool loaded_with_thread : {false, true})
		{
			EXPECT_EXIT(
				{
					PauseGameWithVu1(Vu1::MicroVu, true);
					ClearEeInterrupts();
					StartTheFourthRun();
					CHECK_IN_CHILD(Vi(2) == 4);
					LeaveGsInterrupts();
					eeMem->Main[0x1000] = 0x5A;
					const u64 cycle = cpuRegs.cycle;
					const std::string path = EmuFolders::DataRoot + "/state.p2s";
					SaveOldStateTo(path, major);

					eeMem->Main[0x1000] = 0;
					VU1.VI[2].UL = 0;
					SetVu1Thread(loaded_with_thread);
					Error error;
					if (!VMManager::LoadState(path.c_str(), &error))
						std::fprintf(stderr, "%s\n", error.GetDescription().c_str());
					CHECK_IN_CHILD(!error.IsValid());
					CHECK_IN_CHILD(cpuRegs.pc == OldStateWriter::kPc);
					CHECK_IN_CHILD(cpuRegs.GPR.n.t0.UL[0] == OldStateWriter::kT0);
					CHECK_IN_CHILD(cpuRegs.cycle == cycle);
					CHECK_IN_CHILD(psxRegs.pc == OldStateWriter::kIopPc);
					CHECK_IN_CHILD(eeMem->Main[0x1000] == 0x5A);
					CHECK_IN_CHILD(!Vu1Busy());
					RunEe(20000);
					CHECK_IN_CHILD(EeHasGsInterrupts());
					CHECK_IN_CHILD(Vpu1Stat() == 0);
					CHECK_IN_CHILD(Vi(2) == 4);
					CHECK_IN_CHILD(Vi(3) == 0);

					StartVu1(kCount);
					CHECK_IN_CHILD(RunVu1ToItsEnd());
					CHECK_IN_CHILD(Vi(2) == 5);
					PassAndDeleteData();
				},
				::testing::ExitedWithCode(0), "");
		}
	}
}
#endif
