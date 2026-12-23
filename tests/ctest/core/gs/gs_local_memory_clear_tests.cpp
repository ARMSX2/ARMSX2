// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The hardware renderer does some clears in local memory on the CPU: whole pages at a time, then pixel by pixel for the
// rows below the last whole page. Both have to leave what the software renderer's per-pixel write leaves.

#include "gs_hw_draw_harness.h"
#include "gs_write_stamp_watch.h"

#include <fmt/format.h>

using namespace GSHWDrawHarness;

namespace
{
	constexpr u32 kFBP = 0x40;
	constexpr u32 kZBP = 0x100;
	constexpr u32 kBW = 10;
	constexpr int kW = 640;
	// One page of 64 rows or three of 32, and a last page that is not whole.
	constexpr int kH = 127;

	u32 Pattern(int x, int y)
	{
		return static_cast<u32>(x * 7 + y * 131) * 0x9E3779B1u;
	}

	class GSLocalMemoryClear : public Fixture
	{
	protected:
		/// Fills the frame and the depth buffer with a pattern, then clears both with one untextured sprite.
		void Clear(u32 frame_psm, u32 fbmsk, u32 colour, u32 depth_psm, u32 z)
		{
			for (int y = 0; y < kH; y++)
			{
				for (int x = 0; x < kW; x++)
				{
					Write(frame_psm, x, y, Pattern(x, y), kFBP);
					Write(depth_psm, x, y, Pattern(x, y), kZBP);
				}
			}

			const GSWriteStamps::Watch watch(m_gs->m_mem);
			Packet p;
			Environment(p, kFBP, frame_psm);
			GIFReg r = {};
			r.FRAME.FBP = kFBP;
			r.FRAME.FBW = kBW;
			r.FRAME.PSM = frame_psm;
			r.FRAME.FBMSK = fbmsk;
			p.Reg(GIF_A_D_REG_FRAME_1, r);

			r.U64 = 0;
			r.ZBUF.ZBP = kZBP;
			r.ZBUF.PSM = depth_psm;
			p.Reg(GIF_A_D_REG_ZBUF_1, r);

			r.U64 = 0;
			r.RGBAQ.U32[0] = colour;
			r.RGBAQ.Q = 1.0f;
			p.Reg(GIF_A_D_REG_RGBAQ, r);

			p.Vertex(0, 0, z, 0, 0);
			p.Vertex(kW * 16, kH * 16, z, 0, 0);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			p.Send(*m_gs, prim);
			// A clear that fills whole blocks with one word gives them their identity without reading them.
			EXPECT_TRUE(watch.UnmarkedChangedBlocks().empty()) << watch.Describe(watch.UnmarkedChangedBlocks());
		}

		void Write(u32 psm, int x, int y, u32 value, u32 page)
		{
			(m_gs->m_mem.*GSLocalMemory::m_psm[psm].wp)(x, y, value, page << 5, kBW);
		}
		u32 Read(u32 psm, int x, int y, u32 page)
		{
			return (m_gs->m_mem.*GSLocalMemory::m_psm[psm].rp)(x, y, page << 5, kBW);
		}

		/// Every pixel holds what `want` says. Reports the first that does not, and how many.
		template <typename F>
		void ExpectPixels(u32 psm, u32 page, const F& want)
		{
			int wrong = 0;
			for (int y = 0; y < kH; y++)
			{
				for (int x = 0; x < kW; x++)
				{
					const u32 got = Read(psm, x, y, page);
					const u32 expected = want(x, y);
					if (got != expected && wrong++ == 0)
						ADD_FAILURE() << std::hex << "pixel " << std::dec << x << "," << y << std::hex << " holds " << got << ", not " << expected;
				}
			}
			EXPECT_EQ(wrong, 0);
		}
	};

	struct MaskedClear
	{
		u32 psm, fbmsk;
	};
	class GSMaskedClear : public GSLocalMemoryClear, public ::testing::WithParamInterface<MaskedClear>
	{
	};

	// The depth buffer is cleared to 0, which is what sends the whole clear to local memory. The mask has 32 bits whatever
	// the frame's format is, and the ones that a 16-bit pixel has no bit for do nothing.
	TEST_P(GSMaskedClear, TheFrameKeepsTheMaskedBits)
	{
		const auto [psm, fbmsk] = GetParam();
		constexpr u32 colour = 0xFF7BADE7;
		BringUp();
		Clear(psm, fbmsk, colour, PSMZ16, 0);
		ExpectPixels(psm, kFBP, [psm, fbmsk](int x, int y) {
			// The software renderer's write: the pixel as 8 bits a channel, the mask, and back to 5 bits.
			const u32 old = Pattern(x, y);
			if (GSLocalMemory::m_psm[psm].bpp == 32)
				return (colour & ~fbmsk) | (old & fbmsk);
			const u32 old32 = ((old & 0x8000) << 16) | ((old & 0x7C00) << 9) | ((old & 0x3E0) << 6) | ((old & 0x1F) << 3);
			const u32 c = (colour & ~fbmsk) | (old32 & fbmsk);
			return ((c >> 16) & 0x8000) | ((c >> 9) & 0x7C00) | ((c >> 6) & 0x3E0) | ((c >> 3) & 0x1F);
		});
	}

	INSTANTIATE_TEST_SUITE_P(Masks, GSMaskedClear,
		::testing::Values(MaskedClear{PSMCT16, 0x80000000}, MaskedClear{PSMCT16, 0x00F80000}, MaskedClear{PSMCT16, 0x0000F800},
			MaskedClear{PSMCT16, 0x000000F8}, MaskedClear{PSMCT16, 0x7F00FF00}, MaskedClear{PSMCT16, 0x00500850},
			MaskedClear{PSMCT16, 0x00010000}, MaskedClear{PSMCT16, 0x00070707}, MaskedClear{PSMCT16S, 0x80000000},
			// A frame can have a depth format, and holds colour all the same.
			MaskedClear{PSMZ16, 0x80000000}, MaskedClear{PSMZ16S, 0x0000F800}, MaskedClear{PSMZ32, 0x00FFFF00}, MaskedClear{PSMCT32, 0x00FFFF00}),
		[](const auto& info) { return fmt::format("{:02x}_{:08x}", info.param.psm, info.param.fbmsk); });

	struct DepthClear
	{
		u32 psm, z, stored;
	};
	class GSDepthClear : public GSLocalMemoryClear, public ::testing::WithParamInterface<DepthClear>
	{
	};

	// The colour is cleared to 0, which is what sends the whole clear to local memory. A depth larger than the format holds
	// is stored as the largest it holds.
	TEST_P(GSDepthClear, StoresTheDepth)
	{
		const auto [psm, z, stored] = GetParam();
		BringUp();
		Clear(GSLocalMemory::m_psm[psm].bpp == 16 ? PSMCT16 : PSMCT32, 0, 0, psm, z);
		ExpectPixels(psm, kZBP, [stored](int, int) { return stored; });
	}

	INSTANTIATE_TEST_SUITE_P(Depths, GSDepthClear,
		::testing::Values(DepthClear{PSMZ16, 0xFFFF, 0xFFFF}, DepthClear{PSMZ16, 0x1234, 0x1234}, DepthClear{PSMZ16, 0x51234, 0xFFFF},
			DepthClear{PSMZ16S, 0xFFFF, 0xFFFF}, DepthClear{PSMZ16S, 0x8421, 0x8421}, DepthClear{PSMZ24, 0x123456, 0x123456},
			DepthClear{PSMZ24, 0x5123456, 0xFFFFFF}, DepthClear{PSMZ32, 0x89ABCDEF, 0x89ABCDEF}),
		[](const auto& info) { return fmt::format("{:02x}_{:x}", info.param.psm, info.param.z); });
} // namespace
