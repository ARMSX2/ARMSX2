// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A texture is named over the levels its draw can reach: the first one alone up close, all of them
// further away, the small ones alone in the distance. A texture pack made with only one of these names
// has to be used for the others, or the game's own texture comes back as the camera moves.

#include "gs_hw_draw_harness.h"

#include "GS/Renderers/HW/GSTextureCache.h"
#include "GS/Renderers/HW/GSTextureReplacements.h"
#include "VMManager.h"

#include "common/FileSystem.h"
#include "common/Image.h"
#include "common/Path.h"

#include <cinttypes>

using namespace GSHWDrawHarness;

namespace
{
	constexpr const char* kSerial = "TEST-00000";
	constexpr u32 kTexTBP = 0x2800;
	constexpr u32 kSecondTexTBP = 0x2C00; // left black
	constexpr int kPackSize = 128; // the game's own texture is 64x64

	// A fixed level of detail in sixteenths: 0 is up close, 4 is part of the way to the second level,
	// 16 is the second level itself.
	constexpr s32 kNear = 0;
	constexpr s32 kFar = 4;
	constexpr s32 kDistant = 16;

	class SizeDevice final : public CaptureDevice
	{
	public:
		void DoRenderHW(GSHWDrawConfig& config) override
		{
			CaptureDevice::DoRenderHW(config);
			m_tex_width = config.tex ? config.tex->GetWidth() : 0;
			m_lod_offset = config.cb_ps.LODParams.z;
		}

		int m_tex_width = 0;
		float m_lod_offset = 0.0f;
	};

	class GSReplacementLevels : public Fixture
	{
	protected:
		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<SizeDevice>(); }

		void SetUp() override
		{
			Fixture::SetUp();
			GSConfig.HWMipmap = true;
			GSConfig.TriFilter = TriFiltering::Automatic;
			GSConfig.TexturePreloading = TexturePreloadingLevel::Full;
			GSConfig.LoadTextureReplacements = true;
			GSConfig.LoadTextureReplacementsAsync = false;
			GSConfig.PrecacheTextureReplacements = false;

			m_saved_textures = EmuFolders::Textures;
			EmuFolders::Textures = Path::Combine(::testing::TempDir(), "gs_replacement_levels");
			m_pack = Path::Combine(EmuFolders::Textures, std::string(kSerial) + FS_OSPATH_SEPARATOR_STR "replacements");
			FileSystem::RecursiveDeleteDirectory(EmuFolders::Textures.c_str());
			ASSERT_TRUE(FileSystem::CreateDirectoryPath(m_pack.c_str(), true));
			VMManager::Internal::SetDiscSerialForTests(kSerial);
			BringUp();
			FillTexture();
		}

		void TearDown() override
		{
			Fixture::TearDown();
			GSTextureReplacements::SetCacheBudgetForTests(0);
			VMManager::Internal::SetDiscSerialForTests({});
			GSTextureReplacements::Shutdown();
			FileSystem::RecursiveDeleteDirectory(EmuFolders::Textures.c_str());
			EmuFolders::Textures = m_saved_textures;
		}

		GIFRegTEX0 Tex0() const
		{
			GIFRegTEX0 r = {};
			r.TBP0 = m_tbp;
			r.TBW = 1;
			r.PSM = PSMCT32;
			r.TW = 6;
			r.TH = 6;
			r.TCC = 1;
			r.TFX = TFX_DECAL;
			return r;
		}

		GIFRegMIPTBP1 Mips() const
		{
			GIFRegMIPTBP1 r = {};
			r.TBP1 = m_tbp + 0x40;
			r.TBW1 = 1;
			r.TBP2 = m_tbp + 0x60;
			r.TBW2 = 1;
			return r;
		}

		void FillTexture()
		{
			GSLocalMemory& mem = m_gs->m_mem;
			for (int y = 0; y < 64; y++)
			{
				for (int x = 0; x < 64; x++)
					mem.WritePixel32(x, y, 0x80000000u | static_cast<u32>(y * 0x10203 + x * 0x305), kTexTBP, 1);
			}
			for (int y = 0; y < 32; y++)
			{
				for (int x = 0; x < 32; x++)
					mem.WritePixel32(x, y, 0x80112200u + static_cast<u32>(x ^ y), kTexTBP + 0x40, 1);
			}
		}

		/// Puts one file in the pack: the texture under its name over the levels `first` to `last`.
		void AddToPack(int first, int last)
		{
			Draw(kFar); // leaves the mip levels in the context, which the name reads
			const GSVector2i lod(first, last);
			const GIFRegTEX0 TEX0 = m_gs->GetTex0Layer(first);
			const auto key = GSTextureCache::HashCacheKey::Create(TEX0, GIFRegTEXA{}, nullptr, &lod, {}, false);
			char name[64];
			std::snprintf(name, sizeof(name), "%" PRIx64 "-%08x.png", key.TEX0Hash,
				static_cast<u32>(PSMCT32 | (TEX0.TW << 6) | (TEX0.TH << 10)));
			const RGBA8Image image(kPackSize, kPackSize, std::vector<u32>(kPackSize * kPackSize, 0xFF00FF00u));
			ASSERT_TRUE(image.SaveToFile(Path::Combine(m_pack, name).c_str()));
			GSTextureReplacements::ReloadPack();
			g_texture_cache->RemoveAll(true, true, true);
		}

		/// Draws the texture and returns the width of what the device was given for it.
		int Draw(s32 lod)
		{
			Packet p;
			Environment(p, 0, PSMCT32);

			GIFReg r = {};
			r.TEX0 = Tex0();
			p.Reg(GIF_A_D_REG_TEX0_1, r);
			r.U64 = 0;
			r.MIPTBP1 = Mips();
			p.Reg(GIF_A_D_REG_MIPTBP1_1, r);
			r.U64 = 0;
			r.TEX1.LCM = 1;
			r.TEX1.MXL = 2;
			r.TEX1.MMAG = 1;
			r.TEX1.MMIN = 5;
			r.TEX1.K = lod;
			p.Reg(GIF_A_D_REG_TEX1_1, r);
			r.U64 = 0;
			p.Reg(GIF_A_D_REG_CLAMP_1, r);

			p.VertexST(0, 0, 0, 0.0f, 0.0f, 1.0f);
			p.VertexST(64 << 4, 0, 0, 1.0f, 0.0f, 1.0f);
			p.VertexST(0, 64 << 4, 0, 0.0f, 1.0f, 1.0f);

			GIFRegPRIM prim = {};
			prim.PRIM = GS_TRIANGLELIST;
			prim.TME = 1;
			static_cast<SizeDevice*>(m_device)->m_tex_width = 0;
			p.Send(*m_gs, prim);
			return static_cast<SizeDevice*>(m_device)->m_tex_width;
		}

		float LodOffset() const { return static_cast<SizeDevice*>(m_device)->m_lod_offset; }

		u32 m_tbp = kTexTBP;
		std::string m_saved_textures;
		std::string m_pack;
	};

	TEST_F(GSReplacementLevels, WithoutAPackTheGamesOwnTextureIsDrawn)
	{
		EXPECT_EQ(Draw(kNear), 64);
		EXPECT_EQ(Draw(kFar), 64);
		EXPECT_EQ(Draw(kDistant), 32);
		EXPECT_EQ(LodOffset(), 1.0f);
	}

	TEST_F(GSReplacementLevels, ATextureNamedUpCloseIsUsedFurtherAway)
	{
		AddToPack(0, 0);
		EXPECT_EQ(Draw(kNear), kPackSize);
		EXPECT_EQ(Draw(kFar), kPackSize);
	}

	TEST_F(GSReplacementLevels, ATextureNamedFurtherAwayIsUsedUpClose)
	{
		AddToPack(0, 2);
		EXPECT_EQ(Draw(kFar), kPackSize);
		EXPECT_EQ(Draw(kNear), kPackSize);
	}

	TEST_F(GSReplacementLevels, ATextureNamedOverAllLevelsIsUsedInTheDistance)
	{
		AddToPack(0, 2);
		for (int i = 0; i < 2; i++)
		{
			EXPECT_EQ(Draw(kDistant), kPackSize);
			EXPECT_EQ(LodOffset(), 0.0f); // the pack's texture starts at the first level
			g_texture_cache->RemoveAll(true, true, true);
		}
	}

	// Only the first level is the pack's: what the small ones hold isn't known to be the same texture.
	TEST_F(GSReplacementLevels, TheFirstLevelAloneIsNoProofInTheDistance)
	{
		AddToPack(0, 0);
		EXPECT_EQ(Draw(kDistant), 32);
		Draw(kFar); // draws both, so they belong together
		g_texture_cache->RemoveAll(true, true, true);
		EXPECT_EQ(Draw(kDistant), kPackSize);
	}

	// One that is loaded already must not flash, or be read again for every change of its small levels.
	TEST_F(GSReplacementLevels, ALoadedTextureIsUsedForEveryNameAtOnce)
	{
		AddToPack(0, 0);
		Draw(kNear);
		GSConfig.LoadTextureReplacementsAsync = true;
		for (int i = 0; i < 4; i++)
		{
			m_gs->m_mem.WritePixel32(i, 0, 0, kTexTBP + 0x40, 1);
			g_texture_cache->RemoveAll(true, true, false);
			EXPECT_EQ(Draw(kFar), kPackSize);
		}
		EXPECT_EQ(GSTextureReplacements::GetLoadedTextureCount(), 1u);
	}

	// Two draws that differ only in where their replacement starts must not share their constants.
	TEST_F(GSReplacementLevels, TheLodOffsetFollowsTheTexture)
	{
		AddToPack(0, 2);
		m_tbp = kSecondTexTBP;
		AddToPack(1, 2);
		for (int i = 0; i < 4; i++)
		{
			m_tbp = kTexTBP;
			EXPECT_EQ(Draw(kDistant), kPackSize);
			EXPECT_EQ(LodOffset(), 0.0f);
			m_tbp = kSecondTexTBP;
			EXPECT_EQ(Draw(kDistant), kPackSize);
			EXPECT_EQ(LodOffset(), 1.0f);
		}
	}

	TEST_F(GSReplacementLevels, ATextureLoadedInTheBackgroundKeepsItsPlace)
	{
		AddToPack(0, 2);
		GSConfig.LoadTextureReplacementsAsync = true;
		EXPECT_EQ(Draw(kDistant), 32);
		EXPECT_EQ(LodOffset(), 1.0f);
		GSTextureReplacements::SyncWorkerThread();
		GSTextureReplacements::ProcessAsyncLoadedTextures();
		EXPECT_EQ(Draw(kDistant), kPackSize);
		EXPECT_EQ(LodOffset(), 0.0f);

		// Once shared it stays so, also when the first level's memory is used for something else.
		m_gs->m_mem.WritePixel32(0, 0, 0, kTexTBP, 1);
		g_texture_cache->RemoveAll(true, true, true);
		EXPECT_EQ(Draw(kDistant), kPackSize);
		EXPECT_EQ(LodOffset(), 0.0f);
	}

	TEST_F(GSReplacementLevels, ATextureLoadedAfterItsPlaceWasDroppedStartsAtItsLevel)
	{
		AddToPack(0, 2);
		GSConfig.LoadTextureReplacementsAsync = true;
		EXPECT_EQ(Draw(kDistant), 32);
		g_texture_cache->RemoveAll(true, true, true);
		GSTextureReplacements::SyncWorkerThread();
		GSTextureReplacements::ProcessAsyncLoadedTextures();
		EXPECT_EQ(Draw(kDistant), kPackSize);
		EXPECT_EQ(LodOffset(), 0.0f);
	}

	TEST_F(GSReplacementLevels, UploadSurvivesEvictionAndTrimWithoutReload)
	{
		AddToPack(0, 0);
		m_tbp = kSecondTexTBP;
		AddToPack(0, 0);

		GSConfig.LoadTextureReplacementsAsync = true;
		GSTextureReplacements::SetCacheBudgetForTests(kPackSize * kPackSize * sizeof(u32)); // room for one
		EXPECT_EQ(Draw(kFar), 64);
		m_tbp = kTexTBP;
		EXPECT_EQ(Draw(kFar), 64);

		GSTextureReplacements::SyncWorkerThread();
		GSTextureReplacements::TrimReplacementCache();
		FileSystem::RecursiveDeleteDirectory(m_pack.c_str());
		GSTextureReplacements::ProcessAsyncLoadedTextures();
		EXPECT_EQ(Draw(kFar), kPackSize);
		m_tbp = kSecondTexTBP;
		EXPECT_EQ(Draw(kFar), kPackSize);
	}

	TEST_F(GSReplacementLevels, AsyncTextureLargerThanReuseBudgetStillReachesItsDraw)
	{
		AddToPack(0, 2);
		GSConfig.LoadTextureReplacementsAsync = true;
		GSTextureReplacements::SetCacheBudgetForTests(1);
		EXPECT_EQ(Draw(kDistant), 32);
		GSTextureReplacements::SyncWorkerThread();
		GSTextureReplacements::ProcessAsyncLoadedTextures();
		EXPECT_EQ(Draw(kDistant), kPackSize);
		EXPECT_EQ(LodOffset(), 0.0f);
		EXPECT_EQ(GSTextureReplacements::GetLoadedTextureCount(), 0u);
	}

	TEST_F(GSReplacementLevels, FullPrecacheLeavesOtherFilesAvailableOnDemand)
	{
		AddToPack(0, 0);
		m_tbp = kSecondTexTBP;
		AddToPack(0, 0);
		GSTextureReplacements::SetCacheBudgetForTests(kPackSize * kPackSize * sizeof(u32));
		GSConfig.PrecacheTextureReplacements = true;
		GSTextureReplacements::ReloadPack();
		GSTextureReplacements::SyncWorkerThread();
		EXPECT_EQ(GSTextureReplacements::GetLoadedTextureCount(), 1u);
		EXPECT_EQ(Draw(kNear), kPackSize);
		m_tbp = kTexTBP;
		EXPECT_EQ(Draw(kNear), kPackSize);
	}

	TEST_F(GSReplacementLevels, ReloadDiscardsOldPendingUploads)
	{
		AddToPack(0, 0);
		GSConfig.LoadTextureReplacementsAsync = true;
		EXPECT_EQ(Draw(kNear), 64);
		GSTextureReplacements::SyncWorkerThread();
		FileSystem::RecursiveDeleteDirectory(m_pack.c_str());
		GSTextureReplacements::ReloadPack();
		GSTextureReplacements::ProcessAsyncLoadedTextures();
		EXPECT_EQ(Draw(kNear), 64);
	}

	TEST_F(GSReplacementLevels, PressureTrimsOnlyUnreferencedImages)
	{
		AddToPack(0, 0);
		ASSERT_EQ(Draw(kNear), kPackSize);
		const u64 live = g_texture_cache->GetHashCacheReplacementMemoryUsage();
		ASSERT_GT(live, 0u);
		GSTexture* const idle = g_gs_device->CreateTexture(32, 32, 1, GSTexture::Format::Color);
		ASSERT_NE(idle, nullptr);
		g_texture_cache->InjectHashCacheTexture(GSTextureCache::HashCacheKey(), idle, {0, 255}, false);
		ASSERT_GT(g_texture_cache->GetHashCacheReplacementMemoryUsage(), live);
		g_texture_cache->TrimUnusedReplacements();
		EXPECT_EQ(g_texture_cache->GetHashCacheReplacementMemoryUsage(), live);
		EXPECT_EQ(Draw(kNear), kPackSize);
	}
} // namespace
