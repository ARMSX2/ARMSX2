// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A draw with forced trilinear filtering has the device build a texture's smaller levels from its base level. A
// replacement texture that came with smaller levels of its own keeps those.

#include "gs_hw_draw_harness.h"

#include "GS/Renderers/HW/GSTextureReplacements.h"

using namespace GSHWDrawHarness;

namespace
{
	/// Counts how often its smaller levels are built, and keeps which levels were uploaded.
	class LevelTexture final : public GSTexture
	{
	public:
		LevelTexture(Usage usage, int width, int height, int levels, Format format)
		{
			m_usage = usage;
			m_size = GSVector2i(width, height);
			m_mipmap_levels = levels;
			m_format = format;
		}

		void* GetNativeHandle() const override { return nullptr; }
		void Unmap() override {}
		void GenerateMipmap() override { built++; }
#ifdef PCSX2_DEVBUILD
		void SetDebugName(std::string_view) override {}
#endif

		int built = 0;
		std::vector<int> uploaded;

	protected:
		bool DoUpdate(const GSVector4i&, const void*, int, int layer) override
		{
			uploaded.push_back(layer);
			m_needs_mipmaps_generated = true; // after an upload to any level, as OpenGL has it
			return true;
		}
		bool DoMap(GSMap&, const GSVector4i*, int) override { return false; }
	};

	class LevelDevice final : public CaptureDevice
	{
	protected:
		GSTexture* CreateSurface(GSTexture::Usage usage, int width, int height, int levels, GSTexture::Format format) override
		{
			return new LevelTexture(usage, width, height, levels, format);
		}
	};

	/// `generated` is whether the texture upscaler made the texture, and not a pack.
	class GSTextureReplacementMipmaps : public Fixture, public ::testing::WithParamInterface<bool>
	{
	protected:
		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<LevelDevice>(); }
	};

	TEST_P(GSTextureReplacementMipmaps, TheLevelsItCameWithAreKept)
	{
		BringUp();

		GSTextureReplacements::ReplacementTexture rtex = {};
		rtex.width = 8;
		rtex.height = 8;
		rtex.format = GSTexture::Format::Color;
		rtex.pitch = 8 * sizeof(u32);
		rtex.data.resize(rtex.pitch * 8);
		rtex.generated = GetParam();
		for (u32 size = 4; size > 0; size /= 2)
			rtex.mips.push_back({size, size, static_cast<u32>(size * sizeof(u32)), std::vector<u8>(size * size * sizeof(u32))});

		LevelTexture* const tex = static_cast<LevelTexture*>(GSTextureReplacements::CreateReplacementTexture(rtex));
		ASSERT_NE(tex, nullptr);
		ASSERT_EQ(tex->GetMipmapLevels(), 4);
		EXPECT_EQ(tex->uploaded, (std::vector<int>{0, 1, 2, 3}));

		tex->GenerateMipmapsIfNeeded();
		EXPECT_EQ(tex->built, 0);
		g_gs_device->Recycle(tex);
	}

	INSTANTIATE_TEST_SUITE_P(Origins, GSTextureReplacementMipmaps, ::testing::Bool(),
		[](const ::testing::TestParamInfo<bool>& info) { return info.param ? "Upscaler" : "Pack"; });

	TEST_F(GSTextureReplacementMipmaps, ATextureWithNoneOfItsOwnGetsThemBuilt)
	{
		BringUp();
		LevelTexture* const tex = static_cast<LevelTexture*>(g_gs_device->CreateTexture(8, 8, 4, GSTexture::Format::Color));
		ASSERT_NE(tex, nullptr);
		tex->GenerateMipmapsIfNeeded();
		EXPECT_EQ(tex->built, 1);
		g_gs_device->Recycle(tex);
	}
} // namespace
