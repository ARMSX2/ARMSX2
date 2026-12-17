// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "gs_hw_draw_harness.h"

using namespace GSHWDrawHarness;

namespace
{
	class GSDepthShuffle : public Fixture
	{
	protected:
		void Draw(float scale, int offset = 0, bool linear = false, bool region = false)
		{
			GSConfig.UpscaleMultiplier = scale;
			BringUp();

			// Write colour and depth, then copy the middle depth byte into alpha
			// through alternating eight-pixel columns of the 16-bit views.
			for (bool copy : {false, true})
			{
				Packet p;
				Environment(p, 8, PSMCT32);
				GIFReg r = {};
				r.FRAME.FBP = 8;
				r.FRAME.FBW = 8;
				r.FRAME.PSM = copy ? PSMCT16 : PSMCT32;
				r.FRAME.FBMSK = copy ? 0x3fff : 0;
				p.Reg(GIF_A_D_REG_FRAME_1, r);
				r.U64 = 0;
				r.ZBUF.ZBP = 120;
				r.ZBUF.PSM = PSMZ24;
				r.ZBUF.ZMSK = copy;
				p.Reg(GIF_A_D_REG_ZBUF_1, r);
				r.U64 = 0;
				r.SCISSOR.SCAX1 = 511;
				r.SCISSOR.SCAY1 = copy ? 895 : 447;
				p.Reg(GIF_A_D_REG_SCISSOR_1, r);

				GIFRegPRIM prim = {};
				prim.PRIM = GS_SPRITE;
				if (copy)
				{
					r.U64 = 0;
					r.TEX0.TBP0 = 120 * 32;
					r.TEX0.TBW = 8;
					r.TEX0.PSM = PSMZ16;
					r.TEX0.TW = r.TEX0.TH = 10;
					r.TEX0.TCC = 1;
					r.TEX0.TFX = TFX_DECAL;
					p.Reg(GIF_A_D_REG_TEX0_1, r);
					r.U64 = 0;
					r.TEX1.MMAG = r.TEX1.MMIN = linear;
					p.Reg(GIF_A_D_REG_TEX1_1, r);
					r.U64 = 0;
					r.CLAMP.WMS = region ? CLAMP_REGION_CLAMP : CLAMP_CLAMP;
					r.CLAMP.MAXU = 255;
					p.Reg(GIF_A_D_REG_CLAMP_1, r);
					prim.TME = prim.FST = 1;
					for (int x = 0; x < 512; x += 16)
					{
						p.Vertex((x + 8) * 16, 0, 0, x * 16 + 8, offset * 16 + 8);
						p.Vertex((x + 16) * 16, 896 * 16 - 9, 0, (x + 8) * 16 + 8, (896 + offset) * 16 - 1);
					}
				}
				else
				{
					p.Vertex(0, 0, 1, 0, 0);
					p.Vertex(512 * 16, 448 * 16, 2, 0, 0);
				}
				p.Send(*m_gs, prim);
			}

			ASSERT_TRUE(m_device->m_ps.shuffle);
			ASSERT_EQ(m_device->m_ps.depth_fmt, 1u);
			ASSERT_EQ(m_device->m_verts.size(), 4u);
		}
	};
} // namespace

TEST_F(GSDepthShuffle, FractionalCopyReadsItsOwnColumn)
{
	ASSERT_NO_FATAL_FAILURE(Draw(1.25f));
	EXPECT_TRUE(m_device->m_ps.depth_at_pixel);
}

TEST_F(GSDepthShuffle, OffsetCopyKeepsItsCoordinates)
{
	ASSERT_NO_FATAL_FAILURE(Draw(1.25f, 8));
	EXPECT_FALSE(m_device->m_ps.depth_at_pixel);
	EXPECT_EQ(m_device->m_verts.front().U, 0);
	EXPECT_EQ(m_device->m_verts.front().V, 4 * 16);
}

TEST_F(GSDepthShuffle, RegionClampKeepsTheSampler)
{
	ASSERT_NO_FATAL_FAILURE(Draw(1.25f, 0, false, true));
	EXPECT_FALSE(m_device->m_ps.depth_at_pixel);
}

TEST_F(GSDepthShuffle, BilinearKeepsItsTexelCenter)
{
	ASSERT_NO_FATAL_FAILURE(Draw(1.25f, 0, true));
	EXPECT_FALSE(m_device->m_ps.depth_at_pixel);
	EXPECT_EQ(m_device->m_verts.front().U, 6);
}

TEST_F(GSDepthShuffle, NativeKeepsTheSampler)
{
	ASSERT_NO_FATAL_FAILURE(Draw(1.0f));
	EXPECT_FALSE(m_device->m_ps.depth_at_pixel);
}
