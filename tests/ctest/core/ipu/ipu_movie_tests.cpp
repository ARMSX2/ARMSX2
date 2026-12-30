// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Pictures from the hardware movie decoder are converted on the CPU, and have to look like the IPU's.

#include "HLE/Movie.h"
#include "IPU/IPU.h"
#include "IPU/IPU_MultiISA.h"
#include "IPU/yuv2rgb.h"
#include "GS/MultiISA.h"

#include "gtest/gtest.h"

#include <cstring>

#ifdef ARCH_ARM64
TEST(IpuMovie, ConvertsLikeTheIpuForEveryColor)
{
	constexpr int stride = 48;
	alignas(16) u8 luma[16 * stride] = {}, chroma[8 * stride] = {}, got[1024];

	// 64 chroma pairs in a macroblock with four luma values each: 64 rounds see every luma with every pair.
	for (int pairs = 0; pairs < 65536; pairs += 64)
	{
		for (int round = 0; round < 64; round++)
		{
			for (int y = 0; y < 16; y++)
			{
				for (int x = 0; x < 16; x++)
				{
					const u8 v = static_cast<u8>(round * 4 + (y & 1) * 2 + (x & 1));
					decoder.mb8.Y[y][x] = v;
					luma[y * stride + x] = v;
				}
			}
			for (int i = 0; i < 64; i++)
			{
				const int y = i / 8, x = i % 8;
				const u8 cb = static_cast<u8>((pairs + i) >> 8), cr = static_cast<u8>(pairs + i);
				decoder.mb8.Cb[y][x] = cb;
				decoder.mb8.Cr[y][x] = cr;
				chroma[y * stride + x * 2] = cb;
				chroma[y * stride + x * 2 + 1] = cr;
			}

			MULTI_ISA_SELECT(yuv2rgb_reference)();
			MovieHLE::MacroblockToRGB(luma, chroma, stride, got);
			ASSERT_EQ(std::memcmp(got, &decoder.rgb32, sizeof(got)), 0) << "chroma pairs from " << pairs << ", luma from " << round * 4;
		}
	}
}
#endif
