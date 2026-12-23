// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the texture cache does when the device cannot make a texture. The draw is given up, nothing is freed twice,
// and the next one, with memory to spare again, works.

#include "gs_hw_draw_harness.h"
#include "GS/Renderers/HW/GSTextureCache.h"

using namespace GSHWDrawHarness;

namespace
{
	/// The None backend, out of memory for textures while the test says so.
	class OutOfMemoryDevice final : public CaptureDevice
	{
	public:
		bool m_fail_textures = false;
		u32 m_textures_refused = 0;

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
		}

		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<OutOfMemoryDevice>(); }

		OutOfMemoryDevice& Device() { return *static_cast<OutOfMemoryDevice*>(m_device); }

		/// A 512x448 sprite at frame block 0, textured from the frame's own block in `tex_psm`: the source of such a draw
		/// is for that draw only.
		void DrawFrame(u32 tex_psm)
		{
			Packet p;
			Environment(p, 0, PSMCT32);
			Texture(p, 0, tex_psm);
			p.Vertex(0, 0, 0, 0, 0);
			p.Vertex(512 << 4, 448 << 4, 0, 512 << 4, 448 << 4);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.TME = 1;
			prim.FST = 1;
			p.Send(*m_gs, prim);
		}

		/// A draw that reads its own frame's block, with no target there yet, while no texture can be made: it is
		/// dropped, and the same draw afterwards is made.
		void DrawFromItsOwnFrame(u32 tex_psm)
		{
			Device().m_fail_textures = true;
			DrawFrame(tex_psm);
			EXPECT_GT(Device().m_textures_refused, 0u) << "the draw did not ask for a texture";
			EXPECT_EQ(m_device->m_draws, 0u);
			EXPECT_TRUE(g_texture_cache->GetSources().empty());

			Device().m_fail_textures = false;
			DrawFrame(tex_psm);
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
} // namespace
