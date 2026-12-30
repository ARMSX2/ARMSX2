// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "panels/DevilMayCry2/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <algorithm>
#include <bit>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::DevilMayCry2;
	constexpr u32 HUNTER = 0x56f760, WORK = 0x570b30, WORK_POINTER = 0x53d610, ROOM = 0x570338, STORY = 0x570234, OWNED = 0x56fd70;
	constexpr u32 THINGS = WORK + 0x80, VISITED = WORK + 0x11e, GAUGE = 0x900000, FOE = 0x1200000;

	void Visit(GuestMemory& mem, std::initializer_list<u32> rooms)
	{
		for (const u32 room : rooms)
			mem.Bytes()[VISITED + room / 8] |= 1 << room % 8;
	}

	/// The entries of a map's table of rooms, and one behind the last.
	template <size_t SIZE>
	void PutRooms(GuestMemory& mem, u32 at, const std::vector<std::array<s8, SIZE>>& entries)
	{
		for (u32 i = 0; i < entries.size(); i++)
			mem.Put(at + i * SIZE, entries[i]);
		mem.Put<s8>(at + entries.size() * SIZE, -1);
	}

	/// Dante in the third mission.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put<u32>(WORK_POINTER, WORK);
		mem.Put<u8>(WORK + 0x15, 1);
		mem.Put<u8>(WORK + 0x12, 2);
		mem.Put<u8>(WORK + 0x10, 2);
		mem.Put<u8>(ROOM, 25);
		mem.Put<s16>(HUNTER + 0x100, 4200);
		mem.Put<s16>(HUNTER + 0x104, 5000);
		mem.Put<s16>(HUNTER + 0x42e, 1800);
		mem.Put<s16>(HUNTER + 0x432, 3600);
		mem.Put<u8>(HUNTER + 0x3fc, 1);
		mem.Put<u8>(HUNTER + 0x3fd, 2);
		mem.Put(HUNTER + 0x429, std::array<u8, 3>{0, 3, 1});
		mem.Put<s32>(WORK + 0x78, 999999);
		mem.Put<u8>(THINGS + 1, 99);
		mem.Put<u8>(THINGS + 47, 7);
		mem.Put(OWNED, std::array<u8, 2>{0x1b, 0xfe}); // the upper bits mean nothing
		mem.Put(OWNED + 6, std::array<u8, 8>{1, 2, 3, 4, 5, 6, 7, 8});
		mem.Put<u8>(0x5719eb, 0xff);
		using Part = std::array<s8, 12>;
		PutRooms<12>(mem, 0x46fdd0, {Part{0, 0, 22, 32, 33, 23, 24, -1}, Part{0, 1, 25, 26, 37, -1}, Part{1, 2, 40, 25, -1}, Part{0, 9, 0, -1}, Part{0, 3, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}});
		Visit(mem, {25, 22, 11, 40});
		return mem;
	}

	std::vector<s32> PointsOf(const Frame& f, u32 from, u32 count) { return {&f[Points + from], &f[Points + from] + count}; }
	using Values = std::vector<s32>;
	Values AreasOf(const Frame& f)
	{
		Values areas;
		for (u32 i = 0; i < HUNTER_AREAS; i++)
			areas.push_back(f[Points + HUNTER_AREA] >> i * 2 & 3);
		return areas;
	}
} // namespace

TEST(DevilMayCry2, ReadsWhatOneHas)
{
	const Frame f = Playing().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 4200);
	EXPECT_EQ(f[Capacity], 5000);
	EXPECT_EQ(f[Magic], 1800);
	EXPECT_EQ(f[MagicCap], 3600);
	EXPECT_EQ(f[Triggered], 0);
	EXPECT_EQ(f[Money], 999999);
	EXPECT_EQ(f[Equipped], 1);
	EXPECT_EQ(f[Held], 2);
	EXPECT_EQ(f[Weapons], 0xeb);
	EXPECT_EQ(f[Style], 0);
	EXPECT_EQ(f[TimeLeft], -1);
	EXPECT_EQ(f[Foe], 0);
	EXPECT_EQ(f[FoeCapacity], 0);
	EXPECT_EQ(f[InMenu], 0);
	EXPECT_EQ([&] {
		GuestMemory halted = Playing();
		halted.Put<u8>(WORK + 0xd, 1);
		return halted.Read(GAME)[InMenu];
	}(), 0);
	EXPECT_EQ(f[Scene], 2);
	EXPECT_EQ(f[Points + 0], 0);
	EXPECT_EQ(f[Points + 1], 99);
	EXPECT_EQ(f[Points + 47], 7);
	EXPECT_EQ(PointsOf(f, HUNTER_HEART, HUNTER_HEARTS), (Values{0, 3, 1}));
	EXPECT_EQ(PointsOf(f, HUNTER_LEVEL, HUNTER_LEVELS), (Values{1, 2, 3, 4, 5, 6, 7, 8}));

	GuestMemory other = Playing();
	other.Put<u8>(HUNTER + 0x428, 2);
	other.Put<u8>(HUNTER + 0x42a, 4);
	other.Put<u8>(WORK + 0xd, 3);
	other.Put<s16>(HUNTER + 0x100, -20);
	const Frame g = other.Read(GAME);
	EXPECT_EQ(g[Triggered], 2);
	EXPECT_EQ(g[Points + HUNTER_HEART + 1], 0) << "there is no such heart";
	EXPECT_EQ(g[InMenu], 1);
	EXPECT_EQ(g[Health], 0);
}

TEST(DevilMayCry2, KnowsWhomOnePlays)
{
	struct One
	{
		u8 who;
		s32 map, person, swords;
	};
	for (const One& one : {One{0, 2, 0, 0}, {1, 22, 1, 1}, {2, 2, 2, 2}, {3, 22, 1, 1}, {4, 2, 0, 0}, {5, 22, 1, 1}, {6, 2, 0, 3}})
	{
		GuestMemory mem = Playing();
		mem.Put(WORK + 1, one.who);
		EXPECT_EQ(mem.Read(GAME)[Scene], one.map | one.person << HUNTER_PERSON_SHIFT | one.swords << HUNTER_SWORDS_SHIFT) << u32(one.who);
	}
	GuestMemory mem = Playing();
	mem.Put<s8>(WORK + 0x10, -1);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Scene], 19) << "no mission";
	EXPECT_EQ(f[Room], -1);
}

TEST(DevilMayCry2, HasNothingOutsideThePlay)
{
	const auto rejects = [](u32 address, auto value) {
		GuestMemory mem = Playing();
		mem.Put(address, value);
		return mem.Read(GAME)[Valid] == 0;
	};
	EXPECT_TRUE(rejects(WORK_POINTER, 0u));
	EXPECT_TRUE(rejects(WORK_POINTER, 0x7fffffffu));
	EXPECT_TRUE(rejects(WORK + 0x15, u8(0)));
	EXPECT_FALSE(rejects(WORK + 0xd, u8(3)));
	EXPECT_FALSE(rejects(WORK + 0x12, u8(0)));
	GuestMemory before = Playing();
	before.Put<u8>(WORK + 0xd, 3);
	before.Put<u8>(WORK + 0x12, 0);
	EXPECT_EQ(before.Read(GAME)[Valid], 0) << "the game says which mission comes";
	EXPECT_TRUE(rejects(HUNTER + 0x104, s16(0)));
	EXPECT_TRUE(rejects(HUNTER + 0x104, s16(20001)));
	EXPECT_FALSE(rejects(HUNTER + 0x104, s16(20000)));
	EXPECT_TRUE(rejects(HUNTER + 0x100, s16(5001)));
	EXPECT_FALSE(rejects(HUNTER + 0x100, s16(5000)));
	EXPECT_TRUE(rejects(HUNTER + 0x42e, s16(-1)));
	EXPECT_TRUE(rejects(HUNTER + 0x42e, s16(3601)));
	EXPECT_FALSE(rejects(HUNTER + 0x42e, s16(3600)));
	EXPECT_TRUE(rejects(HUNTER + 0x432, s16(20001)));
	EXPECT_TRUE(rejects(WORK + 0x78, s32(-1)));
	EXPECT_TRUE(rejects(WORK + 0x78, s32(1000000000)));
	EXPECT_TRUE(rejects(WORK + 1, u8(10)));
	EXPECT_TRUE(rejects(HUNTER + 0x3fc, u8(4)));
	EXPECT_TRUE(rejects(HUNTER + 0x3fd, u8(4)));
	EXPECT_TRUE(rejects(WORK + 0x10, s8(18)));
	EXPECT_FALSE(rejects(WORK + 0x10, s8(17)));

	GuestMemory none = Playing();
	none.Put<s16>(HUNTER + 0x100, 0);
	none.Put<s16>(HUNTER + 0x104, 0);
	EXPECT_EQ(none.Read(GAME)[Valid], 0) << "no vitality at all";

	GuestMemory hers = Playing();
	hers.Put<u8>(WORK + 1, 1);
	hers.Put<s8>(WORK + 0x10, 13);
	EXPECT_EQ(hers.Read(GAME)[Scene] & 0xff, 33);
	hers.Put<s8>(WORK + 0x10, 14);
	EXPECT_EQ(hers.Read(GAME)[Valid], 0) << "she has fewer missions";
}

TEST(DevilMayCry2, LightsThePartsOfTheMapByTheirRooms)
{
	GuestMemory mem = Playing();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Room], 0);
	EXPECT_EQ(AreasOf(f), (Values{1, 2, 0, 1, 0, 0, 0, 0, 0, 0})) << "the third part belongs to another view";

	mem.Put<u8>(ROOM, 40);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Room], 1);
	EXPECT_EQ(AreasOf(f), (Values{0, 0, 2, 0, 0, 0, 0, 0, 0, 0}));

	mem.Put<u8>(ROOM, 32);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Room], 0);
	EXPECT_EQ(AreasOf(f), (Values{1, 1, 0, 1, 0, 0, 0, 0, 0, 0})) << "the game has not noted this room yet";

	mem.Put<u8>(ROOM, 60);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Room], -1) << "a room without a map";
	EXPECT_EQ(AreasOf(f), Values(HUNTER_AREAS));
}

TEST(DevilMayCry2, LightsThePartsOfTheMapByAListOfRooms)
{
	using Entry = std::array<s8, 4>;
	GuestMemory mem = Playing();
	mem.Put<u8>(WORK + 0x10, 1);
	PutRooms<4>(mem, 0x46fdb0, {Entry{58, 0, 0, 1}, Entry{64, 0, 1, 3}, Entry{70, 0, 2, 1}, Entry{65, 0, 5, 2}, Entry{66, 1, 9, 1}, Entry{67, 0, 9, 9}, Entry{68, 0, -2, 3}});
	mem.Put<u8>(ROOM, 70);
	Visit(mem, {58, 64, 70, 66});
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Scene], 1);
	EXPECT_EQ(f[Room], 0);
	EXPECT_EQ(AreasOf(f), (Values{1, 1, 2, 1, 0, 0, 0, 0, 0, 0})) << "where one is counts more than where one has been";
	mem.Put<u8>(ROOM, 64);
	EXPECT_EQ(AreasOf(mem.Read(GAME)), (Values{1, 2, 2, 2, 0, 0, 0, 0, 0, 0}));
	mem.Put<u8>(ROOM, 66);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Room], 1);
	EXPECT_EQ(AreasOf(f), (Values{0, 0, 0, 0, 0, 0, 0, 0, 0, 2}));

	Visit(mem, {67, 68});
	mem.Put<u8>(ROOM, 58);
	EXPECT_EQ(AreasOf(mem.Read(GAME)), (Values{2, 1, 1, 1, 0, 0, 0, 0, 0, 1})) << "no part before the first or behind the last";
}

TEST(DevilMayCry2, GoesByTheStoryInSomeRooms)
{
	using Entry = std::array<s8, 4>;
	for (const auto& [who, mission, table] : std::initializer_list<std::tuple<u8, u8, u32>>{{0, 15, 0x46ff60}, {1, 11, 0x470110}})
	{
		GuestMemory mem = Playing();
		mem.Put<u8>(WORK + 1, who);
		mem.Put<u8>(WORK + 0x10, mission);
		PutRooms<4>(mem, table, {Entry{0, 0, 0, 1}, Entry{3, 1, 2, 1}, Entry{3, 4, 5, 1}, Entry{7, 6, 1, 1}});
		Visit(mem, {0, 3, 7});
		mem.Put<u8>(ROOM, 3);
		for (const auto& [story, view] : {std::pair<u32, s32>{0, 1}, {0x2000, 2}, {0x4000, 3}, {0x6000, 3}, {0x8000, 4}, {0xe000, 4}})
		{
			mem.Put(STORY, story);
			EXPECT_EQ(mem.Read(GAME)[Room], view) << std::hex << story;
		}
		EXPECT_EQ(AreasOf(mem.Read(GAME)), (Values{0, 0, 0, 0, 0, 2, 0, 0, 0, 0}));
		for (const u32 room : {2, 4, 5, 6, 12, 13, 14, 15, 19})
		{
			mem.Put<u8>(ROOM, room);
			EXPECT_EQ(mem.Read(GAME)[Room], 4) << room;
		}
		for (const auto& [room, view] : {std::pair<u8, s32>{0, 0}, {7, 6}, {1, -1}, {11, -1}, {16, -1}})
		{
			mem.Put(ROOM, room);
			EXPECT_EQ(mem.Read(GAME)[Room], view) << u32(room);
		}
	}
}

TEST(DevilMayCry2, SomeMapsHaveNoRooms)
{
	for (const auto& [who, mission] : {std::pair<u8, u8>{0, 7}, {0, 12}, {0, 14}, {1, 8}, {1, 10}})
	{
		GuestMemory mem = Playing();
		mem.Put(WORK + 1, who);
		mem.Put(WORK + 0x10, mission);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Room], 0);
		EXPECT_EQ(AreasOf(f), (Values{2, 0, 0, 0, 0, 0, 0, 0, 0, 0}));
	}
	for (const auto& [who, mission] : {std::pair<u8, u8>{0, 13}, {1, 9}})
	{
		GuestMemory mem = Playing();
		mem.Put(WORK + 1, who);
		mem.Put(WORK + 0x10, mission);
		EXPECT_EQ(mem.Read(GAME)[Room], 0);
		mem.Put<u8>(ROOM, 0x2a);
		EXPECT_EQ(mem.Read(GAME)[Room], 1);
		mem.Put<u8>(ROOM, 1);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Room], -1);
		EXPECT_EQ(AreasOf(f), Values(HUNTER_AREAS));
	}
	GuestMemory last = Playing();
	last.Put<u8>(WORK + 0x10, 17);
	EXPECT_EQ(last.Read(GAME)[Room], -1);
}

TEST(DevilMayCry2, EndsAListOfRoomsThatHasNoEnd)
{
	GuestMemory mem = Playing();
	std::fill_n(mem.Bytes().begin() + 0x46fdd0, 0x2000, u8(3));
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	mem.Put<u8>(WORK + 0x10, 1);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

TEST(DevilMayCry2, ReadsTheBarOfAGreatFoe)
{
	GuestMemory mem = Playing();
	mem.Put<u8>(0x571a08, 1);
	mem.Put(0x571a0c, GAUGE);
	mem.Put(GAUGE + 0x68, FOE);
	mem.Put<u8>(FOE + 1, 3);
	mem.Put<s16>(FOE + 0x100, 700);
	mem.Put<s16>(FOE + 0x104, 1200);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[FoeHealth], 700);
	EXPECT_EQ(f[FoeCapacity], 1200);
	EXPECT_EQ(f[Foe], 4);

	const auto with = [&](u32 address, auto value) {
		GuestMemory other = mem;
		other.Put(address, value);
		return other.Read(GAME);
	};
	EXPECT_EQ(with(0x571a08, u8(2))[FoeCapacity], 0) << "it is fading";
	EXPECT_EQ(with(0x571a0c, 0u)[FoeCapacity], 0);
	GuestMemory low = mem;
	low.Put(0x571a0c, 0u);
	low.Put(0x68, FOE);
	EXPECT_EQ(low.Read(GAME)[FoeCapacity], 0) << "no gauge at address 0";
	low.Put(0x68, 0u);
	low.Put<s16>(0x100, 5);
	low.Put<s16>(0x104, 9);
	EXPECT_EQ(low.Read(GAME)[FoeCapacity], 0) << "and no foe";
	GuestMemory less = mem;
	less.Put<s16>(FOE + 0x100, -6);
	less.Put<s16>(FOE + 0x104, -5);
	EXPECT_EQ(less.Read(GAME)[FoeCapacity], 0);
	EXPECT_EQ(with(0x571a0c, 0x7ffffffcu)[FoeCapacity], 0);
	EXPECT_EQ(with(GAUGE + 0x68, 0u)[FoeCapacity], 0);
	EXPECT_EQ(with(GAUGE + 0x68, 0x7ffffffcu)[FoeCapacity], 0);
	EXPECT_EQ(with(FOE + 0x100, s16(1201))[FoeCapacity], 0);
	EXPECT_EQ(with(FOE + 0x100, s16(1200))[FoeHealth], 1200);
	EXPECT_EQ(with(FOE + 0x100, s16(-5))[FoeHealth], 0);
	EXPECT_EQ(with(FOE + 0x100, s16(-5))[FoeCapacity], 1200);
	EXPECT_EQ(with(FOE + 0x104, s16(0))[FoeCapacity], 0);
	EXPECT_EQ(with(FOE + 1, u8(56))[Foe], 57);
	EXPECT_EQ(with(FOE + 1, u8(57))[Foe], 0);

	for (const auto& [kind, variant, name] : std::initializer_list<std::array<u8, 3>>{{8, 0, 9}, {8, 1, 56}, {8, 2, 9}, {31, 0, 32}, {31, 1, 57}, {31, 3, 57}, {31, 2, 32}, {9, 1, 10}})
	{
		mem.Put(FOE + 1, kind);
		mem.Put(FOE + 2, variant);
		EXPECT_EQ(mem.Read(GAME)[Foe], name) << u32(kind) << " " << u32(variant);
	}
}

TEST(DevilMayCry2, ReadsTheClockAndTheWord)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(0x570288, 60 * 83 + 30);
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], -1);
	mem.Put<u8>(WORK + 0xea, 1);
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], 8350);
	mem.Put<u32>(0x570288, 100 * 60 * 60 - 60);
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], 599900);
	mem.Put<u32>(0x570288, 100 * 60 * 60);
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], -1);

	mem.Put(HUNTER + 0x534, 12.f);
	for (const auto& [word, style] : {std::pair<u8, s32>{0, 1}, {4, 5}, {5, 0}, {0xff, 0}})
	{
		mem.Put(0x5719eb, word);
		EXPECT_EQ(mem.Read(GAME)[Style], style) << u32(word);
	}
	mem.Put<u8>(0x5719eb, 2);
	mem.Put(HUNTER + 0x534, 0.f);
	EXPECT_EQ(mem.Read(GAME)[Style], 0) << "its time is over";
}

// ---- The game's own gauges ----

namespace
{
	struct Jump
	{
		u32 at, shown;
		Item item;
	};
	constexpr Jump JUMPS[] = {{0x2094f4, 0x10600007, Item::Health}, {0x20a7bc, 0x1060000b, Item::Weapon}, {0x20ad00, 0x1060000f, Item::Money},
		{0x20b574, 0x106000ad, Item::Foe}, {0x20cff0, 0x10600093, Item::Clock}, {0x20cbec, 0x10600094, Item::Style}};

	GuestMemory WithGauges()
	{
		GuestMemory mem = Playing();
		for (const Jump& jump : JUMPS)
			mem.Put(jump.at, jump.shown);
		return mem;
	}

	u32 WordAt(const std::vector<u8>& memory, u32 address)
	{
		u32 word;
		std::memcpy(&word, &memory[address], sizeof(word));
		return word;
	}
} // namespace

TEST(DevilMayCry2, TakesTheJumpsPastItsGauges)
{
	ExpectTheReaderDoesNotNotice(GAME, WithGauges().Bytes());
	for (const Jump& one : JUMPS)
	{
		std::vector<u8> memory = WithGauges().Bytes();
		OwnDisplay display;
		ASSERT_TRUE(display.Update(GAME, memory, Bit(one.item) | (one.item == Item::Health ? Bit(Item::Magic) : 0), false));
		for (const Jump& jump : JUMPS)
			EXPECT_EQ(WordAt(memory, jump.at), jump.item == one.item ? 0x10000000 | (jump.shown & 0xffff) : jump.shown) << std::hex << jump.at;
	}
	// The two bars hang together.
	std::vector<u8> memory = WithGauges().Bytes();
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, memory, Bit(Item::Health), false));

	GuestMemory other = WithGauges();
	other.Put<u32>(0x20ad00, 0);
	EXPECT_FALSE(display.Update(GAME, other.Bytes(), ~0u, false)) << "another program";
	EXPECT_EQ(WordAt(other.Bytes(), 0x2094f4), 0x10600007u);

	// A state that was saved with them off.
	other = WithGauges();
	for (const Jump& jump : JUMPS)
		other.Put(jump.at, 0x10000000 | (jump.shown & 0xffff));
	OwnDisplay loaded = AfterLoading();
	EXPECT_TRUE(loaded.Update(GAME, other.Bytes(), 0, false));
	EXPECT_EQ(other.Bytes(), WithGauges().Bytes());
}

// ---- Pictures ----

namespace
{
	using Data = std::vector<u8>;

	template <typename T>
	void Append(Data& data, T value)
	{
		const u8* const bytes = reinterpret_cast<const u8*>(&value);
		data.insert(data.end(), bytes, bytes + sizeof(value));
	}

	/// Puts words of 16 bits into the game's form. A pair stands for that many words from so far back.
	class Packer
	{
	public:
		void Word(u16 value) { Add(false, {value}); }
		void Copy(u32 count, u32 back)
		{
			if (count > 0 && count < 32)
				Add(true, {static_cast<u16>(count << 11 | back)});
			else
				Add(true, {static_cast<u16>(back), static_cast<u16>(count)});
		}
		void Words(const Data& data)
		{
			for (size_t i = 0; i < data.size(); i += 2)
				Word(static_cast<u16>(data[i] | (i + 1 < data.size() ? data[i + 1] << 8 : 0)));
		}
		Data Done()
		{
			Copy(0, 0);
			return m_out;
		}

	private:
		void Add(bool copy, std::initializer_list<u16> words)
		{
			if (m_bit == 0)
			{
				m_flags = m_out.size();
				Append<u16>(m_out, 0);
				m_bit = 0x8000;
			}
			if (copy)
			{
				m_out[m_flags] |= m_bit & 0xff;
				m_out[m_flags + 1] |= m_bit >> 8;
			}
			m_bit >>= 1;
			for (const u16 word : words)
				Append(m_out, word);
		}

		Data m_out;
		size_t m_flags = 0;
		u32 m_bit = 0;
	};

	/// A picture of one colour, 16 by 8, with the longer header or not.
	Data PictureOf(u8 colour, bool longer = false)
	{
		Data data;
		Append<u32>(data, 0x324d4954);
		Append<u32>(data, longer ? 0x10104 : 4);
		data.resize(longer ? 0x80 : 0x10);
		const size_t header = longer ? 0x80 : 0x30, start = data.size();
		data.resize(start + header);
		const auto put = [&](size_t at, auto value) { std::memcpy(&data[start + at], &value, sizeof(value)); };
		put(8, u32(64));
		put(12, u16(header));
		put(19, u8(4));
		put(20, u16(16));
		put(22, u16(8));
		data.resize(data.size() + 64);
		Append<u32>(data, 0x80000000 | colour);
		data.resize(data.size() + 60);
		return data;
	}

	/// A file with these pictures, or with something else in the place of one.
	Data FileOf(const std::vector<Data>& parts)
	{
		Data list, body;
		Append<u32>(list, 0x4f4d4f4d);
		Append<u32>(list, u32(parts.size()));
		for (const Data& part : parts)
		{
			Append<u32>(list, u32(8 + parts.size() * 8 + body.size()));
			Append<u32>(list, u32(part.size()));
			body.insert(body.end(), part.begin(), part.end());
		}
		list.insert(list.end(), body.begin(), body.end());
		return list;
	}

	Data Packed(const Data& data)
	{
		Packer packer;
		packer.Words(data);
		return packer.Done();
	}

	struct File
	{
		u32 sector, size, crc;
		u32 parts;
	};
	constexpr File GAUGES = {1699520, 189972, 0xe87e893a, 12}, MISSION = {1696841, 67684, 0x9fc7d85e, 3}, MAP = {1782295, 80164, 0x02b3d7ea, 4};
	constexpr File SWORDS = {1781458, 160368, 0x77ae1c05, 5}, GUNS = {1781792, 142022, 0x810cd8b8, 5}, AMULET = {1781364, 190928, 0x08b19b1c, 5};
	constexpr File THINGS_FILE = {1782139, 83324, 0x430a6a47, 5};
	constexpr u32 TABLES = 1263992, TABLES_AT = 0x46ef00;

	void PutFile(Disc& disc, const File& file, Data data)
	{
		auto& bytes = disc.Add(file.sector, (file.size + 2047) / 2048 * 2048);
		std::ranges::copy(data, bytes.begin());
		ForceChecksum(std::span(bytes).first(file.size), file.crc);
	}

	/// What the page gets for the third mission. Each file has pictures with colours that say which one it is.
	Disc TheDisc(const std::vector<std::pair<const File*, Data>>& others = {})
	{
		Disc disc;
		u8 first = 0;
		for (const File* file : {&GAUGES, &MISSION, &MAP, &SWORDS, &GUNS, &AMULET, &THINGS_FILE})
		{
			first += 16;
			const auto other = std::ranges::find(others, file, &std::pair<const File*, Data>::first);
			std::vector<Data> parts;
			for (u32 i = 0; i < file->parts; i++)
				parts.push_back(PictureOf(first + i, i % 2));
			PutFile(disc, *file, other != others.end() ? other->second : Packed(FileOf(parts)));
		}

		auto& tables = disc.Add(TABLES, 4096);
		const auto put = [&](u32 address, auto value) { std::memcpy(&tables[address - TABLES_AT], &value, sizeof(value)); };
		put(0x46f230 + 2, s8(1));
		put(0x46fcd0 + 2 * 4, 0x46f350u);
		put(0x46f350, std::array<u8, 14>{0, 0, 0, 0, 0, 100, 206, 0, 215, 0, 58, 0, 7, 1});
		put(0x46f35e, std::array<u8, 14>{3, 0, 1, 2, 200, 64, 124, 0, 218, 0, 8, 1, 0, 0});
		put(0x46f36c, s16(-1));
		// The next one has no title, and its list goes beyond the tables. The one after it has no end.
		put(0x46f230 + 3, s8(-1));
		put(0x46fcd0 + 3 * 4, TABLES_AT + 3680 - 7);
		put(0x46fcd0 + 4 * 4, TABLES_AT);
		ForceChecksum(std::span(tables).first(3680), 0xa12e6f49);
		return disc;
	}

	Collector FromDisc(Disc disc, s32 scene = 2, size_t limit = SIZE_MAX)
	{
		Collector out{.limit = limit};
		PublishDisc(GAME, disc.Reader(), out.Sink(), scene);
		return out;
	}

	std::string NamesOf(const Collector& out)
	{
		std::string names;
		for (const Picture& p : out.pictures)
			names += p.name + " ";
		return names;
	}
	constexpr const char* ALL = "gauges rounds words glow1 glow2 glow3 glow4 mission pieces maptitle mapback map0 map1 swords gunnames guns ground amulet hearts crescents things names ";
} // namespace

TEST(DevilMayCry2, HasThePicturesOfTheMission)
{
	const Collector out = FromDisc(TheDisc());
	ASSERT_EQ(NamesOf(out), ALL);
	const u8 colours[] = {17, 19, 21, 22, 23, 24, 20, 32, 0, 48, 49, 50, 51, 65, 81, 82, 96, 98, 99, 100, 112, 113};
	for (u32 i = 0; i < std::size(colours); i++)
	{
		if (out.pictures[i].name == "pieces")
			continue;
		EXPECT_EQ(out.pictures[i].width, 16);
		EXPECT_EQ(out.pictures[i].height, 8);
		EXPECT_EQ(out.pictures[i].pixels[0], 0xff000000 | colours[i] << 16) << out.pictures[i].name;
	}

	const auto rows = [](const Collector& all) {
		const Picture& pieces = all.pictures.at(8);
		EXPECT_EQ(pieces.name, "pieces");
		EXPECT_EQ(pieces.width, 18);
		std::vector<float> values;
		for (size_t i = 0; i < pieces.pixels.size(); i += 2)
			values.push_back(std::bit_cast<float>(pieces.pixels[i] << 16 | (pieces.pixels[i + 1] & 0xffff)));
		return values;
	};
	EXPECT_EQ(rows(FromDisc(TheDisc(), 3)), (std::vector<float>{-1, 0, 0, 0, 0, 0, 0, 0, 0}));
	EXPECT_EQ(rows(FromDisc(TheDisc(), 4)).size(), 9u * 33);
	EXPECT_EQ(rows(out), (std::vector<float>{1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 100, 206, 215, 58, 263, 3, 1, 2, 200, 64, 124, 218, 264, 0}));
}

TEST(DevilMayCry2, HasThePicturesOfThePerson)
{
	// The files of the others are not on this disc, so what is missing says which ones are wanted.
	EXPECT_EQ(NamesOf(FromDisc(TheDisc(), 2 | 1 << HUNTER_PERSON_SHIFT)), "") << "the gauges of the second one";
	Disc disc = TheDisc();
	PutFile(disc, {1699613, 190076, 0x6cfc87a3, 0}, Packed(FileOf(std::vector<Data>(9, PictureOf(9)))));
	EXPECT_EQ(NamesOf(FromDisc(disc, 2 | 1 << HUNTER_PERSON_SHIFT)), "gauges rounds words glow1 glow2 glow3 glow4 mission pieces maptitle mapback map0 map1 swords ") << "or her guns";
	EXPECT_EQ(NamesOf(FromDisc(TheDisc(), 2 | 1 << HUNTER_SWORDS_SHIFT)), "gauges rounds words glow1 glow2 glow3 glow4 mission pieces maptitle mapback map0 map1 ");
	EXPECT_EQ(NamesOf(FromDisc(TheDisc(), 3)), "gauges rounds words glow1 glow2 glow3 glow4 mission pieces ") << "another mission's map";
	for (const s32 scene : {34, 2 | 3 << HUNTER_PERSON_SHIFT, 2 | 4 << HUNTER_SWORDS_SHIFT, -1})
		EXPECT_EQ(NamesOf(FromDisc(TheDisc(), scene)), "") << scene;
}

TEST(DevilMayCry2, HasNothingFromAnotherDisc)
{
	for (const u32 sector : {GAUGES.sector, TABLES})
	{
		Disc disc = TheDisc();
		disc.At(sector)[5] ^= 1;
		EXPECT_EQ(NamesOf(FromDisc(disc)), sector == TABLES ? "gauges rounds words glow1 glow2 glow3 glow4 mission " : "");
	}
	for (size_t i = 1; i < 22; i++)
		EXPECT_EQ(FromDisc(TheDisc(), 2, i).pictures.size(), i) << "it ends when nobody wants more";
}

TEST(DevilMayCry2, UnpacksWhatIsThereAlready)
{
	// The picture's 64 bytes of indices are zeros, and its header is taken from the one before.
	const Data one = PictureOf(9);
	const Data plain = FileOf({one, one, one, one, one, one, one, one, one});
	Packer packer;
	packer.Words(Data(plain.begin(), plain.begin() + 8 + 9 * 8 + one.size()));
	const u32 words = static_cast<u32>(one.size() / 2);
	ASSERT_GE(words, 32u);
	packer.Copy(0, 5); // nothing, but not the end
	packer.Copy(words, words);
	for (u32 i = 0; i < 6; i++)
	{
		packer.Copy(20, words);
		packer.Copy(words - 20, words);
	}
	// The last one has its own palette behind some zeros. That is 64 bytes from its end and has one colour.
	const size_t palette = one.size() - 64;
	packer.Copy(static_cast<u32>(palette / 2) - 8, words);
	packer.Copy(8, 0);
	packer.Word(one[palette] | one[palette + 1] << 8);
	packer.Word(one[palette + 2] | one[palette + 3] << 8);
	packer.Copy(30, 0);
	const Collector out = FromDisc(TheDisc({{&GAUGES, packer.Done()}}));
	ASSERT_EQ(NamesOf(out), ALL);
	EXPECT_EQ(out.pictures[5].pixels, out.pictures[0].pixels) << "the last one";
	EXPECT_EQ(out.pictures[5].pixels[127], 0xff090000);
}

TEST(DevilMayCry2, StopsAtAPackedFileThatIsNone)
{
	const Data one = PictureOf(9), good = FileOf(std::vector<Data>(12, one));
	const auto names = [](Data data) { return NamesOf(FromDisc(TheDisc({{&GAUGES, std::move(data)}}))); };
	EXPECT_EQ(names(Packed(good)), ALL);
	EXPECT_EQ(names(Packed(one)), "") << "no list";
	EXPECT_EQ(names(Packed({})), "") << "nothing in it";
	EXPECT_EQ(names({}), "") << "it has no end";

	Packer far;
	far.Words(good);
	far.Copy(3, static_cast<u32>(good.size() / 2 + 1));
	EXPECT_EQ(names(far.Done()), "") << "from before its beginning";
	Packer long_one;
	long_one.Words(good);
	for (u32 i = 0; i < 9; i++)
		long_one.Copy(0xffff, 1);
	EXPECT_EQ(names(long_one.Done()), "") << "too long";

	const auto changed = [&](size_t at, u32 value) {
		Data data = good;
		std::memcpy(&data[at], &value, sizeof(value));
		return names(Packed(data));
	};
	EXPECT_EQ(changed(0, 1), "") << "not the head of such a file";
	EXPECT_EQ(changed(4, 5), "gauges rounds ") << "too few pictures";
	EXPECT_EQ(changed(4, 0x7fffffff), ALL) << "the ones that are wanted are there";
	EXPECT_EQ(changed(8 + 3 * 8, 0x7fffffff), "gauges ") << "one lies behind the end";
	EXPECT_EQ(changed(8 + 3 * 8 + 4, 0x7fffffff), "gauges ") << "or goes beyond it";
	EXPECT_EQ(names(Packed(Data(good.begin(), good.begin() + 8 + 8))), "") << "the list has no end";
	EXPECT_EQ(names(Packed(FileOf({one, Data(8), one, one, one, one}))), "") << "no picture";
}
