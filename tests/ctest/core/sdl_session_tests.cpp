// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the SDL frontend decides about a start, a stop and its settings.

#include <gtest/gtest.h>

#include "pcsx2-sdl/Session.h"

#include "CDVD/CDVDcommon.h"
#include "Config.h"
#include "VMManager.h"

#include "common/MemorySettingsInterface.h"

#include <string>

using SDLFrontend::StartMode;

TEST(SDLSession, ADiscOrTheBiosOnTheCommandLineBoots)
{
	VMBootParameters disc;
	disc.filename = "game.chd";
	EXPECT_EQ(SDLFrontend::ChooseStart(disc, true), StartMode::Boot);
	EXPECT_EQ(SDLFrontend::ChooseStart(disc, false), StartMode::Boot);

	VMBootParameters bios;
	bios.source_type = CDVD_SourceType::NoDisc;
	EXPECT_EQ(SDLFrontend::ChooseStart(bios, true), StartMode::Boot);
}

TEST(SDLSession, NothingToBootOpensBigPictureUnlessItIsOff)
{
	EXPECT_EQ(SDLFrontend::ChooseStart(VMBootParameters(), true), StartMode::BigPicture);
	EXPECT_EQ(SDLFrontend::ChooseStart(VMBootParameters(), false), StartMode::Nothing);
}

// Big Picture's "Exit And Save State", with EmuCore/SaveStateOnShutdown off as it is by default.
TEST(SDLSession, AStopThatAsksForAStateSavesOne)
{
	SDLFrontend::StopRequest stop;
	stop.Ask(true);
	EXPECT_TRUE(stop.Take(false));
}

// "Exit Without Saving", or a game that turns the console off.
TEST(SDLSession, AStopThatAsksForNoStateSavesNoneEvenWithTheSettingOn)
{
	SDLFrontend::StopRequest stop;
	stop.Ask(false);
	EXPECT_FALSE(stop.Take(true));
}

// SIGTERM, which is how a firmware closes the emulator, and the Quit Application hotkey.
TEST(SDLSession, QuittingTheProgramFollowsTheSetting)
{
	SDLFrontend::StopRequest stop;
	EXPECT_TRUE(stop.Take(true));
	EXPECT_FALSE(stop.Take(false));
}

TEST(SDLSession, TheFirstAnswerCountsAndLastsForOneStop)
{
	SDLFrontend::StopRequest stop;
	stop.Ask(true);
	stop.Ask(false);
	EXPECT_TRUE(stop.Take(false));
	EXPECT_FALSE(stop.Take(false));

	stop.Ask(false);
	EXPECT_FALSE(stop.Take(true));
	EXPECT_TRUE(stop.Take(true));
}
