// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "gs_hw_draw_harness.h"
#include "GS/Renderers/HW/GSDepthCopy.h"

using namespace GSHWDrawHarness;

namespace
{
	class GSDepthShuffle : public Fixture
	{
	protected:
		void Draw(float scale, int offset = 0, bool linear = false, bool region = false,
			int height = 896)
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
						p.Vertex((x + 16) * 16, height * 16 - 9, 0, (x + 8) * 16 + 8, (height + offset) * 16 - 1);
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

TEST_F(GSDepthShuffle, OffsetPastBottomKeepsItsCoordinates)
{
	ASSERT_NO_FATAL_FAILURE(Draw(1.25f, 8));
	EXPECT_FALSE(m_device->m_ps.depth_at_pixel);
	EXPECT_EQ(m_device->m_verts.front().U, 0);
	EXPECT_EQ(m_device->m_verts.front().V, 4 * 16);
}

TEST_F(GSDepthShuffle, IdentityQuadClippedByDestination)
{
	ASSERT_NO_FATAL_FAILURE(Draw(1.25f, 0, false, false, 1024));
	EXPECT_TRUE(m_device->m_ps.depth_at_pixel);
	EXPECT_FALSE(m_device->m_ps.region_rect);
}

TEST_F(GSDepthShuffle, TranslatedToLastRow)
{
	ASSERT_NO_FATAL_FAILURE(Draw(1.25f, 8, false, false, 888));
	EXPECT_TRUE(m_device->m_ps.depth_at_pixel);
	EXPECT_TRUE(m_device->m_ps.region_rect);
	EXPECT_EQ(m_device->m_cb_ps.STRange.y, 5);
}

TEST_F(GSDepthShuffle, FractionalDisplacementKeepsTheSampler)
{
	ASSERT_NO_FATAL_FAILURE(Draw(1.75f, 4, false, false, 892));
	EXPECT_FALSE(m_device->m_ps.depth_at_pixel);
}

TEST(GSDepthCopy, TranslatedQuadrants)
{
	const GSVector4 dst(0, 0, 256, 256);
	for (float scale : {1.25f, 1.5f, 1.75f, 2.0f, 3.0f})
	{
		const int side = static_cast<int>(512 * scale);
		for (int x : {0, 256})
			for (int y : {0, 256})
			{
				GSVector4 offset;
				ASSERT_TRUE(GSDepthCopy::GetOffset(dst, dst + GSVector4(x, 0, x, 0),
					GSVector4i(0, y, 512, 512), GSVector2i(side, side), scale, offset));
				EXPECT_EQ(offset.x + side / 2 - 1, (x ? side : side / 2) - 1);
				EXPECT_EQ(offset.y + side / 2 - 1, (y ? side : side / 2) - 1);
			}
	}
}

TEST(GSDepthCopy, RequiresContainedOneToOneMapping)
{
	const GSVector4 uv(0, 0, 256, 256);
	const GSVector4i region(0, 256, 512, 512);
	const GSVector2i size(640, 640);
	GSVector4 offset;
	EXPECT_TRUE(GSDepthCopy::GetOffset(GSVector4(4, 0, 260, 256), uv, region, size, 1.25f, offset));
	EXPECT_EQ(offset.x, -5);
	EXPECT_EQ(offset.y, 320);
	EXPECT_FALSE(GSDepthCopy::GetOffset(GSVector4(0, 0, 255, 256), uv, region, size, 1.25f, offset));
	EXPECT_FALSE(GSDepthCopy::GetOffset(uv, uv, region, GSVector2i(640, 639), 1.25f, offset));
	EXPECT_FALSE(GSDepthCopy::GetOffset(uv, uv, GSVector4i(0, 1, 512, 512), size, 1.25f, offset));
	EXPECT_FALSE(GSDepthCopy::GetOffset(GSVector4(0, 1, 256, 257), uv, GSVector4i(0, 1, 512, 512), size, 1.25f, offset));
	const GSVector4 reversed(256, 0, 0, 256);
	EXPECT_FALSE(GSDepthCopy::GetOffset(reversed, reversed, region, size, 1.25f, offset));
	EXPECT_FALSE(GSDepthCopy::GetOffset(uv, uv, GSVector4i(0, 256, 512, 511), size, 1.25f, offset));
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
