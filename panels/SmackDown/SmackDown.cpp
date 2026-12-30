// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// WWE SmackDown! Here Comes the Pain

#include "GamePanels/SmackDownFrame.h"
#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		struct Program
		{
			u32 display, actors, enabled, hidden, stopped;
			u32 display_class, actor_class, text_class;
			u32 pause, slots, names, draw;
		};

		constexpr Program US = {0x529300, 0x526ea0, 0x4fb966, 0x527af8, 0x5279d0,
			0x47eff0, 0x47dab0, 0x47bcd0, 0x4780, 0x4894, 0x4540, 0x23c88c};
		constexpr Program EUROPE = {0x529000, 0x526ba0, 0x4fb666, 0x5277f8, 0x5276d0,
			0x47ece0, 0x47d7b0, 0x47b9d0, 0x47c0, 0x48e0, 0x4570, 0x23c50c};

		bool Name(const Memory& m, u32 text, s32* letters)
		{
			for (u32 i = 0; i < 24; i++)
			{
				const u8 c = m.Read<u8>(text + i);
				if (!c)
					return i != 0;
				if (c < ' ' || c > '~')
					return false;
				letters[i / 4] |= c << (8 * (i % 4));
			}
			return !m.Read<u8>(text + 24);
		}

		template <const Program& P>
		bool ReadSmackDown(const Memory& m, Frame& f)
		{
			SmackDownFrame panel{f};
			const u32 display = m.Object(P.display);
			if (!display || display > MEMORY_SIZE - 0x5000 || m.Read(display) != P.display_class ||
				m.Read<u8>(display + 0x84) != 1 || m.Read<u8>(P.enabled) != 1 || m.Read(P.hidden) ||
				m.Read<u8>(P.stopped) == 1 || m.Read(display + P.pause) || m.Read(display + P.pause + 8))
				return false;

			const u32 slots = display + P.slots;
			if (m.Read<u8>(slots - 4) == 1 || m.Read(slots + 0x2e8))
				return false;

			// The game maps the actors to six places on screen. A vacant place can still have a name
			// and a controller, and the referee has an actor but no gauge.
			u32 seen = 0;
			for (u32 i = 0; i < 6; i++)
			{
				const u32 slot = m.Read(slots + 0x404 + i * 4);
				if (slot >= 6 || (seen & (1u << slot)))
					return false;
				seen |= 1u << slot;
				const u32 wrestler = slots + slot * 0x7c;
				const u32 type = m.Read(wrestler + 0x20);
				if (!type || !m.Read(P.actors + 4 * i))
					continue;
				const u32 actor = m.Object(P.actors + 4 * i);
				if (!actor || m.Read(actor) != P.actor_class)
					return false;
				if (!(m.Read<u8>(actor + 0x188) & 1))
					continue;

				// Leave alternate plates, benched wrestlers and partial displays on the game screen.
				if (type > 2 || m.Read(slots + 0x2f0 + slot * 4) || m.Read<u8>(wrestler + 0x4e) != 1 ||
					m.Read(wrestler + 0x50) >= 2 || m.Read<u16>(wrestler + 0x58))
					return false;
				const u32 label = m.Object(display + P.names + slot * 4);
				if (!label || m.Read(label + 0xb0) != P.text_class || m.Object(label + 0x160) != wrestler ||
					!Name(m, wrestler, panel.name(slot)))
					return false;

				const u32 pad = m.Read<u16>(wrestler + 0x5e);
				const u32 ready = m.Read<u16>(wrestler + 0x26), capacity = m.Read<u16>(wrestler + 0x28);
				const u32 charge = m.Read<u16>(wrestler + 0x2a), colour = m.Read<u16>(wrestler + 0x2c);
				if ((type == 1 && pad >= 6) || !capacity || capacity > 5 || ready > capacity || charge > 100 || colour > 4)
					return false;
				panel.pad(slot) = type == 1 ? pad + 1 : 0;
				panel.charge(slot) = charge;
				panel.setReady(slot, ready);
				panel.setCapacity(slot, capacity);
				// Head, torso, arms, legs and the bar each use one colour from the same palette.
				panel.setColour(slot, 4, colour);
				for (u32 part = 0; part < 4; part++)
				{
					const u32 damage = m.Read<u16>(wrestler + 0x3e + part * 2);
					if (damage > 4)
						return false;
					panel.setColour(slot, part, damage);
				}
				panel.members()++;
			}
			return panel.members() >= 2;
		}

		template <const Program& P>
		std::vector<Switch> SmackDownSwitches(const Memory& m)
		{
			// Keep the nameplates, prompts and the changes to the sprites. Skip just the draw calls
			// for the silhouette and its backing, both layers of the bar and the row of icons.
			Frame frame{};
			const u32 keep = ReadSmackDown<P>(m, frame) ? 0 : Bit(Item::Other);
			const u32 body = keep | Bit(Item::Health), bar = keep | Bit(Item::Energy);
			const Switch words[] = {
				{body, P.draw, ~0u, 0, 0x0320f809},
				{body, P.draw + 0xa0, ~0u, 0, 0x0320f809},
				{bar, P.draw + 0x83c, ~0u, 0, 0x0320f809},
				{bar, P.draw + 0x850, ~0u, 0, 0x0320f809},
				{bar, P.draw + 0x9e4, ~0u, 0, 0x0320f809},
				// Move the nameplate and controls only with both halves of the display.
				{body | bar, P.draw + 0x484, ~0u, 0x1000001c, 0x10800005},
				{body | bar, P.draw + 0x878, ~0u, 0x10000006, 0x10800006},
			};
			// Zeros can also mean that the program has not loaded yet.
			for (const Switch& s : words)
			{
				if (s.hidden == 0 && (m.Read(s.address - 8) != 0x8c9900b0 || m.Read(s.address - 4) != 0x8f390038 || m.Read(s.address + 4)))
					return {};
			}
			return FixedSwitches(m, words);
		}

		// A nameplate points to the font. Its table has one 20-byte entry per character,
		// with the corners in texture coordinates and the advance in pixels.
		template <const Program& P>
		bool GatherLetters(Bytes bytes, Buffer& data)
		{
			const Memory m{bytes};
			const u32 display = m.Object(P.display);
			const u32 label = display ? m.Object(display + P.names) : 0;
			const u32 font = label ? m.Object(label + 0x150) : 0;
			const u32 table = font ? m.Object(font + 0x18) : 0;
			if (!table || table + 127 * 20 > bytes.size())
				return false;
			const Bytes ascii = bytes.subspan(table + 32 * 20, 95 * 20);
			if (Checksum(ascii) != 0x2f8359b3)
				return false;
			data.assign(ascii.begin(), ascii.end());
			return true;
		}

		bool DrawLetters(Bytes bytes, const Publish& publish)
		{
			const Memory table{bytes};
			std::vector<Letter> letters;
			for (u32 c = 33; c <= 126; c++)
			{
				const u32 at = (c - 32) * 20;
				const float x = table.Read<float>(at) * 256, y = table.Read<float>(at + 4) * 256;
				const float w = table.Read<u16>(at + 16);
				letters.push_back({static_cast<float>(c), x, y, w, 18, 0, 0, w});
			}
			return PublishNumbers(publish, "type letters", letters);
		}

		template <const Program& P>
		constexpr Drawing LETTERS = {GatherLetters<P>, DrawLetters};

		template <const Program& P>
		constexpr Texture TEXTURES[] = {
			{"body", 64, 64, 4, Layout::HighTopLocal, 0x1ea000, 0x3fcc00, 0xa4e42676, 0xa6e1f41b},
			{"ready", 16, 16, 4, Layout::HighTopLocal, 0x1eb000, 0x3fc200, 0xd20d7e59, 0xb5906765},
			{"empty", 16, 16, 4, Layout::HighTopLocal, 0x1eb400, 0x3fc300, 0x2b8f5505, 0xf77a1f30},
			{"pads", 128, 128, 4, Layout::HighTopLocal, 0x1d4000, 0x3fc600, 0x6a5f0722, 0x83b9a5da},
			{"type", 256, 256, 4, Layout::HighTopLocal, 0x184000, 0x3fc000, 0x7165682c, 0x6b0bac5e},
			{"type letters", 0, 0, 8, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &LETTERS<P>},
		};

		template <const Program& P>
		constexpr Panel PANEL = {.read = ReadSmackDown<P>, .memory = TEXTURES<P>, .switches = SmackDownSwitches<P>};
	} // namespace

	constexpr Panel SmackDownPanel = PANEL<US>;
	constexpr Panel SmackDownEuropePanel = PANEL<EUROPE>;
} // namespace GamePanels
