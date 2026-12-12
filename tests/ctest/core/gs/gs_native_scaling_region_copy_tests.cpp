// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Native scaling copies an upscaled target to scale 1 before a downscale draw reads it. Urban Reign
// halves its frame in 64 pixel strips, each reading the frame one page further on, so the draw reads
// the copy at that page's place in the target and the copy has to put the strip there.

#include "gs_hw_draw_harness.h"

#include <string>

using namespace GSHWDrawHarness;

namespace
{
	constexpr u32 FRAME_FBP = 0; // 640x448 C32 at block 0
	constexpr u32 HALF_FBP = 0x1a4; // 320x224 C32 at block 0x3480

	struct Copy
	{
		GSVector2i src_size;
		GSVector2i dst_size;
		GSVector4 src_rect;
		GSVector4 dst_rect;
		bool filtered;
	};

	class CopyDevice final : public CaptureDevice
	{
	public:
		using CaptureDevice::DoStretchRect;
		void DoStretchRect(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect,
			ShaderConvertSelector shader, Filter filter) override
		{
			m_copies.push_back({sTex->GetSize(), dTex->GetSize(), sRect, dRect, false});
			CaptureDevice::DoStretchRect(sTex, sRect, dTex, dRect, shader, filter);
		}

		void DoFilteredDownsampleTexture(GSTexture* sTex, GSTexture* dTex, u32 downsample_factor,
			const GSVector2i& clamp_min, const GSVector4& dRect) override
		{
			m_copies.push_back({sTex->GetSize(), dTex->GetSize(), GSVector4::zero(), dRect, true});
			CaptureDevice::DoFilteredDownsampleTexture(sTex, dTex, downsample_factor, clamp_min, dRect);
		}

		std::vector<Copy> m_copies;
	};

	struct Case
	{
		GSNativeScaling mode;
		float scale;
	};

	std::string CaseName(const ::testing::TestParamInfo<Case>& info)
	{
		static constexpr const char* modes[] = {"Off", "Normal", "Aggressive", "NormalUpscaled", "AggressiveUpscaled"};
		const int tenths = static_cast<int>(info.param.scale * 10.0f + 0.5f);
		return std::string(modes[static_cast<int>(info.param.mode)]) + "_" + std::to_string(tenths / 10) + "_" + std::to_string(tenths % 10) + "x";
	}

	class GSNativeScalingRegionCopy : public Fixture, public ::testing::WithParamInterface<Case>
	{
	protected:
		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<CopyDevice>(); }
		CopyDevice& Device() { return *static_cast<CopyDevice*>(m_device); }

		bool Fractional() const { return GetParam().scale != static_cast<float>(static_cast<int>(GetParam().scale)); }

		void SetUp() override
		{
			Fixture::SetUp();
			GSConfig.UpscaleMultiplier = GetParam().scale;
			GSConfig.UserHacks_NativeScaling = GetParam().mode;
			GSConfig.UserHacks_TextureInsideRt = GSTextureInRtMode::InsideTargets;
			BringUp();

			// The frame the strips read.
			Packet p;
			Environment(p, FRAME_FBP, PSMCT32);
			p.Vertex(0, 0, 0, 0, 0);
			p.Vertex(640 << 4, 448 << 4, 0, 0, 0);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			p.Send(*m_gs, prim);
		}

		// A bilinear 2:1 sprite into the half-size buffer that reads tex_w x 448 texels at block tbp of
		// the frame and writes them from x = dst_x.
		void HalveInto(u32 tbp, u32 tw, int tex_w, int dst_x)
		{
			Packet p;
			GIFReg r = {};

			r.U64 = 0;
			r.SCISSOR.SCAX1 = 319;
			r.SCISSOR.SCAY1 = 223;
			p.Reg(GIF_A_D_REG_SCISSOR_1, r);

			r.U64 = 0;
			r.FRAME.FBP = HALF_FBP;
			r.FRAME.FBW = 5;
			r.FRAME.PSM = PSMCT32;
			p.Reg(GIF_A_D_REG_FRAME_1, r);

			r.U64 = 0;
			r.TEX0.TBP0 = tbp;
			r.TEX0.TBW = 10;
			r.TEX0.PSM = PSMCT32;
			r.TEX0.TW = tw;
			r.TEX0.TH = 9;
			r.TEX0.TCC = 1;
			r.TEX0.TFX = TFX_DECAL;
			p.Reg(GIF_A_D_REG_TEX0_1, r);

			r.U64 = 0;
			r.TEX1.MMAG = 1;
			r.TEX1.MMIN = 1;
			p.Reg(GIF_A_D_REG_TEX1_1, r);

			r.U64 = 0;
			r.CLAMP.WMS = CLAMP_CLAMP;
			r.CLAMP.WMT = CLAMP_CLAMP;
			p.Reg(GIF_A_D_REG_CLAMP_1, r);

			p.Vertex(dst_x << 4, 0, 0, 0, 0);
			p.Vertex((dst_x + tex_w / 2) << 4, 224 << 4, 0, tex_w << 4, 448 << 4);

			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.TME = 1;
			prim.FST = 1;
			Device().m_copies.clear();
			p.Send(*m_gs, prim);
		}

		// The copy that made the draw's scale-1 source, out of the upscaled frame.
		const Copy* SourceCopy()
		{
			const Copy* found = nullptr;
			for (const Copy& c : Device().m_copies)
			{
				if (c.dst_size == GSVector2i(640, 448) && c.src_size.x > c.dst_size.x)
				{
					EXPECT_EQ(found, nullptr) << "more than one scale-1 copy";
					found = &c;
				}
			}
			return found;
		}
	};
} // namespace

TEST_P(GSNativeScalingRegionCopy, StripLandsAtItsRegion)
{
	HalveInto(0x20, 6, 64, 32); // the second strip: texels 64-127 of the frame

	const Copy* copy = SourceCopy();
	ASSERT_NE(copy, nullptr);
	EXPECT_EQ(copy->filtered, !Fractional());
	if (copy->filtered)
	{
		// The box filter writes one texel either side of what the draw reads.
		EXPECT_LE(copy->dst_rect.x, 64.0f);
		EXPECT_GE(copy->dst_rect.z, 128.0f);
		EXPECT_GT(copy->dst_rect.x, 0.0f);
	}
	else
	{
		EXPECT_FLOAT_EQ(copy->dst_rect.x, 64.0f);
		EXPECT_FLOAT_EQ(copy->dst_rect.y, 0.0f);
		EXPECT_FLOAT_EQ(copy->dst_rect.z, 128.0f);
		EXPECT_FLOAT_EQ(copy->dst_rect.w, 448.0f);
		EXPECT_FLOAT_EQ(copy->src_rect.x, 0.1f);
		EXPECT_FLOAT_EQ(copy->src_rect.y, 0.0f);
		EXPECT_FLOAT_EQ(copy->src_rect.z, 0.2f);
		EXPECT_FLOAT_EQ(copy->src_rect.w, 1.0f);
	}
}

TEST_P(GSNativeScalingRegionCopy, FullWidthCopyStartsAtZero)
{
	HalveInto(0, 10, 640, 0);

	const Copy* copy = SourceCopy();
	ASSERT_NE(copy, nullptr);
	EXPECT_EQ(copy->filtered, !Fractional());
	EXPECT_FLOAT_EQ(copy->dst_rect.x, 0.0f);
	EXPECT_FLOAT_EQ(copy->dst_rect.y, 0.0f);
	EXPECT_FLOAT_EQ(copy->dst_rect.z, 640.0f);
	EXPECT_FLOAT_EQ(copy->dst_rect.w, 448.0f);
	if (!copy->filtered)
	{
		EXPECT_FLOAT_EQ(copy->src_rect.x, 0.0f);
		EXPECT_FLOAT_EQ(copy->src_rect.z, 1.0f);
	}
}

INSTANTIATE_TEST_SUITE_P(Modes, GSNativeScalingRegionCopy,
	::testing::Values(
		Case{GSNativeScaling::Normal, 1.5f},
		Case{GSNativeScaling::Aggressive, 1.5f},
		Case{GSNativeScaling::NormalUpscaled, 1.5f},
		Case{GSNativeScaling::AggressiveUpscaled, 1.5f},
		Case{GSNativeScaling::Aggressive, 2.5f},
		Case{GSNativeScaling::Normal, 2.0f},
		Case{GSNativeScaling::AggressiveUpscaled, 3.0f}),
	CaseName);
