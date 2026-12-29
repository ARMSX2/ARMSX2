// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/Renderers/Common/GSVertex.h"

#include <cstddef>
#include <vector>

/// A line draw as rectangles over exactly the pixels the GS lights (GSLineWalk.h): one rectangle
/// per run of pixels that share a minor coordinate, a colour and a fog value.
///
/// Colour and fog are flat within a run, taken from the exact gradient at the pixel and floored,
/// as the software scanline stores them. Depth and texture coordinates are the line's values at
/// each rectangle corner's own position. With aa1 set, the walk is the antialiased one: two pixels
/// per step, each carrying the GS's coverage as its alpha, so runs only merge where the coverage
/// holds.
///
/// The rectangles are four vertices each, corners in the order (major lo, minor lo),
/// (major hi, minor lo), (major lo, minor hi), (major hi, minor hi), with absolute 16-bit
/// positions. Pixels whose corners would not fit in 16 bits are dropped.
namespace GSLineRuns
{
	/// One rectangle is four vertices indexed 16-bit, so this many of them is the ceiling.
	inline constexpr u32 MAX_RECTS = 0x10000 / 4;

	struct Input
	{
		const GSVertex* vertices;
		const u16* indices; ///< two per line
		u32 line_count;
		int ofx; ///< XYOFFSET, 1/16 pixel
		int ofy;
		bool flat; ///< every pixel takes the second vertex's colour (IIP off)
		bool fog; ///< FGE
		bool abe; ///< ABE, which decides where AA1 coverage replaces the alpha
		bool aa1;
		u32 depth_base = 0; ///< taken off every depth ConvertQuads() writes (GSDepthWindow.h)
	};

	enum class Outcome
	{
		Converted, ///< dst holds `rects` rectangles.
		NothingLit, ///< No line in the draw lights a pixel.
		GroupEmpty, ///< A group of the draw list would have no rectangle.
		TooMany, ///< Past MAX_RECTS; `rects` is how many the draw needs.
	};

	struct Result
	{
		Outcome outcome;
		u32 rects;
	};

	/// The number of rectangles dst must hold for Convert(). Cheap: no line is walked.
	u32 Capacity(const Input& in);

	/// Writes the draw's rectangles to dst. `groups`, when not null, holds the line count of each
	/// group of the full-barrier draw list; on Converted it is rewritten to each group's rectangle
	/// count, and otherwise it is left alone. dst is scratch on any outcome but Converted.
	Result Convert(const Input& in, GSVertex* dst, std::vector<size_t>* groups);

	/// The line rule's road (tfx.glsl, VS_EXPAND_LINE_RULE and PS_LINE_RULE): one quad a line over
	/// the pixels the line can light, and a record from which the pixel program decides per pixel
	/// whether the walk lights it, and its colour, fog and AA1 coverage, in the same integers as
	/// Convert(). Depth and texture coordinates are the line's values at the quad's two major-axis
	/// edges, interpolated across the quad, where Convert() interpolates them across each run.
	///
	/// Three vertex slots a line, read by the vertex program from the vertex buffer:
	///
	/// - slots 0 and 1, the quad's low and high major-axis edge, as a GSVertex: ST and Q as the line
	///   has them there; Z, U and V rounded as Convert() rounds them but not clamped, as floats in the
	///   Z, RGBA and FOG words, so a line that ends on depth 0 or texel 0 keeps its slope (the
	///   pipeline clamps depth instead of clipping it, VSExpand::LineRule); XY the
	///   quad's corner (slot 0 the low X and Y, slot 1 the high); UV the corner's major and minor
	///   coordinate relative to the first pixel, in pixels (int16 each), which the pixel program
	///   gets back interpolated and rounds to its own pixel.
	/// - slot 2, the record: QuadRecord's eight words.
	///
	/// A line that lights nothing keeps its three slots, with a quad of no area, so the line count
	/// of each group of the full-barrier draw list stays the quad count.
	namespace QuadRecord
	{
		/// Word 0: the first pixel, major coordinate (int16) | minor coordinate << 16 (int16),
		///         relative to XYOFFSET.
		/// Word 1: N, the last step's index (16 bits) | the flags below | kf << 24 (int8), the first
		///         pixel's major offset from the first vertex, 1/16 pixel, the sign of the major delta
		///         folded in.
		/// Word 2: Plo = ceil((-16 den - D0) / 32): the walk's pixel at step n after j moves along the
		///         minor axis is lit when 0 <= n dmin - j den - Plo < den.
		/// Word 3: dmin, the minor-axis delta, 1/16 pixel, signed.
		/// Word 4: den = |major-axis delta|, 1/16 pixel (16 bits) | fog0 << 16 | fog1 << 24.
		/// Word 5: RGBA at the first vertex (the second vertex's when the colour does not vary).
		/// Word 6: RGBA at the second vertex.
		/// Word 7: D0, the decision value at the first pixel (AA1 coverage only).
		inline constexpr u32 X_MAJOR = 1u << 16;
		inline constexpr u32 MAJOR_NEGATIVE = 1u << 17;
		inline constexpr u32 AA1 = 1u << 18;
		inline constexpr u32 ABE = 1u << 19;
	} // namespace QuadRecord

	inline constexpr u32 QUAD_SLOTS = 3;

	/// The device's fixed quad index buffer holds this many quads (GSDevice::EXPAND_BUFFER_SIZE).
	inline constexpr u32 MAX_QUADS = 16383;

	enum class QuadOutcome
	{
		Converted, ///< dst holds QUAD_SLOTS slots a line.
		NothingLit, ///< No line in the draw lights a pixel.
		TooMany, ///< Past MAX_QUADS lines.
	};

	/// Writes QUAD_SLOTS * in.line_count vertices to dst.
	QuadOutcome ConvertQuads(const Input& in, GSVertex* dst);
} // namespace GSLineRuns
