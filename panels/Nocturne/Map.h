// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/NocturneFrame.h"
#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		u32 TaskNode(const Memory& m, u32 type, u32 callback = 0)
		{
			for (u32 list : {0x54e850u, 0x54e868u, 0x54e85cu})
			{
				u32 task = m.Object(list);
				for (int i = 0; task && i < 64; i++)
				{
					if (m.Read(task + 0x20) == type && (!callback || m.Read(task + 0x30) == callback))
						return task;
					task = m.Object(task + 0x3c);
				}
			}
			return 0;
		}

		u32 Task(const Memory& m, u32 type)
		{
			const u32 node = TaskNode(m, type);
			return node ? m.Object(node + 0x38) : 0;
		}

		bool PanelLabel(const Memory& m, u32 address, u32 size, s32* out)
		{
			u32 n = 0;
			while (n < size && m.Read<u8>(address + n))
			{
				const u8 c = m.Read<u8>(address + n);
				if (c < 32 || c > 126)
					return false;
				n++;
			}
			while (n && m.Read<u8>(address + n - 1) == ' ')
				n--;
			if (!n)
				return false;
			std::memcpy(out, &m.bytes[address], n);
			return true;
		}

		bool MapPoint(float x, float z)
		{
			return std::abs(x) <= 32767 && std::abs(z) <= 32767;
		}

		void MapMark(NocturneFrame data, u32 kind, float x, float z)
		{
			const u32 i = data.marks();
			if (i >= NocturneFrame::MARKS || !MapPoint(x, z))
				return;
			data.setKind(i, kind);
			data.setMarkX(i, std::lround(x));
			data.setMarkY(i, std::lround(-z));
			data.setMarks(i + 1);
		}

		// White door strips use material 1. Some have a node of their own,
		// others share the floor node and put the offset in the four vertices.
		void Doors(const Memory& m, NocturneFrame data, u32 section, u64 visible)
		{
			const u32 model = m.Object(section + 12);
			const u32 nodes = model ? m.Object(model) : 0;
			if (!nodes || m.Read(nodes) > 512)
				return;
			const u32 root = nodes + 16;
			for (u32 i = 1; i < m.Read(nodes); i++)
			{
				const u32 node = root + i * 80;
				const u32 parent = m.Read(node + 12);
				if (!parent || parent >= i || parent > 64 || !(visible & (u64{1} << (parent - 1))))
					continue;
				const u32 shape = m.Object(node + 68);
				const u32 parts = shape ? m.Object(shape) : 0;
				if (!parts || m.Read(parts) > 32)
					continue;
				const u32 room = root + parent * 80;
				const float x = m.Read<float>(root + 32) + m.Read<float>(room + 32) + m.Read<float>(node + 32);
				const float z = m.Read<float>(root + 40) + m.Read<float>(room + 40) + m.Read<float>(node + 40);
				const float rotation = m.Read<float>(node + 20);
				for (u32 j = 0; j < m.Read(parts); j++)
				{
					const u32 part = m.Object(parts + 4 + 4 * j);
					if (!part || m.Read<u16>(part + 6) != 1 || !(std::abs(rotation) <= 3.142f))
						continue;
					const u32 packet = m.Object(part + 8);
					if (!packet || m.Read<u16>(packet + 26) != 0x6804)
						continue;
					const float dx = (m.Read<float>(packet + 28) + m.Read<float>(packet + 64)) * 0.5f;
					const float dz = (m.Read<float>(packet + 36) + m.Read<float>(packet + 72)) * 0.5f;
					const float c = std::cos(rotation), s = std::sin(rotation);
					MapMark(data, std::abs(s) > 0.7f ? 14 : 13, x + dx * c + dz * s, z + dz * c - dx * s);
				}
			}
		}

		void MapRoom(const Memory& m, NocturneFrame data, u32 room)
		{
			const u32 icons = m.Object(room + 8), count = m.Read(room + 12);
			if (icons && count <= 32)
			{
				for (u32 i = 0; i < count; i++)
				{
					const u32 kind = m.Read(icons + i * 8), pos = m.Object(icons + i * 8 + 4);
					if (kind && kind <= 12 && pos)
						MapMark(data, kind, m.Read<float>(pos), m.Read<float>(pos + 8));
				}
			}

			// A landmark can occupy a record of its own without any walkable area.
			const u32 a = m.Object(room + 20), b = m.Object(room + 24);
			const u32 i = data.rooms();
			if (!a || !b || i >= NocturneFrame::ROOMS)
				return;
			const float x = m.Read<float>(a), z = m.Read<float>(a + 8);
			const float east = m.Read<float>(b), north = m.Read<float>(b + 8);
			if (!MapPoint(x, z) || !MapPoint(east, north) || x >= east || z >= north)
				return;
			data.setLeft(i, std::lround(x));
			data.setTop(i, std::lround(-north));
			data.setRight(i, std::lround(east));
			data.setBottom(i, std::lround(-z));
			data.setRooms(i + 1);
		}

		bool EventFlag(const Memory& m, u32 party, u32 bit)
		{
			return bit && bit < 4096 && (m.Read(party + 0x840 + (bit / 32) * 4) & (1u << (bit % 32)));
		}

		// Only the colour crosses to the page. A room with no weighted encounters
		// stays blue even if the counter from another room is still in memory.
		u32 CompassGlow(const Memory& m, u32 party)
		{
			const u32 override_id = m.Read(0x2fc040);
			const u32 id = override_id ? override_id : m.Read(0x2fc03c);
			const s32 limit = m.Read<s32>(0x551520);
			if (!id || limit <= 0)
				return 1;
			if (id >= 256)
				return 0;
			const u32 table = 0x3bade0 + id * 420;
			const u32 moon = m.Read<u8>(party + 0xa41);
			if (moon > 15)
				return 0;
			const u32 phase = moon > 8 ? 16 - moon : moon;
			const u32 flags = EventFlag(m, party, m.Read<u16>(table + 10)) |
				(EventFlag(m, party, m.Read<u16>(table + 12)) << 1);
			const u32 group = (m.Read<u16>(table + 6) & (1u << phase)) ?
				m.Read<u16>(table + 8) : m.Read<u8>(table + 14 + flags);
			if (group >= 4)
				return 0;
			for (u32 i = 0; i < 12; i++)
			{
				if (!m.Read<u16>(table + 26 + group * 100 + i * 8))
					continue;
				const u32 percent = m.Read<u16>(party + 0x1cf8) * 100u / limit;
				return percent < 34 ? 2 : percent < 67 ? 3 : 4;
			}
			return 1;
		}

		bool ReadMap(const Memory& m, NocturneFrame data)
		{
			// Field drawing stops during transitions even while the old map remains resident.
			const u32 admin = Task(m, 2), draw = TaskNode(m, 0x2b0a);
			if (!admin || m.Read<u8>(admin + 9) != 0xff || !draw || m.Read(draw + 0x30) != 0x1250c0 ||
				m.Read(0x2fc004) || m.Read(0x54ec78) || (m.Read(0x54eb80) & 2) || m.Read<u8>(0x54fdd4) == 1 ||
				m.Read(0x54eb84) != 4 || !m.Read(0x2fc0e8))
				return false;

			const u32 party = m.Object(0x54ea20), sections = m.Object(0x54ee64), count = m.Read(0x54ee68);
			const u32 area = m.Read(0x2fbf84) % 100, current = m.Read(0x2fbf88), occupied = m.Read(0x2fbfe4);
			const u32 floor = m.Read(0x54ee60) == 1 ? m.Read(0x54ee78) : occupied;
			if (!party || !sections || count > 32 || current >= count || area < 10 || area > 45 ||
				area != m.Read(0x54ee50) % 100 || !floor || floor > 40 || !occupied || occupied > 40 ||
				m.Object(sections - 8) != sections || m.Read(sections - 4) != count)
				return false;

			// One 64-bit exploration mask per section. The Labyrinth has its own bank.
			const u32 masks = party + (area < 40 ? 0xfc58 : 0x17f10) + (area - 10) * 256;
			for (u32 i = 0; i < count; i++)
			{
				const u32 section = sections + i * 20;
				const u32 rooms = m.Object(section + 4), n = m.Read(section + 8);
				u64 visited = m.Read<u64>(masks + i * 8);
				if (!rooms || !visited || n > 64)
					continue;
				// The Assembly changes its layout when the switch is thrown.
				if (area == 20 && i == 7)
					visited &= EventFlag(m, party, 0x4eb) ? ~u64{1} : ~u64{0x14};

				u64 visible = 0;
				for (u32 j = 0; j < n; j++)
				{
					const u32 room = rooms + j * 28;
					if (!(visited & (u64{1} << j)) || m.Read(room + 16) != floor - 1)
						continue;
					MapRoom(m, data, room);
					const u32 index = m.Read(room + 4);
					if (index < 64)
						visible |= u64{1} << index;
				}
				if (visible)
					Doors(m, data, section, visible);
			}
			if (!data.rooms() || !PanelLabel(m, 0x30a670 + area * 26, 26, data.location()))
				return false;
			for (u32 i = 1; i < 224; i++)
			{
				const u32 entry = 0x30fbd0 + i * 28;
				if (m.Read(entry) == ((floor << 16) | area))
				{
					PanelLabel(m, entry + 4, 24, data.floor());
					break;
				}
			}

			if (floor == occupied)
			{
				const u32 origin = m.Object(sections + current * 20 + 16);
				if (!origin)
					return false;
				const float x = m.Read<float>(origin) + m.Read<float>(0x2fc080);
				const float z = m.Read<float>(origin + 8) + m.Read<float>(0x2fc088);
				const float heading = -m.Read<float>(0x2fc0a4), bearing = m.Read<float>(0x54ea64);
				if (!MapPoint(x, z) || !(std::abs(heading) <= 360 && std::abs(bearing) <= 360))
					return false;
				data.setMapX(std::lround(x));
				data.setMapY(std::lround(-z));
				// The game adds half a turn to both sprites before rotating them in X/Z.
				data.setHeading((std::lround(heading) + 540) % 360);
				data.setBearing((std::lround(bearing) + 540) % 360);
				data.setPlayer(true);
			}
			const u32 glow = CompassGlow(m, party), alpha = m.Read(0x54ef54);
			if (glow && alpha <= 128)
			{
				data.setRadar(glow);
				data.setPulse(glow == 1 ? 64 + alpha / 2 : alpha);
			}
			data.setField(true);
			return true;
		}
	} // namespace
} // namespace GamePanels
