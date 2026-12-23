// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Two kinds of guest memory move are done on the GPU ahead of the general road: a 16-bit move by 8 pixels inside a 32-bit
// target, which copies one pair of its channels onto the other, and a move of whole pages between targets one page wide.
// These tests check that the right channels are copied, and that nothing goes on using the pixels from before the move.

#include "gs_hw_draw_harness.h"

#include "GS/Renderers/HW/GSTextureCache.h"

#include <algorithm>

using namespace GSHWDrawHarness;

namespace
{
	constexpr u32 kSrcBP = 0x1000;
	constexpr u32 kDstBP = 0x2000;
	constexpr u32 kFrameBP = 0x3000;
	constexpr u32 kPattern = 0x5A5A5A5A;

	/// Counts the 8-bit textures made from a target, and keeps the copies and draws in the order they came.
	class ConvertDevice final : public CaptureDevice
	{
	public:
		struct Step
		{
			enum Kind
			{
				Pages, ///< from one target to another
				Upload, ///< of local memory into a target
				AlphaHalved,
				Draw,
			} kind;
			const GSTexture* dst;
			GSVector4 rect; ///< in dst, for the first two
			u32 channels; ///< written, for the first two
		};
		std::vector<Step> steps;

		void DoRenderHW(GSHWDrawConfig& config) override
		{
			steps.push_back({Step::Draw, config.rt});
			CaptureDevice::DoRenderHW(config);
		}

		void DoDrawMultiStretchRects(const MultiStretchRect* rects, u32 count, GSTexture* dst, ShaderConvertSelector shader) override
		{
			for (u32 i = 0; i < count; i++)
				steps.push_back({rects[i].src->IsRenderTarget() ? Step::Pages : Step::Upload, dst, rects[i].dst_rect, rects[i].wmask.wrgba});
		}

		using CaptureDevice::DoStretchRect;
		void DoStretchRect(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect,
			ShaderConvertSelector shader, Filter filter) override
		{
			if (shader.Shader() == ShaderConvert::RTA_DECORRECTION)
				steps.push_back({Step::AlphaHalved, dTex});
			CaptureDevice::DoStretchRect(sTex, sRect, dTex, dRect, shader, filter);
		}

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
		void DrawSprite(u32 bp, u32 bw, int w, int h, u32 tbp = 0, u32 tbw = 0, u32 fbmsk = 0, u32 psm = PSMCT32)
		{
			Packet p;
			Environment(p, bp >> 5, PSMCT32);
			GIFReg r = {};
			r.FRAME.FBP = bp >> 5;
			r.FRAME.FBW = bw;
			r.FRAME.PSM = psm;
			r.FRAME.FBMSK = fbmsk;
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

		/// The same, shaded, which leaves the channels of fbmsk in local memory.
		void DrawMaskedSprite(u32 bp, u32 bw, int w, int h, u32 fbmsk) { DrawSprite(bp, bw, w, h, 0, 0, fbmsk); }

		void FillMemory(u32 bp, u32 bw, int w, int h, u32 value)
		{
			for (int y = 0; y < h; y++)
				for (int x = 0; x < w; x++)
					m_gs->m_mem.WritePixel32(x, y, value, bp, bw);
		}

		/// Gives the target an alpha range, as draws of several colours would.
		static void SetAlpha(GSTextureCache::Target* t, int min, int max, bool range, bool doubled = false)
		{
			t->m_alpha_min = min;
			t->m_alpha_max = max;
			t->m_alpha_range = range;
			t->m_rt_alpha_scale = doubled;
			t->ResetAlphaKnown(min == max ? GSAlphaKnownBits::Known::All(static_cast<u8>(min)) : GSAlphaKnownBits::Known::Nothing());
		}

		std::ptrdiff_t Uploads() { return std::ranges::count(Device().steps, ConvertDevice::Step::Upload, &ConvertDevice::Step::kind); }

		/// The only upload was of these channels, over all of the target, and nothing was moved before it. texture is the
		/// target's from before the move, as halving its alpha gives it another.
		void ExpectLoadedFirst(const GSTextureCache::Target* t, const GSTexture* texture, u32 channels)
		{
			ASSERT_EQ(Uploads(), 1);
			const ConvertDevice::Step& first = Device().steps.front();
			EXPECT_EQ(first.kind, ConvertDevice::Step::Upload);
			EXPECT_EQ(first.dst, texture);
			EXPECT_EQ(first.channels, channels);
			EXPECT_TRUE(GSVector4i(first.rect).eq(t->m_valid));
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
		bool Move(u32 bp = kDstBP)
		{
			return g_texture_cache->Move(bp, 10, PSMCT16, GetParam().x, 0, bp, 10, PSMCT16, GetParam().y, 0, 8, 8);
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

	// A target drawn without alpha has it in local memory. The move reads that alpha or writes a part of it, and the game
	// finds all four channels afterwards.
	TEST_P(GSChannelMove, AlphaTheTargetDoesNotHoldIsLoadedFirst)
	{
		DrawMaskedSprite(kDstBP, 10, 640, 448, 0xFF000000);
		GSTextureCache::Target* const t = TargetAt(kDstBP, 10);
		ASSERT_TRUE(t && t->m_valid_rgb && !t->HasValidAlpha());
		FillMemory(kDstBP, 10, 640, 448, 0x40000000);
		const GSTexture* const texture = t->m_texture;
		Device().steps.clear();

		ASSERT_TRUE(Move());
		ExpectLoadedFirst(t, texture, 0x8);
		const std::vector<ConvertDevice::Step> steps = Device().steps;
		EXPECT_FALSE(t->m_rt_alpha_scale);
		EXPECT_EQ(t->m_alpha_min, ToRedAndGreen() ? 0x40 : 0);
		EXPECT_EQ(t->m_alpha_max, ToRedAndGreen() ? 0x40 : 255);
		EXPECT_TRUE(t->m_drawn_since_read.eq(GSVector4i(0, 0, 640, 448))) << "the colour is not read back";
		EXPECT_EQ(ReadBack(kDstBP, 10, GSVector4i(0, 0, 8, 8)), 0u);

		// An upload over the whole target leaves its alpha doubled, and the move takes and writes it as it is.
		ASSERT_EQ(steps.size(), 3u);
		EXPECT_EQ(steps[1].kind, ConvertDevice::Step::AlphaHalved);
		EXPECT_EQ(steps[2].kind, ConvertDevice::Step::Draw);
	}

	// An upload of all channels waits for the target's first page while the alpha is loaded for a move in its second row.
	TEST_P(GSChannelMove, ColourIsStillReadBackAfterTheAlphaWasLoaded)
	{
		DrawMaskedSprite(kDstBP, 10, 640, 448, 0xFF000000);
		GSTextureCache::Target* const t = TargetAt(kDstBP, 10);
		ASSERT_TRUE(t && !t->HasValidAlpha());
		GIFRegBITBLTBUF blit = {};
		blit.DBP = kDstBP;
		blit.DBW = 10;
		blit.DPSM = PSMCT32;
		m_gs->InvalidateVideoMem(blit, GSVector4i(0, 0, 64, 32));
		ASSERT_FALSE(t->m_dirty.empty());
		t->m_age = 1;

		ASSERT_TRUE(Move(kDstBP + 10 * GS_BLOCKS_PER_PAGE));
		EXPECT_TRUE(t->HasValidAlpha());
		EXPECT_TRUE(t->m_drawn_since_read.eq(GSVector4i(0, 0, 640, 448)));
	}

	TEST_P(GSChannelMove, ColourTheTargetDoesNotHoldIsLoadedFirst)
	{
		DrawMaskedSprite(kDstBP, 10, 640, 448, 0x00FFFFFF);
		GSTextureCache::Target* const t = TargetAt(kDstBP, 10);
		ASSERT_TRUE(t && !t->m_valid_rgb && t->HasValidAlpha());
		const GSTexture* const texture = t->m_texture;
		Device().steps.clear();

		ASSERT_TRUE(Move());
		ExpectLoadedFirst(t, texture, 0x7);
		EXPECT_EQ(ReadBack(kDstBP, 10, GSVector4i(0, 0, 8, 8)), 0u);
	}

	// A depth buffer at the same address holds the colour, and local memory is behind it.
	TEST_P(GSChannelMove, ColourADepthBufferHoldsIsNotLoaded)
	{
		DrawMaskedSprite(kDstBP, 10, 640, 448, 0x00FFFFFF);
		GSTextureCache::Target* const depth = GSTextureCache::Target::Create(
			GIFRegTEX0::Create(kDstBP, 10, PSMZ24), 640, 448, 1.0f, GSTextureCache::DepthStencil, true);
		ASSERT_NE(depth, nullptr);
		depth->UpdateValidity(GSVector4i(0, 0, 640, 448));
		depth->m_valid_rgb = true;
		Device().steps.clear();

		ASSERT_TRUE(Move());
		EXPECT_FALSE(TargetAt(kDstBP, 10)->m_valid_rgb);
		EXPECT_EQ(Uploads(), 0);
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
		/// Moves all eight.
		static bool MoveAll()
		{
			return g_texture_cache->Move(kSrcBP, 1, PSMCT32, 0, 0, kDstBP, 1, PSMCT32, 0, 0, 64, 256);
		}
		static void ExpectAlpha(const GSTextureCache::Target* t, int min, int max, bool range)
		{
			EXPECT_EQ(t->m_alpha_min, min);
			EXPECT_EQ(t->m_alpha_max, max);
			EXPECT_EQ(t->m_alpha_range, range);
			EXPECT_TRUE(t->m_alpha_known == GSAlphaKnownBits::Known::Nothing());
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

	TEST_F(GSPageMove, TheAlphaRangeTakesInTheMovedPages)
	{
		DrawColumns();
		GSTextureCache::Target* const src = TargetAt(kSrcBP, 1);
		GSTextureCache::Target* const dst = TargetAt(kDstBP, 1);
		ASSERT_TRUE(src && dst);

		SetAlpha(src, 0x20, 0x20, false);
		SetAlpha(dst, 0x80, 0x80, false);
		ASSERT_TRUE(Move());
		ExpectAlpha(dst, 0x20, 0x80, true);

		SetAlpha(src, 0x90, 0xC0, true);
		SetAlpha(dst, 0x80, 0x80, false);
		ASSERT_TRUE(Move());
		ExpectAlpha(dst, 0x80, 0xC0, true);

		// Nothing is left of what the target held.
		SetAlpha(src, 0x40, 0x40, false);
		SetAlpha(dst, 0, 0xFF, true);
		ASSERT_TRUE(MoveAll());
		ExpectAlpha(dst, 0x40, 0x40, false);
	}

	// Pages 1 to 7 of a target two pages wide: they reach from its first row to its last, and leave page 0.
	TEST_F(GSPageMove, TheAlphaRangeKeepsAPageThatIsNotReplaced)
	{
		DrawSprite(kSrcBP, 1, 64, 256);
		DrawSprite(kDstBP, 2, 128, 128);
		GSTextureCache::Target* const src = TargetAt(kSrcBP, 1);
		GSTextureCache::Target* const dst = TargetAt(kDstBP, 2);
		ASSERT_TRUE(src && dst);
		SetAlpha(src, 0x40, 0x40, false);
		SetAlpha(dst, 0x80, 0x80, false);
		ASSERT_TRUE(g_texture_cache->Move(kSrcBP, 1, PSMCT32, 0, 0, kDstBP, 1, PSMCT32, 0, 32, 64, 224));
		ExpectAlpha(dst, 0x40, 0x80, true);
	}

	TEST_F(GSPageMove, AlphaIsHeldTheSameWayInBothTargets)
	{
		DrawColumns();
		GSTextureCache::Target* const src = TargetAt(kSrcBP, 1);
		GSTextureCache::Target* const dst = TargetAt(kDstBP, 1);
		ASSERT_TRUE(src && dst);

		for (GSTextureCache::Target* const doubled : {src, dst})
		{
			SCOPED_TRACE(doubled == src ? "source doubled" : "destination doubled");
			SetAlpha(src, 0x80, 0x80, false, doubled == src);
			SetAlpha(dst, 0x80, 0x80, false, doubled == dst);
			Device().steps.clear();
			ASSERT_TRUE(Move());
			EXPECT_FALSE(src->m_rt_alpha_scale);
			EXPECT_FALSE(dst->m_rt_alpha_scale);
			ASSERT_EQ(Device().steps.size(), 2u);
			EXPECT_EQ(Device().steps[0].kind, ConvertDevice::Step::AlphaHalved);
			EXPECT_EQ(Device().steps[0].dst, doubled->m_texture);
			EXPECT_EQ(Device().steps[1].kind, ConvertDevice::Step::Pages);
			EXPECT_EQ(Device().steps[1].dst, dst->m_texture);
		}

		// Nothing to convert.
		SetAlpha(src, 0x80, 0x80, false, true);
		SetAlpha(dst, 0x80, 0x80, false, true);
		Device().steps.clear();
		ASSERT_TRUE(Move());
		EXPECT_TRUE(dst->m_rt_alpha_scale);
		EXPECT_EQ(Device().steps.size(), 1u);
	}

	// A 24-bit move leaves the top byte of the destination, which can be alpha the target held before it became 24-bit.
	TEST_F(GSPageMove, A24BitMoveLeavesAlpha)
	{
		DrawColumns();
		DrawSprite(kSrcBP, 1, 64, 256, 0, 0, 0, PSMCT24);
		DrawSprite(kDstBP, 1, 64, 256, 0, 0, 0, PSMCT24);
		GSTextureCache::Target* const dst = TargetAt(kDstBP, 1);
		ASSERT_NE(dst, nullptr);
		ASSERT_EQ(dst->m_TEX0.PSM, static_cast<u32>(PSMCT24));
		ASSERT_TRUE(dst->HasValidAlpha());
		SetAlpha(TargetAt(kSrcBP, 1), 0x20, 0x20, false);
		SetAlpha(dst, 0x80, 0x80, false, true);
		Device().steps.clear();

		ASSERT_TRUE(g_texture_cache->Move(kSrcBP, 1, PSMCT24, 0, 0, kDstBP, 1, PSMCT24, 0, 64, 64, 32));
		ASSERT_EQ(Device().steps.size(), 1u);
		EXPECT_EQ(Device().steps[0].channels, 0x7u);
		EXPECT_EQ(dst->m_alpha_min, 0x80);
		EXPECT_EQ(dst->m_alpha_max, 0x80);
		EXPECT_TRUE(dst->m_rt_alpha_scale);
	}

	// Only one of the two was drawn with alpha. The other's is in local memory.
	TEST_F(GSPageMove, AlphaTheDestinationDoesNotHoldIsLoadedFirst)
	{
		DrawSprite(kSrcBP, 1, 64, 256);
		DrawMaskedSprite(kDstBP, 1, 64, 256, 0xFF000000);
		GSTextureCache::Target* const dst = TargetAt(kDstBP, 1);
		ASSERT_TRUE(dst && !dst->HasValidAlpha());
		FillMemory(kDstBP, 1, 64, 256, 0x40000000);
		const GSTexture* const texture = dst->m_texture;
		Device().steps.clear();

		ASSERT_TRUE(Move());
		ExpectLoadedFirst(dst, texture, 0x8);
		ExpectAlpha(dst, 0x40, 0x80, true);
		EXPECT_EQ(ReadBack(kDstBP, 1, GSVector4i(0, 64, 64, 96)), 0u);
	}

	TEST_F(GSPageMove, AlphaTheSourceDoesNotHoldIsLoadedFirst)
	{
		DrawMaskedSprite(kSrcBP, 1, 64, 256, 0xFF000000);
		DrawSprite(kDstBP, 1, 64, 256);
		GSTextureCache::Target* const src = TargetAt(kSrcBP, 1);
		ASSERT_TRUE(src && !src->HasValidAlpha());
		FillMemory(kSrcBP, 1, 64, 256, 0x40000000);
		const GSTexture* const texture = src->m_texture;
		Device().steps.clear();

		ASSERT_TRUE(Move());
		ExpectLoadedFirst(src, texture, 0x8);
		ExpectAlpha(TargetAt(kDstBP, 1), 0x40, 0x80, true);
	}

	/// Moves the general road does.
	class GSGeneralMove : public GSGPUMove
	{
	};

	// The move names the address of the target's fourth row of pages, which the texture made from the target reaches into.
	TEST_F(GSGeneralMove, ATextureMadeFromTheTargetIsMadeAgainAfterAMoveInsideIt)
	{
		GSConfig.UserHacks_TextureInsideRt = GSTextureInRtMode::InsideTargets;
		DrawSprite(kSrcBP, 2, 128, 64);
		DrawSprite(kDstBP, 2, 128, 256);
		ASSERT_TRUE(SampleMakesTexture(kDstBP, 2));
		ASSERT_FALSE(SampleMakesTexture(kDstBP, 2)) << "the texture is not kept, so this tests nothing";
		GSTextureCache::Target* const dst = TargetAt(kDstBP, 2);
		ASSERT_NE(dst, nullptr);
		dst->m_drawn_since_read = GSVector4i::zero();

		ASSERT_TRUE(g_texture_cache->Move(kSrcBP, 2, PSMCT32, 0, 0, kDstBP + 6 * GS_BLOCKS_PER_PAGE, 2, PSMCT32, 0, 0, 128, 32));
		ASSERT_TRUE(dst->m_drawn_since_read.eq(GSVector4i(0, 96, 128, 128)));
		EXPECT_TRUE(SampleMakesTexture(kDstBP, 2));
	}
} // namespace
