// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the file of a game gives to the table of supported games in GamePanels.cpp, and what these files share to
// describe and read their pictures.

#pragma once

#include "GamePanels/GamePanelArt.h"
#include "GamePanels/GuestMemory.h"

#include <array>
#include <cmath>
#include <numbers>
#include <string>

namespace GamePanels
{
	using Bytes = std::span<const u8>;
	using Buffer = std::vector<u8>;

	u32 Checksum(Bytes bytes, u32 seed = 0);

	inline u32 Word(const u8* p)
	{
		u32 value;
		std::memcpy(&value, p, sizeof(value));
		return value;
	}

	/// How far a map is turned that has this direction at its top, in tenths of a degree clockwise, or KEEPS_TURN when it is no direction.
	inline s32 TurnToward(float east, float north)
	{
		const float length = std::hypot(east, north);
		return length > 0.0001f && length < 50000 ? static_cast<s32>(std::lround(std::atan2(-east, north) * 1800 / std::numbers::pi_v<float>)) : KEEPS_TURN;
	}

	/// Where the GS keeps a pixel of a picture that starts at address 0, counted in pixels of its depth.
	int Position(int x, int y, int width, int depth);

	/// The number that the pointers of a place lead to, or 0 when one of them leads out of memory.
	u32 Follow(Bytes memory, const Place& place);

	/// The icons a city's game draws on its radar, by number. The game keeps them all in main memory while it runs.
	struct Icons
	{
		u32 table; // of a pointer for each icon
		int count;
		int steps; // the pointers from the table to the icon's description, counting the table's own
		Layout layout;
		bool (*find)(Bytes memory, Texture& texture);
	};

	/// Consecutive sectors of a supported disc.
	struct Extent
	{
		u32 sector, size, crc;
	};

	/// The extent's bytes, or none when they cannot be read or are not what they should be.
	Buffer Read(const SectorReader& read, const Extent& extent);

	/// Where a file is on a disc, or two zeros.
	struct DiscFile
	{
		u32 sector = 0, size = 0;
	};

	/// Finds a file by its path in the disc's own directories, for instance "STR/MAPS.STR".
	DiscFile FindFile(const SectorReader& read, std::string_view path);

	struct AfsFile
	{
		u32 sector = 0, size = 0;
		std::string name;
	};

	/// The files in a sector-aligned AFS archive, in index order. A missing entry keeps its slot.
	std::vector<AfsFile> AfsFiles(const SectorReader& read, std::string_view path);

	/// Numbers go to the panel as a picture with a row for each record, half a number to a pixel, so that it keeps them. Without
	/// a record the earlier numbers of this name go, such as the course of a race that is over.
	template <typename T>
	bool PublishNumbers(const Publish& publish, const char* name, const std::vector<T>& records)
	{
		constexpr int numbers = sizeof(T) / sizeof(u32);
		std::vector<u32> pixels;
		for (const T& record : records)
		{
			u32 bits[numbers];
			std::memcpy(bits, &record, sizeof(record));
			for (const u32 value : bits)
			{
				pixels.push_back(0xff000000 | value >> 16);
				pixels.push_back(0xff000000 | (value & 0xffff));
			}
		}
		return publish(name, numbers * 2, static_cast<int>(records.size()), -1, pixels);
	}

	/// One letter of a font from the game's own table, for the page's GameFont. All in pixels of the picture that it is in.
	struct Letter
	{
		float character; // in Unicode
		float left, top, width, height; // in the picture
		float right, down; // from the end of the letter before it, and from the top of the line
		float room; // from the end of the letter before it to its own end
	};

	/// A picture with letters, and where they are in it as the numbers "<name> letters".
	bool PublishLetters(const Publish& publish, const char* name, int width, int height, const std::vector<u32>& image,
		const std::vector<Letter>& letters);

	/// One texture on the disc. Its places count from the start of the extent, and the extent's checksum covers it.
	struct DiscPicture
	{
		Extent extent;
		Texture texture;
	};

	/// Bits that are written once, whenever a switch is turned.
	struct Nudge
	{
		u32 address, bits, value;
	};

	/// A word that keeps items of the game's own display on its screen. Only the drawing goes by it: never one that means
	/// something else to the game, such as its health, and never one that the panel's reader goes by.
	struct Switch
	{
		u32 items; // all of them go with it, so the panel has to draw them all
		u32 address;
		u32 bits; // of the word, the ones that count
		u32 hidden, shown; // what they are without the items, and what the game itself would have there, with any bits to set then
		/// They say by themselves that they were hidden here, also in a state that was loaded. Never for a value that the game
		/// can have there as well.
		bool marked = false;
		/// The address of a word that stays the same as long as the switch belongs to the same object of the game, such as the
		/// object's name. The items can be put back by it while the game's switches are not to be found. 0 is for the switch
		/// itself: when all of its word is as it was left here.
		u32 proof = 0;
		/// For a game that looks at the switch only after something else has changed. These are words that it compares with what
		/// they should be now, and then sets right by itself.
		std::array<Nudge, 2> nudges{};
	};

	/// The switches of words that nothing but the panel writes, or none when one of them is neither hidden nor shown.
	std::vector<Switch> FixedSwitches(const Memory& m, std::span<const Switch> words);

	/// Where one game's values and pictures come from. The addresses are constants of the identified program. Where a game
	/// loads its textures at a different address each time, the place goes through one of its pointers.
	struct Panel
	{
		/// Fills in a frame that starts out as 0. False while there is nothing to show, or when values do not hold together.
		bool (*read)(const Memory& m, Frame& f);
		std::span<const Texture> memory;
		std::span<const DiscPicture> pictures = {};
		/// For more than pictures at fixed places. The number is the frame's Scene, when each has pictures of its own.
		bool (*disc)(const SectorReader& read, s32 scene, const Publish& publish) = nullptr;
		const Icons* icons = nullptr;
		/// The words as they are now, or none while one of them is not as it should be.
		std::vector<Switch> (*switches)(const Memory& m) = nullptr;
		/// The scenes lie side by side in the game's world. Then the frame starts out with the scene of the last one, for the
		/// reader to stay in it close to a border.
		bool side_by_side = false;
		/// For what of the disc every scene has the same, when loading it takes long: with this it is loaded once and not for each scene.
		bool (*lasting)(const SectorReader& read, const Publish& publish) = nullptr;
		/// Whether read would have a frame, for less than reading one. For a game that turns a switch back in every field: each time
		/// it is hidden again this is asked. Without it that is read itself.
		bool (*readable)(const Memory& m) = nullptr;
	};

	// Each is in the file of its game.
	extern const Panel LIBERTY_CITY_PANEL, VICE_CITY_PANEL, SAN_ANDREAS_PANEL, SAN_ANDREAS_3_PANEL, LIBERTY_STORIES_PANEL;
	extern const Panel SAN_ANDREAS_EUROPE_PANEL, SAN_ANDREAS_EUROPE_2_PANEL, VICE_CITY_EARLIER_PANEL, VICE_CITY_EUROPE_PANEL;
	extern const Panel GOD_OF_WAR_2_PANEL, GOD_OF_WAR_2_EUROPE_PANEL, ARMORED_CORE_3_PANEL, KATAMARI_PANEL;
	extern const Panel SNAKE_EATER_PANEL, SNAKE_EATER_ORIGINAL_PANEL, SNAKE_EATER_EUROPE_PANEL;
	extern const Panel BURNOUT_3_PANEL, BURNOUT_3_EUROPE_PANEL;
	extern const Panel GRAN_TURISMO_4_PANEL, GRAN_TURISMO_4_EUROPE_PANEL;
	extern const Panel COLOSSUS_PANEL;
	extern const Panel RATCHET_CLANK_3_PANEL;
	extern const Panel SPIDER_MAN_3_PANEL;
	extern const Panel ROGUE_GALAXY_PANEL;
	extern const Panel DRAGON_QUEST_8_PANEL;
	extern const Panel GOD_OF_WAR_PANEL, GOD_OF_WAR_EUROPE_PANEL;
	extern const Panel RESIDENT_EVIL_4_PANEL, RESIDENT_EVIL_4_EUROPE_PANEL;
	extern const Panel GOD_HAND_PANEL, GOD_HAND_EUROPE_PANEL;
	extern const Panel BLACK_PANEL, BLACK_EUROPE_PANEL;
	extern const Panel FINAL_FANTASY_X_PANEL, FINAL_FANTASY_X_EARLIER_PANEL, FINAL_FANTASY_X_INTERNATIONAL_PANEL;
	extern const Panel ACE_COMBAT_5_PANEL;
	extern const Panel SONS_OF_LIBERTY_PANEL, SONS_OF_LIBERTY_EUROPE_PANEL, SUBSTANCE_PANEL;
	extern const Panel SCARFACE_PANEL, SCARFACE_EUROPE_PANEL;
	extern const Panel UNDERGROUND_2_PANEL, UNDERGROUND_2_EUROPE_PANEL, MOST_WANTED_PANEL, MOST_WANTED_BLACK_PANEL, MOST_WANTED_EUROPE_PANEL, MOST_WANTED_EUROPE_2_PANEL;
	extern const Panel SHAOLIN_MONKS_PANEL, SHAOLIN_MONKS_EUROPE_PANEL;
	extern const Panel DEVIL_MAY_CRY_3_PANEL, DEVIL_MAY_CRY_3_SPECIAL_PANEL;
	extern const Panel DEVIL_MAY_CRY_3_EUROPE_PANEL, DEVIL_MAY_CRY_3_SPECIAL_EUROPE_PANEL;
	extern const Panel SLY_3_PANEL, SLY_3_EUROPE_PANEL;
	extern const Panel JAK_2_PANEL, JAK_3_PANEL, JAK_3_EUROPE_PANEL;
	extern const Panel WIPEOUT_FUSION_PANEL;
	extern const Panel DIRGE_OF_CERBERUS_PANEL;
	extern const Panel SLY_COOPER_PANEL, SLY_RACCOON_PANEL;
	extern const Panel KINGDOM_HEARTS_PANEL;
	extern const Panel PERSONA_4_PANEL;
	extern const Panel CHAMPIONS_OF_NORRATH_PANEL, CHAMPIONS_OF_NORRATH_EUROPE_PANEL, CHAMPIONS_OF_NORRATH_SPAIN_PANEL;
	extern const Panel DARK_ALLIANCE_PANEL;
	extern const Panel DARK_ALLIANCE_2_PANEL;
	extern const Panel UNDERGROUND_PANEL;
	extern const Panel CARBON_PANEL, CARBON_COLLECTORS_PANEL, CARBON_EUROPE_PANEL, CARBON_EUROPE_COLLECTORS_PANEL, CARBON_RUSSIAN_PANEL;
	extern const Panel UNDERCOVER_PANEL;
	extern const Panel ULTIMATE_ALLIANCE_PANEL;
	extern const Panel MODERN_COMBAT_PANEL, MODERN_COMBAT_EUROPE_PANEL;
	extern const Panel CALL_OF_DUTY_3_PANEL, CALL_OF_DUTY_3_EUROPE_PANEL;
	extern const Panel OKAMI_PANEL;
	extern const Panel VALKYRIE_PROFILE_2_PANEL, VALKYRIE_PROFILE_2_JAPAN_PANEL;
	extern const Panel TALES_OF_THE_ABYSS_PANEL;
	extern const Panel JAK_X_PANEL;
	extern const Panel DEVIL_MAY_CRY_PANEL, DEVIL_MAY_CRY_2_PANEL;
	extern const Panel MIDNIGHT_CLUB_3_PANEL, MIDNIGHT_CLUB_3_LATER_PANEL, MIDNIGHT_CLUB_3_REMIX_PANEL, MIDNIGHT_CLUB_3_REMIX_EUROPE_PANEL;
	extern const Panel FLATOUT_2_PANEL;
	extern const Panel OUTRUN_2006_PANEL;
	extern const Panel DIGITAL_DEVIL_SAGA_2_PANEL;
	extern const Panel DRIVER_3_PANEL;
	extern const Panel TRUE_CRIME_PANEL;
	extern const Panel ONIMUSHA_3_PANEL, ONIMUSHA_DAWN_PANEL;
	extern const Panel GODFATHER_PANEL, GODFATHER_EUROPE_PANEL;
	extern const Panel BEYOND_GOOD_AND_EVIL_PANEL;
	extern const Panel FATAL_FRAME_3_PANEL, PROJECT_ZERO_3_PANEL;
	extern const Panel XENOSAGA_PANEL;
	extern const Panel STUNTMAN_PANEL;
	extern const Panel MAGNA_CARTA_PANEL;
	extern const Panel SPIDER_MAN_2_PANEL, SPIDER_MAN_2_EUROPE_PANEL;
	extern const Panel ULTIMATE_SPIDER_MAN_PANEL;
	extern const Panel HALF_LIFE_PANEL, HALF_LIFE_EUROPE_PANEL;
	extern const Panel LEGO_BATMAN_PANEL;
	extern const Panel CRASH_TWINSANITY_PANEL, CRASH_TWINSANITY_EUROPE_PANEL;
	extern const Panel SIN_TZU_PANEL;
	extern const Panel RETURN_OF_THE_KING_PANEL;
	extern const Panel RATCHET_CLANK_PANEL;
	extern const Panel KINGDOM_HEARTS_2_PANEL;
	extern const Panel DOWNHILL_DOMINATION_PANEL, DOWNHILL_DOMINATION_EUROPE_PANEL;
	extern const Panel DRAKENGARD_PANEL;
	extern const Panel SAMURAI_CHAMPLOO_PANEL;
	extern const Panel BATMAN_BEGINS_PANEL;
	extern const Panel SONIC_HEROES_PANEL;
	extern const Panel SONIC_UNLEASHED_PANEL, SONIC_UNLEASHED_EUROPE_PANEL;
	extern const Panel SONIC_RIDERS_PANEL;
	extern const Panel SPIDER_MAN_2002_PANEL;
	extern const Panel EVERYBODYS_GOLF_4_PANEL, HOT_SHOTS_GOLF_FORE_PANEL;
	extern const Panel APE_ESCAPE_2_PANEL;
	extern const Panel MANHUNT_2_PANEL, MANHUNT_2_EUROPE_PANEL;
	extern const Panel SOPRANOS_PANEL;
	extern const Panel ULTRAMAN_PANEL;
	extern const Panel FIFA_14_PANEL;
	extern const Panel WARRIOR_WITHIN_PANEL, WARRIOR_WITHIN_EUROPE_PANEL;
	extern const Panel TEKKEN_FOUR_PANEL;
	extern const Panel HOT_PURSUIT_PANEL;
	extern const Panel JUST_CAUSE_PANEL, JUST_CAUSE_EUROPE_PANEL;
	extern const Panel GUITAR_HERO_PANEL;
	extern const Panel KUNG_FU_PANDA_PANEL;
	extern const Panel FATAL_FRAME_PANEL;
	extern const Panel SMACK_DOWN_PANEL, SMACK_DOWN_EUROPE_PANEL;
	extern const Panel BUDOKAI_3_PANEL;
	extern const Panel BURNOUT_REVENGE_PANEL, BURNOUT_REVENGE_EUROPE_PANEL;
	extern const Panel NASCAR_PANEL;
	extern const Panel BULLY_PANEL;
	extern const Panel DOKAPON_PANEL;
	extern const Panel WRATH_OF_CORTEX_PANEL, WRATH_OF_CORTEX_REVISED_PANEL;
	extern const Panel PARAPPA_2_PANEL, PARAPPA_2_EU_PANEL;
	extern const Panel TEKKEN_TAG_PANEL, TEKKEN_TAG_EUROPE_PANEL, TEKKEN_TAG_JAPAN_PANEL;
	extern const Panel TENKAICHI_3_PANEL, TENKAICHI_3_EUROPE_PANEL, SPARKING_METEOR_PANEL;

	/// The panel of a game, or null without one.
	const Panel* FindPanel(Game game);

	/// The program of a row in GamePanels.cpp, by 16 instructions that use the addresses its panel reads: where they are the same, what
	/// they use is at the same places. None of them is one that a patch or a cheat of the app's own changes.
	struct KnownProgram
	{
		std::string_view serial;
		u32 crc; // of the whole program, as in the row
		u32 checksum; // of the instructions, in the order of their addresses
		std::array<u32, 16> places; // the addresses of the instructions
	};

	/// By these IdentifyCopy knows an altered copy. A program without an entry is known by its checksum only.
	std::span<const KnownProgram> KnownPrograms();
} // namespace GamePanels
