// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A draw whose colour and depth buffers start at the same block, in formats of different widths
// (16-bit colour over 32-bit depth, or 32-bit colour over 16-bit depth).
//
// With no depth target there yet, the renderer looks up the colour target first and the depth
// target after it. The depth lookup walks the colour list for a target to convert, found the one the
// draw had just taken, saw a format of another width and deleted it. The draw then went on with a
// pointer to the deleted target and resized it. These tests pin that the target the draw renders to
// is still in the texture cache when the draw is submitted.
//
// After the draw, the colour write and the depth write each remove the other's target at that block;
// that is by design and is not what these tests look at.
//
// Two colour targets at the same block, and a draw that takes the one in front and grows it over the
// other: after the draw, the double-buffering invalidation removes the other one, and the target the
// draw rendered to stays in the texture cache.
//
// A colour target read as the draw's texture at the block of the draw's depth buffer, in another
// width: the depth lookup deletes it, and the draw's source keeps the texture it reads.
//
// A colour and a depth target at the same block, and a memory clear over them: the clear removes the colour target
// and with it the older depth target, and the textures made from either go too.

#include "gs_hw_draw_harness.h"
#include "GS/Renderers/HW/GSTextureCache.h"

#include <vector>

using namespace GSHWDrawHarness;

namespace
{
	constexpr u32 kTexBlock = 0x2800;

	/// Records, at submission, whether the colour texture bound to the draw belongs to a colour
	/// target the texture cache still holds, and whether the texture the draw reads belongs to a
	/// source or a target it still holds.
	class LiveTargetDevice final : public CaptureDevice
	{
	public:
		void DoRenderHW(GSHWDrawConfig& config) override
		{
			CaptureDevice::DoRenderHW(config);
			m_bound_rt = config.rt;
			m_bound_tex = config.tex;
			m_tex_held = false;
			for (const GSTextureCache::Source* s : g_texture_cache->GetSources())
				m_tex_held |= config.tex && s->m_texture == config.tex;
			for (int type = 0; type < 2; type++)
				for (GSTextureCache::Target* t : g_texture_cache->GetDst(type))
					m_tex_held |= config.tex && t->GetTexture() == config.tex;
			m_rt_live = false;
			for (GSTextureCache::Target* t : g_texture_cache->GetDst(GSTextureCache::RenderTarget))
			{
				if (config.rt && t->GetTexture() == config.rt)
				{
					m_rt_live = true;
					m_rt_psm = t->m_TEX0.PSM;
				}
			}
		}

		GSTexture* m_bound_rt = nullptr;
		GSTexture* m_bound_tex = nullptr;
		bool m_tex_held = false;
		bool m_rt_live = false;
		u32 m_rt_psm = 0;
	};

	class GSSharedAddressTarget : public Fixture
	{
	protected:
		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<LiveTargetDevice>(); }

		LiveTargetDevice& Device() { return *static_cast<LiveTargetDevice*>(m_device); }

		/// A textured 640x448 sprite at FRAME block 0 in `frame_psm`, with depth written to block 0
		/// in `z_psm`. Textured, so the renderer does not treat the depth write as going through the
		/// colour target and drop the depth buffer.
		void DrawShared(u32 frame_psm, u32 z_psm)
		{
			Packet p;
			Environment(p, 0, frame_psm);
			Texture(p, kTexBlock, PSMCT32);

			GIFReg r = {};
			r.ZBUF.ZBP = 0;
			r.ZBUF.PSM = z_psm & 0xF;
			r.ZBUF.ZMSK = 0;
			p.Reg(GIF_A_D_REG_ZBUF_1, r);

			p.Vertex(0, 0, 0x1000, 0, 0);
			p.Vertex(640 << 4, 448 << 4, 0x1000, 512 << 4, 448 << 4);

			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.TME = 1;
			p.Send(*m_gs, prim);
		}

		/// A textured 640 by `height` sprite at FRAME block 0 in PSMCT32, with no depth write.
		void DrawFrame(int height)
		{
			Packet p;
			Environment(p, 0, PSMCT32);
			Texture(p, kTexBlock, PSMCT32);
			p.Vertex(0, 0, 0x1000, 0, 0);
			p.Vertex(640 << 4, height << 4, 0x1000, 512 << 4, height << 4);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.TME = 1;
			p.Send(*m_gs, prim);
		}

		/// The colour targets that start at `bp`, front first.
		static std::vector<GSTextureCache::Target*> TargetsAt(u32 bp)
		{
			std::vector<GSTextureCache::Target*> out;
			for (GSTextureCache::Target* t : g_texture_cache->GetDst(GSTextureCache::RenderTarget))
			{
				if (t->m_TEX0.TBP0 == bp)
					out.push_back(t);
			}
			return out;
		}

		/// A sprite over (x0, y0)-(x1, y1) of a 640-wide frame at page `fbp`, depth at block 0x2000 in `zpsm` (written when
		/// `zwrite`), textured from a 64x1024 PSMCT32 texture at block 0x2000, 1024 pixels wide.
		void DrawFromBlock2000(u32 fbp, u32 fpsm, u32 zpsm, bool zwrite, int x0, int y0, int x1, int y1)
		{
			Packet p;
			Environment(p, fbp, fpsm);
			GIFReg r = {};
			r.TEX0.TBP0 = 0x2000;
			r.TEX0.TBW = 16;
			r.TEX0.PSM = PSMCT32;
			r.TEX0.TW = 6;
			r.TEX0.TH = 10;
			r.TEX0.TCC = 1;
			r.TEX0.TFX = TFX_DECAL;
			p.Reg(GIF_A_D_REG_TEX0_1, r);
			r.U64 = 0;
			p.Reg(GIF_A_D_REG_TEX1_1, r);
			r.U64 = 0;
			r.CLAMP.WMS = CLAMP_CLAMP;
			r.CLAMP.WMT = CLAMP_REPEAT;
			p.Reg(GIF_A_D_REG_CLAMP_1, r);
			r.U64 = 0;
			r.ZBUF.ZBP = 0x100;
			r.ZBUF.PSM = zpsm & 0xF;
			r.ZBUF.ZMSK = zwrite ? 0 : 1;
			p.Reg(GIF_A_D_REG_ZBUF_1, r);
			p.Vertex(x0 << 4, y0 << 4, 1, 16 << 4, 48 << 4);
			p.Vertex(x1 << 4, y1 << 4, 1, 192 << 4, 64 << 4);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.TME = 1;
			prim.FST = 1;
			p.Send(*m_gs, prim);
		}

		/// A 640x448 colour target and an older depth target at one block, with a texture made from the depth target,
		/// and a 32-bit clear over both that starts `before` blocks ahead of them. `inside_only` is the form for a clear
		/// that keeps the target at its own first block.
		void ClearOverColourAndDepth(u32 before, bool inside_only)
		{
			GSConfig.UpscaleMultiplier = 1.0f;
			BringUp();

			constexpr u32 block = 0x1000;
			GIFRegTEX0 tex0 = {};
			tex0.TBP0 = block;
			tex0.TBW = 10;
			tex0.PSM = PSMCT32;
			tex0.TW = 10;
			tex0.TH = 9;
			const GSVector2i size(640, 448);
			const GSVector4i rect(0, 0, 640, 448);
			GSTextureCache::Target* const colour = g_texture_cache->CreateTarget(tex0, size, size, 1.0f, GSTextureCache::RenderTarget, true,
				0, false, false, false);
			tex0.PSM = PSMZ32;
			GSTextureCache::Target* const depth = g_texture_cache->CreateTarget(tex0, size, size, 1.0f, GSTextureCache::DepthStencil, true,
				0, false, false, false);
			ASSERT_NE(colour, nullptr);
			ASSERT_NE(depth, nullptr);
			ASSERT_EQ(g_texture_cache->GetDst(GSTextureCache::RenderTarget).size(), 1u);
			ASSERT_EQ(g_texture_cache->GetDst(GSTextureCache::DepthStencil).size(), 1u);
			depth->m_last_draw = 1;
			colour->m_last_draw = 2;

			GIFRegFRAME frame = {};
			frame.FBP = 0x180;
			frame.FBW = 10;
			const GSTextureCache::Source* const src = g_texture_cache->LookupDepthSource(true, tex0, GIFRegTEXA{}, GIFRegCLAMP{}, rect,
				false, false, frame);
			ASSERT_NE(src, nullptr);
			ASSERT_EQ(src->m_from_target, depth);
			ASSERT_EQ(g_texture_cache->GetSources().size(), 1u);

			g_texture_cache->InvalidateContainedTargets(block - before, GSLocalMemory::GetUnwrappedEndBlockAddress(block, 10, PSMCT32, rect),
				PSMCT32, 10, 0, inside_only);

			EXPECT_TRUE(g_texture_cache->GetDst(GSTextureCache::RenderTarget).empty());
			EXPECT_TRUE(g_texture_cache->GetDst(GSTextureCache::DepthStencil).empty());
			EXPECT_TRUE(g_texture_cache->GetSources().empty()) << "a texture of the removed depth target is still in the cache";
		}
	};

	TEST_F(GSSharedAddressTarget, SixteenBitColourOverThirtyTwoBitDepthDrawsToALiveTarget)
	{
		BringUp();
		DrawShared(PSMCT16, PSMZ32);

		ASSERT_EQ(m_device->m_draws, 1u);
		EXPECT_NE(Device().m_bound_rt, nullptr);
		EXPECT_TRUE(Device().m_rt_live);
		EXPECT_EQ(Device().m_rt_psm, PSMCT16);
	}

	TEST_F(GSSharedAddressTarget, ThirtyTwoBitColourOverSixteenBitDepthDrawsToALiveTarget)
	{
		BringUp();
		DrawShared(PSMCT32, PSMZ16);

		ASSERT_EQ(m_device->m_draws, 1u);
		EXPECT_NE(Device().m_bound_rt, nullptr);
		EXPECT_TRUE(Device().m_rt_live);
		EXPECT_EQ(Device().m_rt_psm, PSMCT32);
	}

	TEST_F(GSSharedAddressTarget, GrowingOverAnotherTargetAtItsBlockKeepsTheDrawnTarget)
	{
		GSConfig.UpscaleMultiplier = 1.0f;
		BringUp();

		// A 640x224 target from a draw, then a 640x64 one made in front of it at the same block.
		DrawFrame(224);
		ASSERT_EQ(TargetsAt(0).size(), 1u);
		GSTextureCache::Target* const behind = TargetsAt(0)[0];
		GIFRegTEX0 tex0 = {};
		tex0.TBW = 10;
		tex0.PSM = PSMCT32;
		GSTextureCache::Target* const front = g_texture_cache->CreateTarget(tex0, GSVector2i(640, 64), GSVector2i(640, 64), 1.0f,
			GSTextureCache::RenderTarget, true, 0, false, false, false);
		ASSERT_NE(front, nullptr);
		ASSERT_EQ(TargetsAt(0).size(), 2u);
		ASSERT_EQ(TargetsAt(0)[0], front);

		// A 640x448 draw takes the front target and grows it over the one behind.
		DrawFrame(448);
		ASSERT_EQ(m_device->m_draws, 2u);
		ASSERT_NE(Device().m_bound_rt, nullptr);
		ASSERT_TRUE(Device().m_rt_live);

		// The target behind is gone, and the target the draw rendered to is still held.
		const std::vector<GSTextureCache::Target*> after = TargetsAt(0);
		ASSERT_EQ(after.size(), 1u);
		EXPECT_EQ(after[0]->GetTexture(), Device().m_bound_rt);
		EXPECT_NE(after[0], behind);
	}
	TEST_F(GSSharedAddressTarget, DepthLookupThatDeletesTheTexturesTargetKeepsTheDrawsSource)
	{
		GSConfig.UpscaleMultiplier = 1.0f;
		BringUp();

		// A 192x192 colour target at block 0x2000, 1024 pixels wide.
		GIFRegTEX0 tex0 = {};
		tex0.TBP0 = 0x2000;
		tex0.TBW = 16;
		tex0.PSM = PSMCT24;
		GSTextureCache::Target* const t = g_texture_cache->CreateTarget(tex0, GSVector2i(192, 192), GSVector2i(192, 192), 1.0f,
			GSTextureCache::RenderTarget, true, 0, false, false, false);
		ASSERT_NE(t, nullptr);
		GSTexture* const texture = t->GetTexture();

		// A draw elsewhere reads it, with depth at its block left alone: the source made from the target stays in the
		// texture cache.
		DrawFromBlock2000(0xC0, PSMCT24, PSMZ24, false, 0, 64, 256, 128);
		ASSERT_EQ(m_device->m_draws, 1u);

		// A 640x448 draw reads it again, with 16-bit depth written at its block in the frame's width: the depth lookup
		// deletes the colour target.
		DrawFromBlock2000(0x40, PSMCT32, PSMZ16, true, 0, 0, 640, 448);
		ASSERT_EQ(m_device->m_draws, 2u);
		for (GSTextureCache::Target* rt : g_texture_cache->GetDst(GSTextureCache::RenderTarget))
			EXPECT_NE(rt->m_TEX0.TBP0, 0x2000u) << "the colour target at the depth block was not deleted";
		EXPECT_EQ(Device().m_bound_tex, texture);
		EXPECT_TRUE(Device().m_tex_held);
	}

	TEST_F(GSSharedAddressTarget, AMemoryClearAtTheirBlockRemovesTheTexturesOfTheDepthTargetToo)
	{
		ClearOverColourAndDepth(0, false);
	}

	TEST_F(GSSharedAddressTarget, AMemoryClearFromBeforeTheirBlockRemovesTheTexturesOfTheDepthTargetToo)
	{
		ClearOverColourAndDepth(10 * GS_BLOCKS_PER_PAGE, true);
	}
} // namespace
