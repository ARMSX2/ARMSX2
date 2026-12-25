// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Colour and depth at one address. When FRAME.FBP equals ZBUF.ZBP and no depth target exists yet,
// Draw() leaves the depth target unset on its first lookup and makes it after the colour target,
// from that target. A draw that tests depth against a Z32 buffer there must reach the device
// with its depth test, on a renderer that has no targets at all.

#include "gs_hw_draw_harness.h"

using namespace GSHWDrawHarness;

namespace
{
	class GSFrameDepthSameAddress : public Fixture
	{
	protected:
		/// An untextured triangle into a C32 frame at block 0 with a Z32 depth buffer at block 0,
		/// depth test GEQUAL. `zmsk` masks depth writes; `fbmsk` masks frame bits.
		void Draw(bool zmsk, u32 fbmsk, u32 z0, u32 z1, u32 z2)
		{
			Packet p;
			Environment(p, 0, PSMCT32);
			GIFReg r = {};
			r.U64 = 0;
			r.FRAME.FBP = 0;
			r.FRAME.FBW = 10;
			r.FRAME.PSM = PSMCT32;
			r.FRAME.FBMSK = fbmsk;
			p.Reg(GIF_A_D_REG_FRAME_1, r);
			r.U64 = 0;
			r.ZBUF.ZBP = 0;
			r.ZBUF.PSM = PSMZ32;
			r.ZBUF.ZMSK = zmsk;
			p.Reg(GIF_A_D_REG_ZBUF_1, r);
			r.U64 = 0;
			r.TEST.ZTE = 1;
			r.TEST.ZTST = ZTST_GEQUAL;
			p.Reg(GIF_A_D_REG_TEST_1, r);
			p.Vertex(10 * 16, 16 * 16, z0, 0, 0);
			p.Vertex(200 * 16, 20 * 16, z1, 0, 0);
			p.Vertex(30 * 16, 180 * 16, z2, 0, 0);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_TRIANGLELIST;
			p.Send(*m_gs, prim);
		}
	};
} // namespace

// Depth writes masked: the draw only reads depth, which here is the colour buffer's own bits.
TEST_F(GSFrameDepthSameAddress, MaskedDepthTestWithNoTargets)
{
	BringUp();
	Draw(true, 0, 0x40000000, 0x50000000, 0x60000000);
	EXPECT_EQ(m_device->m_draws, 1u);
	EXPECT_EQ(m_device->m_depth.zwe, 0u);
	EXPECT_EQ(m_device->m_depth.ztst, static_cast<u8>(ZTST_GEQUAL));
}

// Depth writes on with every vertex at one depth, and part of the frame masked so the depth is
// not taken to be written through the colour target.
TEST_F(GSFrameDepthSameAddress, ConstantDepthGequalWithNoTargets)
{
	BringUp();
	Draw(false, 0xFF000000, 0x40000000, 0x40000000, 0x40000000);
	EXPECT_EQ(m_device->m_draws, 1u);
	EXPECT_EQ(m_device->m_depth.ztst, static_cast<u8>(ZTST_GEQUAL));
}

namespace
{
	/// Keeps every conversion copy between textures and the channels it writes.
	class ConvertDevice final : public CaptureDevice
	{
	public:
		struct Copy
		{
			const GSTexture* src;
			const GSTexture* dst;
			GSVector4i rect;
			u8 mask;
		};
		std::vector<Copy> m_copies;

	protected:
		using CaptureDevice::DoStretchRect;
		void DoStretchRect(GSTexture* src, const GSVector4&, GSTexture* dst, const GSVector4& rect, ShaderConvertSelector shader, Filter) override
		{
			m_copies.push_back({src, dst, GSVector4i(rect), shader.Mask()});
			dst->SetState(GSTexture::State::Dirty);
		}
	};

	/// A frame that has its alpha but lost its colour, with a depth buffer that holds the colour, both at block 0.
	class GSColourFromDepth : public GSFrameDepthSameAddress
	{
	protected:
		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<ConvertDevice>(); }

		GSTextureCache::Target* Target(int type, u32 psm, int height)
		{
			GIFRegTEX0 TEX0 = {};
			TEX0.TBW = 10;
			TEX0.PSM = psm;
			const GSVector2i size(640, height);
			GSTextureCache::Target* const t = g_texture_cache->CreateTarget(TEX0, size, size, 1.0f, type);
			if (t)
			{
				t->m_dirty.clear();
				t->m_valid = GSVector4i::loadh(size);
				t->m_texture->SetState(GSTexture::State::Dirty);
			}
			return t;
		}

		/// Copies the colour of a depth buffer `depth_rows` high into a frame of 448 rows, and returns what was copied.
		std::vector<ConvertDevice::Copy> CopyColour(int depth_rows, bool cleared, const GSTexture** old_frame, GSTextureCache::Target** frame,
			GSTextureCache::Target** depth)
		{
			GSConfig.UpscaleMultiplier = 1.0f;
			BringUp();
			*frame = Target(GSTextureCache::RenderTarget, PSMCT32, 448);
			*depth = Target(GSTextureCache::DepthStencil, PSMZ24, depth_rows);
			if (!*frame || !*depth)
				return {};
			(*frame)->m_valid_alpha_low = (*frame)->m_valid_alpha_high = true;
			(*frame)->m_valid_rgb = false;
			*old_frame = (*frame)->m_texture;
			if (cleared)
				g_gs_device->ClearDepth((*depth)->m_texture, 0.0f);
			auto& copies = static_cast<ConvertDevice*>(m_device)->m_copies;
			copies.clear();
			EXPECT_TRUE(g_texture_cache->CopyRGBFromDepthToColor(*frame, *depth));
			EXPECT_TRUE((*frame)->m_valid_rgb);
			return copies;
		}
	};
} // namespace

// The frame keeps its alpha, and its colour where the depth buffer does not reach, whether the depth buffer was drawn to or
// is still clear.
TEST_F(GSColourFromDepth, OnlyTheColourUnderTheDepthBufferIsWritten)
{
	for (const int rows : {448, 256})
	{
		for (const bool cleared : {false, true})
		{
			const GSTexture* old_frame = nullptr;
			GSTextureCache::Target *frame = nullptr, *depth = nullptr;
			const auto copies = CopyColour(rows, cleared, &old_frame, &frame, &depth);
			ASSERT_NE(depth, nullptr);
			EXPECT_EQ(frame->m_texture, old_frame);
			EXPECT_NE(frame->m_texture->GetState(), GSTexture::State::Cleared) << "all of the frame was cleared, " << rows << " rows of depth";
			ASSERT_EQ(copies.size(), 1u) << "cleared " << cleared << ", " << rows << " rows of depth";
			EXPECT_EQ(copies[0].src, depth->m_texture);
			EXPECT_EQ(copies[0].dst, frame->m_texture);
			EXPECT_EQ(copies[0].mask, 0x7);
			EXPECT_TRUE(copies[0].rect.eq(GSVector4i(0, 0, 640, rows)));
			TearDown();
			SetUp();
		}
	}
}

// A frame that has to grow to the depth buffer's size gets its alpha from the old texture, last.
TEST_F(GSColourFromDepth, AFrameThatGrowsKeepsItsAlpha)
{
	for (const bool cleared : {false, true})
	{
		const GSTexture* old_frame = nullptr;
		GSTextureCache::Target *frame = nullptr, *depth = nullptr;
		const auto copies = CopyColour(512, cleared, &old_frame, &frame, &depth);
		ASSERT_NE(depth, nullptr);
		EXPECT_NE(frame->m_texture, old_frame);
		ASSERT_EQ(copies.size(), cleared ? 1u : 2u);
		EXPECT_EQ(copies.back().src, old_frame);
		EXPECT_EQ(copies.back().dst, frame->m_texture);
		EXPECT_EQ(copies.back().mask, 0x8);
		TearDown();
		SetUp();
	}
}
