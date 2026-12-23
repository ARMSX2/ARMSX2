// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A reset or a save state asked for while the game runs. The request arrives in the message pump at vsync, with guest
// code on the CPU thread's stack, so the reset has to wait until that code has returned, and it has to be done by the
// time VMManager::Execute() returns.
//
// And what a change of settings, patches or folders does to a game: the shape of a video, the patch's deinterlacing and
// the pack's textures.
//
// The "guest" is a function that VMManager::Execute() runs as the EE. The reset is the real one, of the whole machine,
// with the null renderer. Each test runs in a child process, because the reset clears what the other tests set up.

#include "harness/RecompilerTestEnvironment.h"

#include "StubHostTasks.h"

#include "Autosave.h"
#include "CDVD/CDVDcommon.h"
#include "Config.h"
#include "Counters.h"
#include "DEV9/DEV9.h"
#include "GS/Renderers/Common/GSRenderer.h"
#include "GS/Renderers/HW/GSTextureReplacements.h"
#include "Host.h"
#include "IPU/IPU.h"
#include "Input/InputManager.h"
#include "MTGS.h"
#include "Memory.h"
#include "R5900.h"
#include "SIO/Pad/Pad.h"
#include "SaveState.h"
#include "USB/USB.h"
#include "VMManager.h"
#include "ps2/BiosTools.h"

#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/MemorySettingsInterface.h"

#include <gtest/gtest.h>
#include <zip.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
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

	enum class StateFile
	{
		NewerVersion, // refused by its version
		PartMissing,  // refused because it has no GS part
		Broken,       // accepted, and then its first part cannot be read
		PartShort,    // accepted, its first part is loaded, and then the sound part ends early
	};

	bool LoadStateFile(StateFile kind)
	{
		const std::string path = ::testing::TempDir() + "vm_reset_test_" + std::to_string(getpid()) + ".p2s";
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

		EmuFolders::Savestates = ::testing::TempDir() + "vm_reset_test_" + std::to_string(getpid());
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
		const auto middle = name + part.size() + extra_size + stat.comp_size / 2;
		if (damage == Damage::OneBit)
			*middle ^= 0x10;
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

		EmuFolders::DataRoot = ::testing::TempDir() + "vm_settings_test_" + std::to_string(getpid());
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

	class VMSettings : public ::testing::Test
	{
	protected:
		void SetUp() override { GTEST_FLAG_SET(death_test_style, "threadsafe"); }
	};

	class VMReset : public ::testing::Test
	{
	protected:
		void SetUp() override { GTEST_FLAG_SET(death_test_style, "threadsafe"); }
	};
} // namespace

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
// that ran, or with garbage, under the registers of the state.
TEST_F(VMReset, AStateWithDamagedMemoryResetsTheGame)
{
	struct Case
	{
		SavestateCompressionMethod compression;
		const char* part;
		Damage damage;
	};
	for (const Case& c : {Case{SavestateCompressionMethod::Uncompressed, "eeMemory.bin", Damage::OneBit},
			 Case{SavestateCompressionMethod::Uncompressed, "vu1Memory.bin", Damage::OneBit},
			 Case{SavestateCompressionMethod::Deflate, "eeMemory.bin", Damage::SecondHalf},
			 Case{SavestateCompressionMethod::Zstandard, "eeMemory.bin", Damage::SecondHalf}})
	{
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
#endif
