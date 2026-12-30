// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/ManhuntFrame.h"
#include "GamePanels/Panel.h"

#include <cmath>

namespace GamePanels
{
	namespace
	{
		// The US program keeps these globals 0x1880 bytes earlier than the European one.
		constexpr u32 PLAYER = 0x54a71c, CAMERA = 0x54a714, LEVEL = 0x54a8e0;
		constexpr u32 DEFINITION = 0x60, BODY = 0x64, HEALTH = 0x10, MAX_HEALTH = 0x88;
		constexpr u32 RADAR_GOALS = 0x5ae550, COLOURS = 0x5ae578, LEVEL_BOUNDS = 0x5adfd4;
		constexpr u32 HAND = 0x5ae704, WEAPON_IDS = 0x5ae71c, WEAPON_ICONS = 0x5ae72c;
		constexpr u32 POSE = 0x54a418, PROMPT = 0x54a41c, POSES = 0x5513d4, TRIANGLE = 0x5513d0;

		u32 Matrix(const Memory& m, u32 actor)
		{
			const u32 body = m.Object(actor + BODY);
			return body ? m.Object(body + 4) : 0;
		}

		// The game first scales both axes into the current level's map, then turns
		// them with the camera. Only the ten script markers are read here.
		void ReadObjectives(const Memory& m, u32 shift, u32 player, ManhuntFrame& data)
		{
			const u32 level = m.Read(LEVEL - shift);
			if (level >= 21 || (m.Read(0x548ca4 - shift) == 1 && m.Read(0x5e1f00 - shift) == 1) ||
				m.Read(0x54ab98 - shift) != 1 || m.Read(0x54ab9c - shift) || m.Read(0x54cdc0 - shift))
				return;
			const u32 camera = m.Object(CAMERA - shift), eye = camera ? m.Object(camera + 4) : 0;
			const u32 body = Matrix(m, player);
			if (!eye || !body)
				return;
			const float x = m.Read<float>(body + 0x40), y = m.Read<float>(body + 0x44), z = m.Read<float>(body + 0x48);
			const float cx = m.Read<float>(eye + 0x70), cz = m.Read<float>(eye + 0x78), length = std::hypot(cx, cz);
			const u32 bounds = LEVEL_BOUNDS - shift + level * 36;
			const auto span = [&](u32 at) {
				return std::abs(m.Read<float>(bounds + at + 8) - m.Read<float>(bounds + at));
			};
			const float sx = span(16) / span(0) / 512, sz = span(20) / span(4) / 512;
			const float range = m.Read<float>(0x548ca0 - shift) * sx;
			if (!(sx > 0 && sx < 1 && sz > 0 && sz < 1 && range > 0.011f && range < 10 &&
					length > 0.001f && length <= 1.01f && std::isfinite(x) && std::isfinite(y) && std::isfinite(z)))
				return;
			data.setRadar(true);
			const u32 action = m.Read(player + 0x3b4);
			const u32 victim = (action == 0x10 || action == 0x11) ? m.Object(player + 0x754) : 0;
			u32 count = 0;
			for (u32 i = 0; i < ManhuntFrame::GOALS; i++)
			{
				const u32 goal = m.Object(RADAR_GOALS - shift + i * 4);
				const u32 colour = m.Read(COLOURS - shift + i * 4);
				if (!goal || goal == victim || colour > 7)
					continue;
				const u32 definition = m.Object(goal + DEFINITION), target = Matrix(m, goal);
				// The game clears a marked character when they die. Leave out
				// characters altogether until their arrow can be shown too.
				if (!definition || !target || (m.Read(definition + 4) & 7) == 7)
					continue;
				const float dx = (m.Read<float>(target + 0x80) - x) * sx;
				const float dz = (m.Read<float>(target + 0x88) - z) * sz;
				const float dy = m.Read<float>(target + 0x44) - y;
				const float distance = std::hypot(dx, dz);
				if (!(distance <= 1000 && std::isfinite(dy)))
					continue;
				const bool edge = distance >= range - 0.011f;
				const float scale = 10000 / (length * (edge ? distance : range));
				data.setRight(count, std::lround((dz * cx - dx * cz) * scale));
				data.setDown(count, std::lround(-(dx * cx + dz * cz) * scale));
				data.setColour(count, colour);
				data.setFloor(count, edge ? 0 : dy > 3 ? 1 : dy < -3 ? -1 : 0);
				count++;
			}
			data.setGoals(count);
		}

		u32 Selected(const Memory& m, u32 shift)
		{
			const u32 slot = m.Read(HAND - shift);
			return slot >= 1 && slot <= 4 ? slot : 0;
		}

		void ReadWeapon(const Memory& m, u32 shift, u32 player, ManhuntFrame& data)
		{
			const u32 slot = Selected(m, shift);
			if (!slot || m.Read(0x548cb8 - shift) != 1 || m.Read(0x54cdd0 - shift) || m.Read(0x5ae6bc - shift))
				return;
			const u32 inventory = m.Object(player + 0x138), list = inventory ? m.Object(inventory + 8) : 0;
			const u32 item = list ? m.Object(list + slot * 4) : 0;
			const u32 definition = item ? m.Object(item + DEFINITION) : 0;
			if (!definition || m.Read(definition + 4) != 0x3001)
				return;
			const u32 id = m.Read(definition + 0x164);
			if (!id || id > 255 || id != m.Read(WEAPON_IDS - shift + (slot - 1) * 4))
				return;
			data.setWeapon(id);
			const u32 rounds = m.Object(item + 0x194), type = rounds ? m.Object(rounds + 4) : 0;
			if (!type || m.Read(type + 4) != 3 || id == 0x6c)
				return;
			const u32 loaded = m.Read(rounds + 0xa0), spare = m.Read(rounds + 0x98);
			if (loaded > 9999 || spare > 9999)
				return;
			data.setFirearm(true);
			data.setLoaded(loaded);
			data.setSpare(spare);
		}

		template <u32 shift>
		bool ReadManhunt(const Memory& m, Frame& f)
		{
			const u32 player = m.Object(PLAYER - shift), definition = player ? m.Object(player + DEFINITION) : 0;
			if (!definition || m.Read(definition + 4) != 0x20f || m.Read(0x54cb70 - shift) != 1 ||
				m.Read(0x550fc4 - shift) != 2 || !m.Read(0x54cdb4 - shift) || !m.Read(0x54cdb8 - shift) ||
				m.Read(0x54cdc4 - shift) || m.Read(0x54cdc8 - shift))
				return false;
			const float hp = m.Read<float>(player + HEALTH), stamina = m.Read<float>(0x550fac - shift);
			const u32 cap = m.Read(definition + MAX_HEALTH);
			if (!cap || cap > 9999 || !(hp > 0 && hp <= cap && stamina >= 0 && stamina <= 1))
				return false;

			ManhuntFrame data{f};
			data.setHealth(std::lround(static_cast<u32>(hp) * 1000.0f / cap));
			data.setStamina(std::lround(stamina * 1000));
			if (m.Read(0x54cdbc - shift) && !m.Read(0x54cdcc - shift))
			{
				const u32 pose = m.Object(POSE - shift);
				for (u32 i = 0; pose && i < 10; i++)
				{
					const u32 picture = m.Object(POSES - shift + i * 4);
					if (picture && m.Object(picture) == pose)
					{
						data.setPose(i + 1);
						const u32 button = m.Object(TRIANGLE - shift);
						data.setTriangle(button && m.Object(button) && m.Object(button) == m.Object(PROMPT - shift));
						break;
					}
				}
			}
			ReadObjectives(m, shift, player, data);
			ReadWeapon(m, shift, player, data);
			return true;
		}

		bool Raster(const Memory& m, u32 picture, Texture& texture)
		{
			const u32 raster = m.Object(picture);
			if (!raster || m.Read<s32>(raster + 12) != texture.width || m.Read<s32>(raster + 16) != texture.height)
				return false;
			const u32 pixels = m.Object(raster + 4), palette = m.Object(raster + 8), depth = m.Read(raster + 20);
			if (!pixels || !palette || (depth != 4 && depth != 8))
				return false;
			texture.depth = depth;
			texture.pixels = pixels;
			texture.palette = palette;
			return true;
		}

		bool FindNamed(Bytes bytes, Texture& texture)
		{
			const Memory m{bytes};
			const u32 picture = m.Object(texture.pixels.address);
			return picture && m.Text(picture + 16, texture.name) && Raster(m, picture, texture);
		}

		template <u32 shift>
		bool FindWeapon(Bytes bytes, Texture& texture)
		{
			const Memory m{bytes};
			const u32 slot = Selected(m, shift);
			const u32 picture = slot ? m.Object(WEAPON_ICONS - shift + (slot - 1) * 4) : 0;
			return picture && Raster(m, picture, texture);
		}

		// A 64 by 128 pose is sent in two successive 64 by 64 squares.
		template <bool lower>
		bool FindHalf(Bytes bytes, Texture& texture)
		{
			const Memory m{bytes};
			const u32 picture = m.Object(texture.pixels.address);
			texture.height = 128;
			if (!picture || !m.Text(picture + 16, texture.name + (lower ? 5 : 0)) ||
				!Raster(m, picture, texture) || texture.depth != 8)
				return false;
			texture.height = 64;
			if (lower)
				texture.pixels.address += 4096;
			return true;
		}

		constexpr Texture Icon(const char* name, u32 address, int width, int height)
		{
			return {name, width, height, 8, Layout::Upload, address, 0, 0, 0, 0, FindNamed};
		}

		constexpr Texture Half(const char* name, u32 address)
		{
			return {name, 64, 64, 8, Layout::Upload, address, 0, 0, 0, 0, name[0] == 'l' ? FindHalf<true> : FindHalf<false>};
		}

		template <u32 shift>
		constexpr Texture IMAGES[] = {
			{"weapon", 64, 64, 8, Layout::Upload, 0, 0, 0, 0, 0, FindWeapon<shift>},
			Icon("radar", 0x5513fc - shift, 128, 128),
			Icon("mantri", TRIANGLE - shift, 32, 32),
			Half("mansneak", POSES - shift), Half("legs.mansneak", POSES - shift),
			Half("manrun", POSES - shift + 4), Half("legs.manrun", POSES - shift + 4),
			Half("manpickup", POSES - shift + 8), Half("legs.manpickup", POSES - shift + 8),
			Half("mandrop", POSES - shift + 12), Half("legs.mandrop", POSES - shift + 12),
			Half("mansquashst", POSES - shift + 16), Half("legs.mansquashst", POSES - shift + 16),
			Half("mansquashen", POSES - shift + 20), Half("legs.mansquashen", POSES - shift + 20),
			Half("manfollow", POSES - shift + 24), Half("legs.manfollow", POSES - shift + 24),
			Half("manstop", POSES - shift + 28), Half("legs.manstop", POSES - shift + 28),
			Half("manuse", POSES - shift + 32), Half("legs.manuse", POSES - shift + 32),
			Half("mankick", POSES - shift + 36), Half("legs.mankick", POSES - shift + 36),
		};
	} // namespace

	constexpr Panel ManhuntPanel = {.read = ReadManhunt<0x1880>, .memory = IMAGES<0x1880>};
	constexpr Panel ManhuntEuropePanel = {.read = ReadManhunt<0>, .memory = IMAGES<0>};
} // namespace GamePanels
