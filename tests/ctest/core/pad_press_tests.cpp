// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Every button press reaches at least one of the guest's reads of the pad (SIO/Pad/PadButtons.h), however the
// host's events and the guest's reads fall in time.

#include "Common.h"
#include "R3000A.h"
#include "Recording/PadData.h"
#include "SIO/Pad/Pad.h"
#include "SIO/Pad/PadDualshock2.h"
#include "SIO/Pad/PadGuitar.h"
#include "SIO/Pad/PadJogcon.h"
#include "SIO/Pad/PadNegcon.h"
#include "SIO/Pad/PadPopn.h"
#include "SIO/Pad/PadScript.h"
#include "SPU2/spu2.h"
#include "VMManager.h"
#include "common/FileSystem.h"
#include "common/MemorySettingsInterface.h"

#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <unistd.h>

namespace
{
	using DS2 = PadDualshock2::Inputs;

	constexpr u32 kCrossBit = 6; // of the two button bytes
	constexpr int kCrossPressure = 15; // index into the answer, for a DualShock 2
	constexpr int kR2Pressure = 20;
	constexpr u32 kR2Bit = 1;

	using Answer = std::array<u8, 21>;

	void SendBytes(PadBase& pad, Answer& answer, size_t from, size_t to)
	{
		for (size_t i = from; i < to; i++)
			answer[i] = pad.SendCommandByte(i == 1 ? 0x42 : 0x00);
	}

	// One poll of the pad, as SIO2 sends it. The address byte does not reach the pad, so answer[0] stays 0.
	Answer Read(PadBase& pad, size_t length = std::tuple_size_v<Answer>)
	{
		Answer answer = {};
		pad.SoftReset();
		SendBytes(pad, answer, 1, length);
		return answer;
	}

	bool Down(const Answer& answer, u32 bit)
	{
		const u32 buttons = (answer[3] << 8) | answer[4];
		return !((buttons >> bit) & 1);
	}

	void Tap(PadBase& pad, u32 input)
	{
		pad.Set(input, 1.0f);
		pad.Set(input, 0.0f);
	}

	// The pad looks at the IOP's clock to tell whether the guest is polling.
	class PadPress : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			m_saved_cycle = psxRegs.cycle;
			psxRegs.cycle = 0;
		}
		void TearDown() override { psxRegs.cycle = m_saved_cycle; }

	private:
		u64 m_saved_cycle = 0;
	};
} // namespace

TEST_F(PadPress, APressAndReleaseBetweenTwoReadsReachOneRead)
{
	PadDualshock2 pad(0, 0);
	EXPECT_FALSE(Down(Read(pad), kCrossBit));
	Tap(pad, DS2::PAD_CROSS);

	const Answer tapped = Read(pad);
	EXPECT_TRUE(Down(tapped, kCrossBit));
	EXPECT_EQ(tapped[kCrossPressure], 255);

	const Answer after = Read(pad);
	EXPECT_FALSE(Down(after, kCrossBit));
	EXPECT_EQ(after[kCrossPressure], 0);
}

TEST_F(PadPress, EveryPadTypeKeepsATap)
{
	const auto check = [](PadBase& pad, u32 input, u32 bit, const char* name) {
		EXPECT_FALSE(Down(Read(pad, 5), bit)) << name;
		Tap(pad, input);
		EXPECT_TRUE(Down(Read(pad, 5), bit)) << name;
		EXPECT_FALSE(Down(Read(pad, 5), bit)) << name;
	};
	PadGuitar guitar(0, 0);
	check(guitar, PadGuitar::Inputs::GREEN, 1, "guitar");
	PadPopn popn(0, 0);
	check(popn, PadPopn::Inputs::PAD_START, 11, "popn");
	PadNegcon negcon(0, 0);
	check(negcon, PadNegcon::Inputs::PAD_START, 11, "negcon");
	PadJogcon jogcon(0, 0);
	check(jogcon, PadJogcon::Inputs::PAD_START, 11, "jogcon");
}

TEST_F(PadPress, APressIsInTheNextReadAndEndsWithTheReleaseOnceRead)
{
	PadDualshock2 pad(0, 0);
	pad.Set(DS2::PAD_CROSS, 1.0f);
	for (int i = 0; i < 3; i++)
		EXPECT_TRUE(Down(Read(pad), kCrossBit)) << "read " << i;
	pad.Set(DS2::PAD_CROSS, 0.0f);
	for (int i = 0; i < 3; i++)
		EXPECT_FALSE(Down(Read(pad), kCrossBit)) << "read " << i;
}

TEST_F(PadPress, TwoTapsWithAReadBetweenThemStayTwo)
{
	PadDualshock2 pad(0, 0);
	Tap(pad, DS2::PAD_CROSS);
	EXPECT_TRUE(Down(Read(pad), kCrossBit));
	Tap(pad, DS2::PAD_CROSS);
	EXPECT_FALSE(Down(Read(pad), kCrossBit)) << "the first tap's release";
	EXPECT_TRUE(Down(Read(pad), kCrossBit)) << "the second tap";
	EXPECT_FALSE(Down(Read(pad), kCrossBit));
	EXPECT_FALSE(Down(Read(pad), kCrossBit));
}

TEST_F(PadPress, AReleaseBetweenTwoReadsIsSeenBeforeThePressAfterIt)
{
	PadDualshock2 pad(0, 0);
	pad.Set(DS2::PAD_CROSS, 1.0f);
	EXPECT_TRUE(Down(Read(pad), kCrossBit));
	pad.Set(DS2::PAD_CROSS, 0.0f);
	pad.Set(DS2::PAD_CROSS, 1.0f);
	EXPECT_FALSE(Down(Read(pad), kCrossBit));
	EXPECT_TRUE(Down(Read(pad), kCrossBit));
	EXPECT_TRUE(Down(Read(pad), kCrossBit));
	pad.Set(DS2::PAD_CROSS, 0.0f);
	EXPECT_FALSE(Down(Read(pad), kCrossBit));
}

TEST_F(PadPress, TapsTheGuestDidNotReadBetweenAreOneTap)
{
	PadDualshock2 pad(0, 0);
	for (int i = 0; i < 5; i++)
		Tap(pad, DS2::PAD_CROSS);
	EXPECT_TRUE(Down(Read(pad), kCrossBit));
	for (int i = 0; i < 4; i++)
		EXPECT_FALSE(Down(Read(pad), kCrossBit)) << "read " << i;
}

// Frontends that sample the host's pad send the state again every time, pressed or not.
TEST_F(PadPress, AHeldButtonSentAgainIsNotANewPress)
{
	PadDualshock2 pad(0, 0);
	for (int i = 0; i < 4; i++)
	{
		pad.Set(DS2::PAD_CROSS, 1.0f);
		pad.Set(DS2::PAD_R2, 0.5f);
		const Answer answer = Read(pad);
		EXPECT_TRUE(Down(answer, kCrossBit)) << "read " << i;
		EXPECT_TRUE(Down(answer, kR2Bit)) << "read " << i;
		EXPECT_EQ(answer[kR2Pressure], 127) << "read " << i;
	}
}

// The last value before a trigger is let go is near zero; the read shows how far the pull went. A pull the guest
// has read follows the trigger.
TEST_F(PadPress, ATriggerPullBetweenTwoReadsKeepsItsStrongestPressure)
{
	PadDualshock2 pad(0, 0);
	for (const float value : {0.2f, 1.0f, 0.1f, 0.0f})
		pad.Set(DS2::PAD_R2, value);
	const Answer pulled = Read(pad);
	EXPECT_TRUE(Down(pulled, kR2Bit));
	EXPECT_EQ(pulled[kR2Pressure], 255);
	EXPECT_EQ(Read(pad)[kR2Pressure], 0);

	pad.Set(DS2::PAD_R2, 1.0f);
	EXPECT_EQ(Read(pad)[kR2Pressure], 255);
	pad.Set(DS2::PAD_R2, 0.2f);
	EXPECT_EQ(Read(pad)[kR2Pressure], 51);
}

// The button bytes come before the pressure bytes. A release between the two must not turn the press into one
// with no pressure.
TEST_F(PadPress, AReleaseInTheMiddleOfAReadWaitsForTheNext)
{
	PadDualshock2 pad(0, 0);
	pad.Set(DS2::PAD_CROSS, 1.0f);
	pad.SoftReset();
	Answer answer = {};
	SendBytes(pad, answer, 1, 5);
	pad.Set(DS2::PAD_CROSS, 0.0f);
	SendBytes(pad, answer, 5, answer.size());
	EXPECT_TRUE(Down(answer, kCrossBit));
	EXPECT_EQ(answer[kCrossPressure], 255);
	EXPECT_FALSE(Down(Read(pad), kCrossBit));
}

TEST_F(PadPress, SticksShowWhereTheyAreNow)
{
	PadDualshock2 pad(0, 0);
	const Answer rest = Read(pad);
	Tap(pad, DS2::PAD_L_RIGHT);
	Tap(pad, DS2::PAD_R_UP);
	const Answer back = Read(pad);
	for (int i = 5; i <= 8; i++)
		EXPECT_EQ(back[i], rest[i]) << "byte " << i;
}

// The host's thread and the IOP thread at once: every tap is one press to the guest, with its pressure.
TEST_F(PadPress, TapsFromAnotherThreadAreEachReadOnce)
{
	constexpr u32 kTaps = 5000;
	PadDualshock2 pad(0, 0);
	std::atomic<u32> reads{0};
	std::atomic<bool> done{false};
	std::thread host([&] {
		const auto wait_reads = [&](u32 count) {
			const u32 from = reads.load();
			while (reads.load() - from < count)
				std::this_thread::yield();
		};
		for (u32 i = 0; i < kTaps; i++)
		{
			Tap(pad, DS2::PAD_CROSS);
			// The read in progress may have passed its buttons already; then one read shows the tap and one its end.
			wait_reads(3);
		}
		done.store(true);
	});

	u32 presses = 0, weak = 0;
	bool was_down = false;
	while (!done.load())
	{
		const Answer answer = Read(pad);
		reads.fetch_add(1);
		const bool down = Down(answer, kCrossBit);
		presses += down && !was_down;
		weak += down && answer[kCrossPressure] != 255;
		was_down = down;
	}
	host.join();
	EXPECT_EQ(presses, kTaps);
	EXPECT_EQ(weak, 0u);
}

TEST_F(PadPress, ATapUnderAHeldPadIsNotSeenAfterTheRelease)
{
	PadDualshock2 pad(0, 0);
	const PadScript::PadFrame nothing;
	pad.SetHeldInput(&nothing);
	Tap(pad, DS2::PAD_CROSS);
	EXPECT_FALSE(Down(Read(pad), kCrossBit));
	pad.SetHeldInput(nullptr);
	EXPECT_FALSE(Down(Read(pad), kCrossBit));
}

namespace
{
	class PadPressRuntime : public PadPress
	{
	protected:
		void SetUp() override
		{
			PadPress::SetUp();
			MemorySettingsInterface si;
			Pad::LoadConfig(si);
			pad = Pad::GetPad(0);
			ASSERT_NE(pad, nullptr);
			dir = std::filesystem::temp_directory_path() / ("pad_press_tests_" + std::to_string(::getpid()));
			std::filesystem::create_directories(dir);
		}

		void TearDown() override
		{
			PadScript::OnShutdown();
			Pad::Shutdown();
			std::error_code ec;
			std::filesystem::remove_all(dir, ec);
			PadPress::TearDown();
		}

		PadBase* pad = nullptr;
		std::filesystem::path dir;
	};
} // namespace

// A recording writes what the guest reads, a tap between two vsyncs included, and plays it back the same.
TEST_F(PadPressRuntime, ARecordingHasTheTap)
{
	const std::string path = (dir / "rec.txt").string();
	std::string error;
	ASSERT_TRUE(PadScript::StartRecording(path, 0, true, &error)) << error;
	PadScript::OnStateLoaded();

	constexpr u32 kFrames = 8;
	std::vector<bool> seen;
	for (u32 frame = 0; frame < kFrames; frame++)
	{
		if (frame == 2 || frame == 3 || frame == 6)
			Tap(*pad, DS2::PAD_CROSS);
		PadScript::OnVsync();
		seen.push_back(Down(Read(*pad), kCrossBit));
	}
	const std::string reply = PadScript::StopRecording();
	ASSERT_NE(reply.find("\"ok\":true"), std::string::npos) << reply;
	EXPECT_EQ(seen, (std::vector<bool>{false, false, true, false, true, false, true, false}));

	const std::optional<std::string> text = FileSystem::ReadFileToString(path.c_str());
	ASSERT_TRUE(text.has_value());
	std::vector<PadScript::Event> events;
	ASSERT_TRUE(PadScript::ParseScript(*text, &events, &error)) << error;
	PadScript::StartScript(std::move(events), true);
	PadScript::OnStateLoaded();
	for (u32 frame = 0; frame < kFrames; frame++)
	{
		PadScript::OnVsync();
		EXPECT_EQ(Down(Read(*pad), kCrossBit), seen[frame]) << "frame " << frame;
	}
}

// VMManager calls this when the VM resumes: a tap made in the pause is dropped, a button still held is not.
TEST_F(PadPressRuntime, ForgettingDropsTapsAndKeepsWhatIsHeld)
{
	Read(*pad);
	Tap(*pad, DS2::PAD_CROSS);
	pad->Set(DS2::PAD_R2, 1.0f);
	Pad::ForgetUnreadPresses();
	const Answer answer = Read(*pad);
	EXPECT_FALSE(Down(answer, kCrossBit));
	EXPECT_TRUE(Down(answer, kR2Bit));
	EXPECT_EQ(answer[kR2Pressure], 255);
}

// Whether the guest sees a button that was tapped during a pause. For a process of its own, which it leaves with a VM.
static bool SeesATapDuringAPause(PadBase& pad, bool keep_taps)
{
	// A resume starts the sound. This makes the output without the sound processor.
	EmuConfig.SPU2.Backend = AudioBackend::Null;
	Pcsx2Config other = EmuConfig;
	other.SPU2.DriverName = "other";
	SPU2::CheckForConfigChanges(other);

	Read(pad);
	VMManager::Internal::SetStateForTests(VMState::Paused);
	Tap(pad, DS2::PAD_CROSS);
	VMManager::SetPaused(false, keep_taps);
	return Down(Read(pad), kCrossBit) && !Down(Read(pad), kCrossBit) && VMManager::GetState() == VMState::Running;
}

// A pause has a menu, and a tap there is not for the game. While the game stands still for an autosave the player goes
// on playing, and it is.
TEST_F(PadPressRuntime, ATapDuringAPauseReachesTheGameOnlyIfItIsKept)
{
	EXPECT_EXIT(std::_Exit(SeesATapDuringAPause(*pad, true) ? 1 : 0), ::testing::ExitedWithCode(1), "");
	EXPECT_EXIT(std::_Exit(SeesATapDuringAPause(*pad, false) ? 1 : 0), ::testing::ExitedWithCode(0), "");
}

// A tap waits for a guest that reads every few vblanks, and not for one that has stopped reading.
TEST_F(PadPress, ATapWhileTheGuestDoesNotPollIsDropped)
{
	const u64 vblank = PSXCLK / 60;
	PadDualshock2 pad(0, 0);
	Read(pad);
	Tap(pad, DS2::PAD_CROSS);
	psxRegs.cycle += 4 * vblank;
	EXPECT_TRUE(Down(Read(pad), kCrossBit));

	Tap(pad, DS2::PAD_CROSS);
	pad.Set(DS2::PAD_R2, 1.0f);
	psxRegs.cycle += 60 * vblank;
	const Answer answer = Read(pad);
	EXPECT_FALSE(Down(answer, kCrossBit));
	EXPECT_TRUE(Down(answer, kR2Bit)) << "still held";
}

// An input recording's frames are read as they are in the file, however the reads fall between them.
TEST_F(PadPressRuntime, AnInputRecordingsFramesAreReadAsTheyAre)
{
	const auto frame = [](bool cross) {
		std::array<u8, 18> data = {0xff, 0xff, 127, 127, 127, 127};
		if (cross)
		{
			data[1] = static_cast<u8>(~(1u << kCrossBit));
			data[12] = 90;
		}
		PadData(0, 0, data).OverrideActualController();
		Pad::ForgetUnreadPresses(); // as InputRecording::handleControllerDataUpdate does
	};
	frame(true);
	EXPECT_EQ(Read(*pad)[kCrossPressure], 90);
	frame(false);
	frame(true);
	EXPECT_TRUE(Down(Read(*pad), kCrossBit)) << "no release the file does not show at this frame";
	frame(true);
	frame(false);
	EXPECT_FALSE(Down(Read(*pad), kCrossBit));
	frame(true);
	frame(false);
	EXPECT_FALSE(Down(Read(*pad), kCrossBit)) << "a press no read fell in stays unread, as it was when recorded";
}
