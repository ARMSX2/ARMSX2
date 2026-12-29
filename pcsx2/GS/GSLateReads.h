// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/GSLocalMemory.h"

#include <vector>

/// Late reads (GSHardwareDownloadMode::Asynchronous). A game that reads GS memory back does not wait for the GS thread:
/// it gets what the same read found some fields before. A copy belongs to one read and not to a place in GS memory,
/// because a game may read one place several times in a field, with other content each time.
///
/// The same read is the one of the same rectangle, buffer and format, with the same number among such reads of its field.
/// A game that follows something reads another rectangle in every field. Then it is the one with the same size, buffer and
/// format and the same number among those.
///
/// A read waits, as it does without the setting, when it has no copy from the last fields. It also waits when the GS had
/// drawn nothing under the last one: what the game reads there is its own upload, and only the newest one is right.
namespace GSLateReads
{
	/// How many fields old a copy may be.
	static constexpr u32 KEEP_FIELDS = 8;

	struct Read
	{
		GIFRegBITBLTBUF blit;
		GIFRegTRXPOS pos;
		GIFRegTRXREG reg;
		u32 number = 0; ///< among the reads of its field with this size, buffer and format
		u32 number_here = 0; ///< among those of this rectangle
		u32 field = 0; ///< the EE's
		bool drawn = false; ///< the GS had drawn under it
		std::vector<u8> bytes; ///< as they were at the read

		/// The bytes from and to `mem`, at the place that the registers name.
		void ReadFrom(const GSLocalMemory& mem);
		void WriteTo(GSLocalMemory& mem);
	};

	enum class Answer
	{
		Continued, ///< more of a read that has begun
		Given, ///< a read begins, and has a copy
		Wait, ///< a read begins, and has none: call TakeWaited() when the GS thread has done it
	};

	/// EE thread: the next `qwc` quadwords of the read that `read` describes, of the `left` that the EE has not taken yet.
	/// Sets the numbers of a read that begins.
	Answer Take(u8* mem, u32 qwc, u32 left, Read& read);
	void TakeWaited(u8* mem, u32 qwc);

	/// GS thread: this is the newest copy of its read now.
	void Publish(Read&& read);
	/// GS thread: forgets every copy (reset, savestate load, change of the setting). What the EE is taking stays.
	void Clear();
} // namespace GSLateReads
