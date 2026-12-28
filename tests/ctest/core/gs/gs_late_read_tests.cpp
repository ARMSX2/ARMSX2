// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Late reads (GSHardwareDownloadMode::Asynchronous, GSLateReads.h): the EE gets the copy of an earlier field for what it
// reads back from the GS, and a read without a copy waits. The renderer, its texture cache and the EE's side run for
// real. The device hands out downloads whose pixels are a number that the test sets, and says when they are finished.

#include "gs_hw_draw_harness.h"

#include "GS/GSLateReads.h"
#include "GS/GSLocalMemory.h"
#include "GS/GSPerfMon.h"
#include "GS/Renderers/HW/GSTextureCache.h"

#include <deque>

using namespace GSHWDrawHarness;

namespace
{
	// What the GPU has in every target now, and after how many fields each of the next downloads is finished: the last
	// number counts for all that follow.
	u32 s_gpu_pixels = 0;
	std::deque<int> s_fields_behind;

	class NumberedDownload final : public GSDownloadTexture
	{
	public:
		NumberedDownload(u32 width, u32 height, GSTexture::Format format)
			: GSDownloadTexture(width, height, format)
			, m_pixels(static_cast<size_t>(width) * height)
		{
		}

		void DoCopyFromTexture(const GSVector4i& drc, GSTexture* stex, const GSVector4i& src, u32 src_level, bool use_transfer_pitch) override
		{
			m_current_pitch = GetTransferPitch(use_transfer_pitch ? static_cast<u32>(drc.width()) : m_width, 1);
			std::fill(m_pixels.begin(), m_pixels.end(), s_gpu_pixels);
			m_finished = g_perfmon.GetFrame() + s_fields_behind.front();
			if (s_fields_behind.size() > 1)
				s_fields_behind.pop_front();
			m_needs_flush = true;
		}
		bool Map(const GSVector4i& read_rc) override
		{
			m_map_pointer = reinterpret_cast<const u8*>(m_pixels.data());
			return true;
		}
		void Unmap() override { m_map_pointer = nullptr; }
		void Flush() override { m_needs_flush = false; }
		bool Poll() override { return g_perfmon.GetFrame() >= m_finished; }
#ifdef PCSX2_DEVBUILD
		void SetDebugName(std::string_view name) override {}
#endif

	private:
		std::vector<u32> m_pixels;
		int m_finished = 0;
	};

	class NumberedDownloadDevice final : public CaptureDevice
	{
	public:
		std::unique_ptr<GSDownloadTexture> CreateDownloadTexture(u32 width, u32 height, GSTexture::Format format) override
		{
			return std::make_unique<NumberedDownload>(width, height, format);
		}
	};

	class LateRead : public Fixture
	{
	protected:
		static constexpr u32 kBP = 0x1180;
		static constexpr u32 kBW = 10;

		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<NumberedDownloadDevice>(); }

		void SetUp() override
		{
			Fixture::SetUp();
			GSConfig.UpscaleMultiplier = 1.0f;
			GSConfig.HWDownloadMode = GSHardwareDownloadMode::Asynchronous;
			s_fields_behind = {2};
			BringUp();
		}

		/// The GS draws a sprite, and the GPU has `pixels` in the target from now on.
		void Draw(const GSVector4i& r, u32 pixels)
		{
			Packet p;
			Environment(p, kBP / 32, PSMCT32);
			p.Vertex(r.x << 4, r.y << 4, 0, 0, 0);
			p.Vertex(r.z << 4, r.w << 4, 0, 0, 0);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			p.Send(*m_gs, prim);
			s_gpu_pixels = pixels;
		}

		/// The registers of a transfer between the EE and the frame.
		void Transfer(const GSVector4i& r, bool to_ee)
		{
			GIFReg blit = {}, pos = {}, reg = {}, dir = {};
			blit.BITBLTBUF.SBP = blit.BITBLTBUF.DBP = kBP;
			blit.BITBLTBUF.SBW = blit.BITBLTBUF.DBW = kBW;
			blit.BITBLTBUF.SPSM = blit.BITBLTBUF.DPSM = PSMCT32;
			pos.TRXPOS.SSAX = pos.TRXPOS.DSAX = r.x;
			pos.TRXPOS.SSAY = pos.TRXPOS.DSAY = r.y;
			reg.TRXREG.RRW = r.width();
			reg.TRXREG.RRH = r.height();
			dir.TRXDIR.XDIR = to_ee ? 1 : 0;
			Packet p;
			p.Reg(GIF_A_D_REG_BITBLTBUF, blit);
			p.Reg(GIF_A_D_REG_TRXPOS, pos);
			p.Reg(GIF_A_D_REG_TRXREG, reg);
			p.Reg(GIF_A_D_REG_TRXDIR, dir);
			p.Queue(*m_gs, {});
			m_read = {{blit.U64}, {pos.U64}, {reg.U64}};
		}

		/// The game writes a rectangle of the frame itself.
		void Upload(const GSVector4i& r, u32 pixels)
		{
			Transfer(r, false);
			const u32 qwc = static_cast<u32>(r.width() * r.height()) / 4;
			std::vector<u32> data((qwc + 1) * 4, pixels);
			GIFTag tag = {};
			tag.NLOOP = qwc;
			tag.EOP = 1;
			tag.FLG = GIF_FLG_IMAGE;
			std::memcpy(data.data(), &tag, sizeof(tag));
			m_gs->Transfer<3>(reinterpret_cast<const u8*>(data.data()), qwc + 1);
		}

		/// The game reads a rectangle of the frame. What it gets, row by row.
		std::vector<u32> Read(const GSVector4i& r)
		{
			Transfer(r, true);
			std::vector<u32> pixels(static_cast<size_t>(r.width() * r.height()), 0xDEADBEEF);
			const u32 qwc = static_cast<u32>(pixels.size() / 4);
			m_read.field = m_field;
			const GSLateReads::Answer answer = GSLateReads::Take(reinterpret_cast<u8*>(pixels.data()), qwc, m_read);
			m_waited = answer == GSLateReads::Answer::Wait;
			m_gs->LateRead(m_read.number, m_read.field, m_waited);
			if (m_waited)
				GSLateReads::TakeWaited(reinterpret_cast<u8*>(pixels.data()), qwc);
			return pixels;
		}

		void EndField()
		{
			g_perfmon.EndFrame(false);
			g_texture_cache->PublishLateReads();
			m_field++;
		}

		GSLateReads::Read m_read;
		u32 m_field = 100;
		bool m_waited = false;
	};

	const GSVector4i FRAME(0, 0, 640, 448);
	const GSVector4i SQUARE(64, 32, 128, 40);

	TEST_F(LateRead, TheFirstReadWaitsAndTheOthersGetTheNewestFinishedCopy)
	{
		for (u32 i = 0; i < 12; i++)
		{
			Draw(FRAME, 1000 + i);
			const u32 pixel = Read(SQUARE).front();
			EXPECT_EQ(m_waited, i == 0) << "field " << i;
			EXPECT_EQ(pixel, 1000 + (i < 2 ? 0 : i - 2)) << "field " << i;
			EndField();
		}
	}

	TEST_F(LateRead, ASingleReadGetsWhatIsThere)
	{
		Upload(SQUARE, 7);
		Draw(FRAME, 1000);
		for (const u32 pixel : Read(SQUARE))
			ASSERT_EQ(pixel, 1000u);
	}

	TEST_F(LateRead, ACopyThatIsTooOldIsNotGiven)
	{
		for (u32 i = 0; i < 4; i++)
		{
			Draw(FRAME, 1000 + i);
			Read(SQUARE);
			EndField();
		}
		for (u32 i = 0; i < GSLateReads::KEEP_FIELDS; i++)
			EndField();
		Draw(FRAME, 2000);
		EXPECT_EQ(Read(SQUARE).front(), 2000u);
		EXPECT_TRUE(m_waited);
	}

	// The second of two reads of one square in a field never gets the content of the first, also when the GPU has
	// finished only the first one's copy at the VSync.
	TEST_F(LateRead, TwoReadsOfOneSquareInAFieldKeepTheirOwnContent)
	{
		for (u32 i = 0; i < 12; i++)
		{
			s_fields_behind = {1, 2};
			Draw(FRAME, 1000 + i);
			const u32 first = Read(SQUARE).front();
			Draw(FRAME, 2000 + i);
			const u32 second = Read(SQUARE).front();
			EXPECT_GE(first, 1000 + i - std::min(i, 2u)) << "field " << i;
			EXPECT_LE(first, 1000 + i) << "field " << i;
			EXPECT_GE(second, 2000 + i - std::min(i, 2u)) << "field " << i;
			EXPECT_LE(second, 2000 + i) << "field " << i;
			EndField();
		}
	}

	// The game uploads the whole square in every field, and the GS draws a small part of it.
	TEST_F(LateRead, WhatTheGSDrewOverAnUploadIsNotLostToTheNextUpload)
	{
		const GSVector4i drawn(64, 32, 72, 40);
		for (u32 i = 0; i < 12; i++)
		{
			Upload(SQUARE, 1000 + i);
			Draw(drawn, 2000 + i);
			const std::vector<u32> pixels = Read(SQUARE);
			const u32 of = pixels.back() - 1000;
			EXPECT_LE(of, i) << "field " << i;
			EXPECT_GE(of + 2, i) << "field " << i;
			EXPECT_EQ(pixels.front(), 2000 + of) << "field " << i;
			EndField();
		}
	}

	// Nothing but uploads: only the newest one is right.
	TEST_F(LateRead, AnUploadThatIsReadBackIsTheNewestOne)
	{
		for (u32 i = 0; i < 12; i++)
		{
			Upload(SQUARE, 1000 + i);
			EXPECT_EQ(Read(SQUARE).front(), 1000 + i) << "field " << i;
			EndField();
		}
	}

	TEST_F(LateRead, ASquareOfAnotherSizeWaitsAndOneAtAnotherPlaceDoesNot)
	{
		for (u32 i = 0; i < 12; i++)
		{
			Draw(FRAME, 1000 + i);
			const GSVector4i at(16 * static_cast<int>(i), 32, 16 * static_cast<int>(i) + 32, 48);
			const u32 pixel = Read(at).front();
			EXPECT_EQ(m_waited, i == 0) << "field " << i;
			EXPECT_EQ(pixel, 1000 + (i < 2 ? 0 : i - 2)) << "field " << i;

			const GSVector4i cut(0, 32, 64 - 4 * static_cast<int>(i), 48);
			EXPECT_EQ(Read(cut).front(), 1000 + i) << "field " << i;
			EXPECT_TRUE(m_waited) << "field " << i;
			EndField();
		}
	}

	// A game may take a read in pieces, down to a quadword. It is one read all the same.
	TEST_F(LateRead, AReadInPiecesIsOneRead)
	{
		for (u32 i = 0; i < 6; i++)
		{
			Draw(FRAME, 1000 + i);
			EXPECT_EQ(Read(SQUARE).front(), 1000 + (i < 2 ? 0 : i - 2)) << "field " << i;

			Transfer(GSVector4i(0, 0, 8, 2), true);
			m_read.field = m_field;
			u32 pixels[4][4] = {};
			EXPECT_NE(GSLateReads::Take(reinterpret_cast<u8*>(pixels[0]), 1, m_read), GSLateReads::Answer::Continued);
			m_gs->LateRead(m_read.number, m_read.field, i == 0);
			if (i == 0)
				GSLateReads::TakeWaited(reinterpret_cast<u8*>(pixels[0]), 1);
			for (u32 q = 1; q < 4; q++)
				EXPECT_EQ(GSLateReads::Take(reinterpret_cast<u8*>(pixels[q]), 1, m_read), GSLateReads::Answer::Continued);
			for (const auto& q : pixels)
				EXPECT_EQ(q[3], 1000 + (i < 2 ? 0 : i - 2)) << "field " << i;
			EndField();
		}
	}

	// The pixels of a late read do not come into local memory, so whoever needs them there reads them back.
	TEST_F(LateRead, TheTargetIsAsUnreadAsBefore)
	{
		for (u32 i = 0; i < 4; i++)
		{
			Draw(SQUARE, 1000 + i);
			Read(SQUARE);
			g_texture_cache->InvalidateLocalMem(m_gs->m_mem.GetOffset(kBP, kBW, PSMCT32), SQUARE);
			EXPECT_EQ(m_gs->m_mem.ReadPixel32(SQUARE.x, SQUARE.y, kBP, kBW), 1000 + i) << "field " << i;
			EndField();
		}
	}

	TEST_F(LateRead, NoCopySurvivesAReset)
	{
		for (u32 i = 0; i < 4; i++)
		{
			Draw(FRAME, 1000 + i);
			Read(SQUARE);
			EndField();
		}
		m_gs->Reset(false);
		for (u32 i = 0; i < 4; i++)
			EndField();
		Draw(FRAME, 2000);
		EXPECT_EQ(Read(SQUARE).front(), 2000u);
	}

	TEST_F(LateRead, NoCopySurvivesTheLoadOfASavestate)
	{
		Upload(SQUARE, 7);
		freezeData state = {};
		m_gs->Freeze(&state, true);
		std::vector<u8> bytes(state.size);
		state.data = bytes.data();
		ASSERT_EQ(m_gs->Freeze(&state, false), 0);

		for (u32 i = 0; i < 4; i++)
		{
			Draw(FRAME, 1000 + i);
			Read(SQUARE);
			EndField();
		}
		// As GSfreeze() does it: the renderer is reset first.
		m_gs->Reset(false);
		ASSERT_EQ(m_gs->Defrost(&state), 0);
		EndField();
		EXPECT_EQ(Read(SQUARE).front(), 7u);
	}
} // namespace
