// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GS/Renderers/Common/LibretroHandoff.h"

#include <gtest/gtest.h>

#include <atomic>
#include <thread>
#include <vector>

using namespace std::chrono_literals;

namespace
{
	struct TestFrame
	{
		int id = 0;
	};

	constexpr auto NoRelease = [](const TestFrame&) {};

	/// The GS thread of a game that presents every `period`-th vsync and skips the rest.
	std::thread RunGame(LibretroHandoff<TestFrame>& handoff, int vsyncs, int period, std::chrono::microseconds work = 0us)
	{
		return std::thread([&handoff, vsyncs, period, work]() {
			for (int i = 0; i < vsyncs; i++)
			{
				std::this_thread::sleep_for(work);
				const TestFrame frame{i};
				handoff.Arrive((i % period) ? nullptr : &frame, NoRelease);
			}
		});
	}
} // namespace

TEST(LibretroHandoff, EachCallTakesOneVsync)
{
	LibretroHandoff<TestFrame> handoff;
	handoff.SetPacing(true);
	std::thread game = RunGame(handoff, 50, 1, 200us);
	for (int i = 0; i < 50; i++)
	{
		TestFrame frame;
		ASSERT_TRUE(handoff.Take(&frame, 5s));
		EXPECT_EQ(frame.id, i);
	}
	game.join();
}

// A 30 fps game: every second call is a repeat, and it must not wait for the timeout to find that out.
TEST(LibretroHandoff, ASkippedVsyncIsTakenWithoutAFrame)
{
	LibretroHandoff<TestFrame> handoff;
	handoff.SetPacing(true);
	std::thread game = RunGame(handoff, 50, 2);
	const auto start = std::chrono::steady_clock::now();
	for (int i = 0; i < 50; i++)
	{
		TestFrame frame;
		EXPECT_EQ(handoff.Take(&frame, 5s), (i % 2) == 0);
	}
	EXPECT_LT(std::chrono::steady_clock::now() - start, 4s);
	game.join();
}

// The game cannot run ahead: it is at the vsync after the last one taken, skipped ones included.
TEST(LibretroHandoff, TheGameWaitsForTheFrontend)
{
	LibretroHandoff<TestFrame> handoff;
	handoff.SetPacing(true);
	std::atomic_int passed{0};
	std::thread game([&]() {
		for (int i = 0; i < 4; i++)
		{
			handoff.Arrive(nullptr, NoRelease);
			passed++;
		}
	});
	TestFrame frame;
	for (int i = 0; i < 4; i++)
	{
		std::this_thread::sleep_for(20ms);
		EXPECT_EQ(passed.load(), i);
		handoff.Take(&frame, 5s);
	}
	game.join();
}

TEST(LibretroHandoff, ACallGivesUpWhenNoVsyncComes)
{
	LibretroHandoff<TestFrame> handoff;
	handoff.SetPacing(true);
	TestFrame frame;
	EXPECT_FALSE(handoff.Take(&frame, 10ms));
}

TEST(LibretroHandoff, PacingOffLetsBothSidesGo)
{
	LibretroHandoff<TestFrame> handoff;
	handoff.SetPacing(true);
	std::thread game = RunGame(handoff, 10, 1);
	std::this_thread::sleep_for(10ms);
	handoff.SetPacing(false);
	game.join();

	// The last frame is still there, and then nothing is, without a wait.
	TestFrame frame;
	EXPECT_TRUE(handoff.Take(&frame, 5s));
	EXPECT_EQ(frame.id, 9);
	const auto start = std::chrono::steady_clock::now();
	EXPECT_FALSE(handoff.Take(&frame, 5s));
	EXPECT_LT(std::chrono::steady_clock::now() - start, 1s);
}

TEST(LibretroHandoff, AFrameNobodyTookIsReleasedOnce)
{
	LibretroHandoff<TestFrame> handoff;
	std::vector<int> released;
	const auto release = [&released](const TestFrame& frame) { released.push_back(frame.id); };
	TestFrame frame{1};
	handoff.Arrive(&frame, release);
	handoff.Arrive(nullptr, release);
	EXPECT_TRUE(released.empty());
	frame.id = 2;
	handoff.Arrive(&frame, release);
	TestFrame out;
	EXPECT_TRUE(handoff.Take(&out, 0ms));
	EXPECT_EQ(out.id, 2);
	frame.id = 3;
	handoff.Arrive(&frame, release);
	EXPECT_EQ(released, std::vector<int>{1});
}
