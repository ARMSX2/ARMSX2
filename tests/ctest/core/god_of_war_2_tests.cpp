// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// God of War II's panel.

#include "GamePanels/GamePanelArt.h"
#include "GamePanels/GamePanels.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

TEST(GamePanels, GodOfWar2)
{
	const GuestMemory good = GodOfWar2Playing();
	Frame f = good.Read(Game::GodOfWar2);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 75);
	EXPECT_EQ(f[Capacity], 120);
	EXPECT_EQ(f[Magic], 0);
	EXPECT_EQ(f[MagicCap], 100);
	EXPECT_EQ(f[Money], 12345);
	EXPECT_EQ(f[Eyes], 10);
	EXPECT_EQ(f[Feathers], 200);
	EXPECT_EQ(f[Rage], 55);

	GuestMemory locked = good;
	locked.Put<u32>(0x335834, 0);
	f = locked.Read(Game::GodOfWar2);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Rage], -1);

	const Game game = Game::GodOfWar2;
	ExpectRejected<u32>(good, game, 0x2d85e4, 0, "no player");
	ExpectRejected<u32>(good, game, 0x2d8734, 3, "bad second pointer");
	ExpectRejected(good, game, PLAYER - 0x388, 0.0f, "dead");
	ExpectRejected(good, game, 0x2d874c, 0.0f, "no capacity");
	ExpectRejected(good, game, 0x2d874c, 10001.0f, "capacity too high");
	ExpectRejected(good, game, 0x2d8748, 121.0f, "more health than fits");
	ExpectRejected(good, game, 0x2d8748, NOT_A_NUMBER, "health is not a number");
	ExpectRejected(good, game, 0x2d8750, 101.0f, "more magic than fits");
	ExpectRejected(good, game, 0x2d8754, -1.0f, "negative magic capacity");
	ExpectRejected<u32>(good, game, 0x2d8760, 100000000, "too many orbs");
}

TEST(GamePanelArt, ReadsTwoPicturesFromTheDiscForGodOfWar2)
{
	Disc disc;
	const std::vector<u8> pixels = LinearPixels(128, 64, 4), palette = LinearPalette(4);
	const auto add = [&](u32 sector, u32 pixels_at, u32 palette_at, u32 crc) {
		std::vector<u8>& file = disc.Add(sector, 0x1800);
		std::copy(pixels.begin(), pixels.end(), file.begin() + pixels_at);
		std::copy(palette.begin(), palette.end(), file.begin() + palette_at);
		ForceChecksum(file, crc);
	};
	add(967172, 424, 4584, 0x81fd1160);
	add(967019, 296, 4456, 0x6722d0a0);
	Collector out;
	ASSERT_TRUE(PublishDisc(Game::GodOfWar2, disc.Reader(), out.Sink()));
	ASSERT_EQ(out.pictures.size(), 2u);
	EXPECT_EQ(out.pictures[0].name, "stone");
	EXPECT_EQ(out.pictures[1].name, "frieze");
	for (const Picture& picture : out.pictures)
	{
		EXPECT_EQ(picture.tile, -1);
		ExpectMadeUpPicture(picture, 128, 64, 4);
	}

	disc.At(967019)[0] ^= 1;
	Collector changed;
	EXPECT_FALSE(PublishDisc(Game::GodOfWar2, disc.Reader(), changed.Sink()));
}
