// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Catalog/Json.h"
#include "CDVD/CDVD.h"
#include "DebugTools/PineEntry.h"
#include "DebugTools/PineMachine.h"
#include "DebugTools/PineSession.h"
#include "IopThread/IopThread.h"
#include "R3000A.h"
#include "R5900.h"
#include "StubHostTasks.h"
#include "VMManager.h"
#include "common/ScopedGuard.h"
#include "ps2/BiosTools.h"

#include <cstdlib>
#include <fmt/format.h>
#include <gtest/gtest.h>
#include <utility>
#ifndef _WIN32
#include <unistd.h>
#endif

#ifdef PCSX2_RECOMPILER_TESTS
namespace
{
	class PineDiscard : public ::testing::Test
	{
	protected:
		const VMState state = VMManager::GetState();
		const u32 original = psxRegs.GPR.r[2];

		void SetUp() override
		{
			PineDebug::Reset();
			VMManager::Internal::SetStateForTests(VMState::Paused);
			PineDebug::AdoptPausedVM();
			psxRegs.GPR.r[2] = 0;
			ASSERT_FALSE(PineDebug::Dirty());
		}

		void TearDown() override
		{
			PineDebug::Reset();
			psxRegs.GPR.r[2] = original;
			VMManager::Internal::SetStateForTests(state);
		}

		void Send(const char* fields)
		{
			rapidjson::Document stop, result;
			ASSERT_TRUE(Catalog::ParseJson(PineDebug::Describe(true), &stop) && stop.HasMember("at"));
			const auto request = fmt::format(R"({{"at":"{}",{}}})", stop["at"].GetString(), fields);
			const auto reply = PineDebug::Execute(request, true);
			ASSERT_TRUE(Catalog::ParseJson(reply, &result) && result.HasMember("ok") && result["ok"].GetBool()) << reply;
		}

		void Edit()
		{
			ASSERT_NO_FATAL_FAILURE(Send(R"("op":"setRegister","cpu":"iop","index":2,"n":1,"expected":"00000000","value":"00000001")"));
			ASSERT_EQ(psxRegs.GPR.r[2], 1u);
			ASSERT_TRUE(PineDebug::Dirty());
		}
	};

	TEST_F(PineDiscard, UndoAfterInvalidationPreservesEarlierEdits)
	{
		ASSERT_NO_FATAL_FAILURE(Edit());
		PineDebug::OnPauseChanged(false);
		PineDebug::OnPauseChanged(true);
		PineDebug::Cleanup();
		EXPECT_TRUE(PineDebug::Dirty());
		PineDebug::Invalidate();
		EXPECT_TRUE(PineDebug::Dirty());
		PineDebug::Invalidate();
		PineDebug::AdoptPausedVM();
		ASSERT_NO_FATAL_FAILURE(Send(R"("op":"setRegister","cpu":"iop","index":2,"n":1,"expected":"00000001","value":"00000002")"));
		ASSERT_NO_FATAL_FAILURE(Send(R"("op":"undo","edit":1,"n":2)"));
		EXPECT_EQ(psxRegs.GPR.r[2], 1u);
		EXPECT_TRUE(PineDebug::Dirty());
	}

	TEST_F(PineDiscard, CleanUndoPermitsPersistence)
	{
		ASSERT_NO_FATAL_FAILURE(Edit());
		ASSERT_NO_FATAL_FAILURE(Send(R"("op":"undo","edit":1,"n":2)"));
		EXPECT_FALSE(PineDebug::Dirty());
		PineDebug::Invalidate();
		EXPECT_FALSE(PineDebug::Dirty());
	}

	// An edited VM is not reset but closed. The front end takes the request for a running or a paused VM.
	TEST_F(PineDiscard, ResetOfARunningEditedVMClosesIt)
	{
		ASSERT_NO_FATAL_FAILURE(Edit());
		static bool ran;
		ran = false;
		static R5900cpu cpu = intCpu;
		cpu.Execute = [] {
			ran = true;
			VMManager::Reset();
		};
		cpu.ExitExecution = [] {};
		R5900cpu* const saved = std::exchange(Cpu, &cpu);
		const ScopedGuard restore = [&] { Cpu = saved; };
		StubHost::TakeShutdownRequests();

		VMManager::Internal::SetStateForTests(VMState::Running);
		// As in a front end's loop: with a task posted for the CPU thread, Execute() returns without running the guest.
		while (!ran)
			VMManager::Execute();
		EXPECT_EQ(StubHost::TakeShutdownRequests(), 1);
		EXPECT_EQ(VMManager::GetState(), VMState::Running);
	}

#ifndef _WIN32
#if GTEST_HAS_DEATH_TEST
	TEST_F(PineDiscard, CheckpointRunnerNeverCreatesFirmwareFiles)
	{
		// Runner registration is permanent. Boot before a controller connects.
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		EXPECT_EXIT(
			{
				char directory[] = "/tmp/pine-firmware-XXXXXX";
				if (!mkdtemp(directory))
					std::_Exit(2);
				const std::string stem = std::string(directory) + "/test";
				BiosPath = stem + ".bin";
				PineDebug::Entry::ConfigureRunner(false);
				cdvdLoadNVRAM();
				cdvdSaveNVRAM();
				const bool nvm = unlink((stem + ".nvm").c_str()) == 0;
				const bool mec = unlink((stem + ".mec").c_str()) == 0;
				if (rmdir(directory) != 0)
					std::_Exit(3);
				std::_Exit(nvm || mec ? 1 : 0);
			},
			::testing::ExitedWithCode(0), "");
	}
#endif

	TEST_F(PineDiscard, InvalidationBeforeWorkerJoinCannotWriteFirmware)
	{
		char directory[] = "/tmp/pine-discard-XXXXXX";
		ASSERT_NE(mkdtemp(directory), nullptr);
		const std::string file = std::string(directory) + "/test.nvm";
		const std::string saved = BiosPath;
		ScopedGuard restore = [&] {
			BiosPath = saved;
			unlink(file.c_str());
			rmdir(directory);
		};
		BiosPath = std::string(directory) + "/test.bin";
		ASSERT_NO_FATAL_FAILURE(Edit());
		PineDebug::OnPauseChanged(false);
		VMManager::Internal::SetStateForTests(VMState::Running);

		// The worker starts with no budget. The shutdown hold advances it
		// to the EE clock, then Stop drains accepted host commands.
		bool caught_up = false, drained = false;
		IopThread::Thread worker;
		IopThread::Params params;
		params.ee_cycle = [] { return u64{8192}; };
		params.run_slice = [&](u64, u64 target) {
			caught_up = worker.OnIopThread();
			cdvdSaveNVRAM();
			return target;
		};
		ASSERT_TRUE(worker.Start(params));
		PineDebug::Invalidate();
		VMManager::Internal::SetStateForTests(VMState::Stopping);
		{
			IopThread::ScopedHold hold(worker);
			EXPECT_TRUE(caught_up);
			EXPECT_NE(worker.TryPostHostCommand([&] {
				drained = worker.OnIopThread();
				cdvdSaveNVRAM();
			}), 0u);
			worker.Stop();
		}
		EXPECT_TRUE(drained);
		EXPECT_NE(access(file.c_str(), F_OK), 0);
		EXPECT_TRUE(PineDebug::Dirty());

		VMManager::Internal::SetStateForTests(VMState::Shutdown);
		PineDebug::Invalidate();
		EXPECT_FALSE(PineDebug::Dirty());
		cdvdSaveNVRAM();
		EXPECT_EQ(access(file.c_str(), F_OK), 0);
	}
#endif
} // namespace
#endif
