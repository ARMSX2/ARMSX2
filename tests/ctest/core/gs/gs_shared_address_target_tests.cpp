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

#include "gs_hw_draw_harness.h"
#include "GS/Renderers/HW/GSTextureCache.h"

#include <vector>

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
} // namespace
