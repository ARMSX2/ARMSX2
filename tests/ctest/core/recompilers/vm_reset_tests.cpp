// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A reset or a save state asked for while the game runs. The request arrives in the message pump at vsync, with guest
// code on the CPU thread's stack, so the reset has to wait until that code has returned, and it has to be done by the
// time VMManager::Execute() returns.
//
// The "guest" is a function that VMManager::Execute() runs as the EE. The reset is the real one, of the whole machine,
// with the null renderer. Each test runs in a child process, because the reset clears what the other tests set up.

#include "harness/RecompilerTestEnvironment.h"

#include "CDVD/CDVDcommon.h"
#include "Config.h"
#include "DEV9/DEV9.h"
#include "Host.h"
#include "MTGS.h"
#include "R5900.h"
#include "SaveState.h"
#include "USB/USB.h"
#include "VMManager.h"

#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/MemorySettingsInterface.h"

#include <gtest/gtest.h>
#include <zip.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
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
		s_guest = std::move(guest);

		static MemorySettingsInterface settings;
		Host::Internal::SetBaseSettingsLayer(&settings);
		CDVD = &CDVDapi_NoDisc;
		CHECK_IN_CHILD(DEV9init() == 0);
		CHECK_IN_CHILD(USBopen());
		EmuConfig.GS.Renderer = GSRendererType::Null;
		EmuFolders::Resources = ARMSX2_SOURCE_RESOURCES;
		CHECK_IN_CHILD(MTGS::WaitForOpen());

		cpuRegs.pc = kGamePc;
		VMManager::Internal::SetStateForTests(state);
		VMManager::Execute();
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

	void ResetFromTheGuest()
	{
		VMManager::Reset();
		CHECK_IN_CHILD(cpuRegs.pc == kGamePc); // nothing is reset under the running code
	}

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
#endif
