// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A switch between the software and the hardware renderer, and a change of the back thread, replace the renderer
// under a device that stays (GSreopen without a new device). The device can still hold back draws of the renderer
// that goes, and lets them go later: every texture they use has to be alive then.

#include "gs_hw_draw_harness.h"

#include <optional>

using namespace GSHWDrawHarness;

namespace
{
	constexpr u32 kPaletteBP = 0;
	constexpr u32 kFrameBP = 0x2000;
	constexpr u32 kTextureBP = 0x3800;

	class GSRendererSwap : public Fixture
	{
	protected:
		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<LiveTextureDevice>(); }
		LiveTextureDevice& Device() { return *static_cast<LiveTextureDevice*>(m_device); }

		void SetUp() override
		{
			Fixture::SetUp();
			GSConfig.UpscaleMultiplier = 1.0f;
			GSConfig.UserHacks_GPUTargetCLUTMode = GSGPUTargetCLUTMode::Enabled;
			GSConfig.CoalesceRenderPasses = true;
			BringUp();
		}

		/// A sprite over the 640x448 frame at bp: one colour, or a 64x64 texture of tex_psm whose palette is the frame at
		/// kPaletteBP.
		void DrawSprite(u32 bp, std::optional<u32> tex_psm = std::nullopt)
		{
			Packet p;
			Environment(p, bp >> 5, PSMCT32);
			if (tex_psm)
			{
				GIFReg r = {};
				r.TEX0.TBP0 = kTextureBP;
				r.TEX0.TBW = 1;
				r.TEX0.PSM = *tex_psm;
				r.TEX0.TW = 6;
				r.TEX0.TH = 6;
				r.TEX0.TCC = 1;
				r.TEX0.TFX = TFX_DECAL;
				r.TEX0.CBP = kPaletteBP;
				r.TEX0.CPSM = PSMCT32;
				r.TEX0.CLD = 1;
				p.Reg(GIF_A_D_REG_TEX0_1, r);
			}
			p.Vertex(0, 0, 0, 0, 0);
			p.Vertex(640 << 4, 448 << 4, 0, 64 << 4, 64 << 4);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.TME = tex_psm.has_value();
			prim.FST = 1;
			p.Send(*m_gs, prim);
		}

		/// What CloseGSRenderer does.
		void RendererGoes()
		{
			g_gs_renderer->Destroy();
			g_gs_renderer.reset();
			m_gs = nullptr;
		}
	};

	TEST_F(GSRendererSwap, AHeldDrawKeepsItsGPUPalette)
	{
		for (const u32 psm : {PSMT4, PSMT8})
		{
			SCOPED_TRACE(psm == PSMT4 ? "4-bit" : "8-bit");
			if (!m_gs)
				BringUp();
			DrawSprite(kPaletteBP);
			DrawSprite(kFrameBP, psm);
			const GSTexture* const palette = m_gs->m_mem.m_clut.GetGPUTexture();
			ASSERT_NE(palette, nullptr) << "the palette did not take the GPU road";
			Device().drawn.clear();

			RendererGoes();
			ASSERT_TRUE(Device().drawn.empty()) << "the draw was not held back";
			g_gs_device->FlushDeferredDraws();
			ASSERT_EQ(Device().drawn.size(), 1u);
			EXPECT_EQ(Device().drawn[0].pal, palette);
			EXPECT_TRUE(Device().drawn[0].pal_alive) << "the held draw reads a deleted palette";
			EXPECT_TRUE(Device().drawn[0].tex_alive);

			// The device has the palette in its pool now, and it goes with the pool.
			EXPECT_TRUE(Device().IsLive(palette));
			g_gs_device->PurgePool();
			EXPECT_FALSE(Device().IsLive(palette));
			g_gs_device->Destroy();
			g_gs_device.reset();
		}
	}

#ifdef PCSX2_DEVBUILD
	TEST_F(GSRendererSwap, DeletingATextureAHeldDrawUsesStopsADevelBuild)
	{
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		DrawSprite(kPaletteBP);
		DrawSprite(kFrameBP, PSMT8);
		const GSTexture* const palette = m_gs->m_mem.m_clut.GetGPUTexture();
		ASSERT_NE(palette, nullptr) << "the palette did not take the GPU road";
		EXPECT_DEATH(delete palette, "a texture deleted with deferred draws queued against it");
	}
#endif
} // namespace
