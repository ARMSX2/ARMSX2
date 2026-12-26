// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// GIF path 1 under MTVU: VU1's wait for room, on the real GS thread.

#include "Config.h"
#include "GSPace.h"
#include "VMManager.h"
#include "Gif_Unit.h"
#include "MTGS.h"
#include "MTVU.h"
#include "SaveState.h"
#include "VUmicro.h"
#include "Vif.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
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
	// The "Gif Unit" block of a save state, over a plain buffer.
	class GifBlockState final : public SaveStateBase
	{
	public:
		GifBlockState(VmStateBuffer& buf, bool saving)
			: SaveStateBase(buf)
			, m_saving(saving)
		{
		}

		bool FreezeGif() { return gifFreeze(); }

		void FreezeMem(void* data, int size) override
		{
			if (!size)
				return;
			if (m_saving)
			{
				if (static_cast<u32>(m_idx + size) > m_memory.size())
					m_memory.resize(static_cast<u32>(m_idx + size));
				std::memcpy(&m_memory[m_idx], data, size);
			}
			else
			{
				ASSERT_LE(static_cast<u32>(m_idx + size), m_memory.size());
				std::memcpy(data, &m_memory[m_idx], size);
			}
			m_idx += size;
		}

		bool IsSaving() const override { return m_saving; }

	private:
		bool m_saving;
	};

	// VU1 programs the thread has finished while the GIF is busy with another path: their packets are queued for the GS
	// thread, which has not been told about them yet.
	class MtvuPendingPackets : public MtvuPath1GsThread
	{
	protected:
		void SetUp() override
		{
			MtvuPath1GsThread::SetUp();
			gifUnit.stat._u32 = 0;
			gifUnit.gsSIGNAL.Reset();
			ResetGif();
		}

		void TearDown() override
		{
			ForgetPackets();
			ResetGif();
			gifUnit.stat._u32 = 0;
			MtvuPath1GsThread::TearDown();
		}

		static Gif_Path& Path1() { return gifUnit.gifPath[GIF_PATH_1]; }

		static void ResetGif()
		{
			for (Gif_Path& path : gifUnit.gifPath)
				path.Reset();
		}

		// Leaves the semaphore and the queue as they are in a process that has just started.
		static void ForgetPackets()
		{
			while (vu1Thread.semaXGkick.TryWait())
			{
			}
			Path1().mtvu.Reset();
		}

		static std::vector<u8> Program(u32 bytes, u8 mark)
		{
			std::vector<u8> packet = NopPacket(bytes);
			std::memset(packet.data() + 16, mark, bytes - 16);
			return packet;
		}

		static void KickWhileGifIsBusy(const std::vector<u8>& packet)
		{
			Path1().mtvu.fakePackets++;
			RunProgram(packet);
		}

		static SaveStateBase::VmStateBuffer Save()
		{
			SaveStateBase::VmStateBuffer block;
			GifBlockState saver(block, true);
			EXPECT_TRUE(saver.FreezeGif());
			return block;
		}

		static void Load(SaveStateBase::VmStateBuffer& block)
		{
			GifBlockState loader(block, false);
			ASSERT_TRUE(loader.FreezeGif());
		}

		// The bytes the GS thread will be given for the pending programs, in order.
		static std::vector<u8> QueuedBytes()
		{
			std::vector<u8> bytes;
			std::vector<GS_Packet> packets;
			GS_Packet packet;
			while (Path1().mtvu.gsPackQueue.pop(packet))
				packets.push_back(packet);
			for (const GS_Packet& queued : packets)
			{
				bytes.insert(bytes.end(), &Path1().buffer[queued.offset], &Path1().buffer[queued.offset] + queued.size);
				Path1().mtvu.gsPackQueue.push(queued);
			}
			return bytes;
		}

		// Where the "Gif Unit" block holds path 1's count of pending programs, followed by its copy of Gif_Path.
		static constexpr size_t CountAt = 32 + sizeof(bool) + sizeof(tGIF_STAT) + sizeof(GS_SIGNAL) + sizeof(GS_FINISH) +
		                                  sizeof(GIF_TRANSFER_TYPE);
		static constexpr size_t PathAt = CountAt + sizeof(u32);

		static void Patch(SaveStateBase::VmStateBuffer& block, size_t at, u32 value)
		{
			std::memcpy(&block[at], &value, sizeof(value));
		}

		static size_t PathOffsetOf(const void* member)
		{
			return reinterpret_cast<const u8*>(member) - reinterpret_cast<const u8*>(&Path1());
		}

		// A state as saved by versions that kept path 1 as it was: the count, the buffer up to the last program's end
		// and the bytes the GS thread had still to read, with nothing to say where each program's packet was.
		static SaveStateBase::VmStateBuffer SaveWithoutTheQueue()
		{
			const u32 unread = Path1().readAmount.load();
			ForgetPackets();
			Path1().mtvu.fakePackets = 2;
			Path1().readAmount = 0;
			auto block = Save();
			Patch(block, PathAt + PathOffsetOf(&Path1().readAmount), unread);
			return block;
		}

		// The GIF comes free with the GIF unit left to find what waits.
		static void GifComesFreeAndWait(const char* name)
		{
			RunWithDeadline(name, std::chrono::seconds(20), []() {
				gifUnit.stat.APATH = 0;
				gifUnit.Execute(false, true);
				MTGS::WaitGS(false);
			});
			EXPECT_EQ(Path1().mtvu.fakePackets, 0u);
			EXPECT_EQ(Path1().readAmount.load(), 0);
			EXPECT_EQ(Path1().GetPendingGSPackets(), 0u);
			EXPECT_FALSE(vu1Thread.semaXGkick.TryWait());
		}

		// The GIF comes free: the EE queues a command for each pending program and waits for the GS thread.
		static void SendPendingAndWait(const char* name)
		{
			RunWithDeadline(name, std::chrono::seconds(20), []() {
				while (Path1().mtvu.fakePackets)
				{
					bool done = false;
					GS_Packet packet = Path1().ExecuteGSPacket(done);
					Gif_AddGSPacketMTVU(packet, GIF_PATH_1);
				}
				MTGS::WaitGS(false);
			});
			EXPECT_EQ(Path1().readAmount.load(), 0);
			EXPECT_EQ(Path1().GetPendingGSPackets(), 0u);
			EXPECT_FALSE(vu1Thread.semaXGkick.TryWait());
		}

		static std::vector<u8> Joined(std::vector<u8> first, const std::vector<u8>& second)
		{
			first.insert(first.end(), second.begin(), second.end());
			return first;
		}
	};

	TEST_F(MtvuPendingPackets, SaveLeavesTheRunningVmAbleToSendThem)
	{
		const auto first = Program(64, 1), second = Program(96, 2);
		KickWhileGifIsBusy(first);
		KickWhileGifIsBusy(second);
		Save();
		EXPECT_EQ(Path1().mtvu.fakePackets, 2u);
		EXPECT_EQ(QueuedBytes(), Joined(first, second));
		SendPendingAndWait("SaveLeavesTheRunningVmAbleToSendThem");
	}

	TEST_F(MtvuPendingPackets, LoadBringsThemBack)
	{
		const auto first = Program(64, 1), second = Program(96, 2);
		KickWhileGifIsBusy(first);
		KickWhileGifIsBusy(second);
		auto block = Save();
		ForgetPackets();
		ResetGif();

		Load(block);
		EXPECT_EQ(Path1().mtvu.fakePackets, 2u);
		EXPECT_EQ(QueuedBytes(), Joined(first, second));
		SendPendingAndWait("LoadBringsThemBack");
	}

	// The second program starts over at the front of the buffer, behind the end of what a state holds.
	TEST_F(MtvuPendingPackets, LoadBringsThemBackAcrossAWrap)
	{
		const auto first = Program(16 * _1kb, 1), second = Program(64, 2);
		Path1().gsPack.offset = Path1().curOffset = Path1().curSize = Path1().buffLimit - 8 * _1kb;
		KickWhileGifIsBusy(first);
		KickWhileGifIsBusy(second);
		ASSERT_LT(Path1().curSize, Path1().buffLimit / 2);
		auto block = Save();
		ForgetPackets();
		ResetGif();
		std::memset(Path1().buffer, 0, Path1().buffSize);

		Load(block);
		EXPECT_EQ(QueuedBytes(), Joined(first, second));
		SendPendingAndWait("LoadBringsThemBackAcrossAWrap");
	}

	TEST_F(MtvuPendingPackets, LoadWithTheVu1ThreadOffSendsThem)
	{
		const auto first = Program(64, 1), second = Program(96, 2);
		KickWhileGifIsBusy(first);
		KickWhileGifIsBusy(second);
		auto block = Save();
		ForgetPackets();
		ResetGif();
		EmuConfig.Speedhacks.vuThread = false;

		Load(block);
		EXPECT_FALSE(Path1().isDone());
		EXPECT_EQ(QueuedBytes(), Joined(first, second));
		SendPendingAndWait("LoadWithTheVu1ThreadOffSendsThem");
	}

	// The thread switched off in a running VM, then a state saved before the GIF came free.
	TEST_F(MtvuPendingPackets, SurviveTheVu1ThreadBeingSwitchedOff)
	{
		const auto first = Program(64, 1), second = Program(96, 2);
		KickWhileGifIsBusy(first);
		KickWhileGifIsBusy(second);
		EmuConfig.Speedhacks.vuThread = false;
		EXPECT_FALSE(Path1().isDone());
		auto block = Save();
		ForgetPackets();
		ResetGif();

		Load(block);
		EXPECT_EQ(QueuedBytes(), Joined(first, second));
		SendPendingAndWait("SurviveTheVu1ThreadBeingSwitchedOff");
	}

	// States of earlier builds can count programs whose packets they do not hold.
	TEST_F(MtvuPendingPackets, LoadOfACountWithoutPacketsSendsEmptyOnes)
	{
		Path1().mtvu.fakePackets = 2;
		auto block = Save();
		ResetGif();

		Load(block);
		EXPECT_EQ(Path1().mtvu.fakePackets, 2u);
		EXPECT_TRUE(QueuedBytes().empty());
		SendPendingAndWait("LoadOfACountWithoutPacketsSendsEmptyOnes");
	}

	TEST_F(MtvuPendingPackets, LoadOfAnOlderStateFindsThePacketsBeforeTheEnd)
	{
		const auto first = Program(64, 1), second = Program(96, 2);
		Path1().gsPack.offset = Path1().curOffset = Path1().curSize = 4 * _1kb; // programs long since read
		KickWhileGifIsBusy(first);
		KickWhileGifIsBusy(second);
		auto block = SaveWithoutTheQueue();
		ResetGif();

		Load(block);
		EXPECT_EQ(QueuedBytes(), Joined(first, second));
		SendPendingAndWait("LoadOfAnOlderStateFindsThePacketsBeforeTheEnd");
	}

	TEST_F(MtvuPendingPackets, LoadOfAnOlderStateAfterAWrapSendsEmptyPackets)
	{
		const auto first = Program(16 * _1kb, 1), second = Program(64, 2);
		Path1().gsPack.offset = Path1().curOffset = Path1().curSize = Path1().buffLimit - 8 * _1kb;
		KickWhileGifIsBusy(first);
		KickWhileGifIsBusy(second);
		ASSERT_LT(Path1().curSize, Path1().buffLimit / 2);
		auto block = SaveWithoutTheQueue();
		ResetGif();

		Load(block);
		EXPECT_EQ(Path1().mtvu.fakePackets, 2u);
		EXPECT_TRUE(QueuedBytes().empty());
		EXPECT_EQ(Path1().readAmount.load(), 0);
		SendPendingAndWait("LoadOfAnOlderStateAfterAWrapSendsEmptyPackets");
	}

	// Bytes counted as unread with no program to send them would take that room from path 1 for good.
	TEST_F(MtvuPendingPackets, LoadWithNothingPendingLeavesNothingUnread)
	{
		Path1().gsPack.offset = Path1().curOffset = Path1().curSize = 4 * _1kb;
		auto block = Save();
		Patch(block, PathAt + PathOffsetOf(&Path1().readAmount), 1024);

		Load(block);
		EXPECT_EQ(Path1().readAmount.load(), 0);
	}

	TEST_F(MtvuPendingPackets, LoadRefusesPendingPacketsOutOfRange)
	{
		auto too_many = Save();
		auto past_the_end = too_many;
		Patch(too_many, CountAt, MTGS::RingBufferSize);
		Patch(past_the_end, PathAt + PathOffsetOf(&Path1().gsPack.offset), 16);

		for (auto* block : {&too_many, &past_the_end})
		{
			GifBlockState loader(*block, false);
			EXPECT_FALSE(loader.FreezeGif());
			EXPECT_EQ(Path1().mtvu.fakePackets, 0u);
			EXPECT_EQ(Path1().GetPendingGSPackets(), 0u);
			EXPECT_FALSE(vu1Thread.semaXGkick.TryWait());
		}
	}

	TEST_F(MtvuPendingPackets, GifUnitSendsThemWithTheVu1ThreadOff)
	{
		KickWhileGifIsBusy(Program(64, 1));
		KickWhileGifIsBusy(Program(96, 2));
		auto block = Save();
		ForgetPackets();
		ResetGif();
		EmuConfig.Speedhacks.vuThread = false;

		Load(block);
		GifComesFreeAndWait("GifUnitSendsThemWithTheVu1ThreadOff");
	}

	// With the thread switched off, VU1 can have kicked more before the GIF came free, and the GIF unit can be part
	// way through it.
	TEST_F(MtvuPendingPackets, SaveKeepsWhatLiesBehindThePendingPackets)
	{
		const auto first = Program(64, 1), second = Program(96, 2), third = Program(80, 3);
		KickWhileGifIsBusy(first);
		KickWhileGifIsBusy(second);
		EmuConfig.Speedhacks.vuThread = false;
		Path1().CopyGSPacketData(const_cast<u8*>(third.data()), static_cast<u32>(third.size()));
		Path1().curOffset += 32;
		Path1().gsPack.size += 32;
		auto block = Save();
		ForgetPackets();
		ResetGif();
		std::memset(Path1().buffer, 0, Path1().buffSize);

		Load(block);
		EXPECT_EQ(QueuedBytes(), Joined(first, second));
		EXPECT_EQ(Path1().gsPack.offset, first.size() + second.size());
		EXPECT_EQ(Path1().gsPack.size, 32u);
		EXPECT_EQ(Path1().curOffset, Path1().gsPack.offset + 32);
		ASSERT_EQ(Path1().curSize, Path1().gsPack.offset + third.size());
		EXPECT_EQ(std::memcmp(Path1().buffer + Path1().gsPack.offset, third.data(), third.size()), 0);
	}

	TEST_F(MtvuPendingPackets, LoadDropsThoseOfTheVmItReplaces)
	{
		auto block = Save();
		KickWhileGifIsBusy(Program(64, 1));

		Load(block);
		EXPECT_EQ(Path1().mtvu.fakePackets, 0u);
		EXPECT_EQ(Path1().GetPendingGSPackets(), 0u);
		EXPECT_FALSE(vu1Thread.semaXGkick.TryWait());
	}

	TEST_F(MtvuPendingPackets, ResetDropsThem)
	{
		KickWhileGifIsBusy(Program(64, 1));
		ResetGif();
		EXPECT_EQ(Path1().GetPendingGSPackets(), 0u);
		EXPECT_FALSE(vu1Thread.semaXGkick.TryWait());
	}
	// VU1 goes onto its thread while path 1 still holds what it kicked without it.
	class MtvuSwitchedOn : public MtvuPendingPackets
	{
	protected:
		void SetUp() override
		{
			MtvuPendingPackets::SetUp();
			m_xgkickenable = VU1.xgkickenable;
			m_vpu_stat = VU0.VI[REG_VPU_STAT].UL;
			VU1.xgkickenable = false;
			VU0.VI[REG_VPU_STAT].UL = 0;
			vu1Thread.Open();
			EmuConfig.Speedhacks.vuThread = false;
		}

		void TearDown() override
		{
			vu1Thread.WaitVU();
			vu1Thread.Close();
			vu1Thread.Reset();
			VU1.xgkickenable = m_xgkickenable;
			VU0.VI[REG_VPU_STAT].UL = m_vpu_stat;
			MtvuPendingPackets::TearDown();
		}

		static void Kick(const u8* data, size_t size)
		{
			gifUnit.TransferGSPacketData(GIF_TRANS_XGKICK, const_cast<u8*>(data), static_cast<u32>(size));
		}

		static void Kick(const std::vector<u8>& packet) { Kick(packet.data(), packet.size()); }

		// The settings change in a running VM.
		static void SwitchOn()
		{
			EmuConfig.Speedhacks.vuThread = true;
			vif1MtvuChanged(false);
			vu1Thread.WaitVU();
		}

		// What a program on the thread does with the GIF unit: the EE counts it, and the thread kicks and ends it.
		static void RunOnTheThread(const u8* data, size_t size)
		{
			Kick(data, size);
			Path1().FinishGSPacketMTVU();
			vu1Thread.semaXGkick.Post();
			gifUnit.TransferGSPacketData(GIF_TRANS_MTVU, nullptr, 0);
		}

		// An A+D packet whose last register write is LABEL.
		static std::vector<u8> LabelPacket()
		{
			std::vector<u8> packet(5 * 16, 0);
			const u64 tag = 4 | (1ull << 15) | (1ull << 60); // NLOOP 4, EOP, NREG = 1, FLG = PACKED
			const u64 regs = 0xE; // A+D
			std::memcpy(&packet[0], &tag, sizeof(tag));
			std::memcpy(&packet[8], &regs, sizeof(regs));
			for (u32 qword = 1; qword <= 4; qword++)
			{
				const u64 value = qword;
				const u64 address = (qword == 4) ? 0x62 : 0x7F; // LABEL, or no register
				std::memcpy(&packet[qword * 16], &value, sizeof(value));
				std::memcpy(&packet[qword * 16 + 8], &address, sizeof(address));
			}
			return packet;
		}

		bool m_xgkickenable = false;
		u32 m_vpu_stat = 0;
	};

	TEST_F(MtvuSwitchedOn, APacketThatWaitedIsSentAheadOfTheNextProgram)
	{
		const auto waiting = Program(64, 1), next = Program(96, 2);
		gifUnit.stat.APATH = 3;
		Kick(waiting);
		SwitchOn();
		EXPECT_FALSE(Path1().isDone());
		RunOnTheThread(next.data(), next.size());
		EXPECT_EQ(QueuedBytes(), Joined(waiting, next));
		GifComesFreeAndWait("APacketThatWaitedIsSentAheadOfTheNextProgram");
	}

	TEST_F(MtvuSwitchedOn, EveryPacketThatWaitedIsTaken)
	{
		const auto first = Program(64, 1), second = Program(96, 2);
		gifUnit.stat.APATH = 3;
		Kick(first);
		Kick(second);
		SwitchOn();
		EXPECT_EQ(QueuedBytes(), Joined(first, second));
		GifComesFreeAndWait("EveryPacketThatWaitedIsTaken");
	}

	// VU1 is part way through a kick: path 1 holds the GIF and the front of the packet.
	TEST_F(MtvuSwitchedOn, TheRestOfAKickFollowsItsFront)
	{
		const auto packet = LabelPacket();
		VU1.xgkickenable = true;
		Kick(packet.data(), 48);
		ASSERT_EQ(gifUnit.stat.APATH, 1u);
		SwitchOn();
		EXPECT_EQ(gifUnit.stat.APATH, 0u);
		gifUnit.stat.APATH = 3; // another path takes the GIF before VU1 goes on
		RunOnTheThread(packet.data() + 48, packet.size() - 48);
		EXPECT_EQ(QueuedBytes(), packet);
		EXPECT_TRUE(vu1Thread.mtvuInterrupts.load() & VU_Thread::InterruptFlagLabel);
		GifComesFreeAndWait("TheRestOfAKickFollowsItsFront");
	}

	TEST_F(MtvuSwitchedOn, PacketsThatWaitedGoWithTheKickCutOffBehindThem)
	{
		const auto waiting = Program(64, 1), packet = LabelPacket();
		gifUnit.stat.APATH = 3;
		Kick(waiting);
		VU1.xgkickenable = true;
		Kick(packet.data(), 48);
		SwitchOn();
		RunOnTheThread(packet.data() + 48, packet.size() - 48);
		EXPECT_EQ(QueuedBytes(), Joined(waiting, packet));
		GifComesFreeAndWait("PacketsThatWaitedGoWithTheKickCutOffBehindThem");
	}

	TEST_F(MtvuSwitchedOn, AnEmptyPathQueuesNothing)
	{
		SwitchOn();
		EXPECT_EQ(Path1().mtvu.fakePackets, 0u);
		EXPECT_TRUE(QueuedBytes().empty());
		EXPECT_FALSE(vu1Thread.semaXGkick.TryWait());
		EXPECT_TRUE(Path1().isDone());
	}

	TEST_F(MtvuSwitchedOn, APacketThatWaitedIsInAStateSavedAfterTheSwitch)
	{
		const auto waiting = Program(64, 1);
		gifUnit.stat.APATH = 3;
		Kick(waiting);
		SwitchOn();
		auto block = Save();
		ResetGif();

		Load(block);
		vu1StateLoaded();
		EXPECT_EQ(Path1().mtvu.fakePackets, 1u);
		EXPECT_EQ(QueuedBytes(), waiting);
		GifComesFreeAndWait("APacketThatWaitedIsInAStateSavedAfterTheSwitch");
	}

	TEST_F(MtvuSwitchedOn, ProgramsReachTheGsThreadAfterAKickThatStoppedPartWay)
	{
		const auto packet = LabelPacket();
		VU1.xgkickenable = true;
		Kick(packet.data(), 48);
		SwitchOn();
		RunWithDeadline("ProgramsReachTheGsThreadAfterAKickThatStoppedPartWay", std::chrono::seconds(20), [&]() {
			RunOnTheThread(packet.data() + 48, packet.size() - 48);
			MTGS::WaitGS(false);
		});
		EXPECT_EQ(Path1().GetPendingGSPackets(), 0u);
		EXPECT_EQ(Path1().readAmount.load(), 0);
	}

	TEST_F(MtvuSwitchedOn, LoadOfAStateSavedWithTheThreadOffSendsWhatWaited)
	{
		const auto waiting = Program(64, 1);
		gifUnit.stat.APATH = 3;
		Kick(waiting);
		auto block = Save();
		ResetGif();
		EmuConfig.Speedhacks.vuThread = true;

		Load(block);
		vu1StateLoaded();
		EXPECT_EQ(Path1().mtvu.fakePackets, 1u);
		EXPECT_EQ(QueuedBytes(), waiting);
		GifComesFreeAndWait("LoadOfAStateSavedWithTheThreadOffSendsWhatWaited");
	}

	TEST_F(MtvuSwitchedOn, LoadOfAStateSavedPartWayThroughAKickKeepsTheFront)
	{
		const auto packet = LabelPacket();
		VU1.xgkickenable = true;
		Kick(packet.data(), 48);
		auto block = Save();
		ResetGif();
		EmuConfig.Speedhacks.vuThread = true;

		Load(block);
		vu1StateLoaded();
		gifUnit.stat.APATH = 3;
		RunOnTheThread(packet.data() + 48, packet.size() - 48);
		EXPECT_EQ(QueuedBytes(), packet);
		GifComesFreeAndWait("LoadOfAStateSavedPartWayThroughAKickKeepsTheFront");
	}

} // namespace
