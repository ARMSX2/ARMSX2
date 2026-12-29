// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Native scaling draws a downscale at 1x, its depth buffer included. When a later draw uses that depth buffer with a colour
// target that is still upscaled, the depth is brought to the colour target's scale: its contents have to fill the new
// texture, whose size rounds up like every other target's.

#include "gs_hw_draw_harness.h"

#include "GS/Renderers/HW/GSTextureCache.h"

#include <string>

using namespace GSHWDrawHarness;

namespace
{
	constexpr u32 kFrameFBP = 0;
	constexpr u32 kZBP = 0x100;
	constexpr u32 kHalfFBP = 0x1a0;
	constexpr int kWidth = 640;
	constexpr int kHeight = 448;

	class CopyDevice final : public CaptureDevice
	{
	public:
		struct Copy
		{
			const GSTexture* from;
			const GSTexture* to;
			GSVector4 to_rect;
		};
		std::vector<Copy> copies;

		/// Leaves contents in the targets of a draw, as a device that draws does.
		void DoRenderHW(GSHWDrawConfig& config) override
		{
			for (GSTexture* t : {config.rt, config.ds})
			{
				if (t)
					t->SetState(GSTexture::State::Dirty);
			}
			CaptureDevice::DoRenderHW(config);
		}

	protected:
		using CaptureDevice::DoStretchRect;
		void DoStretchRect(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect,
			ShaderConvertSelector shader, Filter filter) override
		{
			copies.push_back({sTex, dTex, dRect});
			CaptureDevice::DoStretchRect(sTex, sRect, dTex, dRect, shader, filter);
		}
		void DoCopyRect(GSTexture* sTex, GSTexture* dTex, const GSVector4i& r, u32 destX, u32 destY) override
		{
			const GSVector4i to(destX, destY, destX + r.width(), destY + r.height());
			copies.push_back({sTex, dTex, GSVector4(to)});
			CaptureDevice::DoCopyRect(sTex, dTex, r, destX, destY);
		}
	};

	class GSDepthRescale : public Fixture, public ::testing::WithParamInterface<float>
	{
	protected:
		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<CopyDevice>(); }
		CopyDevice& Device() { return *static_cast<CopyDevice*>(m_device); }

		void SetUp() override
		{
			Fixture::SetUp();
			GSConfig.UpscaleMultiplier = GetParam();
			GSConfig.UserHacks_NativeScaling = GSNativeScaling::Normal;
			BringUp();
		}

		/// A sprite from the top left corner of the frame at `fbp`. With `depth` it tests and writes the depth buffer. With
		/// `halve` it draws the frame at kFrameFBP at half its size.
		void Send(u32 fbp, int width, int height, bool depth, bool halve)
		{
			Packet p;
			Environment(p, fbp, PSMCT32);
			GIFReg r = {};
			r.SCISSOR.SCAX1 = width - 1;
			r.SCISSOR.SCAY1 = height - 1;
			p.Reg(GIF_A_D_REG_SCISSOR_1, r);

			r.U64 = 0;
			r.ZBUF.ZBP = kZBP;
			r.ZBUF.PSM = PSMZ32;
			r.ZBUF.ZMSK = !depth;
			p.Reg(GIF_A_D_REG_ZBUF_1, r);

			r.U64 = 0;
			r.TEST.ZTE = 1;
			r.TEST.ZTST = depth ? ZTST_GEQUAL : ZTST_ALWAYS;
			p.Reg(GIF_A_D_REG_TEST_1, r);

			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			if (halve)
			{
				r.U64 = 0;
				r.TEX0.TBP0 = kFrameFBP << 5;
				r.TEX0.TBW = 10;
				r.TEX0.PSM = PSMCT32;
				r.TEX0.TW = 10;
				r.TEX0.TH = 9;
				r.TEX0.TCC = 1;
				r.TEX0.TFX = TFX_DECAL;
				p.Reg(GIF_A_D_REG_TEX0_1, r);

				r.U64 = 0;
				r.TEX1.MMAG = 1;
				r.TEX1.MMIN = 1;
				p.Reg(GIF_A_D_REG_TEX1_1, r);
				prim.TME = 1;
				prim.FST = 1;
			}

			p.Vertex(0, 0, 1, 0, 0);
			p.Vertex(width << 4, height << 4, 1, width << 5, height << 5);
			p.Send(*m_gs, prim);
		}

		static GSTextureCache::Target* Target(u32 fbp, int type)
		{
			return g_texture_cache->GetExactTarget(fbp << 5, 10, type, fbp << 5);
		}
	};

	TEST_P(GSDepthRescale, TheDepthFillsATextureOfTheColourTargetsScale)
	{
		Send(kFrameFBP, kWidth, kHeight, false, false);
		Send(kHalfFBP, kWidth / 2, kHeight / 2, true, true);
		const GSTextureCache::Target* const depth = Target(kZBP, GSTextureCache::DepthStencil);
		ASSERT_NE(depth, nullptr);
		ASSERT_EQ(depth->m_scale, 1.0f);
		const GSTexture* const native = depth->m_texture;
		const GSVector2i native_size = native->GetSize();

		Device().copies.clear();
		Send(kFrameFBP, kWidth, kHeight, true, false);
		ASSERT_EQ(Target(kFrameFBP, GSTextureCache::RenderTarget)->m_scale, GetParam());
		ASSERT_EQ(Target(kZBP, GSTextureCache::DepthStencil), depth);
		EXPECT_EQ(depth->m_scale, GetParam());

		const CopyDevice::Copy* rescale = nullptr;
		for (const CopyDevice::Copy& c : Device().copies)
		{
			if (c.from == native && !rescale)
				rescale = &c;
		}
		ASSERT_NE(rescale, nullptr) << "the depth at 1x was not copied";
		const GSVector2i scaled(GSTextureCache::ScaleNativeToDevice(native_size.x, GetParam()),
			GSTextureCache::ScaleNativeToDevice(native_size.y, GetParam()));
		EXPECT_EQ(rescale->to->GetSize().x, scaled.x);
		EXPECT_EQ(rescale->to->GetSize().y, scaled.y);
		EXPECT_EQ(rescale->to_rect.x, 0.0f);
		EXPECT_EQ(rescale->to_rect.y, 0.0f);
		EXPECT_EQ(rescale->to_rect.z, static_cast<float>(scaled.x));
		EXPECT_EQ(rescale->to_rect.w, static_cast<float>(scaled.y));
	}

	// The settings offer steps of a quarter, which make a target's height (a multiple of 32) whole. The settings file takes
	// any number: at 1.3 the height is not whole.
	INSTANTIATE_TEST_SUITE_P(Scales, GSDepthRescale, ::testing::Values(1.25f, 1.3f, 1.5f, 2.0f, 2.5f),
		[](const ::testing::TestParamInfo<float>& info) { return "x" + std::to_string(static_cast<int>(info.param * 100.0f)); });
} // namespace
