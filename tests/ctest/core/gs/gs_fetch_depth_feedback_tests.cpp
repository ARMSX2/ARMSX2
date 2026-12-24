// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Metal on iOS has framebuffer fetch but no texture barriers. An accurate alpha test that keeps the
// colour of a failing pixel reads the depth it writes, which fetch serves as well as a barrier does.
// Without it the draw is split by passing and failing pixels, and overlapping primitives blend in
// the wrong order (the UI of Minna no Golf 4).

#include "gs_hw_draw_harness.h"

using namespace GSHWDrawHarness;

namespace
{
	class GSFetchDepthFeedback : public Fixture
	{
	protected:
		/// Blended triangles on top of each other at different depths, alpha test GEQUAL 0x80 with FB_ONLY.
		void DrawOn(bool framebuffer_fetch, bool accurate_alpha_test)
		{
			GSConfig.AccurateBlendingUnit = AccBlendLevel::Basic;
			GSConfig.HWAccurateAlphaTest = accurate_alpha_test;
			BringUp();
			GSDevice::FeatureSupport& f = m_device->MutableFeatures();
			f.texture_barrier = false;
			f.multidraw_fb_copy = false;
			f.framebuffer_fetch = framebuffer_fetch;
			f.framebuffer_fetch_orders_overlap = framebuffer_fetch;
			f.dual_source_blend = true;

			Packet p;
			Environment(p, 0x40, PSMCT32);
			GIFReg r = {};
			r.ZBUF.ZBP = 0x100;
			r.ZBUF.PSM = PSMZ32;
			p.Reg(GIF_A_D_REG_ZBUF_1, r);
			r.U64 = 0;
			r.TEST.ATE = 1;
			r.TEST.ATST = ATST_GEQUAL;
			r.TEST.AREF = 0x80;
			r.TEST.AFAIL = AFAIL_FB_ONLY;
			r.TEST.ZTE = 1;
			r.TEST.ZTST = ZTST_GEQUAL;
			p.Reg(GIF_A_D_REG_TEST_1, r);
			r.U64 = 0;
			r.ALPHA.B = 1; // (Cs - Cd) * As + Cd
			r.ALPHA.D = 1;
			p.Reg(GIF_A_D_REG_ALPHA_1, r);
			for (int i = 0; i < 12; i++)
				p.VertexRGBA((i % 3 == 1) ? 64 * 16 : 0, (i % 3 == 2) ? 64 * 16 : 0, 1 + i, 0, 0, 0x40, 0x60, 0x20, (i & 1) ? 0x80 : 0x20);

			GIFRegPRIM prim = {};
			prim.PRIM = GS_TRIANGLELIST;
			prim.IIP = 1;
			prim.ABE = 1;
			p.Send(*m_gs, prim);
			ASSERT_EQ(m_device->m_draws, 1u);
		}
	};
} // namespace

TEST_F(GSFetchDepthFeedback, FetchWithoutBarriersReadsDepthInOnePass)
{
	DrawOn(true, true);
	EXPECT_EQ(m_device->m_alpha_test, GSHWDrawConfig::AlphaTestMode::FEEDBACK);
	EXPECT_TRUE(m_device->m_ps.IsFeedbackLoopDepth());
	// Depth is a second colour attachment there, which the blend unit's second source cannot be used with.
	EXPECT_FALSE(m_device->m_blend.enable);
	// Fetch orders the read, so no barrier reaches the backend.
	EXPECT_FALSE(m_device->m_require_one_barrier);
	EXPECT_FALSE(m_device->m_require_full_barrier);
}

TEST_F(GSFetchDepthFeedback, OthersKeepTwoPasses)
{
	DrawOn(false, true); // nothing can read the depth
	EXPECT_EQ(m_device->m_alpha_test, GSHWDrawConfig::AlphaTestMode::PASS_THEN_FAIL);
	EXPECT_FALSE(m_device->m_ps.IsFeedbackLoopDepth());
}

TEST_F(GSFetchDepthFeedback, OnlyWhereTheAccurateTestIsOn)
{
	DrawOn(true, false);
	EXPECT_EQ(m_device->m_alpha_test, GSHWDrawConfig::AlphaTestMode::PASS_THEN_FAIL);
	EXPECT_FALSE(m_device->m_ps.IsFeedbackLoopDepth());
}
