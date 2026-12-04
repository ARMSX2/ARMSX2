// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// When the EE thread has to tell the VU1 thread about work in its ring.
//
// The VU1 thread sleeps (or spins) once its ring is empty and only looks again
// when notified. WaitVU waits for the ring to drain, and takes a sleeping VU1
// thread as proof that it has drained. So whatever the EE thread has written
// must have been notified by the time WaitVU looks, or WaitVU returns with the
// work still queued and the caller reads VU1 memory from before it.

#include "harness/RecompilerTestEnvironment.h"

#include "MTVU.h"
#include "VUmicro.h"

#include <chrono>
#include <cstring>
#include <memory>
#include <thread>
#include <gtest/gtest.h>

namespace {

class MtvuNotify : public ::testing::Test
{
protected:
	static constexpr u32 kAddr = 0x1230;

	void SetUp() override
	{
		ASSERT_TRUE(recompiler_tests::RecompilerTestEnvironment::IsReady());
		ASSERT_TRUE(vu1Thread.IsOpen());
		vu1Thread.WaitVU();
		m_mem = std::make_unique<u8[]>(0x4000);
		std::memcpy(m_mem.get(), VU1.Mem, 0x4000);
	}

	void TearDown() override
	{
		vu1Thread.WaitVU();
		std::memcpy(VU1.Mem, m_mem.get(), 0x4000);
	}

	// Lets the VU1 thread run out its spin and go to sleep on an empty ring.
	static void LetVuThreadSleep()
	{
		vu1Thread.WaitVU();
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}

	static u32 ReadMem() { return *reinterpret_cast<const u32*>(&VU1.Mem[kAddr]); }

	std::unique_ptr<u8[]> m_mem;
};

// A data write to an idle VU1 thread, then WaitVU: the data is in VU1 memory
// when WaitVU returns.
TEST_F(MtvuNotify, WaitVuSeesDataWrittenToAnIdleVuThread)
{
	for (u32 round = 0; round < 16; round++)
	{
		*reinterpret_cast<u32*>(&VU1.Mem[kAddr]) = 0;
		LetVuThreadSleep();
		const u32 value = 0xC0DE0000u | round;
		vu1Thread.WriteDataMem(kAddr, &value, sizeof(value));
		vu1Thread.WaitVU();
		ASSERT_TRUE(vu1Thread.IsDone()) << "round " << round << ": WaitVU returned with work still in the ring";
		ASSERT_EQ(ReadMem(), value) << "round " << round;
	}
}

// A data write alone leaves an idle VU1 thread asleep: data items are
// notified with the next program launch, wait or event test, not one by one.
TEST_F(MtvuNotify, DataWriteAloneDoesNotWakeAnIdleVuThread)
{
	*reinterpret_cast<u32*>(&VU1.Mem[kAddr]) = 0;
	LetVuThreadSleep();
	const u32 value = 0x5EEDBEEFu;
	vu1Thread.WriteDataMem(kAddr, &value, sizeof(value));
	std::this_thread::sleep_for(std::chrono::milliseconds(2));
	EXPECT_FALSE(vu1Thread.IsDone()) << "the VU1 thread was woken by a data write";
	vu1Thread.WaitVU();
	EXPECT_EQ(ReadMem(), value);
}

// FlushKick wakes an idle VU1 thread for work written before it, without a
// wait on the EE side.
TEST_F(MtvuNotify, FlushKickWakesAnIdleVuThread)
{
	*reinterpret_cast<u32*>(&VU1.Mem[kAddr]) = 0;
	LetVuThreadSleep();
	const u32 value = 0x600DF00Du;
	vu1Thread.WriteDataMem(kAddr, &value, sizeof(value));
	vu1Thread.FlushKick();
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	while (!vu1Thread.IsDone() && std::chrono::steady_clock::now() < deadline)
		std::this_thread::yield();
	ASSERT_TRUE(vu1Thread.IsDone()) << "the VU1 thread did not drain its ring after FlushKick";
	vu1Thread.WaitVU();
	EXPECT_EQ(ReadMem(), value);
}

} // namespace
