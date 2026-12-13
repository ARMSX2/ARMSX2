// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The state table through the renderer on the None backend: a draw that takes a state entry hands the device the
// configuration the derivation would have handed it. A sequence of draws that repeats register states with varied
// facts is run three times on fresh renderers: with every draw derived, with the table on, and in check mode, where
// every hit is derived as well and compared byte for byte. The constant buffers are compared whole: a hit writes the
// words its derivation wrote and leaves the others as the previous draw left them, as the derived path does.

#include "gs_hw_draw_harness.h"
#include "GS/Renderers/HW/GSDrawRow.h"

#include <algorithm>
#include <cstring>
#include <vector>

using namespace GSHWDrawHarness;

namespace
{
	constexpr u32 kFBP = 0x40;
	constexpr u32 kTBP = 0x2000;

	/// What the device was handed for one draw.
	struct Snap
	{
		u32 draws;
		GSHWDrawConfig::PSSelector ps;
		GSHWDrawConfig::PSConstantBuffer cb_ps;
		GSHWDrawConfig::VSConstantBuffer cb_vs;
		GSHWDrawConfig::BlendState blend;
		GSHWDrawConfig::ColorMaskSelector colormask;
		GSHWDrawConfig::DepthStencilSelector depth;
		GSHWDrawConfig::AlphaTestMode alpha_test;
		GSHWDrawConfig::DestinationAlphaMode destination_alpha;
		bool one_barrier, full_barrier;
	};

	bool SameBytes(const void* a, const void* b, size_t n) { return std::memcmp(a, b, n) == 0; }

	class GSStateTableDraw : public Fixture
	{
	protected:
		void Restart()
		{
			m_gs = nullptr;
			m_device = nullptr;
			g_gs_renderer->Destroy();
			g_gs_renderer.reset();
			g_gs_device->Destroy();
			g_gs_device.reset();
			BringUp();
		}

		/// One draw: `n` sprites of one colour and alpha, optionally blended, alpha-tested or textured.
		void Draw(int x, u8 alpha, bool blend, bool atest, bool textured, int n = 1)
		{
			Packet p;
			Environment(p, kFBP, PSMCT32);
			if (textured)
				Texture(p, kTBP, PSMCT32);

			GIFReg r = {};
			r.U64 = 0;
			r.ALPHA.A = 0;
			r.ALPHA.B = 1;
			r.ALPHA.C = 0;
			r.ALPHA.D = 1;
			p.Reg(GIF_A_D_REG_ALPHA_1, r);

			r.U64 = 0;
			r.TEST.ZTE = 1;
			r.TEST.ZTST = ZTST_ALWAYS;
			r.TEST.ATE = atest;
			r.TEST.ATST = ATST_GEQUAL;
			r.TEST.AREF = 0x40;
			p.Reg(GIF_A_D_REG_TEST_1, r);

			r.U64 = 0;
			r.RGBAQ.R = 0x40 + static_cast<u8>(x & 0x3F);
			r.RGBAQ.G = 0x30;
			r.RGBAQ.A = alpha;
			r.RGBAQ.Q = 1.0f;
			p.Reg(GIF_A_D_REG_RGBAQ, r);

			for (int i = 0; i < n; i++)
			{
				const int x0 = (x + i * 20) * 16;
				p.Vertex(x0, 16 * 16, 0, 0, 0);
				p.Vertex(x0 + 16 * 16, 48 * 16, 0, 256, 512);
			}

			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.ABE = blend;
			prim.TME = textured;
			prim.FST = 1;
			p.Send(*m_gs, prim);
		}

		/// Repeats a handful of register states with varied facts: alpha above, at and below 128, blended or not,
		/// alpha-tested, textured, several sprites.
		std::vector<Snap> Sequence()
		{
			std::vector<Snap> out;
			for (int pass = 0; pass < 3; pass++)
			{
				for (int i = 0; i < 12; i++)
				{
					const u8 alpha = (i % 3 == 0) ? 0x80 : (i % 3 == 1) ? 0x40 : 0xC0;
					Draw(10 + i * 30, alpha, (i & 1) != 0, (i & 2) != 0, (i & 4) != 0, 1 + (i & 3));
					out.push_back(Take());
				}
			}
			return out;
		}

		/// What the device was handed for the last draw.
		Snap Take() const
		{
			const CaptureDevice& d = *m_device;
			Snap s;
			std::memset(&s, 0, sizeof(s));
			s.draws = d.m_draws;
			s.ps = d.m_ps;
			s.cb_ps = d.m_cb_ps;
			s.cb_vs = d.m_cb_vs;
			s.blend = d.m_blend;
			s.colormask = d.m_colormask;
			s.depth = d.m_depth;
			s.alpha_test = d.m_alpha_test;
			s.destination_alpha = d.m_destination_alpha;
			s.one_barrier = d.m_require_one_barrier;
			s.full_barrier = d.m_require_full_barrier;
			return s;
		}

		/// An untextured triangle with the depth test GEQUAL, so that a depth buffer is bound whether or not the
		/// draw writes depth.
		void DrawZ(bool zmsk)
		{
			Packet p;
			Environment(p, kFBP, PSMCT32);
			GIFReg r = {};
			r.U64 = 0;
			r.ZBUF.ZBP = 0x100;
			r.ZBUF.PSM = PSMZ24;
			r.ZBUF.ZMSK = zmsk;
			p.Reg(GIF_A_D_REG_ZBUF_1, r);
			r.U64 = 0;
			r.TEST.ZTE = 1;
			r.TEST.ZTST = ZTST_GEQUAL;
			p.Reg(GIF_A_D_REG_TEST_1, r);
			p.Vertex(10 * 16, 16 * 16, 0x1000, 0, 0);
			p.Vertex(200 * 16, 20 * 16, 0x2000, 0, 0);
			p.Vertex(30 * 16, 180 * 16, 0x3000, 0, 0);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_TRIANGLELIST;
			prim.IIP = 1;
			p.Send(*m_gs, prim);
		}

		/// `draws` run with every draw derived, with the table on, and in check mode, each on a fresh renderer: the
		/// table on must hand the device what the derivation does, and check mode must find no entry that differs.
		/// Returns the derived arm's snapshots and leaves the table-on arm's register state count in `reg_states`.
		template <typename Draws>
		std::vector<Snap> ExpectTableExact(const Draws& draws, u32& reg_states)
		{
			const auto run = [&]() {
				std::vector<Snap> out;
				draws([&]() { out.push_back(Take()); });
				return out;
			};
			Restart();
			GSDrawRows::s_mode = GSDrawRows::Mode::Off;
			const std::vector<Snap> derived = run();

			Restart();
			GSDrawRows::s_mode = GSDrawRows::Mode::On;
			GSDrawRows::s_stats = false;
			GSDrawRows::stats = {};
			const std::vector<Snap> taken = run();
			reg_states = GSDrawRows::stats.reg_states;

			EXPECT_EQ(derived.size(), taken.size());
			for (size_t i = 0; i < std::min(derived.size(), taken.size()); i++)
			{
				const Snap& a = derived[i];
				const Snap& b = taken[i];
				EXPECT_EQ(a.draws, b.draws) << "draw " << i;
				EXPECT_TRUE(SameBytes(&a.ps, &b.ps, sizeof(a.ps))) << "draw " << i;
				EXPECT_TRUE(SameBytes(&a.blend, &b.blend, sizeof(a.blend))) << "draw " << i;
				EXPECT_TRUE(SameBytes(&a.colormask, &b.colormask, sizeof(a.colormask))) << "draw " << i;
				EXPECT_TRUE(SameBytes(&a.depth, &b.depth, sizeof(a.depth))) << "draw " << i;
				EXPECT_TRUE(SameBytes(&a.cb_ps, &b.cb_ps, sizeof(a.cb_ps))) << "draw " << i;
				EXPECT_TRUE(SameBytes(&a.cb_vs, &b.cb_vs, sizeof(a.cb_vs))) << "draw " << i;
			}

			Restart();
			GSDrawRows::s_mode = GSDrawRows::Mode::Check;
			GSDrawRows::stats = {};
			run();
			EXPECT_EQ(GSDrawRows::stats.check_mismatches, 0u);
			return derived;
		}

		void TearDown() override
		{
			GSDrawRows::s_mode = GSDrawRows::Mode::On;
			GSDrawRows::s_stats = false;
			GSDrawRows::stats = {};
			Fixture::TearDown();
		}
	};
} // namespace

TEST_F(GSStateTableDraw, AnEntryHandsTheDeviceWhatTheDerivationWould)
{
	for (const float scale : {1.0f, 2.0f})
	{
		GSConfig.UpscaleMultiplier = scale;
		if (!m_gs)
			BringUp();
		else
			Restart();

		GSDrawRows::s_mode = GSDrawRows::Mode::Off;
		const std::vector<Snap> derived = Sequence();

		Restart();
		GSDrawRows::s_mode = GSDrawRows::Mode::On;
		GSDrawRows::s_stats = true;
		GSDrawRows::stats = {};
		const std::vector<Snap> taken = Sequence();
		EXPECT_GT(GSDrawRows::stats.hits, 0u);

		ASSERT_EQ(derived.size(), taken.size());
		for (size_t i = 0; i < derived.size(); i++)
		{
			const Snap& a = derived[i];
			const Snap& b = taken[i];
			EXPECT_EQ(a.draws, b.draws) << "draw " << i << " scale " << scale;
			EXPECT_TRUE(SameBytes(&a.ps, &b.ps, sizeof(a.ps))) << "draw " << i << " scale " << scale;
			EXPECT_TRUE(SameBytes(&a.blend, &b.blend, sizeof(a.blend))) << "draw " << i << " scale " << scale;
			EXPECT_TRUE(SameBytes(&a.colormask, &b.colormask, sizeof(a.colormask))) << "draw " << i << " scale " << scale;
			EXPECT_TRUE(SameBytes(&a.depth, &b.depth, sizeof(a.depth))) << "draw " << i << " scale " << scale;
			EXPECT_EQ(a.alpha_test, b.alpha_test) << "draw " << i << " scale " << scale;
			EXPECT_EQ(a.destination_alpha, b.destination_alpha) << "draw " << i << " scale " << scale;
			EXPECT_EQ(a.one_barrier, b.one_barrier) << "draw " << i << " scale " << scale;
			EXPECT_EQ(a.full_barrier, b.full_barrier) << "draw " << i << " scale " << scale;
			// Every constant word, those the derivation did not write included: a hit leaves them as the previous
			// draw did, so the device gets the same bytes.
			EXPECT_TRUE(SameBytes(&a.cb_ps, &b.cb_ps, sizeof(a.cb_ps))) << "draw " << i << " scale " << scale;
			EXPECT_TRUE(SameBytes(&a.cb_vs, &b.cb_vs, sizeof(a.cb_vs))) << "draw " << i << " scale " << scale;
		}

		EXPECT_GT(GSDrawRows::stats.rows, 0u) << "scale " << scale;

		Restart();
		GSDrawRows::s_mode = GSDrawRows::Mode::Check;
		GSDrawRows::stats = {};
		Sequence();
		EXPECT_GT(GSDrawRows::stats.hits, 0u) << "scale " << scale;
		EXPECT_EQ(GSDrawRows::stats.check_mismatches, 0u) << "scale " << scale;
		EXPECT_EQ(GSDrawRows::stats.prep_mismatches, 0u) << "scale " << scale;
		EXPECT_GT(GSDrawRows::stats.row_checked, 0u) << "scale " << scale;
		EXPECT_EQ(GSDrawRows::stats.row_mismatches, 0u) << "scale " << scale;
	}
}

// A draw that samples the frame it draws into reads what the run wrote: it takes the full path, and the draw after
// it opens a new run.
TEST_F(GSStateTableDraw, ADrawThatSamplesItsOwnFrameIsNotARow)
{
	GSConfig.UpscaleMultiplier = 1.0f;
	BringUp();
	GSDrawRows::s_mode = GSDrawRows::Mode::On;
	GSDrawRows::s_stats = true;
	GSDrawRows::stats = {};

	// Textured, so not a memory clear; the second lands inside what the first made valid, so it is a row.
	Draw(10, 0x80, false, false, true);
	Draw(10, 0x80, false, false, true);
	const u64 rows_before = GSDrawRows::stats.rows;
	EXPECT_GT(rows_before, 0u);

	// The texture is the frame itself.
	Packet p;
	Environment(p, kFBP, PSMCT32);
	Texture(p, kFBP << 5, PSMCT32);
	p.Vertex(200 * 16, 16 * 16, 0, 0, 0);
	p.Vertex(216 * 16, 48 * 16, 0, 256, 512);
	GIFRegPRIM prim = {};
	prim.PRIM = GS_SPRITE;
	prim.TME = 1;
	prim.FST = 1;
	p.Send(*m_gs, prim);
	EXPECT_EQ(GSDrawRows::stats.rows, rows_before);
}

// A draw that writes a channel its target has never held valid makes it valid in the target upkeep a row skips, so it
// takes the full path (found by the row check on Burnout 3).
TEST_F(GSStateTableDraw, ADrawThatFirstWritesAChannelIsNotARow)
{
	GSConfig.UpscaleMultiplier = 1.0f;
	BringUp();
	GSDrawRows::s_mode = GSDrawRows::Mode::On;
	GSDrawRows::s_stats = true;
	GSDrawRows::stats = {};

	const auto draw = [this](u32 fbmsk) {
		Packet p;
		Environment(p, kFBP, PSMCT32);
		Texture(p, kTBP, PSMCT32);
		GIFReg r = {};
		r.FRAME.FBP = kFBP;
		r.FRAME.FBW = 10;
		r.FRAME.PSM = PSMCT32;
		r.FRAME.FBMSK = fbmsk;
		p.Reg(GIF_A_D_REG_FRAME_1, r);
		p.Vertex(10 * 16, 16 * 16, 0, 0, 0);
		p.Vertex(26 * 16, 48 * 16, 0, 256, 512);
		GIFRegPRIM prim = {};
		prim.PRIM = GS_SPRITE;
		prim.TME = 1;
		prim.FST = 1;
		p.Send(*m_gs, prim);
	};
	// Colour only, twice: the second is a row.
	draw(0xFF000000u);
	draw(0xFF000000u);
	const u64 rows = GSDrawRows::stats.rows;
	EXPECT_GT(rows, 0u);
	// The first draw to write alpha is not.
	draw(0u);
	EXPECT_EQ(GSDrawRows::stats.rows, rows);
}

// Two draws that differ only in ZBUF.ZMSK are two register states: an entry made by a draw that writes no depth must
// not be taken by one that does, nor the other way round.
TEST_F(GSStateTableDraw, DrawsThatDifferOnlyInTheDepthWriteMaskDoNotShareAnEntry)
{
	GSConfig.UpscaleMultiplier = 1.0f;
	BringUp();
	for (const bool first_masked : {true, false})
	{
		u32 reg_states = 0;
		const std::vector<Snap> derived = ExpectTableExact(
			[&](const auto& take) {
				for (int i = 0; i < 4; i++)
				{
					DrawZ(((i & 1) == 0) == first_masked);
					take();
				}
			},
			reg_states);
		ASSERT_EQ(derived.size(), 4u);
		for (size_t i = 0; i < derived.size(); i++)
			EXPECT_EQ(static_cast<bool>(derived[i].depth.zwe), ((i & 1) == 0) != first_masked) << "draw " << i << " first_masked " << first_masked;
		EXPECT_EQ(reg_states, 2u) << "first_masked " << first_masked;
	}
}

// An upload over the whole of the run's colour target frees it between two draws into the same frame. The run must
// stop naming it: with native scaling on, the next draw's row test read the freed target's downscaled flag before it
// checked that the target was still at the front of its list.
TEST_F(GSStateTableDraw, AnUploadThatFreesTheRunsTargetLeavesTheRunWithoutIt)
{
	GSConfig.UpscaleMultiplier = 2.0f;
	GSConfig.UserHacks_NativeScaling = GSNativeScaling::Normal;
	BringUp();
	GSDrawRows::s_mode = GSDrawRows::Mode::Check;
	GSDrawRows::s_stats = true;
	GSDrawRows::stats = {};

	// Textured, so not a memory clear; every texel coordinate the same, so not a draw native scaling scales.
	const auto draw = [this]() {
		Packet p;
		Environment(p, kFBP, PSMCT32);
		Texture(p, kTBP, PSMCT32);
		p.Vertex(10 * 16, 16 * 16, 0, 0, 0);
		p.Vertex(26 * 16, 48 * 16, 0, 0, 0);
		GIFRegPRIM prim = {};
		prim.PRIM = GS_SPRITE;
		prim.TME = 1;
		prim.FST = 1;
		p.Send(*m_gs, prim);
	};
	draw();
	draw();
	EXPECT_GT(GSDrawRows::stats.rows, 0u);
	const auto& targets = g_texture_cache->GetDst(GSTextureCache::RenderTarget);
	ASSERT_FALSE(targets.empty());
	const GSTextureCache::Target* const run_target = *targets.begin();
	ASSERT_EQ(run_target->m_TEX0.TBP0, kFBP << 5);
	const GSVector4i valid = run_target->m_valid;
	ASSERT_EQ(valid.x, 0);
	ASSERT_EQ(valid.y, 0);

	// Host to local, CT32, over the target's valid area.
	Packet p;
	GIFReg r = {};
	r.U64 = 0;
	r.BITBLTBUF.DBP = kFBP << 5;
	r.BITBLTBUF.DBW = 10;
	r.BITBLTBUF.DPSM = PSMCT32;
	p.Reg(GIF_A_D_REG_BITBLTBUF, r);
	r.U64 = 0;
	p.Reg(GIF_A_D_REG_TRXPOS, r);
	r.U64 = 0;
	r.TRXREG.RRW = valid.z;
	r.TRXREG.RRH = valid.w;
	p.Reg(GIF_A_D_REG_TRXREG, r);
	r.U64 = 0;
	r.TRXDIR.XDIR = 0;
	p.Reg(GIF_A_D_REG_TRXDIR, r);
	p.Send(*m_gs, GIFRegPRIM{});

	const u32 qwords = static_cast<u32>(valid.z * valid.w * 4 / 16);
	ASSERT_LT(qwords, 1u << 15); // NLOOP's width
	std::vector<GIFPackedReg> image(qwords + 1);
	GIFTag tag = {};
	tag.NLOOP = qwords;
	tag.EOP = 1;
	tag.FLG = GIF_FLG_IMAGE;
	std::memcpy(&image[0], &tag, sizeof(tag));
	m_gs->Transfer<0>(reinterpret_cast<const u8*>(image.data()), static_cast<u32>(image.size()));

	for (const GSTextureCache::Target* t : targets)
		ASSERT_NE(t, run_target) << "the upload was to free the run's target";

	draw();
	EXPECT_EQ(GSDrawRows::stats.row_freed_target, 0u);
	EXPECT_EQ(GSDrawRows::stats.row_mismatches, 0u);
}

// A readback from the run's colour target counts against it, and the next draw's target lookup resets the count. A row
// skips the lookup, so the draw after a readback takes the full path: otherwise a second readback reads the whole drawn
// area instead of what it asks for.
TEST_F(GSStateTableDraw, ADrawAfterAReadbackIsNotARow)
{
	GSConfig.UpscaleMultiplier = 1.0f;
	GSConfig.HWDownloadMode = GSHardwareDownloadMode::Enabled;
	BringUp();
	GSDrawRows::s_mode = GSDrawRows::Mode::On;
	GSDrawRows::s_stats = true;
	GSDrawRows::stats = {};

	Draw(10, 0x80, false, false, true);
	Draw(10, 0x80, false, false, true);
	const u64 rows = GSDrawRows::stats.rows;
	EXPECT_GT(rows, 0u);
	const GSTextureCache::Target* const rt = *g_texture_cache->GetDst(GSTextureCache::RenderTarget).begin();
	ASSERT_EQ(rt->m_TEX0.TBP0, kFBP << 5);

	GIFRegBITBLTBUF blit = {};
	blit.SBP = kFBP << 5;
	blit.SBW = 10;
	blit.SPSM = PSMCT32;
	m_gs->InvalidateLocalMem(blit, GSVector4i(10, 16, 18, 24));
	ASSERT_EQ(rt->readbacks_since_draw, 1);

	Draw(10, 0x80, false, false, true);
	EXPECT_EQ(GSDrawRows::stats.rows, rows);
	EXPECT_EQ(rt->readbacks_since_draw, 0);
}

// A depth target made from a colour target by a draw that writes no depth is not in use, and is never sampled from. The
// first draw that writes depth into it marks it in use in the target lookup a row skips, so that draw takes the full
// path (found by the row check on a Transformers report dump).
TEST_F(GSStateTableDraw, TheFirstDepthWriteIntoADepthTargetNotInUseIsNotARow)
{
	GSConfig.UpscaleMultiplier = 1.0f;
	BringUp();
	GSDrawRows::s_mode = GSDrawRows::Mode::On;
	GSDrawRows::s_stats = true;
	GSDrawRows::stats = {};

	// A colour target where DrawZ's depth buffer will be (ZBP 0x100).
	{
		Packet p;
		Environment(p, 0x100, PSMCT32);
		Texture(p, 0x3000, PSMCT32);
		p.Vertex(0, 0, 0, 0, 0);
		p.Vertex(256 * 16, 256 * 16, 0, 256, 512);
		GIFRegPRIM prim = {};
		prim.PRIM = GS_SPRITE;
		prim.TME = 1;
		prim.FST = 1;
		p.Send(*m_gs, prim);
	}
	DrawZ(true);
	const u64 rows_first = GSDrawRows::stats.rows;
	DrawZ(true);
	EXPECT_GT(GSDrawRows::stats.rows, rows_first) << "the second draw that writes no depth continues the run";
	const auto& dss = g_texture_cache->GetDst(GSTextureCache::DepthStencil);
	ASSERT_FALSE(dss.empty());
	const GSTextureCache::Target* const ds = *dss.begin();
	ASSERT_FALSE(ds->m_used);
	const u64 rows = GSDrawRows::stats.rows;

	DrawZ(false);
	EXPECT_EQ(GSDrawRows::stats.rows, rows);
	EXPECT_TRUE(ds->m_used);
}

// The target height cache keeps the size of each frame its draws have reached, and the target search grows it. A
// target made by a move holds more than the cache has seen at its address; draws into it in strips, each scissored to
// its own strip, then grow the cache one strip at a time. A row skips the search, so a strip that reaches past what the
// cache holds takes the full path (found by the row check on Shadow of the Colossus).
TEST_F(GSStateTableDraw, AStripPastTheHeightCachesSizeIsNotARow)
{
	GSConfig.UpscaleMultiplier = 1.0f;
	BringUp();
	GSDrawRows::s_mode = GSDrawRows::Mode::On;
	GSDrawRows::s_stats = true;
	GSDrawRows::stats = {};

	constexpr u32 kSourceFBP = 0x80;
	const auto sprite = [this](u32 fbp, int x0, int x1, int y0, int y1) {
		Packet p;
		Environment(p, fbp, PSMCT32);
		Texture(p, kTBP, PSMCT32);
		GIFReg r = {};
		r.U64 = 0;
		r.SCISSOR.SCAX0 = x0;
		r.SCISSOR.SCAX1 = x1 - 1;
		r.SCISSOR.SCAY0 = 0;
		r.SCISSOR.SCAY1 = 447;
		p.Reg(GIF_A_D_REG_SCISSOR_1, r);
		p.Vertex(x0 * 16, y0 * 16, 0, 0, 0);
		p.Vertex(x1 * 16, y1 * 16, 0, 256, 512);
		GIFRegPRIM prim = {};
		prim.PRIM = GS_SPRITE;
		prim.TME = 1;
		prim.FST = 1;
		p.Send(*m_gs, prim);
	};

	// A 256x64 target elsewhere, moved to the frame at the same position. A move that keeps its position makes its
	// target from the source's size and leaves the height cache alone.
	sprite(kSourceFBP, 0, 256, 0, 64);
	ASSERT_TRUE(g_texture_cache->Move(kSourceFBP << 5, 10, PSMCT32, 0, 1, kFBP << 5, 10, PSMCT32, 0, 1, 256, 63));
	EXPECT_EQ(g_texture_cache->PeekTargetHeight(kFBP << 5, 10, PSMCT32).w, 0);

	sprite(kFBP, 0, 64, 8, 40);
	EXPECT_EQ(g_texture_cache->PeekTargetHeight(kFBP << 5, 10, PSMCT32).x, 64);
	const u64 rows = GSDrawRows::stats.rows;

	// Inside the target, past the cache's width.
	sprite(kFBP, 64, 128, 8, 40);
	EXPECT_EQ(GSDrawRows::stats.rows, rows);
	EXPECT_EQ(g_texture_cache->PeekTargetHeight(kFBP << 5, 10, PSMCT32).x, 128);

	// Inside both: a row.
	sprite(kFBP, 64, 128, 8, 40);
	EXPECT_GT(GSDrawRows::stats.rows, rows);
}
