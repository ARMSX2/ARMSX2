// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the texture cache does when the device cannot make a texture or a readback buffer. The draw or the
// readback is given up, nothing is freed twice or used without being there, and the next one, with memory to
// spare again, works.

#include "gs_hw_draw_harness.h"
#include "GS/Renderers/HW/GSTextureCache.h"

using namespace GSHWDrawHarness;

namespace
{
	/// The None backend, out of memory for textures or for readback buffers while the test says so.
	class OutOfMemoryDevice final : public CaptureDevice
	{
	public:
		std::unique_ptr<GSDownloadTexture> CreateDownloadTexture(u32 width, u32 height, GSTexture::Format format) override
		{
			if (m_fail_downloads)
			{
				m_downloads_refused++;
				return nullptr;
			}
			m_downloads_made++;
			return CaptureDevice::CreateDownloadTexture(width, height, format);
		}

		bool m_fail_textures = false;
		bool m_fail_downloads = false;
		u32 m_textures_refused = 0;
		u32 m_downloads_refused = 0;
		u32 m_downloads_made = 0;

	protected:
		GSTexture* CreateSurface(GSTexture::Usage usage, int width, int height, int levels, GSTexture::Format format) override
		{
			if (m_fail_textures && usage == GSTexture::Texture)
			{
				m_textures_refused++;
				return nullptr;
			}
			return CaptureDevice::CreateSurface(usage, width, height, levels, format);
		}
	};

	class GSAllocationFailure : public Fixture
	{
	protected:
		void SetUp() override
		{
			Fixture::SetUp();
			GSConfig.UpscaleMultiplier = 1.0f;
			GSConfig.HWDownloadMode = GSHardwareDownloadMode::Enabled;
		}

		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<OutOfMemoryDevice>(); }

		OutOfMemoryDevice& Device() { return *static_cast<OutOfMemoryDevice*>(m_device); }

		/// A 512x448 sprite at frame block 0. With `texture`, textured from the frame's own block in `tex_psm`: the
		/// source of such a draw is for that draw only.
		void DrawFrame(bool texture, u32 tex_psm = PSMCT32)
		{
			Packet p;
			Environment(p, 0, PSMCT32);
			if (texture)
				Texture(p, 0, tex_psm);
			p.Vertex(0, 0, 0, 0, 0);
			p.Vertex(512 << 4, 448 << 4, 0, 512 << 4, 448 << 4);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.TME = texture;
			prim.FST = texture;
			p.Send(*m_gs, prim);
		}

		/// A draw that reads its own frame's block, with no target there yet, while no texture can be made: it is
		/// dropped, and the same draw afterwards is made.
		void DrawFromItsOwnFrame(u32 tex_psm)
		{
			Device().m_fail_textures = true;
			DrawFrame(true, tex_psm);
			EXPECT_GT(Device().m_textures_refused, 0u) << "the draw did not ask for a texture";
			EXPECT_EQ(m_device->m_draws, 0u);
			EXPECT_TRUE(g_texture_cache->GetSources().empty());

			Device().m_fail_textures = false;
			DrawFrame(true, tex_psm);
			EXPECT_EQ(m_device->m_draws, 1u);
		}
	};

	TEST_F(GSAllocationFailure, ADrawThatReadsItsOwnFrameIsDroppedWhenItsTextureCannotBeMade)
	{
		BringUp();
		DrawFromItsOwnFrame(PSMCT32);
	}

	// The same with the palette looked up on the GPU, where the texture holds the indices.
	TEST_F(GSAllocationFailure, ADrawThatReadsItsOwnFrameIsDroppedWhenItsIndexTextureCannotBeMade)
	{
		GSConfig.GPUPaletteConversion = true;
		BringUp();
		DrawFromItsOwnFrame(PSMT8);
	}

	TEST_F(GSAllocationFailure, ATextureReadbackIsGivenUpWhenItsBufferCannotBeMade)
	{
		BringUp();
		GIFRegTEX0 tex0 = {};
		tex0.TBP0 = 0x1000;
		tex0.TBW = 4;
		tex0.PSM = PSMCT32;
		tex0.TW = 8;
		tex0.TH = 8;
		const GSVector4i rect(0, 0, 256, 256);
		GSTextureCache::Source* const src = g_texture_cache->LookupSource(true, tex0, GIFRegTEXA{}, GIFRegCLAMP{}, rect, nullptr,
			false, false, GIFRegFRAME{});
		ASSERT_NE(src, nullptr);

		Device().m_fail_downloads = true;
		g_texture_cache->Read(src, rect);
		EXPECT_EQ(Device().m_downloads_refused, 1u);

		Device().m_fail_downloads = false;
		g_texture_cache->Read(src, rect);
		EXPECT_EQ(Device().m_downloads_made, 1u);
	}

	TEST_F(GSAllocationFailure, ATargetReadbackIsGivenUpWhenItsBufferCannotBeMade)
	{
		BringUp();
		DrawFrame(false);
		GSTextureCache::Target* const t = g_texture_cache->GetExactTarget(0, 10, GSTextureCache::RenderTarget, 0);
		ASSERT_NE(t, nullptr);

		Device().m_fail_downloads = true;
		g_texture_cache->Read(t, t->m_valid);
		EXPECT_EQ(Device().m_downloads_refused, 1u);

		Device().m_fail_downloads = false;
		g_texture_cache->Read(t, t->m_valid);
		EXPECT_EQ(Device().m_downloads_made, 1u);
	}

	// A readback that is finished at a later vsync: the one given up is not among those waiting.
	TEST_F(GSAllocationFailure, ALateReadbackIsGivenUpWhenItsBufferCannotBeMade)
	{
		GSConfig.HWDownloadMode = GSHardwareDownloadMode::Asynchronous;
		BringUp();
		DrawFrame(false);
		GSTextureCache::Target* const t = g_texture_cache->GetExactTarget(0, 10, GSTextureCache::RenderTarget, 0);
		ASSERT_NE(t, nullptr);

		Device().m_fail_downloads = true;
		ASSERT_TRUE(g_texture_cache->BeginLateRead(false));
		g_texture_cache->Read(t, t->m_valid);
		EXPECT_EQ(Device().m_downloads_refused, 1u);
		g_texture_cache->EndLateRead({});
		g_texture_cache->PublishLateReads();

		Device().m_fail_downloads = false;
		ASSERT_TRUE(g_texture_cache->BeginLateRead(false));
		g_texture_cache->Read(t, t->m_valid);
		EXPECT_EQ(Device().m_downloads_made, 1u);
		g_texture_cache->EndLateRead({});
		g_texture_cache->PublishLateReads();
	}
} // namespace
