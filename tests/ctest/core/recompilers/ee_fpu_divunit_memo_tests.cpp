// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+
//
// The divide unit remembers results and answers from tables: both must equal the digit loop.

#include "EeFpuModel.h"

#include <gtest/gtest.h>

#include <cmath>

using EeFpuModel::Internal::DivideSignificand;
using EeFpuModel::Internal::DivideSignificandPortable;

namespace {
constexpr u32 kOne = 0x800000u;
} // namespace

// 4096 pairs drawn at random, half of them only one bit from another: some come back while their result is remembered,
// some after another pair has taken its place.
TEST(EeFpuDivUnitMemo, RememberedDividesMatchThePortableLoop)
{
	u32 mismatches = 0, draw = 1;
	for (u32 i = 0; i < 1u << 20; ++i)
	{
		draw = draw * 1664525u + 1013904223u;
		const u32 pair = draw >> 20;
		const u32 ma = kOne | ((pair >> 1) * 4079u), mb = kOne | (((pair >> 1) % 61u) * 137446u + (pair & 1u));
		const u32 drop = ma < mb ? 0u : 1u; // the 25th digit is not the caller's
		mismatches += (DivideSignificand(ma, mb) >> drop) != (DivideSignificandPortable(ma, mb) >> drop);
	}
	EXPECT_EQ(mismatches, 0u);
}

TEST(EeFpuDivUnitMemo, TheFillAnswersEveryReciprocal)
{
	EeFpuModel::Internal::FillReciprocals();
	u32 wrong = 0;
	for (u32 mb = kOne; mb < 0x1000000u; ++mb)
		wrong += EeFpuModel::Kept::DivideUp(kOne, mb) != DivideSignificandPortable(kOne, mb) - (u64{1} << 47) / mb;
	EXPECT_EQ(wrong, 0u);
}

// Every significand at both exponent parities, through the table, against the digit loop.
TEST(EeFpuDivUnitMemo, TheRootTableAnswersEveryRoot)
{
	EeFpuModel::Internal::FillRoots();
	ASSERT_TRUE(EeFpuModel::Kept::g_roots_ready.load());
	u32 wrong = 0, up = 0;
	for (u32 E = 126; E <= 127; ++E)
	{
		for (u32 f = 0; f < kOne; ++f)
		{
			const u32 t = (E << 23) | f;
			const u32 m = (kOne | f) << ((E & 1u) ? 1 : 2);
			const u32 root = EeFpuModel::Internal::SqrtSignificand(m);
			const u32 want = (((E + 127u) >> 1) << 23) | (root & 0x7FFFFFu);
			const u32 got = EeFpuModel::SqrtBits(t);
			up += root != static_cast<u32>(std::sqrt(static_cast<double>(u64{m} << 22)));
			if (got != want && ++wrong <= 8)
				ADD_FAILURE() << "operand 0x" << std::hex << t << ": 0x" << got << " != 0x" << want;
		}
	}
	EXPECT_EQ(wrong, 0u);
	EXPECT_GT(up, 0u) << "no root was rounded up";
}
