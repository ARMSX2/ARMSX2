// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GS/GSLateReads.h"

#include <algorithm>
#include <cstring>
#include <mutex>

namespace GSLateReads
{
	static std::mutex s_mutex;
	static std::vector<Read> s_copies; // the newest of each read
	static std::vector<Read> s_begun; // the reads of the EE's field so far, without their bytes
	static Read s_current; // what the game is taking now, and how much of it it has
	static size_t s_taken = 0;

	static bool SamePlace(const Read& a, const Read& b)
	{
		return a.blit.SBP == b.blit.SBP && a.blit.SBW == b.blit.SBW && a.blit.SPSM == b.blit.SPSM && a.reg.U64 == b.reg.U64;
	}

	static std::vector<Read>::iterator FindCopy(const Read& read)
	{
		return std::find_if(s_copies.begin(), s_copies.end(),
			[&read](const Read& c) { return c.number == read.number && SamePlace(c, read); });
	}

	static void Hand(u8* mem, u32 qwc)
	{
		const size_t size = std::min<size_t>(static_cast<size_t>(qwc) * 16, s_current.bytes.size() - s_taken);
		if (size > 0)
			std::memcpy(mem, s_current.bytes.data() + s_taken, size);
		s_taken += size;
	}
} // namespace GSLateReads

void GSLateReads::Read::ReadFrom(const GSLocalMemory& mem)
{
	const int size = (reg.RRW * reg.RRH * GSLocalMemory::m_psm[blit.SPSM].trbpp + 7) / 8;
	int x = pos.SSAX, y = pos.SSAY;
	bytes.resize(size + 16); // some formats write past the end
	mem.ReadImageX(x, y, bytes.data(), size, blit, pos, reg);
	bytes.resize(size);
}

void GSLateReads::Read::WriteTo(GSLocalMemory& mem)
{
	GIFRegBITBLTBUF to = {};
	to.DBP = blit.SBP;
	to.DBW = blit.SBW;
	to.DPSM = blit.SPSM;
	GIFRegTRXPOS at = {};
	at.DSAX = pos.SSAX;
	at.DSAY = pos.SSAY;
	int x = at.DSAX, y = at.DSAY;
	GSLocalMemory::m_psm[to.DPSM].wi(mem, x, y, bytes.data(), static_cast<int>(bytes.size()), to, at, reg);
}

GSLateReads::Answer GSLateReads::Take(u8* mem, u32 qwc, Read& read)
{
	const std::lock_guard lock(s_mutex);
	if (s_taken < s_current.bytes.size() && s_current.blit.U64 == read.blit.U64 && s_current.pos.U64 == read.pos.U64 &&
		s_current.reg.U64 == read.reg.U64)
	{
		Hand(mem, qwc);
		return Answer::Continued;
	}

	if (!s_begun.empty() && s_begun.front().field != read.field)
		s_begun.clear();
	read.number = static_cast<u32>(std::count_if(s_begun.begin(), s_begun.end(), [&read](const Read& r) { return SamePlace(r, read); }));
	s_begun.push_back(read);
	s_current = read;
	s_taken = 0;

	std::erase_if(s_copies, [&read](const Read& c) { return read.field - c.field > KEEP_FIELDS; });
	const auto copy = FindCopy(read);
	if (copy == s_copies.end() || !copy->drawn)
		return Answer::Wait;
	s_current.bytes = copy->bytes;
	Hand(mem, qwc);
	return Answer::Given;
}

void GSLateReads::TakeWaited(u8* mem, u32 qwc)
{
	const std::lock_guard lock(s_mutex);
	if (const auto copy = FindCopy(s_current); copy != s_copies.end() && copy->field == s_current.field)
		s_current.bytes = copy->bytes;
	Hand(mem, qwc);
}

void GSLateReads::Publish(Read&& read)
{
	const std::lock_guard lock(s_mutex);
	if (const auto copy = FindCopy(read); copy == s_copies.end())
		s_copies.push_back(std::move(read));
	else if (static_cast<s32>(read.field - copy->field) >= 0)
		*copy = std::move(read);
}

void GSLateReads::Clear()
{
	const std::lock_guard lock(s_mutex);
	s_copies.clear();
	s_begun.clear();
	s_current = {};
	s_taken = 0;
}
