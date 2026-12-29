// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The read made ahead (GSTextureCache::StashRead): when the EE reads a few pixels of a target and then,
// before anything draws to it again, reads more of it, InvalidateLocalMem reads the target's whole drawn
// area on the second read. Once a target has done that after a given first read, the next time that
// first read comes the whole drawn area is read in the same GPU round trip and kept, and the second read
// takes it from there. The kept pixels are the bytes the second read would download only while nothing
// that could change the target has happened in between, so these tests pin when they are used and when
// they are not: used for the second read of a burst; not after a draw, a host-to-local write or a new
// frame; and no longer made for a first read that stops being followed by a second one.

#include "gs_hw_draw_harness.h"

#include "GS/GSLocalMemory.h"
#include "GS/GSPerfMon.h"
#include "GS/Renderers/HW/GSTextureCache.h"

#include <map>

using namespace GSHWDrawHarness;

namespace
{
	// The red of a target's pixels is the number of the last draw into it, and a download has the pixels of its target.
	// The renderer makes a clear of some draws, whose colour the texture then has.
	std::map<const GSTexture*, u32> s_drawn_by;
	u32 s_draw = 0;

	u32 PixelsOf(const GSTexture* tex)
	{
		return tex->GetState() == GSTexture::State::Cleared ? tex->GetClearColor() : s_drawn_by[tex];
	}

	class DrawNumberDownload final : public GSDownloadTexture
	{
	public:
		DrawNumberDownload(u32 width, u32 height, GSTexture::Format format)
			: GSDownloadTexture(width, height, format)
			, m_pixels(static_cast<size_t>(width) * height)
		{
		}

		void DoCopyFromTexture(const GSVector4i& drc, GSTexture* stex, const GSVector4i& src, u32 src_level, bool use_transfer_pitch) override
		{
			m_current_pitch = GetTransferPitch(use_transfer_pitch ? static_cast<u32>(drc.width()) : m_width, 1);
			std::fill(m_pixels.begin(), m_pixels.end(), PixelsOf(stex));
			m_needs_flush = true;
		}
		bool Map(const GSVector4i& read_rc) override
		{
			m_map_pointer = reinterpret_cast<const u8*>(m_pixels.data());
			return true;
		}
		void Unmap() override { m_map_pointer = nullptr; }
		void Flush() override { m_needs_flush = false; }
#ifdef PCSX2_DEVBUILD
		void SetDebugName(std::string_view name) override {}
#endif

	private:
		std::vector<u32> m_pixels;
	};

	class DrawNumberDevice final : public CaptureDevice
	{
	public:
		void DoRenderHW(GSHWDrawConfig& config) override
		{
			if (config.rt)
				config.rt->SetState(GSTexture::State::Dirty);
			s_drawn_by[config.rt] = s_draw;
			CaptureDevice::DoRenderHW(config);
		}
		void DoStretchRect(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect,
			ShaderConvertSelector shader, Filter filter) override
		{
			s_drawn_by[dTex] = PixelsOf(sTex);
		}
		std::unique_ptr<GSDownloadTexture> CreateDownloadTexture(u32 width, u32 height, GSTexture::Format format) override
		{
			return std::make_unique<DrawNumberDownload>(width, height, format);
		}
	};

	class ReadStash : public Fixture
	{
	protected:
		static constexpr u32 kBP = 0x1180;
		static constexpr u32 kBW = 10;
		static constexpr int kW = 640;
		static constexpr int kH = 448;

		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<DrawNumberDevice>(); }

		void SetUp() override
		{
			Fixture::SetUp();
			GSConfig.UpscaleMultiplier = 1.0f;
			GSConfig.HWDownloadMode = GSHardwareDownloadMode::Enabled;
		}

		// An untextured sprite over the frame at kBP, so it is a colour target drawn since its last read. The
		// first covers the frame; later ones a corner of it, so the target stays the same object.
		void DrawFrame()
		{
			const int w = m_frames_drawn++ ? 64 : kW;
			const int h = m_frames_drawn > 1 ? 64 : kH;
			Draw(kBP, kBW, w, h);
		}

		void Draw(u32 bp, u32 bw, int w, int h, u32 psm = PSMCT32, bool blended = false)
		{
			s_draw++;
			Packet p;
			GIFReg r = {};

			r.U64 = 0;
			p.Reg(GIF_A_D_REG_XYOFFSET_1, r);

			r.U64 = 0;
			r.SCISSOR.SCAX1 = kW - 1;
			r.SCISSOR.SCAY1 = kH - 1;
			p.Reg(GIF_A_D_REG_SCISSOR_1, r);

			r.U64 = 0;
			r.FRAME.FBP = bp / 32;
			r.FRAME.FBW = bw;
			r.FRAME.PSM = psm;
			p.Reg(GIF_A_D_REG_FRAME_1, r);

			r.U64 = 0;
			r.ZBUF.ZBP = 0x100;
			r.ZBUF.PSM = PSMZ16;
			r.ZBUF.ZMSK = 1;
			p.Reg(GIF_A_D_REG_ZBUF_1, r);

			r.U64 = 0;
			r.TEST.ZTE = 1;
			r.TEST.ZTST = ZTST_ALWAYS;
			p.Reg(GIF_A_D_REG_TEST_1, r);

			r.U64 = 0;
			r.ALPHA.B = 1;
			r.ALPHA.D = 1;
			p.Reg(GIF_A_D_REG_ALPHA_1, r);

			r.U64 = 0;
			r.PRMODECONT.AC = 1;
			p.Reg(GIF_A_D_REG_PRMODECONT, r);

			r.U64 = 0;
			r.RGBAQ.R = s_draw;
			r.RGBAQ.G = 0x60;
			r.RGBAQ.B = 0x20;
			r.RGBAQ.A = blended ? 0x40 : 0x80;
			r.RGBAQ.Q = 1.0f;
			p.Reg(GIF_A_D_REG_RGBAQ, r);

			p.Vertex(0, 0, 0, 0, 0);
			p.Vertex(w << 4, h << 4, 0, 0, 0);

			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.ABE = blended;
			p.Send(*m_gs, prim);
		}

		// What GSState::InitReadFIFO asks the texture cache for when the EE reads w x h pixels at (x, y).
		void EERead(int x, int y, int w, int h)
		{
			g_texture_cache->InvalidateLocalMem(m_gs->m_mem.GetOffset(kBP, kBW, PSMCT32), GSVector4i(x, y, x + w, y + h));
		}

		// A probe of four pixels inside the corner later draws cover, then a second probe: SOCOM II's pair.
		void Burst()
		{
			EERead(17, 17, 1, 4);
			EERead(20, 17, 1, 4);
		}

		u64 Served() const { return g_texture_cache->GetReadStashStats().served; }
		int m_frames_drawn = 0;
		u64 Stashed() const { return g_texture_cache->GetReadStashStats().stashed; }
	};

	TEST_F(ReadStash, TheSecondReadOfABurstComesFromTheFirstRoundTrip)
	{
		BringUp();
		DrawFrame();
		Burst(); // learns that this first read is followed by a second one
		EXPECT_EQ(Stashed(), 0u);
		EXPECT_EQ(Served(), 0u);

		DrawFrame();
		Burst();
		EXPECT_EQ(Stashed(), 1u);
		EXPECT_EQ(Served(), 1u);
	}

	// The second read of a burst brings in all of an older target that lies over the one it is for. The kept pixels are
	// the newer ones, so they go into local memory after it.
	TEST_F(ReadStash, WhatIsServedIsNewerThanAnOlderTargetOverIt)
	{
		constexpr u32 PAGE = 32;
		BringUp();
		for (int i = 0; i < 3; i++)
		{
			// A picture in 16 bit, and the same target at half the width: it is as wide as before and reaches over the next.
			Draw(kBP, 2, 128, 128, PSMCT16);
			Draw(kBP, 1, 64, 64, PSMCT32, true);
			Draw(kBP + 2 * PAGE, 1, 32, 32);
			for (int n = 0; n < 2; n++)
			{
				g_texture_cache->InvalidateLocalMem(m_gs->m_mem.GetOffset(kBP + 2 * PAGE, 1, PSMCT32), GSVector4i(0, 0, 8, 8));
				EXPECT_EQ(m_gs->m_mem.ReadPixel32(2, 2, kBP + 2 * PAGE, 1) & 0xFF, s_draw) << "burst " << i << ", read " << n;
			}
			g_perfmon.EndFrame(false);
		}
		EXPECT_EQ(Served(), 2u);
	}

	TEST_F(ReadStash, ADrawInBetweenIsNotServed)
	{
		BringUp();
		DrawFrame();
		Burst();

		DrawFrame();
		EERead(17, 17, 1, 4);
		DrawFrame();
		EERead(20, 17, 1, 4);
		EXPECT_EQ(Stashed(), 1u);
		EXPECT_EQ(Served(), 0u);
	}

	TEST_F(ReadStash, AWriteIntoLocalMemoryInBetweenIsNotServed)
	{
		BringUp();
		DrawFrame();
		Burst();

		DrawFrame();
		EERead(17, 17, 1, 4);
		g_texture_cache->InvalidateVideoMem(m_gs->m_mem.GetOffset(0x3000, 1, PSMCT32), GSVector4i(0, 0, 8, 8));
		EERead(20, 17, 1, 4);
		EXPECT_EQ(Served(), 0u);
	}

	TEST_F(ReadStash, ANewFrameInBetweenIsNotServed)
	{
		BringUp();
		DrawFrame();
		Burst();

		DrawFrame();
		EERead(17, 17, 1, 4);
		g_perfmon.EndFrame(false);
		EERead(20, 17, 1, 4);
		EXPECT_EQ(Served(), 0u);
	}

	TEST_F(ReadStash, AFirstReadNoLongerFollowedStopsBeingStashed)
	{
		BringUp();
		DrawFrame();
		Burst();

		// The first read alone: the stash made for it goes unused...
		DrawFrame();
		EERead(17, 17, 1, 4);
		EXPECT_EQ(Stashed(), 1u);

		// ...so the next time it is not made.
		DrawFrame();
		EERead(17, 17, 1, 4);
		DrawFrame();
		EERead(17, 17, 1, 4);
		EXPECT_EQ(Stashed(), 1u);
	}
} // namespace
