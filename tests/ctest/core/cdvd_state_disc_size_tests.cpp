// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "CDVD/CDVD.h"
#include "CDVD/CDVDcommon.h"
#include "Common.h"
#include "SaveState.h"

#include <gtest/gtest.h>

#include <cstring>

namespace
{
	constexpr u32 STATE_DISC_SECTORS = 2067968;
	constexpr u32 MOUNTED_DISC_SECTORS = 2294320;

	s32 MountedGetTD(u8, cdvdTD* td)
	{
		td->lsn = MOUNTED_DISC_SECTORS;
		return 0;
	}

	// Saves and loads only the drive's part of a save state.
	class DriveState final : public SaveStateBase
	{
	public:
		DriveState(VmStateBuffer& buffer, bool saving)
			: SaveStateBase(buffer)
			, m_buffer(buffer)
			, m_saving(saving)
		{
		}

		bool IsSaving() const override { return m_saving; }

		void FreezeMem(void* data, int size) override
		{
			if (m_saving)
				m_buffer.resize(m_pos + size);
			if (m_saving)
				std::memcpy(&m_buffer[m_pos], data, size);
			else
				std::memcpy(data, &m_buffer[m_pos], size);
			m_pos += size;
		}

		bool Drive() { return cdvdFreeze(); }

	private:
		VmStateBuffer& m_buffer;
		size_t m_pos = 0;
		bool m_saving;
	};

	class CdvdStateDiscSize : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			m_saved_api = CDVD;
			m_saved_drive = cdvd;
			cdvd = {};
			cdvd.DiscType = CDVD_TYPE_PS2DVD;
			cdvd.CurrentSector = 1234;
			cdvd.MaxSector = STATE_DISC_SECTORS;
			ASSERT_TRUE(DriveState(m_buffer, true).Drive());
			cdvd = {};
		}

		void TearDown() override
		{
			cdvd = m_saved_drive;
			CDVD = m_saved_api;
		}

		SaveStateBase::VmStateBuffer m_buffer;

	private:
		const CDVD_API* m_saved_api = nullptr;
		cdvdStruct m_saved_drive;
	};
} // namespace

// The state was made with a smaller image of the game. The drive has to report the end of the
// disc that is in it now, or it refuses every read past the smaller image's end.
TEST_F(CdvdStateDiscSize, LoadTakesTheMountedDiscsSize)
{
	CDVD_API api = CDVDapi_NoDisc;
	api.getTD = MountedGetTD;
	CDVD = &api;

	ASSERT_TRUE(DriveState(m_buffer, false).Drive());
	EXPECT_EQ(cdvd.CurrentSector, 1234u);
	EXPECT_EQ(cdvd.MaxSector, MOUNTED_DISC_SECTORS);
}

// With the tray empty there is no size to take, so the state's own stays.
TEST_F(CdvdStateDiscSize, LoadWithNoDiscKeepsTheStatesSize)
{
	CDVD = &CDVDapi_NoDisc;

	ASSERT_TRUE(DriveState(m_buffer, false).Drive());
	EXPECT_EQ(cdvd.MaxSector, STATE_DISC_SECTORS);
}
