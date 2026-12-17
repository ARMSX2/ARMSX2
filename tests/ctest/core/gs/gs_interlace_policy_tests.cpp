// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Pins the two presentation/interlace policies extracted from GSRenderer so the decisions are
// checkable without a GS device. Ported from sashkinbro/EmuCoreX ("Fix GS interlace and Vulkan
// presentation policies"), which is also where the GT4 fade case below comes from.
//
// Both policies are constexpr and additionally static_assert their key cases at their definition,
// so a regression is a compile error there and a named failure here.

#include "GS/Renderers/Common/GSInterlaceModePolicy.h"
#include "GS/Renderers/Common/GSPresentationPolicy.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>

TEST(GSInterlaceModePolicy, AutomaticFullFrameOutputRemainsPassThrough)
{
	const GSInterlaceModeSelection selection =
		SelectGSInterlaceMode(0, true, false, false, false);
	EXPECT_EQ(selection.field_offset, 0);
	// -1, NOT clamped to FastMAD. This is the progressive case: clamping it here is what makes a
	// deinterlace pass run over progressive output during a video-mode transition.
	EXPECT_EQ(selection.shader_mode, -1);
}

TEST(GSInterlaceModePolicy, AutomaticTemporalSourcesUseFastMAD)
{
	EXPECT_EQ(SelectGSInterlaceMode(0, true, true, false, false).shader_mode, 3);
	EXPECT_EQ(SelectGSInterlaceMode(0, true, false, true, false).shader_mode, 3);
	EXPECT_EQ(SelectGSInterlaceMode(0, true, false, false, true).shader_mode, 3);
}

TEST(GSInterlaceModePolicy, AutomaticMovieInFrameModeUsesCombPass)
{
	// A movie woven into one frame combs where it moves; the comb pass (4) takes it apart.
	EXPECT_EQ(SelectGSInterlaceMode(0, true, false, false, false, false, true).shader_mode, 4);
	EXPECT_EQ(SelectGSInterlaceMode(0, true, false, false, false, true, true).shader_mode, 4);
	// Field mode keeps its own handling, and an explicit mode is never replaced.
	EXPECT_EQ(SelectGSInterlaceMode(0, true, false, true, false, false, true).shader_mode, 3);
	EXPECT_TRUE(SelectGSInterlaceMode(0, true, false, true, false, true, true).present_field_direct);
	EXPECT_EQ(SelectGSInterlaceMode(1, false, false, false, false, false, true).shader_mode, -1);
	EXPECT_EQ(SelectGSInterlaceMode(8, false, false, false, false, false, true).shader_mode, 3);
}

TEST(GSInterlaceModePolicy, ExplicitModesMapToExpectedShadersAndFields)
{
	EXPECT_EQ(SelectGSInterlaceMode(1, false, false, false, false).shader_mode, -1);
	EXPECT_EQ(SelectGSInterlaceMode(2, false, false, false, false).shader_mode, 0);
	EXPECT_EQ(SelectGSInterlaceMode(3, false, false, false, false).field_offset, 1);
	EXPECT_EQ(SelectGSInterlaceMode(4, false, false, false, false).shader_mode, 1);
	EXPECT_EQ(SelectGSInterlaceMode(6, false, false, false, false).shader_mode, 2);
	EXPECT_EQ(SelectGSInterlaceMode(8, false, false, false, false).shader_mode, 3);
}

TEST(GSInterlaceModePolicy, FieldRenderAtIntegerUpscaleIsPresentedDirectly)
{
	// At an integer upscale of 2 or more the field render already holds every display line of the
	// screen at that field's moment, so there is nothing for a weave to reconstruct.
	const GSInterlaceModeSelection selection = SelectGSInterlaceMode(0, true, false, true, false, true);
	EXPECT_EQ(selection.shader_mode, -1);
	EXPECT_TRUE(selection.present_field_direct);
}

TEST(GSInterlaceModePolicy, FieldDirectNeedsAutomaticFieldModeAndNoScanmask)
{
	// 1x and every fractional scale: the caller says the render is not the whole picture.
	EXPECT_FALSE(SelectGSInterlaceMode(0, true, false, true, false, false).present_field_direct);
	EXPECT_EQ(SelectGSInterlaceMode(0, true, false, true, false, false).shader_mode, 3);
	// Frame mode, even where a game moves its framebuffer per field.
	EXPECT_FALSE(SelectGSInterlaceMode(0, true, true, false, false, true).present_field_direct);
	EXPECT_EQ(SelectGSInterlaceMode(0, true, true, false, false, true).shader_mode, 3);
	// SCANMSK keeps its pass.
	EXPECT_FALSE(SelectGSInterlaceMode(0, true, false, true, true, true).present_field_direct);
	// Every explicitly chosen mode is left exactly as it was.
	for (int mode = 1; mode < 10; mode++)
		EXPECT_FALSE(SelectGSInterlaceMode(mode, false, false, true, false, true).present_field_direct);
}

TEST(GSPresentationPolicy, SkipsOnlyBlankFramesBeforeFirstOutput)
{
	EXPECT_TRUE(ShouldSkipAndroidBlankFrame(true, false, true, 1));
	EXPECT_FALSE(ShouldSkipAndroidBlankFrame(true, true, true, 1));
	EXPECT_FALSE(ShouldSkipAndroidBlankFrame(false, false, true, 0));
	EXPECT_FALSE(ShouldSkipAndroidBlankFrame(false, true, true, 0));
}

TEST(GSPresentationPolicy, PreservesExistingOpenGLBlankSuppression)
{
	EXPECT_TRUE(ShouldSkipAndroidBlankFrame(true, false, false, 1));
	EXPECT_TRUE(ShouldSkipAndroidBlankFrame(true, true, false, 1));
	EXPECT_FALSE(ShouldSkipAndroidBlankFrame(true, true, false, 2));
	EXPECT_FALSE(ShouldSkipAndroidBlankFrame(false, true, false, 0));
}

TEST(GSPresentationPolicy, KeepsAlternatingMidGameFadeFramesOnSubmissionPath)
{
	// GT4 result transitions can alternate between output and blank frames while remaining in
	// SDTV 480p. Only the leading startup blank may bypass presentation.
	constexpr std::array<bool, 6> blank_frames = {true, false, true, false, true, false};
	bool has_current_output = false;
	std::array<bool, blank_frames.size()> skipped = {};

	for (size_t i = 0; i < blank_frames.size(); i++)
	{
		skipped[i] = ShouldSkipAndroidBlankFrame(
			blank_frames[i], has_current_output, true, blank_frames[i] ? 1 : 0);
		if (!blank_frames[i])
			has_current_output = true;
	}

	EXPECT_EQ(skipped, (std::array<bool, 6>{true, false, false, false, false, false}));
}

// The undrawn band the shifted field leaves. The deinterlace shaders read row `end` for every row
// in [first, end).

TEST(GSFieldPadRows, ADisplayAtTheTopPadsItsFirstRows)
{
	// 2x, the display rect at merge row 0, shifted by one native line.
	const GSFieldPadRows pad = GSComputeFieldPadRows(0.0f, 2.0f);
	EXPECT_EQ(pad.first, 0.0f);
	EXPECT_EQ(pad.end, 2.0f);
}

TEST(GSFieldPadRows, ADisplayLowerDownPadsItsOwnFirstRows)
{
	// 2x, the display rect starting at merge row 40: rows 40 and 41 are the hole.
	const GSFieldPadRows pad = GSComputeFieldPadRows(40.0f, 42.0f);
	EXPECT_EQ(pad.first, 40.0f);
	EXPECT_EQ(pad.end, 42.0f);
}

TEST(GSFieldPadRows, AFractionalScaleCountsWholeRows)
{
	// 1.5x, rect at 30, shifted 1.5 rows: row 30 is the hole, row 31 is drawn.
	const GSFieldPadRows pad = GSComputeFieldPadRows(30.0f, 31.5f);
	EXPECT_EQ(pad.first, 30.0f);
	EXPECT_EQ(pad.end, 31.0f);
}

TEST(GSFieldPadRows, NoShiftNoPad)
{
	const GSFieldPadRows pad = GSComputeFieldPadRows(40.0f, 40.0f);
	EXPECT_EQ(pad.first, pad.end);
}

namespace
{
	constexpr u64 TICKS_PER_SECOND = 1000000;

	/// Frames presented out of `count` that come at `fps`, every third one early and the one after it late by `jitter` ticks.
	u32 CountPresented(GSPresentCap& cap, double fps, u32 cap_fps, u32 count, int jitter)
	{
		u32 presented = 0;
		for (u32 i = 0; i < count; i++)
		{
			const int offset = (i % 3 == 1) ? -jitter : (i % 3 == 2) ? jitter : 0;
			const u64 now = TICKS_PER_SECOND + static_cast<u64>(i * TICKS_PER_SECOND / fps) + offset;
			presented += cap.ShouldPresent(now, TICKS_PER_SECOND / cap_fps);
		}
		return presented;
	}
} // namespace

TEST(GSPresentCap, AGameAtTheRateOfTheCapLosesNoFrame)
{
	for (const int jitter : {0, 200, 1000, 4000})
	{
		GSPresentCap cap;
		EXPECT_EQ(CountPresented(cap, 29.97, 30, 3000, jitter), 3000u) << jitter;
	}
}

TEST(GSPresentCap, HoldsTheAverageRateBelowTheRateOfTheGame)
{
	for (const u32 cap_fps : {15u, 20u, 30u, 47u, 55u})
	{
		for (const int jitter : {0, 200, 1000})
		{
			GSPresentCap cap;
			const double seconds = 6000 / 59.94;
			EXPECT_NEAR(CountPresented(cap, 59.94, cap_fps, 6000, jitter) / seconds, cap_fps, cap_fps * 0.01) << cap_fps << " " << jitter;
		}
	}
}

TEST(GSPresentCap, AHitchIsNotFollowedByABurst)
{
	constexpr u64 interval = TICKS_PER_SECOND / 30;
	GSPresentCap cap;
	EXPECT_TRUE(cap.ShouldPresent(1000000, interval));
	EXPECT_TRUE(cap.ShouldPresent(1500000, interval));
	EXPECT_FALSE(cap.ShouldPresent(1516683, interval));
	EXPECT_TRUE(cap.ShouldPresent(1533366, interval));
	EXPECT_FALSE(cap.ShouldPresent(1550049, interval));
}
