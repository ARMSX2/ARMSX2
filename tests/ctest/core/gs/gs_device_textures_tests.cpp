// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The textures GSDevice looks after itself, whatever the backend: the pool that recycled ones wait in,
// and the output of a sharpening filter.

#include "gs_hw_draw_harness.h"

using namespace GSHWDrawHarness;

namespace
{
	class FailingDevice final : public CaptureDevice
	{
	public:
		static constexpr u32 NO_LIMIT = UINT32_MAX;
		u32 surfaces_left = NO_LIMIT; ///< How many more surfaces there is memory for.

	protected:
		GSTexture* CreateSurface(GSTexture::Usage usage, int width, int height, int levels, GSTexture::Format format) override
		{
			if (surfaces_left == 0)
				return nullptr;
			if (surfaces_left != NO_LIMIT)
				surfaces_left--;
			return CaptureDevice::CreateSurface(usage, width, height, levels, format);
		}

		bool DoFSR1EASU(GSTexture* sTex, GSTexture* dTex, const std::array<u32, NUM_FSR1_CONSTANTS>& constants) override
		{
			return sTex && dTex;
		}

		bool DoFSR1RCAS(GSTexture* sTex, GSTexture* dTex, const std::array<u32, NUM_FSR1_CONSTANTS>& constants) override
		{
			return sTex && dTex && sTex != dTex;
		}
	};

	class GSDeviceTextures : public Fixture
	{
	protected:
		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<FailingDevice>(); }

		void SetUp() override
		{
			Fixture::SetUp();
			BringUp();
		}

		FailingDevice* Device() { return static_cast<FailingDevice*>(m_device); }

		static u64 Pooled() { return g_gs_device->GetPoolMemoryUsage(); }

		/// Puts a new texture, or a render target, into the pool.
		static void Pool(bool texture)
		{
			g_gs_device->Recycle(texture ? g_gs_device->CreateTexture(64, 64, 1, GSTexture::Format::Color) :
			                               g_gs_device->CreateRenderTarget(64, 64, GSTexture::Format::Color));
		}
	};

	TEST_F(GSDeviceTextures, APooledTextureIsFreedAtItsAge)
	{
		for (const bool texture : {true, false})
		{
			SCOPED_TRACE(texture ? "texture" : "target");
			const u64 empty = Pooled();
			Pool(texture);
			ASSERT_GT(Pooled(), empty);
			for (u32 i = 1; i < g_gs_device->GetPoolMaxAge(texture); i++)
				g_gs_device->AgePool();
			EXPECT_GT(Pooled(), empty);
			g_gs_device->AgePool();
			EXPECT_EQ(Pooled(), empty);
		}
	}

	// While presents are skipped to cap the frame rate the pool is only looked at every fourth frame.
	TEST_F(GSDeviceTextures, SkippedPresentsFreeAPooledTextureWithinFourFramesOfItsAge)
	{
		for (const bool texture : {true, false})
		{
			SCOPED_TRACE(texture ? "texture" : "target");
			const u64 empty = Pooled();
			Pool(texture);
			ASSERT_GT(Pooled(), empty);
			for (u32 i = 1; i < g_gs_device->GetPoolMaxAge(texture); i++)
				g_gs_device->AgePoolAfterPresentCapSkip();
			EXPECT_GT(Pooled(), empty);
			for (u32 i = 0; i < 4; i++)
				g_gs_device->AgePoolAfterPresentCapSkip();
			EXPECT_EQ(Pooled(), empty);
		}
	}

	// A draw's copy of its target is written by the GPU, which ends the render pass anyway, so its maker asks for a
	// texture that this frame has used already. Every other new texture is uploaded to, and an upload to one that this
	// frame has used costs a pass.
	TEST_F(GSDeviceTextures, ATextureOfThisFrameIsUsedAgainWhereTheCallerAsks)
	{
		const auto make = [](bool prefer_reuse) { return g_gs_device->CreateTexture(64, 64, 1, GSTexture::Format::Color, prefer_reuse); };
		GSTexture* const copy = make(true);
		g_gs_device->Recycle(copy);
		EXPECT_EQ(make(true), copy);
		g_gs_device->Recycle(copy);

		GSTexture* const upload = make(false);
		EXPECT_NE(upload, copy);
		g_gs_device->Recycle(upload);

		g_gs_device->AgePool();
		GSTexture* const next = make(false);
		EXPECT_TRUE(next == copy || next == upload);
		g_gs_device->Recycle(next);
	}

	TEST_F(GSDeviceTextures, ASharpenedPictureHasTheSizeItIsShownAt)
	{
		GSTexture* const picture = g_gs_device->CreateRenderTarget(64, 32, GSTexture::Format::Color);
		ASSERT_TRUE(picture);
		const GSVector4i whole(0, 0, 64, 32);
		const auto sharpen = [&](int width, int height, GSVector4i& rect) {
			GSTexture* tex = picture;
			GSVector4 uv(0.0f, 0.0f, 1.0f, 1.0f);
			rect = whole;
			g_gs_device->CAS(tex, rect, uv, GSVector4(0, 0, width, height), false);
			return tex;
		};

		GSVector4i rect;
		GSTexture* const first = sharpen(128, 64, rect);
		ASSERT_NE(first, picture);
		EXPECT_EQ(first->GetSize(), GSVector2i(128, 64));
		EXPECT_TRUE(rect.eq(GSVector4i(0, 0, 128, 64)));
		EXPECT_EQ(sharpen(128, 64, rect), first); // the same size again: the same texture

		for (const GSVector2i& size : {GSVector2i(128, 96), GSVector2i(160, 96)})
		{
			GSTexture* const tex = sharpen(size.x, size.y, rect);
			ASSERT_NE(tex, picture);
			EXPECT_EQ(tex->GetSize(), size);
		}

		// Without memory for the output the picture is shown as it is, and the next one is tried again.
		Device()->surfaces_left = 0;
		EXPECT_EQ(sharpen(320, 160, rect), picture);
		EXPECT_TRUE(rect.eq(whole));
		Device()->surfaces_left = FailingDevice::NO_LIMIT;
		EXPECT_NE(sharpen(320, 160, rect), picture);

		g_gs_device->Recycle(picture);
	}

	// FSR1 is two passes with a texture each. With memory for only the first texture the picture is shown
	// as it is.
	TEST_F(GSDeviceTextures, AnFSR1PictureNeedsBothItsTextures)
	{
		GSTexture* const picture = g_gs_device->CreateRenderTarget(64, 32, GSTexture::Format::Color);
		ASSERT_TRUE(picture);
		const auto upscale = [&]() {
			GSTexture* tex = picture;
			GSVector4i rect(0, 0, 64, 32);
			GSVector4 uv(0.0f, 0.0f, 1.0f, 1.0f);
			g_gs_device->FSR1Upscale(tex, rect, uv, GSVector4(0, 0, 128, 64));
			return tex;
		};

		for (const u32 surfaces : {0u, 1u})
		{
			SCOPED_TRACE(surfaces);
			Device()->surfaces_left = surfaces;
			EXPECT_EQ(upscale(), picture);
			EXPECT_EQ(Device()->surfaces_left, 0u);
		}

		Device()->surfaces_left = FailingDevice::NO_LIMIT;
		GSTexture* const shown = upscale();
		ASSERT_TRUE(shown);
		ASSERT_NE(shown, picture);
		EXPECT_EQ(shown->GetSize(), GSVector2i(128, 64));

		g_gs_device->Recycle(picture);
	}
} // namespace
