// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A draw whose texture comes from a colour target, and whose frame needs a new target that overlaps
// that one out of line with the page rows: frame at block 0 and texture at block 0x800, both 640 pixels
// wide, so the texture's target starts four pages into a row of the frame. The new target's preload
// removes an old target it overlaps that way when the old one is dirty. It keeps the one the draw's
// source was made from, because removing a target removes its sources and the draw goes on to read
// its own. The test checks that the texture bound at submission belongs to a target the texture
// cache still holds.

#include "gs_hw_draw_harness.h"
#include "GS/GSLocalMemory.h"
#include "GS/Renderers/HW/GSTextureCache.h"

#include <cstring>
#include <vector>

using namespace GSHWDrawHarness;

namespace
{
	/// Whether a source the texture cache holds owns a texture (does not share it) that a target holds too: both
	/// would recycle it.
	bool ATextureIsOwnedTwice()
	{
		for (const GSTextureCache::Source* s : g_texture_cache->GetSources())
		{
			for (int type = 0; type < 2; type++)
			{
				for (GSTextureCache::Target* t : g_texture_cache->GetDst(type))
				{
					if (!s->m_shared_texture && s->m_texture && s->m_texture == t->GetTexture())
						return true;
				}
			}
		}
		return false;
	}

	/// Records, at submission, whether the texture bound to the draw is a colour target's texture, and whether a
	/// texture is owned by a source and a target at once.
	class LiveSourceDevice final : public CaptureDevice
	{
	public:
		void DoRenderHW(GSHWDrawConfig& config) override
		{
			CaptureDevice::DoRenderHW(config);
			m_bound_tex = config.tex;
			m_owned_twice = ATextureIsOwnedTwice();
			m_tex_live = false;
			for (GSTextureCache::Target* t : g_texture_cache->GetDst(GSTextureCache::RenderTarget))
				m_tex_live |= config.tex && t->GetTexture() == config.tex;
		}

		GSTexture* m_bound_tex = nullptr;
		bool m_tex_live = false;
		bool m_owned_twice = false;
	};

	class GSPreloadTargetSource : public Fixture
	{
	protected:
		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<LiveSourceDevice>(); }

		LiveSourceDevice& Device() { return *static_cast<LiveSourceDevice*>(m_device); }

		/// A 640x448 sprite at FRAME page `fbp`, untextured, or textured from a 256x32 PSMCT32 texture at
		/// block 0x800.
		void Draw(u32 fbp, bool textured)
		{
			Packet p;
			Environment(p, fbp, PSMCT32);
			if (textured)
			{
				GIFReg r = {};
				r.TEX0.TBP0 = 0x800;
				r.TEX0.TBW = 10;
				r.TEX0.PSM = PSMCT32;
				r.TEX0.TW = 8;
				r.TEX0.TH = 5;
				r.TEX0.TCC = 1;
				r.TEX0.TFX = TFX_DECAL;
				p.Reg(GIF_A_D_REG_TEX0_1, r);
				r.U64 = 0;
				p.Reg(GIF_A_D_REG_TEX1_1, r);
				r.U64 = 0;
				r.CLAMP.WMS = CLAMP_CLAMP;
				r.CLAMP.WMT = CLAMP_CLAMP;
				p.Reg(GIF_A_D_REG_CLAMP_1, r);
			}
			p.Vertex(0, 0, 0x1000, 0, 0);
			p.Vertex(640 << 4, 448 << 4, 0x1000, 256 << 4, 32 << 4);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.TME = textured;
			prim.FST = 1;
			p.Send(*m_gs, prim);
		}

		/// A 640 by `height` sprite at FRAME page `fbp`, untextured or textured from a 256x32 PSMT8 texture at block
		/// `tbp`, 640 pixels wide, with its palette at block 0x3F00.
		void DrawEightBit(u32 fbp, int height, bool textured, u32 tbp = 0)
		{
			Packet p;
			Environment(p, fbp, PSMCT32);
			if (textured)
			{
				GIFReg r = {};
				r.TEX0.TBP0 = tbp;
				r.TEX0.TBW = 10;
				r.TEX0.PSM = PSMT8;
				r.TEX0.TW = 8;
				r.TEX0.TH = 5;
				r.TEX0.TCC = 1;
				r.TEX0.TFX = TFX_DECAL;
				r.TEX0.CBP = 0x3F00;
				r.TEX0.CPSM = PSMCT32;
				r.TEX0.CLD = 1;
				p.Reg(GIF_A_D_REG_TEX0_1, r);
				r.U64 = 0;
				p.Reg(GIF_A_D_REG_TEX1_1, r);
				r.U64 = 0;
				r.CLAMP.WMS = CLAMP_CLAMP;
				r.CLAMP.WMT = CLAMP_CLAMP;
				p.Reg(GIF_A_D_REG_CLAMP_1, r);
			}
			p.Vertex(0, 0, 0x1000, 0, 0);
			p.Vertex(640 << 4, height << 4, 0x1000, 256 << 4, 32 << 4);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.TME = textured;
			prim.FST = 1;
			p.Send(*m_gs, prim);
		}

		/// A host-to-local transfer of a 64x16 PSMCT32 block at (x, y) in the 640-wide buffer at `dbp`.
		void Upload(u32 dbp, int x, int y)
		{
			std::vector<GIFPackedReg> buf;
			const auto ad = [&buf](u8 addr, const GIFReg& r) {
				GIFPackedReg q = {};
				q.A_D.DATA = r.U64;
				q.A_D.ADDR = addr;
				buf.push_back(q);
			};
			GIFTag tag = {};
			tag.NLOOP = 4;
			tag.FLG = GIF_FLG_PACKED;
			tag.NREG = 1;
			tag.REGS = GIF_REG_A_D;
			GIFPackedReg t = {};
			std::memcpy(&t, &tag, sizeof(t));
			buf.push_back(t);

			GIFReg r = {};
			r.BITBLTBUF.DBP = dbp;
			r.BITBLTBUF.DBW = 10;
			r.BITBLTBUF.DPSM = PSMCT32;
			ad(GIF_A_D_REG_BITBLTBUF, r);
			r.U64 = 0;
			r.TRXPOS.DSAX = x;
			r.TRXPOS.DSAY = y;
			ad(GIF_A_D_REG_TRXPOS, r);
			r.U64 = 0;
			r.TRXREG.RRW = 64;
			r.TRXREG.RRH = 16;
			ad(GIF_A_D_REG_TRXREG, r);
			r.U64 = 0;
			ad(GIF_A_D_REG_TRXDIR, r);

			const u32 qwords = 64 * 16 * 4 / 16;
			GIFTag img = {};
			img.NLOOP = qwords;
			img.EOP = 1;
			img.FLG = GIF_FLG_IMAGE;
			std::memcpy(&t, &img, sizeof(t));
			buf.push_back(t);
			for (u32 q = 0; q < qwords; q++)
			{
				GIFPackedReg d = {};
				for (u32& w : d.U32)
					w = 0x80402010u + q;
				buf.push_back(d);
			}
			m_gs->Transfer<0>(reinterpret_cast<const u8*>(buf.data()), static_cast<u32>(buf.size()));
		}
	};

	TEST_F(GSPreloadTargetSource, ANewFrameTargetKeepsTheTargetItsTextureComesFrom)
	{
		GSConfig.UpscaleMultiplier = 1.0f;
		BringUp();

		// A colour target at block 0x800 from a draw, made dirty below the rows the texture reads.
		Draw(0x40, false);
		Upload(0x800, 0, 400);
		const GSTextureCache::Target* texture_target = nullptr;
		for (GSTextureCache::Target* t : g_texture_cache->GetDst(GSTextureCache::RenderTarget))
		{
			if (t->m_TEX0.TBP0 == 0x800)
				texture_target = t;
		}
		ASSERT_NE(texture_target, nullptr);
		ASSERT_FALSE(texture_target->m_dirty.empty());

		// A draw to block 0, where no target is yet, that reads the texture at block 0x800.
		const u32 draws = m_device->m_draws;
		Draw(0, true);
		ASSERT_EQ(m_device->m_draws, draws + 1);
		ASSERT_NE(Device().m_bound_tex, nullptr);
		EXPECT_TRUE(Device().m_tex_live);
	}

	// The texture is read in another format than its target's, so its source is a converted copy with a texture of its
	// own. The new frame target swallows that target (the old one starts a whole number of page rows in and spans whole
	// rows) and the source moves onto it: the copy keeps its own texture.
	TEST_F(GSPreloadTargetSource, ANewFrameTargetSwallowingAConvertedSourcesTargetLeavesTheSourceItsTexture)
	{
		GSConfig.UpscaleMultiplier = 1.0f;
		BringUp();

		// A 640x64 colour target at block 0xA00, eight page rows into a 640-wide frame at block 0.
		DrawEightBit(0x50, 64, false);
		bool found = false;
		for (GSTextureCache::Target* t : g_texture_cache->GetDst(GSTextureCache::RenderTarget))
			found |= t->m_TEX0.TBP0 == 0xA00;
		ASSERT_TRUE(found);

		// A 640x448 draw to block 0, where no target is yet, that reads an 8-bit texture at block 0xA00.
		const u32 draws = m_device->m_draws;
		DrawEightBit(0, 448, true, 0xA00);
		ASSERT_EQ(m_device->m_draws, draws + 1);
		ASSERT_NE(Device().m_bound_tex, nullptr);
		EXPECT_FALSE(Device().m_owned_twice);
		EXPECT_FALSE(ATextureIsOwnedTwice());
	}
} // namespace
