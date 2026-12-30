// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Dragon Ball Z: Budokai 3

#include "GamePanels/BudokaiFrame.h"
#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		constexpr u32 HUD = 0x58abe0;
		constexpr u32 SHEET = HUD + 0xe84;
		constexpr u32 PORTRAIT = 0x58c040;
		constexpr u32 SIDE = 0x58c180;

		bool ShowingGauges(const Memory& m)
		{
			const u32 battle = m.Object(0x470570);
			const u32 task = m.Object(HUD + 0xee8);
			if (!battle || m.Read(0x46fdfc) != HUD || !task || m.Read(task + 0x1c) != 0x21b810 ||
				m.Read<u8>(battle + 0x8975) == 1 || m.Read(battle + 0x88d8) != 2)
				return false;

			// Both masks must enable the display and the fighters' bars.
			const u32 order = m.Read<u16>(HUD + 0xca0);
			return (m.Read(0x470680) & m.Read(0x470684) & 0x80000001) == 0x80000001 &&
				   (order == 0x100 || order == 1);
		}

		bool ReadBudokai(const Memory& m, Frame& f)
		{
			BudokaiFrame panel{f};
			if (!ShowingGauges(m))
				return false;

			for (u32 side = 0; side < 2; side++)
			{
				const u32 player = HUD + 0x650 + m.Read<u8>(HUD + 0xca0 + side) * 0x190;
				const u32 flags = m.Read(player + 0x110);
				if ((flags & 0x11c000) || m.Read(player + 0xe8))
					return false;

				// During recovery the displayed health rises towards the fighter's health. Damage is
				// a separate red trail which can end just below zero after its last subtraction.
				const u32 health = m.Read(player + 0x114), full = m.Read(player + 4);
				const s32 damage = m.Read<s32>(player + 0x118);
				const u32 ki = m.Read(player + 0x10), threshold = m.Read(player + 0x14);
				if (!full || full > 7000 || health > full || damage > 7000 || ki > 7000 || threshold > 7000)
					return false;
				(side ? panel.foeHealth() : panel.health()) = health;
				(side ? panel.foeCapacity() : panel.capacity()) = full;
				panel.damage(side) = damage > 0 ? damage : 0;
				panel.ki(side) = ki;
				panel.threshold(side) = threshold / 1000;

				// The status icon changes colour and opacity during the transition between states.
				const u32 icon = m.Object(SIDE + 0x64 * side + 0x4c);
				if (!icon || !m.Object(SHEET) || m.Read(icon + 0x10) != m.Read(SHEET) || m.Read<u16>(icon + 0x18) != 22)
					return false;
				if (m.Read(icon + 4) & 1)
				{
					constexpr u32 SHIFTS[] = {16, 8, 0, 24};
					u32 colour = 0;
					for (u32 i = 0; i < 4; i++)
					{
						const float channel = m.Read<float>(icon + 0x50 + 4 * i);
						if (!(channel >= 0 && channel <= 1))
							return false;
						colour |= static_cast<u32>(channel * 255 + 0.5f) << SHIFTS[i];
					}
					panel.statusColour(side) = static_cast<s32>(colour);
				}
				const u32 end = m.Object(SIDE + 0x64 * side + 8);
				if (end && (m.Read(end + 4) & 1))
					panel.medal(side) = m.Read<u16>(end + 0x18);
				const u32 portrait = m.Read<u8>(PORTRAIT + side * 0x60);
				panel.scene() |= (m.Read<u8>(player) | (portrait << 8)) << (side * 16);
			}
			return true;
		}

		std::vector<Switch> BudokaiSwitches(const Memory& m)
		{
			Frame frame{};
			const u32 items = ReadBudokai(m, frame) ? Bit(Item::Health) | Bit(Item::Energy) : Bit(Item::Other);
			// Keep the clock and the low-ki warning. The frames, portraits and
			// status icons belong with the two gauges.
			const Switch words[] = {
				{items, 0x23d6ec, ~0u, 0x10000018, 0x10200018},
				{items, 0x23d7e4, ~0u, 0x1000001d, 0x10400004},
				{items, 0x23d8a0, ~0u, 0x1000000e, 0x10400009},
				{items, 0x23c914, ~0u, 0x10000102, 0x10400022},
				{items, 0x23d8ec, ~0u, 0, 0x0c08b1ac},
			};
			return FixedSwitches(m, words);
		}

		// Each fighter has a bank of portraits. The game selects the current form by screen position.
		template <u32 side>
		bool Portrait(Bytes bytes, Texture& texture)
		{
			const Memory m{bytes};
			if (!ShowingGauges(m))
				return false;
			const u32 bank = m.Object(HUD + 0xe8c + 4 * m.Read<u8>(HUD + 0xca0 + side));
			const u32 number = m.Read(PORTRAIT + side * 0x60);
			if (!bank || m.Read(bank) != 0x544d4121 || m.Read(bank + 0x14) != 0x20 ||
				number >= m.Read(bank + 0x10) || number > 255)
				return false;
			const u32 offset = m.Read(bank + 0x20 + number * 4);
			if (u64(bank) + offset + 0x30 > bytes.size())
				return false;
			const u32 entry = bank + offset;
			if (m.Read(entry) != number || m.Read(entry + 8) != 0x13 || m.Read(entry + 0x10) != 0x500080 ||
				m.Read(entry + 0x18) != 0x2800 || m.Read(entry + 0x28) != 0x400)
				return false;
			const u32 pixels = m.Read(entry + 0x14);
			if (pixels < offset + 0x30 || u64(bank) + pixels + 0x2c40 > bytes.size() ||
				m.Read(entry + 0x24) != pixels + 0x2820)
				return false;
			texture.pixels = bank + pixels + 0x20;
			texture.palette = bank + pixels + 0x2840;
			return true;
		}

		constexpr Texture TEXTURES[] = {
			{"left", 128, 80, 8, Layout::Linear, 0, 0, 0, 0, 0, Portrait<0>},
			{"right", 128, 80, 8, Layout::Linear, 0, 0, 0, 0, 0, Portrait<1>},
			{"frame", 248, 48, 8, Layout::Linear, {SHEET, 0x730}, {SHEET, 0x35d0}, 0x48701cdc, 0x2030f0dc},
			{"digits", 120, 48, 4, Layout::Linear, {SHEET, 0xb030}, {SHEET, 0xbb90}, 0xebfc846b, 0x10ad7bda},
			{"life", 8, 8, 4, Layout::Linear, {SHEET, 0x91f0}, {SHEET, 0x9230}, 0xc9ea3efd, 0xd410133b},
			{"status", 32, 24, 4, Layout::Linear, {SHEET, 0xbeb0}, {SHEET, 0xc050}, 0xa84a0c6b, 0x93e4898b},
			{"silver", 48, 56, 4, Layout::Linear, {SHEET, 0x7030}, {SHEET, 0x7590}, 0xd0463ee2, 0xc8f0ed4e},
			{"gold", 48, 72, 4, Layout::Linear, {SHEET, 0x7970}, {SHEET, 0x8050}, 0xa3b46618, 0x33a2d56c},
		};
	} // namespace

	constexpr Panel Budokai3Panel = {.read = ReadBudokai, .memory = TEXTURES, .switches = BudokaiSwitches};
} // namespace GamePanels
