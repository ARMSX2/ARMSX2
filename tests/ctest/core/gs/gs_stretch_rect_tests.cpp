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
		GSVector4 src_rect;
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
			m_stretches.push_back({sTex, sRect, dRect, shader, filter});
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

	TEST_F(GSStretchRect, EachRectangleOfAListKeepsItsOwnSourceMaskAndFilter)
	{
		GSTexture* const other = g_gs_device->CreateRenderTarget(64, 32, GSTexture::Format::Color);
		ASSERT_TRUE(other);
		Stretches().clear();

		GSDevice::MultiStretchRect rects[2];
		for (int i = 0; i < 2; i++)
		{
			rects[i].src = i ? other : m_colour;
			rects[i].src_rect = GSVector4(0.5f * i, 0.0f, 0.5f * (i + 1), 1.0f);
			rects[i].dst_rect = GSVector4(64.0f * i, 0.0f, 64.0f * (i + 1), 64.0f);
		}
		rects[0].filter = Nearest;
		rects[0].wmask = static_cast<u8>(0x8);
		rects[1].filter = Biln;
		rects[1].wmask = static_cast<u8>(0x7);

		g_gs_device->DrawMultiStretchRects(rects, 2, m_scaled);
		ASSERT_EQ(Stretches().size(), 2u);
		for (int i = 0; i < 2; i++)
		{
			SCOPED_TRACE(i);
			EXPECT_EQ(Stretches()[i].src, rects[i].src);
			EXPECT_TRUE((Stretches()[i].src_rect == rects[i].src_rect).alltrue());
			EXPECT_TRUE((Stretches()[i].dst_rect == rects[i].dst_rect).alltrue());
			EXPECT_EQ(Stretches()[i].shader.Mask(), rects[i].wmask.wrgba);
			EXPECT_EQ(Stretches()[i].filter, rects[i].filter);
		}
		g_gs_device->Recycle(other);
	}

	// The caller picks the filter of a colour-to-depth list in the shader it passes, whatever the
	// rectangles' own filter says.
	TEST_F(GSStretchRect, AColourToDepthListKeepsTheShadersFilter)
	{
		GSDevice::MultiStretchRect rect;
		rect.src = m_colour;
		rect.src_rect = GSVector4(0.0f, 0.0f, 1.0f, 1.0f);
		rect.dst_rect = GSVector4(0.0f, 0.0f, 128.0f, 64.0f);
		rect.wmask = static_cast<u8>(0xF);
		for (const Filter in_shader : {Nearest, Biln})
		{
			for (const Filter in_rect : {Nearest, Biln})
			{
				SCOPED_TRACE(::testing::Message() << "shader " << static_cast<int>(in_shader) << " rectangle " << static_cast<int>(in_rect));
				rect.filter = in_rect;
				Stretches().clear();
				g_gs_device->DrawMultiStretchRects(&rect, 1, m_depth,
					GetConvertShader(GSTexture::Format::Color, m_depth->GetFormat(), 32, 32, 0xF, in_shader));
				ASSERT_EQ(Stretches().size(), 1u);
				EXPECT_EQ(Stretches()[0].shader.GetFilter(), in_shader);
				EXPECT_EQ(Stretches()[0].filter, Nearest);
			}
		}
	}
} // namespace
