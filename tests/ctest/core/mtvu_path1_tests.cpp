// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// GIF path 1 under MTVU: VU1's wait for room, on the real GS thread.

#include "Config.h"
#include "GSPace.h"
#include "VMManager.h"
#include "Gif_Unit.h"
#include "MTGS.h"
#include "MTVU.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace
{
	using Clock = std::chrono::steady_clock;

	template <typename Body>
	void RunWithDeadline(const char* name, std::chrono::seconds limit, Body&& body)
	{
		std::mutex m;
		std::condition_variable cv;
		bool done = false;
		std::thread watchdog([&]() {
			std::unique_lock lock(m);
			if (!cv.wait_for(lock, limit, [&]() { return done; }))
			{
				std::fprintf(stderr, "%s: no progress after %llds, VU1 or the GS thread is stuck\n", name,
					static_cast<long long>(limit.count()));
				std::abort();
			}
		});
		body();
		{
			std::lock_guard lock(m);
			done = true;
		}
		cv.notify_one();
		watchdog.join();
	}

	// A path-1 packet of `bytes` (16 to 16 KB): one PACKED tag with EOP whose loops write the NOP register.
	std::vector<u8> NopPacket(u32 bytes)
	{
		std::vector<u8> packet(bytes, 0);
		const u64 tag = (bytes / 16 - 1) | (1ull << 15) | (1ull << 60); // NLOOP, EOP, NREG = 1, FLG = PACKED
		const u64 regs = 0xF; // NOP
		std::memcpy(&packet[0], &tag, sizeof(tag));
		std::memcpy(&packet[8], &regs, sizeof(regs));
		return packet;
	}

	// The real GS thread, with the null renderer, reading path 1 at the commands the test queues as the EE does.
	class MtvuPath1GsThread : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			m_rec_vu1 = EmuConfig.Cpu.Recompiler.EnableVU1;
			m_vu_thread = EmuConfig.Speedhacks.vuThread;
			m_renderer = EmuConfig.GS.Renderer;
			m_resources = EmuFolders::Resources;
			EmuConfig.Cpu.Recompiler.EnableVU1 = true;
			EmuConfig.Speedhacks.vuThread = true;
			EmuConfig.GS.Renderer = GSRendererType::Null;
			EmuFolders::Resources = ARMSX2_SOURCE_RESOURCES;
			gifUnit.gifPath[GIF_PATH_1].Reset();
			ASSERT_TRUE(MTGS::WaitForOpen());
		}

		void TearDown() override
		{
			if (MTGS::IsOpen())
			{
				MTGS::WaitGS(false);
				MTGS::WaitForClose();
			}
			MTGS::ShutdownThread();
			gifUnit.gifPath[GIF_PATH_1].Reset();
			EmuFolders::Resources = m_resources;
			EmuConfig.GS.Renderer = m_renderer;
			EmuConfig.Cpu.Recompiler.EnableVU1 = m_rec_vu1;
			EmuConfig.Speedhacks.vuThread = m_vu_thread;
		}

		// The EE's part of a VU1 program: the command at which the GS thread reads the program's path-1 output.
		static void QueueProgram()
		{
			GS_Packet unused;
			Gif_AddGSPacketMTVU(unused, GIF_PATH_1);
		}

		// The VU1 thread's part: XGKICK one packet, end the program, tell the GS thread.
		static void RunProgram(const std::vector<u8>& packet)
		{
			Gif_Path& path = gifUnit.gifPath[GIF_PATH_1];
			path.CopyGSPacketData(const_cast<u8*>(packet.data()), static_cast<u32>(packet.size()));
			path.ExecuteGSPacketMTVU();
			path.FinishGSPacketMTVU();
			vu1Thread.semaXGkick.Post();
		}

		// Programs of `packet` that fill path 1 past its limit, so that the next one has to wait for room.
		static u32 ProgramsToFill(const std::vector<u8>& packet)
		{
			return gifUnit.gifPath[GIF_PATH_1].buffLimit / static_cast<u32>(packet.size()) + 1;
		}

		bool m_rec_vu1 = false;
		bool m_vu_thread = false;
		GSRendererType m_renderer = GSRendererType::Auto;
		std::string m_resources;
	};

#ifdef PCSX2_RECOMPILER_TESTS
	TEST_F(MtvuPath1GsThread, PacingMarksFollowTheVectorPacketAndResetAfterDrain)
	{
		RunWithDeadline("PacingMarksFollowTheVectorPacketAndResetAfterDrain", std::chrono::seconds(20), [&]() {
			const bool saved = EmuConfig.Speedhacks.DynamicPacing;
			const auto mode = VMManager::GetLimiterMode();
			const float speed = VMManager::GetTargetSpeed();
			VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
			EmuConfig.Speedhacks.DynamicPacing = true;
			GSPace::OnBoot();
			EXPECT_TRUE(GSPace::PacingOn());

			auto& path = gifUnit.gifPath[GIF_PATH_1];
			QueueProgram();
			EXPECT_FALSE(GSPace::HoldD1End());
			MTGS::PaceWake();
			// A second completion with no new data must share the first mark.
			EXPECT_FALSE(GSPace::HoldD1End());
			EXPECT_EQ(GSPace::PassedMarkForTest(), 0u);
			RunProgram(NopPacket(32));
			MTGS::WaitGS(false);
			EXPECT_EQ(path.readAmount.load(), 0);
			EXPECT_EQ(GSPace::PassedMarkForTest(), 1u);

			GSPace::OnStateLoaded();
			EXPECT_EQ(GSPace::PassedMarkForTest(), 0u);
			path.mtvu.fakePackets = 1;
			EXPECT_FALSE(GSPace::HoldD1End());
			GSPace::OnEventTest(false);
			MTGS::WaitGS(false);
			EXPECT_EQ(GSPace::PassedMarkForTest(), 0u);
			path.mtvu.fakePackets = 0;
			QueueProgram();
			GSPace::OnEventTest(false);
			RunProgram(NopPacket(32));
			MTGS::WaitGS(false);
			EXPECT_EQ(GSPace::PassedMarkForTest(), 1u);

			MTGS::SendPaceMark(2);
			GSPace::OnShutdown();
			EXPECT_FALSE(GSPace::ChainSubmitEnabled());
			EXPECT_EQ(GSPace::PassedMarkForTest(), 0u);
			EmuConfig.Speedhacks.DynamicPacing = saved;
			VMManager::Internal::SetLimiterForTests(mode, speed);
		});
	}
#endif

	TEST_F(MtvuPath1GsThread, WrappedProgramCanGrowPastItsOldStart)
	{
		auto& path = gifUnit.gifPath[GIF_PATH_1];
		constexpr u32 start = 5 * _1mb;
		constexpr u32 kick = 16 * _1kb;
		auto packet = NopPacket(kick);
		path.gsPack.offset = path.curOffset = path.curSize = start;

		// The previous programs have drained. This program wraps, then grows past its old start
		// before publishing anything to the GS thread.
		for (u32 i = 0; i <= start / kick; ++i)
		{
			std::memcpy(packet.data() + 16, &i, sizeof(i));
			path.CopyGSPacketData(packet.data(), kick);
			path.ExecuteGSPacketMTVU();
		}
		EXPECT_EQ(path.gsPack.offset, 0u);
		EXPECT_EQ(path.gsPack.size, start + kick);
		EXPECT_EQ(path.gsPack.readAmount, 0);
		for (u32 i = 0; i <= start / kick; ++i)
			EXPECT_EQ(std::memcmp(path.buffer + i * kick + 16, &i, sizeof(i)), 0);

		QueueProgram();
		path.FinishGSPacketMTVU();
		vu1Thread.semaXGkick.Post();
		MTGS::WaitGS(false);
		EXPECT_EQ(path.readAmount.load(), 0);
	}

	TEST_F(MtvuPath1GsThread, ProgramAtZeroCanUseThePhysicalTailWithoutWrapping)
	{
		auto& path = gifUnit.gifPath[GIF_PATH_1];
		constexpr u32 kick = 16 * _1kb;
		auto packet = NopPacket(kick);
		for (u32 i = 0; i < path.buffSize / kick; ++i)
		{
			path.CopyGSPacketData(packet.data(), kick);
			path.ExecuteGSPacketMTVU();
		}
		EXPECT_EQ(path.gsPack.size, path.buffSize);
		EXPECT_EQ(path.gsPack.readAmount, 0);

		QueueProgram();
		path.FinishGSPacketMTVU();
		vu1Thread.semaXGkick.Post();
		QueueProgram();
		RunProgram(packet);
		MTGS::WaitGS(false);
		EXPECT_EQ(path.curOffset, kick);
		EXPECT_EQ(path.readAmount.load(), 0);
	}

	// VU1 waits for room. The GS thread reads every queued program and then stays busy for a second: VU1's wait ends
	// when the bytes are read, not when the GS thread goes idle.
	TEST_F(MtvuPath1GsThread, VU1sRoomWaitEndsWhenTheBytesAreReadNotWhenTheGsThreadIsIdle)
	{
		RunWithDeadline("VU1sRoomWaitEndsWhenTheBytesAreReadNotWhenTheGsThreadIsIdle", std::chrono::seconds(60), [&]() {
			const std::vector<u8> packet = NopPacket(16 * _1kb);
			const u32 fill = ProgramsToFill(packet);

			// The GS thread holds at a gate, then reads the programs that fill the buffer, then stays busy, then reads
			// the program that had to wait.
			std::atomic<bool> gate{false};
			MTGS::RunOnGSThread([&gate]() {
				while (!gate.load(std::memory_order_acquire))
					std::this_thread::yield();
			});
			for (u32 i = 0; i < fill; i++)
				QueueProgram();
			MTGS::RunOnGSThread([]() {
				const Clock::time_point end = Clock::now() + std::chrono::seconds(1);
				while (Clock::now() < end)
				{
				}
			});
			QueueProgram();

			std::atomic<bool> filled{false};
			Clock::time_point returned;
			std::thread vu1([&]() {
				for (u32 i = 0; i < fill; i++)
					RunProgram(packet);
				filled.store(true, std::memory_order_release);
				RunProgram(packet);
				returned = Clock::now();
			});

			while (!filled.load(std::memory_order_acquire))
				std::this_thread::yield();
			std::this_thread::sleep_for(std::chrono::milliseconds(50)); // VU1 is in its wait by now
			const Clock::time_point opened = Clock::now();
			gate.store(true, std::memory_order_release);
			vu1.join();

			EXPECT_LT(returned - opened, std::chrono::milliseconds(100));
			MTGS::WaitGS(false);
			EXPECT_EQ(gifUnit.gifPath[GIF_PATH_1].readAmount.load(), 0);
		});
	}

	// The GS thread sleeps with VU1's programs queued and nothing else wakes it (the EE wakes it every 0x2000 commands
	// and the test queues fewer): VU1's room wait has to wake it.
	TEST_F(MtvuPath1GsThread, VU1sRoomWaitWakesASleepingGsThread)
	{
		RunWithDeadline("VU1sRoomWaitWakesASleepingGsThread", std::chrono::seconds(60), [&]() {
			const std::vector<u8> packet = NopPacket(16 * _1kb);
			const u32 programs = ProgramsToFill(packet) + 64;
			for (u32 i = 0; i < programs; i++)
				QueueProgram();

			std::thread vu1([&]() {
				for (u32 i = 0; i < programs; i++)
					RunProgram(packet);
			});
			vu1.join();

			MTGS::WaitGS(false);
			EXPECT_EQ(gifUnit.gifPath[GIF_PATH_1].readAmount.load(), 0);
		});
	}
} // namespace
