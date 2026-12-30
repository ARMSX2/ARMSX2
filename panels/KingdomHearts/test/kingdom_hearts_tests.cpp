// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "panels/KingdomHearts/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <random>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::KingdomHearts;
	constexpr u32 SAVED = 0x3f1c90, PEOPLE = SAVED + 4, PERSON_SIZE = 0x74, SHORTCUTS = SAVED + 0x82c;
	constexpr u32 STATE = 0x2bfd98, WORLD = 0x2b6568, ROOM = 0x2b6570, TITLE = 0x2b70d4, AREAS = 0x4cfce8, NAMES = 0x52cfb8, SPELLS = 0x51e528;
	constexpr u32 USED = 0x64a710, GAUGES = 0x64a730, GAUGE_SIZE = 0xd00, FOE = 0x660c30;
	constexpr u32 FIGURES = 0x2c08e0, FIGURE_SIZE = 0x4b0, STATS = 0x524058, STATS_SIZE = 0xe4, FACES = 0x01000000, FACE_SIZE = 0x8000;
	constexpr u32 AREA_TEXTS = 0x01100000, COMMANDS = 0x01110000, SPELL_DATA = 0x01120000, TITLE_FILE = 0x01130000, MENU = 0x3e3300;

	constexpr u32 Gauge(u32 place) { return GAUGES + place * GAUGE_SIZE; }
	constexpr u32 Figure(u32 place) { return FIGURES + place * FIGURE_SIZE; }
	constexpr u32 Stats(u32 place) { return STATS + place * STATS_SIZE; }
	constexpr u32 Person(u32 number) { return PEOPLE + number * PERSON_SIZE; }
	constexpr u32 FaceAt(u32 place) { return FACES + place * FACE_SIZE; }

	void PutBytes(GuestMemory& mem, u32 at, std::initializer_list<int> bytes)
	{
		for (const int b : bytes)
			mem.Put<u8>(at++, static_cast<u8>(b));
	}

	/// A text in the game's own code. Only letters, digits, spaces and a few signs.
	void PutText(GuestMemory& mem, u32 at, std::string_view text)
	{
		for (const char c : text)
		{
			const int code = c >= '0' && c <= '9' ? c - '0' + 0x21 : c >= 'A' && c <= 'Z' ? c - 'A' + 0x2b : c >= 'a' && c <= 'z' ? c - 'a' + 0x45 :
				c == ' ' ? 1 : c == '-' ? 0x6e : c == '\'' ? 0x71 : c == ':' ? 0x6b : 0x90;
			mem.Put<u8>(at++, static_cast<u8>(code));
		}
		mem.Put<u8>(at, 0);
	}

	/// The same for the name of a place, in the wide letters of Shift-JIS.
	void PutWide(GuestMemory& mem, u32 at, std::string_view text)
	{
		for (const char c : text)
		{
			const u32 code = c >= '0' && c <= '9' ? 0x824f + c - '0' : c >= 'A' && c <= 'Z' ? 0x8260 + c - 'A' : c >= 'a' && c <= 'z' ? 0x8281 + c - 'a' :
				c == ' ' ? 0x8140 : c == ':' ? 0x8146 : c == '\'' ? 0x8166 : 0x8181;
			mem.Put<u8>(at++, static_cast<u8>(code >> 8));
			mem.Put<u8>(at++, static_cast<u8>(code));
		}
		mem.Put<u16>(at, 0);
	}

	void PutMember(GuestMemory& mem, u32 place, u32 number, s32 health, s32 capacity, s32 magic, s32 magic_cap)
	{
		mem.Put<u32>(USED + place * 4, 1);
		mem.Put<u32>(Gauge(place), place);
		mem.Put<u32>(Gauge(place) + 4, Figure(place));
		mem.Put(Gauge(place) + 0xa1c, 1.0f);
		mem.Put<u32>(Figure(place) + 0x6c, Stats(place));
		mem.Put<u32>(Figure(place) + 0x140, FaceAt(place));
		mem.Put<u32>(Figure(place) + 0x374, 0x3244d3d);
		mem.Put<std::array<s32, 6>>(Stats(place) + 0x3c, {health, capacity, magic, magic_cap, 50 + static_cast<s32>(place), 40});
		mem.Put<s32>(Stats(place) + 0x68, 2733);
		mem.Put<u32>(Stats(place) + 0xc8, Person(number));
		mem.Put<u8>(Person(number), static_cast<u8>(40 + place));
		const u32 side = place ? 48 : 64, width = place ? 48 : 192;
		mem.Put<std::array<u32, 2>>(FaceAt(place), {width, side});
	}

	/// Sora with Donald and Beast, in the second room of the second world.
	GuestMemory Playing()
	{
		GuestMemory mem;
		PutMember(mem, 0, 0, 61, 63, 5, 7);
		PutMember(mem, 1, 1, 48, 48, 4, 4);
		PutMember(mem, 2, 9, 0, 72, 0, 0);
		PutBytes(mem, Person(0) + 0x18, {3, 0x26, 0, 0x2d, 0x11});
		PutBytes(mem, Person(0) + 0x21, {5, 8, 8, 0, 1, 2, 3, 3});
		mem.Put<u8>(Person(0) + 0x32, 0x64);
		mem.Put<u8>(Person(0) + 0x70, 0x7f);
		mem.Put<u32>(SAVED + 0x1641c, 96117);

		// Cure for a whole point of magic, Blizzard for a part of the gauge, and nothing.
		PutBytes(mem, SHORTCUTS, {3, 1, 0xff});
		for (const auto& [kind, tier, cost] : {std::array<s32, 3>{3, 2, 600}, {1, 1, 30}})
		{
			mem.Put<s32>(SPELLS + kind * 0x1c, tier);
			mem.Put<u32>(SPELLS + kind * 0x1c + 0xc, SPELL_DATA + kind * 0x100);
			mem.Put<s32>(SPELL_DATA + kind * 0x100 + 0x30, cost);
		}

		mem.Put<u32>(WORLD, 1);
		mem.Put<u32>(ROOM, 1);
		mem.Put<u32>(AREAS + 0x10 + 8, AREA_TEXTS - AREAS);
		mem.Put<u32>(AREAS + 0x10 + 18 * 8, AREA_TEXTS - AREAS); // after the last world
		mem.Put<u32>(AREA_TEXTS, 3);
		mem.Put<std::array<u32, 7>>(AREA_TEXTS + 0x10, {0x100, 0, 0x140, 0, 0x180, 0, 0x140}); // the last one is none of the three
		PutWide(mem, AREA_TEXTS + 0x100, "=");
		PutWide(mem, AREA_TEXTS + 0x140, "Ship: Cabin 2");
		PutWide(mem, AREA_TEXTS + 0x180, "The Queen's Castle and all around it");

		PutBytes(mem, SAVED + 0x1703, {0x80, 0x01});
		mem.Put<u8>(SAVED + 0x1703 + 12, 0x9f); // the 97th, and what follows the last of the 99
		mem.Put<u8>(SAVED + 0x1c1b, 0b10111);
		mem.Put<u16>(SAVED + 0x1c66, 14);
		PutBytes(mem, SAVED + 0x1c68, {5, 200, 3, 0});
		return mem;
	}

	s32 Value(const Frame& f, u32 at) { return f[Points + at]; }
	s32 Member(const Frame& f, u32 place, u32 at) { return Value(f, HEARTS_MEMBERS + place * HEARTS_MEMBER_SIZE + at); }

	std::string PlaceName(const Frame& f)
	{
		std::string text(HEARTS_PLACE_SIZE * 4, 0);
		std::memcpy(text.data(), &f[Points + HEARTS_PLACE], text.size());
		return text.substr(0, text.find('\0'));
	}

	/// The game's pictures in memory.
	Collector Pictures(const GuestMemory& mem)
	{
		Collector out;
		std::vector<Snapshot> shots = TexturesInMemory(GAME, ~DISC_PART);
		CaptureMain(shots, mem.Bytes());
		PublishTextures(shots, out.Sink());
		return out;
	}

	const Picture* Find(const Collector& out, std::string_view name)
	{
		const auto it = std::find_if(out.pictures.begin(), out.pictures.end(), [&](const Picture& p) { return p.name == name; });
		return it == out.pictures.end() ? nullptr : &*it;
	}

	/// Sets four bytes near the start so that the whole has this CRC-32, for a file that is read from its end. What each of the
	/// 32 bits changes in the sum is always the same, so they come out of 32 equations.
	void ForceChecksumAtTheStart(std::span<u8> data, u32 wanted, u32 at = 0)
	{
		const auto with = [&](u32 bits) {
			std::memcpy(&data[at], &bits, 4);
			return Checksum(data);
		};
		const u32 none = with(0);
		std::array<u32, 32> change, from;
		for (u32 i = 0; i < 32; i++)
			change[i] = with(1u << i) ^ none, from[i] = 1u << i;
		const u32 left = wanted ^ none;
		for (u32 bit = 0; bit < 32; bit++)
		{
			u32 row = bit;
			while (row < 32 && !(change[row] >> bit & 1))
				row++;
			ASSERT_LT(row, 32u);
			std::swap(change[row], change[bit]);
			std::swap(from[row], from[bit]);
			for (u32 other = 0; other < 32; other++)
			{
				if (other != bit && change[other] >> bit & 1)
					change[other] ^= change[bit], from[other] ^= from[bit];
			}
		}
		// Every row has one bit now, so each bit that is wrong takes one row.
		u32 bits = 0;
		for (u32 bit = 0; bit < 32; bit++)
			bits ^= left >> bit & 1 ? from[bit] : 0;
		ASSERT_EQ(with(bits), wanted);
	}

	/// Packs a file as the game does, from its end: a byte as it is, or the mark, how far and how long for what comes again.
	std::vector<u8> Pack(const std::vector<u8>& file, size_t size)
	{
		constexpr u8 MARK = 0xa5;
		std::vector<u8> back{MARK, static_cast<u8>(file.size()), static_cast<u8>(file.size() >> 8), static_cast<u8>(file.size() >> 16)};
		for (size_t at = file.size(); at;)
		{
			// The same byte over and over is all that these files need.
			size_t same = 0;
			while (at < file.size() && same < at && same < 258 && file[at - 1 - same] == file[at])
				same++;
			if (same >= 3)
			{
				back.insert(back.end(), {MARK, 1, static_cast<u8>(same - 3)});
				at -= same;
				continue;
			}
			back.push_back(file[--at]);
			if (file[at] == MARK)
				back.push_back(0);
		}
		EXPECT_LE(back.size() + 4, size);
		back.resize(size);
		std::reverse(back.begin(), back.end());
		return back;
	}

	constexpr u32 LETTERS = 184417, COMMAND = 67863, JOURNAL = 184392;
	constexpr u32 LETTERS_SUM = 0x77bfa47c, COMMAND_SUM = 0x268f86b, JOURNAL_SUM = 0x40a427f7;

	Disc MadeUpDisc()
	{
		std::vector<u8> letters(512 * 256 / 2, 0x11), command(0x13000, 0xa5);
		letters[0] = 0xe4;
		letters[512 / 2] = 0x02;
		command[0x20c0] = 0x8f;
		std::vector<u8> journal(256 * 256 + 1024);
		journal[173 * 256 + 32] = 9; // in the palette after 16 others, since the GS has these eights the other way round
		journal[204 * 256 + 99] = 1;
		const u32 grey = 0x40303030, white = 0x80808080;
		std::memcpy(&journal[256 * 256 + 17 * 4], &grey, 4);
		std::memcpy(&journal[256 * 256 + 1 * 4], &white, 4);
		Disc disc;
		const auto put = [&](u32 sector, const std::vector<u8>& file, size_t size, u32 checksum) {
			std::vector<u8> packed = Pack(file, size);
			ForceChecksumAtTheStart(packed, checksum);
			packed.resize((size + 2047) / 2048 * 2048);
			disc.Add(sector, 0) = packed;
		};
		put(LETTERS, letters, 16794, LETTERS_SUM);
		put(COMMAND, command, 52784, COMMAND_SUM);
		put(JOURNAL, journal, 19745, JOURNAL_SUM);
		return disc;
	}
} // namespace

TEST(KingdomHearts, ReadsTheParty)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(Gauge(0) + 0xa2c, 2);
	mem.Put<u32>(Gauge(0) + 0xa24, 1);
	mem.Put<u16>(Stats(0) + 0xbe, 67);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Members], 7);
	EXPECT_EQ(f[Money], 96117);
	EXPECT_EQ(Member(f, 0, HEARTS_HEALTH), 61 << 16 | 63);
	EXPECT_EQ(Member(f, 0, HEARTS_MAGIC), 5 << 16 | 7);
	EXPECT_EQ(Member(f, 0, HEARTS_WHO), 40 << 16 | HEARTS_DANGER | 2 << 8 | 0);
	EXPECT_EQ(Member(f, 0, HEARTS_CHARGE), 67);
	EXPECT_EQ(Member(f, 0, HEARTS_NEXT), 2733);
	EXPECT_EQ(Member(f, 0, HEARTS_POWER), 50 << 16 | 40);
	EXPECT_EQ(Member(f, 0, HEARTS_WEAPON), 0x64 | 3 << 8 | 5 << 16);
	EXPECT_EQ(Member(f, 0, HEARTS_WORN), 0x2d0026) << "the fourth is in no place";
	EXPECT_EQ(Member(f, 0, HEARTS_ITEMS), 0x01000808);
	EXPECT_EQ(Member(f, 0, HEARTS_ITEMS + 1), 2);
	EXPECT_EQ(Member(f, 1, HEARTS_WHO), 41 << 16 | 1);
	EXPECT_EQ(Member(f, 2, HEARTS_WHO), 42 << 16 | 9);
	EXPECT_EQ(Member(f, 2, HEARTS_HEALTH), 72) << "he has fallen";
	EXPECT_EQ(f[FoeCapacity], 0);
}

TEST(KingdomHearts, HasNoMoreThingsThanPlaces)
{
	GuestMemory mem = Playing();
	for (u32 i = 0; i < 0x30; i++)
		mem.Put<u8>(Person(0) + 0x18 + i, 0xff);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(Member(f, 0, HEARTS_WEAPON), 0xff | 8 << 8 | 8 << 16);
	for (u32 i = 0; i < 2; i++)
	{
		EXPECT_EQ(Member(f, 0, HEARTS_WORN + i), -1);
		EXPECT_EQ(Member(f, 0, HEARTS_ITEMS + i), -1);
	}
	EXPECT_EQ(Member(f, 1, HEARTS_HEALTH), 48 << 16 | 48);
}

TEST(KingdomHearts, KnowsThePlace)
{
	GuestMemory mem = Playing();
	EXPECT_EQ(PlaceName(mem.Read(GAME)), "Ship: Cabin 2");
	mem.Put<u32>(ROOM, 2);
	mem.Put<u8>(SHORTCUTS, 0xff);
	EXPECT_EQ(PlaceName(mem.Read(GAME)), "The Queen's Castle and a");
	EXPECT_EQ(Value(mem.Read(GAME), HEARTS_SHORTCUTS_AT), 0) << "the rest of the name is nowhere";
	mem.Put<u32>(ROOM, 0);
	EXPECT_EQ(PlaceName(mem.Read(GAME)), "") << "a room without a name";
	mem.Put<u32>(AREA_TEXTS, ~0u);
	mem.Put<u32>(ROOM, 64);
	mem.Put<u32>(AREA_TEXTS + 0x10 + 64 * 8, 0x140);
	EXPECT_EQ(PlaceName(mem.Read(GAME)), "") << "no world has so many rooms";
	for (const auto& [address, value] : {std::pair<u32, u32>{ROOM, 3}, {ROOM, ~0u}, {WORLD, 18}, {WORLD, ~0u}, {AREAS + 0x18, 0x7fffffff},
			 {AREA_TEXTS + 0x18, 0x7fffffff}, {AREA_TEXTS + 0x18, ~0u}})
	{
		GuestMemory bad = Playing();
		bad.Put(address, value);
		const Frame f = bad.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(PlaceName(f), "") << std::hex << address;
	}
}

TEST(KingdomHearts, KnowsWhichShortcutsHeCanCast)
{
	GuestMemory mem = Playing();
	const auto shortcuts = [&](const GuestMemory& m) {
		const Frame f = m.Read(GAME);
		return std::array<s32, 3>{Value(f, HEARTS_SHORTCUTS_AT), Value(f, HEARTS_SHORTCUTS_AT + 1), Value(f, HEARTS_SHORTCUTS_AT + 2)};
	};
	using Three = std::array<s32, 3>;
	EXPECT_EQ(shortcuts(mem), (Three{17, 10 | HEARTS_READY, 0})) << "he has five points of the six";
	mem.Put<s32>(Stats(0) + 0x44, 6);
	EXPECT_EQ(shortcuts(mem), (Three{17 | HEARTS_READY, 10 | HEARTS_READY, 0}));
	mem.Put<s32>(Stats(0) + 0x44, 0);
	mem.Put<u16>(Stats(0) + 0xbe, 29);
	EXPECT_EQ(shortcuts(mem), (Three{17, 10, 0}));
	mem.Put<u16>(Stats(0) + 0xbe, 30);
	EXPECT_EQ(shortcuts(mem), (Three{17, 10 | HEARTS_READY, 0}));

	GuestMemory barred = mem;
	barred.Put<u8>(SAVED + 0x85c, 1);
	EXPECT_EQ(shortcuts(barred), (Three{17, 10, 0}));
	barred = mem;
	barred.Put<u32>(0x2dd5a0, 4);
	EXPECT_EQ(shortcuts(barred), (Three{17, 10, 0}));

	mem.Put<u8>(Person(0) + 0x70, 1 << 1);
	EXPECT_EQ(shortcuts(mem), (Three{0, 10 | HEARTS_READY, 0})) << "he does not know Cure";
	for (const s32 tier : {0, 4, -1})
	{
		mem.Put<s32>(SPELLS + 0x1c, tier);
		EXPECT_EQ(shortcuts(mem), Three{}) << tier;
	}
	mem.Put<s32>(SPELLS + 0x1c, 3);
	mem.Put<u32>(SPELLS + 0x1c + 0xc, 0xfffffff0);
	EXPECT_EQ(shortcuts(mem), (Three{0, 12, 0})) << "nobody knows what it costs";
}

TEST(KingdomHearts, CountsWhatTheJournalCounts)
{
	const Frame f = Playing().Read(GAME);
	EXPECT_EQ(f[Secrets], 3);
	EXPECT_EQ(f[SecretsCap], 99);
	const s32 expected[] = {14 << 16 | 17, 5 << 16 | 6, 9 << 16 | 9, 0, 10};
	for (u32 i = 0; i < HEARTS_TRINITIES; i++)
		EXPECT_EQ(Value(f, HEARTS_TRINITIES_AT + i), expected[i]) << i;
}

TEST(KingdomHearts, HasTheFoesBarWhileTheGameHasIt)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(FOE, 3);
	mem.Put(FOE + 4, 1.0f);
	mem.Put<std::array<s32, 2>>(FOE + 0xc, {900, 1200});
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[FoeHealth], 900);
	EXPECT_EQ(f[FoeCapacity], 1200);
	for (const auto& [address, value] : {std::pair<u32, u32>{FOE, 0}, {FOE + 4, 0}, {FOE + 4, 0x7fc00000}, {FOE + 0xc, ~0u}, {FOE + 0xc, 1201}, {FOE + 0x10, 100000}})
	{
		GuestMemory other = mem;
		other.Put(address, value);
		f = other.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[FoeHealth], 0) << std::hex << address << " " << value;
		EXPECT_EQ(f[FoeCapacity], 0) << std::hex << address << " " << value;
	}
}

TEST(KingdomHearts, IsThereAsLongAsTheGamesGauges)
{
	const GuestMemory good = Playing();
	ExpectRejected<u32>(good, GAME, STATE, 8, "a film");
	ExpectRejected<u32>(good, GAME, USED, 0, "no gauge");
	ExpectRejected<u32>(good, GAME, Gauge(0), 4, "the ship's");
	ExpectRejected(good, GAME, Gauge(0) + 0xa1c, 0.0f, "slid away");
	ExpectRejected(good, GAME, Gauge(0) + 0xa1c, NOT_A_NUMBER, "no number");
	for (const u32 pointer : {0u, 0x100001u, 0x01fffff0u, 0xfffffff0u})
	{
		ExpectRejected(good, GAME, Gauge(0) + 4, pointer, "figure");
		ExpectRejected(good, GAME, Figure(0) + 0x6c, pointer, "stats");
		ExpectRejected(good, GAME, Stats(0) + 0xc8, pointer, "person");
	}
	ExpectRejected<u32>(good, GAME, Figure(0) + 0x374, 0, "not there yet");
	ExpectRejected<u32>(good, GAME, Figure(0) + 0x374, 3, "on the way out");
	ExpectRejected<u32>(good, GAME, Stats(0) + 0xc8, Person(10), "nobody");
	ExpectRejected<u32>(good, GAME, Stats(0) + 0xc8, Person(1) + 4, "between two");
	ExpectRejected<s32>(good, GAME, Stats(0) + 0x40, 0, "no capacity");
	ExpectRejected<std::array<s32, 2>>(good, GAME, Stats(0) + 0x3c, {0, 0}, "nothing at all");
	ExpectRejected<s32>(good, GAME, Stats(0) + 0x40, 256, "too much capacity");
	ExpectRejected<s32>(good, GAME, Stats(0) + 0x3c, 64, "more than he can have");
	ExpectRejected<s32>(good, GAME, Stats(0) + 0x3c, -1, "less than nothing");
	ExpectRejected<s32>(good, GAME, Stats(0) + 0x44, 8, "more magic than he can have");
	ExpectRejected<s32>(good, GAME, Stats(0) + 0x44, -1, "less than no magic");
	ExpectRejected<s32>(good, GAME, Stats(0) + 0x48, 256, "too much magic");
	ExpectRejected<s32>(good, GAME, Stats(0) + 0x48, -1, "no such magic");
	ExpectRejected<s32>(good, GAME, SAVED + 0x1641c, -1, "debts");
	ExpectRejected<s32>(good, GAME, SAVED + 0x1641c, 10000000, "too rich");
}

TEST(KingdomHearts, GoesOnWithoutACompanion)
{
	const Frame whole = Playing().Read(GAME);
	for (const auto& [address, value] : {std::pair<u32, u32>{USED + 4, 0}, {Gauge(1) + 4, 0xfffffff0}, {Figure(1) + 0x6c, 0}, {Stats(1) + 0x3c, 49}, {Stats(1) + 0xc8, 0}})
	{
		GuestMemory mem = Playing();
		mem.Put(address, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Members], 5) << std::hex << address;
		for (u32 i = 0; i < HEARTS_MEMBER_SIZE; i++)
		{
			EXPECT_EQ(Member(f, 1, i), 0) << std::hex << address << " " << i;
			EXPECT_EQ(Member(f, 2, i), Member(whole, 2, i));
		}
	}
}

TEST(KingdomHearts, HasAnotherSceneWithOtherFaces)
{
	const s32 scene = Playing().Read(GAME)[Scene];
	EXPECT_GT(scene, 0);
	EXPECT_EQ(Playing().Read(GAME)[Scene], scene);
	for (const auto& [address, value] :
		{std::pair<u32, u32>{WORLD, 2}, {Figure(1) + 0x140, FaceAt(2)}, {Stats(1) + 0xc8, Person(3)}, {USED + 8, 0}})
	{
		GuestMemory mem = Playing();
		mem.Put(address, value);
		EXPECT_NE(mem.Read(GAME)[Scene], scene) << std::hex << address;
	}
	GuestMemory mem = Playing();
	mem.Put<u32>(ROOM, 2);
	mem.Put<s32>(Stats(0) + 0x3c, 5);
	EXPECT_EQ(mem.Read(GAME)[Scene], scene);
}

// ---- Its pictures ----

TEST(KingdomHearts, TakesTheNames)
{
	GuestMemory mem = Playing();
	for (u32 i = 0; i < HEARTS_NAMES + 10; i++)
		mem.Put<u32>(NAMES + i * 4, COMMANDS);
	const auto put = [&](u32 row, std::string_view text) {
		mem.Put<u32>(NAMES + row * 4, COMMANDS + row * 0x40);
		PutText(mem, COMMANDS + row * 0x40, text);
	};
	put(1, "Attack");
	put(17, "Cura");
	put(HEARTS_FIRST_ITEM + 1, "Potion");
	put(HEARTS_FIRST_ITEM + 0x64, "Ultima  Weapon #2");
	put(HEARTS_FIRST_ITEM + 0xff, "An item with a name that never ends");
	mem.Put<u32>(NAMES + 4 * 40, 0xfffffff0);
	const Collector out = Pictures(mem);
	const Picture* names = Find(out, "names");
	ASSERT_TRUE(names);
	const size_t rows = HEARTS_NAMES;
	std::vector<char> text;
	for (size_t i = 0; i + 1 < names->pixels.size(); i += 2)
	{
		const u32 value = names->pixels[i] << 16 | (names->pixels[i + 1] & 0xffff);
		text.insert(text.end(), reinterpret_cast<const char*>(&value), reinterpret_cast<const char*>(&value) + 4);
	}
	ASSERT_GE(text.size(), rows * 24);
	const auto row = [&](u32 i) { return std::string(&text[i * 24]); };
	EXPECT_EQ(row(1), "Attack");
	EXPECT_EQ(row(17), "Cura");
	EXPECT_EQ(row(HEARTS_FIRST_ITEM + 1), "Potion");
	EXPECT_EQ(row(HEARTS_FIRST_ITEM + 0x64), "Ultima Weapon 2");
	EXPECT_EQ(row(HEARTS_FIRST_ITEM + 0xff), "An item with a name tha");
	EXPECT_EQ(row(40), "");

	put(1, "Attacks");
	EXPECT_FALSE(Find(Pictures(mem), "names")) << "the table is not there yet";
}

TEST(KingdomHearts, TakesThePortraits)
{
	GuestMemory mem = Playing();
	const std::vector<u8> palette = LinearPalette(8);
	for (u32 i = 0; i < 3; i++)
	{
		const int width = i ? 48 : 192, height = i ? 48 : 64;
		const std::vector<u8> pixels = LinearPixels(width, height, 8);
		std::copy(palette.begin(), palette.end(), mem.Bytes().begin() + FaceAt(i) + 0x10);
		std::copy(pixels.begin(), pixels.end(), mem.Bytes().begin() + FaceAt(i) + 0x410);
	}
	Collector out = Pictures(mem);
	for (u32 i = 0; i < 3; i++)
	{
		const Picture* face = Find(out, "face" + std::to_string(i));
		ASSERT_TRUE(face) << i;
		ExpectMadeUpPicture(*face, i ? 48 : 192, i ? 48 : 64, 8);
	}

	mem.Put<u32>(Figure(1) + 0x140, 0xfffffff0);
	out = Pictures(mem);
	EXPECT_TRUE(Find(out, "face0") && Find(out, "face2"));
	EXPECT_FALSE(Find(out, "face1"));
	constexpr std::array<u32, 2> sizes[] = {{0, 64}, {192, 0}, {32, 64}, {64, 15}, {129, 129}, {513, 64}, {0x10000, 0x10000}, {0xffffffff, 64}};
	for (const auto& size : sizes)
	{
		mem.Put(FaceAt(0), size);
		EXPECT_FALSE(Find(Pictures(mem), "face0")) << size[0] << " " << size[1];
	}
	mem.Put<u32>(Figure(0) + 0x140, MEMORY_SIZE - 0x1000);
	mem.Put<std::array<u32, 2>>(MEMORY_SIZE - 0x1000, {64, 64});
	EXPECT_FALSE(Find(Pictures(mem), "face0")) << "it would end after the memory";
}

TEST(KingdomHearts, TakesTheNameOfTheWorld)
{
	GuestMemory mem = Playing();
	EXPECT_FALSE(Find(Pictures(mem), "title"));
	mem.Put<u32>(TITLE, TITLE_FILE);
	mem.Put<u32>(TITLE_FILE, 0x324d4954);
	mem.Put<u8>(TITLE_FILE + 0x23, 5);
	mem.Put<std::array<u16, 2>>(TITLE_FILE + 0x24, {104, 56});
	const std::vector<u8> pixels = LinearPixels(104, 56, 8), palette = LinearPalette(8);
	std::copy(pixels.begin(), pixels.end(), mem.Bytes().begin() + TITLE_FILE + 0x40);
	std::copy(palette.begin(), palette.end(), mem.Bytes().begin() + TITLE_FILE + 0x40 + 104 * 56);
	const Collector out = Pictures(mem);
	ASSERT_TRUE(Find(out, "title"));
	ExpectMadeUpPicture(*Find(out, "title"), 104, 56, 8);
	for (const auto& [address, value] : {std::pair<u32, u32>{TITLE, MEMORY_SIZE - 16}, {TITLE, 0xfffffff0}, {TITLE_FILE, 0}, {TITLE_FILE + 0x24, 104}, {TITLE_FILE + 0x20, 0}})
	{
		GuestMemory bad = mem;
		bad.Put(address, value);
		EXPECT_FALSE(Find(Pictures(bad), "title")) << std::hex << address;
	}
	constexpr u32 last = MEMORY_SIZE - 0x1000;
	std::copy_n(mem.Bytes().begin() + TITLE_FILE, 0x1000, mem.Bytes().begin() + last);
	mem.Put<u32>(TITLE, last);
	EXPECT_FALSE(Find(Pictures(mem), "title")) << "it would end after the memory";
}

TEST(KingdomHearts, TakesTheSignsOfTheMenus)
{
	GuestMemory mem = Playing();
	EXPECT_FALSE(Find(Pictures(mem), "menu"));
	mem.Put<u8>(MENU, 0xf3);
	ForceChecksum(std::span(mem.Bytes()).subspan(MENU, 0x8000), 0x390a7198);
	const Collector out = Pictures(mem);
	const Picture* menu = Find(out, "menu");
	ASSERT_TRUE(menu);
	EXPECT_EQ(menu->width, 256);
	EXPECT_EQ(menu->height, 256);
	EXPECT_EQ(menu->pixels[0], 0x33ffffffu);
	EXPECT_EQ(menu->pixels[1], 0xffffffff);
	EXPECT_EQ(menu->pixels[2], 0x00ffffff);
}

TEST(KingdomHearts, UnpacksTheLetteringFromTheDisc)
{
	Disc disc = MadeUpDisc();
	Collector out;
	ASSERT_TRUE(PublishDisc(GAME, disc.Reader(), out.Sink()));
	ASSERT_EQ(out.pictures.size(), 3u);
	const Picture& letters = out.pictures[0];
	EXPECT_EQ(letters.name, "letters");
	ASSERT_EQ(letters.pixels.size(), 256u * 120);
	EXPECT_EQ(letters.pixels[0], 0x00ffffff) << "the lower two bits";
	EXPECT_EQ(letters.pixels[1], 0xc4ffffff);
	EXPECT_EQ(letters.pixels[2], 0x54ffffff);
	EXPECT_EQ(letters.pixels[256], 0xc4ffffff) << "the sheet is twice as wide";
	EXPECT_EQ(letters.pixels[257], 0x00ffffff);
	EXPECT_EQ(letters.pixels[256 * 120 - 1], 0x54ffffff);
	const Picture& marks = out.pictures[1];
	EXPECT_EQ(marks.name, "marks");
	ASSERT_EQ(marks.pixels.size(), 68u * 32);
	EXPECT_EQ(marks.pixels[0], 0x30ffffff);
	EXPECT_EQ(marks.pixels[1], 0x00ffffff);
	EXPECT_EQ(marks.pixels[68 * 32 - 1], 0xffffffff);
	const Picture& words = out.pictures[2];
	EXPECT_EQ(words.name, "words");
	EXPECT_EQ(words.pixels[0], 0xffffffff);
	EXPECT_EQ(words.pixels[1], 0x88ffffff);
	EXPECT_EQ(words.pixels[2], 0x55ffffff);
	EXPECT_EQ(words.pixels[3], 0xaaffffff);
	for (size_t limit = 1; limit <= 2; limit++)
	{
		Collector few;
		few.limit = limit;
		PublishDisc(GAME, disc.Reader(), few.Sink());
		EXPECT_EQ(few.pictures.size(), limit) << "nobody wants the next one any more";
	}
}

TEST(KingdomHearts, StaysInsideOfADamagedFile)
{
	std::mt19937 random(1);
	for (int round = 0; round < 60; round++)
	{
		Disc disc = MadeUpDisc();
		constexpr struct
		{
			u32 sector, size, sum;
		} files[] = {{LETTERS, 16794, LETTERS_SUM}, {COMMAND, 52784, COMMAND_SUM}, {JOURNAL, 19745, JOURNAL_SUM}};
		const auto& [sector, size, sum] = files[round % 3];
		std::vector<u8>& file = disc.At(sector);
		// Damage to its end, where it begins to be read, and then the right sum again.
		for (int i = 0; i < 1 + round % 7; i++)
			file[size - 1 - random() % (round < 20 ? 8 : 200)] = static_cast<u8>(random());
		ForceChecksumAtTheStart(std::span(file).first(size), sum);
		Collector out;
		PublishDisc(GAME, disc.Reader(), out.Sink());
		for (const Picture& p : out.pictures)
			EXPECT_EQ(p.pixels.size(), size_t(p.width) * p.height);
	}
	Disc other = MadeUpDisc();
	other.At(LETTERS)[100] ^= 1;
	Collector out;
	PublishDisc(GAME, other.Reader(), out.Sink());
	EXPECT_FALSE(Find(out, "letters")) << "another disc";
}

TEST(KingdomHearts, EndsWhereAPackedFileEnds)
{
	// Each says that there is far more in it, so all of it is read. It begins with the mark, or with the mark and how far.
	for (const std::array<u8, 2>& first : {std::array<u8, 2>{0xa5, 0x11}, {5, 0xa5}, {0x11, 0x11}})
	{
		Disc disc = MadeUpDisc();
		const std::span<u8> file = std::span(disc.At(LETTERS)).first(16794);
		std::fill(file.begin(), file.end(), 0x11);
		std::copy(first.begin(), first.end(), file.begin());
		file[16794 - 4] = 0xff;
		file[16794 - 1] = 0xa5;
		ForceChecksumAtTheStart(file, LETTERS_SUM, 8);
		ASSERT_EQ(std::count(file.begin() + 2, file.end(), 0xa5), 1) << "only as the mark";
		Collector out;
		PublishDisc(GAME, disc.Reader(), out.Sink());
		EXPECT_FALSE(Find(out, "letters"));
	}
}

TEST(KingdomHearts, StaysInsideOfTheMemory)
{
	std::mt19937 random(2);
	constexpr u32 places[] = {STATE, WORLD, ROOM, TITLE, AREAS + 0x18, AREA_TEXTS, AREA_TEXTS + 0x18, Gauge(0) + 4, Gauge(1) + 4, Figure(0) + 0x6c, Figure(0) + 0x140,
		Figure(2) + 0x140, Stats(0) + 0xc8, Stats(1) + 0xc8, SPELLS + 0x1c + 0xc, SPELLS + 3 * 0x1c + 0xc, NAMES + 4, NAMES + 400, FOE, FOE + 0xc, FaceAt(0), FaceAt(0) + 4,
		SHORTCUTS, SAVED + 0x85c, Person(0) + 0x18, Person(0) + 0x20};
	constexpr u32 values[] = {0, 1, 4, 0x01ffffff, 0x01fffffc, 0x01fffff0, 0x02000000, 0x7fffffff, 0x80000000, 0xfffffffc, 0xffffffff};
	GuestMemory mem = Playing();
	const std::vector<u8> before = mem.Bytes();
	for (int round = 0; round < 400; round++)
	{
		std::vector<std::pair<u32, u32>> changed;
		for (int i = 0; i < 3; i++)
		{
			const u32 at = places[random() % std::size(places)];
			changed.emplace_back(at, 0);
			mem.Put(at, random() % 4 ? values[random() % std::size(values)] : random());
		}
		mem.Read(GAME);
		if (round % 8 == 0)
			Pictures(mem);
		for (const auto& [at, unused] : changed)
			std::copy_n(before.begin() + at, 4, mem.Bytes().begin() + at);
	}
}

// ---- The game's own gauges ----

namespace
{
	constexpr u32 OWN_PLACES = 0x44df50, SECOND_PLACE = 0x44df80, THIRD_PLACE = 0x44dfc0, FOE_PARTS = 0x456b18, FOE_PART_SIZE = 0xc0;
	constexpr s32 FOE_ROWS[] = {0, 2, 2, 2, 0, 2, 4, 4, 4, 4, 4, 3, 0, 2};

	GuestMemory WithItsDisplay()
	{
		GuestMemory mem = Playing();
		mem.Put<s32>(OWN_PLACES, 24);
		mem.Put<s32>(OWN_PLACES + 0x10, 0);
		mem.Put<s32>(OWN_PLACES + 0x20, 0);
		mem.Put<s32>(SECOND_PLACE, 0);
		mem.Put<s32>(THIRD_PLACE, 68);
		for (u32 i = 0; i < std::size(FOE_ROWS); i++)
			mem.Put<s32>(FOE_PARTS + i * FOE_PART_SIZE + 4, FOE_ROWS[i]);
		return mem;
	}
} // namespace

TEST(KingdomHearts, ItsGaugesLeaveTheScreen)
{
	constexpr u32 own = Bit(Item::Health) | Bit(Item::Magic), party = Bit(Item::Party), foe = Bit(Item::Foe);
	ExpectTheReaderDoesNotNotice(GAME, WithItsDisplay().Bytes());
	GuestMemory mem = WithItsDisplay(), expected = WithItsDisplay();
	const std::vector<u8> before = mem.Bytes();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), own, false));
	for (u32 length = 0; length < 3; length++)
		expected.Put<s32>(OWN_PLACES + length * 0x10, 1500);
	EXPECT_EQ(mem.Bytes(), expected.Bytes());
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), own | party, false));
	expected.Put<s32>(SECOND_PLACE, 1500);
	expected.Put<s32>(THIRD_PLACE, 1500);
	EXPECT_EQ(mem.Bytes(), expected.Bytes());
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), own | party | foe, false));
	for (u32 i = 0; i < std::size(FOE_ROWS); i++)
		expected.Put<s32>(FOE_PARTS + i * FOE_PART_SIZE + 4, 1500);
	EXPECT_EQ(mem.Bytes(), expected.Bytes());
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), own | party | foe, false));
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), before);

	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), Bit(Item::Health), false)) << "the magic is in the same gauge";
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), own | party | foe, true)) << "hardcore";
	EXPECT_TRUE(AfterLoading().Update(GAME, expected.Bytes(), 0, false)) << "saved without them";
	EXPECT_EQ(expected.Bytes(), before);
}

TEST(KingdomHearts, ItsGaugesComeBackWhenThereIsNoPanel)
{
	ExpectItemsComeBackWithout(GAME, WithItsDisplay().Bytes(), SECOND_PLACE, 7);
	ExpectItemsComeBackWithout(GAME, WithItsDisplay().Bytes(), FOE_PARTS + 4, 7);
}

TEST(KingdomHearts, ItsGaugesAreLeftAloneWhenTheyLookDifferent)
{
	for (const u32 address : {OWN_PLACES, OWN_PLACES + 0x10, OWN_PLACES + 0x20, SECOND_PLACE, THIRD_PLACE, FOE_PARTS + 4, FOE_PARTS + 13 * FOE_PART_SIZE + 4})
	{
		GuestMemory mem = WithItsDisplay();
		mem.Put<s32>(address, 1);
		const std::vector<u8> before = mem.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ~Bit(Item::Other), false)) << std::hex << address;
		EXPECT_EQ(mem.Bytes(), before) << std::hex << address;
	}
}
