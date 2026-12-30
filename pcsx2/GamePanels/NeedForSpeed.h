// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the readers of the Need for Speed games share.

#pragma once

#include "GamePanels/Panel.h"
#include "GamePanels/RoadFrame.h"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <vector>

namespace GamePanels
{
	/// In Need for Speed Points holds markers like those of a city, with one of these in the lowest bits instead of an icon
	/// or a form. East, North and the places of the markers are in parts of the map's width from its middle there, of which
	/// it has ROAD_MAP, whatever the size of its picture.
	inline constexpr float ROAD_MAP = 51200;

	enum class RoadMark : u32
	{
		Rival,
		Showcase,
		SafeHouse,
		CarLot,
		Paint,
		Body,
		Audio,
		Performance,
		Circuit,
		Sprint,
		Drag,
		Drift,
		StreetX,
		League,
		OffRoad,
		Knockout,
		Tollbooth,
		SpeedTrap,
		Blacklist, // a race against the one who is next on it
		HidingPlace,
		PursuitBreaker,
		Camera,
		Checkpoint,
		Shop,
		Police,
		Helicopter,
		Start,
		Finish,
		Roadblock,
	};

	/// From MILESTONE_AT on, while there is a chase in Most Wanted, it holds this many values for each of Milestones things to reach
	/// in it: a RoadMilestone, with ROAD_DONE when it is reached; how far he is, or for Evasion what is left; and how far he has to
	/// get. Times are in milliseconds.
	inline constexpr u32 MILESTONE_SIZE = 3;
	inline constexpr u32 MILESTONE_ROWS = 4;
	inline constexpr u32 MILESTONE_AT = POINT_COUNT - MILESTONE_SIZE * MILESTONE_ROWS;

	enum class RoadMilestone : u32
	{
		SpikeStrips,
		Length,
		Evasion,
		Bounty,
		CopsWrecked,
		CostToState,
		Roadblocks,
		CopsDamaged,
		Infractions,
	};

	enum RoadChase : s32
	{
		ROAD_NO_CHASE,
		ROAD_CHASE,
		ROAD_COOLDOWN, // they have lost sight of him
	};

	/// Set for the marker the game leads the player to, and for a race he has won.
	inline constexpr u32 ROAD_GOAL = 0x40;
	inline constexpr u32 ROAD_DONE = 0x20;

	/// From BOARD_AT on it holds this many values for each of Board cars in a race, the first one first: the driver's name, up to
	/// BOARD_NAME characters in ASCII, four to a value with the first lowest; how far he is behind the player,
	/// less than 0 when ahead, or BOARD_NO_GAP; and whether he is the player. In Underground 2 the gap is in milliseconds, in Most
	/// Wanted in the game's own units of length: metres, or feet with Miles. Undercover has no table, and Board is how many of the
	/// names make up the message of what he has just done well.
	inline constexpr u32 BOARD_AT = 28;
	inline constexpr u32 BOARD_SIZE = 6;
	inline constexpr s32 BOARD_ROWS = 6;
	inline constexpr u32 BOARD_NAME = 16, BOARD_GAP = 4, BOARD_OWN = 5;
	inline constexpr s32 BOARD_CREW = 2; // in place of 1 for the player, for one of his crew
	inline constexpr s32 BOARD_NO_GAP = INT32_MIN;
	static_assert(BOARD_AT + BOARD_ROWS * BOARD_SIZE <= POINT_COUNT);

	/// Where the game's map has an arrow for each car and names for its courses, there are fewer markers. From HEADING_AT on follow
	/// where each of the markers heads, like Facing or -1, and before the table the name of the course, in ASCII, four characters to a
	/// value with the first lowest, up to a 0.
	inline constexpr u32 HEADING_AT = 14, HEADING_COUNT = HEADING_AT / MARKER_SIZE;
	inline constexpr u32 COURSE_AT = HEADING_AT + HEADING_COUNT, COURSE_SIZE = BOARD_AT - COURSE_AT;

	/// Outside of a race it holds the Route from ROUTE_AT on, a place in each value like those of the markers.
	inline constexpr u32 ROUTE_AT = 36;
	inline constexpr u32 ROUTE_COUNT = POINT_COUNT - ROUTE_AT;
}

namespace GamePanels::NeedForSpeed
{
	constexpr s32 TICKS = 4; // of the game's clock in a millisecond
	constexpr float METRES_TO_MILES = 2.237f, METRES_TO_KILOMETRES = 3.6f; // for a second, as the game has them

	/// The square of the world that a map shows, in metres.
	struct Square
	{
		float west = 0, north = 0, size = 0;

		bool Has(float east, float to_north) const { return east >= west && east < west + size && to_north <= north && to_north > north - size; }

		bool IsSane() const { return std::abs(west) < 100000 && std::abs(north) < 100000 && size > 100 && size < 100000; }

		/// Places beyond the map stay at its edge.
		s32 East(float east) const { return Part((east - west) / size); }
		s32 North(float to_north) const { return -Part((north - to_north) / size); }
		s32 Pack(float east, float to_north) const { return static_cast<s32>(u32(u16(East(east))) << 16 | u16(North(to_north))); }

	private:
		static s32 Part(float part) { return static_cast<s32>(std::lround((std::clamp(part, 0.0f, 1.0f) - 0.5f) * ROAD_MAP)); }
	};

	inline bool IsPlace(float east, float north) { return std::abs(east) < 100000 && std::abs(north) < 100000; }

	struct Spot
	{
		float east = 0, north = 0;

		float Distance(const Spot& to) const { return std::hypot(to.east - east, to.north - north); }

		/// The place next to it on the straight way between these two.
		static Spot Nearest(const Spot& to, const Spot& from, const Spot& end)
		{
			const float x = end.east - from.east, y = end.north - from.north, length = x * x + y * y;
			const float at = length > 0 ? std::clamp(((to.east - from.east) * x + (to.north - from.north) * y) / length, 0.0f, 1.0f) : 0;
			return {from.east + x * at, from.north + y * at};
		}
	};

	/// The same way with this many points at most, and as true to it as that allows.
	inline std::vector<Spot> Thin(const std::vector<Spot>& way, size_t most)
	{
		for (float off = 2;; off *= 1.5f)
		{
			std::vector<Spot> thin = {way[0]};
			for (size_t from = 0, to; from + 1 < way.size(); from = to)
			{
				// The furthest point with nothing between that is too far from the straight way to it.
				for (to = from + 1; to + 1 < way.size(); to++)
				{
					const auto strays = [&](const Spot& p) { return p.Distance(Spot::Nearest(p, way[from], way[to + 1])) > off; };
					if (std::any_of(way.begin() + from + 1, way.begin() + to + 1, strays))
						break;
				}
				thin.push_back(way[to]);
			}
			if (thin.size() <= most)
				return thin;
		}
	}

	/// Copies a driver's name of plain characters into a row of the table.
	inline void CopyName(const Memory& m, u32 from, Frame& f, u32 row)
	{
		for (u32 c = 0; c < BOARD_NAME; c++)
		{
			const u8 letter = m.Read<u8>(from + c);
			if (letter < 0x20 || letter > 0x7e)
				break;
			RoadFrame{f}.setLetter(row, c, letter);
		}
	}

	/// Adds a mark while there is room. What marks the player's goal goes on top.
	inline void AddMark(Frame& f, s32 most, const Square& map, float east, float north, RoadMark kind, u32 colour, u32 flags)
	{
		RoadFrame panel{f};
		if (panel.nearby() >= most || !IsPlace(east, north))
			return;
		const u32 at = panel.nearby()++;
		panel.place(at) = map.Pack(east, north);
		panel.look(at) = static_cast<s32>((colour & 0xffffff) << 8 | flags | static_cast<u32>(kind));
		if (flags & ROAD_GOAL)
		{
			std::swap(panel.place(at), panel.place(0));
			std::swap(panel.look(at), panel.look(0));
		}
	}

	/// The game's description of one of the textures it has loaded, by name, or 0. They come in packs, in a list that has the
	/// ones used last in front. A pack starts with its name, which for a map is that of its only texture.
	inline u32 FindPackedTexture(const Memory& m, u32 list, std::string_view name)
	{
		u32 pack = m.Object(list);
		for (int i = 0; i < 100 && pack && pack != list; i++, pack = m.Object(pack))
		{
			if (!m.Text(pack + 8, name))
				continue;
			const u32 header = m.Object(pack + 0x70), table = header ? m.Object(header + 0x74) : 0;
			const u32 entry = table && m.Read(header + 0x70) == pack ? m.Object(table + 4) : 0;
			return entry && m.Text(entry + 0xc, name) ? entry : 0;
		}
		return 0;
	}

	/// What the games pack begins with this many bytes: how it is packed, its size, and in the last four how much of it there is.
	inline constexpr u32 PACKED_HEAD = 16;

	/// Unpacks as many bytes as it has to be. False when it is something else.
	bool Unpack(Bytes from, size_t size, Buffer& to);

	/// The number that the games have for a name, which goes on from the one of its first part.
	constexpr u32 NumberOf(std::string_view name, u32 number = 0xffffffff)
	{
		for (const char letter : name)
			number = number * 33 + static_cast<u8>(letter);
		return number;
	}

	/// One of the files that the later games keep in a few large ones, by the number of its name. Empty when it is not there.
	Buffer ReadFile(const SectorReader& read, u32 name);

	/// The pixels and the palette of a texture in such a file, by the number of its name. Empty when it is not there, or when it does
	/// not have this size and depth.
	Buffer ReadTexture(Bytes file, u32 name, int width, int height, int depth);

	/// One of a game's own fonts, for a picture of cells with one of these characters in each, in their order.
	struct Font
	{
		/// How a font's table begins, where a font has its texture and then the table, and where the texture's description has its size
		/// and its pixels.
		struct Form
		{
			u32 table_name, texture, size, pixels;
		};
		static constexpr Form EARLY = {0x53544e46, 8, 0x44, 0x70}, LATE = {0x46746e46, 12, 0x28, 0x50};

		Place list; // the game's ring of the fonts it has loaded
		std::string_view name;
		const char* picture; // what the panel calls it
		std::string_view characters;
		int columns;
		int width, height; // of a cell, in the pixels of the font
		int top; // the first line of the font that is in the cell
		int larger; // how many times as large the picture is as the font, which is too small for a whole screen
		Form form = EARLY;
	};

	/// What the panel writes in the games' letters, and with those that have digits only.
	inline constexpr std::string_view FONT_CHARACTERS =
		"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz.,:;/+-%&'!?()$#";
	inline constexpr std::string_view DIGIT_CHARACTERS = "0123456789NR";

	/// A part of a picture, in rows.
	template <typename T>
	struct Area
	{
		T* first;
		s32 stride, width, height;
	};

	/// Adds a shape to one that is k times as large, which begins this far to the left of it and above it, in pixels of the smaller
	/// one. Between those it goes along smooth curves, with the shape's edge where they are half covered: that keeps the edges
	/// sharp in the larger size.
	void Enlarge(const Area<const float>& ink, s32 k, s32 move, s32 lower, const Area<u32>& to);

	/// Copies the font's table and its texture, and draws the picture of them.
	bool GatherLetters(const Font& font, Bytes memory, Buffer& data);
	bool DrawLetters(const Font& font, Bytes data, const Publish& publish);

	template <const Font& font>
	inline constexpr Drawing LETTERS = {
		[](Bytes memory, Buffer& data) { return GatherLetters(font, memory, data); },
		[](Bytes data, const Publish& publish) { return DrawLetters(font, data, publish); },
	};

	/// White pictures with a black outline that the later games colour, all of 32 by 32 pixels. They become a sheet like that of a font:
	/// first a cell with what is white of each, and then as many with their whole shapes.
	struct Sign
	{
		u32 description; // where the game has that of the texture
		std::string_view name;
	};
	struct SignSheet
	{
		const char* picture; // what the panel calls it
		std::span<const Sign> signs;
		s32 size = 32, larger = 3; // how large each is, and how much larger the panel has it
		u32 moved = 0; // how much farther on the running program has the descriptions
	};
	inline constexpr s32 SIGN_COLUMNS = 8;
	bool GatherSigns(const SignSheet& sheet, Bytes memory, Buffer& data);
	bool DrawSigns(const SignSheet& sheet, Bytes data, const Publish& publish);

	template <const SignSheet& sheet>
	inline constexpr Drawing SIGNS = {
		[](Bytes memory, Buffer& data) { return GatherSigns(sheet, memory, data); },
		[](Bytes data, const Publish& publish) { return DrawSigns(sheet, data, publish); },
	};

	/// A picture that is made of the game's data.
	constexpr Texture Drawn(const char* name, const Drawing& drawing)
	{
		return {name, 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &drawing};
	}
} // namespace GamePanels::NeedForSpeed
