// SPDX-FileCopyrightText: 2026 yaps2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "CDVD/CDVDcommon.h"
#include "Counters.h"
#include "DEV9/DEV9.h"
#include "IopCounters.h"
#include "Host.h"
#include "Memory.h"
#include "R3000A.h"
#include "R5900.h"
#include "SaveState.h"
#include "SaveStateLegacy.h"
#include "SPU2/spu2.h"
#include "USB/USB.h"
#include "VMManager.h"

#include "common/Error.h"
#include "common/MemorySettingsInterface.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

// The legacy save state formats count cycles in 32 bits, which wrap roughly
// every 14.6 seconds of emulated time; today's counters are 64-bit. Widening
// has to preserve the signed distance to the domain's own cycle counter, since
// that distance — not the absolute value — is what schedules events.

TEST(SaveStateLegacyWidenCycle, ValueAtTheBaseLandsOnTheNewBase)
{
	EXPECT_EQ(SaveStateLegacy::WidenCycle(0x1000, 0x1000, 0x1000), 0x1000u);
	EXPECT_EQ(SaveStateLegacy::WidenCycle(0x1000, 0x1000, 0x1'0000'0000ull), 0x1'0000'0000ull);
}

TEST(SaveStateLegacyWidenCycle, PreservesDistanceToTheBase)
{
	// Ahead of the base (an event scheduled in the future).
	EXPECT_EQ(SaveStateLegacy::WidenCycle(0x1064, 0x1000, 0x5000), 0x5064u);
	// Behind the base (an event whose deadline has passed).
	EXPECT_EQ(SaveStateLegacy::WidenCycle(0x0F9C, 0x1000, 0x5000), 0x4F9Cu);
}

TEST(SaveStateLegacyWidenCycle, SurvivesAWrapAheadOfTheBase)
{
	// The base is just short of the 32-bit wrap and the event is just past it,
	// so the raw values are 4 billion apart while the real distance is 200.
	// Zero-extension would schedule the event an eternity away.
	constexpr u32 base = 0xFFFF'FF9Cu;
	constexpr u32 value = 0x0000'0064u; // base + 200, wrapped
	EXPECT_EQ(SaveStateLegacy::WidenCycle(value, base, 0x1'0000'0000ull), 0x1'0000'00C8ull);
}

TEST(SaveStateLegacyWidenCycle, SurvivesAWrapBehindTheBase)
{
	// Mirror image: the base has wrapped past zero and the event has not, so
	// the event is 200 cycles in the past.
	constexpr u32 base = 0x0000'0064u;
	constexpr u32 value = 0xFFFF'FF9Cu; // base - 200, wrapped
	EXPECT_EQ(SaveStateLegacy::WidenCycle(value, base, 0x1'0000'0064ull), 0xFFFF'FF9Cull);
}

TEST(SaveStateLegacyWidenCycle, IsUsableAtCompileTime)
{
	// The mappers widen in bulk, so this has to fold rather than call.
	static_assert(SaveStateLegacy::WidenCycle(0x1064, 0x1000, 0x5000) == 0x5064u);
	static_assert(SaveStateLegacy::WidenCycle(0x64, 0xFFFF'FF9Cu, 0x1'0000'0000ull) == 0x1'0000'00C8ull);
	SUCCEED();
}

TEST(SaveStateLegacyVersion, AcceptsOnlyTheTwoFormatsSeenInTheWild)
{
	// 0x9A2C is the AetherSX2 v1.5-era format, 0x9A34 NetherSX2 v2.1's.
	EXPECT_TRUE(SaveStateLegacy::IsSupportedVersion(0x9A2C0000));
	EXPECT_TRUE(SaveStateLegacy::IsSupportedVersion(0x9A340000));

	// Minor revisions within an accepted major share its blob layout.
	EXPECT_TRUE(SaveStateLegacy::IsSupportedVersion(0x9A2C0001));

	// Neighbouring majors are different layouts we have never seen a file of,
	// and the current major goes through the normal reader.
	EXPECT_FALSE(SaveStateLegacy::IsSupportedVersion(0x9A2B0000));
	EXPECT_FALSE(SaveStateLegacy::IsSupportedVersion(0x9A350000));
	EXPECT_FALSE(SaveStateLegacy::IsSupportedVersion(0x9A590000));
	EXPECT_FALSE(SaveStateLegacy::IsSupportedVersion(0));
}

#if defined(__linux__) && GTEST_HAS_DEATH_TEST && defined(PCSX2_RECOMPILER_TESTS)
// A state picked in the library loads about a second into the boot, before the game's program has started. The game
// has to count as started from then on: its fixes, patches and achievements all wait for that. In a child process,
// because it changes which game the VM is running.
static int CheckProgramOfALegacyState()
{
	constexpr u32 crc = 0x2F123FD8;
	static MemorySettingsInterface settings;
	if (!Host::Internal::GetBaseSettingsLayer())
		Host::Internal::SetBaseSettingsLayer(&settings);
	// Where a state given at boot is loaded. A running machine would need a GS thread here.
	VMManager::Internal::SetStateForTests(VMState::Initializing);

	// Made in the BIOS: no program was running.
	VMManager::Internal::RestoreProgramFromLegacyState(0);
	if (VMManager::Internal::HasBootedELF())
		return 1;

	VMManager::Internal::RestoreProgramFromLegacyState(crc);
	if (!VMManager::Internal::HasBootedELF())
		return 2;
	return VMManager::GetCurrentCRC() == crc ? 0 : 3;
}

TEST(SaveStateLegacyProgram, AStateLoadedBeforeTheGameStartsMakesItCountAsStarted)
{
	EXPECT_EXIT(std::_Exit(CheckProgramOfALegacyState()), ::testing::ExitedWithCode(0), "");
}
#endif

namespace
{
	// The internal-structures blob of a 0x9A34 state, from the block after the BIOS one, with every
	// field zero except the ones a test sets.
	class LegacyBlob
	{
	public:
		LegacyBlob()
		{
			m_cpu = Block("cpuRegs", 4648);
			Block("Cycles", 24);
			m_rcnt = Block("EE-Subsystems", 193);
			Untagged(8196); // GS
			Block("vuMicroRegs", 2976);
			Untagged(320); // microVU
			Block("VIF0dma", 152);
			Block("VIF1dma", 152);
			Block("SIFdma", 1160);
			Block("IPU", 3436);
			Block("IPUdma", 4);
			Block("Gif Unit", 22 + 3 * 124);
			Block("GIFdma", 288);
			Block("SPRdma", 6);
			Block("MTVU", 40);
			Block("IOP-Subsystems", 256);
			m_iop_counters = Block("iopCounters", 330);
			Block("sio0", 32);
			Block("sio2", 176 + 2 * 4 + 64);
			Block("cdrom", 39352);
			Block("cdvd", 65764);
			Block("deci2", 264);
			Block("InputRecording", 4);
		}

		void SetEECycle(u32 value) { Put(m_cpu + 960, value); }
		void SetIOPCycle(u32 value)
		{
			m_iop_cycle = value;
			Put(m_cpu + 1008 + 528, value);
		}
		u32 IOPCycle() const { return m_iop_cycle; }

		void SetEECounter(int index, u32 rate, u32 baseline)
		{
			Put(m_rcnt + 28 * index + 16, rate);
			Put(m_rcnt + 28 * index + 24, baseline);
		}

		void SetIOPCounter(int index, u32 rate, u32 baseline)
		{
			Put(m_iop_counters + 40 * index + 20, rate);
			Put(m_iop_counters + 40 * index + 28, baseline);
		}

		const std::vector<u8>& Data() const { return m_data; }

	private:
		size_t Untagged(size_t size)
		{
			const size_t start = m_data.size();
			m_data.resize(start + size);
			return start;
		}

		size_t Block(const char* tag, size_t size)
		{
			const size_t start = Untagged(32);
			std::memcpy(&m_data[start], tag, std::strlen(tag));
			return Untagged(size);
		}

		void Put(size_t offset, u32 value) { std::memcpy(&m_data[offset], &value, sizeof(value)); }

		std::vector<u8> m_data;
		size_t m_cpu = 0;
		size_t m_rcnt = 0;
		size_t m_iop_counters = 0;
		u32 m_iop_cycle = 0;
	};

	// Loads the blob into the live emulator. This changes global state, so it runs in a child.
	void LoadInChild(const LegacyBlob& blob)
	{
		// The load ends the IOP counters with an update of the IOP's devices.
		if (!SysMemory::Allocate() || DEV9init() != 0 || !USBopen())
			std::_Exit(2);
		CDVD = &CDVDapi_NoDisc;
		lClocks = blob.IOPCycle(); // no sound owed

		memLoadingState state(blob.Data());
		state.SetVersion(0x9A340000);
		Error error;
		if (!state.FreezeInternalsLegacy(&error))
		{
			std::fprintf(stderr, "load failed: %s\n", error.GetDescription().c_str());
			std::_Exit(3);
		}
	}

	// How far the loaded time lies behind the loaded clock; negative when it lies ahead.
	long long Age(u64 clock, u64 time)
	{
		return static_cast<long long>(clock - time);
	}

	// A time more than half the 32-bit range old: its signed 32-bit distance from the clock is positive.
	constexpr u32 kOldAge = 0x9000'0000u;
	constexpr u32 kClock = 0x2000'0000u;

#define CHECK_IN_CHILD(condition, value) \
	do \
	{ \
		if (!(condition)) \
		{ \
			std::fprintf(stderr, "line %d: %s (got %lld)\n", __LINE__, #condition, static_cast<long long>(value)); \
			std::_Exit(1); \
		} \
	} while (0)
} // namespace

TEST(SaveStateLegacyLoadDeathTest, AnOldEECounterBaselineIsNotInTheFuture)
{
	EXPECT_EXIT(
		{
			LegacyBlob blob;
			blob.SetEECycle(kClock);
			blob.SetEECounter(0, 2, kClock - 100);
			blob.SetEECounter(1, 2, kClock - kOldAge);
			LoadInChild(blob);

			CHECK_IN_CHILD(Age(cpuRegs.cycle, counters[0].startCycle) == 100, Age(cpuRegs.cycle, counters[0].startCycle));
			CHECK_IN_CHILD(Age(cpuRegs.cycle, counters[1].startCycle) >= 0, Age(cpuRegs.cycle, counters[1].startCycle));
			std::_Exit(0);
		},
		::testing::ExitedWithCode(0), "");
}

TEST(SaveStateLegacyLoadDeathTest, AnOldIOPCounterBaselineIsNotInTheFuture)
{
	EXPECT_EXIT(
		{
			LegacyBlob blob;
			blob.SetIOPCycle(kClock);
			blob.SetIOPCounter(4, 8, kClock - kOldAge);
			LoadInChild(blob);

			CHECK_IN_CHILD(Age(psxRegs.cycle, psxCounters[4].startCycle) >= 0, Age(psxRegs.cycle, psxCounters[4].startCycle));
			std::_Exit(0);
		},
		::testing::ExitedWithCode(0), "");
}
