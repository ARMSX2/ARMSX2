// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineImage.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <initializer_list>

namespace
{
	namespace Image = PineImage;

	class PineImageTest : public ::testing::Test
	{
	protected:
		void TearDown() override { Image::Cancel(); }

		static bool Begin(std::initializer_list<u32> shots, u32 bytes = Image::MAX_BYTES)
		{
			return Image::Internal::Begin(std::span(shots.begin(), shots.size()), bytes);
		}

		static Image::Frame Frame(u32 field = 0)
		{
			Image::Frame frame;
			frame.field = field;
			frame.width = 2;
			frame.height = 1;
			frame.src = {0, 0, 2, 1};
			frame.draw = 4321;
			frame.transfer = 1234;
			frame.interlaced = true;
			frame.newPicture = true;
			return frame;
		}

		static bool Read(u32* width, u32* height, std::vector<u32>* pixels)
		{
			*width = 2;
			*height = 1;
			*pixels = {0x44332211, 0x88776655};
			return true;
		}

		static bool UnexpectedRead(u32*, u32*, std::vector<u32>*)
		{
			ADD_FAILURE() << "readback should have been suppressed";
			return false;
		}
	};

	TEST_F(PineImageTest, SelectsFieldsAndRetainsExactRgba)
	{
		ASSERT_TRUE(Begin({0, 2}));
		Image::Field(1, false);
		ASSERT_TRUE(Image::Pending());
		Image::Interlace(3, 0);
		Image::Internal::Capture(Frame(1), true, false, Read);
		EXPECT_FALSE(Image::Pending());
		Image::Internal::Capture(Frame(1), true, false, UnexpectedRead);
		Image::Field(0, false);
		EXPECT_FALSE(Image::Pending());
		Image::Field(1, true);
		Image::Internal::Capture(Frame(1), true, false, Read);
		auto result = Image::End();
		ASSERT_TRUE(result.complete);
		ASSERT_EQ(result.shots.size(), 2u);
		const auto& shot = result.shots.front();
		EXPECT_STREQ(shot.status, "ok");
		EXPECT_EQ(shot.offset, 0u);
		EXPECT_EQ(shot.field, 1u);
		EXPECT_EQ(shot.draw, 4321u);
		EXPECT_EQ(shot.transfer, 1234u);
		EXPECT_EQ(shot.interlaceMode, 3);
		EXPECT_EQ(shot.interlaceField, 0);
		EXPECT_TRUE(shot.newPicture);
		EXPECT_FALSE(shot.deferred);
		EXPECT_EQ(shot.rgba, (std::vector<u8>{0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88}));
		EXPECT_EQ(result.shots.back().offset, 2u);
		EXPECT_TRUE(result.shots.back().deferred);
		EXPECT_EQ(result.shots.back().interlaceMode, -1);
		EXPECT_FALSE(Image::Active());
	}

	TEST_F(PineImageTest, NeverReusesAStaleSurface)
	{
		ASSERT_TRUE(Begin({0, 1, 2, 3, 4}));
		Image::Field(0, false);
		Image::Internal::Capture(Frame(), true, false, Read);
		Image::Field(1, false);
		Image::Internal::Capture(Frame(1), false, false, UnexpectedRead);
		Image::Field(0, false);
		Image::Internal::Capture(Frame(), true, true, UnexpectedRead);
		Image::Field(1, true);
		auto result = Image::End();
		EXPECT_FALSE(result.complete);
		ASSERT_EQ(result.shots.size(), 5u);
		EXPECT_STREQ(result.shots[0].status, "ok");
		EXPECT_STREQ(result.shots[1].status, "empty");
		EXPECT_STREQ(result.shots[2].status, "skipped");
		EXPECT_STREQ(result.shots[3].status, "missing");
		EXPECT_STREQ(result.shots[4].status, "missing");
		EXPECT_EQ(result.shots[4].field, UINT32_MAX);
		for (size_t i = 1; i < result.shots.size(); ++i)
			EXPECT_TRUE(result.shots[i].rgba.empty());
	}

	TEST_F(PineImageTest, RejectsFailedAndInconsistentReadbacks)
	{
		ASSERT_TRUE(Begin({0, 1, 2, 3, 4, 5}));
		Image::Field(0, false);
		Image::Internal::Capture(Frame(), true, false, [](u32*, u32*, auto*) { return false; });
		Image::Field(0, false);
		Image::Internal::Capture(Frame(), true, false, [](u32* w, u32* h, auto* pixels) {
			Read(w, h, pixels);
			*w = 1;
			return true;
		});
		Image::Field(0, false);
		Image::Internal::Capture(Frame(), true, false, [](u32* w, u32* h, auto* pixels) {
			Read(w, h, pixels);
			pixels->pop_back();
			return true;
		});
		Image::Field(0, false);
		Image::Internal::Capture(Frame(1), true, false, UnexpectedRead);
		Image::Field(0, false);
		Image::Reject();
		Image::Internal::Capture(Frame(), true, false, UnexpectedRead);
		Image::Field(0, false);
		auto frame = Frame();
		frame.src[2] = 3;
		Image::Internal::Capture(frame, true, false, UnexpectedRead);
		auto result = Image::End();
		EXPECT_FALSE(result.complete);
		ASSERT_EQ(result.shots.size(), 6u);
		for (const auto& shot : result.shots)
		{
			EXPECT_STREQ(shot.status, "failed");
			EXPECT_TRUE(shot.rgba.empty());
		}
	}

	TEST_F(PineImageTest, EnforcesWholeRunQuotaBeforeReadback)
	{
		ASSERT_TRUE(Begin({0, 1, 2}, 8));
		Image::Field(0, false);
		auto huge = Frame();
		huge.width = huge.height = UINT32_MAX;
		Image::Internal::Capture(huge, true, false, UnexpectedRead);
		Image::Field(0, false);
		Image::Internal::Capture(Frame(), true, false, Read);
		Image::Field(0, false);
		Image::Internal::Capture(Frame(), true, false, UnexpectedRead);
		auto result = Image::End();
		EXPECT_FALSE(result.complete);
		ASSERT_EQ(result.shots.size(), 3u);
		EXPECT_STREQ(result.shots[0].status, "quota");
		EXPECT_STREQ(result.shots[1].status, "ok");
		EXPECT_STREQ(result.shots[2].status, "quota");
	}

	TEST_F(PineImageTest, RejectsInvalidRequestsAndDiscardsLateReadback)
	{
		EXPECT_FALSE(Begin({}));
		EXPECT_FALSE(Begin({0, 0}));
		EXPECT_FALSE(Begin({2, 1}));
		EXPECT_FALSE(Begin({600}));
		EXPECT_FALSE(Begin({0}, 0));
		EXPECT_FALSE(Begin({0}, Image::MAX_BYTES + 1));
		EXPECT_FALSE(Begin({0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16}));
		ASSERT_TRUE(Begin({0}));
		EXPECT_FALSE(Begin({0}));
		Image::Field(0, false);
		Image::Internal::Capture(Frame(), true, false, [](u32* w, u32* h, auto* pixels) {
			Image::Cancel();
			EXPECT_TRUE(Begin({0}));
			Image::Field(1, false);
			return Read(w, h, pixels);
		});
		ASSERT_TRUE(Image::Pending());
		auto result = Image::End();
		ASSERT_EQ(result.shots.size(), 1u);
		EXPECT_EQ(result.shots[0].field, 1u);
		EXPECT_TRUE(result.shots[0].rgba.empty());
		EXPECT_FALSE(result.complete);
	}
}
