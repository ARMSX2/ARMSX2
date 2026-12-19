// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "harness/RecompilerTestEnvironment.h"

#include "R3000A.h"
#include "Common.h"
#include "CDVD/Ps1CD.h"
#include "IopDma.h"
#include "IopHw.h"
#include "IopMem.h"
#include "SaveState.h"

#include <cstring>
#include <gtest/gtest.h>

namespace {

class Ps1CD : public ::testing::Test
{
protected:
	cdrStruct saved = cdr;

	void TearDown() override
	{
		cdr = saved;
	}

	static void Start(int mode)
	{
		cdr = {};
		cdr.Mode = mode;
		std::memset(cdr.Transfer, 0x55, sizeof(cdr.Transfer));
		cdr.Transfer[0] = 0x11;
		cdrWrite3(0x80);
	}
};

class CdState final : public SaveStateBase
{
public:
	CdState(VmStateBuffer& buffer, bool saving)
		: SaveStateBase(buffer)
		, m_saving(saving)
	{
	}

	using SaveStateBase::cdrFreeze;

	bool IsSaving() const override { return m_saving; }

	void FreezeMem(void* data, int size) override
	{
		PrepBlock(size);
		ASSERT_TRUE(IsOkay());
		if (IsSaving())
			std::memcpy(m_memory.data() + m_idx, data, size);
		else
			std::memcpy(data, m_memory.data() + m_idx, size);
		m_idx += size;
	}

private:
	bool m_saving;
};

TEST_F(Ps1CD, RestoreProgress)
{
	static_assert(sizeof(cdrStruct) == 39352);
	Start(0);
	ASSERT_EQ(cdrRead2(), 0x55);
	SaveStateBase::VmStateBuffer block;
	ASSERT_TRUE(CdState(block, true).cdrFreeze());
	ASSERT_EQ(block.size(), 32 + sizeof(cdrStruct));

	// New saves have enough information to resume even when the saved pointer is stale.
	u8* stale = nullptr;
	std::memcpy(block.data() + 32 + offsetof(cdrStruct, pTransfer), &stale, sizeof(stale));
	ASSERT_TRUE(CdState(block, false).cdrFreeze());
	EXPECT_EQ(cdr.pTransfer, cdr.Transfer + 13);

	// Older saves had zeroed padding after eCycle and only a process-local pointer.
	std::memset(block.data() + 32 + offsetof(cdrStruct, eCycle) + sizeof(cdr.eCycle), 0, 4087);
	ASSERT_TRUE(CdState(block, false).cdrFreeze());
	EXPECT_EQ(cdr.Readed, 0);
	for (int mode : {0, 0x10, 0x20, 0x30})
	{
		std::memcpy(block.data() + 32 + offsetof(cdrStruct, Mode), &mode, sizeof(mode));
		u8* local = cdr.Transfer + (mode == 0 ? 2059 : 2339);
		std::memcpy(block.data() + 32 + offsetof(cdrStruct, pTransfer), &local, sizeof(local));
		ASSERT_TRUE(CdState(block, false).cdrFreeze());
		ASSERT_EQ(cdr.pTransfer, local);
		EXPECT_EQ(cdrRead2(), 0x55);
		EXPECT_EQ(cdrRead2(), 0);
	}
}

TEST_F(Ps1CD, SectorLengths)
{
	for (int mode : {0, 0x10, 0x20, 0x30})
	{
		Start(mode);
		const int length = mode == 0 ? 2048 : mode == 0x10 ? 2328 : 2340;
		EXPECT_EQ(cdrRead2(), mode & 0x20 ? 0x11 : 0x55);
		for (int i = 1; i < length; i++)
			ASSERT_EQ(cdrRead2(), 0x55);
		EXPECT_EQ(cdrRead2(), 0);
	}
}

TEST_F(Ps1CD, DmaAfterByteReads)
{
	ASSERT_TRUE(recompiler_tests::RecompilerTestEnvironment::IsReady());
	Start(0);
	for (int i = 0; i < 2045; i++)
		ASSERT_EQ(cdrRead2(), 0x55);
	constexpr u32 address = 0x10000;
	u8* dest = iopPhysMem(address);
	u8 original[4];
	std::memcpy(original, dest, sizeof(original));
	std::memset(dest, 0, sizeof(original));
	const u32 icr = HW_DMA_ICR;
	const u32 chcr = HW_DMA3_CHCR;
	HW_DMA_ICR = 0;
	static u32 cleared;
	cleared = 0;
	R3000Acpu* saved_cpu = psxCpu;
	R3000Acpu cpu = *saved_cpu;
	cpu.Clear = [](u32, u32 words) { cleared = words; };
	psxCpu = &cpu;
	psxDma3(address, 1, 0x11000000);
	psxCpu = saved_cpu;
	EXPECT_EQ(cleared, 1u);
	EXPECT_EQ(dest[0], 0x55);
	EXPECT_EQ(dest[1], 0x55);
	EXPECT_EQ(dest[2], 0x55);
	EXPECT_EQ(dest[3], 0);
	EXPECT_EQ(cdrRead2(), 0);
	HW_DMA_ICR = icr;
	HW_DMA3_CHCR = chcr;
	std::memcpy(dest, original, sizeof(original));
}

} // namespace
