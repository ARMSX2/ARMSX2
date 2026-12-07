// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Colour and depth at one address. When FRAME.FBP equals ZBUF.ZBP and no depth target exists yet,
// Draw() leaves the depth target unset on its first lookup and makes it after the colour target,
// from that target. A draw that tests depth against a Z32 buffer there must reach the device
// with its depth test, on a renderer that has no targets at all.

#include "gs_hw_draw_harness.h"

using namespace GSHWDrawHarness;

namespace
{
	class GSFrameDepthSameAddress : public Fixture
	{
	protected:
		/// An untextured triangle into a C32 frame at block 0 with a Z32 depth buffer at block 0,
		/// depth test GEQUAL. `zmsk` masks depth writes; `fbmsk` masks frame bits.
		void Draw(bool zmsk, u32 fbmsk, u32 z0, u32 z1, u32 z2)
		{
			Packet p;
			Environment(p, 0, PSMCT32);
			GIFReg r = {};
			r.U64 = 0;
			r.FRAME.FBP = 0;
			r.FRAME.FBW = 10;
			r.FRAME.PSM = PSMCT32;
			r.FRAME.FBMSK = fbmsk;
			p.Reg(GIF_A_D_REG_FRAME_1, r);
			r.U64 = 0;
			r.ZBUF.ZBP = 0;
			r.ZBUF.PSM = PSMZ32;
			r.ZBUF.ZMSK = zmsk;
			p.Reg(GIF_A_D_REG_ZBUF_1, r);
			r.U64 = 0;
			r.TEST.ZTE = 1;
			r.TEST.ZTST = ZTST_GEQUAL;
			p.Reg(GIF_A_D_REG_TEST_1, r);
			p.Vertex(10 * 16, 16 * 16, z0, 0, 0);
			p.Vertex(200 * 16, 20 * 16, z1, 0, 0);
			p.Vertex(30 * 16, 180 * 16, z2, 0, 0);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_TRIANGLELIST;
			p.Send(*m_gs, prim);
		}
	};
} // namespace

// Depth writes masked: the draw only reads depth, which here is the colour buffer's own bits.
TEST_F(GSFrameDepthSameAddress, MaskedDepthTestWithNoTargets)
{
	BringUp();
	Draw(true, 0, 0x40000000, 0x50000000, 0x60000000);
	EXPECT_EQ(m_device->m_draws, 1u);
	EXPECT_EQ(m_device->m_depth.zwe, 0u);
	EXPECT_EQ(m_device->m_depth.ztst, static_cast<u8>(ZTST_GEQUAL));
}

// Depth writes on with every vertex at one depth, and part of the frame masked so the depth is
// not taken to be written through the colour target.
TEST_F(GSFrameDepthSameAddress, ConstantDepthGequalWithNoTargets)
{
	BringUp();
	Draw(false, 0xFF000000, 0x40000000, 0x40000000, 0x40000000);
	EXPECT_EQ(m_device->m_draws, 1u);
	EXPECT_EQ(m_device->m_depth.ztst, static_cast<u8>(ZTST_GEQUAL));
}
