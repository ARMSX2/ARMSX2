// SPDX-FileCopyrightText: 2026 PCSX2x6 contributors
// SPDX-License-Identifier: GPL-3.0+

// Arcade card reader emulation from PCSX2x6 (https://github.com/PS2Homebrew-arcade/pcsx2x6),
// contributed by Keropon (PCSX2x6 PR #169). Only reached while an arcade game runs
// (Arcade::IsActive(), common/ARCADE.h).

#pragma once

#include "common/Pcsx2Types.h"

#include <cstring>
#include <deque>
#include <iterator>
#include <string_view>
#include <vector>

// Namco IC card R/W on the EXCARD board (Super Dragon Ball Z NM00027, Tekken 5 NM00019/NM00026). Pure: bytes in,
// bytes out, no I/O, so it can be tested alone.
//   Host packet: 00 CMD LEN_hi LEN_lo payload[LEN] BCC   (BCC = XOR of all prior bytes)
//   Reply:       00 CMD LEN_hi LEN_lo ST_hi ST_lo data[LEN-2] BCC
// Card: 78 pages x 8 bytes; UID in page 0, title signature in page 4, serial in page 6.
// Protocol was extracted from a decompiled DBALOAD; mirrors the Namco IC R/W protocol as external 
// reader programs implement it.
namespace ACNamcoICCard
{
	static constexpr u32 PAGE = 8;
	static constexpr u32 PAGES = 78;
	static constexpr u32 CARD_SIZE = PAGE * PAGES;
	static constexpr u32 FIRST_WRITABLE_PAGE = 7; // pages 4-6 are factory data
	static constexpr u16 HANDLE = 0x0001;
	static constexpr u8 PRESENCE_QUERY = 0xA5; // external-reader sideband, never starts a game packet

	inline u8 Xor(const u8* p, size_t n)
	{
		u8 x = 0;
		for (size_t i = 0; i < n; i++)
			x ^= p[i];
		return x;
	}

	// Which game's card: they differ only in the page 4 title signature.
	enum class Title : u8
	{
		SDBZ, // 95 71 54 1x
		Tekken5, // Tekken 5 / 5.1 / DR: 76 50 99 rd, r = region, d = digit sum of page 4 bytes 4-7 mod 10
	};

	// Tekken 5's cabinet region comes from the dongle's PS2AC02 tag (JPN, EXP1, EXP2, EXP3); a card only
	// works in cabinets of the region it was issued for. The region a Tekken 5 card was issued for 
	// (page 4 = 76 50 99 rd), -1 when it isn't a Tekken 5 card.
	inline int Tekken5CardRegion(const std::vector<u8>& img)
	{
		if (img.size() < 5 * PAGE || img[4 * PAGE] != 0x76 || img[4 * PAGE + 1] != 0x50 || img[4 * PAGE + 2] != 0x99)
			return -1;
		const u8 r = img[4 * PAGE + 3] >> 4;
		return (r >= 1 && r <= 3) ? r - 1 : -1;
	}

	// Page 4 bytes 0-3 for a Tekken 5 card whose page 4 bytes 4-7 are 'info' (both big-endian).
	inline u32 Tekken5Signature(u32 info, u8 region = 0)
	{
		u32 sum = 0;
		for (u32 i = 0; i < 8; i++)
			sum += (info >> (i * 4)) & 0xF;
		static constexpr u32 r[4] = {0x10, 0x20, 0x30, 0x30}; // what the game expects per region
		return 0x76509900u | r[region & 3] | (sum % 10);
	}

	// A card the game accepts as unregistered (it formats it on first use).
	inline std::vector<u8> NewBlank(const u8 (&uid)[8], u32 serial, Title title = Title::SDBZ, u8 region = 0)
	{
		std::vector<u8> img(CARD_SIZE, 0);
		std::memcpy(img.data(), uid, 8);
		const u32 sig = (title == Title::Tekken5) ? Tekken5Signature(0, region) : 0x95715410u;
		for (u32 i = 0; i < 4; i++)
			img[4 * PAGE + i] = static_cast<u8>(sig >> (24 - i * 8)); // big-endian
		for (u32 i = 0; i < 4; i++)
			img[6 * PAGE + 4 + i] = static_cast<u8>(serial >> (24 - i * 8)); // big-endian
		return img;
	}

	// Up to two cards can sit on one reader at once (SDBZ's skill inheritance asks for two cards in the
	// same slot; Tekken 5 pairs two cards the same way). How the reader tells them apart is fixed by
	// the job tables both games share (SDBZ DBALOAD 0x3dfbb0.., Tekken 5 TE51 0x8ca2e8..):
	//  - REQUEST mode 1 opens every job, and the job before it ends with HALT, so mode 1 must reach
	//    halted cards too: it wakes them. The second card's read is the only REQUEST with mode 0 and
	//    runs right after the first card was HALTed, so mode 0 must leave halted cards out. A status
	//    other than 0 fails the job (step_request_recv 0x14fac0): it means no card answered.
	//  - ANTICOLLISION `pp pp` + 8-byte UID: pp 0 = any awake card (status 1 when more than one
	//    answers: the drivers count status+1 cards); pp 0x20 = the card with that UID (the write jobs
	//    pass the target card's own UID; its reply UID is what they SELECT and write to).
	//  - SELECT returns the card's handle; HALT, READ/WRITE_PAGES address the card by it.
	// Cards answer in the order they were put on the reader; the games don't depend on the order.
	struct Card
	{
		std::vector<u8> data; // CARD_SIZE bytes, UID in page 0
		bool halted = false;
		bool dirty = false; // the game wrote the card; the owner saves it and clears this
	};

	struct Reader
	{
		static constexpr u32 MAX_CARDS = 2;
		std::vector<Card> cards; // on the reader, in the order they were put on it
		std::vector<u8> rx;
		int selected = -1; // index into cards

		static u16 Handle(size_t i) { return static_cast<u16>(HANDLE + i); }

		static void Reply(std::deque<u8>& out, u8 cmd, u16 st, const u8* data = nullptr, size_t len = 0)
		{
			std::vector<u8> r = {0x00, cmd, static_cast<u8>((len + 2) >> 8), static_cast<u8>(len + 2),
				static_cast<u8>(st >> 8), static_cast<u8>(st)};
			if (len)
				r.insert(r.end(), data, data + len);
			r.push_back(Xor(r.data(), r.size()));
			out.insert(out.end(), r.begin(), r.end());
		}

		// The 7-byte form MNCARDIF stops reading at: the game sees a failed step and retries.
		static void Error(std::deque<u8>& out)
		{
			static constexpr u8 e[] = {0xFF, 0x01, 0x00, 0x02, 0x00, 0x01, 0xFF ^ 0x01 ^ 0x02 ^ 0x01};
			out.insert(out.end(), std::begin(e), std::end(e));
		}

		// The selected card, if the packet's handle (first two payload bytes) is its handle.
		Card* Addressed(const u8* p, u32 n)
		{
			if (selected < 0 || n < 2 || ((p[0] << 8) | p[1]) != Handle(selected))
				return nullptr;
			return &cards[selected];
		}

		Card* Pages(const u8* p, u32 n, u32& start, u32& count)
		{
			Card* c = (n >= 6) ? Addressed(p, n) : nullptr;
			if (!c)
				return nullptr;
			start = (p[2] << 8) | p[3];
			count = (p[4] << 8) | p[5];
			return (count > 0 && start + count <= PAGES) ? c : nullptr;
		}

		void Command(std::deque<u8>& out, u8 cmd, const u8* p, u32 n)
		{
			switch (cmd)
			{
				case 0x10: // RW_POLING
				case 0x11: // CHG_SETTING
				case 0x14: // RF_ON
				case 0x16: // RW_RESET
					return Reply(out, cmd, 0);
				case 0x15: // RF_OFF
					selected = -1;
					return Reply(out, cmd, 0);
				case 0x27: // HALT: the game ignores the status (step_recv_status_only 0x14f430)
					if (Card* c = Addressed(p, n))
						c->halted = true;
					selected = -1;
					return Reply(out, cmd, 0);
				case 0x20: // REQUEST mode
				{
					const bool wake = n >= 2 && ((p[0] << 8) | p[1]) == 1;
					bool any = false;
					for (Card& c : cards)
					{
						c.halted &= !wake;
						any |= !c.halted;
					}
					return Reply(out, cmd, any ? 0 : 1);
				}
				case 0x21: // ANTICOLLISION pp + UID mask -> UID of an answering card
				{
					if (n < 10)
						return Error(out);
					const bool masked = ((p[0] << 8) | p[1]) != 0;
					const Card* first = nullptr;
					u16 answering = 0;
					for (const Card& c : cards)
					{
						if (!c.halted && (!masked || std::memcmp(c.data.data(), p + 2, 8) == 0))
						{
							first = first ? first : &c;
							answering++;
						}
					}
					if (!first)
						return Error(out);
					return Reply(out, cmd, answering > 1 ? 1 : 0, first->data.data(), PAGE);
				}
				case 0x22: // SELECT UID -> handle
				{
					for (size_t i = 0; n >= 8 && i < cards.size(); i++)
					{
						if (!cards[i].halted && std::memcmp(p, cards[i].data.data(), 8) == 0)
						{
							selected = static_cast<int>(i);
							const u8 data[8] = {static_cast<u8>(Handle(i) >> 8), static_cast<u8>(Handle(i))};
							return Reply(out, cmd, 0, data, sizeof(data));
						}
					}
					return Error(out);
				}
				case 0x34: // READ_PAGES
				{
					u32 start, count;
					const Card* c = Pages(p, n, start, count);
					if (!c)
						return Error(out);
					return Reply(out, cmd, 0, &c->data[start * PAGE], count * PAGE);
				}
				case 0x35: // WRITE_PAGES
				{
					u32 start, count;
					Card* c = Pages(p, n, start, count);
					if (!c || n < 6 + count * PAGE)
						return Error(out);
					if (start < FIRST_WRITABLE_PAGE)
						return Reply(out, cmd, 2); // factory pages stay as issued
					std::memcpy(&c->data[start * PAGE], p + 6, count * PAGE);
					c->dirty = true;
					return Reply(out, cmd, 0);
				}
				case 0x24: // READ one page (Tekken 5): handle, u16 page, 4 pad
				{
					const Card* c = (n >= 4) ? Addressed(p, n) : nullptr;
					const u32 page = c ? (p[2] << 8) | p[3] : PAGES;
					if (page >= PAGES)
						return Error(out);
					return Reply(out, cmd, 0, &c->data[page * PAGE], PAGE);
				}
				case 0x25: // WRITE one page (Tekken 5): handle, u32 page, 8 data bytes, 2 pad
				{
					Card* c = (n >= 14) ? Addressed(p, n) : nullptr;
					const u32 page = c ? (p[2] << 24) | (p[3] << 16) | (p[4] << 8) | p[5] : PAGES;
					if (page >= PAGES)
						return Error(out);
					if (page < FIRST_WRITABLE_PAGE)
						return Reply(out, cmd, 2);
					std::memcpy(&c->data[page * PAGE], p + 6, PAGE);
					c->dirty = true;
					return Reply(out, cmd, 0);
				}
				default: // AUTH, READ, DECREMENT, ...: in the table, never sent by the games
					return Error(out);
			}
		}

		// Takes one byte from the host. Returns the command once a whole packet was
		// answered, -1 while a packet is incomplete, -2 for a packet with a bad BCC
		// (dropped: MNCARDIF times out and retries).
		int Feed(u8 b, std::deque<u8>& out)
		{
			if (rx.empty() && b != 0x00)
				return -1; // resync on garbage
			rx.push_back(b);
			if (rx.size() < 4)
				return -1;
			const u32 n = (rx[2] << 8) | rx[3];
			if (rx.size() < 4 + n + 1)
				return -1;
			const int cmd = (Xor(rx.data(), rx.size()) == 0) ? rx[1] : -2;
			if (cmd >= 0)
				Command(out, rx[1], rx.data() + 4, n);
			rx.clear();
			return cmd;
		}
	};
} // namespace ACNamcoICCard
