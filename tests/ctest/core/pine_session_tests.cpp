// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineSession.h"
#include "DebugTools/PineMachine.h"
#include "common/ScopedGuard.h"
#include "Config.h"
#include "SIO/Pad/PadScript.h"
#include "StubHostTasks.h"
#include "VMManager.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <future>
#include <thread>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace
{
	using namespace PineDebug;
	using namespace std::chrono_literals;

	void Contains(const std::string& reply, std::string_view fragment)
	{
		EXPECT_NE(reply.find(fragment), std::string::npos) << reply;
	}

	TEST(PineSession, RejectsAmbiguousBodiesBeforeAuthentication)
	{
		Startup();
		for (const auto* body : {
				 R"({"i":1,"op":"hello","op":"close"})",
				 R"({"i":1,"op":"hello","\u0069":1})",
				 R"({"i":1,"op":"hello","x":[{"i":1,"i":2}]})",
				 R"({"i":1,"op":"hello","x":4294967296})",
				 R"({"i":1,"op":"hello","x":-0})",
				 R"({"i":1,"op":"hello","x":null})",
				 R"({"i":1,"op":"hello","x":2e0})",
				 R"({"i":1,"op":"hello","x":1.0})",
				 R"({"i":1,"op":"hello\u0000"})",
				 "{\"i\":1,\"op\":\"\xc0\x80\"}",
				 R"({"i":1,"op":"hello"}{})",
				 R"({"op":"hello"})"})
			EXPECT_TRUE(Request(1, body).empty()) << body;
		EXPECT_TRUE(Request(1, std::string(R"({"i":1,"op":"hello"})") + '\0' + "trailing").empty());
		EXPECT_TRUE(Request(1, std::string(R"({"i":1,"op":"hello","x":)") + std::string(40, '[') +
								   "true" + std::string(40, ']') + "}")
				.empty());
		Contains(Request(1, R"({"i":1,"op":"pause","n":1})"), R"("error":"denied")");
		Contains(Request(1, R"({"i":1,"op":"pause","n":1})"), R"("error":"sequence")");
		Shutdown();
	}

	TEST(PineSession, LegacyReservationsCoverDeferredCallbacks)
	{
		Startup();
		const auto generation = Generation();
		EXPECT_TRUE(BeginLegacy());
		EXPECT_FALSE(BeginLegacy());
		for (int i = 0; i < 4; i++)
			EXPECT_TRUE(BeginDeferred());
		EndLegacy();
		EXPECT_FALSE(BeginDeferred());
		Shutdown();
		EXPECT_NE(generation, Generation());
		EXPECT_FALSE(BeginLegacy());
		Startup();
		EXPECT_FALSE(BeginDeferred());
		for (int i = 0; i < 4; i++)
			EndDeferred();
		EXPECT_TRUE(BeginDeferred());
		EndDeferred();
		Shutdown();
	}

#ifndef _WIN32
	class PineSessionGrant : public ::testing::Test
	{
	protected:
		std::string directory;
		std::string path;
		std::string keys = "\"instance\":\"" + std::string(32, 'a') + "\",\"key\":\"" + std::string(64, 'b') + "\"";

		void SetUp() override
		{
			char pattern[] = "/tmp/pine-session-XXXXXX";
			ASSERT_NE(mkdtemp(pattern), nullptr);
			directory = pattern;
			path = directory + "/pine-debug.json";
			SetPrivateDirectory(directory);
			Startup();
			StubHost::TakeCpuThreadTasks();
		}

		void TearDown() override
		{
			Shutdown();
			Invalidate();
			StubHost::TakeCpuThreadTasks();
			SetPrivateDirectory({});
#ifdef PCSX2_RECOMPILER_TESTS
			VMManager::Internal::SetStateForTests(VMState::Shutdown);
#endif
			if (!directory.empty())
			{
				unlink(path.c_str());
				rmdir(directory.c_str());
			}
		}

		void Provision(bool disposable = false)
		{
			const auto descriptor = "{" + keys + (disposable ? R"(,"disposable":true})" : "}");
			const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
			ASSERT_GE(fd, 0);
			EXPECT_EQ(write(fd, descriptor.data(), descriptor.size()), static_cast<ssize_t>(descriptor.size()));
			EXPECT_EQ(close(fd), 0);
		}

		std::string Hello(unsigned id = 1) const
		{
			return "{\"i\":" + std::to_string(id) + ",\"op\":\"hello\"," + keys + "}";
		}

		std::function<void()> TakeTask()
		{
			const auto deadline = std::chrono::steady_clock::now() + 2s;
			do
			{
				auto tasks = StubHost::TakeCpuThreadTasks();
				if (!tasks.empty())
				{
					EXPECT_EQ(tasks.size(), 1u);
					EXPECT_FALSE(tasks.front().block);
					return std::move(tasks.front().function);
				}
				std::this_thread::sleep_for(1ms);
			} while (std::chrono::steady_clock::now() < deadline);
			ADD_FAILURE() << "No queued CPU operation";
			return [] {};
		}

		std::string Run(std::string body)
		{
			auto reply = std::async(std::launch::async, [&] { return Request(1, body); });
			TakeTask()();
			return reply.get();
		}

#ifdef PCSX2_RECOMPILER_TESTS
		void Connect()
		{
			Provision();
			VMManager::Internal::SetStateForTests(VMState::Paused);
			const auto reply = Run(Hello());
			Contains(reply, R"("ok":true)");
			Contains(reply, R"("next":1)");
			EXPECT_EQ(reply.find(std::string(64, 'b')), std::string::npos);
			EXPECT_NE(access(path.c_str(), F_OK), 0);
		}
#endif
	};

	TEST_F(PineSessionGrant, RejectsPublicDescriptor)
	{
		Provision();
		ASSERT_EQ(chmod(path.c_str(), 0644), 0);
		Contains(Request(1, Hello()), "denied");
		EXPECT_TRUE(StubHost::TakeCpuThreadTasks().empty());
	}

	TEST_F(PineSessionGrant, RefusesSymlink)
	{
		Provision();
		const auto real = directory + "/real";
		ASSERT_EQ(rename(path.c_str(), real.c_str()), 0);
		ASSERT_EQ(symlink(real.c_str(), path.c_str()), 0);
		Contains(Request(1, Hello()), "denied");
		EXPECT_TRUE(StubHost::TakeCpuThreadTasks().empty());
		unlink(real.c_str());
	}

	TEST_F(PineSessionGrant, RejectsWrongKeyWithoutCallingCPU)
	{
		Provision();
		auto body = Hello();
		body[body.size() - 3] = 'd';
		Contains(Request(1, body), "denied");
		EXPECT_TRUE(StubHost::TakeCpuThreadTasks().empty());
		EXPECT_TRUE(BeginLegacy());
		Contains(Request(2, Hello()), "busy");
		EndLegacy();
	}

	TEST_F(PineSessionGrant, RejectsGrantWhileDeferredOrWithoutVM)
	{
		Provision();
		EXPECT_TRUE(BeginLegacy());
		EXPECT_TRUE(BeginDeferred());
		Contains(Request(1, Hello()), "busy");
		EndLegacy();
		Contains(Request(1, Hello(2)), "busy");
		EndDeferred();
		Contains(Run(Hello(3)), "denied");
		EXPECT_EQ(access(path.c_str(), F_OK), 0);
	}

	TEST_F(PineSessionGrant, ShutdownWakesWaiterAndFencesQueuedWork)
	{
		Provision();
		auto reply = std::async(std::launch::async, [&] { return Request(1, Hello()); });
		auto task = TakeTask();
		EXPECT_FALSE(BeginLegacy());
		Shutdown();
		EXPECT_EQ(reply.wait_for(100ms), std::future_status::ready);
		Contains(reply.get(), "expired");
		Startup();
		task();
		EXPECT_EQ(access(path.c_str(), F_OK), 0);
		EXPECT_TRUE(BeginLegacy());
		EndLegacy();
	}

#ifdef PCSX2_RECOMPILER_TESTS
	TEST_F(PineSessionGrant, PendingPadBeforeFirstVsyncPreventsGrant)
	{
		Provision();
		VMManager::Internal::SetStateForTests(VMState::Paused);
		PadScript::SetPad(0, PadScript::PadFrame{});
		Contains(Run(Hello()), "denied");
		PadScript::SetPad(0, std::nullopt);
		EXPECT_EQ(access(path.c_str(), F_OK), 0);
	}

	TEST_F(PineSessionGrant, PointSamplingUsesSerializedInspectionWithoutConsumingControlNumber)
	{
		Provision(true);
		const auto original = EmuConfig;
		const ScopedGuard restore([&] { EmuConfig = original; });
		EmuConfig.HostFs = false;
		EmuConfig.AutosaveOnShutdown = false;
		EmuConfig.AutosaveIntervalMinutes = 0;
		EmuConfig.DEV9.HddEnable = false;
		EmuConfig.DEV9.EthEnable = false;
		for (auto& card : EmuConfig.Mcd)
			card.Enabled = false;
		VMManager::Internal::SetStateForTests(VMState::Running);
		const auto hello = Run(Hello());
		Contains(hello, R"("mode":"debugger")");
		Contains(hello, R"("samplePoints")");
		Contains(Request(2, Hello()), R"("ok":true)");
		auto pending = std::async(std::launch::async, [] { return Request(1, R"({"i":2,"op":"sample"})"); });
		auto task = TakeTask();
		Contains(Request(2, R"({"i":2,"op":"samplePoints","cpu":"ee","offset":0,"limit":1})"), "busy");
		task();
		Contains(pending.get(), R"("ok":true)");
		const auto sample = Run(R"({"i":3,"op":"samplePoints","cpu":"ee","offset":0,"limit":1})");
		Contains(sample, R"("ok":true)");
		Contains(sample, R"("publication":)");
		Contains(Run(R"({"i":4,"op":"close","n":1})"), R"("ok":true)");
	}

	TEST_F(PineSessionGrant, TranslationUsesTheLiveQueuedInspectionPath)
	{
		Connect();
		Contains(Run(R"({"i":2,"op":"translate","at":"1.4294967295","cpu":"ee","addr":"00000000","size":4})"), "stale");
	}

	TEST_F(PineSessionGrant, PolicyChangesRevokeAccessBeforeQueuedWork)
	{
		Connect();
		auto request = std::async(std::launch::async, [] { return Request(1, R"({"i":2,"op":"pause","n":1})"); });
		auto task = TakeTask();
		RevokeForPolicy();
		Contains(request.get(), "expired");
		EXPECT_FALSE(BeginLegacy());
		EXPECT_TRUE(Request(1, R"({"i":3,"op":"ping"})").empty());
		CheckPolicy();
		task();
		Contains(Request(1, R"({"i":3,"op":"ping"})"), "denied");
		EXPECT_TRUE(BeginLegacy());
		EndLegacy();
	}

	TEST_F(PineSessionGrant, StorageMustRemainIsolatedForDisposableAccess)
	{
		Provision(true);
		EXPECT_FALSE(BeginLegacy(true));
		VMManager::Internal::SetStateForTests(VMState::Paused);
		const auto original = EmuConfig;
		EmuConfig.HostFs = false;
		EmuConfig.AutosaveOnShutdown = false;
		EmuConfig.AutosaveIntervalMinutes = 0;
		EmuConfig.DEV9.HddEnable = false;
		for (auto& card : EmuConfig.Mcd)
			card.Enabled = false;
		EmuConfig.Mcd[7].Enabled = true;
		Contains(Run(Hello()), "denied");
		EmuConfig.Mcd[7].Enabled = false;
		Contains(Run(Hello(2)), R"("mode":"debugger")");
		EmuConfig.HostFs = true;
		CheckPolicy();
		Contains(Request(1, R"({"i":3,"op":"ping"})"), "denied");
		EXPECT_FALSE(BeginLegacy(true));
		EmuConfig = original;
	}

	TEST_F(PineSessionGrant, LocalDebuggerAndRemoteControlCannotOverlap)
	{
		ASSERT_TRUE(OpenLocalDebugger());
		Provision();
		Contains(Request(1, Hello()), "busy");
		CloseLocalDebugger();
		VMManager::Internal::SetStateForTests(VMState::Paused);
		Contains(Run(Hello(2)), R"("ok":true)");
		EXPECT_FALSE(OpenLocalDebugger());
		Contains(Run(R"({"i":3,"op":"close","n":1})"), R"("ok":true)");
		EXPECT_TRUE(OpenLocalDebugger());
		CloseLocalDebugger();
	}

	TEST_F(PineSessionGrant, NoncanonicalStopsDoNotReserveNumbers)
	{
		Connect();
		Contains(Request(1, R"({"i":2,"op":"resume","at":"1.0002","n":1})"), "invalid");
		Contains(Request(1, R"({"i":3,"op":"resume","at":"4294967296.1","n":1})"), "invalid");
		Contains(Request(1, R"({"i":4,"op":"resume","at":"1.2.3","n":1})"), "invalid");
		Contains(Request(1, R"({"i":5,"op":"result","target":1,"request":{"op":"pause","n":1}})"), "unknown");
		Contains(Run(R"({"i":6,"op":"close","n":1})"), R"("ok":true)");
	}

	TEST_F(PineSessionGrant, ProfileRequiresDisposableAuthorityBeforeAdmission)
	{
		Connect();
		Contains(Request(1, R"({"i":2,"op":"armProfile","n":1})"), "denied");
		Contains(Run(R"({"i":3,"op":"close","n":1})"), R"("ok":true)");
	}

	TEST_F(PineSessionGrant, ProfileHasOneCancellableReceiptBoundToGuardAndRows)
	{
		Provision(true);
		VMManager::Internal::SetStateForTests(VMState::Paused);
		const auto original = EmuConfig;
		const ScopedGuard restore([&] { EmuConfig = original; });
		EmuConfig.HostFs = false;
		EmuConfig.AutosaveOnShutdown = false;
		EmuConfig.AutosaveIntervalMinutes = 0;
		EmuConfig.DEV9.HddEnable = false;
		EmuConfig.DEV9.EthEnable = false;
		for (auto& card : EmuConfig.Mcd)
			card.Enabled = false;
		Contains(Run(Hello()), R"("mode":"debugger")");
		Contains(Request(2, Hello()), R"("ok":true)");

		const auto body = [](char guard, char last) {
			const std::string hash(64, 'd');
			return R"("n":1,"op":"armProfile","at":"1.1","cpu":"ee","serial":"GAME","crc":"12345678","guard":")" +
				std::string(64, guard) + R"(","elfSha256":")" + hash + R"(","points":[{"addr":"00001000","sha256":")" +
				hash + R"("},{"range":["ee.ram","00002000",4],"access":"read","sha256":")" + std::string(64, last) + R"("}])";
		};
		const auto plan = body('a', 'b');
		auto pending = std::async(std::launch::async, [&] { return Request(1, R"({"i":2,)" + plan + "}"); });
		auto task = TakeTask();
		Contains(Request(2, R"({"i":2,"op":"result","target":1,"request":{)" + plan + "}}"), "pending");
		Contains(Request(2, R"({"i":3,)" + body('c', 'b') + "}"), "conflict");
		Contains(Request(2, R"({"i":4,)" + body('a', 'c') + "}"), "conflict");
		Contains(Request(2, R"({"i":5,"op":"cancel","target":1,"request":{)" + plan + "}}"), "requested");
		task();
		Contains(pending.get(), R"("error":"cancelled","effect":"none")");
		Contains(Request(2, R"({"i":6,)" + plan + "}"), "cancelled");
		Contains(Request(2, R"({"i":7,"op":"result","target":1,"request":{)" + plan + "}}"), "done");
		EXPECT_TRUE(StubHost::TakeCpuThreadTasks().empty());
		Contains(Run(R"({"i":3,"op":"close","n":2})"), R"("ok":true)");
	}

	TEST_F(PineSessionGrant, ConnectionLimitsAndLivePrivileges)
	{
		Connect();
		EXPECT_FALSE(BeginLegacy());
		EXPECT_FALSE(BeginDeferred());
		Contains(Request(2, Hello()), R"("ok":true)");
		Contains(Request(3, Hello()), "busy");
		Contains(Request(1, R"({"i":2,"op":"write","n":1})"), "denied");
		const auto rejected = Request(1, R"({"i":3,"op":"pause","n":1,"extra":1})");
		Contains(rejected, "invalid");
		Contains(rejected, R"("next":1)");
		Contains(Request(1, R"({"i":4,"op":"close","n":2})"), "sequence");
		Contains(Run(R"({"i":5,"op":"close","n":1})"), R"("ok":true)");
		Contains(Request(2, R"({"i":2,"op":"ping"})"), "denied");
		EXPECT_TRUE(BeginLegacy());
		EndLegacy();
	}

	TEST_F(PineSessionGrant, PendingRequestRequiresStructuralMatchForCancelAndRecovery)
	{
		Connect();
		Contains(Request(2, Hello()), R"("ok":true)");
		auto request = std::async(std::launch::async, [] { return Request(1, R"({"i":2,"op":"pause","n":1})"); });
		auto task = TakeTask();
		Contains(Request(2, R"({"i":2,"op":"result","target":1,"request":{"n":1,"op":"pause"}})"), "pending");
		Contains(Request(2, R"({"i":3,"op":"cancel","target":1,"request":{"op":"close","n":1}})"), "conflict");
		Contains(Request(2, R"({"i":4,"op":"pause","n":1})"), "pending");
		Contains(Request(2, R"({"i":5,"op":"ping"})"), R"("leaseMs":30000)");
		Contains(Request(2, R"({"i":6,"op":"cancel","target":1,"request":{"n":1,"op":"pause"}})"), "requested");
		task();
		Contains(request.get(), "cancelled");
		Contains(Request(2, R"({"i":7,"op":"cancel","target":1,"request":{"op":"pause","n":1}})"), "tooLate");
		Contains(Request(2, R"({"i":8,"op":"close","n":1})"), "conflict");
		Contains(Request(2, R"({"n":1,"i":9, "op":"pause"})"), "cancelled");
		Contains(Request(2, R"({"i":10,"op":"result","target":1,"request":{"n":1, "op":"pause"}})"), "done");
		EXPECT_TRUE(StubHost::TakeCpuThreadTasks().empty());
	}

	TEST_F(PineSessionGrant, CancellingQueuedCloseKeepsControlUntilLeaseLoss)
	{
		Connect();
		Contains(Request(2, Hello()), R"("ok":true)");
		auto close = std::async(std::launch::async, [] { return Request(1, R"({"i":2,"op":"close","n":1})"); });
		auto task = TakeTask();
		Contains(Request(2, R"({"i":2,"op":"cancel","target":1,"request":{"op":"close","n":1}})"), "requested");
		task();
		Contains(close.get(), R"("error":"cancelled","effect":"none")");
		EXPECT_FALSE(BeginLegacy());
		Contains(Request(1, R"({"i":3,"op":"ping"})"), R"("leaseMs":30000)");
		Tick(std::chrono::steady_clock::now() + 31s);
		Contains(Request(2, R"({"i":3,"op":"close","n":2})"), "expired");
		Contains(Request(2, R"({"i":4,"op":"result","target":1,"request":{"op":"close","n":1}})"),
			R"("error":"cancelled","effect":"none")");
		EXPECT_FALSE(BeginLegacy());
		TakeTask()();
		EXPECT_TRUE(BeginLegacy());
		EndLegacy();
		EXPECT_EQ(VMManager::GetState(), VMState::Paused);
	}

	TEST_F(PineSessionGrant, FinalCleanupReservationCannotBeConsumedByRepeatedCancellation)
	{
		Connect();
		Contains(Request(2, Hello()), R"("ok":true)");
		// Stopping an already paused VM reserves a number but changes no guest state.
		for (int n = 1; n <= 512; ++n)
		{
			const auto reply = Run("{\"i\":" + std::to_string(n + 1) + ",\"op\":\"pause\",\"n\":" + std::to_string(n) + "}");
			ASSERT_NE(reply.find(R"("error":"busy")"), std::string::npos) << reply;
		}
		Contains(Request(1, R"({"i":514,"op":"pause","n":513})"), "quota");
		auto close = std::async(std::launch::async, [] { return Request(1, R"({"i":515,"op":"close","n":513})"); });
		auto task = TakeTask();
		Contains(Request(2, R"({"i":2,"op":"cancel","target":513,"request":{"op":"close","n":513}})"), "tooLate");
		Contains(Request(2, R"({"i":3,"op":"result","target":513,"request":{"op":"close","n":513}})"), "pending");
		task();
		Contains(close.get(), R"("ok":true)");
		EXPECT_TRUE(BeginLegacy());
		EndLegacy();
	}

	TEST_F(PineSessionGrant, GraceThenReceiptOnlyRecovery)
	{
		Connect();
		const auto reply = Run(R"({"i":2,"op":"resume","at":"0.0","n":1})");
		Contains(reply, R"("n":1)");
		Disconnect(1);
		const auto now = std::chrono::steady_clock::now();
		Tick(now + 4s);
		EXPECT_TRUE(StubHost::TakeCpuThreadTasks().empty());
		EXPECT_FALSE(BeginLegacy());
		Tick(now + 6s);
		EXPECT_FALSE(BeginLegacy());
		TakeTask()();
		EXPECT_TRUE(BeginLegacy());
		EndLegacy();
		Contains(Request(2, Hello()), "recovery");
		Contains(Request(2, R"({"i":2,"op":"pause","n":2})"), "expired");
		Contains(Request(2, R"({"i":3,"op":"result","target":1,"request":{"n":1,"op":"resume","at":"0.0"}})"), "done");
		Tick(now + 66s);
		Contains(Request(2, R"({"i":4,"op":"result","target":1,"request":{"n":1,"op":"resume","at":"0.0"}})"), "denied");
	}

	TEST_F(PineSessionGrant, RecoveryDeadlineDoesNotWaitForCPUService)
	{
		Connect();
		Contains(Run(R"({"i":2,"op":"pause","n":1})"), "busy");
		const auto now = std::chrono::steady_clock::now();
		// One late tick crosses both lease and recovery deadlines. Keep the
		// cleanup callback queued until the old credentials have been retried.
		Tick(now + 91s);
		auto cleanup = TakeTask();
		Contains(Request(1, R"({"i":3,"op":"result","target":1,"request":{"op":"pause","n":1}})"), "denied");
		Contains(Request(2, Hello()), "denied");
		EXPECT_FALSE(BeginLegacy());
		EXPECT_FALSE(OpenLocalDebugger());
		cleanup();
		EXPECT_TRUE(BeginLegacy());
		EndLegacy();
		Disconnect(1);
		Connect();
		Contains(Request(1, R"({"i":2,"op":"result","target":1,"request":{"op":"pause","n":1}})"), "unknown");
	}

	TEST_F(PineSessionGrant, QueuedResumeTimesOutBeforeCPUService)
	{
		Connect();
		Contains(Request(2, Hello()), R"("ok":true)");
		auto request = std::async(std::launch::async, [] { return Request(1, R"({"i":2,"op":"resume","at":"0.0","n":1})"); });
		auto task = TakeTask();
		Tick(std::chrono::steady_clock::now() + 6s);
		EXPECT_EQ(request.wait_for(500ms), std::future_status::ready);
		Contains(Request(2, R"({"i":2,"op":"result","target":1,"request":{"op":"resume","at":"0.0","n":1}})"),
			R"("error":"timeout","effect":"none")");
		task();
		Contains(request.get(), R"("error":"timeout","effect":"none")");
		EXPECT_EQ(VMManager::GetState(), VMState::Paused);
		Contains(Run(R"({"i":3,"op":"close","n":2})"), R"("ok":true)");
	}

	TEST_F(PineSessionGrant, DroppedCloseCannotReclaimAnExternalPauseAfterCleanup)
	{
		Connect();
		AdoptPausedVM();
		ASSERT_TRUE(OwnsPause());
		static int claims;
		claims = 0;
		SetPauseHandoff([] {
			++claims;
			return true;
		});
		const ScopedGuard restore([] { SetPauseHandoff(nullptr); });
		auto close = std::async(std::launch::async, [] { return Request(1, R"({"i":2,"op":"close","n":1})"); });
		auto late = TakeTask();
		Disconnect(1);
		Tick(std::chrono::steady_clock::now() + 6s);
		Contains(close.get(), R"("error":"expired","effect":"none")");
		EXPECT_EQ(claims, 0);
		EXPECT_FALSE(OpenLocalDebugger());
		TakeTask()();
		ASSERT_TRUE(OpenLocalDebugger());
		late();
		CloseLocalDebugger();
		EXPECT_EQ(claims, 1);
		EXPECT_FALSE(OwnsPause());
		EXPECT_EQ(VMManager::GetState(), VMState::Paused);
		Contains(Request(2, Hello()), "recovery");
		Contains(Request(2, R"({"i":2,"op":"result","target":1,"request":{"op":"close","n":1}})"),
			R"("error":"expired","effect":"none")");
	}

	TEST_F(PineSessionGrant, QueuedCancellationDoesNotNeedCPUService)
	{
		Connect();
		Contains(Request(2, Hello()), R"("ok":true)");
		auto request = std::async(std::launch::async, [] { return Request(1, R"({"i":2,"op":"pause","n":1})"); });
		auto task = TakeTask();
		Contains(Request(2, R"({"i":2,"op":"cancel","target":1,"request":{"op":"pause","n":1}})"), "requested");
		EXPECT_EQ(request.wait_for(500ms), std::future_status::ready);
		Contains(Request(2, R"({"i":3,"op":"result","target":1,"request":{"op":"pause","n":1}})"),
			R"("error":"cancelled","effect":"none")");
		task();
		Contains(request.get(), R"("error":"cancelled","effect":"none")");
		Contains(Run(R"({"i":3,"op":"close","n":2})"), R"("ok":true)");
	}

	TEST_F(PineSessionGrant, UnservicedControllerExpiresEvenWhileConnected)
	{
		Connect();
		auto request = std::async(std::launch::async, [] { return Request(1, R"({"i":2,"op":"pause","n":1})"); });
		auto task = TakeTask();
		Tick(std::chrono::steady_clock::now() + 31s);
		Contains(request.get(), "expired");
		task();
		TakeTask()();
		EXPECT_TRUE(BeginLegacy());
		EndLegacy();
	}
#endif
#endif
} // namespace
