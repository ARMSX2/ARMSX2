// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Shadow of the Colossus, the US disc.

#include "GamePanels/ColossusFrame.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace GamePanels
{
	namespace
	{
		/// The variables of the game are in two modules that the program loads when it starts. These letters begin the second.
		bool IsLoaded(const Memory& m) { return m.Text(0x1333540, "xff2"); }

		// How many reasons the game has not to draw its gauges. It counts one up when play stops and one down when play goes
		// on, never below 0, and only the drawing goes by it. To take the gauges off, the panel adds a number of its own.
		constexpr u32 REASONS = 0x1465bfc, PANELS_OWN = 0x100;
		constexpr u32 MOST_REASONS = 4;

		/// The game's part of that count, or none when the word cannot be the count.
		std::optional<u32> GamesReasons(const Memory& m)
		{
			const u32 count = m.Read(REASONS);
			if (count <= MOST_REASONS)
				return count;
			if (count < PANELS_OWN - MOST_REASONS || count > PANELS_OWN + MOST_REASONS)
				return std::nullopt;
			return count > PANELS_OWN ? count - PANELS_OWN : 0;
		}

		/// The gauges have no switches of their own.
		std::vector<Switch> ColossusSwitches(const Memory& m)
		{
			const std::optional<u32> reasons = GamesReasons(m);
			if (!IsLoaded(m) || !reasons)
				return {};
			return {{
				.items = Bit(Item::Health) | Bit(Item::Stamina) | Bit(Item::Weapon) | Bit(Item::Foe),
				.address = REASONS,
				.bits = ~0u,
				.hidden = *reasons + PANELS_OWN,
				.shown = *reasons,
				.marked = m.Read(REASONS) > MOST_REASONS,
			}};
		}

		enum class Character : s16
		{
			Player = 2,
			Horse = 3,
			Colossus = 4,
		};

		/// The game keeps its objects in groups. A group is the number of its first link. A link has the object, a mark for
		/// one that is being taken out, and the number of the next link, and 0 ends the list. An object has a bit of its own
		/// for being deleted. Returns the first character that is neither, or 0 when it is not of this kind.
		u32 FirstOf(const Memory& m, u32 group, Character kind)
		{
			constexpr u32 links = 0x21b900, size = 24;
			u32 at = group;
			for (int i = 0; i < 32; i++) // far more than a group of characters has
			{
				const u32 link = links + m.Read<u16>(at) * size;
				if (link == links)
					return 0;
				const u32 object = m.Object(link);
				if (object && !m.Read<u8>(link + 12) && !(m.Read<u16>(object + 10) & 1))
				{
					// The function every character is handled by, and what kind of character it is.
					return m.Read(object + 4) == 0x1206dd8 && m.Read<s16>(object + 0x400) == static_cast<s16>(kind) ? object : 0;
				}
				at = link + 14;
			}
			return 0;
		}

		/// The place of a character on the game's own map, in decimetres. The map is drawn a little from the south, so that
		/// what is higher up lies farther north on it.
		bool ReadPlace(const Memory& m, u32 character, float& east, float& north)
		{
			const float x = m.Read<float>(character + 0xa0), y = m.Read<float>(character + 0xa4), z = m.Read<float>(character + 0xa8);
			east = -x * 10;
			north = (y * 0.92f - z) * 10;
			return std::abs(east) < 32767 && std::abs(north) < 32767;
		}

		bool ReadColossus(const Memory& m, Frame& f)
		{
			ColossusFrame panel{f};
			// The game's own rule for drawing its gauges: it has no reason not to, and there are no bars of a film scene and no
			// fade over the picture. The last one is set in the menu with the map and when the game is over.
			if (!IsLoaded(m) || GamesReasons(m) != 0u || m.Read<float>(0x1465aa8) != 0 || m.Read<float>(0x1465a90) != 0 ||
				m.Read(0x146583c) != 0)
				return false;
			const u32 player = FirstOf(m, 0x1465940, Character::Player);
			float east, north;
			if (!player || !ReadPlace(m, player, east, north))
				return false;

			const float health = m.Read<float>(0x12de264), grip = m.Read<float>(0x12de260);
			const u32 limits = m.Object(0x1465bb0);
			const float health_cap = m.Read<float>(limits + 11 * 4), grip_cap = m.Read<float>(limits + 12 * 4);
			if (!limits || !(health_cap >= 1 && health_cap < 10000 && health >= 0 && health <= health_cap + 1) ||
				!(grip_cap >= 1 && grip_cap < 10000 && grip >= 0 && grip <= grip_cap + 1))
				return false;

			// The table of the colossi, in the order they are met.
			constexpr u32 count = ColossusFrame::COLOSSI, size = 0xec;
			const u32 colossi = m.Object(0x156b450);
			if (m.Read(0x156b44c) != count || !colossi)
				return false;

			// Someone who is still alive has a little left, however short the bar.
			const auto whole = [](float v) { return static_cast<s32>(std::ceil(v)); };
			panel.health() = whole(health);
			panel.capacity() = std::lround(health_cap);
			panel.stamina() = whole(grip);
			panel.staminaCap() = std::lround(grip_cap);
			panel.east() = std::lround(east);
			panel.north() = std::lround(north);

			// The way he faces is a rotation.
			const float qx = m.Read<float>(player + 0x500), qy = m.Read<float>(player + 0x504), qz = m.Read<float>(player + 0x508),
						qw = m.Read<float>(player + 0x50c);
			if (std::abs(qx * qx + qy * qy + qz * qz + qw * qw - 1) < 0.02f)
				panel.facing() = std::lround(std::atan2(2 * (qw * qy - qx * qz), 2 * (qx * qx + qy * qy) - 1) * 180 / std::numbers::pi_v<float>);

			const u32 weapon = m.Read(0x1466eb0);
			panel.selected() = weapon >= 1 && weapon <= 9 ? static_cast<s32>(weapon) : -1;

			// How strong a stab or an arrow would be, which rises to 100 while the sword is up or the bow is drawn. The gauge for the
			// grip shows it as a ring that grows to its rim.
			const float power = m.Read<float>(0x12de268);
			if (power > 0)
				panel.colossusCharge() = whole(std::min(power, 100.0f) * 10);

			// With the stab the power is back at 0, and the gauge flashes for half a second, as large as the power was. The marks of
			// that stay in memory afterwards, so only the game's clock tells whether it is over.
			constexpr float flash_time = 0.5f;
			const float strength = m.Read<float>(0x12f2994), since = m.Read<float>(0x1465808) - m.Read<float>(0x12f2998);
			if (strength > 0 && strength <= 1 && since >= 0 && since < flash_time)
			{
				panel.colossusStab() = whole(strength * 1000);
				panel.colossusFlash() = std::lround(std::sin(since / flash_time * std::numbers::pi_v<float>) * 1000);
			}

			// The horse, first of the places. He sits on it when it is what his character moves with.
			float horse_east, horse_north;
			const u32 horse = FirstOf(m, 0x1465944, Character::Horse);
			if (horse && ReadPlace(m, horse, horse_east, horse_north))
			{
				panel.nearby() = 1;
				panel.setHorseEast(std::lround(horse_east));
				panel.setHorseNorth(std::lround(horse_north));
				panel.vehicle() = m.Read(player + 0x9e0) == horse;
				const auto apart = [&](u32 axis) { return m.Read<float>(horse + axis) - m.Read<float>(player + axis); };
				panel.horseAway() = std::lround(std::hypot(apart(0xa0), apart(0xa4), apart(0xa8)));
			}

			// Then the places where the game's map has the faces of the beaten ones. What has happened in the game is kept as
			// one bit each, and the table has the numbers of the bits.
			const auto flag = [&m](u32 number) { return number < 0x400 && (m.Read<u8>(0x12d9b50 + number / 8) >> (number % 8) & 1); };
			for (u32 i = 0; i < count; i++)
			{
				const u32 colossus = colossi + i * size;
				const float x = m.Read<float>(colossus + 0x44) * 10, z = m.Read<float>(colossus + 0x4c) * 10;
				// Set until it is beaten.
				if (flag(m.Read(colossus + 0x18)) || !(std::abs(x) < 32767 && std::abs(z) < 32767))
					continue;
				panel.beaten() |= 1 << i;
				panel.setDefeatedEast(i, std::lround(x));
				panel.setDefeatedNorth(i, std::lround(z));
			}

			// The one to look for, once he has met it. Until then the panel says nothing about it.
			const u32 current = m.Read(0x12d9bc0);
			if (current >= count || !flag(m.Read(colossi + current * size + 0x1c)))
				return true;
			panel.foe() = current + 1;
			// Its health is in the part that decides what it does, which a structure of the character's leads to.
			const u32 foe = FirstOf(m, 0x1465948, Character::Colossus);
			const u32 mind = foe ? m.Object(foe + 0x1220) : 0;
			const u32 state = mind ? m.Object(mind) : 0;
			const float most = m.Read<float>(state + 0x40), left = m.Read<float>(state + 0x44);
			if (state && most >= 1 && most < 1e6f && left >= 0 && left <= most)
			{
				panel.foeHealth() = whole(left);
				panel.foeCapacity() = std::lround(most);
			}
			return true;
		}

		// Always in main memory while the game runs, each after a header with its name.
		constexpr Texture COLOSSUS_TEXTURES[] = {
			{"map", 512, 512, 4, Layout::Upload32, 0x2a0630, 0x2c0630, 0x28225791},
			{"marks", 64, 64, 4, Layout::Linear, 0x2fa8b0, 0x2fb0b0, 0x6ba590d2, 0xabf1f1ea},
			{"arrow", 32, 32, 4, Layout::Linear, 0x2fc000, 0x2fc200, 0x94163e55, 0x5840b500},
			{"weapon1", 64, 64, 4, Layout::Linear, 0x2f82d0, 0x2f8ad0, 0xa971f4fc, 0x3654ec70},
			{"weapon2", 64, 64, 4, Layout::Linear, 0x2f7880, 0x2f8080, 0x32caf0dd, 0x21c723b6},
			{"weapon3", 64, 64, 4, Layout::Linear, 0x2f6e30, 0x2f7630, 0x744e3110, 0x15de5e84},
			{"weapon4", 64, 64, 4, Layout::Linear, 0x2f63e0, 0x2f6be0, 0x1faa567c, 0x81f470fb},
			{"weapon5", 64, 64, 4, Layout::Linear, 0x2f5990, 0x2f6190, 0xd0438a8b, 0xf9b7dc0b},
			{"weapon6", 64, 64, 4, Layout::Linear, 0x2f4f40, 0x2f5740, 0xefdca0b6, 0x39103694},
			{"weapon7", 64, 64, 4, Layout::Linear, 0x2f44f0, 0x2f4cf0, 0x0d403245, 0xecd2dcf1},
			{"weapon8", 64, 64, 4, Layout::Linear, 0x2f3aa0, 0x2f42a0, 0xb70b2bb8, 0x1c8aeb7a},
		};
	} // namespace

	constexpr Panel ColossusPanel = {
		.read = ReadColossus,
		.memory = COLOSSUS_TEXTURES,
		.switches = ColossusSwitches,
	};
} // namespace GamePanels
