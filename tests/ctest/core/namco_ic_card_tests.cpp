// SPDX-FileCopyrightText: 2026 PCSX2x6 contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DEV9/ACNamcoICCard.h"

#include <gtest/gtest.h>

using namespace ACNamcoICCard;

// Sends one host packet (00 CMD LEN payload BCC) and returns the reader's reply.
static std::vector<u8> Send(Reader& r, u8 cmd, std::vector<u8> payload, bool corrupt = false)
{
	std::vector<u8> pkt = {0x00, cmd, static_cast<u8>(payload.size() >> 8), static_cast<u8>(payload.size())};
	pkt.insert(pkt.end(), payload.begin(), payload.end());
	pkt.push_back(Xor(pkt.data(), pkt.size()) ^ (corrupt ? 0xff : 0));
	std::deque<u8> out;
	int got = -1;
	for (u8 b : pkt)
		got = r.Feed(b, out);
	EXPECT_EQ(got, corrupt ? -2 : cmd);
	return {out.begin(), out.end()};
}

static u16 Status(const std::vector<u8>& reply)
{
	EXPECT_GE(reply.size(), 7u);
	EXPECT_EQ(Xor(reply.data(), reply.size()), 0); // MNCARDIF checks the whole reply XORs to 0
	return static_cast<u16>((reply[4] << 8) | reply[5]);
}

static const u8 UID[8] = {0x04, 1, 2, 3, 4, 5, 6, 7};

TEST(NamcoICCard, InitWithoutCard)
{
	Reader r;
	for (u8 cmd : {0x10, 0x14})
		EXPECT_EQ(Status(Send(r, cmd, {})), 0);
	EXPECT_EQ(Status(Send(r, 0x11, {0, 6, 0, 0, 0, 0, 0, 0})), 0);
	EXPECT_EQ(Status(Send(r, 0x20, std::vector<u8>(8))), 1); // REQUEST: no tag
	const std::vector<u8> anticoll = Send(r, 0x21, std::vector<u8>(16));
	EXPECT_EQ(anticoll.size(), 7u); // short FF 01 error form
	EXPECT_EQ(anticoll[0], 0xFF);
	EXPECT_EQ(Xor(anticoll.data(), anticoll.size()), 0);
}

TEST(NamcoICCard, ReadAndWriteJob)
{
	Reader r;
	r.cards = {{NewBlank(UID, 12345678)}};

	EXPECT_EQ(Status(Send(r, 0x20, std::vector<u8>(8))), 0);
	const std::vector<u8> anticoll = Send(r, 0x21, std::vector<u8>(16));
	ASSERT_EQ(anticoll.size(), 15u);
	const std::vector<u8> uid(anticoll.begin() + 6, anticoll.begin() + 14);
	EXPECT_EQ(std::memcmp(uid.data(), UID, 8), 0);

	const std::vector<u8> sel = Send(r, 0x22, uid);
	ASSERT_EQ(sel.size(), 15u);
	EXPECT_EQ(Status(sel), 0);
	const u8 h0 = sel[6], h1 = sel[7];

	// The game's read job: pages 4-33, 34-63, 64-77.
	const std::vector<u8> rd = Send(r, 0x34, {h0, h1, 0, 4, 0, 30, 0, 0});
	ASSERT_EQ(rd.size(), 7u + 30 * PAGE);
	EXPECT_EQ(Status(rd), 0);
	EXPECT_EQ(rd[6], 0x95); // title signature at the start of page 4
	EXPECT_EQ(rd[7], 0x71);
	EXPECT_EQ(rd[6 + 2 * PAGE + 4], 12345678 >> 24); // serial, big-endian, page 6 bytes 4-7
	EXPECT_EQ(Send(r, 0x34, {h0, h1, 0, 64, 0, 14, 0, 0}).size(), 7u + 14 * PAGE);
	EXPECT_EQ(Send(r, 0x34, {h0, h1, 0, 64, 0, 15, 0, 0}).size(), 7u); // past the last page

	// Write job: game data from page 7 on; factory pages are refused.
	std::vector<u8> wr = {h0, h1, 0, 7, 0, 1};
	wr.insert(wr.end(), {1, 2, 3, 4, 5, 6, 7, 8, 0, 0});
	EXPECT_EQ(Status(Send(r, 0x35, wr)), 0);
	EXPECT_TRUE(r.cards[0].dirty);
	EXPECT_EQ(r.cards[0].data[7 * PAGE + 7], 8);
	wr[3] = 4;
	EXPECT_EQ(Status(Send(r, 0x35, wr)), 2);
	EXPECT_EQ(r.cards[0].data[4 * PAGE], 0x95);

	// HALT deselects: page access needs a new SELECT.
	EXPECT_EQ(Status(Send(r, 0x27, {h0, h1, 0, 0, 0, 0, 0, 0})), 0);
	EXPECT_EQ(Send(r, 0x34, {h0, h1, 0, 4, 0, 1, 0, 0}).size(), 7u);
}

TEST(NamcoICCard, Tekken5WritePage)
{
	Reader r;
	r.cards = {{NewBlank(UID, 12345678, Title::Tekken5)}};
	Send(r, 0x20, std::vector<u8>(8));
	Send(r, 0x22, std::vector<u8>(UID, UID + 8));

	// Captured from Tekken 5 DR's CARD OPTIONS write/read test: random bytes to the last page.
	const std::vector<u8> wr = {0, 1, 0, 0, 0, 0x4D, 0x13, 0x9A, 0x90, 0x7E, 0xD7, 0x43, 0xBE, 0x69, 0, 0};
	EXPECT_EQ(Status(Send(r, 0x25, wr)), 0);
	EXPECT_TRUE(r.cards[0].dirty);
	const std::vector<u8> rd = Send(r, 0x24, {0, 1, 0, 0x4D, 0, 0, 0, 0}); // and its read-back
	ASSERT_EQ(rd.size(), 7u + PAGE);
	EXPECT_EQ(Status(rd), 0);
	EXPECT_EQ(std::memcmp(&rd[6], &wr[6], PAGE), 0);
	EXPECT_EQ(Send(r, 0x24, {0, 1, 0, PAGES, 0, 0, 0, 0}).size(), 7u);

	std::vector<u8> factory = wr;
	factory[5] = 4;
	EXPECT_EQ(Status(Send(r, 0x25, factory)), 2);
	factory[5] = PAGES;
	EXPECT_EQ(Send(r, 0x25, factory).size(), 7u);
}

TEST(NamcoICCard, BadChecksumIsDropped)
{
	Reader r;
	EXPECT_TRUE(Send(r, 0x10, {}, true).empty());
	EXPECT_EQ(Status(Send(r, 0x10, {})), 0); // and the next packet still frames
}

TEST(NamcoICCard, Tekken5BlankCard)
{
	const std::vector<u8> img = NewBlank(UID, 12345678, Title::Tekken5);
	ASSERT_EQ(img.size(), CARD_SIZE);
	static constexpr u8 sig[4] = {0x76, 0x50, 0x99, 0x10};
	EXPECT_EQ(std::memcmp(&img[4 * PAGE], sig, 4), 0);
	EXPECT_EQ(img[6 * PAGE + 4], 0x00); // 12345678 = 0x00BC614E, big-endian
	EXPECT_EQ(img[6 * PAGE + 7], 0x4E);
	for (u32 i = 7 * PAGE; i < 23 * PAGE; i++) // pages 7-22 zero = blank
		EXPECT_EQ(img[i], 0) << i;

	// Check digit: sum of the hex digits of page 4 bytes 4-7, mod 10.
	EXPECT_EQ(Tekken5Signature(0x00000000), 0x76509910u);
	EXPECT_EQ(Tekken5Signature(0x12345678), 0x76509916u); // 36 % 10
	EXPECT_EQ(Tekken5Signature(0xFFFFFFFF), 0x76509910u); // 120 % 10

	// Export cabinets (dongle PS2AC02 tag EXP1/EXP2/EXP3) want their own region bits.
	EXPECT_EQ(Tekken5Signature(0x12345678, 1), 0x76509926u);
	EXPECT_EQ(Tekken5Signature(0, 2), 0x76509930u);
	EXPECT_EQ(Tekken5Signature(0, 3), 0x76509930u);
	EXPECT_EQ(NewBlank(UID, 1, Title::Tekken5, 0)[4 * PAGE + 3], 0x10);
	EXPECT_EQ(NewBlank(UID, 1, Title::Tekken5, 1)[4 * PAGE + 3], 0x20);
	EXPECT_EQ(NewBlank(UID, 1, Title::Tekken5, 2)[4 * PAGE + 3], 0x30);
	for (u8 r = 0; r < 3; r++)
		EXPECT_EQ(Tekken5CardRegion(NewBlank(UID, 1, Title::Tekken5, r)), r);
	EXPECT_EQ(Tekken5CardRegion(NewBlank(UID, 1)), -1); // SDBZ
}

// The jobs SDBZ runs (DBALOAD step tables 0x3dfc80 detect, 0x3dfbe0 read, 0x3dfc30 write) with two
// cards on the reader, as its skill inheritance does: REQUEST mode = card index ^ 1 for reads, 1 otherwise;
// ANTICOLLISION pp 0 with no UID, or pp 0x20 with the target card's UID for writes; every job ends with HALT.
struct Job
{
	u16 count = 0; // ANTICOLLISION status + 1, as step_anticollision_recv stores it
	std::vector<u8> uid;
	u8 h0 = 0, h1 = 0;
};

static bool Open(Reader& r, Job& j, u16 mode, const u8* target = nullptr)
{
	if (Status(Send(r, 0x20, {static_cast<u8>(mode >> 8), static_cast<u8>(mode), 0, 0, 0, 0, 0, 0})) != 0)
		return false; // step_request_recv: any other status fails the job
	std::vector<u8> anti = {0, static_cast<u8>(target ? 0x20 : 0)};
	anti.insert(anti.end(), target ? target : UID, (target ? target : UID) + 8);
	if (!target)
		std::fill(anti.begin() + 2, anti.end(), u8{0});
	anti.insert(anti.end(), 6, u8{0});
	const std::vector<u8> a = Send(r, 0x21, anti);
	if (a.size() != 15 || Status(a) > 1)
		return false;
	j.count = Status(a) + 1;
	j.uid.assign(a.begin() + 6, a.begin() + 14);
	const std::vector<u8> s = Send(r, 0x22, j.uid);
	if (s.size() != 15 || Status(s) != 0)
		return false;
	j.h0 = s[6];
	j.h1 = s[7];
	return true;
}

static void Halt(Reader& r, const Job& j)
{
	Send(r, 0x27, {j.h0, j.h1, 0, 0, 0, 0, 0, 0});
}

TEST(NamcoICCard, TwoCardsOnOneReader)
{
	static const u8 UID2[8] = {0x04, 9, 9, 9, 9, 9, 9, 9};
	Reader r;
	r.cards = {{NewBlank(UID, 11111111)}, {NewBlank(UID2, 22222222)}};

	// Detect: two cards answer.
	Job d;
	ASSERT_TRUE(Open(r, d, 1));
	EXPECT_EQ(d.count, 2);
	Halt(r, d);

	// Read card 0, then card 1: two different cards.
	Job c0, c1;
	ASSERT_TRUE(Open(r, c0, 1));
	EXPECT_EQ(c0.count, 2);
	EXPECT_EQ(Send(r, 0x34, {c0.h0, c0.h1, 0, 6, 0, 1, 0, 0})[6 + 7], 11111111 & 0xff);
	Halt(r, c0);
	ASSERT_TRUE(Open(r, c1, 0));
	EXPECT_NE(c0.uid, c1.uid);
	EXPECT_EQ(Send(r, 0x34, {c1.h0, c1.h1, 0, 6, 0, 1, 0, 0})[6 + 7], 22222222 & 0xff);
	Halt(r, c1);

	// Both halted: mode 0 finds nobody, the next detect (mode 1) finds both again.
	Job none;
	EXPECT_FALSE(Open(r, none, 0));
	ASSERT_TRUE(Open(r, d, 1));
	EXPECT_EQ(d.count, 2);
	Halt(r, d);

	// Write each card by its UID: the data lands on that card only.
	for (const Job* c : {&c1, &c0})
	{
		Job w;
		ASSERT_TRUE(Open(r, w, 1, c->uid.data()));
		EXPECT_EQ(w.uid, c->uid);
		std::vector<u8> wr = {w.h0, w.h1, 0, 7, 0, 1, c->uid[1], 0, 0, 0, 0, 0, 0, 0, 0, 0};
		EXPECT_EQ(Status(Send(r, 0x35, wr)), 0);
		Halt(r, w);
	}
	EXPECT_EQ(r.cards[0].data[7 * PAGE], UID[1]);
	EXPECT_EQ(r.cards[1].data[7 * PAGE], UID2[1]);
	EXPECT_TRUE(r.cards[0].dirty && r.cards[1].dirty);

	// A UID that isn't on the reader: nobody answers.
	static const u8 GONE[8] = {0x04, 7, 7, 7, 7, 7, 7, 7};
	EXPECT_FALSE(Open(r, none, 1, GONE));
}

TEST(NamcoICCard, OneCardHaltedThenRead)
{
	// One card: detect halts it, the read job (mode 1) wakes it again; a mode 0 job after a HALT finds none.
	Reader r;
	r.cards = {{NewBlank(UID, 12345678)}};
	Job d;
	ASSERT_TRUE(Open(r, d, 1));
	EXPECT_EQ(d.count, 1);
	Halt(r, d);
	Job none;
	EXPECT_FALSE(Open(r, none, 0));
	ASSERT_TRUE(Open(r, d, 1));
	EXPECT_EQ(d.count, 1);
}
