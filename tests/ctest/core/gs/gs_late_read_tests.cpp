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
#include <functional>

using namespace GSHWDrawHarness;

namespace
{
	// What the GPU has in every target now, and after how many fields each of the next downloads is finished: the last
	// number counts for all that follow.
	u32 s_gpu_pixels = 0;
	u32 s_downloads = 0;
	u32 s_first_field = 0;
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
			s_downloads++;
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
			m_field = s_first_field += 1000; // the EE's side keeps the reads of its field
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
		void Transfer(const GSVector4i& r, bool to_ee, u32 bp = kBP, u32 psm = PSMCT32, u32 bw = kBW)
		{
			GIFReg blit = {}, pos = {}, reg = {}, dir = {};
			blit.BITBLTBUF.SBP = blit.BITBLTBUF.DBP = bp;
			blit.BITBLTBUF.SBW = blit.BITBLTBUF.DBW = bw;
			blit.BITBLTBUF.SPSM = blit.BITBLTBUF.DPSM = psm;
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

		/// The game reads a rectangle of the frame. What it gets, row by row: all of it, or the first `taken` quadwords.
		std::vector<u32> Read(const GSVector4i& r, u32 taken = ~0u, u32 bp = kBP, u32 psm = PSMCT32, u32 bw = kBW)
		{
			Transfer(r, true, bp, psm, bw);
			std::vector<u32> pixels(static_cast<size_t>(r.width() * r.height()), 0xDEADBEEF);
			const u32 left = static_cast<u32>(r.width() * r.height() * GSLocalMemory::m_psm[psm].trbpp / 128);
			Take(pixels.data(), std::min(left, taken), left);
			return pixels;
		}

		/// As MTGS::InitAndReadFIFO() and the GS thread do it. `meanwhile` is what the GS thread does before the read.
		GSLateReads::Answer Take(u32* pixels, u32 qwc, u32 left, const std::function<void()>& meanwhile = {})
		{
			m_read.field = m_field;
			const GSLateReads::Answer answer = GSLateReads::Take(reinterpret_cast<u8*>(pixels), qwc, left, m_read);
			if (meanwhile)
				meanwhile();
			if (answer == GSLateReads::Answer::Continued)
				return answer;
			m_waited = answer == GSLateReads::Answer::Wait;
			m_gs->LateRead(m_read.number, m_read.number_here, m_read.field, m_waited);
			if (m_waited)
				GSLateReads::TakeWaited(reinterpret_cast<u8*>(pixels), qwc);
			return answer;
		}

		void EndField()
		{
			g_perfmon.EndFrame(false);
			g_texture_cache->PublishLateReads();
			m_field++;
		}

		GSLateReads::Read m_read;
		u32 m_field = 0;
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

			const GSVector4i cut(0, 64, 64 - 4 * static_cast<int>(i), 80);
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
			u32 pixels[4][4] = {};
			EXPECT_EQ(Take(pixels[0], 1, 4), i == 0 ? GSLateReads::Answer::Wait : GSLateReads::Answer::Given);
			for (u32 q = 1; q < 4; q++)
				EXPECT_EQ(Take(pixels[q], 1, 4 - q), GSLateReads::Answer::Continued);
			for (const auto& q : pixels)
				EXPECT_EQ(q[3], 1000 + (i < 2 ? 0 : i - 2)) << "field " << i;
			EndField();
		}
	}

	// The EE gets whole quadwords, so the last two pixels of this row never reach it. The next read is a new one.
	TEST_F(LateRead, AReadEndsWithItsLastWholeQuadword)
	{
		for (u32 i = 0; i < 12; i++)
		{
			Draw(FRAME, 1000 + i);
			const std::vector<u32> pixels = Read(GSVector4i(0, 0, 10, 1));
			EXPECT_EQ(pixels[0], 1000 + (i < 2 ? 0 : i - 2)) << "field " << i;
			EXPECT_EQ(pixels[7], pixels[0]) << "field " << i;
			EndField();
		}
	}

	// A game may give up a read and begin the same one again. Only the first row has what it looks for.
	TEST_F(LateRead, AReadThatIsGivenUpDoesNotRunIntoTheNext)
	{
		for (u32 i = 0; i < 12; i++)
		{
			Upload(SQUARE, 1000 + i);
			Upload(GSVector4i(SQUARE.x, SQUARE.y, SQUARE.z, SQUARE.y + 1), 2000 + i);
			EXPECT_EQ(Read(SQUARE, SQUARE.width() / 4).front(), 2000 + i) << "field " << i;
			EXPECT_EQ(Read(SQUARE).front(), 2000 + i) << "field " << i;
			EndField();
		}
	}

	// The GS thread may do a reset that the game asked for after the EE has looked for a copy.
	TEST_F(LateRead, AResetTakesNothingFromTheReadThatTheEEIsAt)
	{
		const auto reset = [this]() {
			const GSLateReads::Read read = m_read;
			m_gs->Reset(false);
			Draw(FRAME, 2000);
			Transfer(SQUARE, true);
			m_read = read;
		};
		Draw(FRAME, 1000);
		Transfer(SQUARE, true);
		std::vector<u32> pixels(64 * 8, 0xDEADBEEF);
		EXPECT_EQ(Take(pixels.data(), 1, 128, reset), GSLateReads::Answer::Wait);
		EXPECT_EQ(Take(pixels.data() + 4, 63, 127, reset), GSLateReads::Answer::Continued);
		EXPECT_EQ(Take(pixels.data() + 256, 64, 64), GSLateReads::Answer::Continued);
		for (const u32 pixel : pixels)
			ASSERT_EQ(pixel, 2000u);
	}

	// Another buffer, width or format is another read, also with the same rectangle.
	TEST_F(LateRead, EachBufferWidthAndFormatHasCopiesOfItsOwn)
	{
		constexpr u32 BELOW = kBP + 32 * kBW * 2; // two rows of pages down in the same target
		for (u32 i = 0; i < 6; i++)
		{
			const auto expect_own = [&](u32 bp, u32 psm, u32 bw) {
				Draw(FRAME, 1000 + i);
				Read(SQUARE, ~0u, bp, psm, bw);
				EXPECT_EQ(m_waited, i == 0) << "field " << i << ", base " << bp << ", format " << psm << ", width " << bw;
				EXPECT_EQ(m_read.number, 0u);
			};
			expect_own(kBP, PSMCT32, kBW);
			expect_own(BELOW, PSMCT32, kBW);
			expect_own(kBP, PSMCT24, kBW);
			expect_own(kBP, PSMCT32, kBW / 2);
			EndField();
		}
	}

	// A game may leave one of its reads out. The others get their own content all the same.
	TEST_F(LateRead, AReadThatDropsOutDoesNotShiftTheOthers)
	{
		for (u32 i = 0; i < 24; i++)
		{
			for (u32 n = 0; n < 5; n++)
			{
				if (i % 3 != 0 && n == i % 5)
					continue;
				const int x = static_cast<int>(n * 64);
				Draw(FRAME, 1000 * i + n);
				const u32 pixel = Read(GSVector4i(x, 0, x + 16, 16)).front();
				EXPECT_EQ(pixel % 1000, n) << "field " << i;
				EXPECT_GE(pixel / 1000 + 5, i) << "field " << i << ", read " << n;
			}
			EndField();
		}
	}

	// SOCOM II reads 179 places in a field. No more than MAX_LATE_READS copies are on their way at a time, so some of
	// them wait. Each gets its own content all the same.
	TEST_F(LateRead, MoreReadsThanCanBeOnTheirWay)
	{
		constexpr u32 READS = 179, FIELDS = 40;
		u32 waits = 0;
		for (u32 i = 0; i < FIELDS; i++)
		{
			for (u32 n = 0; n < READS; n++)
			{
				Draw(SQUARE, 1000 * i + n);
				const u32 pixel = Read(SQUARE).front();
				ASSERT_EQ(pixel % 1000, n) << "field " << i;
				ASSERT_GE(pixel / 1000 + GSLateReads::KEEP_FIELDS, i) << "read " << n;
				waits += m_waited;
			}
			EndField();
		}
		EXPECT_LT(waits, READS * FIELDS / 8);
	}

	// The Punisher reads 18 places of one picture. They all wait in the first field, and the first two bring the whole
	// picture into local memory. The others have pixels that the GS drew all the same.
	TEST_F(LateRead, ManyPlacesOfOnePictureWaitOnce)
	{
		constexpr int PLACES = 18;
		u32 waits = 0;
		for (u32 i = 0; i < 12; i++)
		{
			Draw(FRAME, 1000 + i);
			for (int n = 0; n < PLACES; n++)
			{
				const u32 pixel = Read(GSVector4i(n * 32, n * 16, n * 32 + 8, n * 16 + 8)).front();
				EXPECT_GE(pixel + 3, 1000 + i) << "field " << i << ", place " << n;
				waits += m_waited;
			}
			EndField();
		}
		EXPECT_EQ(waits, static_cast<u32>(PLACES));
	}

	// The same with a rectangle that the game writes itself after it has read others of the picture.
	TEST_F(LateRead, AnUploadIntoAPictureThatWasReadIsTheNewestOne)
	{
		for (u32 i = 0; i < 12; i++)
		{
			Draw(FRAME, 1000 + i);
			Read(GSVector4i(0, 0, 8, 8));
			Read(GSVector4i(32, 16, 40, 24));
			Upload(SQUARE, 5000 + i);
			EXPECT_EQ(Read(SQUARE).front(), 5000 + i) << "field " << i;
			EndField();
		}
	}

	// A read that waits brings in what the GS has drawn elsewhere in the picture. That does not make the game's own square
	// a drawn one, also when the target has taken the upload over before.
	TEST_F(LateRead, AnUploadBesideWhatAReadHasFetchedIsTheNewestOne)
	{
		const GSVector4i own(320, 200, 384, 208);
		Draw(FRAME, 1);
		g_texture_cache->InvalidateLocalMem(m_gs->m_mem.GetOffset(kBP, kBW, PSMCT32), FRAME);
		for (u32 i = 0; i < 12; i++)
		{
			EndField();
			Upload(own, 5000 + i);
			ASSERT_TRUE(g_texture_cache->GetExactTarget(kBP, kBW, GSTextureCache::RenderTarget, kBP)->Update());
			Draw(SQUARE, 1000 + i);
			Read(SQUARE);
			EXPECT_EQ(m_waited, i == 0) << "field " << i;
			EXPECT_EQ(Read(own).front(), 5000 + i) << "field " << i;
		}
	}

	// Two ways lead from a rectangle to a target that it lies inside. Its pixels are fetched once.
	TEST_F(LateRead, ATargetIsDownloadedOnce)
	{
		for (u32 i = 0; i < 4; i++)
		{
			Draw(FRAME, 1000 + i);
			s_downloads = 0;
			Read(SQUARE, ~0u, kBP + 32 * kBW * 2);
			EXPECT_TRUE(m_waited || s_downloads == 1) << "field " << i << ": " << s_downloads;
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
