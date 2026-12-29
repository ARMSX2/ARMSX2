// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Sonic Unleashed copies two colour channels of its picture to another buffer and back with 16-bit draws. The renderer
// replaces each by a copy of the picture (GSHwHack::OI_SonicUnleashed). A buffer smaller than the picture is enlarged first.

#include "gs_hw_draw_harness.h"

#include "GS/Renderers/HW/GSTextureCache.h"

using namespace GSHWDrawHarness;

namespace
{
	constexpr u32 kPictureFBP = 0x40;
	constexpr u32 kSavedFBP = 0x100;

	/// Keeps the last copy between two textures and where it went.
	class CopyDevice final : public CaptureDevice
	{
	public:
		const GSTexture* from = nullptr;
		const GSTexture* to = nullptr;
		GSVector4i to_rect;

	protected:
		using CaptureDevice::DoStretchRect;
		void DoStretchRect(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect,
			ShaderConvertSelector shader, Filter filter) override
		{
			from = sTex;
			to = dTex;
			to_rect = GSVector4i(dRect);
			CaptureDevice::DoStretchRect(sTex, sRect, dTex, dRect, shader, filter);
		}
	};

	class GSSonicUnleashedCopy : public Fixture, public ::testing::WithParamInterface<float>
	{
	protected:
		void SetUp() override
		{
			Fixture::SetUp();
			GSConfig.UpscaleMultiplier = GetParam();
			GSConfig.BeforeDrawFunctionId = GSLookupBeforeDrawFunctionId("OI_SonicUnleashed");
			ASSERT_GE(GSConfig.BeforeDrawFunctionId, 0);
			BringUp();
			m_gs->UpdateRenderFixes();
		}
		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<CopyDevice>(); }

		/// A sprite 640 pixels wide in a frame 1024 wide, textured with the picture or with nothing.
		void Draw(u32 fbp, u32 frame_psm, int height, bool textured)
		{
			Packet p;
			Environment(p, fbp, frame_psm);
			Texture(p, kPictureFBP << 5, PSMCT16);
			GIFReg r = {};
			r.FRAME.FBP = fbp;
			r.FRAME.FBW = 16;
			r.FRAME.PSM = frame_psm;
			p.Reg(GIF_A_D_REG_FRAME_1, r);

			r.U64 = 0;
			r.TEX0.TBP0 = kPictureFBP << 5;
			r.TEX0.TBW = 16;
			r.TEX0.PSM = PSMCT16;
			r.TEX0.TW = 10;
			r.TEX0.TH = 10;
			r.TEX0.TCC = 1;
			r.TEX0.TFX = TFX_DECAL;
			p.Reg(GIF_A_D_REG_TEX0_1, r);

			r.U64 = 0;
			r.SCISSOR.SCAX1 = 639;
			r.SCISSOR.SCAY1 = height - 1;
			p.Reg(GIF_A_D_REG_SCISSOR_1, r);

			p.Vertex(0, 0, 0, 0, 0);
			p.Vertex(640 * 16, height * 16, 0, 640 * 16, height * 16);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.TME = textured;
			prim.FST = 1;
			p.Send(*m_gs, prim);
		}
	};
	INSTANTIATE_TEST_SUITE_P(Scales, GSSonicUnleashedCopy, ::testing::Values(0.5f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f));

	TEST_P(GSSonicUnleashedCopy, TheWholePictureIsCopied)
	{
		Draw(kPictureFBP, PSMCT32, 448, false);
		const GSTextureCache::Target* const picture =
			g_texture_cache->GetExactTarget(kPictureFBP << 5, 16, GSTextureCache::RenderTarget, kPictureFBP << 5);
		ASSERT_NE(picture, nullptr);
		const u32 draws = m_device->m_draws;

		Draw(kSavedFBP, PSMCT16, 224, true);
		EXPECT_EQ(m_device->m_draws, draws) << "the draw was not replaced";
		const CopyDevice& device = *static_cast<CopyDevice*>(m_device);
		EXPECT_EQ(device.from, picture->m_texture);
		EXPECT_TRUE(device.to_rect.eq(picture->m_texture->GetRect()))
			<< device.to_rect.z << "x" << device.to_rect.w << " of " << picture->m_texture->GetWidth() << "x" << picture->m_texture->GetHeight();
	}
} // namespace
