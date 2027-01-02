// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Defs.h"

#include <cstddef>
#include <deque>
#include <memory>
#include <span>
#include <vector>

/// A hardware MPEG-2 decoder, as HLE/Movie.cpp needs it: progressive or interlaced frame pictures, 8-bit 4:2:0.
class MovieDecoder
{
public:
	/// A finished picture. The memory stays the decoder's, and is valid until Release().
	struct Picture
	{
		const u8* luma;
		const u8* chroma; // interleaved, Cb first
		int stride; // of both
		int height;
		s64 id; // as given to Send()
		void* handle;

		// x and y are pixel coordinates of a complete, aligned 16x16 macroblock.
		void CopyBlock(int x, int y, u8* out) const;
	};

	enum class Result
	{
		Ok,
		Again, // no room: take pictures out, then send the same data again
		Error, // discard the decoder without committing the picture
		Unsupported, // give up on this stream
	};

	virtual ~MovieDecoder() = default;

	// NV12 has a full luma plane followed by half as many rows of interleaved chroma.
	static constexpr bool ValidLayout(u32 width, u32 height, u32 format, u32 stride, u32 rows, size_t bytes)
	{
		return width && height && format == 0 && stride >= width && rows >= height &&
		       !(stride & 1) && !(rows & 1) && bytes / stride >= static_cast<u64>(rows) * 3 / 2;
	}

	static bool Available();

	/// The decoder of this device, or null.
	static std::unique_ptr<MovieDecoder> Open(int width, int height);

	// Only a stateless backend can retain its sequence when an input refill goes through the guest.
	bool Skip(int picture_type);
	bool MissingReference(int picture_type) const;

	// Returns the coded picture length. Zero leaves output untouched and the caller discards this decoder.
	size_t Decode(std::span<const u8> input, int width, int height, std::span<u8> output);

private:
	struct Pending
	{
		s64 id;
		int type;
		std::vector<u8> data;
		std::vector<u8> pixels;
	};
	std::deque<Pending> m_pending;
	s64 m_next_id = 1;
	int m_references = 0;
	bool m_drained = false;

#if defined(__linux__) && !defined(__ANDROID__)
	static bool HasV4L2();
	static std::unique_ptr<MovieDecoder> OpenV4L2(int width, int height);
#endif
	virtual bool NeedsLookahead() const { return true; }
	/// One coded picture with the headers in front of it. The data is copied.
	virtual Result Send(const u8* data, size_t size, s64 id) = 0;
	/// No more pictures follow: the ones held back for reordering may come out.
	virtual bool SendEnd() = 0;
	/// The next picture in display order, if one is ready. Does not wait.
	virtual Result Get(Picture* picture) = 0;
	virtual bool Release(Picture* picture) = 0;
};
