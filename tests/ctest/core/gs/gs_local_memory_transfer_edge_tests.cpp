// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Image transfers between the host and GS local memory whose rows run past the widest coordinate there is. The start x is
// below 2048 and the width below 4096, so the last pixel of a row can be at 6141. The GS takes the x of each pixel modulo 2048 (GS User's
// Manual, 4.1.3), and the table a pixel's address comes from has 4096 columns, which is two of those turns.

#include "GS/GSLocalMemory.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace
{
	struct Rect
	{
		int x, y, w, h;
	};

	// Rows whose last pixel is at x = 4096, a little past it, and as far past it as an even width goes.
	constexpr Rect kWideRects[] = {{2047, 3, 2050, 3}, {2047, 3, 2054, 3}, {2044, 3, 2060, 3}, {2047, 5, 4094, 2}};

	constexpr u32 kPsms[] = {PSMCT32, PSMCT24, PSMCT16, PSMCT16S, PSMT8, PSMT4, PSMT8H, PSMT4HL, PSMT4HH, PSMZ32, PSMZ24, PSMZ16, PSMZ16S};

	constexpr u32 BP = 0x80;
	constexpr u32 BW = 32;

	class GSLocalMemoryTransferEdge : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			m_mem = std::make_unique<GSLocalMemory>();
			m_model = std::make_unique<GSLocalMemory>();
			m_rng.seed(20261223);
		}

		std::vector<u8> RandomBytes(size_t n)
		{
			std::vector<u8> v(n);
			for (u8& b : v)
				b = static_cast<u8>(m_rng());
			return v;
		}

		static size_t Bytes(u32 psm, const Rect& r) { return static_cast<size_t>(r.w) * r.h * GSLocalMemory::m_psm[psm].trbpp / 8; }

		static std::string Describe(u32 psm, const Rect& r)
		{
			return "psm " + std::to_string(psm) + " rect " + std::to_string(r.x) + "," + std::to_string(r.y) + " " + std::to_string(r.w) + "x" +
			       std::to_string(r.h);
		}

		/// Pixel `n` of a stream of packed pixels, the first in the lowest bits.
		static u32 StreamPixel(const std::vector<u8>& bytes, u32 psm, size_t n)
		{
			const u32 bpp = GSLocalMemory::m_psm[psm].trbpp;
			if (bpp == 4)
				return (bytes[n / 2] >> ((n & 1) * 4)) & 15;
			u32 v = 0;
			std::memcpy(&v, &bytes[n * bpp / 8], bpp / 8);
			return v;
		}

		std::unique_ptr<GSLocalMemory> m_mem, m_model;
		std::mt19937_64 m_rng;
	};
} // namespace

TEST_F(GSLocalMemoryTransferEdge, AnUploadPastTheAddressTableWrapsAt2048)
{
	for (const u32 psm : kPsms)
	{
		const GSLocalMemory::psm_t& format = GSLocalMemory::m_psm[psm];
		for (const Rect& r : kWideRects)
		{
			const std::vector<u8> bytes = RandomBytes(Bytes(psm, r));
			std::memset(m_model->m_vm8, 0x5A, GSLocalMemory::m_vmsize);
			for (int n = 0; n < r.w * r.h; n++)
				(m_model.get()->*format.wp)((r.x + n % r.w) & 2047, r.y + n / r.w, StreamPixel(bytes, psm, n), BP, BW);

			for (const bool in_pieces : {false, true})
			{
				SCOPED_TRACE(Describe(psm, r) + (in_pieces ? " in pieces" : " whole"));
				GIFRegBITBLTBUF blit = {};
				blit.DBP = BP;
				blit.DBW = BW;
				blit.DPSM = psm;
				GIFRegTRXPOS pos = {};
				pos.DSAX = r.x;
				pos.DSAY = r.y;
				GIFRegTRXREG reg = {};
				reg.RRW = r.w;
				reg.RRH = r.h;

				std::memset(m_mem->m_vm8, 0x5A, GSLocalMemory::m_vmsize);
				int x = r.x;
				int y = r.y;
				// 240 bytes are a whole number of pixels in every format.
				const size_t piece = in_pieces ? 240 * 7 : bytes.size();
				for (size_t at = 0; at < bytes.size(); at += piece)
				{
					format.wi(*m_mem, x, y, bytes.data() + at, static_cast<int>(std::min(piece, bytes.size() - at)), blit, pos, reg);
				}
				EXPECT_EQ(x, r.x);
				EXPECT_EQ(y, r.y + r.h);
				EXPECT_EQ(std::memcmp(m_mem->m_vm8, m_model->m_vm8, GSLocalMemory::m_vmsize), 0);
			}
		}
	}
}

TEST_F(GSLocalMemoryTransferEdge, ADownloadPastTheAddressTableWrapsAt2048)
{
	const std::vector<u8> ground = RandomBytes(GSLocalMemory::m_vmsize);
	std::memcpy(m_mem->m_vm8, ground.data(), ground.size());

	for (const u32 psm : kPsms)
	{
		// ReadImageX keeps one byte of a PSMT4 image. The GS has no 4-bit downloads (User's Manual, 4.1.1).
		if (psm == PSMT4)
			continue;

		const GSLocalMemory::psm_t& format = GSLocalMemory::m_psm[psm];
		for (const Rect& r : kWideRects)
		{
			std::vector<u8> want(Bytes(psm, r), 0);
			for (int n = 0; n < r.w * r.h; n++)
			{
				const u32 pixel = (m_mem.get()->*format.rp)((r.x + n % r.w) & 2047, r.y + n / r.w, BP, BW);
				if (format.trbpp == 4)
					want[n / 2] |= pixel << ((n & 1) * 4);
				else
					std::memcpy(&want[static_cast<size_t>(n) * format.trbpp / 8], &pixel, format.trbpp / 8);
			}

			for (const bool in_pieces : {false, true})
			{
				SCOPED_TRACE(Describe(psm, r) + (in_pieces ? " in pieces" : " whole"));
				GIFRegBITBLTBUF blit = {};
				blit.SBP = BP;
				blit.SBW = BW;
				blit.SPSM = psm;
				GIFRegTRXPOS pos = {};
				pos.SSAX = r.x;
				pos.SSAY = r.y;
				GIFRegTRXREG reg = {};
				reg.RRW = r.w;
				reg.RRH = r.h;

				std::vector<u8> got(want.size(), 0);
				int x = r.x;
				int y = r.y;
				const size_t piece = in_pieces ? 240 * 7 : got.size();
				for (size_t at = 0; at < got.size(); at += piece)
					m_mem->ReadImageX(x, y, got.data() + at, static_cast<int>(std::min(piece, got.size() - at)), blit, pos, reg);
				EXPECT_EQ(x, r.x);
				EXPECT_EQ(y, r.y + r.h);
				EXPECT_TRUE(got == want) << "first difference at byte "
										 << std::mismatch(got.begin(), got.end(), want.begin()).first - got.begin();
			}
		}
	}
}

// The table of formats is shared by every GS memory. One made while a game runs, for downloads that do not wait, must not
// write it: the EE thread may be reading it.
TEST_F(GSLocalMemoryTransferEdge, AnotherGSMemoryLeavesTheFormatTableAlone)
{
	GSLocalMemory::psm_t& format = GSLocalMemory::m_psm[PSMT8];
	const u16 pal = format.pal;
	const GSLocalMemory::writeImage wi = format.wi;
	format.pal = 1234;
	format.wi = nullptr;
	const auto another = std::make_unique<GSLocalMemory>();
	EXPECT_EQ(format.pal, 1234);
	EXPECT_EQ(format.wi, nullptr);
	format.pal = pal;
	format.wi = wi;
}
