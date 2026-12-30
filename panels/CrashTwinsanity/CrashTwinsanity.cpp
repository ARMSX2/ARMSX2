// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Crash Twinsanity, the US and European discs.

#include "GamePanels/CrashTwinsanityFrame.h"
#include "panels/CrashTwinsanity/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <bit>
#include <string>

namespace GamePanels
{
	namespace
	{
		// ---- The game's own display ----

		/// The object that runs the game. What it does at the moment is a number in the bits from STATE_BIT on.
		struct Program
		{
			u32 root, state, display;
			u32 stage_places, story, stage_titles;
			u32 language; // 0 for the US program with its one language
		};
		constexpr Program US{0x309508, 4, 0x5d0, 0x2e6c40, 0x2e6ca8, 0x2e6cc8, 0};
		constexpr Program EUROPE{0x309888, 0xc, 0x5e0, 0x2e6fd8, 0x2e7040, 0x2e7060, 0x309af4};
		constexpr u32 STATE_BIT = 12, PLAYING = 12;

		/// Its display starts with a bit for each part that must not show, here those of the wumpa fruit and the lives. The game keeps
		/// all of them at 0. A part that is there already stays for its three seconds.
		constexpr u32 HIDDEN_PARTS = 4, COUNTERS = 0x300;

		template <const Program& p>
		std::vector<Switch> CrashTwinsanitySwitches(const Memory& m)
		{
			const u32 root = m.Object(p.root);
			if (!root)
				return {}; // without it the address would be one in the console's own memory
			const Switch counters[] = {{Bit(Item::Score), root + p.display + HIDDEN_PARTS, COUNTERS, COUNTERS, 0}};
			return FixedSwitches(m, counters);
		}

		// ---- One reading ----

		/// How far the player is. The first two words are packed; from PLACES on there are four bytes for each place, with a bit for
		/// each gem in the first and one for the crystal in the second.
		constexpr u32 PROGRESS = 0x390, PLACES = 0x34, PLACE_COUNT = 16, ALL_GEMS = 0x3f;

		/// Of the display's kinds this is the one with the two counters.
		constexpr u32 USUAL = 0;

		/// The game's own tables by the number of the stage: the place whose gems it has, or -1 for one without a place, and the name of its
		/// title. After the first is one with what each step of the story adds to the percentage, where every third gem adds one more.
		constexpr u32 STAGE_COUNT = 25, STEP_COUNT = 25;

		/// The titles are those of the four parts of the world, and then those of the levels.
		constexpr u32 TITLE_COUNT = 17, HUBS = 4;

		/// The number of a stage's title, from its name: "Hub" or "Level", and then its number in two digits, from 01 on. -1 for another one.
		s32 TitleOf(const Memory& m, const Program& p, u32 stage)
		{
			constexpr u32 HUB = 0x627548, LEVEL = 0x6576654c; // "Hub", "Leve"
			const u32 name = m.Object(p.stage_titles + stage * 4), start = m.Read(name);
			const bool hub = (start & 0xffffff) == HUB;
			if (!name || (!hub && start != LEVEL))
				return -1;
			const u32 digits = name + (hub ? 3 : 5), number = (m.Read<u8>(digits) - u32('0')) * 10 + m.Read<u8>(digits + 1) - u32('0');
			return number >= 1 && number <= (hub ? HUBS : TITLE_COUNT - HUBS) ? s32(number - 1 + (hub ? 0 : HUBS)) : -1;
		}

		template <const Program& p>
		bool ReadCrashTwinsanity(const Memory& m, Frame& f)
		{
			CrashTwinsanityFrame panel{f};
			const u32 root = m.Object(p.root), progress = root ? m.Object(root + p.display + PROGRESS) : 0;
			if (!progress || (m.Read(root + p.state) >> STATE_BIT & 0x3f) != PLAYING)
				return false;
			const u32 counts = m.Read(progress), story = m.Read(progress + 4), stage = story >> 16 & 0x1f, step = story >> 21 & 0x1f;
			if (stage >= STAGE_COUNT || step >= STEP_COUNT)
				return false;
			const s32 place_of_stage = m.Read<s32>(p.stage_places + stage * 4), title = TitleOf(m, p, stage);
			if (title < 0)
				return false;
			const bool usual = (story & 0xf) == USUAL;
			if constexpr (p.language != 0)
				panel.scene() = m.Read<s32>(p.language);
			panel.wumpa() = usual ? s32(counts & 0x7f) : -1;
			panel.lives() = usual ? std::max<s32>((counts >> 7 & 0x7f) - 1, 0) : -1;
			panel.head() = std::min<s32>(story >> 8 & 0xf, TWIN_HEADS);
			panel.title() = title;
			s32 gems = 0;
			for (u32 place = 0; place < PLACE_COUNT; place++)
			{
				const u32 has = m.Read(progress + PLACES + place * 4);
				gems += std::popcount(has & ALL_GEMS);
				panel.crystals() += has >> 8 & 1;
				if (s32(place) == place_of_stage)
					panel.gems() = has & ALL_GEMS;
			}
			panel.percent() = gems / 3 + m.Read<u8>(p.story + step);
			return true;
		}

		// ---- The disc ----

		/// The file that has all others in it, and where in it the pictures are. All are upside down, and in the order in which they
		/// go to the GS with their colours after them.
		constexpr const char* PACK = "CRASH6/CRASH.BD";
		constexpr u32 SECTOR = 2048, PAGE = 8192;

		/// The size of a picture in pixels, how many pages of the GS it takes with its colours, and the block those start at.
		struct Kind
		{
			u16 width, height;
			u8 pages, colors;
		};

		/// The colours of the GS go up to 255, but the pictures only half as far, and the game brightens them.
		u32 ColorOf(u32 color)
		{
			const auto brighter = [](u32 value) { return std::min(value & 0xff, 170u) * 3 / 2; };
			return std::min(color >> 24, 127u) * 255 / 127 << 24 | brighter(color) << 16 | brighter(color >> 8) << 8 | brighter(color >> 16);
		}

		std::vector<u32> Decoded(const u8* sent, const Kind& kind)
		{
			const Buffer memory = InGraphics({sent, kind.pages * PAGE}, 64);
			std::vector<u32> pixels(kind.width * kind.height);
			for (int y = 0; y < kind.height; y++)
			{
				for (int x = 0; x < kind.width; x++)
				{
					const u8 index = memory[Position(x, kind.height - 1 - y, 128, 8)];
					pixels[y * kind.width + x] = ColorOf(Word(&memory[kind.colors * 256 + Position(index % 16, index / 16, 64, 32) * 4]));
				}
			}
			return pixels;
		}

		/// A part of the pack, from a byte on that need not be the first of its sector.
		Buffer Load(const SectorReader& read, const DiscFile& file, u32 from, u32 size)
		{
			Buffer data((from % SECTOR + size + SECTOR - 1) / SECTOR * SECTOR);
			if (file.size / SECTOR < from / SECTOR + data.size() / SECTOR || !read(file.sector + from / SECTOR, data))
				return {};
			data.erase(data.begin(), data.begin() + from % SECTOR);
			return data;
		}

		/// The commands before a picture's pixels end with how many of them there are, in 16 bytes each.
		bool IsPicture(const u8* pixels, u32 size)
		{
			return Word(pixels - 16) == (0x8000 | size / 16) && Word(pixels - 12) == 0x08000000;
		}

		constexpr u32 ICONS = 3535951;
		constexpr Kind ICON = {64, 64, 1, 16}, NARROW_ICON = {32, 64, 1, 4};
		constexpr struct
		{
			const char* name;
			u32 at;
			Kind kind = ICON;
		} ICON_LIST[] = {{"head0", 236}, {"head1", 8788}, {"head2", 17341}, {"head3", 25892}, {"head4", 34443}, {"head5", 42999}, {"nogem", 51560},
			{"gem0", 60113}, {"gem1", 68664}, {"gem2", 77216}, {"gem3", 85768}, {"gem4", 94321}, {"gem5", 102871}, {"wumpa", 111424, NARROW_ICON},
			{"crystal", 128534}};

		constexpr Kind TITLE = {128, 128, 3, 64};
		constexpr u32 TITLES = 512771, TITLE_PIXELS = 236, HUB_SIZE = 24933, LEVEL_SIZE = 24935;

		bool PublishIcons(const SectorReader& read, const DiscFile& file, const Publish& publish, u32 start = ICONS)
		{
			const Buffer data = Load(read, file, start, std::end(ICON_LIST)[-1].at + PAGE);
			return !data.empty() && std::ranges::all_of(ICON_LIST, [&](const auto& icon) {
				return IsPicture(&data[icon.at], PAGE) &&
					   publish(icon.name, icon.kind.width, icon.kind.height, -1, Decoded(&data[icon.at], icon.kind));
			});
		}

		bool PublishTitles(const SectorReader& read, const DiscFile& file, const Publish& publish)
		{
			const Buffer data = Load(read, file, TITLES, HUBS * HUB_SIZE + (TITLE_COUNT - HUBS) * LEVEL_SIZE);
			if (data.empty())
				return false;
			for (u32 i = 0; i < TITLE_COUNT; i++)
			{
				const u8* pixels = &data[TITLE_PIXELS + std::min(i, HUBS) * HUB_SIZE + (i - std::min(i, HUBS)) * LEVEL_SIZE];
				if (!IsPicture(pixels, TITLE.pages * PAGE) ||
					!publish(("title" + std::to_string(i)).c_str(), TITLE.width, TITLE.height, -1, Decoded(pixels, TITLE)))
					return false;
			}
			return true;
		}

		/// The digits and the percent sign, side by side, each in the middle of its cell.
		bool PublishDigits(const SectorReader& read, const DiscFile& file, const Publish& publish)
		{
			constexpr Kind LETTERS = {128, 256, 5, 128};
			constexpr u32 AT = 0xa25d, CELL = 36, HEIGHT = 46;
			constexpr struct
			{
				u8 x, y, width;
			} CHARACTERS[] = {{58, 185, 31}, {1, 93, 17}, {18, 93, 30}, {48, 93, 29}, {1, 139, 32}, {33, 139, 34}, {67, 139, 31}, {98, 139, 27},
				{1, 185, 32}, {33, 185, 25}, {84, 47, 26}};
			const Buffer data = Load(read, file, 0, AT + LETTERS.pages * PAGE);
			if (data.empty() || !IsPicture(&data[AT], LETTERS.pages * PAGE))
				return false;
			const std::vector<u32> letters = Decoded(&data[AT], LETTERS);
			std::vector<u32> pixels(std::size(CHARACTERS) * CELL * HEIGHT);
			for (u32 i = 0; i < std::size(CHARACTERS); i++)
			{
				for (u32 y = 0; y < HEIGHT; y++)
					std::copy_n(&letters[(CHARACTERS[i].y + y) * LETTERS.width + CHARACTERS[i].x], CHARACTERS[i].width,
						&pixels[(y * std::size(CHARACTERS) + i) * CELL + (CELL - CHARACTERS[i].width) / 2]);
			}
			return publish("digits", std::size(CHARACTERS) * CELL, HEIGHT, -1, pixels);
		}

		/// The European disc has five sets of titles. They appear in a different order for each language.
		/// The first three sectors of the archive list cover all five sets and the startup files.
		bool PublishEurope(const SectorReader& read, s32 scene, const Publish& publish)
		{
			constexpr const char* LANGUAGES[] = {"English", "French", "German", "Spanish", "Italian"};
			if (u32(scene) >= std::size(LANGUAGES))
				return false;
			const DiscFile file = FindFile(read, PACK);
			const Buffer list = Load(read, FindFile(read, "CRASH6/CRASH.BH"), 0, 3 * SECTOR);
			if (list.empty())
				return false;
			const std::string prefix = std::string("Language\\Titles\\") + LANGUAGES[scene] + "\\";
			u32 titles[TITLE_COUNT]{}, icons = 0;
			u32 at = 4;
			for (u32 n = 0; n < Word(list.data()) && at + 12 <= list.size(); n++)
			{
				const u32 length = Word(&list[at]);
				if (length > list.size() - at - 12)
					break;
				std::string_view name(reinterpret_cast<const char*>(&list[at + 4]), length);
				const u32 start = Word(&list[at + 4 + length]), size = Word(&list[at + 8 + length]);
				at += 12 + length;
				if (u64(start) + size > file.size)
					continue;
				if (name == "Startup\\Icons.psm" && size >= std::end(ICON_LIST)[-1].at + PAGE)
					icons = start;
				if (!name.starts_with(prefix) || size < TITLE_PIXELS + TITLE.pages * PAGE || size > LEVEL_SIZE + 16)
					continue;
				name.remove_prefix(prefix.size());
				for (u32 i = 0; i < TITLE_COUNT; i++)
				{
					const u32 number = 1 + (i < HUBS ? i : i - HUBS);
					if (name == std::string(i < HUBS ? "Hub" : "Level") + (number < 10 ? "0" : "") + std::to_string(number) + ".psm")
						titles[i] = start;
				}
			}
			const auto [first, last] = std::minmax_element(std::begin(titles), std::end(titles));
			if (!icons || !*first || *last - *first > 1024 * 1024 || !PublishDigits(read, file, publish))
				return false;
			const Buffer data = Load(read, file, *first, *last - *first + LEVEL_SIZE + 16);
			if (data.empty())
				return false;
			for (u32 i = 0; i < TITLE_COUNT; i++)
			{
				const u8* pixels = &data[titles[i] - *first + TITLE_PIXELS];
				if (!IsPicture(pixels, TITLE.pages * PAGE) ||
					!publish(("title" + std::to_string(i)).c_str(), TITLE.width, TITLE.height, -1, Decoded(pixels, TITLE)))
					return false;
			}
			return PublishIcons(read, file, publish, icons);
		}

		bool PublishCrashTwinsanity(const SectorReader& read, s32, const Publish& publish)
		{
			const DiscFile file = FindFile(read, PACK);
			// In the order in which they are on the disc.
			return PublishDigits(read, file, publish) && PublishTitles(read, file, publish) && PublishIcons(read, file, publish);
		}
	} // namespace

	constexpr Panel CrashTwinsanityPanel = {
		.read = ReadCrashTwinsanity<US>,
		.disc = PublishCrashTwinsanity,
		.switches = CrashTwinsanitySwitches<US>,
	};
	constexpr Panel CrashTwinsanityEuropePanel = {
		.read = ReadCrashTwinsanity<EUROPE>,
		.disc = PublishEurope,
		.switches = CrashTwinsanitySwitches<EUROPE>,
	};
} // namespace GamePanels
