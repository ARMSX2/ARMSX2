// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/FinalFantasyXIIFrame.h"
#include "GamePanels/Panel.h"

#include "Type.h"

#include <algorithm>

namespace GamePanels
{
	namespace
	{
		constexpr u32 WINDOW = 0x5761ca, PARTY = 0x57d5b0;
		constexpr u32 FIRST = PARTY + 0x1c, STEP = 0xb0;
		constexpr u32 GUEST = 2, HIDDEN = 0x40, GAMBIT = 0x80, ACTION = 0x2000;

		constexpr u32 NAVI = 0x4ba960, MASK = 0x4babc0;

		bool MapImage(Bytes bytes, Texture& texture)
		{
			const Memory m{bytes};
			const u32 file = m.Object(0x57c25c);
			const u32 width = m.Read(NAVI + 4), height = m.Read(NAVI + 8);
			if (!file || !m.Text(0x57c248, "navi_Load") || m.Object(NAVI) != 0x57c248 ||
				width < 128 || width > 512 || width % 128 || !height || height > 512 || height % 16 ||
				m.Read(file) != 0x324d4954 || m.Read<u16>(file + 0x1c) != 0x30 ||
				m.Read<u8>(file + 0x23) != 4 || m.Read(file + 0x24) != (width | height << 16) ||
				m.Read(file + 0x18) != width * height / 2)
				return false;
			texture.width = width;
			texture.height = height;
			texture.pixels = file + 0x40;
			texture.palette = file + 0x40 + width * height / 2;
			return true;
		}

		void Area(const Memory& m, FinalFantasyXIIFrame& data)
		{
			const u32 id = m.Read(0x54bc44);
			const u32 names = m.Object(0x55f844), rooms = m.Object(0x55f0b4);
			if (!names || m.Read(names) != 0x4e4d4c50 || id >= m.Read(names + 4) || id >= 0x520)
				return;
			const auto name = [&](u32 index, s32* out) {
				const u32 offset = m.Read<u16>(names + 16 + index * 2);
				if (offset)
				{
					u32 at = names + offset;
					Ivalice::Text(m, at, out, 40);
				}
			};
			name(id, data.room());
			if (rooms && m.Read(rooms) == 0x0246524d && m.Read(rooms + 4) == 0x30)
			{
				const u32 region = m.Read<u16>(rooms + 0x36 + id * 8);
				if (region < m.Read(names + 8))
					name(m.Read(names + 4) + region, data.area());
			}

			Texture texture{"map", 0, 0, 4, Layout::Linear, 0, 0};
			if (!MapImage(m.bytes, texture) || m.Object(MASK) != 0x4baae8 ||
				m.Read<u16>(MASK + 4) != texture.width || m.Read<u16>(MASK + 6) != texture.height ||
				m.Read<u16>(MASK + 12) != texture.width / 128)
				return;
			// The player and the map origin are in world coordinates. The map uses the X/Z plane.
			const float x = m.Read<float>(MASK + 16) - m.Read<float>(NAVI + 12);
			const float y = m.Read<float>(MASK + 20) - m.Read<float>(NAVI + 16);
			// The mask uses the camera rotation. The orange arrow follows the leader instead.
			const float angle = m.Read<float>(0x4c96e0);
			if (!(x >= 0 && x < texture.width && y >= 0 && y < texture.height && std::abs(angle) <= 6.29f))
				return;
			data.setMapWidth(texture.width);
			data.setMapHeight(texture.height);
			data.setMapX(std::lround(x * 16));
			data.setMapY(std::lround(y * 16));
			data.setFacing((900 - std::lround(angle * 180 / std::numbers::pi_v<float>)) % 360);
			for (int i = 0; i * 8192 < texture.width * texture.height; i++)
				data.setExplored(i, m.Read(0x4baae8 + i * 4));
			data.setScene(data.scene() | ((id + 1) << 8));
		}

		void Gambits(const Memory& m, FinalFantasyXIIFrame& data)
		{
			const u32 leader = data.actor(data.leader());
			const u32 names = m.Object(0x4b9e40);
			if (leader > 6 || !names || m.Read(names) != 15)
				return;
			const u32 targets = m.Object(names + 28), commands = m.Object(names + 4);
			if (!targets || !commands || m.Read(targets) != 0x11c || m.Read(commands) != 0x220)
				return;
			const u32 actor = 0x54cc00 + 0x1c4 * leader;
			data.setEnabled(m.Read<u16>(actor + 0xc0));
			for (int i = 0; i < FinalFantasyXIIFrame::RULES; i++)
			{
				const u32 target = m.Read<u16>(actor + 0x90 + 4 * i);
				const u32 action = m.Read<u16>(actor + 0x92 + 4 * i);
				if (target < 0x6000 || target >= 0x611c || action >= 0x220)
					continue;
				// Names in the two language tables need not be word aligned.
				u32 left = m.Read(targets + 4 + (target - 0x6000) * 4);
				u32 right = m.Read(commands + 4 + action * 4);
				if (left <= targets || left > targets + 0xffff || right <= commands || right > commands + 0xffff)
					continue;
				data.setTargetId(i, target);
				data.setActionId(i, action);
				Ivalice::Text(m, left, data.condition(i), 48);
				Ivalice::Text(m, right, data.command(i), 32);
			}
		}

		void Messages(const Memory& m, FinalFantasyXIIFrame& data)
		{
			const u32 parent = m.Object(0x57cf1c), log = m.Object(parent + 12);
			if (!parent || !log || m.Read(log) != 0x40b5b8 || m.Object(log + 8) != parent)
				return;
			u32 latest = m.Object(log + 0x3f14);
			if (!latest || latest <= log || latest >= log + 0x3f08)
				return;
			u32 previous = m.Object(latest + 0x188);
			if (previous > log && previous < log + 0x3f08)
			{
				const auto first = Ivalice::Text(m, previous, data.message(0), 96);
				const auto second = Ivalice::Text(m, latest, data.message(1), 96);
				data.setCompleteLog(first == Ivalice::End::Done && second == Ivalice::End::Done);
			}
			else if (!previous)
			{
				auto end = Ivalice::Text(m, latest, data.message(0), 96);
				if (end == Ivalice::End::Break)
					end = Ivalice::Text(m, latest, data.message(1), 96);
				data.setCompleteLog(end == Ivalice::End::Done);
			}
		}

		// The field display keeps its last party during a cutscene or in the menu.
		// Wait for its visible rows and the leader pointer to agree again.
		bool ReadParty(const Memory& m, Frame& f)
		{
			const u32 count = m.Read<u16>(PARTY + 4), regular = m.Read<u16>(PARTY + 6);
			const u32 leader = m.Read<u16>(PARTY + 0x14);
			if (m.Read<u16>(WINDOW) || !(m.Read(PARTY) & 1) || !regular || regular > 3 ||
				count < regular || count > regular + 1 || count != m.Read(PARTY + 8) ||
				leader >= count || m.Object(PARTY + 0x18) != FIRST + leader * STEP)
				return false;

			FinalFantasyXIIFrame data{f};
			data.setMembers(count);
			data.setLeader(leader);
			u32 seen = 0;
			bool plain = true;
			for (u32 i = 0; i < count; i++)
			{
				const u32 row = FIRST + i * STEP;
				const u32 flags = m.Read(row), handle = m.Read(row + 4), actor = m.Read<u16>(row + 0x58);
				const bool guest = flags & GUEST;
				if (!handle || (flags & HIDDEN) || guest != (i >= regular) || actor > 15 ||
					(!guest && actor > 6) || (seen & (1u << actor)))
					return false;
				if (i == leader && (handle != m.Read(PARTY + 12) || actor != m.Read(PARTY + 16)))
					return false;
				seen |= 1u << actor;

				const u32 hp = m.Read(row + 0x18), capacity = m.Read(row + 0x20);
				const u32 mp = m.Read(row + 0x24), max_mp = m.Read(row + 0x28);
				if (!capacity || capacity > 99999 || hp > capacity || max_mp > 9999 || mp > max_mp)
					return false;
				// The lower party strip has no status, damage or pending-action icons.
				plain &= !(flags & ~(GUEST | GAMBIT)) && (!guest || actor == 12) && hp != 0 &&
					m.Read(row + 0x5c) == 0xfefeffff;
				data.setActor(i, actor);
				data.setGuest(i, guest);
				data.setGambit(i, flags & GAMBIT);
				data.setHp(i, hp);
				data.setCapacity(i, capacity);
				data.setMp(i, mp);
				data.setMaxMp(i, max_mp);
				if (flags & (ACTION | 0x20000))
					data.setBattle(true);
				if (guest)
					data.setScene(actor + 1);

				// A completed action can leave its name up after its timer is gone.
				const u32 ticks = m.Read(row + 0x34), duration = m.Read(row + 0x38);
				const bool timed = (flags & ACTION) && m.Read<u16>(row + 0x54) < 0x21f && duration;
				data.setCharge(i, timed ? static_cast<s32>(std::min(ticks, duration) * 1000ull / duration) : -1);
			}
			data.setPlainParty(plain);
			Messages(m, data);
			if (data.battle())
				Gambits(m, data);
			else
				Area(m, data);
			return true;
		}

		// The last of these four faces changes with the guest. The game
		// supplies a separate palette for it, next to the regular one.
		bool Portraits(Bytes bytes, Texture&)
		{
			const Memory m{bytes};
			const u32 file = m.Object(0x57c1cc);
			return file && m.Text(0x57c1b8, "partytop_8_c") && m.Read(file) == 0x324d4954 &&
				m.Read<u16>(file + 0x1c) == 0x320 && m.Read(file + 0x24) == 0x01000100 &&
				m.Object(0x57c1c8) == file + 0x10330;
		}

		// The party is a linked list of window tasks. The game lays out each row
		// and updates its children as usual with its drawing opacity at zero.
		bool Opacity(const Memory& m, std::vector<Switch>& words, u32 task, Item item)
		{
			const u32 value = m.Read(task + 0x6c);
			if (value != 0xff8080 && value != 0xff8000)
				return false;
			words.push_back({Bit(item), task + 0x6c, 0xff, 0, 0x80, value == 0xff8000, task});
			return true;
		}

		std::vector<Switch> PartyWindows(const Memory& m)
		{
			const u32 parent = m.Object(0x57cf4c);
			if (!parent || m.Read(parent) != 0x4089e8)
				return {};
			std::vector<Switch> words;
			u32 task = m.Object(parent + 12);
			int bars = 0, rows = 0;
			for (int n = 0; task && n < 16; n++, task = m.Object(task + 16))
			{
				if (m.Object(task + 8) != parent)
					return {};
				const u32 type = m.Read(task);
				if (type != 0x407b10 && type != 0x406308)
					continue;
				if (!Opacity(m, words, task, Item::Party))
					return {};
				if (type == 0x407b10)
					bars++;
				else
					rows++;
			}
			if (task || bars != 1 || rows != m.Read<u16>(PARTY + 4))
				return {};
			return words;
		}

		std::vector<Switch> Display(const Memory& m)
		{
			auto words = PartyWindows(m);
			const size_t party = words.size();
			const u32 panel = m.Object(0x57cf1c), heading = m.Object(0x57cf28);
			const u32 lines = m.Object(panel + 12);
			if (!panel || !heading || !lines || m.Read(panel) != 0x40a680 || m.Read(heading) != 0x40b840 ||
				m.Read(lines) != 0x40b5b8 || m.Object(lines + 8) != panel || !m.Object(panel + 8) ||
				m.Object(heading + 8) != m.Object(panel + 8))
				return words;
			// The log title has its own task alongside the message window.
			if (!Opacity(m, words, panel, Item::Goal) || !Opacity(m, words, lines, Item::Goal) ||
				!Opacity(m, words, heading, Item::Goal))
				words.resize(party);
			return words;
		}

		constexpr Texture IMAGES[] = {
			{"type", 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &Ivalice::TYPE},
			{"map", 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, MapImage},
			{"medallion", 256, 68, 8, Layout::Linear, {0x57c1cc, 0x9330}, {0x57c1c8, 0}, 0x80098e54, 0xd9f1e58f},
			{"icons", 256, 120, 4, Layout::Linear, {0x57c22c, 0x650}, {0x57c22c, 0x8650}, 0xf18b88f0, 0xa62942b1},
			{"faces", 256, 48, 8, Layout::Linear, {0x57c1cc, 0x330}, {0x57c1c8, 0}, 0xa17b24b7, 0xd9f1e58f},
			{"others", 256, 48, 8, Layout::Linear, {0x57c1cc, 0x3330}, {0x57c1c8, 0}, 0, 0, 0, Portraits},
			{"guest", 256, 48, 8, Layout::Linear, {0x57c1cc, 0x3330}, {0x57c1c8, 0x400}, 0x4509deb2, 0xf5bd63d1},
			{"digits", 256, 28, 4, Layout::Linear, {0x57c19c, 0x2720}, {0x57c19c, 0x8620}, 0x5005b289, 0x6e45ca1e},
		};
	} // namespace

	constexpr Panel FinalFantasyXIIPanel = {.read = ReadParty, .memory = IMAGES, .switches = Display};
} // namespace GamePanels
