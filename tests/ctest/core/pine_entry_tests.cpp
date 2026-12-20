// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineEntry.h"

#include <gtest/gtest.h>

namespace
{
	using PineDebug::Entry::Evidence;
	using PineDebug::Entry::Internal::Gate;
	constexpr char elf[] = "cdrom0:\\BOOT.ELF;1";
	constexpr Evidence first{0x100000, 0x24420001, 0x12345678, 0x123456789ull, true};

	TEST(PineEntry, DisabledAndAlreadyLoadedCannotProduceAStop)
	{
		Gate gate;
		EXPECT_FALSE(gate.Arm(elf, first.crc, true));
		EXPECT_FALSE(gate.Arm("", first.crc, false));
		EXPECT_FALSE(gate.Arm(elf, 0, false));
		gate.Bind(elf, first.crc, first.pc);
		EXPECT_TRUE(gate.AllowDispatch(first));
		EXPECT_EQ(gate.Get(), nullptr);
		EXPECT_EQ(PineDebug::Entry::Get(), nullptr);
	}

	TEST(PineEntry, CompileAloneCannotWitnessExecution)
	{
		Gate gate;
		ASSERT_TRUE(gate.Arm(elf, first.crc, false));
		EXPECT_TRUE(gate.AllowDispatch(first));
		EXPECT_EQ(gate.Get(), nullptr);
		gate.Bind(elf, first.crc, first.pc);
		EXPECT_EQ(gate.Get(), nullptr);
		EXPECT_FALSE(gate.AllowDispatch(first));
		ASSERT_NE(gate.Get(), nullptr);
		EXPECT_EQ(gate.Get()->word, first.word);
		EXPECT_EQ(gate.Get()->cycle, first.cycle);
		EXPECT_TRUE(gate.Get()->compiled);
	}

	TEST(PineEntry, PatchSamplesMustReachTheFirstDispatchUnchanged)
	{
		for (int mismatch = 0; mismatch < 3; ++mismatch)
		{
			Gate gate;
			ASSERT_TRUE(gate.Arm(elf, first.crc, false));
			PineDebug::Entry::BootWords sample{first.pc, 0x24420002, first.word};
			if (mismatch == 1)
				sample.pc += 4;
			if (mismatch == 2)
				sample.after ^= 1;
			gate.Bind(elf, first.crc, first.pc, sample);
			ASSERT_FALSE(gate.AllowDispatch(first));
			if (mismatch)
				EXPECT_EQ(gate.Get(), nullptr);
			else
			{
				ASSERT_NE(gate.Get(), nullptr);
				ASSERT_TRUE(gate.Get()->boot);
				EXPECT_EQ(gate.Get()->boot->before, sample.before);
				EXPECT_EQ(gate.Get()->boot->after, first.word);
			}
		}
	}

	TEST(PineEntry, FirstDispatchOnly)
	{
		Gate gate;
		constexpr Evidence second{0x110000, 0, 0x10203040, 53, false};
		ASSERT_TRUE(gate.Arm("host:second.elf", second.crc, false));
		EXPECT_FALSE(gate.Arm(elf, first.crc, false));
		gate.Bind("host:second.elf", second.crc, second.pc);
		ASSERT_FALSE(gate.AllowDispatch(second));
		EXPECT_TRUE(gate.AllowDispatch(second));
		EXPECT_FALSE(gate.Arm(elf, first.crc, false));
		ASSERT_NE(gate.Get(), nullptr);
		EXPECT_EQ(gate.Get()->pc, second.pc);
		EXPECT_EQ(gate.Get()->crc, second.crc);
		EXPECT_FALSE(gate.Get()->compiled);
	}

	TEST(PineEntry, WrongExecutableCannotBorrowEntryAddress)
	{
		for (bool different_name : {false, true})
		{
			Gate gate;
			ASSERT_TRUE(gate.Arm(elf, first.crc, false));
			gate.Bind(different_name ? "host:other.elf" : elf, different_name ? first.crc : first.crc + 1, first.pc);
			EXPECT_FALSE(gate.AllowDispatch(first));
			EXPECT_EQ(gate.Get(), nullptr);
		}
	}

	TEST(PineEntry, LaterVisitCannotRepairMissedFirstDispatch)
	{
		for (bool wrong_pc : {false, true})
		{
			Gate gate;
			ASSERT_TRUE(gate.Arm(elf, first.crc, false));
			gate.Bind(elf, first.crc, first.pc);
			Evidence other = first;
			if (wrong_pc)
				other.pc += 4;
			else
				other.crc++;
			EXPECT_FALSE(gate.AllowDispatch(other));
			gate.Bind(elf, first.crc, first.pc);
			EXPECT_FALSE(gate.AllowDispatch(first));
			EXPECT_EQ(gate.Get(), nullptr);
		}
	}

	TEST(PineEntry, InvalidEntryIsRejected)
	{
		for (u32 address : {0u, first.pc + 2, 0x10000000u, 0xffffffffu})
		{
			Gate gate;
			ASSERT_TRUE(gate.Arm(elf, first.crc, false));
			gate.Bind(elf, first.crc, address);
			Evidence invalid = first;
			invalid.pc = address;
			EXPECT_FALSE(gate.AllowDispatch(invalid));
			EXPECT_EQ(gate.Get(), nullptr);
		}
	}
} // namespace
