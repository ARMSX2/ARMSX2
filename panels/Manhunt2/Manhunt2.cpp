// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Manhunt 2, the US and European discs. The radar is read as the game itself draws it: who is on it, in which shape and colour, and how faded.

#include "GamePanels/Manhunt2Frame.h"
#include "panels/Manhunt2/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <cmath>

namespace GamePanels
{
	namespace
	{
		// ---- Whoever is in the level ----

		constexpr u32 PLAYER = 0x3fbbd0, CAMERA = 0x3fbbc8, CAMERA_BODY = 0x100;
		/// The body of somebody leads to the matrix he stands by: its last two rows are the way he looks and his place.
		constexpr u32 BODY = 0x104, LOOKS = 0xa0, STANDS = 0x70;
		constexpr u32 HEALTH = 0xd0, UNIT = 0xb8, MOST_HEALTH = 0xa4;
		constexpr u32 KIND = 0xbc, STATE = 0xc0, AWAY = 0x800;

		/// All of them, each in a link with the next one's address.
		constexpr u32 EVERYBODY = 0x4a3384, NEXT = 8, MOST_LINKS = 4096;

		// ---- The game's own display ----

		struct Display
		{
			u32 health, radar, weapon;
		};

		struct Program
		{
			u32 globals; // Distance from each US address to the corresponding global.
			u32 display; // The European disc keeps the three parts in a separate allocation.

			Display Parts(const Memory& m) const
			{
				if (!display)
					return {0x97d630, 0x97d6f0, 0x97d750};
				return {m.Object(display + 0xc), m.Object(display + 8), m.Object(display + 4)};
			}
		};
		constexpr Program US{0, 0};
		constexpr Program EUROPE{0x180, 0x4c1178};

		/// The bits of the first word of a part for being there and for blinking.
		constexpr u32 IS_THERE = 0xff, BLINKS = 0xff00;
		constexpr u32 PAUSED = 0x3fbbdc, NO_DISPLAY = 0x4c2470, CHOOSES_WEAPON = 0x6bac41;

		/// Where the weapon and its rounds are is in an object of its own.
		constexpr u32 WEAPON_PLACES = 0x3fa728, ICON_PLACE = 0, ROUNDS_PLACE = 0x30;

		template <const Program& p>
		std::vector<Switch> ManhuntSwitches(const Memory& m)
		{
			constexpr u32 ALL = 0xffffffff, OFF_SCREEN = 0x40000000; // two screens to the right
			const Display parts = p.Parts(m);
			const u32 places = m.Object(p.globals + WEAPON_PLACES);
			if (!places || !parts.health || !parts.radar)
				return {};
			const Switch words[] = {
				{Bit(Item::Health), parts.health + 0xc, ALL, OFF_SCREEN, 0x3f673190},
				{Bit(Item::Map), parts.radar + 0xc, ALL, OFF_SCREEN, 0x3d9652bd},
				{Bit(Item::Weapon), places + ICON_PLACE, ALL, OFF_SCREEN, 0xbd178d50},
				{Bit(Item::Weapon), places + ROUNDS_PLACE, ALL, OFF_SCREEN, 0x3f5851ec},
			};
			return FixedSwitches(m, words);
		}

		bool Shows(const Memory& m, u32 part) { return part && (m.Read(part) & (IS_THERE | BLINKS)); }

		// ---- The radar ----

		void PutMark(Frame& f, float right, float down, u32 shape, u32 colour, u32 light, u32 turn)
		{
			Manhunt2Frame panel{f};
			if (panel.nearby() >= Manhunt2Frame::MARKS || !light)
				return;
			const u32 i = panel.nearby()++;
			panel.setRight(i, std::lround(right * 10000));
			panel.setDown(i, std::lround(down * 10000));
			panel.setShape(i, shape);
			panel.setColour(i, colour);
			panel.setLight(i, light);
			panel.setTurn(i, turn);
		}

		struct Spot
		{
			float x, height, z, look_x, look_z;
		};

		bool ReadSpot(const Memory& m, u32 matrix, Spot& s)
		{
			s = {m.Read<float>(matrix + STANDS), m.Read<float>(matrix + STANDS + 4), m.Read<float>(matrix + STANDS + 8),
				m.Read<float>(matrix + LOOKS), m.Read<float>(matrix + LOOKS + 8)};
			return std::isfinite(s.x) && std::isfinite(s.height) && std::isfinite(s.z) && std::isfinite(s.look_x) && std::isfinite(s.look_z);
		}

		/// Kinds, by bits that have to be set. The player is one of the last, and the hunters are PEOPLE.
		constexpr u32 PEOPLE = 0x1f, BODY_LEFT = 0x80000001, FLIES = 0x181, SQUARE = 0x1001;
		constexpr u32 THINGS[] = {0x8001, 0x60001, 0x200001};
		constexpr u32 IS_MARKED = 0x188;

		/// Hunters: what they are up to, and how well he knows where they are, up to 100.
		constexpr u32 MOOD = 0x107c, KNOWN = 0x1080, UNKNOWN_MOOD = 4, ORDERS = 0x36c, NEVER_SHOWN = 0x400000, SPECIAL = 0x10, SPECIAL_2 = 0x370,
					  SPECIAL_3 = 0x47d;
		/// Hunters who hide: a list of what one does, and in it the entry that tells.
		constexpr u32 DOES = 0xfe4, DOES_LIST = 8, DOES_NEXT = 4, HIDING = 0x19, HIDING_NOW = 0x14, HIDES = 6, MOST_DOES = 64;
		constexpr u32 AIMED_AT = 0x4befcc, NO_AIM = 0x482a14, CAN_BE_AIMED_AT = 0x220;
		/// Who is being killed by him is not on the radar.
		constexpr u32 PLAYER_DOES = 0x418, VICTIM = 0x11e4, KILLS = 0x12, KILLS_2 = 0x13;

		constexpr u32 BODY_SEEN = 0x2d5, BODY_LIGHT = 0x220, FLIES_ALARMED = 0x3f9c7c;

		/// Up to ten that the mission points at, with the colour of each.
		constexpr u32 GOALS = 0x6bc890, MOST_GOALS = 10, GOAL_COLOURS = GOALS + 0x28, GOAL_IS_CARRIED = 0x400001, CARRIER = 0x270;

		constexpr float REACH = 20.0f, SAME_FLOOR = 2.0f, BODY_REACH = 27.0f, GOAL_REACH = 1000.0f;

		class RadarReader
		{
		public:
			RadarReader(const Memory& m, u32 globals, Frame& f, const Spot& player, float up_x, float up_z)
				: m(m)
				, globals(globals)
				, f(f)
				, player(player)
				, up_x(up_x)
				, up_z(up_z)
			{
			}

			void Read(u32 self)
			{
				const u32 does = m.Read(self + PLAYER_DOES);
				const u32 victim = does == KILLS || does == KILLS_2 ? m.Read(self + VICTIM) : 0;
				u32 link = m.Object(globals + EVERYBODY);
				for (u32 i = 0; link && i < MOST_LINKS; i++, link = m.Object(link + NEXT))
				{
					const u32 who = m.Object(link);
					if (who && who != self && who != victim && !IsGoal(who))
						Add(who);
				}
				for (u32 i = 0; i < MOST_GOALS; i++)
				{
					if (const u32 goal = m.Object(globals + GOALS + i * 4); goal && goal != victim)
						AddGoal(goal, m.Read(globals + GOAL_COLOURS + i * 4));
				}
			}

		private:
			bool IsGoal(u32 who) const
			{
				for (u32 i = 0; i < MOST_GOALS; i++)
				{
					if (m.Read(globals + GOALS + i * 4) == who)
						return true;
				}
				return false;
			}

			bool Find(u32 who, Spot& s) const
			{
				const u32 body = m.Object(who + BODY), matrix = body ? m.Object(body) : 0;
				return matrix && ReadSpot(m, matrix, s);
			}

			/// 0 on his floor, 1 above and 2 below.
			int Floor(const Spot& s) const { return s.height + SAME_FLOOR < player.height ? 2 : player.height < s.height - SAME_FLOOR ? 1 : 0; }

			float Distance(const Spot& s) const { return std::hypot(s.x - player.x, s.z - player.z); }

			/// To the right and up on the radar, of which the player's camera looks up.
			std::pair<float, float> Turn(float x, float z) const { return {z * up_x - x * up_z, x * up_x + z * up_z}; }

			void Put(const Spot& s, u32 shape, u32 colour, u32 light)
			{
				if (colour >= MANHUNT_COLOURS)
					return;
				const float far = std::max(Distance(s), REACH);
				const auto [right, up] = Turn((s.x - player.x) / far, (s.z - player.z) / far);
				const auto [look_right, look_up] = Turn(s.look_x, s.look_z);
				const u32 degrees = shape == MANHUNT_ARROW || shape == MANHUNT_COPTER ? u32(std::lround(std::atan2(look_right, look_up) * 57.29578f) + 360) % 360 : 0;
				PutMark(f, right, -up, shape, colour, light, degrees);
			}

			void Add(u32 who)
			{
				const u32 kind = m.Read(who + KIND);
				Spot s;
				if (kind == BODY_LEFT)
				{
					if (m.Read<u8>(who + BODY_SEEN) && Find(who, s) && !Floor(s) && std::abs(s.x - player.x) < BODY_REACH &&
						std::abs(s.z - player.z) < BODY_REACH)
						Put(s, MANHUNT_SKULL, 16, m.Read<u8>(who + BODY_LIGHT));
				}
				else if (kind == FLIES)
				{
					if (Find(who, s))
						Put(s, MANHUNT_COPTER, m.Read<u8>(globals + FLIES_ALARMED) ? 10 : 8, 255);
				}
				else if ((kind & PEOPLE) == PEOPLE)
				{
					if ((m.Read(who + IS_MARKED) || !(m.Read(who + STATE) & AWAY)) && Find(who, s))
						AddHunter(who, s);
				}
				else if (m.Read(who + IS_MARKED) && std::any_of(std::begin(THINGS), std::end(THINGS), [&](u32 bits) { return (kind & bits) == bits; }) &&
						 Find(who, s))
				{
					Put(s, Mark(kind, Distance(s) >= REACH), 19, 255);
				}
			}

			static u32 Mark(u32 kind, bool large)
			{
				if ((kind & SQUARE) == SQUARE)
					return large ? MANHUNT_SQUARE : MANHUNT_SMALL_SQUARE;
				return large ? MANHUNT_DOT : MANHUNT_SMALL_DOT;
			}

			static u32 Above(int floor) { return floor == 1 ? MANHUNT_ABOVE : MANHUNT_BELOW; }

			bool Hides(u32 who) const
			{
				const u32 does = m.Object(who + DOES);
				u32 entry = does ? m.Object(does + DOES_LIST) : 0;
				for (u32 i = 0; entry && i < MOST_DOES; i++, entry = m.Object(entry + DOES_NEXT))
				{
					if (m.Read(entry) == HIDING)
						return m.Read(entry + HIDING_NOW) == HIDES;
				}
				return false;
			}

			void AddHunter(u32 who, const Spot& s)
			{
				const int floor = Floor(s);
				if (!(m.Read<float>(who + HEALTH) > 0))
				{
					if (!floor)
						Put(s, MANHUNT_SMALL_DOT, 13, 255);
					return;
				}
				const u32 mood = m.Read(who + MOOD), orders = m.Read(who + ORDERS);
				if (mood >= UNKNOWN_MOOD || orders & NEVER_SHOWN || m.Read(who + STATE) & AWAY)
					return;
				constexpr u32 MOODS[] = {8, 9, 10, 12};
				u32 colour = orders & SPECIAL ? 17 : m.Read(who + SPECIAL_2) & 1 ? 14 : m.Read<u8>(who + SPECIAL_3) ? 15 : MOODS[mood];
				u32 light = std::min<u32>(m.Read<u8>(who + KNOWN), 100) * 255 / 100;
				if (m.Read(globals + AIMED_AT) == who && !m.Read<u8>(globals + NO_AIM) && m.Read(who + CAN_BE_AIMED_AT))
				{
					colour = 18;
					light = 255;
				}
				if (Hides(who))
					return;
				// The game draws the ones above and below fainter than those on his floor.
				Put(s, floor ? Above(floor) : MANHUNT_ARROW, colour, floor == 1 ? std::min(light, 160u) : floor == 2 ? light / 2 : light);
			}

			void AddGoal(u32 goal, u32 colour)
			{
				const u32 kind = m.Read(goal + KIND);
				const u32 carrier = kind == GOAL_IS_CARRIED ? m.Object(goal + CARRIER) : 0;
				Spot s;
				if (!Find(carrier ? carrier : goal, s) || Distance(s) > GOAL_REACH)
					return;
				if ((kind & 7) == 7)
				{
					// Somebody who has died is no goal any more.
					if (m.Read<float>(goal + HEALTH) > 0)
						Put(s, Floor(s) ? Above(Floor(s)) : MANHUNT_ARROW, colour, 255);
					return;
				}
				Put(s, Distance(s) < REACH && Floor(s) ? Above(Floor(s)) : Mark(kind, true), colour, 255);
			}

			const Memory& m;
			const u32 globals;
			Frame& f;
			const Spot player;
			const float up_x, up_z;
		};

		/// Circles for what can be heard, on the screen like the radar's own rectangle.
		constexpr u32 NOISES = 0x4c0da8, MOST_NOISES = 16, NOISE_PLACES = NOISES + 0x40, NOISE_SIZES = NOISES + 0x140, NOISE_LIGHTS = NOISES + 0x1c0;
		constexpr u32 RADAR_PLACE = 0x4bfb98, RADAR_SIZE = 0x4bfba0;
		constexpr u32 OWN_NOISE = 0x6bc46c, OWN_LIGHT = 0x6bc484;

		void ReadNoises(const Memory& m, u32 globals, Frame& f)
		{
			const float w = m.Read<float>(globals + RADAR_SIZE), h = m.Read<float>(globals + RADAR_SIZE + 4);
			const auto put = [&](float right, float down, float radius, u32 light) {
				if (std::abs(right) < 3 && std::abs(down) < 3 && radius > 0 && radius < 100)
					PutMark(f, right, down, MANHUNT_NOISE, 0, std::min(light, 255u), std::lround(radius * 10));
			};
			for (u32 i = 0; i < MOST_NOISES && w > 0 && h > 0; i++)
			{
				if (m.Read(globals + NOISES + i * 4))
				{
					put((m.Read<float>(globals + NOISE_PLACES + i * 8) - m.Read<float>(globals + RADAR_PLACE)) / w * 2 - 1,
						(m.Read<float>(globals + NOISE_PLACES + i * 8 + 4) - m.Read<float>(globals + RADAR_PLACE + 4)) / h * 2 - 1, m.Read<float>(globals + NOISE_SIZES + i * 4),
						m.Read(globals + NOISE_LIGHTS + i * 4));
				}
			}
			put(0, 0, m.Read<float>(globals + OWN_NOISE), m.Read(globals + OWN_LIGHT));
		}

		// ---- The weapon ----

		/// He has four places for weapons. What is in the hand has a number, and the pictures go by it.
		constexpr u32 IN_HAND = 0x6bac70, SLOTS = 4, SLOT_PICTURES = 0x6bac98, CARRIES = 0x224, CARRIED = 4;
		constexpr u32 WEAPON_KIND = 0x220, NOTHING = 0x10, ROUNDS = 0x274, FIRES = 3, LOADED = 0x68, SPARE = 0x70, MOST_ROUNDS = 9999;

		// ---- The pictures ----

		/// The game's description of a picture, whose name is in it.
		constexpr u32 PICTURE_NAME = 8, PICTURE_WIDTH = 0x48, PICTURE_HEIGHT = 0x4c, PICTURE_DEPTH = 0x50, PICTURE_SHUFFLED = 0x5d, PICTURE_PIXELS = 0x60,
					  PICTURE_COLOURS = 0x64, MOST_SIDE = 256;

		bool Describe(const Memory& m, u32 picture, Texture& texture)
		{
			const u32 width = m.Read(picture + PICTURE_WIDTH), height = m.Read(picture + PICTURE_HEIGHT);
			const u32 depth = m.Read(picture + PICTURE_DEPTH), pixels = m.Object(picture + PICTURE_PIXELS), palette = m.Object(picture + PICTURE_COLOURS);
			if (!picture || !pixels || !palette || width < 16 || height < 16 || width > MOST_SIDE || height > MOST_SIDE || width & (width - 1) ||
				height & (height - 1) || (depth != 4 && depth != 8))
				return false;
			texture.width = width;
			texture.height = height;
			texture.depth = depth;
			texture.layout = m.Read<u8>(picture + PICTURE_SHUFFLED) ? Layout::Upload : Layout::Linear;
			texture.pixels = pixels;
			texture.palette = palette;
			return true;
		}

		/// A picture that has a fixed pointer. It has to be the one of that name.
		bool FindNamed(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			const u32 picture = m.Object(texture.pixels.address);
			return picture && m.Text(picture + PICTURE_NAME, texture.name) && Describe(m, picture, texture);
		}

		u32 WeaponPicture(const Memory& m, u32 globals)
		{
			const u32 hand = m.Read(globals + IN_HAND);
			return hand > 0 && hand <= SLOTS ? m.Object(globals + SLOT_PICTURES + (hand - 1) * 4) : 0;
		}

		template <const Program& p>
		bool FindWeapon(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			return Describe(m, WeaponPicture(m, p.globals), texture);
		}

		template <const Program& p>
		constexpr Texture MANHUNT_TEXTURES[] = {
			{"weapon", 64, 64, 4, Layout::Upload, 0, 0, 0, 0, 0, FindWeapon<p>},
			{"radar", 128, 128, 4, Layout::Upload, p.globals + 0x4bf37c, 0, 0, 0, 0, FindNamed},
			{"mappos", 16, 16, 8, Layout::Upload, p.globals + 0x4bf25c, 0, 0, 0, 0, FindNamed},
			{"mapsquare", 16, 16, 4, Layout::Linear, p.globals + 0x4bf260, 0, 0, 0, 0, FindNamed},
			{"mapdir", 16, 16, 4, Layout::Linear, p.globals + 0x4bf264, 0, 0, 0, 0, FindNamed},
			{"mapenv", 16, 16, 4, Layout::Linear, p.globals + 0x4bf268, 0, 0, 0, 0, FindNamed},
			{"maptri", 16, 16, 4, Layout::Linear, p.globals + 0x4bf26c, 0, 0, 0, 0, FindNamed},
			{"mapnoise", 64, 64, 4, Layout::Upload, p.globals + 0x4bf270, 0, 0, 0, 0, FindNamed},
			{"mapcopter", 32, 32, 4, Layout::Linear, p.globals + 0x4bf278, 0, 0, 0, 0, FindNamed},
			{"font2", 256, 256, 8, Layout::Upload, p.globals + 0x4bf2b8, 0, 0, 0, 0, FindNamed},
		};

		void ReadWeapon(const Memory& m, u32 globals, u32 self, Frame& f)
		{
			Manhunt2Frame panel{f};
			const u32 hand = m.Read(globals + IN_HAND), carries = m.Object(self + CARRIES), list = carries ? m.Object(carries + CARRIED) : 0;
			const u32 item = list && hand < SLOTS + 1 ? m.Object(list + hand * 4) : 0, unit = item ? m.Object(item + UNIT) : 0;
			const u32 picture = WeaponPicture(m, globals);
			Texture texture = {"weapon", 64, 64, 4, Layout::Upload, 0, 0};
			if (!unit || m.Read(unit + WEAPON_KIND) == NOTHING || !Describe(m, picture, texture))
				return;
			panel.scene() = s32(Checksum(m.bytes.subspan(picture + PICTURE_NAME, 16)) | 1);
			panel.slot() = hand;
			const u32 rounds = m.Object(item + ROUNDS), type = rounds ? m.Object(rounds) : 0;
			panel.hasRounds() = type && m.Read(type) == FIRES;
			if (panel.hasRounds())
			{
				panel.loaded() = std::min(m.Read(rounds + LOADED), MOST_ROUNDS);
				panel.spare() = std::min(m.Read(rounds + SPARE), MOST_ROUNDS);
			}
		}

		// ---- One reading ----

		/// Why the bar has other colours: he is hunted, or he is in the dark.
		constexpr u32 IS_HUNTED = 0x48a328, IS_HIDDEN = 0x66cc10;

		template <const Program& p>
		bool ReadManhunt(const Memory& m, Frame& f)
		{
			const u32 self = m.Object(p.globals + PLAYER), unit = self ? m.Object(self + UNIT) : 0;
			const u32 body = self ? m.Object(self + BODY) : 0, matrix = body ? m.Object(body) : 0;
			const u32 camera = m.Object(p.globals + CAMERA), camera_matrix = camera ? m.Object(camera + CAMERA_BODY) : 0;
			const u32 most = unit ? m.Read(unit + MOST_HEALTH) : 0;
			const float health = self ? m.Read<float>(self + HEALTH) : 0;
			Spot player, eye;
			if (!matrix || !camera_matrix || !most || most > 9999 || !(health >= 0) || m.Read(p.globals + PAUSED) || m.Read<s32>(p.globals + NO_DISPLAY) > 0 ||
				!ReadSpot(m, matrix, player) || !ReadSpot(m, camera_matrix, eye))
				return false;
			// A film turns off the display as a whole, leaving the individual parts enabled.
			if (p.display && !m.Read<u8>(p.display + 0x61))
				return false;
			const Display parts = p.Parts(m);
			const bool bar = Shows(m, parts.health), radar = Shows(m, parts.radar), weapon = Shows(m, parts.weapon);
			const float ahead = std::hypot(eye.look_x, eye.look_z);
			if ((!bar && !radar && !weapon) || !(ahead > 0.0001f))
				return false;
			Manhunt2Frame panel{f};
			panel.showsBar() = bar;
			panel.showsRadar() = radar;
			panel.health() = std::clamp<s32>(std::lround(health * 1000 / float(most)), health > 0 ? 1 : 0, 1000);
			panel.look() = m.Read(p.globals + IS_HUNTED) || m.Read<u8>(p.globals + FLIES_ALARMED) ? 1 : m.Read(p.globals + IS_HIDDEN) ? 2 : 0;
			if (radar)
			{
				ReadNoises(m, p.globals, f);
				RadarReader(m, p.globals, f, player, eye.look_x / ahead, eye.look_z / ahead).Read(self);
			}
			if (weapon && !m.Read<u8>(p.globals + CHOOSES_WEAPON))
				ReadWeapon(m, p.globals, self, f);
			return true;
		}

		template <const Program& p>
		constexpr Panel MANHUNT = {
			.read = ReadManhunt<p>,
			.memory = MANHUNT_TEXTURES<p>,
			.switches = ManhuntSwitches<p>,
		};
	} // namespace

	constexpr Panel Manhunt2Panel = MANHUNT<US>;
	constexpr Panel Manhunt2EuropePanel = MANHUNT<EUROPE>;
} // namespace GamePanels
