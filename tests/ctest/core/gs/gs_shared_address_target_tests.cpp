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

#include "gs_hw_draw_harness.h"
#include "GS/Renderers/HW/GSTextureCache.h"

using namespace GSHWDrawHarness;

namespace
{
	constexpr u32 kTexBlock = 0x2800;

	/// Records, at submission, whether the colour texture bound to the draw belongs to a colour
	/// target the texture cache still holds.
	class LiveTargetDevice final : public CaptureDevice
	{
	public:
		void DoRenderHW(GSHWDrawConfig& config) override
		{
			CaptureDevice::DoRenderHW(config);
			m_bound_rt = config.rt;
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
} // namespace
