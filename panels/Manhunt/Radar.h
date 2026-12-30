// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/ManhuntFrame.h"
#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		// A hunter can remain in the radar's list after its mark disappears.
		bool Suppressed(const Memory& m, u32 hunter)
		{
			u32 action = m.Object(hunter + 0x51c);
			for (int i = 0; action && i < 32; i++, action = m.Object(action + 4))
			{
				if (m.Read(action + 8) == 0x19)
					return m.Read(action + 0x14) == 6;
			}
			return action != 0;
		}

		// Return true only when the page accounts for the entire list.
		bool ReadContacts(const Memory& m, ManhuntFrame data, u32 shift, u32 victim, float x, float y, float z,
			float sx, float sz, float range, float cx, float cz)
		{
			if (!m.Read(0x548cb0 - shift) || !m.Read(0x548ca8 - shift))
				return false;
			const u32 actors = 0x559ab0 - shift;
			const u32 size = m.Read(actors);
			if (!size || size > 1024)
				return false;
			bool complete = true;
			u32 node = m.Object(actors + 4);
			for (u32 i = 0; i < size; i++, node = m.Object(node + 8))
			{
				if (!node || data.contacts() >= ManhuntFrame::CONTACTS)
					return false;
				const u32 hunter = m.Object(node);
				if (!hunter || hunter == victim || hunter == m.Read(0x550f9c - shift))
				{
					complete = false;
					continue;
				}
				const u32 definition = m.Object(hunter + 0x60);
				const u32 kind = definition ? m.Read(definition + 4) : 0;
				// Objects in the second pass have a separate cyan marker.
				if (!kind || (m.Read(hunter + 0xe0) && ((kind & 0x8001) == 0x8001 || (kind & 0x60001) == 0x60001)))
					complete = false;
				if ((kind & 31) != 31 || (m.Read(hunter + 0xac) & 0x800))
					continue;
				const float hp = m.Read<float>(hunter + 0x10);
				const bool dead = hp <= 0;
				const u32 alert = dead ? 3 : m.Read(hunter + 0x620);
				const u32 opacity = dead ? 100 : m.Read<u8>(hunter + 0x624);
				// Only the living have colour and opacity checks.
				if (!dead && (alert == 3 || !opacity))
					continue;
				if (!std::isfinite(hp) || (!dead && (alert > 2 || (m.Read(hunter + 0x31c) & 0x400010) ||
					(m.Read(hunter + 0x320) & 1) || m.Read(hunter + 0x404) || Suppressed(m, hunter))))
				{
					complete = false;
					continue;
				}
				bool goal = false;
				for (u32 j = 0; j < ManhuntFrame::GOALS; j++)
					goal |= m.Read(0x5ae550 - shift + j * 4) == hunter;
				const u32 body = m.Object(hunter + 0x64);
				const u32 target = body ? m.Object(body + 4) : 0;
				if (goal || !target)
				{
					complete = false;
					continue;
				}
				const float dx = (m.Read<float>(target + 0x80) - x) * sx;
				const float dz = (m.Read<float>(target + 0x88) - z) * sz;
				const float dy = m.Read<float>(target + 0x44) - y;
				const float distance = std::hypot(dx, dz);
				if (!std::isfinite(distance) || !std::isfinite(dy))
					return false;
				if (distance > 2 * range)
					continue;
				const bool edge = distance >= range - 0.011f;
				if (dead && (edge || std::abs(dy) > 3))
					continue;
				if (edge && !(m.Read(hunter + 0xac) & 0x10) && !m.Read<u8>(hunter + 0xf4))
					continue;
				const float hx = m.Read<float>(target + 0x70), hz = m.Read<float>(target + 0x78);
				const s32 heading = TurnToward(hx * cz - hz * cx, hx * cx + hz * cz);
				if (!dead && (alert || edge || std::abs(dy) > 3 || heading == KEEPS_TURN))
					complete = false;
				if (!edge && !dead && heading == KEEPS_TURN)
					continue;
				const float scale = 10000 / (edge ? distance : range);
				const u32 index = data.contacts();
				data.setContactX(index, std::lround((dz * cx - dx * cz) * scale));
				data.setContactY(index, std::lround(-(dx * cx + dz * cz) * scale));
				data.setHeading(index, (edge || dead) ? 0 : heading);
				data.setAbove(index, edge ? 0 : dy > 3 ? 1 : dy < -3 ? -1 : 0);
				data.setAlert(index, alert);
				data.setOpacity(index, opacity > 100 ? 100 : opacity);
				data.setRim(index, edge);
				data.setContacts(index + 1);
			}
			return complete && !m.Read(actors + 12) && !node;
		}

		// Keep the European radar for escorts, alternate marker modes and
		// environmental sound rings. Their own calls always remain active.
		bool OrdinaryRadar(const Memory& m)
		{
			if (m.Read(0x550f9c) || m.Read(0x54aba0) || m.Read(0x54aba4) || m.Read(0x548ca4) != 1 ||
				m.Read(0x548ca8) != 1 || m.Read(0x548cac) != 1 || m.Read(0x548cb0) != 1)
				return false;
			for (u32 i = 0; i < 16; i++)
			{
				if (m.Read(0x5ae350 + 4 * i))
					return false;
			}
			return true;
		}

		void AddRadarSwitches(const Memory& m, std::vector<Switch>& switches, bool covered)
		{
			// Each sprite resets the angle at 551088. Skip the setters along
			// with their draws so the next HUD sprite cannot inherit the turn.
			const u32 map = Bit(Item::Map) | (covered ? 0 : Bit(Item::Other));
			constexpr u32 sprite = 0x0c0472b4, circle = 0x0c047368, rotate = 0x0c046bec;
			const Switch words[] = {
				{map, 0x2df81c, ~0u, 0, circle},
				{map, 0x2df85c, ~0u, 0, sprite},
				{map, 0x2e00cc, ~0u, 0, sprite},
				{map, 0x2e0114, ~0u, 0, rotate},
				{map, 0x2e0144, ~0u, 0, sprite},
				{map, 0x2e018c, ~0u, 0, rotate},
				{map, 0x2e01bc, ~0u, 0, sprite},
				{map, 0x2e01dc, ~0u, 0, rotate},
				{map, 0x2e020c, ~0u, 0, sprite},
				{map, 0x2e02b0, ~0u, 0, rotate},
				{map, 0x2e02e4, ~0u, 0, sprite},
				{map, 0x2e05b8, ~0u, 0, circle},
				{map, 0x2e06a8, ~0u, 0, sprite},
			};
			const auto draws = FixedSwitches(m, words);
			switches.insert(switches.end(), draws.begin(), draws.end());
		}
	} // namespace
} // namespace GamePanels
