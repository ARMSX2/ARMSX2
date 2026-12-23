// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What GSDevice's shared stretches hand to a backend. The colour-to-depth conversions filter in the
// shader (ShaderConvertSelector::SupportsBilinear), so a bilinear stretch through one asks for the
// filtering shader and a point sampler, never a bilinear sampler.

#include "gs_hw_draw_harness.h"

using namespace GSHWDrawHarness;

namespace
{
	struct Stretch
	{
		GSTexture* src;
		GSVector4 dst_rect;
		ShaderConvertSelector shader;
		Filter filter;
	};

	class StretchDevice final : public CaptureDevice
	{
	public:
		using CaptureDevice::DoStretchRect;
		void DoStretchRect(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect,
			ShaderConvertSelector shader, Filter filter) override
		{
			m_stretches.push_back({sTex, dRect, shader, filter});
		}

		std::vector<Stretch> m_stretches;
	};

	class GSStretchRect : public Fixture
	{
	protected:
		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<StretchDevice>(); }

		void SetUp() override
		{
			Fixture::SetUp();
			BringUp();
			m_colour = g_gs_device->CreateRenderTarget(64, 32, GSTexture::Format::Color);
			m_scaled = g_gs_device->CreateRenderTarget(128, 64, GSTexture::Format::Color);
			m_depth = g_gs_device->CreateDepthStencil(128, 64);
			ASSERT_TRUE(m_colour && m_scaled && m_depth);
			Stretches().clear();
		}

		void TearDown() override
		{
			for (GSTexture* t : {m_colour, m_scaled, m_depth})
			{
				if (t)
					g_gs_device->Recycle(t);
			}
			Fixture::TearDown();
		}

		std::vector<Stretch>& Stretches() { return static_cast<StretchDevice*>(m_device)->m_stretches; }

		GSTexture* m_colour = nullptr;
		GSTexture* m_scaled = nullptr;
		GSTexture* m_depth = nullptr;
	};

	TEST_F(GSStretchRect, ABilinearColourToDepthStretchFiltersInTheShader)
	{
		for (const u32 bpp : {16u, 24u, 32u})
		{
			SCOPED_TRACE(bpp);
			Stretches().clear();
			g_gs_device->StretchRectAuto(m_colour, m_depth, Biln, 32, bpp);
			ASSERT_EQ(Stretches().size(), 1u);
			EXPECT_TRUE(Stretches()[0].shader.SupportsBilinear());
			EXPECT_TRUE(Stretches()[0].shader.Biln());
			EXPECT_EQ(Stretches()[0].filter, Nearest);
		}
	}

	TEST_F(GSStretchRect, OtherStretchesKeepTheSamplersFilter)
	{
		g_gs_device->StretchRectAuto(m_colour, m_depth, Nearest);
		g_gs_device->StretchRectAuto(m_colour, m_scaled, Biln);
		ASSERT_EQ(Stretches().size(), 2u);
		EXPECT_FALSE(Stretches()[0].shader.Biln());
		EXPECT_EQ(Stretches()[0].filter, Nearest);
		EXPECT_FALSE(Stretches()[1].shader.Biln());
		EXPECT_EQ(Stretches()[1].filter, Biln);
	}
} // namespace
