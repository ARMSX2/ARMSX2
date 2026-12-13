// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Seeded random sequences of texture cache work with check mode on (GSTextureCache::s_memo_check): textured and
// untextured draws over a few frames, depth buffers and textures that overlap, palette loads, host uploads over and
// beside the textures, local moves, invalidations by type, targets made at addresses others hold (two of one type
// at one block among them), and aging. Wherever
// the remembered lookup or invalidation would be taken, check mode runs the full one, and after every step nothing it
// compares may differ. A failure prints the seed and the shortest prefix of the sequence that still fails, with steps
// dropped while it keeps failing.

#include "gs_hw_draw_harness.h"

#include "GS/GSLocalMemory.h"
#include "GS/Renderers/HW/GSTextureCache.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace GSHWDrawHarness;

namespace
{
	struct Rng
	{
		u64 s;
		u64 Next()
		{
			u64 z = (s += 0x9E3779B97F4A7C15ull);
			z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
			z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
			return z ^ (z >> 31);
		}
		u32 Below(u32 n) { return static_cast<u32>(Next() % n); }
		template <typename T, size_t N>
		T Pick(const T (&a)[N]) { return a[Below(N)]; }
	};

	enum class Op : u8
	{
		Draw, ///< a sprite, textured or not
		Upload, ///< a host-to-local transfer
		Move, ///< a local-to-local transfer
		TypeInvalidate, ///< InvalidateVideoMemType, as a draw makes it
		MakeTarget, ///< a target made at an address, beside any already there
		Age, ///< a frame's aging
	};

	struct Step
	{
		Op op;
		// Draw: the frame
		u32 fbp, fpsm, zbp, zpsm, zwrite;
		// Draw: the texture (tme 0 is untextured)
		u32 tme, tbp, tbw, tpsm, tw, th, cbp, csa, cld, wms, wmt, minu, maxu, minv, maxv, ta0, aem, ta1;
		int x0, y0, x1, y1, u0, v0, u1, v1;
		// Upload, Move, TypeInvalidate, MakeTarget
		u32 dbp, dbw, dpsm, sbp, sbw, type, fbmsk, fill;
		int sx, sy, dx, dy, w, h;

		std::string Describe() const
		{
			char b[320];
			switch (op)
			{
				case Op::Draw:
					if (!tme)
						std::snprintf(b, sizeof(b), "fill  frame %x psm %x z %x/%x/%u rect %d,%d-%d,%d", fbp, fpsm, zbp, zpsm, zwrite, x0, y0, x1, y1);
					else
						std::snprintf(b, sizeof(b),
							"draw  frame %x psm %x z %x/%x/%u rect %d,%d-%d,%d tex %x bw %u psm %x %ux%u cbp %x csa %u cld %u clamp %u/%u u %u-%u v %u-%u texa %x/%u/%x uv %d,%d-%d,%d",
							fbp, fpsm, zbp, zpsm, zwrite, x0, y0, x1, y1, tbp, tbw, tpsm, 1u << tw, 1u << th, cbp, csa, cld, wms, wmt, minu, maxu,
							minv, maxv, ta0, aem, ta1, u0, v0, u1, v1);
					break;
				case Op::Upload:
					std::snprintf(b, sizeof(b), "upload %x bw %u psm %x at %d,%d %dx%d fill %x", dbp, dbw, dpsm, dx, dy, w, h, fill);
					break;
				case Op::Move:
					std::snprintf(b, sizeof(b), "move  %x bw %u -> %x bw %u psm %x %d,%d -> %d,%d %dx%d", sbp, sbw, dbp, dbw, dpsm, sx, sy, dx, dy, w, h);
					break;
				case Op::TypeInvalidate:
					std::snprintf(b, sizeof(b), "ivmt  type %u bp %x psm %x fbmsk %x", type, dbp, dpsm, fbmsk);
					break;
				case Op::MakeTarget:
					std::snprintf(b, sizeof(b), "target type %u bp %x bw %u psm %x %dx%d", type, dbp, dbw, dpsm, w, h);
					break;
				case Op::Age:
					std::snprintf(b, sizeof(b), "age");
					break;
			}
			return b;
		}
	};

	// Block addresses the steps share, so that textures, frames, depth buffers, palettes and transfers land on
	// each other: frames at pages 0x00, 0x40 and 0xC0 (blocks 0x0, 0x800 and 0x1800, which overlaps the second),
	// depth at block 0x2000, textures at their own blocks and on the frames.
	constexpr u32 kFrames[] = {0x00, 0x40, 0xC0};
	constexpr u32 kFramePsm[] = {PSMCT32, PSMCT32, PSMCT16, PSMCT24};
	constexpr u32 kZbp[] = {0x100, 0x100, 0x140};
	constexpr u32 kZPsm[] = {PSMZ32, PSMZ24, PSMZ16};
	constexpr u32 kTex[] = {0x3000, 0x3000, 0x3080, 0x3400, 0x3800, 0x800, 0x1800, 0x2000, 0x3C00};
	constexpr u32 kTexPsm[] = {PSMCT32, PSMCT32, PSMCT24, PSMCT16, PSMT8, PSMT8, PSMT4, PSMT8H, PSMT4HL};
	constexpr u32 kTbw[] = {1, 2, 4, 8, 8, 10, 16};
	constexpr u32 kClut[] = {0x3E00, 0x3E40, 0x3F00};
	constexpr u32 kBlocks[] = {0x0, 0x800, 0x1000, 0x1800, 0x2000, 0x3000, 0x3040, 0x3400, 0x3800, 0x3C00, 0x3E00, 0x3F00};
	constexpr u32 kXferPsm[] = {PSMCT32, PSMCT32, PSMCT16, PSMT8, PSMT4};
	// Targets made outside a draw sit at the draws' frame and depth buffers too, beside the targets the draws make
	// there, so that a type's list holds two targets at one block and its order decides which one a lookup or an
	// invalidation by type finds.
	constexpr u32 kMadeTargets[] = {0x0, 0x800, 0x1800, 0x2000, 0x2800, 0x1000, 0x3000, 0x3400, 0x3C00};

	std::vector<Step> Generate(u64 seed, size_t count)
	{
		Rng r{seed};
		// The sequence's textures: where, how wide, which format and size, which palette, how clamped, which TEXA,
		// and which texels a draw reads.
		static constexpr u32 kLooks = 5;
		Step looks[kLooks] = {};
		for (Step& t : looks)
		{
			t.tbp = r.Pick(kTex) + (r.Below(4) == 0 ? r.Below(4) * 32 : 0);
			t.tbw = r.Pick(kTbw);
			t.tpsm = r.Pick(kTexPsm);
			t.tw = 5 + r.Below(6);
			t.th = 5 + r.Below(6);
			t.cbp = r.Pick(kClut);
			t.csa = r.Below(3) == 0 ? r.Below(16) : 0;
			t.wms = r.Below(4);
			t.wmt = r.Below(4);
			t.minu = r.Below(4) * 32;
			t.maxu = t.minu + 32 + r.Below(4) * 32;
			t.minv = r.Below(4) * 32;
			t.maxv = t.minv + 32 + r.Below(4) * 32;
			t.ta0 = r.Below(2) ? 0x80 : 0;
			t.aem = r.Below(2);
			t.ta1 = r.Below(2) ? 0x80 : 0x40;
			t.u0 = static_cast<int>(r.Below(4) * 16);
			t.v0 = static_cast<int>(r.Below(4) * 16);
			t.u1 = t.u0 + static_cast<int>(16 + r.Below(8) * 32);
			t.v1 = t.v0 + static_cast<int>(16 + r.Below(8) * 32);
		}
		int last_draw = -1;
		std::vector<Step> steps;
		steps.reserve(count);
		for (size_t i = 0; i < count; i++)
		{
			Step s = {};
			const u32 k = r.Below(100);
			s.op = k < 55 ? Op::Draw : k < 72 ? Op::Upload : k < 80 ? Op::Move : k < 89 ? Op::TypeInvalidate : k < 94 ? Op::MakeTarget : Op::Age;
			switch (s.op)
			{
				case Op::Draw:
				{
					// Draws repeat: the last draw again, or one of the sequence's few textures over one of a few
					// rectangles, so that the remembered answers are asked for.
					if (last_draw >= 0 && r.Below(3) == 0)
					{
						s = steps[static_cast<size_t>(last_draw)];
						break;
					}
					const Step& look = looks[r.Below(kLooks)];
					s = look;
					s.op = Op::Draw;
					s.fbp = r.Pick(kFrames);
					s.fpsm = r.Pick(kFramePsm);
					s.zbp = r.Pick(kZbp);
					s.zpsm = r.Pick(kZPsm);
					s.zwrite = r.Below(4) == 0;
					s.tme = r.Below(5) != 0;
					static constexpr int kRects[][4] = {{0, 0, 64, 64}, {64, 0, 128, 32}, {0, 64, 256, 128}, {320, 192, 448, 320}, {0, 0, 640, 448}};
					const int* rc = kRects[r.Below(5)];
					s.x0 = rc[0];
					s.y0 = rc[1];
					s.x1 = rc[2];
					s.y1 = rc[3];
					s.cld = r.Below(3) == 0 ? 0 : 1;
					break;
				}
				case Op::Upload:
					s.dbp = r.Below(3) == 0 ? r.Pick(kClut) : r.Pick(kBlocks);
					s.dbw = r.Pick(kTbw);
					s.dpsm = r.Pick(kXferPsm);
					s.dx = static_cast<int>(r.Below(4) * 16);
					s.dy = static_cast<int>(r.Below(4) * 16);
					s.w = static_cast<int>(16 + r.Below(4) * 16);
					s.h = static_cast<int>(4 + r.Below(8) * 8);
					s.fill = static_cast<u32>(r.Next());
					break;
				case Op::Move:
					s.sbp = r.Pick(kBlocks);
					s.sbw = r.Pick(kTbw);
					s.dbp = r.Pick(kBlocks);
					s.dbw = r.Pick(kTbw);
					s.dpsm = r.Pick(kXferPsm);
					s.sx = static_cast<int>(r.Below(4) * 16);
					s.sy = static_cast<int>(r.Below(4) * 16);
					s.dx = static_cast<int>(r.Below(4) * 16);
					s.dy = static_cast<int>(r.Below(4) * 16);
					s.w = static_cast<int>(16 + r.Below(4) * 16);
					s.h = static_cast<int>(8 + r.Below(4) * 8);
					break;
				case Op::TypeInvalidate:
				{
					s.type = r.Below(2);
					const u32 where = r.Below(3);
					s.dbp = where == 0 ? r.Pick(kFrames) * 32 : where == 1 ? r.Pick(kMadeTargets) : r.Pick(kBlocks);
					s.dpsm = r.Pick(kFramePsm);
					s.fbmsk = r.Below(3) == 0 ? 0xFF000000u : r.Below(2) ? 0u : 0x00FFFFFFu;
					break;
				}
				case Op::MakeTarget:
					s.type = r.Below(3) == 0 ? 1 : 0;
					s.dbp = r.Pick(kMadeTargets);
					s.dbw = r.Pick(kTbw);
					s.dpsm = s.type ? r.Pick(kZPsm) : r.Pick(kFramePsm);
					s.w = static_cast<int>(64 + r.Below(4) * 64);
					s.h = static_cast<int>(64 + r.Below(4) * 64);
					break;
				case Op::Age:
					break;
			}
			if (s.op == Op::Draw)
				last_draw = static_cast<int>(i);
			steps.push_back(s);
		}
		return steps;
	}

	/// What check mode counts as a remembered answer that the full one contradicted.
	u64 Moved(const GSTextureCache::MemoStats& m)
	{
		return m.pointer_diffs + m.moved_gen + m.moved_source + m.moved_targets + m.moved_held + m.ivm_moved + m.ivmt_moved;
	}

	class GSTextureMemoSequence : public Fixture
	{
	protected:
		void TearDown() override
		{
			GSTextureCache::s_memo_check = false;
			Fixture::TearDown();
		}

		/// A fresh renderer and texture cache, with the texture preloading the sequence asks for.
		void Restart(TexturePreloadingLevel preload)
		{
			Fixture::TearDown();
			Fixture::SetUp();
			GSConfig.UpscaleMultiplier = 1.0f;
			GSConfig.TexturePreloading = preload;
			GSTextureCache::s_memo_check = true;
			GSTextureCache::s_memo_stats = {};
			BringUp();
		}

		void DoDraw(const Step& s)
		{
			Packet p;
			Environment(p, s.fbp, s.fpsm);
			GIFReg reg = {};
			reg.ZBUF.ZBP = s.zbp;
			reg.ZBUF.PSM = s.zpsm & 0xF;
			reg.ZBUF.ZMSK = s.zwrite ? 0 : 1;
			p.Reg(GIF_A_D_REG_ZBUF_1, reg);
			if (s.tme)
			{
				reg.U64 = 0;
				reg.TEX0.TBP0 = s.tbp;
				reg.TEX0.TBW = s.tbw;
				reg.TEX0.PSM = s.tpsm;
				reg.TEX0.TW = s.tw;
				reg.TEX0.TH = s.th;
				reg.TEX0.TCC = 1;
				reg.TEX0.TFX = TFX_DECAL;
				reg.TEX0.CBP = s.cbp;
				reg.TEX0.CPSM = PSMCT32;
				reg.TEX0.CSA = s.csa;
				reg.TEX0.CLD = s.cld;
				p.Reg(GIF_A_D_REG_TEX0_1, reg);
				reg.U64 = 0;
				p.Reg(GIF_A_D_REG_TEX1_1, reg);
				reg.U64 = 0;
				reg.CLAMP.WMS = s.wms;
				reg.CLAMP.WMT = s.wmt;
				reg.CLAMP.MINU = s.minu;
				reg.CLAMP.MAXU = s.maxu;
				reg.CLAMP.MINV = s.minv;
				reg.CLAMP.MAXV = s.maxv;
				p.Reg(GIF_A_D_REG_CLAMP_1, reg);
				reg.U64 = 0;
				reg.TEXA.TA0 = s.ta0;
				reg.TEXA.AEM = s.aem;
				reg.TEXA.TA1 = s.ta1;
				p.Reg(GIF_A_D_REG_TEXA, reg);
			}
			p.Vertex(s.x0 * 16, s.y0 * 16, 1, s.u0 * 16, s.v0 * 16);
			p.Vertex(s.x1 * 16, s.y1 * 16, 1, s.u1 * 16, s.v1 * 16);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.TME = s.tme;
			prim.FST = 1;
			p.Send(*m_gs, prim);
		}

		void Transfer(const Step& s, u32 dir)
		{
			GIFReg reg = {};
			std::vector<GIFPackedReg> buf;
			const auto ad = [&buf](u8 addr, const GIFReg& r) {
				GIFPackedReg q = {};
				q.A_D.DATA = r.U64;
				q.A_D.ADDR = addr;
				buf.push_back(q);
			};
			GIFTag tag = {};
			tag.NLOOP = 4;
			tag.EOP = dir == 2 ? 1 : 0;
			tag.FLG = GIF_FLG_PACKED;
			tag.NREG = 1;
			tag.REGS = GIF_REG_A_D;
			GIFPackedReg t = {};
			std::memcpy(&t, &tag, sizeof(t));
			buf.push_back(t);

			reg.BITBLTBUF.SBP = s.sbp;
			reg.BITBLTBUF.SBW = s.sbw;
			reg.BITBLTBUF.SPSM = s.dpsm;
			reg.BITBLTBUF.DBP = s.dbp;
			reg.BITBLTBUF.DBW = s.dbw;
			reg.BITBLTBUF.DPSM = s.dpsm;
			ad(GIF_A_D_REG_BITBLTBUF, reg);
			reg.U64 = 0;
			reg.TRXPOS.SSAX = s.sx;
			reg.TRXPOS.SSAY = s.sy;
			reg.TRXPOS.DSAX = s.dx;
			reg.TRXPOS.DSAY = s.dy;
			ad(GIF_A_D_REG_TRXPOS, reg);
			reg.U64 = 0;
			reg.TRXREG.RRW = s.w;
			reg.TRXREG.RRH = s.h;
			ad(GIF_A_D_REG_TRXREG, reg);
			reg.U64 = 0;
			reg.TRXDIR.XDIR = dir;
			ad(GIF_A_D_REG_TRXDIR, reg);

			if (dir == 0)
			{
				const u32 bytes = static_cast<u32>(s.w * s.h) * GSLocalMemory::m_psm[s.dpsm].trbpp / 8;
				const u32 qwords = (bytes + 15) / 16;
				GIFTag img = {};
				img.NLOOP = qwords;
				img.EOP = 1;
				img.FLG = GIF_FLG_IMAGE;
				std::memcpy(&t, &img, sizeof(t));
				buf.push_back(t);
				u32 v = s.fill;
				for (u32 q = 0; q < qwords; q++)
				{
					GIFPackedReg d = {};
					for (u32& w : d.U32)
						w = (v = v * 1664525u + 1013904223u);
					buf.push_back(d);
				}
			}
			m_gs->Transfer<0>(reinterpret_cast<const u8*>(buf.data()), static_cast<u32>(buf.size()));
		}

		void Do(const Step& s)
		{
			switch (s.op)
			{
				case Op::Draw:
					DoDraw(s);
					break;
				case Op::Upload:
					Transfer(s, 0);
					break;
				case Op::Move:
					Transfer(s, 2);
					break;
				case Op::TypeInvalidate:
					g_texture_cache->InvalidateVideoMemType(static_cast<int>(s.type), s.dbp, s.dpsm, s.fbmsk);
					break;
				case Op::MakeTarget:
				{
					GIFRegTEX0 t = {};
					t.TBP0 = s.dbp;
					t.TBW = s.dbw;
					t.PSM = s.dpsm;
					g_texture_cache->CreateTarget(t, GSVector2i(s.w, s.h), GSVector2i(s.w, s.h), 1.0f, static_cast<int>(s.type), true, 0,
						false, false, false);
					break;
				}
				case Op::Age:
					g_texture_cache->IncAge();
					break;
			}
		}

		/// Runs `steps` on a fresh cache. Returns the index of the first step after which check mode found a
		/// difference, or -1; adds what check mode compared to `checked`.
		int Run(const std::vector<Step>& steps, TexturePreloadingLevel preload, u64* checked = nullptr)
		{
			Restart(preload);
			int failed = -1;
			for (size_t i = 0; i < steps.size(); i++)
			{
				Do(steps[i]);
				if (Moved(GSTextureCache::s_memo_stats) != 0)
				{
					failed = static_cast<int>(i);
					break;
				}
			}
			if (checked)
			{
				const GSTextureCache::MemoStats& m = GSTextureCache::s_memo_stats;
				checked[0] += m.checked;
				checked[1] += m.ivm_checked;
				checked[2] += m.ivmt_checked;
			}
			return failed;
		}

		/// The shortest failing sequence found by dropping steps one at a time from the failing prefix.
		std::vector<Step> Shrink(std::vector<Step> steps, TexturePreloadingLevel preload)
		{
			int replays = 0;
			for (bool dropped = true; dropped && replays < 3000;)
			{
				dropped = false;
				for (size_t i = steps.size(); i-- > 0 && replays < 3000;)
				{
					std::vector<Step> fewer = steps;
					fewer.erase(fewer.begin() + static_cast<std::ptrdiff_t>(i));
					replays++;
					const int f = Run(fewer, preload);
					if (f >= 0)
					{
						fewer.resize(static_cast<size_t>(f) + 1);
						steps = std::move(fewer);
						dropped = true;
					}
				}
			}
			return steps;
		}

		/// Runs `seeds` sequences of `count` steps from `first_seed` on; fails with the shortest sequence of the first
		/// seed that fails.
		void RunSeeds(u64 first_seed, u32 seeds, size_t count)
		{
			static constexpr TexturePreloadingLevel kPreload[] = {
				TexturePreloadingLevel::Full, TexturePreloadingLevel::Partial, TexturePreloadingLevel::Off};
			u64 checked[3] = {};
			for (u64 seed = first_seed; seed < first_seed + seeds; seed++)
			{
				const TexturePreloadingLevel preload = kPreload[seed % 3];
				const std::vector<Step> steps = Generate(seed, count);
				const int f = Run(steps, preload, checked);
				if (f < 0)
					continue;

				const GSTextureCache::MemoStats first = GSTextureCache::s_memo_stats;
				const std::vector<Step> shortest = Shrink(std::vector<Step>(steps.begin(), steps.begin() + f + 1), preload);
				Run(shortest, preload);
				const GSTextureCache::MemoStats& m = GSTextureCache::s_memo_stats;
				std::string text;
				for (size_t i = 0; i < shortest.size(); i++)
					text += "  " + std::to_string(i) + ": " + shortest[i].Describe() + "\n";
				ADD_FAILURE() << "seed " << seed << " (texture preloading " << static_cast<int>(preload) << "): check mode found a difference after step "
							  << f << " of " << count << " (pointer " << first.pointer_diffs << ", generation " << first.moved_gen
							  << ", source " << first.moved_source << ", targets " << first.moved_targets << ", held " << first.moved_held
							  << ", invalidation " << first.ivm_moved << ", by type " << first.ivmt_moved << ").\n"
							  << "Shortest failing sequence (" << shortest.size() << " steps; pointer " << m.pointer_diffs << ", generation "
							  << m.moved_gen << ", source " << m.moved_source << ", targets " << m.moved_targets << ", held "
							  << m.moved_held << ", invalidation " << m.ivm_moved << ", by type " << m.ivmt_moved << "):\n"
							  << text;
				return;
			}
			// The sequences must reach the remembered answers, or they test nothing.
			EXPECT_GT(checked[0], 0u);
			EXPECT_GT(checked[1], 0u);
			EXPECT_GT(checked[2], 0u);
			std::printf("[          ] %u seeds of %zu steps: %llu lookups, %llu invalidations and %llu invalidations by type checked\n",
				seeds, count, static_cast<unsigned long long>(checked[0]), static_cast<unsigned long long>(checked[1]),
				static_cast<unsigned long long>(checked[2]));
		}
	};
} // namespace

TEST_F(GSTextureMemoSequence, RandomSequencesFindNothingMoved)
{
	RunSeeds(1, 100, 200);
}

// The same over many more seeds and longer sequences; run it by name.
TEST_F(GSTextureMemoSequence, DISABLED_Soak)
{
	RunSeeds(1000, 20000, 400);
}
