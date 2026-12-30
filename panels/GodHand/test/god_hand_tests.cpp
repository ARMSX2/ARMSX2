// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// God Hand's panel.

#include "GamePanels/GamePanelArt.h"
#include "GamePanels/GamePanels.h"
#include "GamePanels/Panel.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <array>
#include <cmath>

using namespace GamePanelTest;

namespace
{
	class GodHand : public testing::TestWithParam<Game>
	{
	protected:
		const Game GAME = GetParam();
	};
	INSTANTIATE_TEST_SUITE_P(Discs, GodHand, testing::Values(Game::GodHand, Game::GodHandEurope));

	struct Edition
	{
		u32 sys, tension, player_methods, save, loading;
		u32 gauges, radar, wheel, gold, gauge_methods, radar_methods, wheel_methods, gold_methods;
		u32 names, names_size, names_crc, labels, letters, letters_crc;
	};

	const Edition& Here()
	{
		static constexpr Edition us = {0x7474a0, 0x5cb000, 0x41d220, 0x569b70, 0x3c2554,
			0x4644e0, 0x464760, 0x464f20, 0x465b60, 0x41e620, 0x41e6c8, 0x41e7f8, 0x41e668,
			0x947110, 0x2424, 0x0835001a, 0x8f03b0, 0x936c10, 0x4066d5c6};
		static constexpr Edition europe = {0x74c820, 0x5cfe00, 0x421aa0, 0x56e970, 0x3c6d54,
			0x4692e0, 0x469560, 0x469d20, 0x46a960, 0x422ea0, 0x422f48, 0x423078, 0x422ee8,
			0x948b20, 0x242c, 0x6b2529c4, 0x8f1bb0, 0x938620, 0x72be4b33};
		return GodHand::GetParam() == Game::GodHand ? us : europe;
	}

	constexpr u32 SAVE = 0x5686d0;

	void PutList(GuestMemory& mem, u32 list, std::initializer_list<s32> moves)
	{
		const u32 at = SAVE + 0x1b0 + list * 0x24;
		for (u32 i = 0; i < 6; i++)
			mem.Put<s32>(at + i * 4, i < moves.size() ? moves.begin()[i] : 0);
		mem.Put<s32>(at + 0x20, static_cast<s32>(moves.size()));
	}

	void PutWheel(GuestMemory& mem, std::initializer_list<u8> moves)
	{
		for (u32 i = 0; i < HAND_WHEEL_SIZE; i++)
			mem.Put<u8>(SAVE + 0x98 + i, i < moves.size() ? moves.begin()[i] : 31);
	}

	void PutHealth(GuestMemory& mem, s32 health, s32 capacity)
	{
		mem.Put<s32>(SAVE + 0x84, health);
		mem.Put<s32>(SAVE + 0x80, capacity);
		mem.Put<s16>(PLAYER + 0x54a, static_cast<s16>(health));
		mem.Put<s16>(PLAYER + 0x548, static_cast<s16>(capacity));
	}

	void PutMark(GuestMemory& mem, u32 index, float x, float y, u8 alpha, u8 kind)
	{
		const u32 at = Here().radar + 0x9c + index * 16;
		mem.Put(at, x);
		mem.Put(at + 4, y);
		mem.Put<u32>(at + 8, alpha << 24 | 0x808080);
		mem.Put<u8>(at + 12, kind);
		mem.Put<u32>(Here().radar + 0x49c, index + 1);
	}

	/// The pictures of the names, in their order in memory. Move 1 of the wheel has the third.
	u32 LabelOf(u32 place) { return Here().labels + place * 0x2440; }

	/// The wheel is open, with these pictures in its list, and shows them from the one after `first`.
	void OpenWheel(GuestMemory& mem, std::initializer_list<u32> places, u16 first)
	{
		mem.Put<s16>(Here().wheel + 0x41e, 2);
		mem.Put<s16>(Here().wheel + 0x3b2, static_cast<s16>(places.size()));
		mem.Put<u16>(Here().wheel + 0x422, first);
		for (u32 i = 0; i < places.size(); i++)
			mem.Put<u32>(Here().wheel + 0x2a8 + i * 4, LabelOf(places.begin()[i]));
	}

	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put<u32>(Here().sys + 0x5f4, PLAYER);
		mem.Put<u32>(PLAYER + 0x214, Here().player_methods);
		mem.Put<u32>(Here().save, SAVE);
		mem.Put<u32>(Here().sys + 0x584, 0x80092c80);
		PutHealth(mem, 50, 120);
		mem.Put(Here().tension, 150.0f);
		mem.Put(Here().tension + 4, 21.4f);
		mem.Put(Here().tension + 12, 120.0f);
		mem.Put<s32>(SAVE + 0x20, 1234);
		mem.Put<s16>(SAVE + 0x1c, 250);
		mem.Put<u8>(SAVE + 0x156, 3);
		mem.Put<u8>(SAVE + 0xa8, 1);
		mem.Put<u8>(SAVE + 0xa9, 1);
		mem.Put<u8>(SAVE + 0xab, 1); // there is no place for a fourth
		PutList(mem, 0, {0, 4, 10, 13});
		PutList(mem, 1, {29});
		PutList(mem, 2, {37});
		PutList(mem, 3, {84});
		PutList(mem, 4, {85});
		PutList(mem, 5, {113});
		PutWheel(mem, {1, 23, 6, 0});
		for (const auto& [part, methods] : {std::pair{Here().gauges, Here().gauge_methods}, {Here().radar, Here().radar_methods}, {Here().wheel, Here().wheel_methods}, {Here().gold, Here().gold_methods}})
			mem.Put<u32>(part + 0x80, methods);
		return mem;
	}

	std::vector<s32> ValuesOf(const Frame& f, u32 from, u32 count)
	{
		return {&f[Points + from], &f[Points + from] + count};
	}

	struct Mark
	{
		s32 right, ahead;
		u32 strength, kind;
		bool operator==(const Mark&) const = default;
	};

	Mark MarkOf(const Frame& f, u32 index)
	{
		const u32 bits = f[Points + HAND_MARKS + index];
		return {static_cast<s32>(bits) >> 21, static_cast<s32>(bits << 11) >> 21, bits >> 4 & 63, bits & 15};
	}

	/// The words of the parts that the game does not draw when the lowest byte is not 0.
	constexpr u32 GAUGE_ITEMS = Bit(Item::Health) | Bit(Item::Adrenaline) | Bit(Item::Rank) | Bit(Item::Magic);

	std::array<u8, 4> HiddenOf(const GuestMemory& mem)
	{
		return {mem.Bytes()[(Here().gauges + 0x78)], mem.Bytes()[(Here().radar + 0x78)], mem.Bytes()[(Here().gold + 0x78)], mem.Bytes()[(Here().wheel + 0x78)]};
	}
} // namespace

TEST(GamePanels, GodHandRecognizesTheEuropeanProgram)
{
	EXPECT_EQ(Identify("SLES-54490", 0xDE9722A5), Game::GodHandEurope);
	EXPECT_EQ(Identify("SLES-54490", 0x6FB69282), Game::None);
	EXPECT_EQ(Identify("SLUS-21503", 0xDE9722A5), Game::None);
}

TEST_P(GodHand, ReadsGaugesAndMoves)
{
	const Frame f = Playing().Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 50);
	EXPECT_EQ(f[Capacity], 120);
	EXPECT_EQ(f[Tension], 21);
	EXPECT_EQ(f[TensionCap], 150);
	EXPECT_EQ(f[TensionNeeded], 120);
	EXPECT_EQ(f[Unleashed], 0);
	EXPECT_EQ(f[Money], 1234);
	EXPECT_EQ(f[Level], 1);
	EXPECT_EQ(f[Progress], 250);
	EXPECT_EQ(f[Orbs], 2);
	EXPECT_EQ(f[OrbsCap], 3);
	EXPECT_EQ(f[Selected], -1);
	EXPECT_EQ(f[Nearby], 0);
	EXPECT_EQ(ValuesOf(f, 0, HAND_CHAIN), (std::vector<s32>{0, 4, 10, 13, -1, -1}));
	EXPECT_EQ(ValuesOf(f, HAND_CHAIN, HAND_LISTS - 1), (std::vector<s32>{29, 37, 84, 85, 113}));
	EXPECT_EQ(ValuesOf(f, HAND_WHEEL, HAND_WHEEL_SIZE), (std::vector<s32>{1 << 8 | 1, 2 << 8 | 23, 3 << 8 | 6, 1 << 8, -1, -1, -1, -1, -1, -1}));
}

TEST_P(GodHand, HasNothingToShowOutsideThePlay)
{
	const GuestMemory mem = Playing();
	ExpectRejected<u32>(mem, GAME, Here().sys + 0x5f4, 0, "nobody there");
	ExpectRejected<u32>(mem, GAME, PLAYER + 0x214, 0x41d224, "somebody else");
	ExpectRejected<u32>(mem, GAME, Here().save, 0, "before a game has started");
	ExpectRejected<u32>(mem, GAME, Here().sys + 0x58c, 0x80000000, "no display at all");
	ExpectRejected<u32>(mem, GAME, Here().sys + 0x5e0, 0x2100000, "a film, and the game loads");
	ExpectRejected<u32>(mem, GAME, Here().sys + 0x5e0, 0x7e000000, "a menu");
	ExpectRejected<u32>(mem, GAME, Here().sys + 0x584, 0x80092c88, "the way to the screen that asks whether to go on");
	ExpectRejected<u8>(mem, GAME, Here().loading, 1, "the game loads after a defeat");
	GuestMemory on = mem;
	on.Put<u32>(Here().sys + 0x584, 0x80092c88);
	on.Put<u32>(Here().sys + 0x594, 0x800);
	EXPECT_EQ(on.Read(GAME)[Valid], 1) << "but not in a fight that goes on";
	on = mem;
	on.Put<u32>(Here().sys + 0x5e0, 0x1000000);
	EXPECT_EQ(on.Read(GAME)[Valid], 1) << "a bit that the display does not go by";
}

TEST_P(GodHand, RefusesWildValues)
{
	const GuestMemory mem = Playing();
	for (const auto& [health, capacity] : {std::pair{-1, 120}, {121, 120}, {50, 1001}, {0, 0}})
	{
		GuestMemory bad = mem;
		PutHealth(bad, health, capacity);
		ExpectInvalid(bad, GAME, "health");
	}
	ExpectRejected<s32>(mem, GAME, SAVE + 0x84, 49, "two values for the health");
	ExpectRejected<s32>(mem, GAME, SAVE + 0x80, 119, "two values for the most");
	ExpectRejected(mem, GAME, Here().tension + 4, NOT_A_NUMBER, "tension is not a number");
	ExpectRejected(mem, GAME, Here().tension + 4, -1.0f, "negative tension");
	ExpectRejected(mem, GAME, Here().tension + 4, 151.0f, "more tension than fits");
	ExpectRejected(mem, GAME, Here().tension, 1001.0f, "too much room for tension");
	ExpectRejected(mem, GAME, Here().tension, NOT_A_NUMBER, "the most is not a number");
	ExpectRejected(mem, GAME, Here().tension + 12, 151.0f, "could never be unleashed");
	ExpectRejected(mem, GAME, Here().tension + 12, -1.0f, "negative need");
	ExpectRejected<s32>(mem, GAME, SAVE + 0x20, -1, "debts");
	ExpectRejected<s32>(mem, GAME, SAVE + 0x20, 1000000, "more gold than the game counts");
	ExpectRejected<s16>(mem, GAME, SAVE + 0x1c, -1, "below the first level");
	ExpectRejected<u8>(mem, GAME, SAVE + 0x156, 7, "too many places for orbs");
	ExpectRejected<s32>(mem, GAME, SAVE + 0x1b0, 114, "no such move");
	ExpectRejected<s32>(mem, GAME, SAVE + 0x1b0, -1, "no such move");
	ExpectRejected<s32>(mem, GAME, SAVE + 0x1b0 + 0x20, 7, "too many moves");
	ExpectRejected<s32>(mem, GAME, SAVE + 0x1b0 + 0x20, -1, "fewer than none");
	ExpectRejected<s32>(mem, GAME, SAVE + 0x1b0 + 5 * 0x24, 114, "no such move with back");
	ExpectRejected<u8>(mem, GAME, SAVE + 0x98, 32, "no such move on the wheel");
}

TEST_P(GodHand, OnlyTheChainHasMoreThanOneMove)
{
	GuestMemory mem = Playing();
	PutList(mem, 0, {0, 4, 10, 13, 41, 94});
	PutList(mem, 5, {113, 41});
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(ValuesOf(f, 0, HAND_CHAIN), (std::vector<s32>{0, 4, 10, 13, 41, 94}));
	EXPECT_EQ(f[Points + HAND_WHEEL - 1], 113);
	PutList(mem, 5, {});
	EXPECT_EQ(mem.Read(GAME)[Points + HAND_WHEEL - 1], -1);
}

TEST_P(GodHand, TheGaugesStayAsLongAsTheGamesOwnAfterADefeat)
{
	GuestMemory mem = Playing();
	PutHealth(mem, 0, 120);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 0);
	mem.Put<u32>(Here().sys + 0x584, 0x80092c88);
	ExpectInvalid(mem, GAME, "it asks whether to go on");
	mem.Put<u32>(Here().sys + 0x584, 0x84092c80);
	ExpectInvalid(mem, GAME, "he goes on");
}

TEST_P(GodHand, TheLevelsHaveTheirLengths)
{
	GuestMemory mem = Playing();
	const auto at = [&mem, this](s16 points) {
		mem.Put(SAVE + 0x1c, points);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		return std::array{f[Level], f[Progress]};
	};
	using Place = std::array<s32, 2>;
	EXPECT_EQ(at(0), (Place{1, 0}));
	EXPECT_EQ(at(999), (Place{1, 999}));
	EXPECT_EQ(at(1000), (Place{2, 0}));
	EXPECT_EQ(at(2000), (Place{2, 500}));
	EXPECT_EQ(at(3000), (Place{3, 0}));
	EXPECT_EQ(at(3999), (Place{3, 999}));
	EXPECT_EQ(at(4000), (Place{4, 0}));
	EXPECT_EQ(at(4500), (Place{4, 500}));
	EXPECT_EQ(at(5120), (Place{4, 1000})) << "seen with a cheat";
}

TEST_P(GodHand, EveryMoveOnTheWheelHasTheCostOfTheMenu)
{
	constexpr std::array<s32, 31> costs = {1, 1, 1, 1, 1, 2, 3, 1, 2, 3, 2, 1, 2, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 2, 3, 1, 1, 1, 2, 1, 2};
	GuestMemory mem = Playing();
	for (u8 move = 0; move < costs.size(); move++)
	{
		PutWheel(mem, {move});
		EXPECT_EQ(mem.Read(GAME)[Points + HAND_WHEEL], costs[move] << 8 | move);
	}
}

TEST_P(GodHand, KnowsWhenTheHandIsUnleashed)
{
	GuestMemory mem = Playing();
	mem.Put<u8>(Here().tension + 0x10, 1);
	EXPECT_EQ(mem.Read(GAME)[Unleashed], 1);
}

TEST_P(GodHand, TheMoveUpForChoiceIsLitOnlyWhileTheWheelIsOpen)
{
	GuestMemory mem = Playing();
	OpenWheel(mem, {0, 2, 24}, 0); // those he can pay for: numbers 0, 1 and 23
	EXPECT_EQ(mem.Read(GAME)[Selected], 0) << "number 1 is in the first place of the wheel";
	OpenWheel(mem, {0, 2, 25}, 1);
	EXPECT_EQ(mem.Read(GAME)[Selected], 1);
	OpenWheel(mem, {0, 2, 25}, 2);
	EXPECT_EQ(mem.Read(GAME)[Selected], 3) << "around the end";
	OpenWheel(mem, {5}, 0);
	EXPECT_EQ(mem.Read(GAME)[Selected], -1) << "not one of his";

	const auto closed = [this](auto change) {
		GuestMemory mem = Playing();
		OpenWheel(mem, {0, 2, 25}, 0);
		change(mem);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		return f[Selected] == -1;
	};
	EXPECT_TRUE(closed([](GuestMemory& m) { m.Put<s16>(Here().wheel + 0x41e, 1); })) << "still opening";
	EXPECT_TRUE(closed([](GuestMemory& m) { m.Put<s16>(Here().wheel + 0x3b2, 0); }));
	EXPECT_TRUE(closed([](GuestMemory& m) { m.Put<s16>(Here().wheel + 0x3b2, 11); }));
	EXPECT_TRUE(closed([](GuestMemory& m) { m.Put<u16>(Here().wheel + 0x422, 3); }));
	EXPECT_TRUE(closed([](GuestMemory& m) { m.Put<u16>(Here().wheel + 0x422, 0xffff); }));
	EXPECT_TRUE(closed([](GuestMemory& m) { m.Put<u32>(Here().wheel + 0x2a8 + 4, 0); }));
}

TEST_P(GodHand, TheRadarHasTheMarksOfTheGamesOwn)
{
	GuestMemory mem = Playing();
	PutMark(mem, 0, 455, 65, 128, 3);
	PutMark(mem, 1, 455 + 19, 65 - 38, 128, 5);
	PutMark(mem, 2, 455 - 38, 65 + 19, 64, 4); // half as bright
	PutMark(mem, 3, 455, 65 + 38, 5, 0);
	PutMark(mem, 4, 1.5707964f, 0, 0, 8); // on the rim: an angle, clockwise
	PutMark(mem, 5, -1.5707964f, 0, 0, 9);
	PutMark(mem, 6, 455, 65, 255, 1);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], 7);
	EXPECT_EQ(MarkOf(f, 0), (Mark{0, 0, 63, 3}));
	EXPECT_EQ(MarkOf(f, 1), (Mark{500, 1000, 63, 5}));
	EXPECT_EQ(MarkOf(f, 2), (Mark{-1000, -500, 61, 3})) << "it blinks, and is then drawn as the kind before";
	EXPECT_EQ(MarkOf(f, 3), (Mark{0, -1000, 11, 0})) << "the game draws it five times over";
	EXPECT_EQ(MarkOf(f, 4), (Mark{1000, 0, 63, HAND_RIM}));
	EXPECT_EQ(MarkOf(f, 5), (Mark{-1000, 0, 63, HAND_GOAL_RIM}));
	EXPECT_EQ(MarkOf(f, 6), (Mark{0, 0, 63, 1}));
}

TEST_P(GodHand, TheRadarLeavesOutWhatIsNoMark)
{
	GuestMemory mem = Playing();
	PutMark(mem, 0, 455, 65, 128, 10);
	PutMark(mem, 1, NOT_A_NUMBER, 65, 128, 3);
	PutMark(mem, 2, 455, NOT_A_NUMBER, 128, 3);
	PutMark(mem, 3, 455 + 40, 65, 128, 3);
	PutMark(mem, 4, 455, 65 - 40, 128, 3);
	PutMark(mem, 5, 460, 65, 128, 3);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Nearby], 1);
	EXPECT_EQ(MarkOf(f, 0).right, 132);

	mem.Put<u32>(Here().radar + 0x49c, 65);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0) << "the game's list has 64 places";
	for (u32 i = 0; i < 64; i++)
		PutMark(mem, i, 455, 65, 128, 3);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Nearby], static_cast<s32>(HAND_MOST_MARKS));
}

TEST_P(GodHand, TakesItsGaugesOffTheScreenButNotTheWheel)
{
	GuestMemory mem = Playing();
	for (const u32 word : {(Here().gauges + 0x78), (Here().radar + 0x78), (Here().gold + 0x78), (Here().wheel + 0x78)})
		mem.Put<u32>(word, 0xab00);
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
	using Hidden = std::array<u8, 4>;
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), GAUGE_ITEMS & ~Bit(Item::Magic), false)) << "the orbs go with it";
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Map), false));
	EXPECT_EQ(HiddenOf(mem), (Hidden{0, 1, 0, 0}));
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Money), false));
	EXPECT_EQ(HiddenOf(mem), (Hidden{0, 0, 1, 0}));
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), GAUGE_ITEMS, false));
	EXPECT_EQ(HiddenOf(mem), (Hidden{1, 0, 0, 0}));
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ~0u, false));
	EXPECT_EQ(HiddenOf(mem), (Hidden{1, 1, 1, 0}));
	EXPECT_EQ(mem.Bytes()[(Here().gauges + 0x78) + 1], 0xab) << "only the byte";

	const GuestMemory hidden = mem;
	EXPECT_TRUE(AfterLoading().Update(GAME, mem.Bytes(), 0, false)) << "a state that was saved with the gauges off";
	EXPECT_EQ(HiddenOf(mem), Hidden{});
	mem = hidden;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(HiddenOf(mem), Hidden{});

	for (const u32 part : {Here().gauges, Here().radar, Here().gold})
	{
		mem = Playing();
		mem.Put<u32>(part + 0x80, Here().wheel_methods);
		EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ~0u, false)) << "something else is there";
		mem = Playing();
		mem.Put<u8>(part + 0x78, 2);
		EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ~0u, false)) << "neither shown nor hidden";
	}
}

TEST_P(GodHand, ItsGaugesComeBackWithoutTheParts)
{
	for (const u32 part : {Here().gauges, Here().radar, Here().gold})
		ExpectItemsComeBackWithout(GAME, Playing().Bytes(), part + 0x80, 0);
}

namespace
{
	/// The pictures with these names, or nullptr.
	const Picture* Find(const std::vector<Picture>& pictures, const std::string& name)
	{
		const auto it = std::ranges::find(pictures, name, &Picture::name);
		return it == pictures.end() ? nullptr : &*it;
	}

	std::vector<Picture> Load(const GuestMemory& mem)
	{
		std::vector<Snapshot> shots = TexturesInMemory(GodHand::GetParam(), ~DISC_PART);
		CaptureMain(shots, mem.Bytes());
		Collector out;
		PublishTextures(shots, out.Sink());
		return out.pictures;
	}

	std::string NameOf(const Picture& names, u32 index)
	{
		std::string name;
		for (u32 i = 0; i < HAND_NAME; i++)
		{
			// Two pixels to four characters, the upper half first.
			const u32* pixels = &names.pixels[(index * HAND_NAME + i) / 4 * 2];
			const u32 bits = pixels[0] << 16 | (pixels[1] & 0xffff);
			const char ch = static_cast<char>(bits >> i % 4 * 8);
			if (!ch)
				break;
			name += ch;
		}
		return name;
	}

	/// In the numbers of the game's letters.
	std::vector<u16> TextOf(const std::string& text)
	{
		std::vector<u16> codes;
		for (const char ch : text)
			codes.push_back(ch == ' ' ? 53 : ch == '-' ? 31 : ch == '!' ? 35 : ch >= 'a' ? ch - 'a' + 90 : ch >= 'A' ? ch - 'A' + 64 : ch - '0' + 54);
		codes.push_back(0x8001);
		return codes;
	}


	void PutNames(GuestMemory& mem)
	{
		constexpr u32 COUNT = 258;
		mem.Put<u32>(Here().names, COUNT);
		u32 at = 4 + COUNT * 8;
		const auto put = [&](u32 index, const std::vector<u16>& text) {
			mem.Put<u32>(Here().names + 4 + index * 8, at);
			for (const u16 code : text)
			{
				mem.Put(Here().names + at, code);
				at += 2;
			}
		};
		put(78, TextOf("Left Jab 1"));
		put(79, TextOf("Half-Moon Kick"));
		put(80, TextOf("Shaolin 0Z9 az!"));
		put(191, TextOf("A name that is longer than any of them"));
		std::vector<u16> coloured = TextOf("GOD CHARGE");
		coloured.insert(coloured.begin(), {0xb602, 2});
		coloured.back() = 0xb301;
		put(209, coloured);
		put(220, TextOf("DEAD PAN"));
		put(239, TextOf("SPIRIT OF GOD"));
		ASSERT_LT(at, Here().names_size - 4);
		ForceChecksum(std::span(mem.Bytes()).subspan(Here().names, Here().names_size), Here().names_crc);
	}
} // namespace

TEST_P(GodHand, TheNamesOfTheMovesComeFromTheGame)
{
	GuestMemory mem = Playing();
	PutNames(mem);
	const std::vector<Picture> pictures = Load(mem);
	const Picture* names = Find(pictures, "moves");
	ASSERT_TRUE(names);
	ASSERT_EQ(names->pixels.size(), (114 + 31) * HAND_NAME / 4 * 2);
	EXPECT_EQ(NameOf(*names, 0), "Left Jab 1");
	EXPECT_EQ(NameOf(*names, 1), "Half-Moon Kick");
	EXPECT_EQ(NameOf(*names, 2), "Shaolin 0Z9 az!");
	EXPECT_EQ(NameOf(*names, 113), "A name that is longer t");
	EXPECT_EQ(NameOf(*names, 114), "GOD CHARGE");
	EXPECT_EQ(NameOf(*names, 125), "DEAD PAN");
	EXPECT_EQ(NameOf(*names, 144), "SPIRIT OF GOD");

	mem.Bytes()[Here().names + 0x900] ^= 1;
	EXPECT_FALSE(Find(Load(mem), "moves"));
}

TEST_P(GodHand, TwoLettersShareEachPixel)
{
	// In all pixels the upper two bits, for the letters with an even number, are 1, and the lower two 3.
	GuestMemory mem = Playing();
	const std::span<u8> sheet = std::span(mem.Bytes()).subspan(Here().letters, 0x10000);
	std::ranges::fill(sheet, 0x77);
	ForceChecksum(sheet, Here().letters_crc);
	const std::vector<Picture> pictures = Load(mem);
	const Picture* letters = Find(pictures, "letters");
	ASSERT_TRUE(letters);
	ASSERT_EQ(letters->width, 512);
	ASSERT_EQ(letters->height, 256);
	for (const int letter : {0, 2, 16, 126})
		EXPECT_EQ(letters->pixels[letter / 16 * 32 * 512 + letter % 16 * 32], 0xffffffffu) << letter;
	for (const int letter : {1, 3, 17, 125})
		EXPECT_EQ(letters->pixels[letter / 16 * 32 * 512 + letter % 16 * 32], 0x80ffffffu) << letter;
	sheet[1000] ^= 1;
	EXPECT_FALSE(Find(Load(mem), "letters"));
}

TEST_P(GodHand, EveryMoveOfTheWheelHasItsPicture)
{
	GuestMemory mem = Playing();
	const std::span<u8> all = std::span(mem.Bytes()).subspan(Here().labels, 31 * 0x2440);
	for (u32 i = 0; i < 31; i++)
	{
		// All of one colour, which is the number of its place.
		const u32 colour = 0x80000000 | i;
		std::memcpy(&all[i * 0x2440 + 0x2040], &colour, 4);
	}
	ForceChecksum(all, 0xa48a6267);
	const std::vector<Picture> pictures = Load(mem);
	constexpr std::array<u32, 31> places = {
		0, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 17, 16, 18, 20, 21, 22, 23, 24, 25, 26, 30, 27, 19, 28, 29, 1};
	for (u32 i = 0; i < 31; i++)
	{
		const Picture* label = Find(pictures, "wheel" + std::to_string(i));
		ASSERT_TRUE(label) << i;
		EXPECT_EQ(label->width, 128);
		EXPECT_EQ(label->height, 64);
		EXPECT_EQ(label->pixels[5], 0xff000000 | places[i] << 16) << i;
	}
	all[0x3000] ^= 1;
	EXPECT_FALSE(Find(Load(mem), "wheel0"));
}

TEST_P(GodHand, TheMenusPicturesComeFromTheDiscTogether)
{
	struct File
	{
		u32 sector, size, crc, pixels, palette;
	};
	constexpr File files[] = {{502858, 302880, 0x1296ae68, 0x9a20, 0x49b20}, {505471, 418912, 0x37b9999b, 0x1d100, 0x5d200}};
	Disc disc;
	if (GAME == Game::GodHandEurope)
		disc.AddAfs("_DATA.AFS", {{68, 418912, "other"}, {505471, 418912, "idsu"}, {502858, 302880, "idsu"}});
	for (const File& file : files)
	{
		std::vector<u8>& data = disc.Add(file.sector, (file.size + 2047) / 2048 * 2048);
		// The first page of the picture has the first colour, and the rest of it the first one of the palette's lower half.
		std::fill_n(&data[file.pixels + 0x2000], 512 * 512 - 0x2000, 0x80);
		const u32 first = 0x80000011, later = 0x80002200;
		std::memcpy(&data[file.palette], &first, 4);
		std::memcpy(&data[file.palette + 8 * 64], &later, 4);
		ForceChecksum(std::span(data).first(file.size), file.crc);
	}
	Collector out;
	ASSERT_TRUE(PublishDisc(GAME, disc.Reader(), out.Sink()));
	ASSERT_EQ(out.pictures.size(), 2u);
	EXPECT_EQ(out.pictures[0].name, "roulette");
	EXPECT_EQ(out.pictures[1].name, "techniques");
	for (const Picture& picture : out.pictures)
	{
		EXPECT_EQ(picture.width, 512);
		EXPECT_EQ(picture.height, 512);
		EXPECT_EQ(picture.pixels.front(), 0xff110000u);
		EXPECT_EQ(picture.pixels.back(), 0xff002200u);
	}

	for (const File& file : files)
	{
		disc.At(file.sector)[1000] ^= 1;
		Collector none;
		EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), none.Sink()));
		EXPECT_TRUE(none.pictures.empty()) << "not one without the other";
		disc.At(file.sector)[1000] ^= 1;
	}
}

TEST(GamePanelArt, GodHandEuropeRequiresBothScreens)
{
	Disc disc;
	disc.AddAfs("_DATA.AFS", {{68, 32, "idsu"}, {528, 302880, "idsu"}});
	auto& data = disc.Add(528, 302880);
	ForceChecksum(data, 0x1296ae68);
	Collector out;
	EXPECT_FALSE(PublishDisc(Game::GodHandEurope, disc.Reader(), out.Sink()));
	EXPECT_TRUE(out.pictures.empty());
}

TEST(GamePanelArt, ReadsBothAfsDirectoriesAndRejectsMalformedEntries)
{
	for (bool late : {false, true})
	{
		Disc disc;
		disc.AddAfs("TEST.AFS", {{68, 512, "abc"}, {70, 2049, "xyz"}}, late);
		const auto files = AfsFiles(disc.Reader(), "TEST.AFS");
		ASSERT_EQ(files.size(), 2u);
		EXPECT_EQ(files[0].sector, 68u);
		EXPECT_EQ(files[0].name, "abc");
		EXPECT_EQ(files[1].sector, 70u);
		EXPECT_EQ(files[1].size, 2049u);
		EXPECT_EQ(files[1].name, "xyz");
		EXPECT_TRUE(AfsFiles(disc.Reader(), "OTHER.AFS").empty());
		const u32 names = late ? 8184 : 24;
		for (const auto& [at, value] : std::initializer_list<std::pair<u32, u32>>{
				 {0, 0}, {4, ~0u}, {8, 0}, {8, 8191}, {12, ~0u}, {16, 2048}, {16, 8193}, {16, 0xfffff800},
				 {names, 1}, {names, 0xfffff800}, {names + 4, 48}})
		{
			Disc bad = disc;
			std::memcpy(&bad.At(64)[at], &value, 4);
			EXPECT_TRUE(AfsFiles(bad.Reader(), "TEST.AFS").empty()) << at << " " << value;
		}
	}
}
