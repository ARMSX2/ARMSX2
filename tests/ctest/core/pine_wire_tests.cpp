// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "BuildVersion.h"
#include "DebugTools/PineSession.h"
#include "PINE.h"
#include "PineWire.h"
#include "StubHostTasks.h"
#include "SIO/Pad/PadScript.h"
#include "VMManager.h"
#include "common/ScopedGuard.h"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#ifdef __linux__
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace
{
	using Bytes = std::vector<uint8_t>;

	TEST(PineWire, RefusesOversizedStatsBatchBeforeFirstWrite)
	{
		Bytes frame = {PineWire::MsgWrite8, 1, 0, 0, 0, 42};
		frame.insert(frame.end(), 2000, PineWire::MsgGetStats);
		EXPECT_FALSE(PineWire::Decode(frame, 4).has_value());
	}

	TEST(PineWire, EveryLegacyOpcodeAndTruncation)
	{
		const Bytes string = {2, 0, 0, 0, 0x1e, 1};
		const std::array<Bytes, 30> arguments = {{
			Bytes(4),
			Bytes(4),
			Bytes(4),
			Bytes(4),
			Bytes(5),
			Bytes(6),
			Bytes(8),
			Bytes(12),
			{},
			{1},
			{2},
			{},
			{},
			{},
			{},
			{},
			{},
			Bytes(8),
			Bytes(12),
			{},
			Bytes(8),
			Bytes(8),
			Bytes(8),
			string,
			Bytes(8),
			string,
			Bytes(6),
			Bytes(6),
			{},
			string,
		}};

		Bytes batch;
		for (uint8_t op = 0; op < arguments.size(); ++op)
		{
			SCOPED_TRACE(static_cast<unsigned>(op));
			const Bytes& args = arguments[op];
			batch.push_back(op);
			for (uint8_t byte : args)
			{
				EXPECT_FALSE(PineWire::Decode(batch, 16));
				batch.push_back(byte);
			}
			const auto decoded = PineWire::Decode(batch, 16);
			ASSERT_TRUE(decoded);
			ASSERT_EQ(decoded->commands.size(), op + 1u);
			EXPECT_EQ(decoded->commands.back().op, op);
		}
		for (uint8_t invalid : {0x1e, 0x1f, 0xff})
		{
			batch.push_back(invalid);
			EXPECT_FALSE(PineWire::Decode(batch, 16));
			batch.pop_back();
		}
	}

	TEST(PineWire, BoundsAndUnalignedFields)
	{
		EXPECT_FALSE(PineWire::Decode({}, 16));
		EXPECT_FALSE(PineWire::Decode(Bytes{0x11, 0xff, 0xff, 0xff, 0xff}, 16));
		EXPECT_FALSE(PineWire::Decode(Bytes{0x12, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 0xff, 0xff}, 16));
		EXPECT_FALSE(PineWire::Decode(Bytes(112500, 0xf), 16));
		EXPECT_FALSE(PineWire::Decode(Bytes(30000, 8), 16));
		Bytes writes = {7, 1, 2, 3, 4, 0, 1, 2, 3, 4, 5, 6, 0x1e};
		const auto decoded = PineWire::Decode(writes, 16);
		ASSERT_TRUE(decoded);
		EXPECT_EQ(decoded->commands.front().number, 0x04030201u);
		EXPECT_EQ(decoded->commands.front().value, 0x1e06050403020100ull);
	}

	TEST(PineWire, DebuggerBodyAndReplyHaveExactlyOneVersionByte)
	{
		Bytes request = {0x1e, 1, '{', '}'};
		const auto decoded = PineWire::Decode(request, 16);
		ASSERT_TRUE(decoded);
		EXPECT_EQ(decoded->json, "{}");
		EXPECT_TRUE(decoded->commands.empty());
		EXPECT_FALSE(PineWire::Decode(Bytes{0x1e}, 16));
		EXPECT_FALSE(PineWire::Decode(Bytes{0x1e, 1}, 16));
		EXPECT_FALSE(PineWire::Decode(Bytes{0x1e, 2, '{', '}'}, 16));
		request.resize(65538, ' ');
		EXPECT_TRUE(PineWire::Decode(request, 16));
		request.push_back(' ');
		EXPECT_FALSE(PineWire::Decode(request, 16));

		EXPECT_EQ(PineWire::DebugReply("{}"), (Bytes{8, 0, 0, 0, 0, 1, '{', '}'}));
		EXPECT_EQ(PineWire::DebugReply(""), (Bytes{5, 0, 0, 0, 0xff}));
		EXPECT_EQ(PineWire::DebugReply(std::string(65537, 'x')), (Bytes{5, 0, 0, 0, 0xff}));
	}

#ifdef __linux__
	class PineSocket : public testing::Test
	{
	protected:
		int slot = 30000 + (getpid() % 30000);
		std::vector<int> clients;

		void SetUp() override
		{
			StubHost::TakeCpuThreadTasks();
			ASSERT_FALSE(PINEServer::IsInitialized());
			ASSERT_TRUE(PINEServer::Initialize(slot));
		}

		void TearDown() override
		{
			PINEServer::Deinitialize();
			for (int fd : clients)
				close(fd);
		}

		int Connect()
		{
			const char* runtime = std::getenv("XDG_RUNTIME_DIR");
			const std::string path = std::string(runtime ? runtime : "/tmp") + "/pcsx2.sock." + std::to_string(slot);
			sockaddr_un addr = {};
			addr.sun_family = AF_UNIX;
			if (path.size() >= sizeof(addr.sun_path))
				return -1;
			std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
			int fd = socket(AF_UNIX, SOCK_STREAM, 0);
			if (fd < 0)
				return -1;
			clients.push_back(fd);
			const timeval timeout = {2, 0};
			setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
			setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
			return connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0 ? fd : -1;
		}

		static void Send(int fd, const Bytes& data)
		{
			ASSERT_EQ(send(fd, data.data(), data.size(), MSG_NOSIGNAL), static_cast<ssize_t>(data.size()));
		}

		static void Expect(int fd, const Bytes& expected)
		{
			Bytes reply(expected.size());
			ASSERT_EQ(recv(fd, reply.data(), reply.size(), MSG_WAITALL), static_cast<ssize_t>(reply.size()));
			EXPECT_EQ(reply, expected);
		}

		static std::vector<StubHost::CpuThreadTask> WaitForWork()
		{
			for (int i = 0; i < 200; ++i)
			{
				auto pending = StubHost::TakeCpuThreadTasks();
				if (!pending.empty())
					return pending;
				std::this_thread::sleep_for(std::chrono::milliseconds(5));
			}
			return {};
		}

		static Bytes Version()
		{
			const std::string version = std::string("ARMSX2 ") + BuildVersion::GitRev;
			Bytes reply;
			PineWire::Append(reply, version.size() + 10, 4);
			reply.push_back(0);
			PineWire::Append(reply, version.size() + 1, 4);
			reply.insert(reply.end(), version.begin(), version.end());
			reply.push_back(0);
			return reply;
		}
	};

#ifndef ENABLE_PINE_DEBUGGER
	TEST_F(PineSocket, StandardCommandsRemainUsableWithoutDebugger)
	{
		const int fd = Connect();
		ASSERT_GE(fd, 0);
		const std::string body = R"({"i":1,"op":"info"})";
		Bytes packet;
		PineWire::Append(packet, 6 + body.size(), 4);
		packet.insert(packet.end(), {0x1e, 1});
		packet.insert(packet.end(), body.begin(), body.end());
		Send(fd, packet);
		Expect(fd, {5, 0, 0, 0, 0xff});
		EXPECT_TRUE(StubHost::TakeCpuThreadTasks().empty());
		Send(fd, {5, 0, 0, 0, 8});
		Expect(fd, Version());
	}
#endif

	TEST_F(PineSocket, IdleAndPartialPeersDoNotBlockCoalescedFrames)
	{
		ASSERT_GE(Connect(), 0);
		const int slow = Connect();
		ASSERT_GE(slow, 0);
		Send(slow, {5, 0});
		const int active = Connect();
		ASSERT_GE(active, 0);
		const Bytes version = Version();
		for (int i = 0; i < 100; ++i)
		{
			Send(active, {5, 0, 0, 0, 8, 5, 0, 0, 0, 8});
			Expect(active, version);
			Expect(active, version);
		}
		Send(slow, {0, 0, 8});
		Expect(slow, version);
		Send(slow, {100, 0, 0, 0, 7});
	}

#if defined(ENABLE_PINE_DEBUGGER) && defined(PCSX2_RECOMPILER_TESTS)
	class PineSocketPressure : public PineSocket
	{
	protected:
		std::string directory;
		std::string path;
		const std::string keys = "\"instance\":\"" + std::string(32, 'a') + "\",\"key\":\"" + std::string(64, 'b') + "\"";

		static void Debug(int fd, const std::string& body)
		{
			Bytes packet;
			PineWire::Append(packet, 6 + body.size(), 4);
			packet.insert(packet.end(), {0x1e, 1});
			packet.insert(packet.end(), body.begin(), body.end());
			Send(fd, packet);
		}

		static void ExpectHello(int fd)
		{
			std::array<uint8_t, 6> header;
			ASSERT_EQ(recv(fd, header.data(), header.size(), MSG_WAITALL), 6);
			ASSERT_EQ(header[4], 0);
			ASSERT_EQ(header[5], 1);
			const auto size = PineWire::Read(PineWire::View(header).first(4));
			ASSERT_GT(size, 6u);
			ASSERT_LE(size, 6u + PineWire::MaxJson);
			std::string reply(size - 6, '\0');
			ASSERT_EQ(recv(fd, reply.data(), reply.size(), MSG_WAITALL), static_cast<ssize_t>(reply.size()));
			EXPECT_NE(reply.find(R"("ok":true)"), std::string::npos) << reply;
			EXPECT_NE(reply.find(R"("role":"control")"), std::string::npos) << reply;
		}

		void SetUp() override
		{
			char pattern[] = "/tmp/pine-pressure-XXXXXX";
			ASSERT_NE(mkdtemp(pattern), nullptr);
			directory = pattern;
			path = directory + "/pine-debug.json";
			PineDebug::SetPrivateDirectory(directory);
			VMManager::Internal::SetStateForTests(VMState::Paused);
			PineSocket::SetUp();
			for (int i = 0; i < 6; ++i)
			{
				const int fd = Connect();
				ASSERT_GE(fd, 0);
				Send(fd, {5, 0, 0, 0, 8});
				Expect(fd, Version());
				// Also fill the session's table of connection sequence numbers.
				Debug(fd, R"({"i":1,"op":"info"})");
				Expect(fd, PineWire::DebugReply(R"({"i":1,"ok":false,"error":"denied","effect":"none"})"));
				Send(fd, {5, 0});
			}
		}

		void TearDown() override
		{
			PineSocket::TearDown();
			PineDebug::Invalidate();
			PineDebug::SetPrivateDirectory({});
			VMManager::Internal::SetStateForTests(VMState::Shutdown);
			if (!directory.empty())
			{
				unlink(path.c_str());
				rmdir(directory.c_str());
			}
		}

		void Provision()
		{
			const auto text = "{" + keys + "}";
			const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
			ASSERT_GE(fd, 0);
			EXPECT_EQ(write(fd, text.data(), text.size()), static_cast<ssize_t>(text.size()));
			EXPECT_EQ(close(fd), 0);
		}
	};

	TEST_F(PineSocketPressure, FullLegacyPoolStillAdmitsDebuggerFrames)
	{
		uint8_t byte;
		const int absent = Connect();
		ASSERT_GE(absent, 0);
		ASSERT_EQ(recv(absent, &byte, 1, 0), 0);
		Provision();
		const std::string hello = R"({"i":1,"op":"hello",)" + keys + "}";
		const int fresh = Connect();
		ASSERT_GE(fresh, 0);
		Debug(fresh, hello);
		auto tasks = WaitForWork();
		ASSERT_EQ(tasks.size(), 1u);
		tasks.front().function();
		ExpectHello(fresh);
		const int second = Connect();
		ASSERT_GE(second, 0);
		Debug(second, hello);
		ExpectHello(second);
		const int extra = Connect();
		ASSERT_GE(extra, 0);
		EXPECT_EQ(recv(extra, &byte, 1, 0), 0);
		for (int i = 0; i < 6; ++i)
		{
			Send(clients[i], {0, 0, 8});
			Expect(clients[i], Version());
		}
		Debug(second, R"({"i":2,"op":"ping"})");
		Expect(second, PineWire::DebugReply(R"({"i":2,"ok":true,"leaseMs":30000})"));
		Debug(fresh, R"({"i":2,"op":"pause","n":1})");
		auto pause = WaitForWork();
		ASSERT_EQ(pause.size(), 1u);
		Debug(second, R"({"i":3,"op":"cancel","target":1,"request":{"op":"pause","n":1}})");
		Expect(second, PineWire::DebugReply(R"({"i":3,"ok":true,"status":"requested"})"));
		Expect(fresh, PineWire::DebugReply(R"({"i":2,"next":2,"n":1,"ok":false,"error":"cancelled","effect":"none"})"));
		for (int fd : {fresh, second})
		{
			ASSERT_EQ(shutdown(fd, SHUT_WR), 0);
			ASSERT_EQ(recv(fd, &byte, 1, 0), 0);
		}
		PineDebug::Tick(std::chrono::steady_clock::now() + std::chrono::seconds(6));
		auto cleanup = WaitForWork();
		ASSERT_EQ(cleanup.size(), 1u);
		cleanup.front().function();
		pause.front().function();
		const int recovery = Connect();
		ASSERT_GE(recovery, 0);
		Debug(recovery, hello);
		ExpectHello(recovery);
		Debug(recovery, R"({"i":2,"op":"result","target":1,"request":{"op":"pause","n":1}})");
		Expect(recovery, PineWire::DebugReply(
			R"({"i":2,"ok":true,"status":"done","reply":{"n":1,"ok":false,"error":"cancelled","effect":"none"}})"));
		Debug(recovery, R"({"i":3,"op":"ping"})");
		Expect(recovery, PineWire::DebugReply(R"({"i":3,"ok":false,"error":"expired","effect":"none"})"));
		EXPECT_TRUE(StubHost::TakeCpuThreadTasks().empty());
	}

	TEST_F(PineSocketPressure, StagedGrantReturnsBusyWithoutBreakingLegacyAdmission)
	{
		Provision();
		Send(clients[0], {0, 0, 0x0f});
		auto legacy = WaitForWork();
		ASSERT_EQ(legacy.size(), 1u);
		const int fresh = Connect();
		ASSERT_GE(fresh, 0);
		Debug(fresh, R"({"i":1,"op":"hello",)" + keys + "}");
		Expect(fresh, PineWire::DebugReply(R"({"i":1,"ok":false,"error":"busy","effect":"none"})"));
		EXPECT_TRUE(StubHost::TakeCpuThreadTasks().empty());
		EXPECT_EQ(access(path.c_str(), F_OK), 0);
		legacy.front().function();
		Expect(clients[0], {9, 0, 0, 0, 0, 1, 0, 0, 0});
	}

	TEST_F(PineSocketPressure, ExtraClientsCannotHoldSlotsOpenOrDispatchLegacy)
	{
		Provision();
		const int slow = Connect();
		ASSERT_GE(slow, 0);
		Send(slow, {100, 0, 0, 0, 0x1e, 1});
		const int legacy = Connect();
		ASSERT_GE(legacy, 0);
		Send(legacy, {9, 0, 0, 0, 0x0f, 8, 8, 8, 8});
		uint8_t byte;
		EXPECT_EQ(recv(legacy, &byte, 1, 0), 0);
		EXPECT_EQ(recv(slow, &byte, 1, 0), 0);
		EXPECT_TRUE(StubHost::TakeCpuThreadTasks().empty());
	}

	TEST_F(PineSocketPressure, ShutdownFencesPendingHandshakeUnderPressure)
	{
		Provision();
		const int fresh = Connect();
		ASSERT_GE(fresh, 0);
		Debug(fresh, R"({"i":1,"op":"hello",)" + keys + "}");
		auto tasks = WaitForWork();
		ASSERT_EQ(tasks.size(), 1u);
		PINEServer::Deinitialize();
		tasks.front().function();
		EXPECT_EQ(access(path.c_str(), F_OK), 0);
	}
#endif

	TEST_F(PineSocket, LargeReplySurvivesBackpressure)
	{
		const int stalled = Connect();
		ASSERT_GE(stalled, 0);
		const Bytes version = Version();
		const size_t count = 440000 / (version.size() - 5);
		Bytes request;
		PineWire::Append(request, count + 4, 4);
		request.insert(request.end(), count, 8);
		Send(stalled, request);
		const int active = Connect();
		ASSERT_GE(active, 0);
		Send(active, {5, 0, 0, 0, 8});
		Expect(active, version);

		Bytes expected;
		PineWire::Append(expected, 5 + count * (version.size() - 5), 4);
		expected.push_back(0);
		for (size_t i = 0; i < count; ++i)
			expected.insert(expected.end(), version.begin() + 5, version.end());
		Expect(stalled, expected);
		Send(stalled, {5, 0, 0, 0, 8});
		Expect(stalled, version);
	}

	TEST_F(PineSocket, InvalidLengthClosesOnlyThatConnection)
	{
		for (const auto& header : {Bytes{3, 0, 0, 0}, Bytes{0xff, 0xff, 0xff, 0xff}})
		{
			const int fd = Connect();
			ASSERT_GE(fd, 0);
			Send(fd, header);
			uint8_t byte;
			EXPECT_EQ(recv(fd, &byte, 1, 0), 0);
		}
		const int fd = Connect();
		ASSERT_GE(fd, 0);
		Send(fd, {4, 0, 0, 0, 5, 0, 0, 0, 8});
		Expect(fd, {5, 0, 0, 0, 0xff});
		Expect(fd, Version());
	}

	TEST_F(PineSocket, MalformedSuffixNeverEnqueuesItsPrefix)
	{
		const int fd = Connect();
		ASSERT_GE(fd, 0);
		for (int i = 0; i < 100; ++i)
		{
			Send(fd, {13, 0, 0, 0, 4, 0, 0, 0, 0, 1, 0x1e, 1, '{'});
			Expect(fd, {5, 0, 0, 0, 0xff});
		}
		EXPECT_TRUE(StubHost::TakeCpuThreadTasks().empty());
		Send(fd, {9, 0, 0, 0, 0x1e, 1, '{', '}', 8});
		Expect(fd, {5, 0, 0, 0, 0xff});
		Send(fd, {8, 0, 0, 0, 0x1e, 2, '{', '}', 5, 0, 0, 0, 8});
		Expect(fd, {5, 0, 0, 0, 0xff});
		Expect(fd, Version());
	}

	TEST_F(PineSocket, FileInputErrorsCannotEchoPrivateBytes)
	{
		char path[] = "/tmp/pine-script-XXXXXX";
		const int file = mkstemp(path);
		ASSERT_GE(file, 0);
		ScopedGuard cleanup([&] {
			close(file);
			unlink(path);
		});
		const char contents[] = "private-file-contents";
		ASSERT_EQ(write(file, contents, sizeof(contents) - 1), static_cast<ssize_t>(sizeof(contents) - 1));

		// Submit version + file-based script as one batch and hold the CPU callback.
		const int fd = Connect();
		ASSERT_GE(fd, 0);
		Bytes command;
		PineWire::Append(command, 12 + std::strlen(path), 4);
		command.insert(command.end(), {8, 0x1a, 1, 1});
		PineWire::Append(command, std::strlen(path), 4);
		command.insert(command.end(), path, path + std::strlen(path));
		Send(fd, command);
		auto pending = WaitForWork();
		ASSERT_EQ(pending.size(), 1u);
		const int competing = Connect();
		ASSERT_GE(competing, 0);
		Send(competing, {5, 0, 0, 0, 0x0f});
		Expect(competing, {5, 0, 0, 0, 0xff});
		EXPECT_TRUE(StubHost::TakeCpuThreadTasks().empty());
		pending.front().function();

		const auto version = Version();
		const std::string error = R"({"ok":false,"error":"invalid pad script file"})";
		Bytes reply;
		PineWire::Append(reply, version.size() + error.size() + 5, 4);
		reply.insert(reply.end(), version.begin() + 4, version.end());
		PineWire::Append(reply, error.size() + 1, 4);
		reply.insert(reply.end(), error.begin(), error.end());
		reply.push_back(0);
		Expect(fd, reply);
	}

	TEST_F(PineSocket, ShutdownCancelsQueuedCpuWork)
	{
		const int fd = Connect();
		ASSERT_GE(fd, 0);
		const std::string initial = PadScript::StatusJson();
		// Arm a script for the next state load. A callback surviving restart would
		// keep the new listener busy even before the VM gets its first vsync.
		Send(fd, {16, 0, 0, 0, 0x1a, 2, 0, 5, 0, 0, 0, '0', ' ', 'e', 'n', 'd'});
		auto pending = WaitForWork();
		ASSERT_EQ(pending.size(), 1u);
		EXPECT_FALSE(pending.front().block);
		PINEServer::Deinitialize();
		ASSERT_TRUE(PINEServer::Initialize(slot));
		pending.front().function();
		EXPECT_EQ(initial, PadScript::StatusJson());
		const int fresh = Connect();
		ASSERT_GE(fresh, 0);
		Send(fresh, {5, 0, 0, 0, 8});
		Expect(fresh, Version());
	}
#endif
} // namespace
