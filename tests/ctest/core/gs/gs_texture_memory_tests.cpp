// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Pins how the texture cache counts the memory of its textures.
//
// GSTexture::GetMemUsage is what a texture's levels take in its own format. The cache keeps one counter for the
// textures its targets own and one for the textures and palettes its sources own. A texture that goes from one owner
// to the other, or is replaced by one of another size, has to move its bytes with it: a counter that is short by a
// texture passes below zero when the texture goes, and shows as millions of terabytes.

#include "gs_hw_draw_harness.h"

#include "GS/Renderers/HW/GSTextureCache.h"

#include <set>

using namespace GSHWDrawHarness;

namespace
{
	using Format = GSTexture::Format;

	TEST(GSTextureMemory, ATextureTakesWhatItsLevelsTakeInItsFormat)
	{
		struct Case
		{
			Format format;
			int width, height, levels;
			u64 bytes;
		};
		static constexpr Case cases[] = {
			{Format::Color, 64, 32, 1, 64 * 32 * 4},
			{Format::DepthStencil, 64, 32, 1, 64 * 32 * 4},
			{Format::UNorm8, 64, 32, 1, 64 * 32},
			{Format::UInt16, 64, 32, 1, 64 * 32 * 2},
			{Format::ColorHDR, 64, 32, 1, 64 * 32 * 8},
			{Format::ColorClip, 64, 32, 1, 64 * 32 * 8},
			// Blocks of 4x4 texels in 8 or 16 bytes. A part of a block at an edge takes the whole block.
			{Format::BC1, 64, 64, 1, 16 * 16 * 8},
			{Format::BC7, 64, 64, 1, 16 * 16 * 16},
			{Format::BC7, 66, 61, 1, 17 * 16 * 16},
			// 16 bytes for a block of any size.
			{Format::ASTC4x4, 64, 64, 1, 16 * 16 * 16},
			{Format::ASTC8x5, 64, 64, 1, 8 * 13 * 16},
			{Format::ASTC12x12, 64, 64, 1, 6 * 6 * 16},
			// Each level is half the one above it each way, and at least one texel, or one block.
			{Format::Color, 64, 64, 7, (4096 + 1024 + 256 + 64 + 16 + 4 + 1) * 4},
			{Format::Color, 8, 2, 4, (16 + 4 + 2 + 1) * 4},
			{Format::BC7, 64, 64, 7, (256 + 64 + 16 + 4 + 1 + 1 + 1) * 16},
			{Format::Color, 16384, 16384, 1, 1ull << 30},
		};
		for (const Case& c : cases)
		{
			SCOPED_TRACE(testing::Message() << GSTexture::GetFormatName(c.format) << " " << c.width << "x" << c.height << ", " << c.levels << " levels");
			EXPECT_EQ(GSTextureNone(GSTexture::Texture, c.width, c.height, c.levels, c.format).GetMemUsage(), c.bytes);
		}
	}

	class GSTextureMemoryCounters : public Fixture
	{
	protected:
		static constexpr auto kColor = GSTextureCache::RenderTarget;
		static constexpr auto kDepth = GSTextureCache::DepthStencil;
		static constexpr u32 kBlock = 0xA00;
		static constexpr u64 kPaletteBytes = 256 * 4;

		void SetUp() override
		{
			Fixture::SetUp();
			GSConfig.UpscaleMultiplier = 1.0f;
		}

		static GIFRegTEX0 Tex0(u32 bp, u32 psm)
		{
			GIFRegTEX0 tex0 = GIFRegTEX0::Create(bp, 10, psm);
			tex0.TW = 8;
			tex0.TH = 7;
			tex0.TCC = 1;
			return tex0;
		}

		static GSTextureCache::Target* MakeTarget(u32 bp, u32 psm, int height, int type = kColor)
		{
			GSTextureCache::Target* const t = GSTextureCache::Target::Create(Tex0(bp, psm), 640, height, 1.0f, type, true);
			if (t)
			{
				t->UpdateValidity(GSVector4i(0, 0, 640, height));
				t->m_used = t->m_valid_rgb = t->m_valid_alpha_high = t->m_valid_alpha_low = true;
			}
			return t;
		}

		/// Makes `src`, which the test holds as a draw does, read `t`'s texture in place.
		static void ReadInPlace(GSTextureCache::Source& src, GSTextureCache::Target* t)
		{
			src.m_target = src.m_target_direct = src.m_shared_texture = true;
			src.m_from_target = t;
			src.m_from_target_TEX0 = t->m_TEX0;
			src.m_texture = t->m_texture;
			src.m_unscaled_size = t->GetUnscaledSize();
		}

		/// An 8-bit texture at the block of a colour target: its texels come out of the target's words, so the source
		/// has a texture of its own.
		static GSTextureCache::Source* LookupEightBit(u32 bp)
		{
			GIFRegCLAMP clamp = {};
			clamp.WMS = CLAMP_CLAMP;
			clamp.WMT = CLAMP_CLAMP;
			GIFRegFRAME frame = {};
			frame.FBP = 0x180;
			frame.FBW = 10;
			return g_texture_cache->LookupSource(true, Tex0(bp, PSMT8), GIFRegTEXA{}, clamp, GSVector4i(0, 0, 256, 128), nullptr,
				false, false, frame);
		}

		/// The counters hold what the targets and the sources own. `held` is a source the test holds.
		static void ExpectCountersMatch(const GSTextureCache::Source* held = nullptr)
		{
			u64 targets = 0;
			for (const int type : {kColor, kDepth})
			{
				for (GSTextureCache::Target* t : g_texture_cache->GetDst(type))
					targets += t->GetTexture()->GetMemUsage();
			}

			std::set<const GSTexture*> owned;
			const auto add = [&owned](const GSTextureCache::Source* s) {
				if (!s->m_shared_texture && !s->m_from_hash_cache)
					owned.insert(s->m_texture);
				if (s->m_palette)
					owned.insert(s->m_palette);
			};
			for (const GSTextureCache::Source* s : g_texture_cache->GetSources())
				add(s);
			if (held)
				add(held);
			u64 sources = 0;
			for (const GSTexture* tex : owned)
				sources += tex->GetMemUsage();

			EXPECT_EQ(g_texture_cache->GetTargetMemoryUsage(), targets);
			EXPECT_EQ(g_texture_cache->GetSourceMemoryUsage(), sources);
		}

		static void RemoveTargets()
		{
			for (const int type : {kColor, kDepth})
			{
				while (!g_texture_cache->GetDst(type).empty())
					g_texture_cache->RemoveTarget(*g_texture_cache->GetDst(type).begin());
			}
		}

		/// Every source goes when no draw has read it for this long.
		static void AgeSourcesOut()
		{
			for (int frame = 0; frame < 40 && !g_texture_cache->GetSources().empty(); frame++)
				g_texture_cache->IncAge();
			ASSERT_TRUE(g_texture_cache->GetSources().empty());
		}
	};

	// The target a draw reads is deleted while the draw still holds its source, which takes the target's texture.
	TEST_F(GSTextureMemoryCounters, ATextureTakenFromADeletedTargetMovesToTheSources)
	{
		BringUp();
		GSTextureCache::Target* const t = MakeTarget(kBlock, PSMCT32, 256);
		ASSERT_NE(t, nullptr);
		{
			GSTextureCache::Source src(Tex0(kBlock, PSMCT32), GIFRegTEXA{});
			ReadInPlace(src, t);
			g_texture_cache->InvalidateSourcesFromTarget(t, &src);
			g_texture_cache->RemoveTarget(t);
			ASSERT_FALSE(src.m_shared_texture);
			ASSERT_NE(src.m_texture, nullptr);
			ExpectCountersMatch(&src);
		}
		EXPECT_EQ(g_texture_cache->GetTargetMemoryUsage(), 0u);
		EXPECT_EQ(g_texture_cache->GetSourceMemoryUsage(), 0u);
	}

	TEST_F(GSTextureMemoryCounters, AnIndexedCopyInsideATargetIsReusedUntilItsPagesAreWritten)
	{
		GSConfig.UserHacks_TextureInsideRt = GSTextureInRtMode::InsideTargets;
		BringUp();
		GSTextureCache::Target* const t = GSTextureCache::Target::Create(
			GIFRegTEX0::Create(0x3800, 8, PSMCT32), 512, 256, 1.0f, kColor, true);
		ASSERT_NE(t, nullptr);
		t->UpdateValidity(GSVector4i(0, 0, 512, 256));
		t->m_used = t->m_valid_rgb = t->m_valid_alpha_high = t->m_valid_alpha_low = true;

		// Six pages across and two rows down is (384, 64) in the target and (768, 128) in the copy.
		GIFRegTEX0 tex = GIFRegTEX0::Create(0x3ac0, 16, PSMT8);
		tex.TW = 10;
		tex.TH = 9;
		GIFRegCLAMP clamp = {};
		clamp.WMS = clamp.WMT = CLAMP_REGION_REPEAT;
		clamp.MINU = clamp.MINV = 127;
		GIFRegFRAME frame = {};
		frame.FBP = 0x1c00 >> 5;
		frame.FBW = 8;
		const auto lookup = [&]() {
			return g_texture_cache->LookupSource(true, tex, GIFRegTEXA{}, clamp, GSVector4i(0, 0, 128, 128), nullptr,
				false, false, frame);
		};
		const auto write_page = [&](u32 bp) {
			g_texture_cache->InvalidateVideoMem(m_gs->m_mem.GetOffset(bp, 8, PSMCT32), GSVector4i(0, 0, 64, 32), false);
		};

		GSTextureCache::Source* const src = lookup();
		ASSERT_NE(src, nullptr);
		ASSERT_EQ(src->m_from_target, t);
		ASSERT_FALSE(src->m_shared_texture);
		EXPECT_EQ(src->m_region.GetMinX(), 768);
		EXPECT_EQ(src->m_region.GetMinY(), 128);
		const u64 bytes = g_texture_cache->GetSourceMemoryUsage();
		write_page(frame.Block());
		tex.CBP = 0x100;
		EXPECT_EQ(lookup(), src);
		EXPECT_EQ(g_texture_cache->GetSourceMemoryUsage(), bytes);

		// The second sampled page is one target row after the first.
		write_page(0x3bc0);
		EXPECT_TRUE(g_texture_cache->GetSources().empty());
		ASSERT_NE(lookup(), nullptr);
		write_page(0x3ac0);
		EXPECT_TRUE(g_texture_cache->GetSources().empty());
	}

	// A one-page texture can have a narrower pitch than the target. The converted image
	// still has ten pages per row. On a 16-bit target only the horizontal offset doubles.
	TEST_F(GSTextureMemoryCounters, AnIndexedCopyUsesTheTargetPageStride)
	{
		GSConfig.UserHacks_TextureInsideRt = GSTextureInRtMode::InsideTargets;
		BringUp();
		GSTextureCache::Target* const t = MakeTarget(0x3800, PSMCT16, 384);
		ASSERT_NE(t, nullptr);
		GIFRegTEX0 tex = GIFRegTEX0::Create(0x3ec0, 2, PSMT8);
		tex.TW = 7;
		tex.TH = 6;
		const GSTextureCache::Source* const src = g_texture_cache->LookupSource(true, tex, GIFRegTEXA{}, GIFRegCLAMP{},
			GSVector4i(0, 0, 128, 64), nullptr, false, false, GIFRegFRAME{});
		ASSERT_NE(src, nullptr);
		ASSERT_EQ(src->m_from_target, t);
		EXPECT_EQ(src->m_region.GetMinX(), 512);
		EXPECT_EQ(src->m_region.GetMinY(), 320);
		std::set<u32> pages;
		src->m_pages.loopPages([&](u32 page) { pages.insert(page); });
		EXPECT_EQ(pages, std::set<u32>{static_cast<u32>(tex.TBP0) >> 5});
	}

	// The conversion shader can repack a target into a different number of pages per row.
	TEST_F(GSTextureMemoryCounters, AnIndexedCopyAtTheTargetBaseUsesTheTexturePageStride)
	{
		BringUp();
		for (u32 psm : {PSMCT32, PSMCT16})
		{
			const u32 bp = (psm == PSMCT32) ? 0x800 : 0x2000;
			GSTextureCache::Target* const t = MakeTarget(bp, psm, 192);
			ASSERT_NE(t, nullptr);
			for (u32 tbw : {8u, 20u})
			{
				SCOPED_TRACE(::testing::Message() << "target PSM " << psm << " texture TBW " << tbw);
				GIFRegTEX0 tex = GIFRegTEX0::Create(bp, tbw, PSMT8);
				tex.TW = tex.TH = 7;
				const auto lookup = [&]() {
					return g_texture_cache->LookupSource(true, tex, GIFRegTEXA{}, GIFRegCLAMP{},
						GSVector4i(0, 0, 128, 128), nullptr, false, false, GIFRegFRAME{});
				};
				const auto* src = lookup();
				ASSERT_NE(src, nullptr);
				ASSERT_EQ(src->m_from_target, t);
				ASSERT_FALSE(src->m_shared_texture);

				// The copy spans two 128x64 pages, one per row. The page to the right is outside it.
				const auto write_page = [&](u32 page) {
					g_texture_cache->InvalidateVideoMem(m_gs->m_mem.GetOffset(bp + page * 32, 10, psm),
						GSVector4i(0, 0, 64, GSLocalMemory::m_psm[psm].pgs.y), false);
				};
				write_page(1);
				EXPECT_FALSE(g_texture_cache->GetSources().empty());
				ASSERT_NE(lookup(), nullptr);
				write_page(tbw / 2);
				EXPECT_TRUE(g_texture_cache->GetSources().empty());
			}
		}
	}

	TEST_F(GSTextureMemoryCounters, AConvertedCopyThatOutlivesItsTargetGivesItsBytesBack)
	{
		BringUp();
		GSTextureCache::Target* const t = MakeTarget(kBlock, PSMCT32, 256);
		ASSERT_NE(t, nullptr);
		GSTextureCache::Source* const src = LookupEightBit(kBlock);
		ASSERT_NE(src, nullptr);
		ASSERT_EQ(src->m_from_target, t);
		ASSERT_FALSE(src->m_shared_texture);

		g_texture_cache->InvalidateSourcesFromTarget(t, src);
		g_texture_cache->RemoveTarget(t);
		ASSERT_EQ(g_texture_cache->GetSources().count(src), 1u);
		ExpectCountersMatch();

		AgeSourcesOut();
		EXPECT_EQ(g_texture_cache->GetTargetMemoryUsage(), 0u);
		EXPECT_EQ(g_texture_cache->GetSourceMemoryUsage(), kPaletteBytes);
	}

	// The renderer gives a source another texture of its own, here one of another size, and later the target's.
	TEST_F(GSTextureMemoryCounters, AConvertedCopyThatIsReplacedGivesItsBytesBack)
	{
		BringUp();
		GSTextureCache::Target* const t = MakeTarget(kBlock, PSMCT32, 256);
		ASSERT_NE(t, nullptr);
		GSTextureCache::Source* const src = LookupEightBit(kBlock);
		ASSERT_NE(src, nullptr);
		ASSERT_FALSE(src->m_shared_texture);

		GSTexture* const other = g_gs_device->CreateTexture(256, 192, 1, src->m_texture->GetFormat());
		ASSERT_NE(other, nullptr);
		g_texture_cache->ReplaceSourceTexture(src, other, 1.0f, GSVector2i(256, 192), nullptr, false);
		ExpectCountersMatch();
		g_texture_cache->ReplaceSourceTexture(src, t->m_texture, 1.0f, t->GetUnscaledSize(), nullptr, true);
		ExpectCountersMatch();

		AgeSourcesOut();
		RemoveTargets();
		EXPECT_EQ(g_texture_cache->GetTargetMemoryUsage(), 0u);
		EXPECT_EQ(g_texture_cache->GetSourceMemoryUsage(), kPaletteBytes);
	}

	// A draw turns the 32-bit target it reads into a 16-bit one: the target gets a texture twice as tall and the source
	// keeps the old one.
	TEST_F(GSTextureMemoryCounters, ATextureTakenFromAConvertedTargetMovesToTheSources)
	{
		BringUp();
		for (const int height : {224, 256})
		{
			// Part of the texture goes through CreateCompatible, all of it through ResizeTexture.
			SCOPED_TRACE(height);
			GSTextureCache::Target* const t = GSTextureCache::Target::Create(Tex0(kBlock, PSMCT32), 640, 256, 1.0f, kColor, true);
			ASSERT_NE(t, nullptr);
			const GSVector4i valid(0, 0, 640, height);
			t->UpdateValidity(valid);
			t->m_used = t->m_valid_rgb = true;
			{
				GSTextureCache::Source src(Tex0(kBlock, PSMCT32), GIFRegTEXA{});
				ReadInPlace(src, t);
				GSTexture* const old = t->m_texture;
				ASSERT_EQ(g_texture_cache->LookupDrawTarget(Tex0(kBlock, PSMCT16), GSVector2i(640, 512), 1.0f, kColor, true, 0, false,
							  true, true, valid, false, false, false, &src),
					t);
				ASSERT_EQ(src.m_texture, old);
				ASSERT_FALSE(src.m_shared_texture);
				ASSERT_NE(t->m_texture, old);
				ExpectCountersMatch(&src);
			}
			RemoveTargets();
			EXPECT_EQ(g_texture_cache->GetTargetMemoryUsage(), 0u);
			EXPECT_EQ(g_texture_cache->GetSourceMemoryUsage(), 0u);
		}
	}

	// A new depth buffer reaches over the first rows of the target the draw reads: the target moves down past them, onto
	// a texture of its own, and the source keeps the old one.
	TEST_F(GSTextureMemoryCounters, ATextureTakenFromATargetANewDepthBufferCutsMovesToTheSources)
	{
		BringUp();
		GSTextureCache::Target* const t = MakeTarget(kBlock, PSMCT32, 256);
		ASSERT_NE(t, nullptr);
		{
			GSTextureCache::Source src(Tex0(kBlock, PSMCT32), GIFRegTEXA{});
			ReadInPlace(src, t);
			GSTexture* const old = t->m_texture;
			// The target's block is 256 rows below block 0.
			const GSVector2i size(640, 256 + 64);
			ASSERT_NE(g_texture_cache->CreateTarget(Tex0(0, PSMZ32), size, size, 1.0f, kDepth, true, 0, false, false, true,
						  GSVector4i::zero(), &src),
				nullptr);
			ASSERT_NE(t->m_texture, old);
			ASSERT_EQ(src.m_texture, old);
			ASSERT_FALSE(src.m_shared_texture);
			ExpectCountersMatch(&src);
		}
		RemoveTargets();
		EXPECT_EQ(g_texture_cache->GetTargetMemoryUsage(), 0u);
		EXPECT_EQ(g_texture_cache->GetSourceMemoryUsage(), 0u);
	}

	// A draw reads the 32-bit frame it draws to as a 16-bit texture: the source gets a copy twice as tall.
	TEST_F(GSTextureMemoryCounters, ACopyOfTheFrameInAnotherDepthMovesToTheSources)
	{
		BringUp();
		GSTextureCache::Target* const t = MakeTarget(kBlock, PSMCT32, 448);
		ASSERT_NE(t, nullptr);

		Packet p;
		Environment(p, kBlock / 32, PSMCT32);
		Texture(p, kBlock, PSMCT16);
		GIFReg tex0 = {};
		tex0.TEX0 = Tex0(kBlock, PSMCT16);
		tex0.TEX0.TW = 10;
		tex0.TEX0.TH = 10;
		tex0.TEX0.TFX = TFX_DECAL;
		p.Reg(GIF_A_D_REG_TEX0_1, tex0);
		p.Vertex(0, 0, 0x1000, 0, 0);
		p.Vertex(600 << 4, 400 << 4, 0x1000, 600 << 4, 800 << 4);
		GIFRegPRIM prim = {};
		prim.PRIM = GS_SPRITE;
		prim.TME = 1;
		prim.FST = 1;
		p.Send(*m_gs, prim);
		ASSERT_EQ(m_device->m_draws, 1u);
		ExpectCountersMatch();
		RemoveTargets();
		EXPECT_EQ(g_texture_cache->GetTargetMemoryUsage(), 0u);
		EXPECT_EQ(g_texture_cache->GetSourceMemoryUsage(), 0u);
	}

	// A 32-bit depth buffer whose top byte was written becomes a 24-bit one for a draw that is also taller.
	TEST_F(GSTextureMemoryCounters, ADepthBufferThatGrowsAsItsFormatChangesIsCountedAtItsNewSize)
	{
		BringUp();
		GSTextureCache::Target* const t = MakeTarget(kBlock, PSMZ32, 256, kDepth);
		ASSERT_NE(t, nullptr);
		t->m_alpha_max = 255;
		GSTexture* const old = t->m_texture;
		const u64 old_bytes = old->GetMemUsage();
		ASSERT_EQ(g_texture_cache->LookupDrawTarget(Tex0(kBlock, PSMZ24), GSVector2i(640, 448), 1.0f, kDepth, true, 0, false, true, true,
					  GSVector4i(0, 0, 640, 448)),
			t);
		ASSERT_GT(t->m_texture->GetMemUsage(), old_bytes);
		ExpectCountersMatch();
		RemoveTargets();
		EXPECT_EQ(g_texture_cache->GetTargetMemoryUsage(), 0u);
	}
} // namespace
