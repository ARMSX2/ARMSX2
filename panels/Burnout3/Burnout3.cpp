// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Burnout 3: Takedown, the US and European discs.

#include "GamePanels/Burnout3Frame.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <cmath>

namespace GamePanels
{
	namespace
	{
		struct Program
		{
			u32 data, gauge_class, fade;
		};
		constexpr Program US = {0, 0x4ddea0, 0x6683ec};
		constexpr Program EUROPE = {0x580, 0x4de430, 0};

		// A full bar takes a quarter of the track per multiplier. The game eases the
		// displayed fill towards the driver's reserve, especially after a takedown.
		template <const Program& P>
		bool ReadBoost(const Memory& m, Frame& f)
		{
			Burnout3Frame panel{f};
			constexpr u32 gauge = P.data + 0x66a610;
			if (m.Read(gauge) != P.gauge_class + 0x20 || m.Object(gauge + 4) != P.data + 0x66a3d0 ||
				m.Object(gauge + 0x68c) != P.data + 0x64e470)
				return false;

			const u32 factor = m.Read<u8>(gauge + 0x538);
			const float seconds = m.Read<float>(gauge + 0x520);
			const float size = m.Read<float>(gauge + 0x524);
			const float fill = m.Read<float>(gauge + 0x528);
			if (factor < 1 || factor > 4 || size != factor * 0.25f || !(fill >= 0 && fill <= 1) ||
				!(seconds >= 0 && seconds < 1000000))
				return false;

			panel.factor() = factor;
			panel.boost() = std::lround(std::min(fill, size) * 1000);
			// The animation clock stops with the race. The first five points are for rivals.
			panel.core() = static_cast<s32>(seconds * 30) % 30;
			panel.edge() = static_cast<s32>(seconds * 24) % 41;
			panel.over() = static_cast<s32>(seconds * 25) % 20;
			return true;
		}

		template <const Program& P>
		bool ReadBurnout3(const Memory& m, Frame& f)
		{
			Burnout3Frame panel{f};
			const u32 count = m.Read(P.data + 0x64d384);
			const u32 player = m.Object(P.data + 0x64d388);
			if (player != P.data + 0x64d3b0 || !count || count > 6 || count > m.Read(P.data + 0x64d380))
				return false;
			const float x = m.Read<float>(player + 0x30), z = m.Read<float>(player + 0x38);
			const float dx = m.Read<float>(player + 0x20), dz = m.Read<float>(player + 0x28);
			const float speed = m.Read<float>(player + 0x54);
			const float length = std::sqrt(dx * dx + dz * dz);
			// The speed is checked against the copy the game's own gauge uses.
			if (!(std::abs(x) < 100000 && std::abs(z) < 100000 && length > 0.25f && length < 1.01f) ||
				!(speed >= 0 && speed < 250 && std::abs(speed - m.Read<float>(P.data + 0x57bbac)) < 3))
				return false;
			panel.speed() = std::lround(speed * 100);
			ReadBoost<P>(m, f);

			// The other cars in decimetres, turned so that the player drives up the screen.
			for (u32 i = 1; i < count; i++)
			{
				const u32 car = m.Object(P.data + 0x64d388 + i * 4);
				if (car != P.data + 0x652350 + (i - 1) * 0x2460)
					continue;
				const float rx = m.Read<float>(car + 0x30) - x, rz = m.Read<float>(car + 0x38) - z;
				if (rx * rx + rz * rz < 3000 * 3000)
				{
					const u32 rival = panel.nearby()++;
					panel.setRight(rival, std::lround((rz * dx - rx * dz) * 10 / length));
					panel.setDown(rival, std::lround(-(rx * dx + rz * dz) * 10 / length));
				}
			}
			return true;
		}

		/// The speedometer is a group of pictures with a word that says whether it is drawn.
		template <const Program& P>
		std::vector<Switch> Burnout3Switches(const Memory& m)
		{
			constexpr u32 gauge = P.data + 0x66ae10, groups = P.data + 0x66a410;
			constexpr u32 hidden = 1, panels_own = 0x100; // the game looks at the first bit only
			const u32 group = m.Object(groups) + 16 * m.Read<s16>(gauge + 0x10);
			if (m.Read(gauge) != P.gauge_class || m.Read(gauge + 4) != P.data + 0x66a3d0 || m.Read<s16>(gauge + 0x12) != 1 ||
				m.Read(group + 4) != P.data + 0x66a3fc)
				return {};
			// How the game wants it: it fades the speedometer in and out, and turns the bit at the end of that.
			u32 fade = P.fade;
			if constexpr (!P.fade)
			{
				// The European fade routine writes the opacity at +0x1c of the speedometer's picture.
				const u32 picture = m.Object(gauge + 8);
				if (!picture)
					return {};
				fade = picture + 0x1c;
			}
			const bool shown = m.Read<float>(fade) > 0;
			std::vector<Switch> switches = {{Bit(Item::Speed) | (shown ? 0 : Bit(Item::Other)), group, hidden | panels_own, hidden | panels_own,
				shown ? 0 : hidden, (m.Read(group) & panels_own) != 0, group + 4}};

			// Only the second of the two boost groups draws the meter. Keep the awards.
			constexpr u32 boost = P.data + 0x66a610;
			const u32 picture = m.Object(boost + 8), track = m.Object(groups) + 5 * 16;
			const u32 node = m.Object(track + 8);
			if (m.Read(boost) == P.gauge_class + 0x20 && m.Read(boost + 4) == P.data + 0x66a3d0 &&
				m.Read(boost + 0x10) == 0x20004 && m.Read(track + 4) == P.data + 0x66a3fc &&
				picture && node && !m.Read(node) && m.Object(boost + 0x560) == node + 8 &&
				m.Object(node + 0x28) == boost + 0x20 && m.Object(node + 0x40) == picture &&
				m.Read(node + 0x44) == (P.data ? 0x1a6280 : 0x1a6290))
			{
				Frame frame{};
				const bool visible = m.Read<float>(picture + 0x1c) > 0;
				const Item item = visible && ReadBoost<P>(m, frame) ? Item::Energy : Item::Other;
				switches.push_back({Bit(item), track, hidden | panels_own, hidden | panels_own,
					visible ? 0 : hidden, (m.Read(track) & panels_own) != 0, track + 8});
			}
			return switches;
		}

		// Keep each film strip in one bitmap. Skip the transfer headers between
		// frames and check the complete set of indices and palettes before decoding.
		template <const Program& P, u32 start, int width, int height, int count, u32 crc>
		struct Strip
		{
			static constexpr int indices = width * height / 2;
			static constexpr int frame = indices + 64;

			static bool Gather(Bytes memory, Buffer& data)
			{
				constexpr u32 first = start + P.data, step = indices + 0x380;
				if (first + (count - 1) * step + frame + 128 > memory.size())
					return false;
				// The game transfers four-bit pixels as a rectangle of half the width and height.
				const Memory m{memory};
				for (int i = 0; i < count; i++)
				{
					const u32 rect = first + i * step - 0x30;
					if (m.Read(rect) != width / 2 || m.Read(rect + 4) != height / 2 || m.Read(rect + 8) != 0x52)
						return false;
				}
				data.resize(frame * count);
				for (int i = 0; i < count; i++)
				{
					const u8* pixels = &memory[first + i * step];
					std::memcpy(&data[i * frame], pixels, indices);
					std::memcpy(&data[i * frame + indices], pixels + indices + 128, 64);
				}
				return true;
			}

			static bool Draw(Bytes bytes, const Publish& publish)
			{
				if (bytes.size() != frame * count || Checksum(bytes) != crc)
					return false;
				std::vector<u32> strip;
				strip.reserve(width * height * count);
				const auto append = [&](const char*, int, int, int, const std::vector<u32>& pixels) {
					// The game draws additively on the tread. Make dark pixels
					// transparent for the panel's ordinary source-over drawing.
					for (int i = 0; i < width * height; i++)
					{
						const u32 p = pixels[i];
						const u32 light = (p >> 16) & 255;
						const u32 green = std::min(255u, ((p >> 8) & 255) * 2 + 32);
						const u32 blue = light > 170 ? (light - 170) * 3 : 0;
						strip.push_back((light << 24) | 0xff0000 | (green << 8) | blue);
					}
					return true;
				};
				constexpr const char* name = count == 30 ? "core" : count == 41 ? "edge" : "over";
				for (int i = 0; i < count; i++)
				{
					const Bytes image = bytes.subspan(i * frame, frame);
					// The transfer of the 128 by 32 overlay occupies disjoint blocks.
					// Decode a complete 64-row block and take just its upper half.
					Buffer padded;
					Bytes pixels = image.first(indices);
					if constexpr (height == 32)
					{
						padded.resize(indices * 2);
						std::memcpy(padded.data(), pixels.data(), indices);
						pixels = padded;
					}
					if (!Decode({name, width, 64, 4, Layout::Upload, 0, 0}, pixels, image.last(64), append))
						return false;
				}
				return publish(name, width, height * count, -1, strip);
			}

			static constexpr Drawing drawing{Gather, Draw};
		};

		// These move about in GS memory during a race, so they are read as the game keeps them for the transfer.
		template <const Program& P>
		constexpr Texture BURNOUT_3_TEXTURES[] = {
			{"speedo", 64, 32, 8, Layout::Upload, P.data + 0x742690, P.data + 0x742ee0, 0xb3b21645},
			{"tread", 64, 64, 4, Layout::Upload, P.data + 0x691790, P.data + 0x693810, 0x41e61cc7},
			{"core", 0, 0, 0, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &Strip<P, 0x694a10, 64, 64, 30, 0x6db94a99>::drawing},
			{"edge", 0, 0, 0, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &Strip<P, 0x6aa310, 128, 64, 41, 0xc3218edd>::drawing},
			{"over", 0, 0, 0, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &Strip<P, 0x6dc290, 128, 32, 20, 0x53a1ba5a>::drawing},
		};

		template <const Program& P>
		constexpr Panel PANEL = {.read = ReadBurnout3<P>, .memory = BURNOUT_3_TEXTURES<P>, .switches = Burnout3Switches<P>};
	} // namespace

	constexpr Panel Burnout3Panel = PANEL<US>;
	constexpr Panel Burnout3EuropePanel = PANEL<EUROPE>;
} // namespace GamePanels
