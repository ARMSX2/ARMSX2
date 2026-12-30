// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Kingdom Hearts, SLUS-20370. What a saved game holds is at a fixed address, and so is the list of the gauges that the game
// has on its screen. A gauge leads to the one it belongs to, who has his health there, and his portrait.

#include "GamePanels/KingdomHeartsFrame.h"
#include "panels/KingdomHearts/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <string>

namespace GamePanels
{
	namespace
	{
		constexpr u32 SAVED = 0x3f1c90; // what a saved game holds
		constexpr u32 PEOPLE = SAVED + 4, PERSON_SIZE = 0x74, PERSON_COUNT = 10;
		constexpr u32 SHORTCUTS = SAVED + 0x82c; // the number of a kind of magic for each button, or -1
		constexpr u32 BARS = SAVED + 0x85c; // what the story keeps him from
		constexpr u32 MUNNY = SAVED + 0x1641c;
		constexpr u32 PUPPIES = 99, PUPPIES_FOUND = SAVED + 0x1703;

		constexpr u32 STATE = 0x2bfd98; // bits of what goes on
		constexpr u32 STATE_NO_GAUGES = 8;
		constexpr u32 WORLD = 0x2b6568, ROOM = 0x2b6570;

		// The game's own gauges: whether each is in use, then the gauges themselves. The first three are those of the party, in
		// its order.
		constexpr u32 GAUGES_USED = 0x64a710, GAUGES = GAUGES_USED + 0x20, GAUGE_SIZE = 0xd00;
		constexpr u32 GAUGE_KIND = 0, GAUGE_FIGURE = 4, GAUGE_SHOWN = 0xa1c, GAUGE_DANGER = 0xa24, GAUGE_FACE = 0xa2c;

		constexpr u32 FIGURE_STATS = 0x6c, FIGURE_FACE = 0x140, FIGURE_LIFE = 0x374;

		// The bar with the health of the one they are after, which shows with the ability Scan: whether it is there, how solid it is,
		// and what it shows.
		constexpr u32 FOE_BAR = 0x660c30, FOE_SHOWN = 4, FOE_HEALTH = 0xc, FOE_CAPACITY = 0x10;
		constexpr s32 FOE_MOST = 99999;

		constexpr u32 AREA_NAMES = 0x4cfce8, WORLDS = 18;
		constexpr u32 NAMES = 0x52cfb8; // pointers to the names of commands, and then of items
		constexpr u32 SPELLS = 0x51e528, SPELL_SIZE = 0x1c, SPELL_KINDS = 7, SPELL_TIERS = 3;

		/// A character of the game's own lettering in ASCII, or 0 for one that is not there.
		char Letter(u8 code)
		{
			if (code >= 0x21 && code <= 0x2a)
				return static_cast<char>(code - 0x21 + '0');
			if (code >= 0x2b && code <= 0x44)
				return static_cast<char>(code - 0x2b + 'A');
			if (code >= 0x45 && code <= 0x5e)
				return static_cast<char>(code - 0x45 + 'a');
			constexpr std::string_view signs = "!?&%+-x/*.,-:;";
			if (code >= 0x5f && code < 0x5f + signs.size())
				return signs[code - 0x5f];
			return code == 1 ? ' ' : code == 0x6e ? '-' : code == 0x71 ? '\'' : 0;
		}

		/// A character of the names of places, which are in Shift-JIS with letters as wide as they are high.
		char WideLetter(u8 high, u8 low)
		{
			if (high == 0x82)
			{
				if (low >= 0x4f && low <= 0x58)
					return static_cast<char>(low - 0x4f + '0');
				if (low >= 0x60 && low <= 0x79)
					return static_cast<char>(low - 0x60 + 'A');
				if (low >= 0x81 && low <= 0x9a)
					return static_cast<char>(low - 0x81 + 'a');
			}
			if (high == 0x81)
				return low == 0x40 ? ' ' : low == 0x46 ? ':' : low == 0x66 ? '\'' : 0;
			return 0;
		}

		/// Writes a character of a text into values, four to one with the first lowest.
		void PutLetter(s32* values, u32 index, char letter)
		{
			values[index / 4] |= static_cast<s32>(static_cast<u8>(letter)) << (index % 4 * 8);
		}

		/// The name of the room he is in. Rooms without one have only a sign there.
		void PutPlace(const Memory& m, u32 world, u32 room, s32* values)
		{
			if (world >= WORLDS)
				return;
			const u32 names = AREA_NAMES + m.Read(AREA_NAMES + 0x10 + world * 8);
			if (names > MEMORY_SIZE || room >= std::min(m.Read(names), 64u))
				return;
			const u32 text = names + m.Read(names + 0x10 + room * 8);
			for (u32 i = 0, put = 0; put < HEARTS_PLACE_SIZE * 4; i += 2)
			{
				const u8 high = m.Read<u8>(text + i);
				if (!high || i >= 64)
					return;
				if (const char letter = WideLetter(high, m.Read<u8>(text + i + 1)))
					PutLetter(values, put++, letter);
			}
		}

		/// Where the gauge of one of the party leads to, or 0 while the game does not show it.
		u32 Figure(const Memory& m, u32 place)
		{
			const u32 gauge = GAUGES + place * GAUGE_SIZE;
			if (m.Read(GAUGES_USED + place * 4) != 1 || m.Read(gauge + GAUGE_KIND) != place || !(m.Read<float>(gauge + GAUGE_SHOWN) > 0))
				return 0;
			const u32 figure = m.Object(gauge + GAUGE_FIGURE);
			// The game asks for the same two bits before it draws the gauge.
			return figure && (m.Read(figure + FIGURE_LIFE) & 3) == 1 ? figure : 0;
		}

		/// Fills in one of the party. False, and nothing filled in, when the values cannot be his.
		bool ReadMember(const Memory& m, u32 place, u32 figure, KingdomHeartsFrame panel)
		{
			const u32 stats = m.Object(figure + FIGURE_STATS), person = stats ? m.Object(stats + 0xc8) : 0;
			const u32 number = (person - PEOPLE) / PERSON_SIZE;
			if (person < PEOPLE || number >= PERSON_COUNT || (person - PEOPLE) % PERSON_SIZE)
				return false;
			const s32 health = m.Read<s32>(stats + 0x3c), capacity = m.Read<s32>(stats + 0x40);
			const s32 magic = m.Read<s32>(stats + 0x44), magic_cap = m.Read<s32>(stats + 0x48);
			if (capacity < 1 || capacity > HEARTS_MOST || health < 0 || health > capacity || magic_cap > HEARTS_MOST ||
				magic < 0 || magic > magic_cap)
				return false;
			panel.setHealth(place, health);
			panel.setCapacity(place, capacity);
			panel.setMagic(place, magic);
			panel.setMagicCap(place, magic_cap);
			const u32 gauge = GAUGES + place * GAUGE_SIZE, face = std::min(m.Read(gauge + GAUGE_FACE), 2u);
			panel.setWho(place, number);
			panel.setFace(place, face);
			panel.setLevel(place, std::min<u32>(m.Read<u8>(person), 100));
			panel.setLow(place, m.Read(gauge + GAUGE_DANGER) != 0);
			panel.charge(place) = std::min<s32>(m.Read<u16>(stats + 0xbe), 360);
			panel.next(place) = std::clamp(m.Read<s32>(stats + 0x68), 0, 999999);
			panel.setStrength(place, std::clamp(m.Read<s32>(stats + 0x4c), 0, 999));
			panel.setDefence(place, std::clamp(m.Read<s32>(stats + 0x50), 0, 999));
			panel.setWeapon(place, m.Read<u8>(person + 0x32));

			const u32 worn = std::min<u32>(m.Read<u8>(person + 0x18), HEARTS_SLOTS);
			const u32 items = std::min<u32>(m.Read<u8>(person + 0x21), HEARTS_SLOTS);
			panel.setWornSlots(place, worn);
			panel.setItemSlots(place, items);
			for (u32 i = 0; i < worn; i++)
				panel.setWorn(place, i, m.Read<u8>(person + 0x19 + i));
			for (u32 i = 0; i < items; i++)
				panel.setItem(place, i, m.Read<u8>(person + 0x22 + i));
			return true;
		}

		/// What is on the three buttons of the shortcuts, and whether he can cast it now. The test is the game's own.
		void ReadShortcuts(const Memory& m, u32 figure, KingdomHeartsFrame panel)
		{
			const u32 stats = m.Object(figure + FIGURE_STATS), known = m.Read<u8>(PEOPLE + 0x70);
			const s32 magic = m.Read<s32>(stats + 0x44);
			for (u32 i = 0; i < HEARTS_SHORTCUTS; i++)
			{
				const u32 kind = m.Read<u8>(SHORTCUTS + i);
				if (kind >= SPELL_KINDS || !(known >> kind & 1))
					continue;
				const u32 spell = SPELLS + kind * SPELL_SIZE, tier = m.Read(spell), data = m.Object(spell + 0xc);
				if (tier < 1 || tier > SPELL_TIERS)
					continue;
				panel.setSpell(i, 6 + kind * 3 + tier);
				const s32 cost = m.Read<s32>(data + 0x30);
				// A small cost is one in parts of the gauge: 30 of them make the first point of magic, 60 the second and so on.
				const bool enough = cost >= 100 ? magic >= cost / 100 : m.Read<u16>(stats + 0xbe) + magic * (magic + 1) / 2 * 30 >= cost;
				if (data && enough && !(m.Read(BARS) & 1) && !(m.Read(0x2dd5a0) & 4))
					panel.setReady(i, true);
			}
		}

		/// What the journal says about the things to find.
		void ReadJournal(const Memory& m, Frame& f)
		{
			KingdomHeartsFrame panel{f};
			// The first puppy has the highest bit of the first byte.
			for (u32 i = 0; i < PUPPIES; i++)
				panel.secrets() += m.Read<u8>(PUPPIES_FOUND + i / 8) >> (7 - i % 8) & 1;
			panel.secretsCap() = PUPPIES;
			constexpr struct
			{
				u32 at, size;
				s32 total;
			} trinities[] = {{0x1c66, 2, 17}, {0x1c68, 1, 6}, {0x1c69, 1, 9}, {0x1c6a, 1, 4}, {0x1c6b, 1, 10}};
			static_assert(std::size(trinities) == HEARTS_TRINITIES);
			const u32 learned = m.Read<u8>(SAVED + 0x1c1b);
			for (u32 i = 0; i < HEARTS_TRINITIES; i++)
			{
				const auto& [at, size, total] = trinities[i];
				const s32 found = size == 2 ? m.Read<u16>(SAVED + at) : m.Read<u8>(SAVED + at);
				if (learned >> i & 1)
				{
					panel.setFound(i, std::min(found, total));
					panel.setTotal(i, total);
				}
			}
		}

		bool ReadKingdomHearts(const Memory& m, Frame& f)
		{
			KingdomHeartsFrame panel{f};
			if (m.Read(STATE) & STATE_NO_GAUGES)
				return false;
			const u32 sora = Figure(m, 0);
			if (!sora)
				return false;
			u32 faces = 0;
			for (u32 i = 0; i < HEARTS_PARTY; i++)
			{
				const u32 figure = Figure(m, i);
				if (!figure)
					continue;
				if (!ReadMember(m, i, figure, panel))
				{
					if (!i)
						return false;
					// He goes on without a companion whose values are being made.
					continue;
				}
				faces = Checksum(m.bytes.subspan(figure + FIGURE_FACE, 4), faces ^ panel.who(i));
				panel.setPresent(i, true);
			}
			panel.money() = m.Read<s32>(MUNNY);
			if (panel.money() < 0 || panel.money() > 9999999)
				return false;
			const u32 world = m.Read(WORLD), room = m.Read(ROOM);
			PutPlace(m, world, room, panel.place());
			ReadShortcuts(m, sora, panel);
			ReadJournal(m, f);
			const s32 foe = m.Read<s32>(FOE_BAR + FOE_HEALTH), foe_cap = m.Read<s32>(FOE_BAR + FOE_CAPACITY);
			if (m.Read(FOE_BAR) && m.Read<float>(FOE_BAR + FOE_SHOWN) > 0 && foe >= 0 && foe <= foe_cap && foe_cap <= FOE_MOST)
			{
				panel.foeHealth() = foe;
				panel.foeCapacity() = foe_cap;
			}
			// The portraits and the name of the world are other ones in another world, and with other companions.
			panel.scene() = static_cast<s32>((faces ^ world << 24) >> 1 | 1);
			return true;
		}

		/// A row of the picture "names", of a command or an item.
		struct NameRow
		{
			char name[24];
		};

		bool GatherNames(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			std::vector<NameRow> rows(HEARTS_NAMES);
			for (u32 i = 0; i < HEARTS_NAMES; i++)
			{
				const u32 text = m.Object(NAMES + i * 4) ? m.Read(NAMES + i * 4) : m.Read(NAMES + i * 4) & 0x1ffffff;
				if (text < 0x100000)
					continue;
				for (u32 at = 0, put = 0; put < sizeof(NameRow::name) - 1; at++)
				{
					const u8 code = m.Read<u8>(text + at);
					if (!code)
						break;
					if (const char letter = Letter(code); letter && !(letter == ' ' && put && rows[i].name[put - 1] == ' '))
						rows[i].name[put++] = letter;
				}
			}
			// The game fills this table when it starts.
			if (std::string_view(rows[1].name) != "Attack")
				return false;
			const u8* first = reinterpret_cast<const u8*>(rows.data());
			data.assign(first, first + rows.size() * sizeof(NameRow));
			return true;
		}

		bool DrawNames(Bytes data, const Publish& publish)
		{
			std::vector<NameRow> rows(data.size() / sizeof(NameRow));
			std::memcpy(rows.data(), data.data(), rows.size() * sizeof(NameRow));
			return !rows.empty() && PublishNumbers(publish, "names", rows);
		}

		constexpr Drawing NAME_LIST{GatherNames, DrawNames};

		u32 Colour(const u8* c)
		{
			return std::min(255u, c[3] * 2u) << 24 | c[0] << 16 | c[1] << 8 | c[2];
		}

		/// The place of a palette's entry: the GS has the second and the third eight of every 32 the other way round.
		u32 Entry(u32 code) { return (code & 0xe7) | (code & 8) << 1 | (code & 16) >> 1; }

		// A portrait is up to three pictures of a person side by side: as ever, hit, and in danger.
		constexpr u32 FACE_PALETTE = 0x10, FACE_PIXELS = 0x410, FACE_MOST = 512 * 128;

		bool GatherFaces(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			data.clear();
			for (u32 i = 0; i < HEARTS_PARTY; i++)
			{
				const u32 figure = Figure(m, i), face = figure ? m.Object(figure + FIGURE_FACE) : 0;
				const u32 width = m.Read(face), height = m.Read(face + 4), size = FACE_PIXELS + width * height;
				if (!face || height < 16 || height > 128 || width < height || width > 512 || width * height > FACE_MOST ||
					face > MEMORY_SIZE - size)
				{
					// The one who is played has to be there.
					if (!i)
						return false;
					continue;
				}
				data.push_back(static_cast<u8>(i));
				data.insert(data.end(), memory.begin() + face, memory.begin() + face + size);
			}
			return true;
		}

		bool DrawFaces(Bytes data, const Publish& publish)
		{
			while (data.size() > FACE_PIXELS + 1)
			{
				const std::string name = "face" + std::to_string(data[0]);
				data = data.subspan(1);
				const u32 width = Word(data.data()), height = Word(data.data() + 4), count = width * height;
				if (data.size() < FACE_PIXELS + count)
					return false;
				std::vector<u32> picture;
				for (u32 i = 0; i < count; i++)
					picture.push_back(Colour(&data[FACE_PALETTE + Entry(data[FACE_PIXELS + i]) * 4]));
				if (!publish(name.c_str(), static_cast<int>(width), static_cast<int>(height), -1, picture))
					return false;
				data = data.subspan(FACE_PIXELS + count);
			}
			return true;
		}

		constexpr Drawing FACES{GatherFaces, DrawFaces};

		// The name of the world as the game writes it, a picture of 256 colours that comes with each area.
		constexpr u32 TITLE = 0x2b70d4, TITLE_WIDTH = 104, TITLE_HEIGHT = 56, TITLE_HEAD = 0x40;
		constexpr u32 TITLE_PIXELS = TITLE_WIDTH * TITLE_HEIGHT, TITLE_SIZE = TITLE_HEAD + TITLE_PIXELS + 256 * 4;

		bool GatherTitle(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 title = m.Object(TITLE);
			if (!title || title > MEMORY_SIZE - TITLE_SIZE || m.Read(title) != 0x324d4954 || m.Read<u16>(title + 0x24) != TITLE_WIDTH ||
				m.Read<u16>(title + 0x26) != TITLE_HEIGHT || m.Read<u8>(title + 0x23) != 5)
				return false;
			data.assign(memory.begin() + title + TITLE_HEAD, memory.begin() + title + TITLE_SIZE);
			return true;
		}

		bool DrawTitle(Bytes data, const Publish& publish)
		{
			std::vector<u32> picture;
			for (u32 i = 0; i < TITLE_PIXELS; i++)
				picture.push_back(Colour(&data[TITLE_PIXELS + Entry(data[i]) * 4]));
			return publish("title", TITLE_WIDTH, TITLE_HEIGHT, -1, picture);
		}

		constexpr Drawing WORLD_TITLE{GatherTitle, DrawTitle};

		/// A picture of 4 bits whose number is how much of a pixel is covered, in white.
		std::vector<u32> Shape(Bytes pixels, u32 count)
		{
			std::vector<u32> picture;
			for (u32 i = 0; i < count; i++)
				picture.push_back((pixels[i / 2] >> (i % 2 * 4) & 15) * 17 << 24 | 0xffffff);
			return picture;
		}

		// The frames, signs and digits of the game's menus are part of the program.
		constexpr u32 MENU = 0x3e3300, MENU_SIDE = 256;

		bool GatherMenu(Bytes memory, Buffer& data)
		{
			data.assign(memory.begin() + MENU, memory.begin() + MENU + MENU_SIDE * MENU_SIDE / 2);
			return Checksum(data) == 0x390a7198;
		}

		bool DrawMenu(Bytes data, const Publish& publish)
		{
			return publish("menu", MENU_SIDE, MENU_SIDE, -1, Shape(data, MENU_SIDE * MENU_SIDE));
		}

		constexpr Drawing MENU_SHEET{GatherMenu, DrawMenu};

		/// The disc's files are packed from their end to their start. A byte that the last one of a file names stands for a piece
		/// that comes again: how far it is, and how long.
		Buffer Unpacked(Bytes from)
		{
			if (from.size() < 4)
				return {};
			size_t left = from.size() - 4;
			const u8 mark = from[left + 3];
			const size_t size = from[left + 2] | from[left + 1] << 8 | from[left] << 16;
			Buffer to(size);
			size_t at = size;
			while (at && left)
			{
				const u8 value = from[--left];
				const u32 far = value == mark && left ? from[--left] : 0;
				if (!far)
				{
					to[--at] = value;
					continue;
				}
				if (!left)
					return {};
				for (u32 n = from[--left] + 3u; n && at; n--)
				{
					at--;
					to[at] = at + far < size ? to[at + far] : 0;
				}
			}
			return at ? Buffer{} : to;
		}

		bool PublishHearts(const SectorReader& read, s32, const Publish& publish)
		{
			// The menus' lettering: two pictures of 2 bits in one of 4, of which the first has all of the English one.
			constexpr Extent LETTERS{184417, 16794, 0x77bfa47c};
			constexpr u32 SHEET_WIDTH = 512, WIDTH = 256, HEIGHT = 120;
			const Buffer letters = Unpacked(Read(read, LETTERS));
			if (letters.size() < SHEET_WIDTH * HEIGHT / 2)
				return false;
			std::vector<u32> picture;
			for (u32 y = 0; y < HEIGHT; y++)
			{
				for (u32 x = 0; x < WIDTH; x++)
				{
					constexpr u8 covered[] = {0, 84, 196, 255};
					picture.push_back(covered[letters[(y * SHEET_WIDTH + x) / 2] >> (x % 2 * 4) & 3] << 24 | 0xffffff);
				}
			}
			if (!publish("letters", WIDTH, HEIGHT, -1, picture))
				return false;

			// The paw of a puppy and the mark of a trinity, side by side on the sheet of the journal, which is white and grey for
			// the game to colour.
			constexpr Extent JOURNAL{184392, 19745, 0x40a427f7};
			constexpr u32 JOURNAL_SIDE = 256, JOURNAL_PALETTE = JOURNAL_SIDE * JOURNAL_SIDE;
			constexpr u32 MARKS_LEFT = 32, MARKS_TOP = 173, MARKS_WIDTH = 68, MARKS_HEIGHT = 32;
			const Buffer journal = Unpacked(Read(read, JOURNAL));
			if (journal.size() < JOURNAL_PALETTE + 1024)
				return false;
			picture.clear();
			for (u32 i = 0; i < MARKS_WIDTH * MARKS_HEIGHT; i++)
			{
				const u8 index = journal[(MARKS_TOP + i / MARKS_WIDTH) * JOURNAL_SIDE + MARKS_LEFT + i % MARKS_WIDTH];
				const u8* colour = &journal[JOURNAL_PALETTE + Entry(index) * 4];
				picture.push_back(std::min(255u, colour[0] * colour[3] / 64u) << 24 | 0xffffff);
			}
			if (!publish("marks", MARKS_WIDTH, MARKS_HEIGHT, -1, picture))
				return false;

			// The words of the game's own command window.
			constexpr Extent COMMAND{67863, 52784, 0x268f86b};
			constexpr u32 WORDS = 0x20c0, SIDE = 128, WORDS_SIZE = SIDE * SIDE / 2;
			const Buffer command = Unpacked(Read(read, COMMAND));
			return command.size() >= WORDS + WORDS_SIZE &&
				   publish("words", SIDE, SIDE, -1, Shape(Bytes(command).subspan(WORDS, WORDS_SIZE), SIDE * SIDE));
		}

		/// How far each of the game's gauges is from its usual place, across a screen of 512, and how low the parts of the foe's bar are
		/// in it. The usual places are other words, but the plain parts of a gauge do not use them. Nothing ever writes to these.
		std::vector<Switch> KingdomHeartsSwitches(const Memory& m)
		{
			constexpr u32 away = 1500;
			std::vector<Switch> words = {
				// Sora's has three, for how long it is. A short one is nearer to the corner.
				{.items = Bit(Item::Health) | Bit(Item::Magic), .address = 0x44df50, .bits = ~0u, .hidden = away, .shown = 24},
				{.items = Bit(Item::Health) | Bit(Item::Magic), .address = 0x44df60, .bits = ~0u, .hidden = away, .shown = 0},
				{.items = Bit(Item::Health) | Bit(Item::Magic), .address = 0x44df70, .bits = ~0u, .hidden = away, .shown = 0},
				{.items = Bit(Item::Party), .address = 0x44df80, .bits = ~0u, .hidden = away, .shown = 0},
				{.items = Bit(Item::Party), .address = 0x44dfc0, .bits = ~0u, .hidden = away, .shown = 68},
			};
			// The parts are pictures of 0xc0 bytes: frames, ends, and the layers that a long health has.
			constexpr u32 parts = 0x456b18, part_size = 0xc0;
			constexpr u8 rows[] = {0, 2, 2, 2, 0, 2, 4, 4, 4, 4, 4, 3, 0, 2};
			for (u32 i = 0; i < std::size(rows); i++)
				words.push_back({.items = Bit(Item::Foe), .address = parts + i * part_size + 4, .bits = ~0u, .hidden = away, .shown = rows[i]});
			return FixedSwitches(m, words);
		}

		constexpr Texture DrawnHere(const char* name, const Drawing& drawing)
		{
			return {.name = name, .width = 0, .height = 0, .depth = 0, .layout = Layout::Linear, .pixels = 0, .palette = 0, .drawing = &drawing};
		}

		constexpr Texture TEXTURES[] = {
			DrawnHere("faces", FACES),
			DrawnHere("title", WORLD_TITLE),
			DrawnHere("names", NAME_LIST),
			DrawnHere("menu", MENU_SHEET),
		};
	} // namespace

	constinit const Panel KingdomHeartsPanel{
		.read = ReadKingdomHearts, .memory = TEXTURES, .disc = PublishHearts, .switches = KingdomHeartsSwitches};
} // namespace GamePanels
