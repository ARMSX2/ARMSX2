// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The speed is the rate at which the console's fields pass on the CPU thread. The GS thread closes the half-second
// windows, and it gets to a field's packet when it gets to it: a field that sent the GS nothing has its packet sent with
// the next field's, so in a game at 30 pictures a second the packets arrive in pairs, the second a present later than
// the first. Fifteen pairs at a 60.01 Hz field rate last 499.9 ms, so a window that closed on the first or the second
// packet of a pair held 29 or 31 fields, and the speed read 97% and 103% in turn while the game ran evenly at 100%.

#include <gtest/gtest.h>

#include "PerformanceMetrics.h"

#include "common/HostSys.h"
#include "common/Timer.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace
{
	/// Deterministic, so the test does not depend on the standard library's distributions.
	class Jitter
	{
	public:
		/// Uniform in [-half_width, half_width].
		double Next(double half_width)
		{
			m_state = m_state * 6364136223846793005ull + 1442695040888963407ull;
			const double unit = static_cast<double>(m_state >> 11) / static_cast<double>(1ull << 53);
			return (unit * 2.0 - 1.0) * half_width;
		}

	private:
		uint64_t m_state = 1;
	};

	struct Event
	{
		double seconds;
		bool gs_packet; // false: the CPU thread passes a field
	};

	/// Plays the events in time order and returns the speed of each window the GS thread closed, in percent of
	/// `field_seconds`. The first two windows (opened by Clear()) are left out.
	std::vector<double> WindowSpeeds(std::vector<Event> events, double field_seconds)
	{
		std::stable_sort(events.begin(), events.end(), [](const Event& a, const Event& b) { return a.seconds < b.seconds; });

		PerformanceMetrics::Clear();
		const Common::Timer::Value start = Common::Timer::GetCurrentValue();
		const u64 start_ticks = GetCPUTicks();
		const auto at = [start](double seconds) { return start + Common::Timer::ConvertSecondsToValue(seconds); };
		const auto at_ticks = [start_ticks](double seconds) {
			return start_ticks + static_cast<u64>(seconds * static_cast<double>(GetTickFrequency()));
		};

		std::vector<double> speeds;
		PerformanceMetrics::WindowSnapshot snap;
		u32 sequence = PerformanceMetrics::TryGetWindowSnapshot(&snap) ? snap.sequence : 0;
		for (const Event& e : events)
		{
			if (!e.gs_packet)
			{
				PerformanceMetrics::OnFieldPassed(at_ticks(e.seconds));
				continue;
			}
			PerformanceMetrics::Update(false, false, at(e.seconds));
			if (PerformanceMetrics::TryGetWindowSnapshot(&snap) && snap.sequence != sequence)
			{
				sequence = snap.sequence;
				speeds.push_back(static_cast<double>(PerformanceMetrics::GetFPS()) * field_seconds * 100.0);
			}
		}
		speeds.erase(speeds.begin(), speeds.begin() + std::min<size_t>(2, speeds.size()));
		return speeds;
	}

	double ShareWithin(const std::vector<double>& speeds, double expected, double points)
	{
		const auto n = std::count_if(speeds.begin(), speeds.end(), [&](double s) { return std::abs(s - expected) < points; });
		return speeds.empty() ? 0.0 : static_cast<double>(n) / static_cast<double>(speeds.size());
	}

	double Mean(const std::vector<double>& speeds)
	{
		double sum = 0.0;
		for (double s : speeds)
			sum += s;
		return speeds.empty() ? 0.0 : sum / static_cast<double>(speeds.size());
	}

	// The RG 476H's field at the panel lock's rate, 15 pairs in 499.9 ms.
	constexpr double FIELD = 0.016663;
	constexpr int FIELDS = 60 * 60;
	// The limiter wakes within 50 us of the deadline; the GS thread gets to a pair about a millisecond after its second
	// field passes, give or take 0.2 ms, and the second packet of the pair after the first one's present.
	constexpr double WAKE = 0.00005;
	constexpr double GS_LATENCY = 0.001;
	constexpr double GS_JITTER = 0.0002;
	constexpr double PRESENT = 0.0005;
} // namespace

TEST(PerformanceMetricsSpeed, FieldsWhosePacketsArriveInPairsReadAtTheirOwnRate)
{
	Jitter jitter;
	std::vector<Event> events;
	for (int k = 1; k < FIELDS; k++)
	{
		const double passed = k * FIELD + jitter.Next(WAKE);
		events.push_back({passed, false});
		// The odd field drew nothing: its packet goes with the even field's.
		if (k % 2 == 0)
		{
			const double first = passed + GS_LATENCY + jitter.Next(GS_JITTER);
			events.push_back({first, true});
			events.push_back({first + PRESENT, true});
		}
	}

	const std::vector<double> speeds = WindowSpeeds(std::move(events), FIELD);
	ASSERT_GT(speeds.size(), 100u);
	EXPECT_GE(ShareWithin(speeds, 100.0, 0.5), 0.95);
	EXPECT_NEAR(Mean(speeds), 100.0, 0.05);
	const auto [low, high] = std::minmax_element(speeds.begin(), speeds.end());
	EXPECT_GT(*low, 99.5);
	EXPECT_LT(*high, 100.5);
}

// A game at 60 pictures a second sends each field's packet in its own field: the speed is what it was.
TEST(PerformanceMetricsSpeed, OnePacketAFieldReadsTheFieldRate)
{
	Jitter jitter;
	std::vector<Event> events;
	for (int k = 1; k < FIELDS; k++)
	{
		const double passed = k * FIELD + jitter.Next(WAKE);
		events.push_back({passed, false});
		events.push_back({passed + GS_LATENCY + jitter.Next(GS_JITTER), true});
	}

	const std::vector<double> speeds = WindowSpeeds(std::move(events), FIELD);
	ASSERT_GT(speeds.size(), 100u);
	EXPECT_GE(ShareWithin(speeds, 100.0, 0.5), 0.95);
	EXPECT_NEAR(Mean(speeds), 100.0, 0.05);
}

// A game at 80%: its fields pass unevenly, as the EE gets through them, and the GS thread runs a queue's depth behind.
// The windows average to the fields' own rate.
TEST(PerformanceMetricsSpeed, ASlowGameReadsItsOwnRate)
{
	Jitter jitter;
	std::vector<Event> events;
	double passed = 0.0;
	for (int k = 1; k < FIELDS; k++)
	{
		passed += FIELD / 0.8 + jitter.Next(0.004);
		events.push_back({passed, false});
		events.push_back({passed + 2 * FIELD + jitter.Next(0.002), true});
	}
	const double expected = FIELDS > 1 ? 100.0 * FIELD * (FIELDS - 1) / passed : 0.0;

	const std::vector<double> speeds = WindowSpeeds(std::move(events), FIELD);
	ASSERT_GT(speeds.size(), 100u);
	EXPECT_NEAR(Mean(speeds), expected, 0.1);
	EXPECT_NEAR(expected, 80.0, 0.5);
}
