// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Where an AA1 triangle's widened band is allowed to land.
//
// AA1 widens each of a triangle's three sides by one pixel -- along Y for sides
// closer to the X axis than 45 degrees, along X for the steeper ones -- and ramps
// the coverage from full on the original side to zero on the new outer one. So a
// vertical side puts its zero-coverage column one pixel OUTSIDE the primitive's own
// x extent, exactly as a horizontal side puts its zero-coverage row one pixel above
// or below the y extent.
//
// The rasterizer bounded the two axes differently: the y bound was widened by a
// pixel and the x bound was not, under a comment saying the x rule had been picked
// arbitrarily because the hardware's behaviour was unknown. It is known now. A
// console capture of a right triangle with a vertical left side draws that column,
// at coverage zero, on every row of the side; our arm drew nothing there at all.
//
// The cases below are that capture's own geometry, and the expectations are the
// pixels it read back.
//
// The rasterizer is per-architecture, so this rides ARCH_ARM64 like its siblings.

#include "common/Pcsx2Defs.h"

#ifdef ARCH_ARM64

#include "GS/Renderers/SW/GSRasterizer.h"
#include "GS/Renderers/SW/GSVertexSW.h"
#include "GS/Renderers/SW/GSScanlineEnvironment.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

namespace
{
struct EdgePixel
{
	int x;
	int y;
	u32 cov;   // the 16-bit coverage the edge walk stores in scan.p.U32[0]
	u32 alpha; // what the scanline makes of it: cov >> 9, the GS's 0..128 range
};

std::vector<EdgePixel>* g_edges = nullptr;
int g_spans = 0;
int g_span_pixels = 0;

// What the rasterizer says it drew, asked for twice.
int g_counted = 0;
int g_counted_again = 0;

// The edge walk hands over references into the buffer it fills from the start, so the
// distance from the first one drawn is how much of the buffer a primitive used.
const GSVertexSW* g_first_entry = nullptr;
int g_entries_used = 0;

void RecordEdge(int pixels, int left, int top, const GSVertexSW& scan, GSScanlineLocalData&)
{
	if (!g_first_entry)
		g_first_entry = &scan;
	g_entries_used = std::max(g_entries_used, static_cast<int>(&scan - g_first_entry) + 1);

	const u32 cov = scan.p.U32[0];
	for (int i = 0; i < pixels; i++)
		g_edges->push_back({left + i, top, cov, cov >> 9});
}

void RecordSpan(int pixels, int, int, const GSVertexSW&, GSScanlineLocalData&)
{
	g_spans++;
	g_span_pixels += pixels;
}

void NoSetup(const GSVertexSW*, const u16*, const GSVertexSW&, GSScanlineLocalData&) {}

// Run one AA1 primitive through the real rasterizer, on one worker, and collect what
// its edge walk emitted. Nothing here compiles a scanline: the callbacks stand in for the
// generated code, so what is under test is the walk's own geometry.
template <int N>
std::vector<EdgePixel> EdgePixelsOf(const float (&xy)[N][2], int scissor)
{
	static_assert(N == 2 || N == 3);

	std::vector<EdgePixel> out;
	g_edges = &out;
	g_spans = 0;
	g_span_pixels = 0;
	g_first_entry = nullptr;
	g_entries_used = 0;

	GSVertexSW vertex[N];
	for (int i = 0; i < N; i++)
	{
		vertex[i] = GSVertexSW::zero();
		vertex[i].p = GSVector4(xy[i][0], xy[i][1], 0.0f, 0.0f);
		vertex[i].p.F64[1] = 0.0;
		vertex[i].c = GSVector4(0.0f, 0.0f, 0.0f, 128.0f * 128.0f);
	}
	static const u16 index[3] = {0, 1, 2};

	isa_native::GSRasterizerData data;
	data.primclass = N == 2 ? GS_LINE_CLASS : GS_TRIANGLE_CLASS;
	data.vertex = vertex;
	data.vertex_count = N;
	data.index = const_cast<u16*>(index);
	data.index_count = N;
	data.scissor = GSVector4i(0, 0, scissor, scissor);
	data.bbox = GSVector4i(0, 0, scissor, scissor);
	data.global.sel.key = 0;
	data.global.sel.aa1 = 1;
	data.global.sel.iip = 1;
	data.setup_prim = &NoSetup;
	data.draw_scanline = &RecordSpan;
	data.draw_edge = &RecordEdge;

	isa_native::GSRasterizer r(0, 1);
	r.Draw(data);
	g_counted = r.GetPixels(true);
	g_counted_again = r.GetPixels(true);

	g_edges = nullptr;
	std::sort(out.begin(), out.end(), [](const EdgePixel& a, const EdgePixel& b) {
		return a.y != b.y ? a.y < b.y : a.x < b.x;
	});
	return out;
}

std::vector<EdgePixel> EdgePixelsOfTriangle(const float (&xy)[3][2])
{
	return EdgePixelsOf(xy, 640);
}

bool HasPixel(const std::vector<EdgePixel>& px, int x, int y, u32 alpha)
{
	for (const EdgePixel& p : px)
	{
		if (p.x == x && p.y == y)
			return p.alpha == alpha;
	}
	return false;
}

int CountAtX(const std::vector<EdgePixel>& px, int x)
{
	int n = 0;
	for (const EdgePixel& p : px)
		n += (p.x == x);
	return n;
}

// gs-prim case 389 on an SCPH-30001: a right triangle whose left side is vertical
// at x = 81 and whose top side is horizontal at y = 385.
const float kRightTriangle[3][2] = {{81.0f, 385.0f}, {95.0f, 385.0f}, {81.0f, 399.0f}};

TEST(Aa1EdgeBand, AVerticalSideWidensOneColumnOutsideThePrimitive)
{
	const std::vector<EdgePixel> px = EdgePixelsOfTriangle(kRightTriangle);

	// The console drew x = 80 on every row the vertical side covers, at coverage 0.
	for (int y = 385; y <= 399; y++)
		EXPECT_TRUE(HasPixel(px, 80, y, 0)) << "no zero-coverage edge pixel at (80," << y << ")";

	EXPECT_EQ(CountAtX(px, 80), 15);
}

TEST(Aa1EdgeBand, TheHorizontalSideStillWidensOneRowAbove)
{
	const std::vector<EdgePixel> px = EdgePixelsOfTriangle(kRightTriangle);

	// The control: the Y half of the same rule was always right, and must stay right.
	bool any = false;
	for (const EdgePixel& p : px)
	{
		if (p.y == 384)
		{
			any = true;
			EXPECT_EQ(p.alpha, 0u) << "row above the top side at (" << p.x << ",384)";
		}
	}
	EXPECT_TRUE(any) << "the row above the horizontal side was not drawn at all";
}

TEST(Aa1EdgeBand, TheBandDoesNotReachTwoColumnsOut)
{
	const std::vector<EdgePixel> px = EdgePixelsOfTriangle(kRightTriangle);

	// The widening is one pixel, not two: nothing at x = 79, and nothing past the
	// right-hand vertex either.
	EXPECT_EQ(CountAtX(px, 79), 0);
	for (const EdgePixel& p : px)
		EXPECT_LE(p.x, 96) << "edge pixel past the primitive at (" << p.x << "," << p.y << ")";
}

TEST(SwPixelCount, CountsEveryPixelDrawnAndStartsOverWhenAsked)
{
	const std::vector<EdgePixel> px = EdgePixelsOfTriangle(kRightTriangle);

	ASSERT_GT(g_span_pixels, 0);
	EXPECT_EQ(g_counted, g_span_pixels + static_cast<int>(px.size()));
	EXPECT_EQ(g_counted_again, 0);
}

// The largest primitives the GS can draw: the scissor reaches 2048 pixels each way. All
// three sides of a triangle, and both pixels of a line's every step, are held in the
// buffer before any is drawn.
constexpr int kFullScissor = 2048;

TEST(Aa1EdgeBuffer, HoldsTheSidesOfAFullSizeTriangle)
{
	static constexpr float xy[3][2] = {{0.5f, 0.5f}, {2047.5f, 0.5f}, {0.5f, 2046.5f}};
	const std::vector<EdgePixel> px = EdgePixelsOf(xy, kFullScissor);

	EXPECT_GT(px.size(), 3u * 2040u) << "the triangle is not full size";
	EXPECT_LE(g_entries_used, isa_native::GSRasterizer::EDGE_BUFFER_SIZE);
}

TEST(Aa1EdgeBuffer, HoldsAFullWidthLine)
{
	static constexpr float xy[2][2] = {{0.0f, 1000.0f}, {2048.0f, 1010.0f}};
	const std::vector<EdgePixel> px = EdgePixelsOf(xy, kFullScissor);

	EXPECT_EQ(px.size(), 2u * 2048u) << "the line is not full width";
	EXPECT_LE(g_entries_used, isa_native::GSRasterizer::EDGE_BUFFER_SIZE);
}

TEST(Aa1EdgeBuffer, HoldsAFullHeightLine)
{
	static constexpr float xy[2][2] = {{1000.0f, 0.0f}, {1010.0f, 2048.0f}};
	const std::vector<EdgePixel> px = EdgePixelsOf(xy, kFullScissor);

	EXPECT_EQ(px.size(), 2u * 2048u) << "the line is not full height";
	EXPECT_LE(g_entries_used, isa_native::GSRasterizer::EDGE_BUFFER_SIZE);
}

} // namespace

#endif // ARCH_ARM64
