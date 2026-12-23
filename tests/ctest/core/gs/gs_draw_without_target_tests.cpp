// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A draw that writes only depth has no colour target, and a draw whose texture can change nothing it writes has no
// texture. These tests send such draws down the roads that otherwise read one or the other: sampling the depth buffer
// the draw writes, and the channel shuffle (an 8-bit read of a target, which copies one of its channels).

#include "gs_hw_draw_harness.h"

#include "GS/Renderers/HW/GSTextureCache.h"

#include <optional>

using namespace GSHWDrawHarness;

namespace
{
	constexpr u32 kFBP = 0x40;
	constexpr u32 kZBP = 0x100;
	constexpr u32 kCBP = 0x3F00;

	/// Keeps the textures of the last draw.
	class TextureDevice final : public CaptureDevice
	{
	public:
		void DoRenderHW(GSHWDrawConfig& config) override
		{
			m_tex = config.tex;
			m_rt = config.rt;
			m_ds = config.ds;
			m_tex_size = config.tex ? config.tex->GetSize() : GSVector2i(0, 0);
			CaptureDevice::DoRenderHW(config);
		}

		const GSTexture* m_tex = nullptr;
		const GSTexture* m_rt = nullptr;
		const GSTexture* m_ds = nullptr;
		GSVector2i m_tex_size = {};
	};

	struct Draw
	{
		u32 fbmsk = 0;
		std::optional<u32> tbp; ///< the texture's block, none for an untextured draw
		u32 tex_psm = PSMT8;
		bool shuffle_clamp = false; ///< region repeat on one channel's bytes
		bool alpha_test = false;
		bool black = false; ///< blended to black, and the texture's alpha is not used
		GSVector4i rect = GSVector4i(0, 0, 640, 448);
		GSVector2i uv = GSVector2i(0, 0);
	};

	class GSDrawWithoutTarget : public Fixture
	{
	protected:
		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<TextureDevice>(); }
		TextureDevice& Device() { return *static_cast<TextureDevice*>(m_device); }

		/// Starts the renderer with a palette in memory whose alpha runs from 0 to 0xFF, so that an alpha test passes for
		/// some texels only.
		void Start()
		{
			BringUp();
			for (int i = 0; i < 256; i++)
				m_gs->m_mem.WritePixel32(i & 15, i >> 4, static_cast<u32>(i) * 0x01010101u, kCBP, 1);
		}

		void Send(const Draw& d)
		{
			Packet p;
			Environment(p, kFBP, PSMCT32);
			GIFReg r = {};
			r.FRAME.FBP = kFBP;
			r.FRAME.FBW = 10;
			r.FRAME.PSM = PSMCT32;
			r.FRAME.FBMSK = d.fbmsk;
			p.Reg(GIF_A_D_REG_FRAME_1, r);

			r.U64 = 0;
			r.ZBUF.ZBP = kZBP;
			r.ZBUF.PSM = PSMZ32;
			p.Reg(GIF_A_D_REG_ZBUF_1, r);

			r.U64 = 0;
			r.TEST.ZTE = 1;
			r.TEST.ZTST = ZTST_ALWAYS;
			r.TEST.ATE = d.alpha_test;
			r.TEST.ATST = ATST_GEQUAL;
			r.TEST.AREF = 0x40;
			r.TEST.AFAIL = AFAIL_KEEP;
			p.Reg(GIF_A_D_REG_TEST_1, r);

			// (0 - 0) * As + 0
			r.U64 = 0;
			r.ALPHA.A = r.ALPHA.B = r.ALPHA.D = 2;
			p.Reg(GIF_A_D_REG_ALPHA_1, r);

			if (d.tbp)
			{
				Texture(p, *d.tbp, d.tex_psm);
				r.U64 = 0;
				r.TEX0.TBP0 = *d.tbp;
				r.TEX0.TBW = (d.tex_psm == PSMT8) ? 20 : 10;
				r.TEX0.PSM = d.tex_psm;
				r.TEX0.TW = 10;
				r.TEX0.TH = 9;
				r.TEX0.TCC = !d.black;
				r.TEX0.TFX = TFX_DECAL;
				r.TEX0.CBP = kCBP;
				r.TEX0.CLD = 1;
				p.Reg(GIF_A_D_REG_TEX0_1, r);
			}
			if (d.shuffle_clamp)
			{
				r.U64 = 0;
				r.CLAMP.WMS = CLAMP_REGION_REPEAT;
				r.CLAMP.WMT = CLAMP_REGION_REPEAT;
				r.CLAMP.MINU = 0x3F7;
				r.CLAMP.MAXU = 0x8;
				r.CLAMP.MINV = 0x3FD;
				r.CLAMP.MAXV = 0x0;
				p.Reg(GIF_A_D_REG_CLAMP_1, r);
			}

			const int w = d.rect.width();
			const int h = d.rect.height();
			p.Vertex(d.rect.x * 16, d.rect.y * 16, 1, d.uv.x * 16 + 8, d.uv.y * 16 + 8);
			p.Vertex(d.rect.z * 16, d.rect.w * 16, 1, (d.uv.x + w) * 16 + 8, (d.uv.y + h) * 16 + 8);

			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.TME = d.tbp.has_value();
			prim.FST = 1;
			prim.ABE = d.black;
			p.Send(*m_gs, prim);
		}

		/// Sends the draw and checks that it was drawn.
		void SendAndExpectDrawn(const Draw& d)
		{
			const u32 before = m_device->m_draws;
			Send(d);
			ASSERT_EQ(m_device->m_draws, before + 1) << "the draw never reached the backend";
		}

		/// A 16x16 sprite that reads an 8-bit texture the way a channel shuffle does.
		static Draw ChannelShuffle(u32 tbp)
		{
			Draw d;
			d.tbp = tbp;
			d.shuffle_clamp = true;
			d.rect = GSVector4i(0, 0, 16, 16);
			return d;
		}

		/// The same, writing depth only where the texture's alpha passes a test.
		static Draw DepthOnlyChannelShuffle(u32 tbp)
		{
			Draw d = ChannelShuffle(tbp);
			d.fbmsk = 0xFFFFFFFF;
			d.alpha_test = true;
			return d;
		}

		void ShuffleATargetIntoDepth()
		{
			Start();
			Send({});
			ASSERT_NO_FATAL_FAILURE(SendAndExpectDrawn(DepthOnlyChannelShuffle(kFBP << 5)));
			EXPECT_EQ(Device().m_rt, nullptr);
			EXPECT_NE(Device().m_tex, nullptr);
			EXPECT_NE(m_device->m_ps.channel, 0u);
			EXPECT_EQ(m_device->m_verts.back().XYZ.X, 1024 * 16);
		}
	};

	TEST_F(GSDrawWithoutTarget, ADepthOnlyDrawSamplesACopyOfTheDepthItWrites)
	{
		Start();
		Send({});
		GSTextureCache::Target* const ds = g_texture_cache->GetExactTarget(kZBP << 5, 10, GSTextureCache::DepthStencil, kZBP << 5);
		ASSERT_NE(ds, nullptr);

		// Reads the lower half and writes the upper.
		Draw d;
		d.fbmsk = 0xFFFFFFFF;
		d.alpha_test = true;
		d.tbp = kZBP << 5;
		d.tex_psm = PSMZ32;
		d.rect = GSVector4i(0, 0, 640, 200);
		d.uv = GSVector2i(0, 224);
		ASSERT_NO_FATAL_FAILURE(SendAndExpectDrawn(d));
		EXPECT_EQ(Device().m_rt, nullptr);
		EXPECT_EQ(Device().m_ds, ds->m_texture);
		ASSERT_NE(Device().m_tex, nullptr);
		EXPECT_NE(Device().m_tex, ds->m_texture);
		EXPECT_EQ(Device().m_tex_size, ds->m_texture->GetSize());
	}

	TEST_F(GSDrawWithoutTarget, AShuffleThatWritesNoColourHasNoTexture)
	{
		Start();
		Send({});
		Draw d = ChannelShuffle(kFBP << 5);
		d.fbmsk = 0xFFFFFFFF;
		ASSERT_NO_FATAL_FAILURE(SendAndExpectDrawn(d));
		EXPECT_EQ(Device().m_rt, nullptr);
		EXPECT_EQ(Device().m_tex, nullptr);
		EXPECT_EQ(m_device->m_ps.channel, 0u);
		EXPECT_EQ(m_device->m_verts.back().XYZ.X, 16 * 16) << "it covers the 16 pixels it was sent with";
	}

	TEST_F(GSDrawWithoutTarget, AShuffleBlendedToBlackHasNoTexture)
	{
		Start();
		Send({});
		Draw d = ChannelShuffle(kFBP << 5);
		d.black = true;
		ASSERT_NO_FATAL_FAILURE(SendAndExpectDrawn(d));
		EXPECT_NE(Device().m_rt, nullptr);
		EXPECT_EQ(Device().m_tex, nullptr);
		EXPECT_EQ(m_device->m_ps.channel, 0u);
		EXPECT_EQ(m_device->m_verts.back().XYZ.X, 16 * 16) << "it covers the 16 pixels it was sent with";
	}

	// The texture comes from local memory: there is no target at its address, and none to put in its place.
	TEST_F(GSDrawWithoutTarget, ADepthOnlyShuffleOfLocalMemoryIsAnOrdinaryDraw)
	{
		Start();
		ASSERT_NO_FATAL_FAILURE(SendAndExpectDrawn(DepthOnlyChannelShuffle(kFBP << 5)));
		EXPECT_EQ(Device().m_rt, nullptr);
		EXPECT_NE(Device().m_tex, nullptr);
		EXPECT_EQ(m_device->m_ps.channel, 0u);
		EXPECT_EQ(m_device->m_verts.back().XYZ.X, 16 * 16) << "it covers the 16 pixels it was sent with";
	}

	// The shuffle is one draw over the whole screen, with or without targets that hold textures inside them.
	TEST_F(GSDrawWithoutTarget, ADepthOnlyShuffleOfATarget)
	{
		GSConfig.UserHacks_TextureInsideRt = GSTextureInRtMode::Disabled;
		ShuffleATargetIntoDepth();
	}

	TEST_F(GSDrawWithoutTarget, ADepthOnlyShuffleOfATargetWithTexturesInsideTargets)
	{
		GSConfig.UserHacks_TextureInsideRt = GSTextureInRtMode::InsideTargets;
		ShuffleATargetIntoDepth();
	}

	TEST_F(GSDrawWithoutTarget, ADepthOnlyShuffleSamplesACopyOfTheDepthItWrites)
	{
		Start();
		Send({});
		GSTextureCache::Target* const ds = g_texture_cache->GetExactTarget(kZBP << 5, 10, GSTextureCache::DepthStencil, kZBP << 5);
		ASSERT_NE(ds, nullptr);
		ASSERT_NO_FATAL_FAILURE(SendAndExpectDrawn(DepthOnlyChannelShuffle(kZBP << 5)));
		EXPECT_EQ(Device().m_rt, nullptr);
		EXPECT_EQ(Device().m_ds, ds->m_texture);
		EXPECT_NE(Device().m_tex, nullptr);
		EXPECT_NE(Device().m_tex, ds->m_texture);
	}

	TEST_F(GSDrawWithoutTarget, ADumpedDepthOnlyDrawLeavesThePendingColourClipAlone)
	{
		GSConfig.DumpGSData = true;
		GSConfig.SaveRT = GSConfig.SaveTexture = GSConfig.SaveDepth = GSConfig.SaveHWConfig = GSConfig.SaveFrame = false;
		GSConfig.SaveDrawStart = GSConfig.SaveFrameStart = 0;
		GSConfig.SaveDrawCount = GSConfig.SaveFrameCount = -1;
		GSConfig.SaveDrawBy = GSConfig.SaveFrameBy = 1;
		Start();
		Send({});
		GSTexture* const pending = g_gs_device->CreateRenderTarget(640, 448, GSTexture::Format::Color);
		ASSERT_NE(pending, nullptr);
		g_gs_device->SetColorClipTexture(pending);

		Draw d;
		d.fbmsk = 0xFFFFFFFF;
		d.rect = GSVector4i(0, 0, 640, 200); // the whole depth buffer would be cleared without a draw
		SendAndExpectDrawn(d);
		EXPECT_EQ(Device().m_rt, nullptr);
		EXPECT_EQ(g_gs_device->GetColorClipTexture(), pending);
		g_gs_device->SetColorClipTexture(nullptr);
		g_gs_device->Recycle(pending);
	}
} // namespace
