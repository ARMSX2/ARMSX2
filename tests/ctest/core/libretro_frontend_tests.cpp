// SPDX-License-Identifier: GPL-3.0+

#include "../../../pcsx2-libretro/AudioBatch.h"
#include "../../../pcsx2-libretro/FrameTiming.h"
#include <gtest/gtest.h>
#include <vector>

namespace
{
struct StereoSource
{
	std::uint32_t remaining = 4;
	std::uint32_t GetBufferedFramesRelaxed() const { return remaining; }
	std::uint32_t PullFrames(float* out, std::uint32_t limit)
	{
		const auto frames = std::min({remaining, limit, 2u});
		for (std::uint32_t i = 0; i < frames; ++i)
		{
			out[2 * i] = static_cast<float>(5 - remaining + i) / 4;
			out[2 * i + 1] = -out[2 * i];
		}
		remaining -= frames;
		return frames;
	}
};

TEST(LibretroAudioBatch, RetriesUnsentStereoFramesInOrder)
{
	StereoSource stream;
	LibretroCore::AudioBatch batch;
	std::vector<std::int16_t> samples;
	std::size_t capacity = 1;
	const auto submit = [&](const std::int16_t* data, std::size_t frames) {
		const auto accepted = std::min(capacity, frames);
		samples.insert(samples.end(), data, data + accepted * 2);
		capacity -= accepted;
		return accepted;
	};
	batch.Drain(stream, submit);
	EXPECT_EQ(stream.remaining, 2u);
	batch.Drain(stream, submit);
	EXPECT_EQ(stream.remaining, 2u);
	capacity = 3;
	batch.Drain(stream, submit);
	EXPECT_EQ(samples, (std::vector<std::int16_t>{8191, -8191, 16383, -16383, 24575, -24575, 32767, -32767}));
}

TEST(LibretroAudioBatch, ClearsPendingAudioAtSessionBoundary)
{
	StereoSource stream;
	LibretroCore::AudioBatch batch;
	batch.Drain(stream, [](auto*, auto) { return 0u; });
	batch.Clear();
	stream.remaining = 0;
	batch.Drain(stream, [](auto*, auto) { ADD_FAILURE(); return 0u; });
}

TEST(LibretroFrameTiming, EachPalGameAdvertisesItsRate)
{
	LibretroCore::FrameTiming timing;
	unsigned updates = 0;
	for (unsigned game = 0; game < 2; ++game)
	{
		timing = {};
		EXPECT_DOUBLE_EQ(timing.advertised, 59.94);
		for (int frame = 0; frame < 3; ++frame)
			timing.Update(50.0, [&](double fps) { ++updates; return fps == 50.0; });
		EXPECT_DOUBLE_EQ(timing.advertised, 50.0);
	}
	EXPECT_EQ(updates, 2u);
}

TEST(LibretroFrameTiming, RejectedRateIsNotAdvertisedOrRepeatedEveryFrame)
{
	LibretroCore::FrameTiming timing;
	unsigned attempts = 0;
	const auto reject = [&](double) { ++attempts; return false; };
	timing.Update(50.0, reject);
	timing.Update(50.0, reject);
	EXPECT_EQ(attempts, 1u);
	EXPECT_DOUBLE_EQ(timing.advertised, 59.94);
	timing.Update(59.94, reject);
	timing.Update(50.0, [](double) { return true; });
	EXPECT_DOUBLE_EQ(timing.advertised, 50.0);
}
}
