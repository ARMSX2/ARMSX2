// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Two kinds of guest memory move are done on the GPU ahead of the general road: a 16-bit move by 8 pixels inside a 32-bit
// target, which copies one pair of its channels onto the other, and a move of whole pages between targets one page wide.
// These tests check that the right channels are copied, and that nothing goes on using the pixels from before the move.

#include "gs_hw_draw_harness.h"

#include "GS/Renderers/HW/GSTextureCache.h"

using namespace GSHWDrawHarness;

namespace
{
	constexpr u32 kSrcBP = 0x1000;
	constexpr u32 kDstBP = 0x2000;
	constexpr u32 kFrameBP = 0x3000;
	constexpr u32 kPattern = 0x5A5A5A5A;

	/// Counts the 8-bit textures made from a target.
	class ConvertDevice final : public CaptureDevice
	{
	public:
		void DoConvertToIndexedTexture(GSTexture* sTex, float sScale, u32 offsetX, u32 offsetY, u32 SBW, u32 SPSM, GSTexture* dTex,
			u32 DBW, u32 DPSM) override
		{
			m_conversions++;
			CaptureDevice::DoConvertToIndexedTexture(sTex, sScale, offsetX, offsetY, SBW, SPSM, dTex, DBW, DPSM);
		}

		u32 m_conversions = 0;
	};

	class GSGPUMove : public Fixture
	{
	protected:
		void SetUp() override
		{
			Fixture::SetUp();
			GSConfig.UpscaleMultiplier = 1.0f;
			GSConfig.HWDownloadMode = GSHardwareDownloadMode::Enabled;
			BringUp();
		}

		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<ConvertDevice>(); }
		ConvertDevice& Device() { return *static_cast<ConvertDevice*>(m_device); }

		/// A sprite over the top left w x h pixels of the 32-bit frame at bp: shaded, or with the 8-bit texture at tbp.
		void DrawSprite(u32 bp, u32 bw, int w, int h, u32 tbp = 0, u32 tbw = 0)
		{
			Packet p;
			Environment(p, bp >> 5, PSMCT32);
			GIFReg r = {};
			r.FRAME.FBP = bp >> 5;
			r.FRAME.FBW = bw;
			r.FRAME.PSM = PSMCT32;
			p.Reg(GIF_A_D_REG_FRAME_1, r);
			if (tbw)
			{
				Texture(p, tbp, PSMT8);
				r.U64 = 0;
				r.TEX0.TBP0 = tbp;
				r.TEX0.TBW = tbw;
				r.TEX0.PSM = PSMT8;
				r.TEX0.TW = r.TEX0.TH = 7;
				r.TEX0.TCC = 1;
				r.TEX0.TFX = TFX_DECAL;
				p.Reg(GIF_A_D_REG_TEX0_1, r);
			}
			p.Vertex(0, 0, 1, 0, 0);
			p.Vertex(w * 16, h * 16, 1, w * 16, h * 16);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.TME = tbw != 0;
			prim.FST = 1;
			p.Send(*m_gs, prim);
		}

		GSTextureCache::Target* TargetAt(u32 bp, u32 bw)
		{
			return g_texture_cache->GetExactTarget(bp, bw, GSTextureCache::RenderTarget, bp);
		}

		/// Draws the first 128x64 texels of the target at bp as an 8-bit texture, and says whether it was made anew.
		bool SampleMakesTexture(u32 bp, u32 bw)
		{
			const u32 before = Device().m_conversions;
			DrawSprite(kFrameBP, 2, 128, 64, bp, bw * 2);
			return Device().m_conversions != before;
		}

		/// Has the game read r of the 32-bit buffer at bp, after its memory was filled with a pattern. The device's
		/// readbacks return 0, so 0 is what the memory holds where the target was read back.
		u32 ReadBack(u32 bp, u32 bw, const GSVector4i& r)
		{
			for (int y = r.y; y < r.w; y++)
				for (int x = r.x; x < r.z; x++)
					m_gs->m_mem.WritePixel32(x, y, kPattern, bp, bw);
			g_texture_cache->InvalidateLocalMem(m_gs->m_mem.GetOffset(bp, bw, PSMCT32), r);
			return m_gs->m_mem.ReadPixel32(r.x, r.y, bp, bw);
		}
	};

	/// Direction of a channel move: x of the source, x of the destination.
	class GSChannelMove : public GSGPUMove, public ::testing::WithParamInterface<GSVector2i>
	{
	protected:
		bool ToRedAndGreen() const { return GetParam().y < GetParam().x; }
		bool Move()
		{
			return g_texture_cache->Move(kDstBP, 10, PSMCT16, GetParam().x, 0, kDstBP, 10, PSMCT16, GetParam().y, 0, 8, 8);
		}
	};

	TEST_P(GSChannelMove, ReadsTheOtherPairOfChannels)
	{
		DrawSprite(kDstBP, 10, 640, 448);
		ASSERT_TRUE(Move());
		EXPECT_TRUE(m_device->m_ps.shuffle);
		EXPECT_EQ(m_device->m_colormask.wrgba, ToRedAndGreen() ? 0x3 : 0xC);
		// Bit 0 is what the shader looks at: it reads blue and alpha with it, and red and green without.
		EXPECT_EQ(m_device->m_ps.process_ba & 1u, ToRedAndGreen() ? 1u : 0u);
	}

	TEST_P(GSChannelMove, TheGameReadsBackTheMovedPixels)
	{
		DrawSprite(kDstBP, 10, 640, 448);
		EXPECT_EQ(ReadBack(kDstBP, 10, GSVector4i(0, 0, 640, 448)), 0u);
		ASSERT_EQ(ReadBack(kDstBP, 10, GSVector4i(0, 0, 8, 8)), kPattern) << "nothing was drawn since, so nothing is read back";
		ASSERT_TRUE(Move());
		EXPECT_TRUE(TargetAt(kDstBP, 10)->m_drawn_since_read.eq(GSVector4i(0, 0, 8, 8)));
		EXPECT_EQ(ReadBack(kDstBP, 10, GSVector4i(0, 0, 8, 8)), 0u);
	}

	TEST_P(GSChannelMove, ATextureMadeFromTheTargetIsMadeAgain)
	{
		DrawSprite(kDstBP, 10, 640, 448);
		ASSERT_TRUE(SampleMakesTexture(kDstBP, 10));
		ASSERT_FALSE(SampleMakesTexture(kDstBP, 10)) << "the texture is not kept, so this tests nothing";
		ASSERT_TRUE(Move());
		EXPECT_TRUE(SampleMakesTexture(kDstBP, 10));
	}

	INSTANTIATE_TEST_SUITE_P(Directions, GSChannelMove, ::testing::Values(GSVector2i(0, 8), GSVector2i(8, 0)),
		[](const auto& info) { return info.param.y < info.param.x ? "BlueAlphaToRedGreen" : "RedGreenToBlueAlpha"; });

	class GSPageMove : public GSGPUMove
	{
	protected:
		/// Two targets of eight pages in a column.
		void DrawColumns()
		{
			DrawSprite(kSrcBP, 1, 64, 256);
			DrawSprite(kDstBP, 1, 64, 256);
		}
		/// Moves the source's first page onto the destination's third.
		static bool Move()
		{
			return g_texture_cache->Move(kSrcBP, 1, PSMCT32, 0, 0, kDstBP, 1, PSMCT32, 0, 64, 64, 32);
		}
	};

	TEST_F(GSPageMove, TheGameReadsBackTheMovedPixels)
	{
		DrawColumns();
		EXPECT_EQ(ReadBack(kDstBP, 1, GSVector4i(0, 0, 64, 256)), 0u);
		ASSERT_EQ(ReadBack(kDstBP, 1, GSVector4i(0, 64, 64, 96)), kPattern) << "nothing was drawn since, so nothing is read back";
		ASSERT_TRUE(Move());
		EXPECT_EQ(ReadBack(kDstBP, 1, GSVector4i(0, 64, 64, 96)), 0u);
		EXPECT_TRUE(TargetAt(kDstBP, 1)->m_drawn_since_read.rempty());
	}

	// A page number is a place in the target, whatever width the move gives.
	TEST_F(GSPageMove, TheMovedPagesOfAWiderTargetAreTheOnesDrawn)
	{
		DrawSprite(kSrcBP, 1, 64, 256);
		DrawSprite(kDstBP, 2, 128, 128);
		GSTextureCache::Target* const dst = TargetAt(kDstBP, 2);
		ASSERT_NE(dst, nullptr);

		// Page 3 is the second of the second row.
		dst->m_drawn_since_read = GSVector4i::zero();
		ASSERT_TRUE(g_texture_cache->Move(kSrcBP, 1, PSMCT32, 0, 0, kDstBP, 1, PSMCT32, 0, 96, 64, 32));
		EXPECT_TRUE(dst->m_drawn_since_read.eq(GSVector4i(64, 32, 128, 64)));

		// Pages 1 to 3 take the end of the first row and all of the second.
		dst->m_drawn_since_read = GSVector4i::zero();
		ASSERT_TRUE(g_texture_cache->Move(kSrcBP, 1, PSMCT32, 0, 0, kDstBP, 1, PSMCT32, 0, 32, 64, 96));
		EXPECT_TRUE(dst->m_drawn_since_read.eq(GSVector4i(0, 0, 128, 64)));
		EXPECT_TRUE(dst->m_valid.eq(GSVector4i(0, 0, 128, 128)));
	}

	TEST_F(GSPageMove, TheMovedPageBecomesValid)
	{
		DrawSprite(kSrcBP, 1, 64, 256);
		DrawSprite(kDstBP, 2, 64, 128);
		GSTextureCache::Target* const dst = TargetAt(kDstBP, 2);
		ASSERT_NE(dst, nullptr);
		dst->ResizeValidity(GSVector4i(0, 0, 64, 128)); // its left column
		ASSERT_EQ(dst->m_unscaled_size.x, 128);
		dst->m_drawn_since_read = GSVector4i::zero();
		ASSERT_TRUE(g_texture_cache->Move(kSrcBP, 1, PSMCT32, 0, 0, kDstBP, 1, PSMCT32, 0, 32, 64, 32));
		EXPECT_TRUE(dst->m_valid.eq(GSVector4i(0, 0, 128, 128)));
		EXPECT_TRUE(dst->m_drawn_since_read.eq(GSVector4i(64, 0, 128, 32)));
	}

	// A target 64 pixels wide in a buffer of 128: its second column of pages is not in the texture.
	TEST_F(GSPageMove, AreasPastTheTargetsEdgeAreNotMarked)
	{
		DrawSprite(kSrcBP, 1, 64, 256);
		DrawSprite(kDstBP, 2, 64, 128);
		GSTextureCache::Target* const dst = TargetAt(kDstBP, 2);
		ASSERT_NE(dst, nullptr);
		dst->ResizeTexture(64, 128);
		const GSVector4i valid = dst->m_valid;
		dst->m_drawn_since_read = GSVector4i::zero();
		ASSERT_TRUE(g_texture_cache->Move(kSrcBP, 1, PSMCT32, 0, 0, kDstBP, 1, PSMCT32, 0, 0, 64, 64));
		EXPECT_TRUE(dst->m_valid.eq(valid));
		EXPECT_TRUE(dst->m_drawn_since_read.eq(GSVector4i(0, 0, 64, 32)));
	}

	TEST_F(GSPageMove, ATextureMadeFromTheTargetIsMadeAgain)
	{
		DrawColumns();
		ASSERT_TRUE(SampleMakesTexture(kDstBP, 1));
		ASSERT_FALSE(SampleMakesTexture(kDstBP, 1)) << "the texture is not kept, so this tests nothing";
		ASSERT_TRUE(Move());
		EXPECT_TRUE(SampleMakesTexture(kDstBP, 1));
	}
} // namespace
