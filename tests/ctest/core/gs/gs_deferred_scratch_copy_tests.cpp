// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Deferred plain scratch copies (GSRendererHW::TryDeferScratchCopy / TryResolveDeferredScratchAlias).
// Exercises the pattern used by games such as The Sims 2: Castaway, which unpack paletted textures into
// a fixed scratch PSMCT32 target and build a mip chain before sampling it on the main framebuffer.

#include "gs_hw_draw_harness.h"

#include "GS/GSLocalMemory.h"
#include "GS/Renderers/SW/GSVertexSW.h"

#include <algorithm>
#include <cstring>

using namespace GSHWDrawHarness;

namespace
{
	constexpr u32 MAIN_FBP_PAGE = 0x50; // 0x0a00 blocks
	constexpr u32 SCRATCH_L0_PAGE = 0x168; // 0x2d00 blocks (128x128 C32)
	constexpr u32 SCRATCH_L1_PAGE = 0x188; // 0x3100 blocks (64x64 C32)
	constexpr u32 SCRATCH_L2_PAGE = 0x190; // 0x3200 blocks (32x32 C32)
	constexpr u32 SRC_TEX_A_BP = 0x3400; // 128x128 P8
	constexpr u32 SRC_TEX_B_BP = 0x3600; // 128x128 P8
	constexpr u32 SRC_TEX_C_BP = 0x3800; // 64x64 P8
	constexpr u32 CLUT_BP = 0x3A00;
	constexpr u32 READBACK_PIXEL = 0x40123456;
	constexpr u8 UPLOADED_BYTE = 0xC3;

	/// A readback buffer full of READBACK_PIXEL, whatever is copied into it: local memory shows where a read of a
	/// target landed.
	class FilledDownload final : public GSDownloadTexture
	{
	public:
		FilledDownload(u32 width, u32 height, GSTexture::Format format)
			: GSDownloadTexture(width, height, format)
			, m_buffer(GetBufferSize(width, height, format) / sizeof(u32), READBACK_PIXEL)
		{
		}

		bool Map(const GSVector4i& read_rc) override
		{
			m_map_pointer = reinterpret_cast<const u8*>(m_buffer.data());
			return true;
		}
		void Unmap() override { m_map_pointer = nullptr; }
		void Flush() override {}
#ifdef PCSX2_DEVBUILD
		void SetDebugName(std::string_view name) override {}
#endif

	protected:
		void DoCopyFromTexture(const GSVector4i& drc, GSTexture* stex, const GSVector4i& src, u32 src_level,
			bool use_transfer_pitch) override
		{
			m_current_pitch = GetTransferPitch(use_transfer_pitch ? static_cast<u32>(drc.width()) : m_width, 1);
			m_needs_flush = false;
		}

	private:
		std::vector<u32> m_buffer;
	};

	class CountingDevice final : public CaptureDevice
	{
	public:
		std::unique_ptr<GSDownloadTexture> CreateDownloadTexture(u32 width, u32 height, GSTexture::Format format) override
		{
			return std::make_unique<FilledDownload>(width, height, format);
		}

		void DoRenderHW(GSHWDrawConfig& config) override
		{
			CaptureDevice::DoRenderHW(config);
			m_last_tex = config.tex;
			m_last_tex_size = config.tex ? config.tex->GetSize() : GSVector2i(0, 0);
		}

		using CaptureDevice::DoStretchRect;
		void DoStretchRect(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect,
			ShaderConvertSelector shader, Filter filter) override
		{
			m_stretch_rects++;
			if (shader.Shader() == ShaderConvert::RTA_DECORRECTION)
				m_alpha_halvings++;
			CaptureDevice::DoStretchRect(sTex, sRect, dTex, dRect, shader, filter);
		}

		void DoCopyRect(GSTexture* sTex, GSTexture* dTex, const GSVector4i& r, u32 destX, u32 destY) override
		{
			m_copy_rects++;
			CaptureDevice::DoCopyRect(sTex, dTex, r, destX, destY);
		}

		void ResetCounts()
		{
			m_draws = 0;
			m_stretch_rects = 0;
			m_copy_rects = 0;
			m_alpha_halvings = 0;
			m_last_tex = nullptr;
			m_last_tex_size = GSVector2i(0, 0);
		}

		u32 m_stretch_rects = 0;
		u32 m_copy_rects = 0;
		u32 m_alpha_halvings = 0;
		GSTexture* m_last_tex = nullptr;
		GSVector2i m_last_tex_size{};
	};

	class GSDeferredScratchCopy : public Fixture
	{
	protected:
		void SetUp() override
		{
			Fixture::SetUp();
			GSConfig.UpscaleMultiplier = 1.0f;
			GSConfig.HWMipmap = true;
			GSConfig.TexturePreloading = TexturePreloadingLevel::Full;
			GSConfig.HWDownloadMode = GSHardwareDownloadMode::Enabled;
			GSVertexSW::InitStatic();
			BringUp();
		}

		std::unique_ptr<CaptureDevice> NewDevice() override
		{
			auto dev = std::make_unique<CountingDevice>();
			m_counting = dev.get();
			return dev;
		}

		void SeedTextures()
		{
			GSLocalMemory& mem = m_gs->m_mem;
			std::memset(mem.m_vm8, 0, GSLocalMemory::m_vmsize);
			for (u32 i = 0; i < 256; i++)
			{
				const u32 rgba = 0x80000000u | (i << 16) | ((i ^ 0x55u) << 8) | (255u - i);
				mem.WritePixel32(static_cast<int>(i & 15), static_cast<int>(i >> 4), rgba, CLUT_BP, 1);
			}
			auto fill_p8 = [&](u32 bp, u32 bw, int w, int h, u32 seed) {
				for (int y = 0; y < h; y++)
					for (int x = 0; x < w; x++)
						mem.WritePixel8(x, y, static_cast<u8>((x + y * 3 + seed) & 0xFF), bp, bw);
			};
			fill_p8(SRC_TEX_A_BP, 2, 128, 128, 1);
			fill_p8(SRC_TEX_B_BP, 2, 128, 128, 77);
			fill_p8(SRC_TEX_C_BP, 1, 64, 64, 155);
			mem.MarkAllPagesWritten();
		}

		static void SendScratchSprite(GSState& gs, u32 dst_fbp_page, u32 dst_fbw, int dst_w, int dst_h,
			u32 src_tbp, u32 src_tbw, u32 src_psm, u32 src_tw, u32 src_th,
			bool abe = false, u32 fbmsk = 0, int dst_x0 = 0, int dst_y0 = 0)
		{
			Packet p;
			GIFReg r;
			r.U64 = 0;
			r.PRMODECONT.AC = 1;
			p.Reg(GIF_A_D_REG_PRMODECONT, r);
			r.U64 = 0;
			r.XYOFFSET.OFX = 8; // 0.5
			r.XYOFFSET.OFY = 8;
			p.Reg(GIF_A_D_REG_XYOFFSET_1, r);
			r.U64 = 0;
			r.SCISSOR.SCAX1 = 255;
			r.SCISSOR.SCAY1 = 255;
			p.Reg(GIF_A_D_REG_SCISSOR_1, r);
			r.U64 = 0;
			r.FRAME.FBP = dst_fbp_page;
			r.FRAME.FBW = dst_fbw;
			r.FRAME.PSM = PSMCT32;
			r.FRAME.FBMSK = fbmsk;
			p.Reg(GIF_A_D_REG_FRAME_1, r);
			r.U64 = 0;
			r.ZBUF.ZBP = 0x100;
			r.ZBUF.PSM = PSMZ32;
			r.ZBUF.ZMSK = 1;
			p.Reg(GIF_A_D_REG_ZBUF_1, r);
			r.U64 = 0;
			r.TEST.ZTE = 1;
			r.TEST.ZTST = ZTST_ALWAYS;
			p.Reg(GIF_A_D_REG_TEST_1, r);
			r.U64 = 0;
			r.TEXA.TA0 = 0;
			r.TEXA.TA1 = 128;
			p.Reg(GIF_A_D_REG_TEXA, r);
			r.U64 = 0;
			r.TEX1.MMAG = 1;
			r.TEX1.MMIN = 1;
			p.Reg(GIF_A_D_REG_TEX1_1, r);
			r.U64 = 0;
			r.CLAMP.WMS = CLAMP_CLAMP;
			r.CLAMP.WMT = CLAMP_CLAMP;
			p.Reg(GIF_A_D_REG_CLAMP_1, r);
			r.U64 = 0;
			r.TEX0.TBP0 = src_tbp;
			r.TEX0.TBW = src_tbw;
			r.TEX0.PSM = src_psm;
			r.TEX0.TW = src_tw;
			r.TEX0.TH = src_th;
			r.TEX0.TCC = 1;
			r.TEX0.TFX = TFX_DECAL;
			r.TEX0.CBP = CLUT_BP;
			r.TEX0.CPSM = PSMCT32;
			r.TEX0.CLD = (src_psm == PSMT8 || src_psm == PSMT4) ? 1 : 0;
			p.Reg(GIF_A_D_REG_TEX0_1, r);
			r.U64 = 0;
			r.RGBAQ.R = r.RGBAQ.G = r.RGBAQ.B = 128;
			r.RGBAQ.A = 128;
			r.RGBAQ.Q = 1.0f;
			p.Reg(GIF_A_D_REG_RGBAQ, r);
			// (-0.5, -0.5) .. (dst_w - 0.5, dst_h - 0.5) after subtracting OFX=0.5 -> raw 0 .. dst_w*16
			p.VertexST(dst_x0 * 16, dst_y0 * 16, 0, 0.0f, 0.0f, 1.0f);
			p.VertexST((dst_x0 + dst_w) * 16, (dst_y0 + dst_h) * 16, 0, 1.0f, 1.0f, 1.0f);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.TME = 1;
			prim.FST = 0;
			prim.ABE = abe ? 1 : 0;
			p.Send(gs, prim);
		}

		static void SendMainSample(GSState& gs, u32 tbp, u32 tbw, u32 tw, u32 th)
		{
			Packet p;
			Environment(p, MAIN_FBP_PAGE, PSMCT32);
			GIFReg r;
			r.U64 = 0;
			r.TEX1.MMAG = 1;
			r.TEX1.MMIN = 1;
			p.Reg(GIF_A_D_REG_TEX1_1, r);
			r.U64 = 0;
			r.CLAMP.WMS = CLAMP_REPEAT;
			r.CLAMP.WMT = CLAMP_REPEAT;
			p.Reg(GIF_A_D_REG_CLAMP_1, r);
			r.U64 = 0;
			r.TEX0.TBP0 = tbp;
			r.TEX0.TBW = tbw;
			r.TEX0.PSM = PSMCT32;
			r.TEX0.TW = tw;
			r.TEX0.TH = th;
			r.TEX0.TCC = 1;
			r.TEX0.TFX = TFX_MODULATE;
			p.Reg(GIF_A_D_REG_TEX0_1, r);
			r.U64 = 0;
			r.RGBAQ.R = r.RGBAQ.G = r.RGBAQ.B = r.RGBAQ.A = 128;
			r.RGBAQ.Q = 1.0f;
			p.Reg(GIF_A_D_REG_RGBAQ, r);
			p.Vertex(0, 0, 0, 0, 0);
			p.Vertex(64 * 16, 64 * 16, 0, (1 << tw) * 16, (1 << th) * 16);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.TME = 1;
			prim.FST = 1;
			p.Send(gs, prim);
		}

		static GSTextureCache::Target* TargetAt(u32 page, u32 bw)
		{
			return g_texture_cache->GetExactTarget(page << 5, bw, GSTextureCache::RenderTarget, page << 5);
		}

		/// A 128x128 target at SCRATCH_L0_PAGE that a blended draw made, so it is not a scratch slot.
		GSTextureCache::Target* DrawnTargetAtL0()
		{
			SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_A_BP, 2, PSMT8, 7, 7, true, 0);
			GSTextureCache::Target* const t = TargetAt(SCRATCH_L0_PAGE, 2);
			EXPECT_TRUE(t && t->m_valid.eq(GSVector4i(0, 0, 128, 128)));
			return t;
		}

		/// The target at SCRATCH_L0_PAGE still holds the 128x128 picture, and still owes all of it to local memory.
		static void ExpectWholePictureAtL0()
		{
			const GSTextureCache::Target* const t = TargetAt(SCRATCH_L0_PAGE, 2);
			ASSERT_NE(t, nullptr) << "the target is gone";
			EXPECT_EQ(t->m_valid.z, 128);
			EXPECT_EQ(t->m_valid.w, 128) << "the picture outside the copy is lost";
			EXPECT_TRUE(t->m_drawn_since_read.eq(GSVector4i(0, 0, 128, 128))) << "the picture outside the copy is not read back";
		}

		/// A readback wrote the pixel of a buffer at SCRATCH_L0_PAGE into local memory.
		bool WasReadBack(int x, int y, u32 bw) const
		{
			return m_gs->m_mem.ReadPixel32(x, y, SCRATCH_L0_PAGE << 5, bw) == READBACK_PIXEL;
		}

		/// The game uploads a texture that fills one page, counted from SCRATCH_L0_PAGE.
		void UploadPage(u32 page, u32 psm)
		{
			const u32 bp = (SCRATCH_L0_PAGE + page) << 5;
			std::memset(m_gs->m_mem.vm8() + bp * 256, UPLOADED_BYTE, GS_PAGE_SIZE);
			GIFRegBITBLTBUF blit = {};
			blit.DBP = bp;
			blit.DBW = (psm == PSMT8) ? 2 : 1;
			blit.DPSM = psm;
			m_gs->InvalidateVideoMem(blit, GSVector4i::loadh(GSLocalMemory::m_psm[psm].pgs));
		}

		/// The bytes of that page that are no longer the texture's.
		int LostBytes(u32 page) const
		{
			const u8* const bytes = m_gs->m_mem.vm8() + ((SCRATCH_L0_PAGE + page) << 5) * 256;
			return GS_PAGE_SIZE - static_cast<int>(std::count(bytes, bytes + GS_PAGE_SIZE, UPLOADED_BYTE));
		}

		CountingDevice* m_counting = nullptr;
	};

	TEST_F(GSDeferredScratchCopy, UnpackAndMipChainDeferredUntilRead)
	{
		SeedTextures();
		m_counting->ResetCounts();

		// Unread chain A -> 0x2d00 -> 0x3100 -> 0x3200, then immediately overwritten by chain B.
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_A_BP, 2, PSMT8, 7, 7);
		SendScratchSprite(*m_gs, SCRATCH_L1_PAGE, 1, 64, 64, SCRATCH_L0_PAGE << 5, 2, PSMCT32, 7, 7);
		SendScratchSprite(*m_gs, SCRATCH_L2_PAGE, 1, 32, 32, SCRATCH_L1_PAGE << 5, 1, PSMCT32, 6, 6);

		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_B_BP, 2, PSMT8, 7, 7);
		SendScratchSprite(*m_gs, SCRATCH_L1_PAGE, 1, 64, 64, SCRATCH_L0_PAGE << 5, 2, PSMCT32, 7, 7);
		SendScratchSprite(*m_gs, SCRATCH_L2_PAGE, 1, 32, 32, SCRATCH_L1_PAGE << 5, 1, PSMCT32, 6, 6);

		EXPECT_EQ(m_counting->m_draws, 0u);
		EXPECT_EQ(m_counting->m_stretch_rects, 0u);

		// Reading L0 (1:1 unpack) aliases directly to the VRAM source with zero StretchRects.
		SendMainSample(*m_gs, SCRATCH_L0_PAGE << 5, 2, 7, 7);
		EXPECT_EQ(m_counting->m_draws, 1u);
		EXPECT_EQ(m_counting->m_stretch_rects, 0u);
		EXPECT_EQ(m_counting->m_last_tex_size, GSVector2i(128, 128));

		// First read of L1 builds and caches the 64x64 mip via 1 StretchRect.
		SendMainSample(*m_gs, SCRATCH_L1_PAGE << 5, 1, 6, 6);
		EXPECT_EQ(m_counting->m_draws, 2u);
		EXPECT_EQ(m_counting->m_stretch_rects, 1u);
		EXPECT_EQ(m_counting->m_last_tex_size, GSVector2i(64, 64));

		// Second read of L1 hits the scratch mip cache with zero extra StretchRects.
		SendMainSample(*m_gs, SCRATCH_L1_PAGE << 5, 1, 6, 6);
		EXPECT_EQ(m_counting->m_draws, 3u);
		EXPECT_EQ(m_counting->m_stretch_rects, 1u);
	}

	TEST_F(GSDeferredScratchCopy, RootUploadPinsHashCacheWithZeroCopiesAndKeepsMipCache)
	{
		SeedTextures();
		m_counting->ResetCounts();

		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_A_BP, 2, PSMT8, 7, 7);
		SendScratchSprite(*m_gs, SCRATCH_L1_PAGE, 1, 64, 64, SCRATCH_L0_PAGE << 5, 2, PSMCT32, 7, 7);
		// Build L1 mip once (1 StretchRect).
		SendMainSample(*m_gs, SCRATCH_L1_PAGE << 5, 1, 6, 6);
		EXPECT_EQ(m_counting->m_draws, 1u);
		EXPECT_EQ(m_counting->m_stretch_rects, 1u);
		EXPECT_EQ(m_counting->m_copy_rects, 0u);

		// Overwrite a block on the root texture's page: hash-cached root is immutable & pinned,
		// so zero CopyRects occur and neither L0 nor L1 breaks the render pass.
		GIFRegBITBLTBUF blit = {};
		blit.DBP = SRC_TEX_A_BP + 8;
		blit.DBW = 1;
		blit.DPSM = PSMCT32;
		m_gs->InvalidateVideoMem(blit, GSVector4i(0, 0, 16, 16));

		EXPECT_EQ(m_counting->m_copy_rects, 0u);
		EXPECT_EQ(m_counting->m_stretch_rects, 1u);

		// Reading L0 still aliases directly to the pinned HashCacheEntry with zero copies.
		SendMainSample(*m_gs, SCRATCH_L0_PAGE << 5, 2, 7, 7);
		EXPECT_EQ(m_counting->m_draws, 2u);
		EXPECT_EQ(m_counting->m_copy_rects, 0u);
		EXPECT_EQ(m_counting->m_stretch_rects, 1u);

		// Re-submitting the same texture A chain hits the retained mip cache with zero extra StretchRects.
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_A_BP, 2, PSMT8, 7, 7);
		SendScratchSprite(*m_gs, SCRATCH_L1_PAGE, 1, 64, 64, SCRATCH_L0_PAGE << 5, 2, PSMCT32, 7, 7);
		SendMainSample(*m_gs, SCRATCH_L1_PAGE << 5, 1, 6, 6);
		EXPECT_EQ(m_counting->m_draws, 3u);
		EXPECT_EQ(m_counting->m_stretch_rects, 1u);
		EXPECT_EQ(m_counting->m_copy_rects, 0u);
	}

	TEST_F(GSDeferredScratchCopy, StaleTargetAtScratchAddressSelfHeals)
	{
		SeedTextures();
		m_counting->ResetCounts();

		// Create a real non-scratch RenderTarget at SCRATCH_L0_PAGE (e.g., from a loading screen).
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_A_BP, 2, PSMT8, 7, 7, true, 0);
		EXPECT_EQ(m_counting->m_draws, 1u);

		// Two consecutive full scratch copies advance streak (1, 2); the third retires the stale target and defers.
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_A_BP, 2, PSMT8, 7, 7);
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_B_BP, 2, PSMT8, 7, 7);
		EXPECT_EQ(m_counting->m_draws, 3u);

		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 1, 64, 64, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
		EXPECT_EQ(m_counting->m_draws, 3u);
	}

	TEST_F(GSDeferredScratchCopy, PartialWriteToScratchMaterializesFirst)
	{
		SeedTextures();
		m_counting->ResetCounts();

		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_A_BP, 2, PSMT8, 7, 7);
		EXPECT_EQ(m_counting->m_draws, 0u);
		EXPECT_EQ(m_counting->m_stretch_rects, 0u);

		// Partial sprite at (32, 0) cannot be deferred and must materialize 0x2d00 first
		// (1:1 ShaderConvert::COPY may fast-path through CopyRect instead of StretchRect).
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 32, 32, SRC_TEX_C_BP, 1, PSMT8, 6, 6, false, 0, 32, 0);
		EXPECT_EQ(m_counting->m_stretch_rects + m_counting->m_copy_rects, 1u);
		EXPECT_EQ(m_counting->m_draws, 1u);
	}

	TEST_F(GSDeferredScratchCopy, NonEligibleDrawsNotDeferred)
	{
		SeedTextures();
		m_counting->ResetCounts();

		// Blended copy (ABE=1) must execute immediately.
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_A_BP, 2, PSMT8, 7, 7, true, 0);
		EXPECT_EQ(m_counting->m_draws, 1u);

		// Masked copy (FBMSK!=0) must execute immediately.
		SendScratchSprite(*m_gs, SCRATCH_L1_PAGE, 1, 64, 64, SRC_TEX_C_BP, 1, PSMT8, 6, 6, false, 0xFF000000u);
		EXPECT_EQ(m_counting->m_draws, 2u);
	}

	TEST_F(GSDeferredScratchCopy, SwPrimRenderMaterializesDeferredScratchSourceAndFrame)
	{
		SeedTextures();
		m_counting->ResetCounts();

		// Defer a 128x128 scratch unpack at SCRATCH_L0_PAGE.
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_A_BP, 2, PSMT8, 7, 7);
		EXPECT_EQ(m_counting->m_draws, 0u);
		EXPECT_EQ(m_counting->m_stretch_rects + m_counting->m_copy_rects, 0u);

		// Enable CPU sprite rendering (copy road): a sprite reading from SCRATCH_L0_PAGE must
		// materialize the deferred target first so CanUseSwPrimRender sees the GPU target
		// instead of reading stale local memory on the CPU.
		GSConfig.UserHacks_CPUSpriteRenderBW = 4;
		GSConfig.UserHacks_CPUSpriteRenderLevel = 0;
		SendScratchSprite(*m_gs, SCRATCH_L1_PAGE, 1, 64, 64, SCRATCH_L0_PAGE << 5, 2, PSMCT32, 7, 7);
		EXPECT_EQ(m_counting->m_stretch_rects + m_counting->m_copy_rects, 1u);
		// Materializing SCRATCH_L0_PAGE makes it a real GPU target, so the copy to L1 draws on GPU.
		EXPECT_EQ(m_counting->m_draws, 1u);

		// Now defer a scratch copy at SCRATCH_L2_PAGE while CPUSpriteRenderBW is off, then re-enable
		// CPUSpriteRenderBW and write to SCRATCH_L2_PAGE from a plain VRAM texture via SwPrimRender:
		// MaterialiseHeldUnderCopy must materialize/invalidate the deferred entry first.
		GSConfig.UserHacks_CPUSpriteRenderBW = 0;
		m_counting->ResetCounts();
		SendScratchSprite(*m_gs, SCRATCH_L2_PAGE, 1, 32, 32, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
		EXPECT_EQ(m_counting->m_draws, 0u);
		EXPECT_EQ(m_counting->m_stretch_rects + m_counting->m_copy_rects, 0u);

		GSConfig.UserHacks_CPUSpriteRenderBW = 4;
		SendScratchSprite(*m_gs, SCRATCH_L2_PAGE, 1, 32, 32, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
		// Materialized before SwPrimRender wrote over SCRATCH_L2_PAGE; SwPrimRender itself did 0 GPU draws.
		EXPECT_EQ(m_counting->m_stretch_rects + m_counting->m_copy_rects, 1u);
		EXPECT_EQ(m_counting->m_draws, 0u);
		GSConfig.UserHacks_CPUSpriteRenderBW = 0;
	}

	TEST_F(GSDeferredScratchCopy, HashCacheLimitsUnpinScratchMipCacheOnVSync)
	{
		SeedTextures();
		m_counting->ResetCounts();

		const GSTextureCache::HashCacheLimits saved_limits = GSTextureCache::GetHashCacheLimits();
		auto invalidate_bp = [&](u32 bp) {
			GIFRegBITBLTBUF blit = {};
			blit.DBP = bp;
			blit.DBW = 2;
			blit.DPSM = PSMCT32;
			m_gs->InvalidateVideoMem(blit, GSVector4i(0, 0, 16, 16));
		};

		// Populate and sample mip chains for textures A, B, and C so all 3 are pinned in m_scratch_mip_cache.
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_A_BP, 2, PSMT8, 7, 7);
		SendScratchSprite(*m_gs, SCRATCH_L1_PAGE, 1, 64, 64, SCRATCH_L0_PAGE << 5, 2, PSMCT32, 7, 7);
		SendMainSample(*m_gs, SCRATCH_L1_PAGE << 5, 1, 6, 6);

		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_B_BP, 2, PSMT8, 7, 7);
		SendScratchSprite(*m_gs, SCRATCH_L1_PAGE, 1, 64, 64, SCRATCH_L0_PAGE << 5, 2, PSMCT32, 7, 7);
		SendMainSample(*m_gs, SCRATCH_L1_PAGE << 5, 1, 6, 6);

		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 1, 64, 64, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
		SendScratchSprite(*m_gs, SCRATCH_L1_PAGE, 1, 32, 32, SCRATCH_L0_PAGE << 5, 1, PSMCT32, 6, 6);
		SendMainSample(*m_gs, SCRATCH_L1_PAGE << 5, 1, 5, 5);

		// Drop m_src entries for A and B via VRAM writes so ONLY m_scratch_mip_cache pins their HashCacheEntries.
		invalidate_bp(SRC_TEX_A_BP);
		invalidate_bp(SRC_TEX_B_BP);
		ASSERT_GE(g_texture_cache->GetHashCacheEntryCount(), 3u);

		// Enforce tight hash cache limit (max_entries = 1): VSync must unpin A and B in AgeScratchMipCache()
		// before IncAge() so the hash cache can actually evict them.
		GSTextureCache::HashCacheLimits tight{};
		tight.max_entries = 1;
		tight.floor_entries = 0;
		tight.max_bytes = 1;
		GSTextureCache::SetHashCacheLimits(tight);

		m_gs->AgeScratchMipCache();
		g_texture_cache->IncAge();
		const size_t after_count = g_texture_cache->GetHashCacheEntryCount();
		GSTextureCache::SetHashCacheLimits(saved_limits);

		// C is still held by m_deferred_scratch_copies and m_src; A and B were unpinned and evicted.
		EXPECT_EQ(after_count, 1u);
	}

	TEST_F(GSDeferredScratchCopy, RetiringTargetAfterDateDrawRemainsValid)
	{
		SeedTextures();
		m_counting->ResetCounts();

		// Issue a DATE draw into SCRATCH_L0_PAGE to create a real target that may populate m_date_chain_rt.
		{
			Packet p;
			Environment(p, SCRATCH_L0_PAGE, PSMCT32);
			GIFReg r;
			r.U64 = 0;
			r.FRAME.FBP = SCRATCH_L0_PAGE;
			r.FRAME.FBW = 2;
			r.FRAME.PSM = PSMCT32;
			p.Reg(GIF_A_D_REG_FRAME_1, r);
			r.U64 = 0;
			r.TEST.DATE = 1;
			r.TEST.DATM = 0;
			r.TEST.ZTE = 1;
			r.TEST.ZTST = ZTST_ALWAYS;
			p.Reg(GIF_A_D_REG_TEST_1, r);
			r.U64 = 0;
			r.RGBAQ.R = r.RGBAQ.G = r.RGBAQ.B = r.RGBAQ.A = 128;
			r.RGBAQ.Q = 1.0f;
			p.Reg(GIF_A_D_REG_RGBAQ, r);
			p.Vertex(0, 0, 0, 0, 0);
			p.Vertex(128 * 16, 128 * 16, 0, 0, 0);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.ABE = 1;
			p.Send(*m_gs, prim);
		}
		EXPECT_EQ(m_counting->m_draws, 1u);

		// Three consecutive plain full-target scratch overwrites retire the target cleanly via RemoveTarget.
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_A_BP, 2, PSMT8, 7, 7);
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_B_BP, 2, PSMT8, 7, 7);
		EXPECT_EQ(m_counting->m_draws, 3u);

		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_A_BP, 2, PSMT8, 7, 7);
		EXPECT_EQ(m_counting->m_draws, 3u);

		// A subsequent blended draw at SCRATCH_L0_PAGE materializes a fresh target without stale DATE state.
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_B_BP, 2, PSMT8, 7, 7, true, 0);
		EXPECT_EQ(m_counting->m_draws, 4u);
	}

	// A copy out of a render target is drawn, never deferred, however often it repeats: the target it draws into
	// stays, with what the copy does not cover.
	TEST_F(GSDeferredScratchCopy, CopiesFromATargetKeepTheTargetTheyDrawInto)
	{
		SeedTextures();
		SendScratchSprite(*m_gs, SCRATCH_L1_PAGE, 1, 64, 64, SRC_TEX_C_BP, 1, PSMT8, 6, 6, true, 0);
		ASSERT_NE(TargetAt(SCRATCH_L1_PAGE, 1), nullptr);
		ASSERT_NE(DrawnTargetAtL0(), nullptr);
		m_counting->ResetCounts();

		for (u32 copy = 1; copy <= 8; copy++)
		{
			SCOPED_TRACE(copy);
			SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 64, 64, SCRATCH_L1_PAGE << 5, 1, PSMCT32, 6, 6);
			EXPECT_EQ(m_counting->m_draws, copy);
			ExpectWholePictureAtL0();
		}
	}

	// The same for a copy that covers the target: it is drawn into the target that is there.
	TEST_F(GSDeferredScratchCopy, CoveringCopiesFromATargetKeepTheTargetTheyDrawInto)
	{
		SeedTextures();
		SendScratchSprite(*m_gs, SCRATCH_L1_PAGE, 1, 64, 64, SRC_TEX_C_BP, 1, PSMT8, 6, 6, true, 0);
		const GSTextureCache::Target* const target = DrawnTargetAtL0();
		ASSERT_NE(target, nullptr);
		const GSTexture* const texture = target->m_texture;
		const u64 lease = texture->GetLease();
		m_counting->ResetCounts();

		for (u32 copy = 1; copy <= 8; copy++)
		{
			SCOPED_TRACE(copy);
			SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SCRATCH_L1_PAGE << 5, 1, PSMCT32, 6, 6);
			EXPECT_EQ(m_counting->m_draws, copy);
			ASSERT_EQ(TargetAt(SCRATCH_L0_PAGE, 2), target);
			EXPECT_EQ(target->m_texture, texture);
			EXPECT_EQ(texture->GetLease(), lease) << "the target was made again";
		}
	}

	// A copy that could be deferred but covers only part of the target is drawn into it. The next one that covers it
	// retires it.
	TEST_F(GSDeferredScratchCopy, OnlyACopyThatCoversTheTargetRetiresIt)
	{
		SeedTextures();
		ASSERT_NE(DrawnTargetAtL0(), nullptr);
		m_counting->ResetCounts();

		for (u32 copy = 1; copy <= 4; copy++)
		{
			SCOPED_TRACE(copy);
			SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 64, 64, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
			EXPECT_EQ(m_counting->m_draws, copy);
			ExpectWholePictureAtL0();
		}

		// The main frame is the last target drawn, and it stays.
		SendMainSample(*m_gs, SRC_TEX_A_BP, 2, 7, 7);
		ASSERT_NE(TargetAt(MAIN_FBP_PAGE, 10), nullptr);
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_A_BP, 2, PSMT8, 7, 7);
		EXPECT_EQ(m_counting->m_draws, 5u);
		EXPECT_EQ(TargetAt(SCRATCH_L0_PAGE, 2), nullptr);
		EXPECT_NE(TargetAt(MAIN_FBP_PAGE, 10), nullptr);
	}

	// Another target inside the destination stops the deferral, and then the one at its address stays too.
	TEST_F(GSDeferredScratchCopy, ASecondTargetUnderTheCopyKeepsTheFirst)
	{
		SeedTextures();
		const GSTextureCache::Target* const target = DrawnTargetAtL0();
		ASSERT_NE(target, nullptr);
		for (u32 copy = 0; copy < 2; copy++)
			SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_A_BP, 2, PSMT8, 7, 7);
		const GSTexture* const texture = target->m_texture;
		const u64 lease = texture->GetLease();

		// The lower half of the scratch buffer as a depth buffer.
		GIFRegTEX0 depth = {};
		depth.TBP0 = (SCRATCH_L0_PAGE + 4) << 5;
		depth.TBW = 2;
		depth.PSM = PSMZ32;
		const GSVector2i size(128, 64);
		GSTextureCache::Target* const lower = g_texture_cache->CreateTarget(depth, size, size, 1.0f, GSTextureCache::DepthStencil,
			true, 0, false, false, false, GSVector4i(0, 0, 128, 64), nullptr);
		ASSERT_NE(lower, nullptr);
		lower->UpdateValidity(GSVector4i(0, 0, 128, 64));
		m_counting->ResetCounts();

		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_A_BP, 2, PSMT8, 7, 7);
		EXPECT_EQ(m_counting->m_draws, 1u);
		ASSERT_EQ(TargetAt(SCRATCH_L0_PAGE, 2), target);
		EXPECT_EQ(target->m_texture, texture);
		EXPECT_EQ(texture->GetLease(), lease) << "the target was made again";
	}

	// The guest reads a deferred copy back: it gets the copy, not what local memory held before.
	TEST_F(GSDeferredScratchCopy, ALocalMemoryReadReturnsTheDeferredCopy)
	{
		SeedTextures();
		m_counting->ResetCounts();
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_A_BP, 2, PSMT8, 7, 7);
		ASSERT_EQ(m_counting->m_draws, 0u) << "the copy was not deferred";

		GIFRegBITBLTBUF blit = {};
		blit.SBP = SCRATCH_L0_PAGE << 5;
		blit.SBW = 2;
		blit.SPSM = PSMCT32;
		m_gs->InvalidateLocalMem(blit, GSVector4i(0, 0, 128, 128));
		for (const GSVector2i& at : {GSVector2i(0, 0), GSVector2i(127, 0), GSVector2i(64, 64), GSVector2i(0, 127), GSVector2i(127, 127)})
			EXPECT_EQ(m_gs->m_mem.ReadPixel32(at.x, at.y, blit.SBP, blit.SBW), READBACK_PIXEL) << at.x << "," << at.y;
		EXPECT_EQ(m_counting->m_alpha_halvings, 0u) << "the read halved the alpha the copy wrote";
	}

	// The copy writes the alpha of its source, so a draw that samples the target takes the alpha as it is.
	TEST_F(GSDeferredScratchCopy, ADrawnCopyIsSampledWithItsOwnAlpha)
	{
		SeedTextures();
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_A_BP, 2, PSMT8, 7, 7);
		m_counting->ResetCounts();

		// A quarter of the copy: too small a texture to stand for it, so the copy is drawn first.
		SendMainSample(*m_gs, SCRATCH_L0_PAGE << 5, 2, 6, 6);
		const GSTextureCache::Target* const t = TargetAt(SCRATCH_L0_PAGE, 2);
		ASSERT_NE(t, nullptr) << "the copy was not drawn";
		ASSERT_EQ(m_counting->m_draws, 1u);
		ASSERT_EQ(m_counting->m_last_tex, t->m_texture) << "the draw does not sample the copy";
		EXPECT_EQ(m_counting->m_ps.rta_source_correction, 0u) << "the draw halves the alpha the copy wrote";
	}

	// A save state and a change of renderer take local memory after ReadbackTextureCache().
	TEST_F(GSDeferredScratchCopy, AFullReadbackWritesTheDeferredCopies)
	{
		SeedTextures();
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_A_BP, 2, PSMT8, 7, 7);
		SendScratchSprite(*m_gs, SCRATCH_L1_PAGE, 1, 64, 64, SCRATCH_L0_PAGE << 5, 2, PSMCT32, 7, 7);

		g_gs_renderer->ReadbackTextureCache();
		EXPECT_EQ(m_gs->m_mem.ReadPixel32(127, 127, SCRATCH_L0_PAGE << 5, 2), READBACK_PIXEL);
		EXPECT_EQ(m_gs->m_mem.ReadPixel32(63, 63, SCRATCH_L1_PAGE << 5, 1), READBACK_PIXEL);
		EXPECT_EQ(m_gs->m_mem.ReadPixel32(0, 64, SCRATCH_L1_PAGE << 5, 1), 0u) << "memory after the copy was written";
	}

	// A run of copies smaller than the target they are drawn into. After sixteen in one frame the target is read back and
	// goes, and the copies are held back again.
	TEST_F(GSDeferredScratchCopy, ARunOfSmallCopiesRetiresTheTarget)
	{
		SeedTextures();
		ASSERT_NE(DrawnTargetAtL0(), nullptr);
		m_counting->ResetCounts();

		for (u32 copy = 1; copy <= 40; copy++)
		{
			SCOPED_TRACE(copy);
			SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 64, 64, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
			EXPECT_EQ(m_counting->m_draws, std::min(copy, 16u));
			EXPECT_EQ(WasReadBack(100, 100, 2), copy > 16) << "the picture outside the copies";
		}
		EXPECT_EQ(TargetAt(SCRATCH_L0_PAGE, 2), nullptr);
	}

	// With readbacks switched off no target is written back, and a retired one is no exception.
	TEST_F(GSDeferredScratchCopy, ARetiredTargetIsNotReadBackWithReadbacksOff)
	{
		GSConfig.HWDownloadMode = GSHardwareDownloadMode::NoReadbacks;
		SeedTextures();
		ASSERT_NE(DrawnTargetAtL0(), nullptr);
		m_counting->ResetCounts();

		for (u32 copy = 1; copy <= 17; copy++)
			SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 64, 64, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
		EXPECT_EQ(m_counting->m_draws, 16u);
		EXPECT_EQ(TargetAt(SCRATCH_L0_PAGE, 2), nullptr);
		EXPECT_FALSE(WasReadBack(0, 0, 2));
		EXPECT_FALSE(WasReadBack(100, 100, 2));
	}

	// The same with a narrower buffer. The first copy gives the target its own width and leaves the height. Of the target only
	// what the copies drew is still owed to local memory, and the copy that retires it replaces that.
	TEST_F(GSDeferredScratchCopy, ARunOfSmallCopiesWithANarrowerBufferRetiresTheTarget)
	{
		SeedTextures();
		ASSERT_NE(DrawnTargetAtL0(), nullptr);
		m_counting->ResetCounts();

		for (u32 copy = 1; copy <= 40; copy++)
		{
			SCOPED_TRACE(copy);
			SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 1, 64, 64, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
			EXPECT_EQ(m_counting->m_draws, std::min(copy, 16u));
			EXPECT_FALSE(WasReadBack(32, 40, 1)) << "the copies";
			EXPECT_FALSE(WasReadBack(32, 100, 1)) << "rows of the old picture, on pages that are not theirs";
		}
		EXPECT_EQ(TargetAt(SCRATCH_L0_PAGE, 1), nullptr);
	}

	// The same, but the copy that retires the target is smaller than those before it. What they drew below it is read back.
	TEST_F(GSDeferredScratchCopy, ASmallerCopyAfterARunReadsBackTheRestOfTheRun)
	{
		SeedTextures();
		ASSERT_NE(DrawnTargetAtL0(), nullptr);
		for (u32 copy = 1; copy <= 16; copy++)
			SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 1, 64, 64, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
		ASSERT_FALSE(WasReadBack(32, 40, 1));

		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 1, 64, 32, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
		EXPECT_EQ(TargetAt(SCRATCH_L0_PAGE, 1), nullptr);
		EXPECT_TRUE(WasReadBack(32, 40, 1)) << "the copies";
		EXPECT_FALSE(WasReadBack(32, 100, 1)) << "rows of the old picture, on pages that are not theirs";
	}

	// A picture whose corner is updated once a frame is no scratch slot.
	TEST_F(GSDeferredScratchCopy, SmallCopiesInManyFramesKeepTheTarget)
	{
		SeedTextures();
		ASSERT_NE(DrawnTargetAtL0(), nullptr);
		m_counting->ResetCounts();

		for (u32 copy = 1; copy <= 40; copy++)
		{
			SCOPED_TRACE(copy);
			SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 64, 64, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
			g_texture_cache->IncAge();
			EXPECT_EQ(m_counting->m_draws, copy);
			ExpectWholePictureAtL0();
		}
	}

	// Copies of at most one page leave a wider target its width. The third one retires it, and what it does not cover is
	// read back first.
	TEST_F(GSDeferredScratchCopy, ARetiredTargetOfAnotherWidthIsReadBack)
	{
		SeedTextures();
		ASSERT_NE(DrawnTargetAtL0(), nullptr);
		m_counting->ResetCounts();

		for (u32 copy = 1; copy <= 3; copy++)
			SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 1, 32, 32, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
		EXPECT_EQ(m_counting->m_draws, 2u);
		EXPECT_EQ(TargetAt(SCRATCH_L0_PAGE, 2), nullptr);
		EXPECT_TRUE(WasReadBack(100, 100, 2)) << "the picture outside the copies";
	}

	// The same with an upload into the target that waits to be drawn. A readback does not take such a target.
	TEST_F(GSDeferredScratchCopy, ARetiredTargetWithAnUploadWaitingIsReadBack)
	{
		SeedTextures();
		ASSERT_NE(DrawnTargetAtL0(), nullptr);
		for (u32 copy = 1; copy <= 2; copy++)
			SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 1, 32, 32, SRC_TEX_C_BP, 1, PSMT8, 6, 6);

		GIFRegBITBLTBUF blit = {};
		blit.DBP = SCRATCH_L0_PAGE << 5;
		blit.DBW = 2;
		blit.DPSM = PSMCT32;
		m_gs->InvalidateVideoMem(blit, GSVector4i(64, 64, 80, 80));
		const GSTextureCache::Target* const t = TargetAt(SCRATCH_L0_PAGE, 2);
		ASSERT_NE(t, nullptr);
		ASSERT_FALSE(t->m_dirty.empty());
		m_counting->ResetCounts();

		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 1, 32, 32, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
		EXPECT_EQ(m_counting->m_draws, 0u);
		EXPECT_EQ(TargetAt(SCRATCH_L0_PAGE, 2), nullptr);
		EXPECT_TRUE(WasReadBack(100, 100, 2)) << "the picture outside the copies";
	}

	// Nothing of a target that the copy covers is wanted, so nothing waits for the GPU.
	TEST_F(GSDeferredScratchCopy, ATargetTheCopyCoversIsNotReadBack)
	{
		SeedTextures();
		ASSERT_NE(DrawnTargetAtL0(), nullptr);
		m_counting->ResetCounts();

		for (u32 copy = 1; copy <= 3; copy++)
			SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_B_BP, 2, PSMT8, 7, 7);
		EXPECT_EQ(m_counting->m_draws, 2u);
		EXPECT_EQ(TargetAt(SCRATCH_L0_PAGE, 2), nullptr);
		EXPECT_FALSE(WasReadBack(100, 100, 2));
	}

	/// The third copy: its buffer width in pages of 64 pixels, its size, and whether it fills all pages of the target.
	struct OtherWidthCopy
	{
		const char* name;
		u32 bw;
		int w, h;
		bool fills_target;
	};

	/// A target of 64x128 with a buffer width of 1, so four pages, and a copy with another width that retires it.
	class GSScratchCopyOverOtherWidth : public GSDeferredScratchCopy, public ::testing::WithParamInterface<OtherWidthCopy>
	{
	};

	INSTANTIATE_TEST_SUITE_P(Copies, GSScratchCopyOverOtherWidth,
		::testing::Values(OtherWidthCopy{"FarLarger", 4, 256, 256, true}, OtherWidthCopy{"ExactlyItsPages", 2, 128, 64, true},
			OtherWidthCopy{"OneRowOfPagesShort", 2, 128, 32, false}, OtherWidthCopy{"PartOfTheLastPages", 2, 128, 63, false},
			OtherWidthCopy{"NarrowerThanItsBuffer", 2, 96, 128, false}),
		[](const auto& info) { return info.param.name; });

	// NASCAR 2005 builds textures of several sizes at one address, every frame. A copy that fills all pages the target has in
	// memory replaces the picture whatever the buffer widths are, so nothing waits for the GPU. Any other is read back.
	TEST_P(GSScratchCopyOverOtherWidth, OnlyAPictureThatIsNotReplacedIsReadBack)
	{
		const OtherWidthCopy& copy = GetParam();
		SeedTextures();
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 1, 64, 128, SRC_TEX_C_BP, 1, PSMT8, 6, 6, true, 0);
		const GSTextureCache::Target* const t = TargetAt(SCRATCH_L0_PAGE, 1);
		ASSERT_NE(t, nullptr);
		ASSERT_TRUE(t->m_drawn_since_read.eq(GSVector4i(0, 0, 64, 128)));
		for (u32 i = 0; i < 2; i++)
			SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 1, 64, 128, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
		m_counting->ResetCounts();

		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, copy.bw, copy.w, copy.h, SRC_TEX_B_BP, 2, PSMT8, 7, 7);
		EXPECT_EQ(m_counting->m_draws, 0u) << "the copy is not held back";
		EXPECT_EQ(TargetAt(SCRATCH_L0_PAGE, 1), nullptr);
		for (const int y : {0, 40, 70, 127})
			EXPECT_EQ(WasReadBack(63, y, 1), !copy.fills_target) << "row " << y;

		// The game still gets the new picture when it reads the memory.
		GIFRegBITBLTBUF blit = {};
		blit.SBP = SCRATCH_L0_PAGE << 5;
		blit.SBW = copy.bw;
		blit.SPSM = PSMCT32;
		m_gs->InvalidateLocalMem(blit, GSVector4i(0, 0, copy.w, copy.h));
		for (const GSVector2i& at : {GSVector2i(0, 0), GSVector2i(copy.w - 1, 0), GSVector2i(copy.w - 1, copy.h - 1)})
			EXPECT_EQ(m_gs->m_mem.ReadPixel32(at.x, at.y, blit.SBP, blit.SBW), READBACK_PIXEL) << at.x << "," << at.y;
	}

	/// The format of the texture the game uploads.
	class GSScratchCopiesNearATexture : public GSDeferredScratchCopy, public ::testing::WithParamInterface<u32>
	{
	protected:
		/// Seventeen copies of 64x64. The last one retires the target.
		void SendCopiesThatRetire(u32 bw)
		{
			for (u32 copy = 1; copy <= 17; copy++)
				SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, bw, 64, 64, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
			EXPECT_EQ(TargetAt(SCRATCH_L0_PAGE, bw), nullptr) << "the target was not retired";
		}
	};

	INSTANTIATE_TEST_SUITE_P(Formats, GSScratchCopiesNearATexture, ::testing::Values(PSMCT32, PSMT8));

	// Copies with another buffer width change the target's. The rows of the old picture then belong to other pages, and a
	// readback of them would write over what is there: with a narrower buffer pages of the target itself, with a wider one
	// pages behind it.
	TEST_P(GSScratchCopiesNearATexture, ANarrowerBufferKeepsATextureInsideTheTarget)
	{
		SeedTextures();
		ASSERT_NE(DrawnTargetAtL0(), nullptr);
		UploadPage(3, GetParam());
		SendCopiesThatRetire(1);
		EXPECT_EQ(LostBytes(3), 0);
	}

	TEST_P(GSScratchCopiesNearATexture, AWiderBufferKeepsATextureBehindTheTarget)
	{
		SeedTextures();
		ASSERT_NE(DrawnTargetAtL0(), nullptr);
		UploadPage(8, GetParam());
		SendCopiesThatRetire(4);
		EXPECT_EQ(LostBytes(8), 0);
	}

	// A draw that is no copy changed the width. Some rows of the target are then on the pages its width gives them and some are
	// not, so it goes without a readback.
	TEST_P(GSScratchCopiesNearATexture, ATargetWithRowsOfTwoWidthsIsNotReadBack)
	{
		SeedTextures();
		ASSERT_NE(DrawnTargetAtL0(), nullptr);
		UploadPage(3, GetParam());
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 1, 64, 64, SRC_TEX_C_BP, 1, PSMT8, 6, 6, true, 0);
		m_counting->ResetCounts();
		SendCopiesThatRetire(1);
		EXPECT_EQ(m_counting->m_draws, 16u);
		EXPECT_EQ(LostBytes(3), 0);
	}

	// The same when a copy of another width retires it, after two others.
	TEST_P(GSScratchCopiesNearATexture, ATargetWithRowsOfTwoWidthsIsNotReadBackForAnotherWidth)
	{
		SeedTextures();
		ASSERT_NE(DrawnTargetAtL0(), nullptr);
		UploadPage(3, GetParam());
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 1, 64, 64, SRC_TEX_C_BP, 1, PSMT8, 6, 6, true, 0);
		for (u32 copy = 1; copy <= 2; copy++)
			SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 1, 64, 64, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 32, 32, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
		EXPECT_EQ(TargetAt(SCRATCH_L0_PAGE, 1), nullptr);
		EXPECT_EQ(TargetAt(SCRATCH_L0_PAGE, 2), nullptr);
		EXPECT_EQ(LostBytes(3), 0);
	}

	// A draw over all unread rows with the new width leaves none of the old, so they are read back.
	TEST_F(GSDeferredScratchCopy, APictureDrawnOverWithTheNewWidthIsReadBack)
	{
		SeedTextures();
		ASSERT_NE(DrawnTargetAtL0(), nullptr);
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 1, 64, 128, SRC_TEX_C_BP, 1, PSMT8, 6, 6, true, 0);
		for (u32 copy = 1; copy <= 17; copy++)
			SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 1, 64, 64, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
		EXPECT_EQ(TargetAt(SCRATCH_L0_PAGE, 1), nullptr);
		EXPECT_TRUE(WasReadBack(32, 100, 1));
	}

	// What was drawn since the width changed is read back.
	TEST_F(GSDeferredScratchCopy, APictureDrawnWithTheNewWidthIsReadBack)
	{
		SeedTextures();
		ASSERT_NE(DrawnTargetAtL0(), nullptr);
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 1, 64, 64, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 1, 64, 128, SRC_TEX_C_BP, 1, PSMT8, 6, 6, true, 0);
		for (u32 copy = 1; copy <= 17; copy++)
			SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 1, 64, 64, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
		EXPECT_EQ(TargetAt(SCRATCH_L0_PAGE, 1), nullptr);
		EXPECT_TRUE(WasReadBack(32, 100, 1));
	}

	// The same for the copies themselves, when the last one is smaller than those before it.
	TEST_F(GSDeferredScratchCopy, ALargerCopyWithTheNewWidthIsReadBack)
	{
		SeedTextures();
		ASSERT_NE(DrawnTargetAtL0(), nullptr);
		for (u32 copy = 1; copy <= 16; copy++)
			SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 1, 64, 64, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 1, 32, 32, SRC_TEX_C_BP, 1, PSMT8, 6, 6);
		EXPECT_EQ(TargetAt(SCRATCH_L0_PAGE, 1), nullptr);
		EXPECT_TRUE(WasReadBack(40, 40, 1));
		EXPECT_FALSE(WasReadBack(32, 100, 1)) << "rows of the old picture were written";
	}

	// NBA Live 09 copies a texture, then draws the low two bits of its alpha over it. The rest of the alpha is the
	// copy's, so that draw has to read it back.
	TEST_F(GSDeferredScratchCopy, AMaskedDrawKeepsTheAlphaOfADrawnCopy)
	{
		SeedTextures();
		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_A_BP, 2, PSMT8, 7, 7);
		m_counting->ResetCounts();

		SendScratchSprite(*m_gs, SCRATCH_L0_PAGE, 2, 128, 128, SRC_TEX_B_BP, 2, PSMT8, 7, 7, true, 0xFC000000);
		ASSERT_NE(TargetAt(SCRATCH_L0_PAGE, 2), nullptr) << "the copy was not drawn";
		ASSERT_EQ(m_counting->m_draws, 1u);
		EXPECT_EQ(m_counting->m_ps.fbmask, 1u);
		EXPECT_EQ(m_counting->m_ps.substitute_alpha, 0u) << "the draw takes the alpha for known";
	}
} // namespace
