// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Batman Begins, the US disc.

#include "panels/BatmanBegins/Layout.h"
#include "GamePanels/BatmanBeginsFrame.h"
#include "GamePanels/Panel.h"

#include <algorithm>

namespace GamePanels
{
	namespace
	{
		// ---- The game's own display ----

		/// A part of the display: a fixed object with its class, and flags that say why it is not drawn now.
		constexpr u32 FLAGS = 4, CLASS = 0x64;
		constexpr u32 SCREEN = 0x45eff0, EMBLEM = 0x4605d4, GLOW = EMBLEM + 0x80, REPUTATION = 0x4625a4, FEAR = 0x462980, WEAKNESS = 0x462e00,
					  FOE = 0x4636dc, CORNER = 0x4640d0;

		/// The flags with which the game leaves a part out. It has one more, which it never sets for those that the panel draws.
		constexpr u32 GONE = 0x1f, OURS = 0x1000;
		/// Of the corner in menus and films, and in the scenes that the game plays itself. The other is in the pause menu.
		constexpr u32 IN_FILM = 0x2, IN_SCENE = 0x8, PAUSED = 0x20;

		struct Part
		{
			u32 object, type;
			Item item;
		};
		/// The card of an enemy is made of these: the texts, and pieces of its picture. The card itself also draws what is not on
		/// the panel, the sign for a gadget that can be used here, so it stays.
		constexpr u32 PIECE = 0x3c5990, TEXT = 0x3c58a0;
		constexpr u32 NAME_TEXT = 0x4637c8, WEAPON_PIECE = 0x463b14, HEART_TEXT = 0x463c54, HEALTH_BAR = 0x463dcc;
		constexpr Part PARTS[] = {{EMBLEM, 0x3c6f50, Item::Health}, {REPUTATION, 0x3c6b98, Item::HeroPoints},
			{FEAR, 0x3c70a0, Item::Camouflage}, {WEAKNESS, 0x3c7138, Item::Rage},
			{NAME_TEXT, TEXT, Item::Foe}, {0x463914, PIECE, Item::Foe}, {0x4639b4, PIECE, Item::Foe}, {0x463a54, PIECE, Item::Foe},
			{WEAPON_PIECE, PIECE, Item::Foe},
			{HEART_TEXT, TEXT, Item::Foe}, {0x463bb4, PIECE, Item::Foe}, {0x463d28, PIECE, Item::Foe},
			{0x463e34, PIECE, Item::Foe}, {0x463ed4, PIECE, Item::Foe}, {0x463f78, PIECE, Item::Foe}};

		bool HasDisplay(const Memory& m)
		{
			return m.Read(FOE + CLASS) == 0x3c6920 &&
				   std::ranges::all_of(PARTS, [&](const Part& part) { return m.Read(part.object + CLASS) == part.type; });
		}

		std::vector<Switch> BeginsSwitches(const Memory& m)
		{
			std::vector<Switch> switches;
			if (HasDisplay(m))
			{
				for (const Part& part : PARTS)
					switches.push_back({Bit(part.item), part.object + FLAGS, OURS, OURS, 0, true});
			}
			return switches;
		}

		// ---- Values ----

		constexpr u32 HEALTH = EMBLEM + 0x620, HURT = EMBLEM + 0x630, SEGMENTS = 7;
		/// Up to these shares of a segment it is red, and up to the other orange.
		constexpr float RED = 0.334f, ORANGE = 0.667f, ROUNDING = 0.0001f;

		constexpr u32 FOE_HEALTH = FOE + 0x948, NO_BAR = FOE + 0x944, WEAPON = FOE + 0x4a0, HEART_COLOUR = FOE + 0x600;
		constexpr u32 NAME = 0x463830, HEART = 0x463cbc; // pointers to texts of 16 bits a letter
		constexpr u32 WEAPONS[] = {0x6000176, 0x6000177, 0x6000273, 0x6000274, 0x6000342, 0x600036a};

		constexpr u32 SHARE = 0x300, FEAR_COLOUR = FEAR + 0x1a0;
		/// The game takes the reputation from the player himself, in hundredths.
		constexpr u32 LEVEL = 0x408504, PLAYER = 0x14c, POINTS = 0x528;

		/// In thousandths. A value that is not a number is nothing.
		s32 Share(float share)
		{
			return share > 0 ? s32(std::min(share, 1.0f) * 1000 + 0.5f) : 0;
		}

		void ReadEmblem(const Memory& m, BatmanBeginsFrame panel)
		{
			const float health = m.Read<float>(HEALTH);
			const float lit = health > 0 ? std::min(health, 1.0f) * SEGMENTS : 0;
			const s32 full = s32(lit);
			const float rest = lit - full;
			panel.health() = full;
			panel.part() = rest <= ROUNDING ? 0 : rest < RED ? 1 : rest <= ORANGE ? 2 : 3;
			panel.hurt() = m.Read(GLOW + FLAGS) & GONE ? 0 : Share(m.Read<float>(HURT));
		}

		void ReadFoe(const Memory& m, BatmanBeginsFrame panel)
		{
			const u32 name = m.Object(NAME), heart = m.Object(HEART);
			if (m.Read(FOE + FLAGS) & GONE || !name || !heart)
				return;
			// A door or a box has the same card with nothing but its name. The rest is still that of the last enemy then.
			const auto shown = [&](u32 part) { return !(m.Read(part + FLAGS) & GONE); };
			panel.foe() = 1;
			if (shown(WEAPON_PIECE))
				panel.weapon() = s32(std::ranges::find(WEAPONS, m.Read(WEAPON)) - WEAPONS + 1) % s32(std::size(WEAPONS) + 1);
			if (!shown(HEART_TEXT))
				panel.heart() = -1;
			for (u32 i = 0; i < 3 && shown(HEART_TEXT); i++)
			{
				const u16 digit = m.Read<u16>(heart + i * 2);
				if (digit < '0' || digit > '9')
					break;
				panel.heart() = panel.heart() * 10 + digit - '0';
			}
			// Red is the lowest byte.
			const u32 colour = m.Read(HEART_COLOUR);
			panel.heartColour() = s32(0xff000000 | (colour & 0xff) << 16 | (colour & 0xff00) | (colour >> 16 & 0xff));
			panel.foeHealth() = m.Read<u8>(NO_BAR) || !shown(HEALTH_BAR) ? -1 : Share(m.Read<float>(FOE_HEALTH));
			for (u32 i = 0; i < BEGINS_NAME_SIZE * 4 - 1; i++)
			{
				const u16 letter = m.Read<u16>(name + i * 2);
				if (!letter || letter > 0xff)
					break;
				panel.foeName()[i / 4] |= s32(u32(letter) << i % 4 * 8);
			}
		}

		// ---- One reading ----

		bool ReadBegins(const Memory& m, Frame& f)
		{
			if (!HasDisplay(m) || m.Read(CORNER + FLAGS) & (IN_FILM | IN_SCENE) || m.Read(SCREEN + FLAGS) & PAUSED)
				return false;
			const u32 level = m.Object(LEVEL), player = level ? m.Object(level + PLAYER) : 0;
			if (!player)
				return false;
			BatmanBeginsFrame panel{f};
			ReadEmblem(m, panel);
			ReadFoe(m, panel);
			panel.reputation() = Share(m.Read<float>(player + POINTS) / 100);
			panel.fear() = m.Read(FEAR + FLAGS) & GONE ? -1 : Share(m.Read<float>(FEAR + SHARE));
			// Three strips lie below each other in the picture: red, orange and yellow.
			const float strip = m.Read<float>(FEAR_COLOUR);
			panel.fearColour() = strip < 0.45f ? 0 : strip < 0.7f ? 1 : 2;
			panel.weakness() = m.Read(WEAKNESS + FLAGS) & GONE ? -1 : Share(m.Read<float>(WEAKNESS + SHARE));
			return true;
		}

		// ---- The pictures ----

		/// The game has a fixed list of its textures. An entry has a pointer to the texture, which starts with its size and has the
		/// distances to its palette and its pixels.
		constexpr u32 PALETTE_AT = 0x2c, PIXELS_AT = 0x30;

		/// The place of the texture starts out as that of the pointer.
		bool FindListed(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			const u32 file = m.Object(texture.pixels.address);
			if (!file || m.Read<u16>(file) != texture.width || m.Read<u16>(file + 2) != texture.height)
				return false;
			texture.pixels = file + PIXELS_AT + m.Read(file + PIXELS_AT);
			texture.palette = file + PALETTE_AT + m.Read(file + PALETTE_AT);
			return true;
		}

		constexpr Texture BEGINS_TEXTURES[] = {
			{"emblem", 128, 64, 8, Layout::Upload32, 0x4961e4, 0, 0xf1368c5b, 0, 0, FindListed},
			{"glow", 128, 64, 4, Layout::Upload, 0x496ff4, 0, 0x98a2e38b, 0, 0, FindListed},
			{"segments", 128, 128, 8, Layout::Upload32, 0x496784, 0, 0xa65df16c, 0, 0, FindListed},
			{"card", 128, 128, 8, Layout::Upload32, 0x496964, 0, 0xf18f2a49, 0, 0, FindListed},
			{"bars", 128, 64, 8, Layout::Upload32, 0x4970e4, 0, 0xc7136a95, 0, 0, FindListed},
			{"weapon1", 32, 32, 4, Layout::Upload, 0x4850b4, 0, 0xf215d808, 0, 0, FindListed},
			{"weapon2", 32, 32, 4, Layout::Upload, 0x4851a4, 0, 0x1e307c01, 0, 0, FindListed},
			{"weapon3", 32, 32, 4, Layout::Upload, 0x485384, 0, 0x7ba94dec, 0, 0, FindListed},
			{"weapon4", 32, 32, 4, Layout::Upload, 0x485474, 0, 0x2e018760, 0, 0, FindListed},
			{"weapon5", 32, 32, 4, Layout::Upload, 0x485b04, 0, 0xa98d8bd4, 0, 0, FindListed},
			{"weapon6", 32, 32, 4, Layout::Upload, 0x485bf4, 0, 0x8782af3c, 0, 0, FindListed},
		};
	} // namespace

	constexpr Panel BatmanBeginsPanel = {
		.read = ReadBegins,
		.memory = BEGINS_TEXTURES,
		.switches = BeginsSwitches,
	};
} // namespace GamePanels
