// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Gran Turismo 4, the US and European discs. One pointer at a fixed address leads to everything about a race; the other places are
// offsets into the game's own objects.

#include "GamePanels/GranTurismo4Frame.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <numbers>
#include <optional>

namespace GamePanels
{
	namespace
	{
		constexpr u32 RACE_DATA = 0x621cb4;
		constexpr u32 SPEED_UNIT = 0x6244d8;

		/// One instruction of each routine that follows these pointers: they are not loaded, or not the ones known here,
		/// when a word differs.
		struct Routine
		{
			u32 address, word;
		};
		using Program = Routine[3];
		constexpr Program US = {{0x3beeb4, 0x92220000}, {0x39fc9c, 0x0c0efb9e}, {0x5fdfe0, 0x8c621cb4}};
		constexpr Program EUROPE = {{0x3bf1ac, 0x92220000}, {0x39ff94, 0x0c0efc5c}, {0x5fdfe0, 0x8c621cb4}};

		constexpr u32 MAX_CARS = GranTurismo4Frame::MAX_CARS;

		// Offsets into the dashboard object. PARTS has a bit for each part of the display that is drawn, CHOSEN the parts
		// the game itself wants drawn. INSTRUMENTS points to the speed, gear, revs, pedals and warning lights of the view.
		constexpr u32 INSTRUMENTS = 0x14, PARTS = 0x58, CHOSEN = 0x5c;
		constexpr u32 MAP_PART = 0x02, INSTRUMENTS_PART = 0x08, TIMES_PART = 0x10, LAP_PART = 0x20, RANK_PART = 0x40;
		constexpr u32 KNOWN_PARTS = 0x7ff;
		constexpr u32 RACE_DASHBOARD = 0x67e278, LICENCE_DASHBOARD = 0x680d00; // what the two kinds of object start with

		struct Race
		{
			u32 data, race, dashboard, cars, table, track, map;
			u32 count, player;
		};

		std::optional<Race> FindRace(const Memory& m, const Program& routines)
		{
			for (const auto& routine : routines)
			{
				if (m.Read(routine.address) != routine.word)
					return std::nullopt;
			}
			// In menus some of these are 0 and others keep pointing at what is no longer there.
			const auto follow = [&m](u32 object, u32 offset) { return object ? m.Object(object + offset) : 0; };
			Race r;
			r.data = m.Object(RACE_DATA);
			r.race = follow(r.data, 0x84);
			r.dashboard = follow(r.race, 0xe420);
			r.cars = follow(r.data, 0x60);
			r.table = follow(r.cars, 8);
			r.track = follow(follow(r.data, 0x80), 4);
			r.map = follow(r.track, 0x84);
			if (!r.dashboard || !r.table || !r.map || m.Read(r.dashboard + 4) != r.data)
				return std::nullopt;
			r.count = m.Read(r.cars);
			r.player = m.Read<u8>(r.dashboard + 0x2e);
			if (r.count < 1 || r.count > MAX_CARS || r.player >= r.count)
				return std::nullopt;
			return r;
		}

		/// Not in a replay, in the event's menu, which is drawn over the track, or after failing a licence test.
		bool IsDriving(const Memory& m, const Race& r)
		{
			return m.Read(r.dashboard + 0x20) == 0 && m.Read<float>(r.dashboard + 0xbc) > 0;
		}

		s32 Time(const Memory& m, u32 address)
		{
			const s32 ms = m.Read<s32>(address);
			return ms >= 0 && ms < 359999999 ? ms : NO_TIME;
		}

		/// What a licence test takes for gold, silver and bronze. None where the game has something else to show there.
		std::optional<std::array<s32, 3>> TimesToBeat(const Memory& m, u32 dashboard)
		{
			if (m.Read(dashboard) != LICENCE_DASHBOARD || m.Read(dashboard + 0x4380) != 1)
				return std::nullopt;
			std::array<s32, 3> times;
			for (u32 i = 0; i < 3; i++)
			{
				const u32 item = dashboard + 0x3f30 + i * 0x70;
				times[i] = Time(m, item + 0x6c);
				if (!m.Read<u8>(item) || times[i] <= (i ? times[i - 1] : 0))
					return std::nullopt;
			}
			return times;
		}

		s32 Hundredths(float value) { return static_cast<s32>(std::lround(value * 100)); }

		/// Changes with the track and with the place its outline is loaded at.
		s32 SceneOf(const Memory& m, const Race& r)
		{
			u32 hash = r.map;
			const auto mix = [&hash](u32 word) { hash = (hash ^ word) * 16777619; };
			mix(m.Read(r.map + 0x28));
			for (u32 i = 0; i < 16; i += 4)
			{
				mix(m.Read(r.data - 0x108 + i)); // the track's name
				mix(m.Read(r.map + 0x18 + i)); // where the outline lies in the world
			}
			return static_cast<s32>(hash);
		}

		/// Every car on the track map, the player's first. False when one of them is not where a car can be.
		bool ReadCars(const Memory& m, const Race& r, u32 player, Frame& f)
		{
			GranTurismo4Frame panel{f};
			const float map_x = m.Read<float>(r.map + 0x18), map_z = m.Read<float>(r.map + 0x1c);
			const float scale = m.Read<float>(r.map + 0x20);
			const float angle = m.Read<float>(r.map + 0x24) * (std::numbers::pi_v<float> / 180);
			const float sine = std::sin(angle) * scale, cosine = std::cos(angle) * scale;

			// The way driven since the start. A finished car's place is settled while it drives on, so it has none.
			const u32 course = m.Object(r.track + 0xdc);
			const float length = course ? m.Read<float>(course + 0x14) : 0;
			const auto way = [&](u32 physics) -> std::optional<double> {
				const float along = m.Read<float>(physics + 0x5a8);
				if (!(length > 100 && length < 100000 && std::abs(along) < 2 * length) || m.Read<u8>(physics + 0x5b6))
					return std::nullopt;
				return (m.Read<s16>(physics + 0x5b0) - 1) * double(length) + along;
			};
			const u32 player_physics = m.Object(player + 0x18);
			const std::optional<double> player_way = way(player_physics);

			const auto add = [&](u32 physics) {
				// The game draws a car between its last two positions.
				const float t = m.Read<float>(physics + 0x554);
				const auto between = [&](u32 from, u32 to) {
					return m.Read<float>(physics + from) * (1 - t) + m.Read<float>(physics + to) * t;
				};
				const float x = between(0x888, 0x8a4) - map_x, z = between(0x890, 0x8ac) - map_z;
				const float right = (x * cosine - z * sine) * 100, down = (x * sine + z * cosine) * 100;
				if (!(std::abs(right) < 32000 && std::abs(down) < 32000))
					return false;
				const std::optional<double> car_way = way(physics);
				const double gap = car_way && player_way ? (*car_way - *player_way) * 100 : INFINITY;
				const u32 at = panel.nearby()++;
				panel.setRight(at, std::lround(right));
				panel.setDown(at, std::lround(down));
				panel.gap(at) = std::abs(gap) < 2e9 ? static_cast<s32>(std::lround(gap)) : NO_GAP;
				return true;
			};
			if (!add(player_physics))
				return false;
			// The game's list of the cars on the track: a pointer to the first, and in each car one to the next.
			u32 link = r.cars + 0x18;
			for (u32 i = 0; i < r.count && m.Read(link); i++)
			{
				const u32 car = m.Object(link);
				const u32 physics = car ? m.Object(car + 0x18) : 0;
				if (!physics || (car != player && !add(physics)))
					return false;
				link = car + 0xc;
			}
			return true;
		}
	} // namespace

	template <const Program& program>
	static bool ReadGranTurismo4(const Memory& m, Frame& f)
	{
		GranTurismo4Frame panel{f};
		const std::optional<Race> race = FindRace(m, program);
		if (!race || !IsDriving(m, *race))
			return false;
		const u32 car = m.Object(race->table + 4 * race->player);
		const u32 physics = car ? m.Object(car + 0x18) : 0;
		const u32 specification = physics ? m.Object(physics + 0x10) : 0;
		if (!specification)
			return false;

		// What the dashboard shows, as it last prepared it.
		const u32 d = race->dashboard;
		const auto shows = [&](u32 offset, RaceDisplay what) { panel.shown() |= m.Read<u8>(d + offset) ? what : 0; };
		shows(0x1398, SHOWS_RANK);
		if (!m.Read<u8>(d + 0x3a))
			shows(0x1300, SHOWS_LAP);
		shows(0x15f8, SHOWS_CLOCK);
		shows(0x1588, SHOWS_LAST);
		shows(0x14a8, SHOWS_BEST);
		panel.rank() = m.Read<s32>(d + 0x13b0);
		panel.cars() = race->count;
		panel.lap() = m.Read<s32>(d + 0x1368);
		panel.laps() = m.Read<s32>(d + 0x136c);
		panel.lapTime() = Time(m, d + 0x1664);
		panel.lastLap() = Time(m, d + 0x15f4);
		panel.bestLap() = Time(m, d + 0x1514);
		if (const auto times = TimesToBeat(m, d))
		{
			panel.goldTime() = (*times)[0];
			panel.silverTime() = (*times)[1];
			panel.bronzeTime() = (*times)[2];
		}
		if (((panel.shown() & SHOWS_RANK) && (panel.rank() < 1 || panel.rank() > panel.cars())) ||
			((panel.shown() & SHOWS_LAP) && (panel.lap() < 0 || panel.lap() > 9999 || panel.laps() < 0 || panel.laps() > 9999)))
			return false;

		// What the car does, up to two fields ahead of the picture.
		const float speed = m.Read<float>(physics + 0x6c8), revs = m.Read<float>(physics + 0x738);
		const float throttle = m.Read<float>(physics + 0x58c), brake = m.Read<float>(physics + 0x590);
		panel.gear() = m.Read<u8>(physics + 0x624);
		if (!(speed > -1 && speed < 1000 && revs >= 0 && revs < 100000 && throttle >= 0 && throttle <= 1 &&
				brake >= 0 && brake <= 1) ||
			panel.gear() > 15)
			return false;
		panel.miles() = m.Read(SPEED_UNIT) == 1;
		panel.speed() = static_cast<s32>(std::max(0.0f, speed) * 3.6 * (panel.miles() ? 0.62139 : 1) + 0.5);
		panel.revs() = std::lround(revs);
		panel.redLine() = m.Read<u8>(specification + 0x1074) * 100;
		panel.dialEnd() = m.Read<u8>(specification + 0x1075) * 1000;
		panel.throttle() = Hundredths(throttle);
		panel.brake() = Hundredths(brake);
		const float boost = m.Read<float>(physics + 0x60c);
		if (m.Read<float>(specification + 0x230) != 0 && std::abs(boost) < 100)
		{
			panel.turbo() = 1;
			panel.boost() = Hundredths(boost);
		}
		const float fuel = m.Read<float>(physics + 0x5d4), tank = m.Read<float>(physics + 0x5d0);
		if (tank > 0 && tank < 10000 && fuel >= 0 && fuel <= tank)
		{
			panel.fuel() = Hundredths(fuel);
			panel.tank() = Hundredths(tank);
		}
		panel.halted() = m.Read(race->race + 0xcd8) != 0;
		panel.scene() = SceneOf(m, *race);
		return ReadCars(m, *race, car, f);
	}

	/// Finds the outline of the track that is loaded. Each track has its own, so there is no checksum to know it by, and
	/// the game's description of the picture has to hold together instead.
	template <const Program& program>
	static bool FindGranTurismo4Outline(std::span<const u8> memory, Texture& texture)
	{
		if (memory.size() < MEMORY_SIZE)
			return false;
		const Memory m{memory.first(MEMORY_SIZE)};
		const std::optional<Race> race = FindRace(m, program);
		constexpr u32 GTCM = 0x4d435447, TEX1 = 0x31786554; // the four letters these objects start with
		if (!race || m.Read(race->map) != GTCM)
			return false;
		const u32 picture = m.Object(race->map + 0x28);
		if (!picture || m.Read(picture) != TEX1 || m.Read(picture + 4) != picture)
			return false;

		const u32 width = m.Read(race->map + 0x10), height = m.Read(race->map + 0x14);
		if (width < 16 || width > 512 || height < 16 || height > 512)
			return false;

		// The picture's transfers to the GS: 4-bit indices and their 16 colours.
		struct Transfer
		{
			u32 address;
			u16 block;
			u8 buffer_width, format;
			u16 width, height;
		};
		constexpr u8 PSMCT32 = 0, PSMT4 = 20;
		const u32 list = m.Object(picture + 0x1c);
		const u32 count = m.Read<u16>(picture + 0x16);
		if (!list || count > 8)
			return false;
		bool indices = false, colours = false;
		for (u32 i = 0; i < count; i++)
		{
			const Transfer t = m.Read<Transfer>(list + i * sizeof(Transfer));
			if (t.format == PSMT4 && t.width >= width && t.width <= 1024 && t.width % 2 == 0 && t.height >= height)
			{
				texture.pixels = t.address;
				texture.stride = t.width;
				indices = true;
			}
			else if (t.format == PSMCT32 && u32(t.width) * t.height == 16)
			{
				texture.palette = t.address;
				colours = true;
			}
		}
		texture.width = width;
		texture.height = height;
		return indices && colours;
	}

	template <const Program& program>
	constexpr Texture GRAN_TURISMO_4_TEXTURES[] = {
		{"outline", 0, 0, 4, Layout::Linear, 0x0, 0x0, 0, 0, 0, FindGranTurismo4Outline<program>},
	};

	/// Whether the game has a line of text above the instruments, such as a penalty or what to do in a licence test.
	static bool ShowsMessage(const Memory& m, u32 dashboard)
	{
		const u32 message = dashboard + 0x228c;
		return m.Read<u8>(message) && m.Read<float>(message + 0x54) > 0 && (m.Read<u8>(message + 0x90) || m.Read(message + 0x30));
	}

	/// The parts that the game draws now if nobody else changes them. It works them out at the start of a drive and with every
	/// change of the mode, so in a replay or a menu it is not the player's choice for driving that has to be put back.
	static u32 GamesOwnParts(const Memory& m, u32 dashboard)
	{
		constexpr u32 driving = 1, replay = 2, other_replay = 3; // 0 is driving too
		const u32 mode = m.Read(dashboard + 0x20);
		if (!m.Read<u8>(dashboard + 0x3e))
			return 0; // not started yet
		if (mode <= driving)
			return m.Read(dashboard + CHOSEN);
		if ((mode != replay && mode != other_replay) || m.Read<u8>(dashboard + 0x43))
			return 0;
		return m.Read(dashboard + 0x60) & (mode == other_replay ? ~4u : ~0u);
	}

	template <const Program& program>
	static std::vector<Switch> GranTurismo4Switches(const Memory& m)
	{
		const std::optional<Race> race = FindRace(m, program);
		if (!race)
			return {};
		const u32 parts = race->dashboard + PARTS, own = GamesOwnParts(m, race->dashboard);
		if ((m.Read(parts) | m.Read(race->dashboard + CHOSEN)) & ~KNOWN_PARTS)
			return {};
		const auto part = [&](Item item, u32 bit) { return Switch{Bit(item), parts, bit, 0, own & bit, false, race->dashboard}; };
		std::vector<Switch> switches = {part(Item::Map, MAP_PART), part(Item::Rank, RANK_PART), part(Item::Lap, LAP_PART),
			part(Item::Times, TIMES_PART)};
		// In a licence test the times to beat go with the others, and so does the number of cones that were knocked over, which
		// is not on the panel.
		const u32 cones = race->dashboard + 0x42c8;
		if (m.Read(race->dashboard) != RACE_DASHBOARD &&
			(!TimesToBeat(m, race->dashboard) || (m.Read<u8>(cones) && m.Read<s32>(cones + 0x6c) > 0)))
			switches.back().items |= Bit(Item::Other);

		// The message goes with the instruments. While there is one, they have to go by a switch of their own, which the game
		// turns on again with every change of the view. It draws them once then before they are gone.
		switches.push_back(part(Item::Speed, INSTRUMENTS_PART));
		if (ShowsMessage(m, race->dashboard))
			switches.back().items |= Bit(Item::Other);
		const u32 instruments = m.Read(race->dashboard + INSTRUMENTS);
		if ((instruments == race->dashboard + 0x108 || instruments == race->dashboard + 0xd58) && m.Read<u8>(instruments) <= 1)
			switches.push_back({Bit(Item::Speed), instruments, 0xff, 0, 1, false, race->dashboard + INSTRUMENTS});
		return switches;
	}

	constexpr Panel GranTurismo4Panel = {
		.read = ReadGranTurismo4<US>,
		.memory = GRAN_TURISMO_4_TEXTURES<US>,
		.switches = GranTurismo4Switches<US>,
	};
	constexpr Panel GranTurismo4EuropePanel = {
		.read = ReadGranTurismo4<EUROPE>,
		.memory = GRAN_TURISMO_4_TEXTURES<EUROPE>,
		.switches = GranTurismo4Switches<EUROPE>,
	};
} // namespace GamePanels
