// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Defs.h"

#include <cstddef>
#include <memory>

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
	};

	enum class Result
	{
		Ok,
		Again, // no room: take pictures out, then send the same data again
		Error, // this picture is lost, the next one may work
		Unsupported, // give up on this stream
	};

	virtual ~MovieDecoder() = default;

	/// The decoder of this device, or null.
	static std::unique_ptr<MovieDecoder> Open(int width, int height);

	virtual const char* GetName() const = 0;

	/// One coded picture with the headers in front of it. The data is copied.
	virtual Result Send(const u8* data, size_t size, s64 id) = 0;
	/// No more pictures follow: the ones held back for reordering may come out.
	virtual void SendEnd() = 0;
	/// The next picture in display order, if one is ready. Does not wait.
	virtual bool Get(Picture* picture) = 0;
	virtual void Release(Picture* picture) = 0;
	/// Forgets everything that was sent. The next picture has to be an I picture with its sequence header.
	virtual void Flush() = 0;
};
