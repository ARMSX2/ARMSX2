// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Compare direct NV12 conversion with the IPU path used after a reference is materialized.

#include "HLE/Movie.h"
#include "HLE/MovieDecoder.h"
#include "IPU/IPU.h"
#include "IPU/IPU_MultiISA.h"
#include "IPU/yuv2rgb.h"
#include "GS/MultiISA.h"

#include "gtest/gtest.h"

#include <cstring>

#ifdef ARCH_ARM64
#include <arm_neon.h>
#include <deque>
#include <vector>

TEST(IpuMovie, RequiresCompleteLinearNV12)
{
	constexpr size_t bytes = 544 * 448 * 3 / 2;
	EXPECT_TRUE(MovieDecoder::ValidLayout(512, 448, 0, 544, 448, bytes));
	EXPECT_FALSE(MovieDecoder::ValidLayout(512, 448, 0x02000000, 544, 448, bytes));
	EXPECT_FALSE(MovieDecoder::ValidLayout(512, 448, 1, 544, 448, bytes));
	EXPECT_FALSE(MovieDecoder::ValidLayout(512, 448, 0, 511, 448, bytes));
	EXPECT_FALSE(MovieDecoder::ValidLayout(512, 448, 0, 544, 447, bytes));
	EXPECT_FALSE(MovieDecoder::ValidLayout(512, 448, 0, 544, 448, bytes - 1));
	EXPECT_FALSE(MovieDecoder::ValidLayout(512, 448, 0, ~0u, ~0u, bytes));
}

namespace
{
	// Eight pixels, with the arithmetic of yuv2rgb_reference().
	static __fi void EightPixels(uint8x8_t y, int16x8_t r, int16x8_t g, int16x8_t b, u8* out)
	{
		const int16x8_t lum = vreinterpretq_s16_u16(vshrq_n_u16(vmull_u8(vqsub_u8(y, vdup_n_u8(16)), vdup_n_u8(0x95)), 6));
		uint8x8x4_t v;
		v.val[0] = vqrshrun_n_s16(vaddq_s16(lum, r), 1);
		v.val[1] = vqrshrun_n_s16(vaddq_s16(lum, g), 1);
		v.val[2] = vqrshrun_n_s16(vaddq_s16(lum, b), 1);
		v.val[3] = vdup_n_u8(0x80);
		vst4_u8(out, v);
	}

	void MacroblockToRGB(const u8* luma, const u8* chroma, int stride, u8* out)
	{
		for (int y = 0; y < 16; y += 2, luma += 2 * stride, chroma += stride, out += 128)
		{
			const uint8x8x2_t uv = vld2_u8(chroma);
			const int16x8_t cb = vreinterpretq_s16_u16(vsubl_u8(uv.val[0], vdup_n_u8(128)));
			const int16x8_t cr = vreinterpretq_s16_u16(vsubl_u8(uv.val[1], vdup_n_u8(128)));
			const int16x8_t r = vshrq_n_s16(vmulq_n_s16(cr, 0xcc), 6);
			const int16x8_t g = vaddq_s16(vshrq_n_s16(vmulq_n_s16(cr, -0x68), 6), vshrq_n_s16(vmulq_n_s16(cb, -0x32), 6));
			const int16x8_t b = vaddq_s16(vshlq_n_s16(cb, 2), vshrq_n_s16(cb, 5)); // (0x102 * cb) >> 6
			const int16x8x2_t rr = vzipq_s16(r, r), gg = vzipq_s16(g, g), bb = vzipq_s16(b, b);
			for (int line = 0; line < 2; line++)
			{
				const uint8x16_t l = vld1q_u8(luma + line * stride);
				EightPixels(vget_low_u8(l), rr.val[0], gg.val[0], bb.val[0], out + line * 64);
				EightPixels(vget_high_u8(l), rr.val[1], gg.val[1], bb.val[1], out + line * 64 + 32);
			}
		}
	}

} // namespace

TEST(IpuMovie, ConvertsLikeTheIpuForEveryColor)
{
	constexpr int stride = 48;
	alignas(16) u8 luma[16 * stride] = {}, chroma[8 * stride] = {}, got[1024];

	// 64 chroma pairs in a macroblock with four luma values each: 64 rounds see every luma with every pair.
	for (int pairs = 0; pairs < 65536; pairs += 64)
	{
		for (int round = 0; round < 64; round++)
		{
			for (int y = 0; y < 16; y++)
			{
				for (int x = 0; x < 16; x++)
				{
					const u8 v = static_cast<u8>(round * 4 + (y & 1) * 2 + (x & 1));
					luma[y * stride + x] = v;
				}
			}
			for (int i = 0; i < 64; i++)
			{
				const int y = i / 8, x = i % 8;
				const u8 cb = static_cast<u8>((pairs + i) >> 8), cr = static_cast<u8>(pairs + i);
				chroma[y * stride + x * 2] = cb;
				chroma[y * stride + x * 2 + 1] = cr;
			}

			const MovieDecoder::Picture picture = {luma, chroma, stride, 16, 1, nullptr};
			static_assert(sizeof(decoder.mb8) == 384);
			picture.CopyBlock(0, 0, reinterpret_cast<u8*>(&decoder.mb8));
			MULTI_ISA_SELECT(yuv2rgb_reference)();
			MacroblockToRGB(luma, chroma, stride, got);
			ASSERT_EQ(std::memcmp(got, &decoder.rgb32, sizeof(got)), 0) << "chroma pairs from " << pairs << ", luma from " << round * 4;
		}
	}
}

namespace
{
	// The decoder sees complete coded pictures. Each returned luma plane identifies its packet.
	class TestDecoder final : public MovieDecoder
	{
	public:
		int sent = 0, released = 0;
		bool immediate = false;
		bool NeedsLookahead() const override { return !immediate; }
		bool refuse = false, delay = false, corrupt = false, drained = false, release_error = false;
		std::deque<s64> ready;
		u8 y[32 * 32], uv[32 * 16];

		Result Send(const u8*, size_t, s64 id) override
		{
			if (refuse)
				return Result::Error;
			if (immediate)
			{
				sent++;
				ready.push_back(id);
				return Result::Ok;
			}
			if (++sent == 2)
				ready.push_back(id - 1);
			if (sent == 3)
				ready.push_back(id);
			if (sent == 4)
				ready.push_back(id - 2);
			return Result::Ok;
		}

		bool SendEnd() override
		{
			drained = true;
			ready.push_back(sent);
			return true;
		}

		Result Get(Picture* p) override
		{
			if (ready.empty() || delay)
				return Result::Again;
			const s64 id = ready.front();
			ready.pop_front();
			for (int i = 0; i < 32 * 32; i++)
				y[i] = static_cast<u8>(id * 10 + (i / 512) * 2 + (i % 32) / 16);
			for (int i = 0; i < 32 * 16; i++)
				uv[i] = (i & 1) ? 96 : 64;
			*p = {y, uv, 32, 32, corrupt ? -1 : id, this};
			return Result::Ok;
		}

		bool Release(Picture*) override
		{
			released++;
			return !release_error;
		}
	};

	// Only the start codes and picture metadata are used by the test double.
	std::vector<u8> Pictures()
	{
		std::vector<u8> bytes = {0, 0, 1, 0xb3, 2, 0, 32, 0x14, 1, 2, 3, 4, 0, 0, 1, 0xb5, 0x14, 0x8a, 0, 1, 1, 1};
		for (u8 type : {1, 2, 3, 2})
		{
			bytes.insert(bytes.end(), {0, 0, 1, 0, 0, static_cast<u8>(type << 3), 0xff, 0xff,
										  0, 0, 1, 0xb5, 0x8f, 0xff, 0xf3, 1, 1,
										  0, 0, 1, 1, 5, 6, 0, 0, 1, 2, 7, 8});
		}
		bytes.insert(bytes.end(), {0, 0, 1, 0xb7});
		return bytes;
	}
} // namespace

TEST(IpuMovie, RestoresReferencesInCodingOrder)
{
	TestDecoder decoder;
	const auto bytes = Pictures();
	std::span<const u8> input(bytes);
	u8 out[4 * 384] = {};
	for (int id = 1; id <= 4; id++)
	{
		const size_t n = decoder.Decode(input, 32, 32, out);
		ASSERT_EQ(n, id == 1 ? 51u : 29u);
		EXPECT_EQ(out[0], id * 10);
		EXPECT_EQ(out[384], id * 10 + 2);
		EXPECT_EQ(out[768], id * 10 + 1);
		EXPECT_EQ(out[1152], id * 10 + 3);
		EXPECT_EQ(out[256], 64);
		EXPECT_EQ(out[320], 96);
		input = input.subspan(n);
	}
	EXPECT_TRUE(decoder.drained);
	EXPECT_EQ(decoder.sent, 4);
	EXPECT_EQ(decoder.released, 4);
}

TEST(IpuMovie, RefusalLeavesOutputAndInputAlone)
{
	const auto original = Pictures();
	for (int i = 0; i < 10; i++)
	{
		TestDecoder decoder;
		auto input = original;
		switch (i)
		{
			case 0:
				decoder.refuse = true;
				break;
			case 1:
				decoder.delay = true;
				break;
			case 2:
				decoder.corrupt = true;
				break;
			case 3:
				input.resize(46);
				break;
			case 4:
				input[15] = 0xb2;
				break; // no sequence extension
			case 5:
				input[17] = 0x8c;
				break; // 4:2:2
			case 6:
				input[36] = 0xf1;
				break; // top field
			case 7:
				input[27] = 16;
				break; // predictive without a reference
			case 8:
				input[6] = 48;
				break;
			case 9:
				decoder.release_error = true;
				break;
		}
		const auto before = input;
		std::vector<u8> out(4 * 384, 0x35);
		EXPECT_EQ(decoder.Decode(input, 32, 32, out), 0u) << i;
		EXPECT_EQ(input, before);
		EXPECT_EQ(out, std::vector<u8>(4 * 384, 0x35)) << i;
		if (i == 2 || i == 9)
			EXPECT_EQ(decoder.released, 1);
	}
}

TEST(IpuMovie, StatelessDecoderCanResumeAfterGuestRefill)
{
	TestDecoder hardware;
	hardware.immediate = true;
	const auto bytes = Pictures();
	auto predicted = std::span(bytes).subspan(51);
	u8 out[4 * 384] = {};
	ASSERT_EQ(hardware.Decode(bytes, 32, 32, out), 51u);
	ASSERT_EQ(hardware.Decode(predicted, 32, 32, out), 29u);

	// A skipped B picture leaves both references intact. A skipped P breaks the chain.
	ASSERT_TRUE(hardware.Skip(3));
	EXPECT_FALSE(hardware.MissingReference(2));
	EXPECT_FALSE(hardware.MissingReference(3));
	ASSERT_TRUE(hardware.Skip(2));
	EXPECT_TRUE(hardware.MissingReference(2));
	EXPECT_TRUE(hardware.MissingReference(3));
	EXPECT_EQ(hardware.Decode(predicted, 32, 32, out), 0u);

	// The next I can reuse the current sequence. B still needs a second reference.
	ASSERT_EQ(hardware.Decode(std::span(bytes).subspan(22), 32, 32, out), 29u);
	EXPECT_FALSE(hardware.MissingReference(2));
	EXPECT_TRUE(hardware.MissingReference(3));
	ASSERT_EQ(hardware.Decode(predicted, 32, 32, out), 29u);
	EXPECT_FALSE(hardware.MissingReference(3));
	TestDecoder reordered;
	EXPECT_FALSE(reordered.Skip(3));
}

TEST(IpuMovie, RechecksQueuedDataBeforePublishing)
{
	TestDecoder decoder;
	auto bytes = Pictures();
	std::vector<u8> out(4 * 384);
	ASSERT_EQ(decoder.Decode(bytes, 32, 32, out), 51u);
	const auto first = out;
	bytes[51 + 28] ^= 1;
	EXPECT_EQ(decoder.Decode(std::span(bytes).subspan(51), 32, 32, out), 0u);
	EXPECT_EQ(out, first);
}

TEST(IpuMovie, NoGuestMemoryDoesNotMatchAPictureDecoder)
{
	if (!MovieDecoder::Available())
	{
		EXPECT_FALSE(MovieDecoder::Open(128, 128));
#if defined(__linux__) && !defined(__ANDROID__)
		// No VM is mapped. A probe must not touch code on this host.
		EXPECT_FALSE(MovieHLE::IsPictureDecoder(0x100000));
#endif
	}
}

namespace
{
	struct FlatMovie
	{
		std::vector<u8> bytes;
		std::vector<size_t> sizes, slices;
		FlatMovie()
		{
			// FFmpeg encoded four flat 128x128 pictures with luma 60, 100, 140, 140.
			// In coding order the B picture is third. It uses the first two references.
			auto append = [&](std::initializer_list<u8> header, std::initializer_list<u8> slice) {
				const size_t start = bytes.size();
				slices.push_back(header.size());
				bytes.insert(bytes.end(), header);
				for (u8 row = 1; row <= 8; row++)
				{
					bytes.insert(bytes.end(), {0, 0, 1, row});
					bytes.insert(bytes.end(), slice);
				}
				sizes.push_back(bytes.size() - start);
			};
			append({0, 0, 1, 0xb3, 8, 0, 0x80, 0x15, 0xff, 0xff, 0xe0, 0x18, 0, 0, 1, 0xb5, 0x14, 0x8a, 0, 1, 0, 0, 0, 0, 1, 0xb8, 0, 8, 0, 0x40, 0, 0, 1, 0, 0, 0xf, 0xff, 0xf8, 0, 0, 1, 0xb5, 0x8f, 0xff, 0xf3, 0x41, 0x80},
				{0x13, 0xf9, 0xdd, 0x29, 0x48, 0x8b, 0x94, 0xa5, 0x22, 0x2e, 0x52, 0x94, 0x88, 0xb9, 0x4a, 0x52, 0x22, 0xe5, 0x29, 0x48, 0x8b, 0x94, 0xa5, 0x22, 0x2e, 0x52, 0x94, 0x88, 0xb9, 0x4a, 0x52, 0x22});
			append({0, 0, 1, 0, 0, 0x97, 0xff, 0xfb, 0x80, 0, 0, 1, 0xb5, 0x81, 0x1f, 0xf3, 0x41, 0x80},
				{0x12, 0x3d, 0x94, 0xa5, 0x22, 0x28, 0xe5, 0x29, 0x48, 0x8a, 0x39, 0x4a, 0x52, 0x22, 0x8e, 0x52, 0x94, 0x88, 0xa3, 0x94, 0xa5, 0x22, 0x28, 0xe5, 0x29, 0x48, 0x8a, 0x39, 0x4a, 0x52, 0x22, 0x8e, 0x52, 0x94, 0x88, 0x80});
			append({0, 0, 1, 0, 0, 0x5f, 0xff, 0xfb, 0xb8, 0, 0, 1, 0xb5, 0x81, 0x11, 0x13, 0x41, 0x80},
				{0x1b, 0x78, 0xaf});
			append({0, 0, 1, 0, 0, 0xd7, 0xff, 0xfb, 0x80, 0, 0, 1, 0xb5, 0x81, 0x1f, 0xf3, 0x41, 0x80},
				{0x12, 0x71, 0x1c});
			bytes.insert(bytes.end(), {0, 0, 1, 0xb7});
		}
	};
} // namespace

#if defined(__linux__) && !defined(__ANDROID__)
TEST(IpuMovie, SoftwareDecodesInGuestBlockOrderAndRejectsPartialPictures)
{
	const FlatMovie clip;
	MovieHLE::SliceFrame frame{};
	frame.columns = frame.rows = 8;
	frame.frame_only = true;
	std::fill_n(frame.f_code, 4, 1u);
	constexpr u8 types[] = {1, 2, 3, 2};
	constexpr u8 luma[] = {60, 140, 100, 140};
	std::vector<u8> first, second, pixels(64 * 384);
	size_t pos = 0;
	for (size_t i = 0; i < 4; i++)
	{
		frame.type = types[i];
		frame.forward = i == 3 ? second : first;
		frame.backward = second;
		const auto input = std::span(clip.bytes).subspan(pos + clip.slices[i], clip.sizes[i] - clip.slices[i] + 4);
		std::fill(pixels.begin(), pixels.end(), 0x5a);
		EXPECT_FALSE(MovieHLE::DecodeSlices(frame, input.first(input.size() / 2), pixels));
		EXPECT_EQ(pixels, std::vector<u8>(pixels.size(), 0x5a));
		ASSERT_TRUE(MovieHLE::DecodeSlices(frame, input, pixels)) << i;
		for (size_t j = 0; j < pixels.size(); j++)
			ASSERT_EQ(pixels[j], j % 384 < 256 ? luma[i] : 128) << i << ", " << j;
		if (i == 0)
			first = pixels;
		if (i == 1)
			second = pixels;
		pos += clip.sizes[i];
	}
}
#endif

TEST(IpuMovie, HardwareDecodesReferenceAndBidirectionalPictures)
{
	if (!MovieDecoder::Available())
		GTEST_SKIP() << "No hardware MPEG-2 decoder";

	const FlatMovie clip;
	const auto& bytes = clip.bytes;
	const auto& sizes = clip.sizes;
	auto hardware = MovieDecoder::Open(128, 128);
	ASSERT_TRUE(hardware);
	std::span<const u8> input(bytes);
	constexpr u8 luma[] = {60, 140, 100, 140};
	for (size_t n = 0; n < sizes.size(); n++)
	{
		std::vector<u8> output(64 * 384);
		ASSERT_EQ(hardware->Decode(input, 128, 128, output), sizes[n]) << n;
		for (size_t i = 0; i < output.size(); i++)
			ASSERT_EQ(output[i], i % 384 < 256 ? luma[n] : 128) << "picture " << n << ", byte " << i;
		input = input.subspan(sizes[n]);
	}
}
#endif
