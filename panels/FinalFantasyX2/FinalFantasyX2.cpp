// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/FinalFantasyX2Frame.h"
#include "GamePanels/Panel.h"

#include <algorithm>

namespace GamePanels
{
	namespace
	{
		using Battle = FinalFantasyX2Frame;
		constexpr u32 FIGHTERS = 0x51b860, SIZE = 0x1580;
		constexpr u32 ROWS = 0x53e6e8, ORDER = 0x53cf60, COUNT = 0x53cf58;
		constexpr u32 QUEUE = 0x53d048, READY = 0x53d10c;
		constexpr u32 GRID = 0x46b548, OPEN = 0x5ac790;

		u32 Command(const Memory& m, u32 fighter)
		{
			return fighter + 0xc50 + (m.Read<u8>(fighter + 0xc1d) & 7) * 0xcc;
		}

		// In addition to the battle clock's stop flags, a running action can suspend time.
		bool Waiting(const Memory& m, u32 fighters)
		{
			if (m.Read<u8>(0x36b854) || m.Read<u8>(0x36b856) || m.Read<u8>(0x36b857) || m.Read<u8>(0x36a8e4))
				return true;
			const u32 actor = m.Read<u8>(0x36b3cc);
			return m.Read<u8>(0x36afde) && !m.Read(0x36b3d0) && m.Read<u8>(0x36b3d7) == 1 &&
			       actor < 31 && m.Read<u8>(Command(m, fighters + actor * SIZE) + 0xb) == 3;
		}

		// English battle tables have a range of fixed-size records followed by their strings.
		void Name(const Memory& m, u32 table, u32 id, u32 stride, s32* out, u32 limit, u32 offset = 0)
		{
			const u32 base = m.Object(table);
			if (!base || m.Read(base) != 1 || m.Read(base + 12) != 0 || id > m.Read(base + 16) ||
				m.Read(base + 20) != stride || m.Read(base + 24) > 0x20000 || m.Read(base + 28) != 32)
				return;
			const u32 text = base + 32 + m.Read(base + 24) + m.Read<u16>(base + 32 + id * stride + offset);
			char buffer[80];
			u32 length = 0;
			for (u32 i = 0; i < 128; ++i)
			{
				const u8 code = m.Read<u8>(text + i);
				if (!code)
				{
					std::copy_n(buffer, length, reinterpret_cast<char*>(out));
					return;
				}
				if (code == 0x0a)
				{
					++i; // Colour change.
					continue;
				}
				if (length >= limit || length >= sizeof(buffer) || code < 0x30 || code > 0x89)
					return;
				buffer[length++] = code - (code < 0x3a ? 0 : code < 0x4a ? 26 : code < 0x50 ? 16 : 15);
			}
		}

		void ReadTime(const Memory& m, u32 fighter, u32 i, Battle data)
		{
			const u32 command = Command(m, fighter);
			const bool queued = m.Read<u8>(fighter + 0xc1e) != 0;
			data.setQueued(i, queued);
			if (queued)
			{
				const u32 code = m.Read<u16>(command + 0xa4);
				const u32 kind = code >> 12;
				if (kind == 3 || kind == 5)
				{
					const u32 table = kind == 3 ? 0x36c110 : 0x36c134;
					const u32 stride = kind == 3 ? 136 : 172;
					Name(m, table, code & 0xfff, stride, data.action(i), 24);
					Name(m, table, code & 0xfff, stride, data.description(i), 80, 4);
				}
			}
			const bool casting = queued && m.Read<s32>(command + 0xac) > 0;
			const u32 timer = casting ? command + 0xa8 : fighter + 0x790;
			const s32 duration = m.Read<s32>(timer + 4);
			if (duration <= 0)
				return;
			const s32 cap = std::min(duration, 24000);
			data.setCasting(i, casting);
			data.setDuration(i, cap);
			data.setElapsed(i, cap - std::clamp(m.Read<s32>(timer), 0, cap));
		}

		s32 Preview(s32 value, s32 maximum, s32 next)
		{
			if (!maximum)
				return 0;
			const s32 ratio = static_cast<s32>((s64(value) * next + maximum / 2) / maximum);
			return value > 0 && ratio == 0 && next > 0 ? 1 : ratio;
		}

		void ReadGrid(const Memory& m, u32 i, Battle data)
		{
			const u32 unit = data.unit(i);
			if (unit >= 3 || data.dress(i) > 14)
				return;
			const u32 saved = 0x3748b0 + unit * 0x70;
			const u32 id = m.Read<u16>(saved + 0x38);
			if (id >= 64 || !(m.Read(0x373f14 + (id / 32) * 4) & (1u << (id % 32))))
				return;
			const u32 package = m.Object(0x46b40c + id * 4);
			if (!package || m.Read(package + 0x24) != 0x100)
				return;
			const u32 graph = m.Object(package + 0x100);
			if (!graph)
				return;
			const u32 count = m.Read(graph);
			if (count < 2 || count > Battle::SLOTS)
				return;
			// Gates occupy graph nodes of their own. Their visit bits never count as dresspheres.
			const u32 history = m.Read(0x5ad148 + unit * 256 + id * 4);
			u32 current = count, filled = 0, gates = 0;
			for (u32 n = 0; n < count; ++n)
			{
				const u32 node = graph + 4 + n * 32;
				const u32 x = m.Read<u16>(node + 4), y = m.Read<u16>(node + 6);
				if (!x || !y || x > 0x2000 || y > 0x2000)
					return;
				u32 paths = 0;
				for (u32 j = 0; j < 8; ++j)
				{
					const u32 to = m.Read<u8>(node + 8 + j);
					if (to == 255)
						continue;
					if (to >= count || to == n)
						return;
					paths |= 1u << to;
				}
				const u32 gate = m.Read<u16>(node);
				if (gate > 4)
					return;
				if (gate)
				{
					gates |= 1u << n;
					data.setGate(n, gate);
					data.setCrossed(n, history & (1u << n));
				}
				const u32 dress = gate ? 0 : (m.Read<u8>(0x372900 + 16 * id + n / 2) >> (4 * (n & 1))) & 15;
				if (dress == 15)
					return;
				if (dress)
					filled |= 1u << n;
				if (dress == u32(data.dress(i)))
					current = n;
				data.setJob(n, dress);
				data.setNodeX(n, x);
				data.setNodeY(n, y);
				data.setPaths(n, paths);
			}
			if (current == count)
				return;
			for (u32 n = 0; n < count; ++n)
				for (u32 k = 0; k < n; ++k)
					if (((data.paths(n) >> k) & 1) != ((data.paths(k) >> n) & 1))
						return;
			Name(m, 0x36c138, id, 72, data.grid(), 28);
			if (!*data.grid())
				return;
			data.setNodes(count);
			data.setCurrent(current);
			data.setVisited((history | (1u << current)) & filled);
			data.setSpecial((filled | gates) == (1u << count) - 1 && m.Read<u8>(0x373f1c + 15 + 3 * unit) > 0);
			const u32 cursor = m.Read(GRID + 0x18);
			if (!m.Read(OPEN) || m.Read(GRID) != id || m.Read(GRID + 8) != unit || cursor >= count ||
				!data.job(cursor) || m.Read<u16>(saved + 0x36) != 0x5000 + data.job(cursor))
				return;
			// The menu temporarily substitutes the candidate in the saved character. Live HP stays in the fighter.
			const u32 hp = m.Read(saved + 0x1c), mp = m.Read(saved + 0x20);
			if (!hp || hp > 99999 || mp > 9999)
				return;
			data.setCursor(cursor);
			data.setPreview(true);
			data.setPreviewMaxHp(hp);
			data.setPreviewMaxMp(mp);
			data.setPreviewHp(Preview(data.hp(i), data.maxHp(i), hp));
			data.setPreviewMp(Preview(data.mp(i), data.maxMp(i), mp));
		}

		bool ReadBattle(const Memory& m, Frame& frame)
		{
			const u32 fighters = m.Object(FIGHTERS), count = m.Read(COUNT), ready = m.Read(READY);
			if (!fighters || fighters > MEMORY_SIZE - 31 * SIZE || m.Read<u8>(0x36a8e0) != 1 ||
				m.Read(0x37c348) != 1 || m.Read<u8>(0x37c34c) != 1 || m.Read<u8>(0x53f0b0) ||
				!count || count > 3 || ready > count || m.Read(0x53cfe4) != ORDER || m.Read<u8>(ROWS - 8) != count)
				return false;
			Battle data{frame};
			data.setMembers(count);
			data.setSelected(-1);
			data.setWaiting(Waiting(m, fighters));
			u32 seen = 0;
			for (u32 i = 0; i < count; ++i)
			{
				const u32 unit = m.Read(ORDER + 4 * i);
				if (unit >= 9 || (seen & (1u << unit)) || m.Read<u16>(ROWS + 0x11c * i) != unit)
					return false;
				seen |= 1u << unit;
				const u32 fighter = fighters + unit * SIZE;
				const u32 dress = m.Read<u16>(fighter + 0x620);
				const u32 hp = m.Read(fighter + 0x16c), mp = m.Read(fighter + 0x170);
				const u32 max_hp = m.Read(fighter + 0x13c), max_mp = m.Read(fighter + 0x140);
				if (dress <= 0x5000 || dress > 0x5017 || !max_hp || max_hp > 99999 || hp > max_hp ||
					max_mp > 9999 || mp > max_mp || m.Read<u8>(fighter + 0x16) != unit)
					return false;
				data.setUnit(i, unit);
				data.setDress(i, dress - 0x5000);
				data.setHp(i, hp);
				data.setMaxHp(i, max_hp);
				data.setMp(i, mp);
				data.setMaxMp(i, max_mp);
				for (u32 j = 0; j < ready; ++j)
					if (m.Read<u8>(QUEUE + 4 * j) == unit)
						data.setReady(i, true);
				ReadTime(m, fighter, i, data);
				if (m.Read<u16>(0x37c8f2) == unit)
					data.setSelected(i);
			}
			if (data.selected() >= 0)
				ReadGrid(m, data.selected(), data);
			return true;
		}

		std::vector<Switch> BattleSwitches(const Memory& m)
		{
			// Only bypass ordinary untargeted rows. The other branch draws the targeting box and arrows.
			bool other = m.Read<u8>(ROWS - 7) != 3 || m.Read(0x229cd0) != 0x3c020054;
			for (u32 i = 0; i < 3; ++i)
				other |= m.Read<u16>(0x53f450 + i * 20) != 0 || m.Read<u16>(ROWS + i * 0x11c + 0x5e) != 0;
			const Switch words[] = {{Bit(Item::Party) | (other ? Bit(Item::Other) : 0u), 0x229ccc, ~0u, 0x104001a7, 0x1040000b}};
			return FixedSwitches(m, words);
		}

		bool GatherLetters(Bytes memory, Buffer& out)
		{
			if (memory.size() < 0x5346d0 + 90)
				return false;
			// The font lives at fixed addresses. The width table is empty until it has loaded.
			const Bytes widths = memory.subspan(0x5346d0, 90);
			for (u8 width : widths)
				if (!width || width > 14)
					return false;
			out.assign(memory.begin() + 0x5302e0, memory.begin() + 0x5302e0 + 5760);
			out.insert(out.end(), widths.begin(), widths.end());
			return true;
		}

		bool DrawLetters(Bytes bytes, const Publish& publish)
		{
			if (bytes.size() != 5850 || Checksum(bytes.first(5760)) != 0x206aa545 || Checksum(bytes.last(90)) != 0x947a2f64)
				return false;
			// Each nibble has two 2-bit letters. Nine pairs across, eighteen scanlines down to the next row.
			std::vector<u32> pixels(252 * 90);
			std::vector<Letter> letters;
			for (u32 n = 0; n < 90; ++n)
			{
				const u32 left = (n % 18) * 14, top = n / 18 * 18;
				const u32 width = bytes[5760 + n];
				const u32 code = n + (n < 10 ? 48 : n < 26 ? 22 :
												n < 32     ? 32 :
															 33);
				letters.push_back({float(code), float(left), float(top), float(width), 18, 0, 0, float(width + 2)});
				for (u32 y = 0; y < 18; ++y)
					for (u32 x = 0; x < width; ++x)
					{
						const u8 pair = bytes[(top + y) * 64 + (n % 18 / 2) * 7 + x / 2];
						const u32 value = (pair >> ((x & 1) * 4 + (n & 1) * 2)) & 3;
						pixels[(top + y) * 252 + left + x] = (value * 85 << 24) | 0xffffff;
					}
			}
			return PublishLetters(publish, "type", 252, 90, pixels, letters);
		}

		template <u32 Pointer, u32 Palette, u32 Height>
		bool GatherSheet(Bytes memory, Buffer& out)
		{
			const Memory m{memory};
			const u32 pixels = m.Object(Pointer), palettes = m.Object(0x5202c4);
			if (!pixels || !palettes || pixels + 256 * Height > memory.size() || palettes + 16384 > memory.size())
				return false;
			out.assign(memory.begin() + pixels, memory.begin() + pixels + 256 * Height);
			for (u32 i = 0; i < 16; ++i)
			{
				const auto row = memory.begin() + palettes + 4096 * Palette + 256 * i;
				out.insert(out.end(), row, row + 64);
			}
			return true;
		}

		bool DrawSheet(Bytes bytes, const Publish& publish, const char* name, u32 indices, u32 palette)
		{
			const auto picture = bytes.first(bytes.size() - 1024), colours = bytes.last(1024);
			if (Checksum(picture) != indices || Checksum(colours) != palette)
				return false;
			return Decode({name, 256, int(picture.size() / 256), 8, Layout::Linear, 0, 0}, picture, colours, publish);
		}

		template <u32 Pointer, u32 Side>
		bool GatherStone(Bytes memory, Buffer& out)
		{
			const u32 at = Memory{memory}.Object(Pointer);
			if (!at || at + Side * Side / 2 > memory.size())
				return false;
			out.assign(memory.begin() + at, memory.begin() + at + Side * Side / 2);
			return true;
		}

		template <u32 Side, u32 Crc>
		bool DrawStone(Bytes bytes, const Publish& publish)
		{
			if (Checksum(bytes) != Crc)
				return false;
			std::vector<u32> pixels(Side * Side);
			for (u32 i = 0; i < pixels.size(); ++i)
			{
				const u32 shade = (bytes[i / 2] >> ((i & 1) * 4)) & 15;
				pixels[i] = (shade * 17 << 24) | 0xffffff;
			}
			return publish(Side == 384 ? "seal" : "stone", Side, Side, -1, pixels);
		}

		constexpr Drawing TYPE{GatherLetters, DrawLetters};
		constexpr Drawing HUD{GatherSheet<0x5202b4, 1, 128>, [](Bytes data, const Publish& publish) { return DrawSheet(data, publish, "hud", 0x47d3c43d, 0xcf664c17); }};
		constexpr Drawing FACES{GatherSheet<0x5202cc, 2, 256>, [](Bytes data, const Publish& publish) { return DrawSheet(data, publish, "faces", 0xc8360787, 0xbe32e85f); }};
		constexpr Drawing JOBS{GatherSheet<0x5202d0, 3, 256>, [](Bytes data, const Publish& publish) { return DrawSheet(data, publish, "jobs", 0xe41c560c, 0x0f2cdc9c); }};
		constexpr Drawing SEAL{GatherStone<0x5202d8, 384>, DrawStone<384, 0xebf78edd>};
		constexpr Drawing STONE{GatherStone<0x5202d4, 256>, DrawStone<256, 0xbc91a1aa>};
		constexpr Texture SHEETS[] = {
			{"type", 0, 0, 0, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &TYPE},
			{"hud", 0, 0, 0, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &HUD},
			{"faces", 0, 0, 0, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &FACES},
			{"jobs", 0, 0, 0, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &JOBS},
			{"seal", 0, 0, 0, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &SEAL},
			{"stone", 0, 0, 0, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &STONE},
		};
	} // namespace

	constexpr Panel FinalFantasyX2Panel = {.read = ReadBattle, .memory = SHEETS, .switches = BattleSwitches};
} // namespace GamePanels
