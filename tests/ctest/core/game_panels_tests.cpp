// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the second screen's gauge readers share: which disc has a panel, and when nothing is read.

#include "GamePanels/GamePanels.h"
#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

TEST(GamePanels, IdentifiesADiscBySerialAndChecksumTogether)
{
	EXPECT_EQ(Identify("SLUS-20552", 0x248E6126), Game::ViceCity);
	EXPECT_EQ(Identify("SLUS-21050", 0xBEBF8793), Game::Burnout3);
	// Two revisions of one serial keep their data in different places.
	EXPECT_EQ(Identify("SLUS-20946", 0x399A49CA), Game::SanAndreas);
	EXPECT_EQ(Identify("SLUS-20946", 0x2C6BE434), Game::SanAndreas3);
	EXPECT_EQ(Identify("SLES-52541", 0xA1B3F232), Game::SanAndreasEurope);
	EXPECT_EQ(Identify("SLES-52541", 0xB440A8FE), Game::SanAndreasEurope2);
	EXPECT_EQ(Identify("SLES-52541", 0x399A49CA), Game::None);
	EXPECT_EQ(Identify("SLUS-21267", 0x270F8C03), Game::MostWanted);
	EXPECT_EQ(Identify("SLUS-21351", 0x0518D274), Game::MostWantedBlack);
	EXPECT_EQ(Identify("SLUS-21351", 0x270F8C03), Game::None);
	EXPECT_EQ(Identify("SLUS-21267", 0x0518D274), Game::None);
	EXPECT_EQ(Identify("SLUS-21267", 0x0518D275), Game::MostWantedBlack); // that program with the other serial
	EXPECT_EQ(Identify("SLUS-21351", 0x0518D275), Game::None);
	// The same game for two regions, and two programs for one of them.
	EXPECT_EQ(Identify("SLUS-20312", 0xBB3D833A), Game::FinalFantasyX);
	EXPECT_EQ(Identify("SLUS-20312", 0xF0800C1E), Game::FinalFantasyXEarlier);
	EXPECT_EQ(Identify("SLPS-25088", 0x658597E2), Game::FinalFantasyXInternational);
	EXPECT_EQ(Identify("SLUS-20312", 0x658597E2), Game::None);
	EXPECT_EQ(Identify("SLPS-25088", 0xBB3D833A), Game::None);
	EXPECT_EQ(Identify("SCUS-97481", 0x2F123FD8), Game::GodOfWar2);
	EXPECT_EQ(Identify("SCES-54206", 0x44A8A22A), Game::GodOfWar2Europe);
	EXPECT_EQ(Identify("SCES-54206", 0x2F123FD8), Game::None);
	EXPECT_EQ(Identify("SCUS-97399", 0xD6385328), Game::GodOfWar);
	EXPECT_EQ(Identify("SCES-53133", 0xFB0E6D72), Game::GodOfWarEurope);
	EXPECT_EQ(Identify("SCES-53133", 0xD6385328), Game::None);
	EXPECT_EQ(Identify("SLUS-21134", 0x013E349D), Game::ResidentEvil4);
	EXPECT_EQ(Identify("SLES-53702", 0x6BA2F6B9), Game::ResidentEvil4Europe);
	EXPECT_EQ(Identify("SLES-53702", 0x013E349D), Game::None);
	EXPECT_EQ(Identify("SLES-52725", 0x0197EBD0), Game::Underground2Europe);
	EXPECT_EQ(Identify("SLES-53557", 0x692CBA8E), Game::MostWantedEurope);
	EXPECT_EQ(Identify("SLES-53558", 0x1FA82CDF), Game::MostWantedEurope2);
	EXPECT_EQ(Identify("SLES-53559", 0xCA2A1B04), Game::MostWantedEurope);
	EXPECT_EQ(Identify("SLES-53857", 0x805C3B3A), Game::MostWantedEurope);
	EXPECT_EQ(Identify("SLES-51967", 0xFDA10318), Game::Underground);
	EXPECT_EQ(Identify("SLUS-21494", 0x52565480), Game::CarbonCollectors);
	EXPECT_EQ(Identify("SLES-54321", 0xECCEEC09), Game::CarbonEurope);
	EXPECT_EQ(Identify("SLES-54492", 0xC2909885), Game::CarbonEuropeCollectors);
	EXPECT_EQ(Identify("SLES-54324", 0x26DFEE66), Game::CarbonRussian);
	EXPECT_EQ(Identify("SLUS-21355", 0x60A42FF5), Game::MidnightClub3Remix);
	EXPECT_EQ(Identify("SLUS-21355", 0x10BF5792), Game::MidnightClub3Remix);
	EXPECT_EQ(Identify("SLES-53717", 0x208183AF), Game::MidnightClub3RemixEurope);

	EXPECT_EQ(Identify("SLUS-20552", 0x248E6127), Game::None);
	EXPECT_EQ(Identify("SLES-51061", 0x248E6126), Game::None);
	EXPECT_EQ(Identify("SLES-51061", 0x26954C46), Game::ViceCityEurope);
	EXPECT_EQ(Identify("SLUS-20552", 0x20B19E49), Game::ViceCityEarlier);
	EXPECT_EQ(Identify("SLUS-20062", 0x248E6126), Game::None);
	EXPECT_EQ(Identify("", 0), Game::None);
}

TEST(GamePanels, NothingIsReadWithoutAPanelOrInHardcoreMode)
{
	const Frame empty{};
	GuestMemory mem = GodOfWar2Playing();
	EXPECT_EQ(Sample(Game::None, mem.Bytes(), false), empty);
	EXPECT_EQ(Sample(static_cast<Game>(1000), mem.Bytes(), false), empty);
	// Not even which game it is, so the panel behaves as for any other game.
	EXPECT_EQ(Sample(Game::GodOfWar2, mem.Bytes(), true), empty);
}

TEST(GamePanels, ShortMemoryIsInvalid)
{
	const GuestMemory good = GodOfWar2Playing();
	ASSERT_EQ(good.Read(Game::GodOfWar2)[Valid], 1);
	for (const size_t size : {size_t(MEMORY_SIZE - 1), size_t(0x2d8748), size_t(0)})
	{
		GuestMemory mem = good;
		mem.Bytes().resize(size);
		ExpectInvalid(mem, Game::GodOfWar2, "short memory");
	}
}

TEST(GamePanels, EmptyMemoryIsInvalidForEveryGame)
{
	const GuestMemory mem;
	// Goes on to the games after Gran Turismo 4: a frame of any game that has a panel says which game it is.
	for (s32 id = 1; id <= static_cast<s32>(Game::GranTurismo4) || mem.Read(static_cast<Game>(id))[Id]; id++)
		ExpectInvalid(mem, static_cast<Game>(id), "cleared memory");
}
