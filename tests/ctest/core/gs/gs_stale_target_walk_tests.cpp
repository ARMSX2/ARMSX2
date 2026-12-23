// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The texture cache's lookups walk a list of targets and delete the ones that are out of date on the way.
// The target after a deleted one has to be looked at like any other: it can be the one the draw or the
// display wants, or another one that is out of date. Each test puts the target to be deleted in front and the
// one that matters right behind it, once for every place a lookup deletes a target and walks on.

#include "gs_hw_draw_harness.h"
#include "GS/Renderers/HW/GSTextureCache.h"

#include <vector>

using namespace GSHWDrawHarness;

namespace
{
	constexpr u32 kBlock = 0x1000;

	class GSStaleTargetWalk : public Fixture
	{
	protected:
		void SetUp() override
		{
			Fixture::SetUp();
			GSConfig.UpscaleMultiplier = 1.0f;
		}

		static GIFRegTEX0 Tex0(u32 bp, u32 bw, u32 psm)
		{
			GIFRegTEX0 tex0 = {};
			tex0.TBP0 = bp;
			tex0.TBW = bw;
			tex0.PSM = psm;
			tex0.TW = 10;
			tex0.TH = 10;
			tex0.TCC = 1;
			return tex0;
		}

		/// A colour target, in front of the ones made before it.
		static GSTextureCache::Target* MakeTarget(u32 bp, u32 bw, u32 psm, int width, int height)
		{
			const GSVector2i size(width, height);
			GSTextureCache::Target* const t = g_texture_cache->CreateTarget(Tex0(bp, bw, psm), size, size, 1.0f,
				GSTextureCache::RenderTarget, true, 0, false, false, false);
			if (t)
				t->m_dirty.clear();
			return t;
		}

		static void MarkDirty(GSTextureCache::Target* t, const GSVector4i& rect)
		{
			RGBAMask mask = {};
			mask._u32 = 0xf;
			t->m_dirty.Mark(GSDirtyRect(rect, t->m_TEX0.PSM, t->m_TEX0.TBW, mask, false), t->m_TEX0.PSM, t->m_TEX0.TBW);
		}

		/// The colour targets, front first.
		static std::vector<GSTextureCache::Target*> Targets()
		{
			std::vector<GSTextureCache::Target*> out;
			for (GSTextureCache::Target* t : g_texture_cache->GetDst(GSTextureCache::RenderTarget))
				out.push_back(t);
			return out;
		}

		/// The target a PSMCT32 texture of `width` by `height` at (`bp`, `bw`) is made from, or null when it is
		/// read from local memory. The frame is elsewhere.
		static GSTextureCache::Target* TextureTarget(u32 bp, u32 bw, int width, int height)
		{
			GIFRegCLAMP clamp = {};
			clamp.WMS = CLAMP_CLAMP;
			clamp.WMT = CLAMP_CLAMP;
			GIFRegFRAME frame = {};
			frame.FBP = 0x180;
			frame.FBW = 10;
			const GSTextureCache::Source* const src = g_texture_cache->LookupSource(true, Tex0(bp, bw, PSMCT32), GIFRegTEXA{}, clamp,
				GSVector4i(0, 0, width, height), nullptr, false, false, frame);
			EXPECT_NE(src, nullptr);
			return src ? src->m_from_target : nullptr;
		}
	};

	// A texture lookup deletes a target whose picture the EE has overwritten in full.
	TEST_F(GSStaleTargetWalk, ATextureIsFoundBehindATargetOverwrittenInFull)
	{
		BringUp();
		GSTextureCache::Target* const wanted = MakeTarget(kBlock, 10, PSMCT32, 640, 448);
		GSTextureCache::Target* const stale = MakeTarget(kBlock, 10, PSMCT32, 640, 448);
		ASSERT_EQ(Targets(), (std::vector<GSTextureCache::Target*>{stale, wanted}));
		MarkDirty(stale, stale->m_valid);

		EXPECT_EQ(TextureTarget(kBlock, 10, 512, 448), wanted);
		EXPECT_EQ(Targets(), std::vector<GSTextureCache::Target*>{wanted});
	}

	// A texture lookup deletes a target of another width at the texture's block when an upload has just put the
	// texture there.
	TEST_F(GSStaleTargetWalk, ATextureIsFoundBehindATargetAnUploadReplaced)
	{
		BringUp();
		GSTextureCache::Target* const wanted = MakeTarget(kBlock, 10, PSMCT32, 640, 448);
		GSTextureCache::Target* const stale = MakeTarget(kBlock, 8, PSMCT32, 512, 448);
		ASSERT_EQ(Targets(), (std::vector<GSTextureCache::Target*>{stale, wanted}));
		MarkDirty(stale, GSVector4i(0, 0, 512, 64));

		GSState::GSUploadQueue upload = {};
		upload.blit.DBP = kBlock;
		upload.blit.DBW = 10;
		upload.blit.DPSM = PSMCT32;
		upload.rect = GSVector4i(0, 0, 640, 448);
		upload.draw = m_gs->s_n;
		m_gs->m_draw_transfers.push_back(upload);

		EXPECT_EQ(TextureTarget(kBlock, 10, 512, 448), wanted);
		EXPECT_EQ(Targets(), std::vector<GSTextureCache::Target*>{wanted});
	}

	// A texture lookup deletes a target the texture lies inside of when the rows of the two do not line up.
	TEST_F(GSStaleTargetWalk, ATextureIsFoundBehindATargetItsRowsDoNotLineUpWith)
	{
		BringUp();
		constexpr u32 texture_block = kBlock + 5 * GS_BLOCKS_PER_PAGE;
		GSTextureCache::Target* const wanted = MakeTarget(texture_block, 8, PSMCT32, 512, 128);
		GSTextureCache::Target* const stale = MakeTarget(kBlock, 10, PSMCT32, 640, 448);
		ASSERT_EQ(Targets(), (std::vector<GSTextureCache::Target*>{stale, wanted}));

		EXPECT_EQ(TextureTarget(texture_block, 8, 512, 128), wanted);
		EXPECT_EQ(Targets(), std::vector<GSTextureCache::Target*>{wanted});
	}

	// The display lookup deletes an old target of another width that has been written to since, and takes the next
	// one at the displayed block, not one further back.
	TEST_F(GSStaleTargetWalk, TheDisplayTakesTheTargetRightBehindAnOldOneOfAnotherWidth)
	{
		BringUp();
		GSTextureCache::Target* const older = MakeTarget(kBlock, 10, PSMCT32, 640, 448);
		GSTextureCache::Target* const wanted = MakeTarget(kBlock, 10, PSMCT32, 640, 448);
		GSTextureCache::Target* const stale = MakeTarget(kBlock, 8, PSMCT32, 512, 448);
		ASSERT_EQ(Targets(), (std::vector<GSTextureCache::Target*>{stale, wanted, older}));
		stale->m_age = 1;
		MarkDirty(stale, GSVector4i(0, 0, 512, 64));

		EXPECT_EQ(g_texture_cache->LookupDisplayTarget(Tex0(kBlock, 10, PSMCT32), GSVector2i(640, 448), 1.0f, false), wanted);
		EXPECT_EQ(Targets(), (std::vector<GSTextureCache::Target*>{wanted, older}));
	}

	// The same for a display that starts inside its target, one row of pages down.
	TEST_F(GSStaleTargetWalk, TheDisplayFindsTheTargetItIsInsideOfBehindAnOldOneOfAnotherWidth)
	{
		BringUp();
		GSTextureCache::Target* const wanted = MakeTarget(kBlock, 10, PSMCT32, 640, 448);
		GSTextureCache::Target* const stale = MakeTarget(kBlock, 8, PSMCT32, 512, 448);
		ASSERT_EQ(Targets(), (std::vector<GSTextureCache::Target*>{stale, wanted}));
		stale->m_age = 1;
		MarkDirty(stale, GSVector4i(0, 0, 512, 64));

		EXPECT_EQ(g_texture_cache->LookupDisplayTarget(Tex0(kBlock + 10 * GS_BLOCKS_PER_PAGE, 10, PSMCT32), GSVector2i(640, 224), 1.0f, false),
			wanted);
		EXPECT_EQ(Targets(), std::vector<GSTextureCache::Target*>{wanted});
	}

	// A depth lookup that finds no depth target looks for a colour target at its block to convert. It deletes the
	// ones of another width that the draw writes over: both of them here.
	TEST_F(GSStaleTargetWalk, ADepthLookupDeletesEveryColourTargetOfAnotherWidthAtItsBlock)
	{
		BringUp();
		ASSERT_NE(MakeTarget(kBlock, 24, PSMCT32, 640, 448), nullptr);
		ASSERT_NE(MakeTarget(kBlock, 24, PSMCT32, 640, 448), nullptr);
		ASSERT_EQ(Targets().size(), 2u);

		g_texture_cache->LookupDrawTarget(Tex0(kBlock, 10, PSMZ32), GSVector2i(640, 448), 1.0f, GSTextureCache::DepthStencil,
			true, 0, false, false, true, GSVector4i(0, 0, 640, 448));
		EXPECT_TRUE(Targets().empty());
	}

	// It also deletes one of another bit depth, and converts the usable one behind it.
	TEST_F(GSStaleTargetWalk, ADepthLookupConvertsTheColourTargetBehindOneOfAnotherBitDepth)
	{
		BringUp();
		GSTextureCache::Target* const wanted = MakeTarget(kBlock, 24, PSMCT32, 640, 448);
		GSTextureCache::Target* const stale = MakeTarget(kBlock, 10, PSMCT16, 640, 448);
		ASSERT_EQ(Targets(), (std::vector<GSTextureCache::Target*>{stale, wanted}));

		const GSTextureCache::Target* const depth = g_texture_cache->LookupDrawTarget(Tex0(kBlock, 10, PSMZ32), GSVector2i(640, 448), 1.0f,
			GSTextureCache::DepthStencil, true, 0, false, true, true, GSVector4i(0, 0, 640, 448));
		ASSERT_NE(depth, nullptr) << "the colour target behind the deleted one was not converted";
		EXPECT_EQ(depth->m_TEX0.TBP0, kBlock);
		EXPECT_EQ(Targets(), std::vector<GSTextureCache::Target*>{wanted});
	}

	// The end of a frame deletes a target nothing has used for a second when its contents are out of date. A texture made
	// from it goes with it.
	TEST_F(GSStaleTargetWalk, ATextureGoesWithTheTargetDeletedForItsAge)
	{
		BringUp();
		GSTextureCache::Target* const stale = MakeTarget(kBlock, 10, PSMCT32, 640, 448);
		ASSERT_EQ(TextureTarget(kBlock, 10, 512, 448), stale);
		ASSERT_EQ(g_texture_cache->GetSources().size(), 1u);
		MarkDirty(stale, stale->m_valid);
		stale->m_age = 60;

		g_texture_cache->IncAge();
		EXPECT_TRUE(Targets().empty());
		EXPECT_TRUE(g_texture_cache->GetSources().empty());
	}
} // namespace
