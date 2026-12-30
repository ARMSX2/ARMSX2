// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/ManhuntFrame.h"
#include "GamePanels/Panel.h"

#include "Radar.h"

#include <cmath>
#include <cstdio>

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
		// them with the camera. The visibility test applies to the entire radar.
		bool ReadRadar(const Memory& m, u32 shift, u32 player, ManhuntFrame& data)
		{
			const u32 level = m.Read(LEVEL - shift);
			if (level >= 21 || (m.Read(0x548ca4 - shift) == 1 && m.Read(0x5e1f00 - shift) == 1) ||
				m.Read(0x54ab98 - shift) != 1 || m.Read(0x54ab9c - shift) || m.Read(0x54cdc0 - shift))
				return false;
			const u32 camera = m.Object(CAMERA - shift), eye = camera ? m.Object(camera + 4) : 0;
			const u32 body = Matrix(m, player);
			if (!eye || !body)
				return false;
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
				return false;
			data.setRadar(true);
			const float radius = m.Read<float>(0x5ae334 - shift);
			const float noise = m.Read<float>(0x5ae330 - shift);
			const float limit = m.Read<float>(0x548ca0 - shift);
			const u32 pulse = m.Read(0x5ae34c - shift);
			bool complete = radius >= 0 && radius <= noise && noise <= limit && pulse <= 128;
			if (complete)
			{
				data.setSound(noise > 0);
				data.setNoise(std::lround(1000 * radius / limit));
				data.setPulse(pulse);
			}
			const u32 action = m.Read(player + 0x3b4);
			const u32 victim = (action == 0x10 || action == 0x11) ? m.Object(player + 0x754) : 0;
			u32 count = 0;
			for (u32 i = 0; i < ManhuntFrame::GOALS; i++)
			{
				const u32 entry = RADAR_GOALS - shift + i * 4;
				if (!m.Read(entry))
					continue;
				const u32 goal = m.Object(entry);
				const u32 colour = m.Read(COLOURS - shift + i * 4);
				if (!goal || goal == victim || colour != 6)
					complete = false;
				if (!goal || goal == victim || colour > 7)
					continue;
				const u32 definition = m.Object(goal + DEFINITION), target = Matrix(m, goal);
				// The game clears a marked character when they die. Leave out
				// characters altogether until their arrow can be shown too.
				if (!definition || !target || (m.Read(definition + 4) & 7) == 7)
				{
					complete = false;
					continue;
				}
				const float dx = (m.Read<float>(target + 0x80) - x) * sx;
				const float dz = (m.Read<float>(target + 0x88) - z) * sz;
				const float dy = m.Read<float>(target + 0x44) - y;
				const float distance = std::hypot(dx, dz);
				if (!(distance <= 1000 && std::isfinite(dy)))
				{
					complete = false;
					continue;
				}
				const bool edge = distance >= range - 0.011f;
				if (!edge && std::abs(dy) > 3)
					complete = false;
				const float scale = 10000 / (length * (edge ? distance : range));
				data.setRight(count, std::lround((dz * cx - dx * cz) * scale));
				data.setDown(count, std::lround(-(dx * cx + dz * cz) * scale));
				data.setColour(count, colour);
				data.setFloor(count, edge ? 0 : dy > 3 ? 1 : dy < -3 ? -1 : 0);
				count++;
			}
			data.setGoals(count);
			return ReadContacts(m, data, shift, victim, x, y, z, sx, sz, range, cx / length, cz / length) && complete;
		}

		// Sorted, eight-byte keys and pointers to localized UTF-16 text. Strings
		// need only be halfword aligned. Both frame fields hold 32 Latin-1 bytes.
		void Caption(const Memory& m, u32 shift, const char* key, s32* out)
		{
			const u32 table = m.Object(0x59d500 - shift);
			u32 first = 0, end = m.Read(0x59d504 - shift);
			if (!table || end > 4096 || table + 12 * end > m.bytes.size())
				return;
			while (first < end)
			{
				const u32 mid = (first + end) / 2, entry = table + 12 * mid;
				const int order = std::strncmp(key, reinterpret_cast<const char*>(&m.bytes[entry + 4]), 8);
				if (order < 0)
					end = mid;
				else if (order > 0)
					first = mid + 1;
				else
				{
					const u32 at = m.Read(entry);
					if (at < 0x100000 || at > MEMORY_SIZE - 66 || (at & 1))
						return;
					u8 text[32]{};
					for (u32 i = 0; i <= sizeof(text); i++)
					{
						const u16 c = m.Read<u16>(at + i * 2);
						if (!c)
						{
							std::memcpy(out, text, i);
							return;
						}
						if (c < 32 || (c >= 127 && c < 160) || c > 255 || i == sizeof(text))
							return;
						text[i] = static_cast<u8>(c);
					}
					return;
				}
			}
		}

		u32 Selected(const Memory& m, u32 shift)
		{
			const u32 slot = m.Read(HAND - shift);
			return slot >= 1 && slot <= 4 ? slot : 0;
		}

		void WeaponName(const Memory& m, u32 shift, ManhuntFrame data)
		{
			const u32 id = data.weapon();
			// The inventory name keys are in a different order from the IDs.
			constexpr u8 items[] = {
				0x10, 0x3a, 0x5a, 0x5f, 0x13, 0x5e, 0x5c, 0x12, 0x1a, 0x21, 0x1c, 0x61,
				0x1e, 0x1f, 0x20, 0x1b, 0x18, 0x23, 0x22, 0x26, 0x58, 0x38, 0x5b, 0x16,
				0x59, 0x27, 0x28, 0x2e, 0x2b, 0x32, 0x2c, 0x2d, 0x31, 0x2f, 0x30, 0x5d};
			for (u32 i = 0; i < sizeof(items); i++)
			{
				if (items[i] == id || (id == 0x60 && items[i] == 0x5c))
				{
					const u32 key = 0x5484f0 - shift + i * 8;
					Caption(m, shift, reinterpret_cast<const char*>(&m.bytes[key]), data.weaponName());
					break;
				}
			}
		}

		bool ReadWeapon(const Memory& m, u32 shift, u32 player, ManhuntFrame& data)
		{
			const u32 slot = Selected(m, shift);
			if (!slot || m.Read(0x548cb8 - shift) != 1 || m.Read(0x54cdd0 - shift) || m.Read(0x5ae6bc - shift))
				return false;
			const u32 inventory = m.Object(player + 0x138), list = inventory ? m.Object(inventory + 8) : 0;
			const u32 item = list ? m.Object(list + slot * 4) : 0;
			const u32 definition = item ? m.Object(item + DEFINITION) : 0;
			if (!definition || m.Read(definition + 4) != 0x3001)
				return false;
			const u32 id = m.Read(definition + 0x164);
			if (!id || id > 255 || id != m.Read(WEAPON_IDS - shift + (slot - 1) * 4))
				return false;
			data.setWeapon(id);
			data.setSlot(slot);
			const u32 rounds = m.Object(item + 0x194), type = rounds ? m.Object(rounds + 4) : 0;
			if (!type || id == 0x6c)
				return false;
			// Both copies of the HUD slot must agree before we take it over.
			const bool stable = slot == m.Read(0x54abac - shift) && item == m.Object(0x54abb8 - shift + (slot - 1) * 4) &&
				item == m.Object(0x54abc8 - shift + (slot - 1) * 4) && !m.Read(0x5ae6d8 - shift);
			if (m.Read(type + 4) != 3)
				return stable && m.Read(type + 4) <= 2;
			const u32 loaded = m.Read(rounds + 0xa0), spare = m.Read(rounds + 0x98);
			if (loaded > 9999 || spare > 9999)
				return false;
			data.setFirearm(true);
			data.setLoaded(loaded);
			data.setSpare(spare);
			return stable;
		}

		template <u32 shift>
		u32 ReadStatus(const Memory& m, ManhuntFrame data)
		{
			const u32 player = m.Object(PLAYER - shift), definition = player ? m.Object(player + DEFINITION) : 0;
			if (!definition || m.Read(definition + 4) != 0x20f || m.Read(0x54cb70 - shift) != 1 ||
				m.Read(0x550fc4 - shift) != 2 || !m.Read(0x54cdb4 - shift) || !m.Read(0x54cdb8 - shift) ||
				m.Read(0x54cdc4 - shift) || m.Read(0x54cdc8 - shift))
				return 0;
			const float hp = m.Read<float>(player + HEALTH), stamina = m.Read<float>(0x550fac - shift);
			const u32 cap = m.Read(definition + MAX_HEALTH);
			if (!cap || cap > 9999 || !(hp > 0 && hp <= cap && stamina >= 0 && stamina <= 1))
				return 0;

			data.setHurt(m.Read(0x54cd68 - shift) != 0);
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
						data.setShadow(m.Read(0x54cdb0 - shift) != 0 && !m.Read(0x5ad334 - shift));
						const u32 button = m.Object(TRIANGLE - shift);
						data.setTriangle(button && m.Object(button) && m.Object(button) == m.Object(PROMPT - shift));
						break;
					}
				}
			}
			return player;
		}

		template <u32 shift>
		bool ReadManhunt(const Memory& m, Frame& f)
		{
			ManhuntFrame data{f};
			const u32 player = ReadStatus<shift>(m, data);
			if (!player)
				return false;
			const u32 level = m.Read(LEVEL - shift);
			if (level && level <= 24)
			{
				char key[8];
				std::snprintf(key, sizeof(key), "LVL_%u", level);
				Caption(m, shift, key, data.title());
				data.setLevel(level);
			}
			ReadRadar(m, shift, player, data);
			ReadWeapon(m, shift, player, data);
			if (data.weapon())
				WeaponName(m, shift, data);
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
			Icon("manhunt", 0x551380 - shift, 256, 256),
			Icon("noise", 0x5512c4 - shift, 64, 64),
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

		// The health loop also draws other characters. Skip the background
		// and fill only at index zero, after the player's updates. Move the
		// address load into the preceding delay slot for the remaining bars.
		template <u32 shift>
		std::vector<Switch> HudSwitches(const Memory& m)
		{
			if (m.Read(0x112b0c) != 0x1040000f || m.Read(0x112f78) != (shift ? 0x0c046f54u : 0x0c046f30u))
				return {};
			Frame frame{};
			ManhuntFrame data{frame};
			const u32 player = ReadStatus<shift>(m, data);
			const u32 keep = player ? 0 : Bit(Item::Other);
			const bool selected = player && ReadWeapon(m, shift, player, data);
			const u32 weapon = Bit(Item::Weapon) | (selected ? 0 : Bit(Item::Other));
			const u32 ammo = weapon | (data.firearm() ? Bit(Item::Ammunition) : Bit(Item::Other));
			constexpr u32 delta = shift ? 0x80 : 0;
			// Leave tutorial flashes and warning tints in the game.
			const bool stance = data.pose() && (!m.Read(PROMPT - shift) || data.triangle()) &&
				!m.Read(0x54cdd4 - shift) && !m.Read(0x5ad334 - shift);
			const u32 pose = Bit(Item::Camouflage) | (stance ? 0 : Bit(Item::Other));
			constexpr u32 sprite = shift ? 0x0c0472d8u : 0x0c0472b4u;
			const Switch words[] = {
				// The pickup notice and the inventory selector have their own draws.
				{weapon, 0x2e2cc8 + delta, ~0u, 0, sprite},
				{weapon, 0x2e2d3c + delta, ~0u, 0, sprite},
				{ammo, 0x2e2f9c + delta, ~0u, 0, 0x0c0415b4},
				{ammo, 0x2e312c + delta, ~0u, 0, 0x0c0415b4},
				{ammo, 0x2e3208 + delta, ~0u, 0, 0x0c0415b4},
				{ammo, 0x2e32cc + delta, ~0u, 0, 0x0c0415b4},
				{ammo, 0x2e33ac + delta, ~0u, 0, 0x0c0415b4},
				{ammo, 0x2e3514 + delta, ~0u, 0, 0x0c0415b4},
				{pose, 0x11226c, ~0u, 0, sprite},
				{pose, 0x1122c8, ~0u, 0, sprite},
				{Bit(Item::Health) | keep, 0x112b10, ~0u, 0x3c010055, 0},
				{Bit(Item::Health) | keep, 0x112b14, ~0u, 0x12c00027, 0x3c010055},
				{Bit(Item::Health) | keep, 0x112e34, ~0u, 0x12c00054, 0},
				{Bit(Item::Stamina) | keep, 0x112bac, ~0u, 0, sprite},
				{Bit(Item::Stamina) | keep, 0x113088, ~0u, 0, shift ? 0x0c046f54u : 0x0c046f30u},
			};
			auto switches = FixedSwitches(m, words);
			if constexpr (!shift)
			{
				if (!switches.empty() && m.Read(0x2df898) == 0x0c0b81c4 && m.Read(0x2df8a0) == 0x0c0b8450)
				{
					const bool covered = player && OrdinaryRadar(m) && ReadRadar(m, shift, player, data);
					AddRadarSwitches(m, switches, covered);
				}
			}
			return switches;
		}
	} // namespace

	constexpr Panel ManhuntPanel = {.read = ReadManhunt<0x1880>, .memory = IMAGES<0x1880>, .switches = HudSwitches<0x1880>};
	constexpr Panel ManhuntEuropePanel = {.read = ReadManhunt<0>, .memory = IMAGES<0>, .switches = HudSwitches<0>};
} // namespace GamePanels
