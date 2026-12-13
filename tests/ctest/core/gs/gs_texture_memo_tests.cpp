// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The texture cache's two generations and its page lists' versions, and the work a draw skips while they stand
// (GSTextureCache::LookupSourceForDraw, InvalidateVideoMemType), with the invalidation after a draw that the empty
// page lists let it skip (InvalidateVideoMem). A remembered answer is only as good as the bumps behind it, so these
// tests pin the bump sites a test can reach without a device, the events that must not bump (a lookup taken from
// memory, a write over memory no source or target covers), and that check mode, which runs the full work wherever
// the remembered answer would be taken, finds nothing moved over a sequence of draws and writes.

#include "gs_hw_draw_harness.h"

#include "GS/GSLocalMemory.h"
#include "GS/Renderers/HW/GSTextureCache.h"

using namespace GSHWDrawHarness;

namespace
{
	constexpr u32 kFBP = 0x40; // the frame: block 0x800, 640x448 CT32, 140 pages
	constexpr u32 kTBP = 0x3000; // the texture: 512x512 CT32 at TBW 8, blocks 0x3000 to 0x3FFF

	GIFRegTEX0 Layout(u32 bp, u32 bw, u32 psm)
	{
		GIFRegTEX0 layout = {};
		layout.TBP0 = bp;
		layout.TBW = bw;
		layout.PSM = psm;
		return layout;
	}

	class GSTextureMemo : public Fixture
	{
	protected:
		void SetUp() override
		{
			Fixture::SetUp();
			GSConfig.UpscaleMultiplier = 1.0f;
			m_saved_check = GSTextureCache::s_memo_check;
			GSTextureCache::s_memo_stats = {};
		}

		void TearDown() override
		{
			GSTextureCache::s_memo_check = m_saved_check;
			Fixture::TearDown();
		}

		/// A sprite over (x0, y0)-(x1, y1) of the frame, reading texels (0, 0)-(u1, v1) of the texture at `tbp` when
		/// textured.
		void Sprite(bool textured, int x0, int y0, int x1, int y1, int u1 = 64, int v1 = 64, u32 tbp = kTBP)
		{
			Packet p;
			Environment(p, kFBP, PSMCT32);
			if (textured)
				Texture(p, tbp, PSMCT32);
			p.Vertex(x0 * 16, y0 * 16, 1, 0, 0);
			p.Vertex(x1 * 16, y1 * 16, 1, u1 * 16, v1 * 16);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.TME = textured ? 1 : 0;
			prim.FST = 1;
			p.Send(*m_gs, prim);
		}

		/// The whole frame, untextured: the frame's target is made at its full size, so the draws after it neither make
		/// nor resize a target (either moves the generation after the draw's lookup).
		void Frame() { Sprite(false, 0, 0, 640, 448); }

		/// What a host-to-local transfer does to the cache.
		void HostWrite(u32 bp, u32 bw, u32 psm, const GSVector4i& r)
		{
			g_texture_cache->InvalidateVideoMem(m_gs->m_mem.GetOffset(bp, bw, psm), r, true);
		}

		static const GSTextureCache::MemoStats& Stats() { return GSTextureCache::s_memo_stats; }

		bool m_saved_check = false;
	};
} // namespace

// A second draw asking for the same texture takes the source the first one looked up, whatever part of a complete
// source it reads, and taking it moves nothing.
TEST_F(GSTextureMemo, TheSameRequestTakesTheRememberedSource)
{
	BringUp();
	Frame();
	Sprite(true, 0, 0, 64, 64);
	EXPECT_EQ(Stats().lookups, 1u);
	EXPECT_EQ(Stats().hits, 0u);

	const u64 gen = GSTextureCache::Generation();
	Sprite(true, 0, 0, 64, 64);
	Sprite(true, 64, 0, 96, 32, 32, 32);
	EXPECT_EQ(Stats().lookups, 3u);
	EXPECT_EQ(Stats().hits, 2u);
	EXPECT_EQ(GSTextureCache::Generation(), gen);
}

// A host write over the texture's pages removes its source, which moves the version of the source's page list: the
// next draw looks it up again. A write over memory no source and no target covers changes nothing, and the next draw
// still takes the remembered source.
TEST_F(GSTextureMemo, AWriteOverTheTextureEndsTheMemoAndAWriteElsewhereDoesNot)
{
	BringUp();
	Frame();
	Sprite(true, 0, 0, 64, 64);
	Sprite(true, 0, 0, 64, 64);
	ASSERT_EQ(Stats().hits, 1u);

	u64 gen = GSTextureCache::Generation();
	HostWrite(0x0, 1, PSMCT32, GSVector4i(0, 0, 64, 32));
	EXPECT_EQ(GSTextureCache::Generation(), gen);
	Sprite(true, 0, 0, 64, 64);
	EXPECT_EQ(Stats().hits, 2u);

	HostWrite(kTBP, 8, PSMCT32, GSVector4i(0, 0, 64, 32));
	const u64 miss_page = Stats().miss_page;
	Sprite(true, 0, 0, 64, 64);
	EXPECT_EQ(Stats().hits, 2u);
	EXPECT_EQ(Stats().miss_page, miss_page + 1);

	gen = GSTextureCache::Generation();
	Sprite(true, 0, 0, 64, 64);
	EXPECT_EQ(Stats().hits, 3u);
	EXPECT_EQ(GSTextureCache::Generation(), gen);
}

// A source loaded from local memory block by block (no preloading) is remembered over the rectangle it was updated
// for: a draw inside it takes the source, one reaching outside looks it up again (and loads the new blocks).
TEST_F(GSTextureMemo, APartialSourceIsRememberedOverTheBlocksItHas)
{
	GSConfig.TexturePreloading = TexturePreloadingLevel::Off;
	BringUp();
	Frame();
	Sprite(true, 0, 0, 64, 64, 64, 64);
	Sprite(true, 0, 0, 32, 32, 32, 32);
	EXPECT_EQ(Stats().hits, 1u);

	Sprite(true, 0, 0, 128, 128, 128, 128);
	EXPECT_EQ(Stats().hits, 1u);
	EXPECT_EQ(Stats().miss_rect, 1u);

	Sprite(true, 0, 0, 128, 128, 128, 128);
	EXPECT_EQ(Stats().hits, 2u);

	// A write over the texture clears the source's blocks there (the source stays): the next draw looks it up again.
	HostWrite(kTBP, 8, PSMCT32, GSVector4i(0, 0, 64, 32));
	Sprite(true, 0, 0, 32, 32, 32, 32);
	EXPECT_EQ(Stats().hits, 2u);
	EXPECT_EQ(Stats().miss_page, 1u);
	Sprite(true, 0, 0, 32, 32, 32, 32);
	EXPECT_EQ(Stats().hits, 3u);
}

// The bump sites a test reaches without a device, on the source side and on the target side.
TEST_F(GSTextureMemo, TheGenerationsMoveAtEachBumpSite)
{
	BringUp();
	u64 gen = GSTextureCache::Generation();
	u64 tgen = GSTextureCache::TargetGeneration();
	const auto moved = [&gen]() {
		const u64 now = GSTextureCache::Generation();
		const bool m = now != gen;
		gen = now;
		return m;
	};
	const auto target_moved = [&tgen]() {
		const u64 now = GSTextureCache::TargetGeneration();
		const bool m = now != tgen;
		tgen = now;
		return m;
	};

	// A target made (the draw's frame); the draw's source joins a page list, which leaves the source generation.
	Sprite(true, 0, 0, 64, 64);
	EXPECT_TRUE(target_moved());
	EXPECT_FALSE(moved());

	// A target made, and given a new block range.
	GSTextureCache::Target* const t = g_texture_cache->CreateTarget(Layout(0x1C00, 4, PSMCT32), GSVector2i(256, 256),
		GSVector2i(256, 256), 1.0f, GSTextureCache::RenderTarget, true, 0, false, false, false);
	ASSERT_NE(t, nullptr);
	EXPECT_TRUE(target_moved());
	t->SetEndBlock(0x1C00 + 0x7FF);
	EXPECT_TRUE(target_moved());

	// Aging moves neither (a remembered lookup resets the age as the lookup does; what aging removes moves a page
	// list's version or the target generation).
	g_texture_cache->IncAge();
	EXPECT_FALSE(moved());

	// A local move; the temporary Z.
	g_texture_cache->Move(kTBP, 8, PSMCT32, 0, 0, 0x0, 1, PSMCT32, 0, 0, 64, 32);
	EXPECT_TRUE(moved());
	g_texture_cache->SetTemporaryZ(g_gs_device->CreateDepthStencil(64, 64, false));
	target_moved();
	g_texture_cache->InvalidateTemporaryZ();
	EXPECT_TRUE(target_moved());

	// Dropping every source.
	g_texture_cache->RemoveAll(true, false, true);
	EXPECT_TRUE(moved());

	// A target removed by an invalidation that leaves it no valid channel.
	g_texture_cache->InvalidateVideoMemType(GSTextureCache::RenderTarget, 0x1C00, PSMCT32, 0);
	EXPECT_TRUE(target_moved());
}

// After a draw, the invalidation of the frame's area is skipped while no source sits on the pages the area reaches,
// and runs once one does.
TEST_F(GSTextureMemo, TheInvalidationAfterADrawSkipsAnAreaWithoutSources)
{
	BringUp();
	Frame();
	const u64 skips = Stats().ivm_skips;
	EXPECT_GE(skips, 1u);
	Sprite(false, 32, 32, 96, 96);
	EXPECT_GT(Stats().ivm_skips, skips);

	// The texture's source (page 0x180) sits in the area of a write at block 0x2800 (page 0x140) down to row 448
	// (14 page rows of 10 pages), and not in that of a write over its top two page rows.
	Sprite(true, 0, 0, 64, 64);
	const GSOffset off = m_gs->m_mem.GetOffset(0x2800, 10, PSMCT32);
	const u64 before = Stats().ivm_skips;
	g_texture_cache->InvalidateVideoMem(off, GSVector4i(0, 0, 64, 448), false);
	EXPECT_EQ(Stats().ivm_skips, before);
	g_texture_cache->InvalidateVideoMem(off, GSVector4i(0, 0, 64, 64), false);
	EXPECT_EQ(Stats().ivm_skips, before + 1);
}

// InvalidateVideoMemType: a call that changed nothing is skipped while the generation stands and the target it found
// keeps its valid channels; one whose target got a channel back runs again.
TEST_F(GSTextureMemo, AnInvalidationByTypeThatChangedNothingIsSkipped)
{
	BringUp();
	GSTextureCache::Target* const t = g_texture_cache->CreateTarget(Layout(0x1C00, 4, PSMCT32), GSVector2i(256, 256),
		GSVector2i(256, 256), 1.0f, GSTextureCache::RenderTarget, true, 0, false, false, false);
	ASSERT_NE(t, nullptr);
	t->m_valid_rgb = true;
	t->m_valid_alpha_low = true;
	t->m_valid_alpha_high = true;

	// RGB masked off: the write takes the target's colour channels away (a change), then finds nothing to change.
	g_texture_cache->InvalidateVideoMemType(GSTextureCache::RenderTarget, 0x1C00, PSMCT32, 0xFF000000);
	EXPECT_FALSE(t->m_valid_rgb);
	EXPECT_TRUE(t->m_valid_alpha_high);
	g_texture_cache->InvalidateVideoMemType(GSTextureCache::RenderTarget, 0x1C00, PSMCT32, 0xFF000000);
	const u64 skips = Stats().ivmt_skips;
	g_texture_cache->InvalidateVideoMemType(GSTextureCache::RenderTarget, 0x1C00, PSMCT32, 0xFF000000);
	EXPECT_EQ(Stats().ivmt_skips, skips + 1);

	// A draw gives the colour back: the same call must run and take it away again.
	t->m_valid_rgb = true;
	g_texture_cache->InvalidateVideoMemType(GSTextureCache::RenderTarget, 0x1C00, PSMCT32, 0xFF000000);
	EXPECT_EQ(Stats().ivmt_skips, skips + 1);
	EXPECT_FALSE(t->m_valid_rgb);

	// No target at the address: skipped the second time.
	g_texture_cache->InvalidateVideoMemType(GSTextureCache::DepthStencil, 0x1C00, PSMCT32, 0);
	g_texture_cache->InvalidateVideoMemType(GSTextureCache::DepthStencil, 0x1C00, PSMCT32, 0);
	EXPECT_EQ(Stats().ivmt_skips, skips + 2);
}

// Two colour targets at one block: the one in front has only alpha valid, so an invalidation by type with RGB masked
// off changes nothing and is remembered. A lookup that moves the one behind to the front of the list moves the target
// generation, and the same invalidation then runs, finds that target and takes its RGB away. Check mode is on, so a
// remembered answer taken in its place would also be counted.
TEST_F(GSTextureMemo, AnotherTargetMovedToTheFrontEndsARememberedInvalidationByType)
{
	GSTextureCache::s_memo_check = true;
	BringUp();
	GSTextureCache::Target* const behind = g_texture_cache->CreateTarget(Layout(0x1C00, 4, PSMCT32), GSVector2i(256, 256),
		GSVector2i(256, 256), 1.0f, GSTextureCache::RenderTarget, true, 0, false, false, false);
	GSTextureCache::Target* const front = g_texture_cache->CreateTarget(Layout(0x1C00, 8, PSMCT32), GSVector2i(512, 256),
		GSVector2i(512, 256), 1.0f, GSTextureCache::RenderTarget, true, 0, false, false, false);
	ASSERT_NE(behind, nullptr);
	ASSERT_NE(front, nullptr);
	ASSERT_EQ(*g_texture_cache->GetDst(GSTextureCache::RenderTarget).begin(), front);
	behind->m_valid_rgb = behind->m_valid_alpha_low = behind->m_valid_alpha_high = true;
	front->m_valid_rgb = false;
	front->m_valid_alpha_low = front->m_valid_alpha_high = true;

	g_texture_cache->InvalidateVideoMemType(GSTextureCache::RenderTarget, 0x1C00, PSMCT32, 0xFF000000);
	const u64 skips = Stats().ivmt_skips;
	g_texture_cache->InvalidateVideoMemType(GSTextureCache::RenderTarget, 0x1C00, PSMCT32, 0xFF000000);
	ASSERT_EQ(Stats().ivmt_skips, skips + 1);
	ASSERT_TRUE(behind->m_valid_rgb);

	ASSERT_EQ(g_texture_cache->GetExactTarget(0x1C00, 4, GSTextureCache::RenderTarget, 0x1C00), behind);
	ASSERT_EQ(*g_texture_cache->GetDst(GSTextureCache::RenderTarget).begin(), behind);
	g_texture_cache->InvalidateVideoMemType(GSTextureCache::RenderTarget, 0x1C00, PSMCT32, 0xFF000000);
	EXPECT_EQ(Stats().ivmt_skips, skips + 1);
	EXPECT_FALSE(behind->m_valid_rgb);
	EXPECT_EQ(Stats().ivmt_moved, 0u);
}

// Check mode runs the full lookup and invalidations wherever the remembered answer would be taken. Over draws,
// writes that miss and writes that hit, every such place finds the same source and nothing changed.
TEST_F(GSTextureMemo, CheckModeFindsNothingMovedOverASequence)
{
	GSTextureCache::s_memo_check = true;
	GSConfig.TexturePreloading = TexturePreloadingLevel::Off;
	BringUp();
	for (int i = 0; i < 4; i++)
	{
		Sprite(true, 0, 0, 64, 64, 64, 64);
		Sprite(true, 64, 0, 96, 32, 32, 32);
		Sprite(false, 0, 64, 128, 128);
		HostWrite(0x0, 1, PSMCT32, GSVector4i(0, 0, 64, 32));
		Sprite(true, 0, 0, 64, 64, 64, 64);
		if (i & 1)
			HostWrite(kTBP, 8, PSMCT32, GSVector4i(0, 0, 64, 32));
	}
	const GSTextureCache::MemoStats& s = Stats();
	EXPECT_GT(s.checked, 0u);
	EXPECT_GT(s.ivm_checked, 0u);
	EXPECT_GT(s.ivmt_checked, 0u);
	EXPECT_EQ(s.pointer_diffs, 0u);
	EXPECT_EQ(s.moved_gen, 0u);
	EXPECT_EQ(s.moved_source, 0u);
	EXPECT_EQ(s.moved_targets, 0u);
	EXPECT_EQ(s.moved_held, 0u);
	EXPECT_EQ(s.ivm_moved, 0u);
	EXPECT_EQ(s.ivmt_moved, 0u);
}

// A source made for a clamp region that starts a page row into the texture sits in the page lists from the region's
// first page on, and a remembered lookup of it stands for that page's list. A write that drops some of its blocks
// there has to end that answer too: the next draw loads the blocks again.
TEST_F(GSTextureMemo, ARegionSourceWhoseBlocksAreDroppedIsLookedUpAgain)
{
	GSTextureCache::s_memo_check = true;
	GSConfig.TexturePreloading = TexturePreloadingLevel::Off;
	BringUp();
	Frame();
	const auto region_sprite = [this]() {
		Packet p;
		Environment(p, kFBP, PSMCT32);
		Texture(p, kTBP, PSMCT32);
		GIFReg r = {};
		r.CLAMP.WMS = CLAMP_CLAMP;
		r.CLAMP.WMT = CLAMP_REGION_CLAMP;
		r.CLAMP.MINV = 64;
		r.CLAMP.MAXV = 127;
		p.Reg(GIF_A_D_REG_CLAMP_1, r);
		p.Vertex(0, 0, 1, 0, 64 * 16);
		p.Vertex(64 * 16, 32 * 16, 1, 64 * 16, 96 * 16);
		GIFRegPRIM prim = {};
		prim.PRIM = GS_SPRITE;
		prim.TME = 1;
		prim.FST = 1;
		p.Send(*m_gs, prim);
	};
	region_sprite();
	region_sprite();
	ASSERT_EQ(Stats().checked, 1u);

	// Rows 64 to 95 of the texture: the region's first page row, two page rows below the texture's base.
	HostWrite(kTBP, 8, PSMCT32, GSVector4i(0, 64, 64, 96));
	region_sprite();
	EXPECT_EQ(Stats().checked, 1u);
	EXPECT_EQ(Stats().moved_source, 0u);
	EXPECT_EQ(Stats().pointer_diffs, 0u);
}
