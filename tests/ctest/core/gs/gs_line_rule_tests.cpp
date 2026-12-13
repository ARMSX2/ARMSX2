// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The line rule's road: GSLineRuns::ConvertQuads writes each line's quad and record, and the pixel
// program (tfx.glsl, PS_LINE_RULE) decides per pixel of the quad whether the GS walk lights it,
// and its colour, fog and AA1 coverage. Program() below is that program's arithmetic transcribed
// to C++, in 32-bit integers and the same float steps. Every line is checked pixel by pixel
// against GSLineWalk and the values GSLineRuns gives (gs_line_runs_reference.h): a pixel the walk
// lights must come out lit with the same RGBA and fog, and no other pixel of the quad may.
//
// The corpus is the walk's own sweep (gs_line_walk_tests.cpp, MatchesTheSoftwareRendererWalk),
// with and without AA1, the shapes gs_line_runs_tests.cpp uses, and random lines up to the
// 16-bit edges.

#include <gtest/gtest.h>

#include "gs_line_runs_reference.h"

#include "GS/Renderers/HW/GSLineRuns.h"
#include "GS/Renderers/HW/GSLineWalk.h"

#include <cmath>
#include <cstring>
#include <map>
#include <random>
#include <string>
#include <utility>

namespace
{
	/// tfx.glsl line_floor_div: the float quotient and one correction step.
	s32 FloorDiv(s32 num, s32 den, float rcp)
	{
		s32 q = static_cast<s32>(std::floor(static_cast<float>(num) * rcp));
		const s32 r = num - q * den;
		if (r < 0)
			q -= 1;
		else if (r >= den)
			q += 1;
		return q;
	}

	/// The GPU's float division and reciprocal need not be correctly rounded (Vulkan allows 2.5 ULP).
	/// Aa1Cov moves both by up to a few ULP, so the tests show the correction holds on such a GPU.
	float Nudge(float v, int ulps)
	{
		for (; ulps > 0; ulps--)
			v = std::nextafter(v, 1.0f);
		for (; ulps < 0; ulps++)
			v = std::nextafter(v, 0.0f);
		return v;
	}

	/// tfx.glsl line_aa1_cov, with the reciprocal moved by rb_ulps and the quotient by q_ulps.
	int Aa1Cov(u32 a, u32 b, int q_ulps, int rb_ulps)
	{
		if (a == 0)
			return 0;
		const s32 ib = static_cast<s32>(b);
		const float rb = Nudge(1.0f / static_cast<float>(b), rb_ulps);
		int ex;
		const float f = std::frexp(Nudge(static_cast<float>(a) * rb, q_ulps), &ex);
		const int k = 24 - ex;
		u32 m = static_cast<u32>(std::ldexp(f, 24));
		s32 r = static_cast<s32>(((k < 32) ? (a << k) : 0u) - m * b);
		const s32 c = static_cast<s32>(std::floor(static_cast<float>(r) * rb));
		m += static_cast<u32>(c);
		r -= c * ib;
		if (r < 0)
		{
			m -= 1;
			r += ib;
		}
		else if (r >= ib)
		{
			m += 1;
			r -= ib;
		}
		if (2 * r > ib || (2 * r == ib && (m & 1u) != 0))
			m += 1;
		return std::clamp(static_cast<int>(65535.0f * std::ldexp(static_cast<float>(m), -k)), 0, 65535);
	}

	/// The program's coverage in the corpus checks: the quotient moved by -4 to 3 ULP and the
	/// reciprocal by -2 to 1, picked from the operands.
	int Aa1Cov(u32 a, u32 b)
	{
		return Aa1Cov(a, b, static_cast<int>((a * 2654435761u) >> 29) - 4, static_cast<int>((b * 2246822519u) >> 30) - 2);
	}

	/// GSLineWalk::WalkAA1's coverage: the correctly rounded float quotient.
	int Aa1CovReference(u32 a, u32 b)
	{
		return std::clamp(static_cast<int>(0xffff * (static_cast<float>(a) / static_cast<float>(b))), 0, 0xffff);
	}

	struct Value
	{
		u32 rgba;
		u32 fog;
		bool operator==(const Value& o) const { return rgba == o.rgba && fog == o.fog; }
	};

	/// The values the program forms, which must fit 32 bits for the GPU's wrapping arithmetic to be
	/// the integers', and the colour numerators, which must stay under 2^24 for the float quotient
	/// to be within one of the true one.
	s64 g_largest_product = 0;
	u64 g_overflows = 0;

	s32 Checked(s64 v)
	{
		const s64 a = v < 0 ? -v : v;
		g_largest_product = std::max(g_largest_product, a);
		g_overflows += (a >= (s64{1} << 31)) ? 1 : 0;
		return static_cast<s32>(v);
	}

	s32 CheckedNumerator(s64 v)
	{
		g_overflows += (v <= -(s64{1} << 24) || v >= (s64{1} << 24)) ? 1 : 0;
		return Checked(v);
	}

	/// tfx.glsl line_rule(): rel is the pixel's major and minor coordinate relative to the first
	/// pixel, as the vertex program's interpolated vsLinePixel rounds to.
	bool Program(const u32 r0[4], const u32 r1[4], int rel_major, int rel_minor, Value& out)
	{
		const u32 w1 = r0[1];
		const s32 n = (w1 & 0x20000u) ? -rel_major : rel_major;
		if (static_cast<u32>(n) > (w1 & 0xffffu))
			return false;
		const s32 den = static_cast<s32>(r1[0] & 0xffffu);
		const s32 plo = static_cast<s32>(r0[2]);
		s32 base = Checked(static_cast<s64>(n) * static_cast<s32>(r0[3]) - static_cast<s64>(rel_minor) * den - plo);
		int cov = -1;
		if (w1 & 0x40000u)
		{
			const s32 d0 = static_cast<s32>(r1[3]);
			const bool own = static_cast<u32>(base) < static_cast<u32>(den);
			if (!own)
			{
				if (static_cast<u32>(base + den) < static_cast<u32>(den) && d0 + 32 * (base + den + plo) >= 0)
					base += den;
				else if (static_cast<u32>(base - den) < static_cast<u32>(den) && d0 + 32 * (base - den + plo) < 0)
					base -= den;
				else
					return false;
			}
			const s32 D = Checked(d0 + 32 * static_cast<s64>(base + plo));
			const int c = Aa1Cov(static_cast<u32>(D < 0 ? -D : D), static_cast<u32>(32 * den));
			cov = own ? 0xffff - c : c;
		}
		else if (static_cast<u32>(base) >= static_cast<u32>(den))
		{
			return false;
		}

		const s32 K = (static_cast<s32>(w1) >> 24) + 16 * n;
		const float rcp = 1.0f / static_cast<float>(den);
		u32 rgba = 0;
		for (int c = 0; c < 32; c += 8)
		{
			const s32 a = (r1[1] >> c) & 255;
			const s32 b = (r1[2] >> c) & 255;
			const s32 num = CheckedNumerator(static_cast<s64>(b - a) * K);
			rgba |= static_cast<u32>(std::clamp(a + FloorDiv(num, den, rcp), 0, 255)) << c;
		}
		if (cov >= 0 && ((w1 & 0x80000u) == 0 || (rgba >> 24) == 128))
			rgba = (rgba & 0x00ffffffu) | (static_cast<u32>(cov >> 9) << 24);
		const s32 fa = (r1[0] >> 16) & 255;
		const s32 fb = r1[0] >> 24;
		out.rgba = rgba;
		out.fog = static_cast<u32>(std::clamp(fa + FloorDiv(CheckedNumerator(static_cast<s64>(fb - fa) * K), den, rcp), 0, 255));
		return true;
	}

	struct Line
	{
		int x0, y0, x1, y1; ///< absolute, 1/16 pixel
		u32 rgba0 = 0x80808080u, rgba1 = 0x80808080u;
		u32 fog0 = 0, fog1 = 0;
		bool flat = false, fog = false, abe = false, aa1 = false;
		int ofx = 0, ofy = 0;

		std::string Describe() const
		{
			char buf[256];
			std::snprintf(buf, sizeof(buf),
				"(%d,%d) -> (%d,%d) of=(%d,%d) rgba %08x %08x fog %02x %02x flat=%d fog=%d abe=%d aa1=%d", x0, y0, x1,
				y1, ofx, ofy, rgba0, rgba1, fog0, fog1, flat, fog, abe, aa1);
			return buf;
		}
	};

	struct Totals
	{
		u64 lines = 0;
		u64 lit = 0; ///< pixels the walk lights
		u64 checked = 0; ///< quad pixels the program was run on
		int failures = 0;
		/// A control: 1 moves Plo by one (the walk's ties), 2 drops the last step, 3 moves the second
		/// colour by one. Failures are then counted, not reported. (One step more at the end is no
		/// control: the quad ends at the last pixel, so the program never sees the step after it.)
		int control = 0;
	};

	using Pixel = std::pair<int, int>;

	/// Runs one line through ConvertQuads and the program, and compares with the walk.
	void Check(const Line& l, Totals& t)
	{
		using namespace GSLineRunsReference::detail;
		GSVertex v[2];
		std::memset(v, 0, sizeof(v));
		v[0].XYZ.X = static_cast<u16>(l.x0);
		v[0].XYZ.Y = static_cast<u16>(l.y0);
		v[1].XYZ.X = static_cast<u16>(l.x1);
		v[1].XYZ.Y = static_cast<u16>(l.y1);
		v[0].RGBAQ.U32[0] = l.rgba0;
		v[1].RGBAQ.U32[0] = l.rgba1;
		v[0].FOG = l.fog0;
		v[1].FOG = l.fog1;
		const u16 idx[2] = {0, 1};
		const GSLineRuns::Input in = {.vertices = v, .indices = idx, .line_count = 1, .ofx = l.ofx, .ofy = l.ofy,
			.flat = l.flat, .fog = l.fog, .abe = l.abe, .aa1 = l.aa1};
		GSVertex q[GSLineRuns::QUAD_SLOTS];
		const GSLineRuns::QuadOutcome outcome = GSLineRuns::ConvertQuads(in, q);
		t.lines++;

		// The walk's pixels and the values GSLineRuns gives them, less the ones whose corners do not
		// fit 16 bits, which both roads drop.
		// Positions are what the vertex holds: a shape that runs past 16 bits wraps, as in gs_line_runs_tests.cpp.
		const int x0 = v[0].XYZ.X - l.ofx, y0 = v[0].XYZ.Y - l.ofy, x1 = v[1].XYZ.X - l.ofx, y1 = v[1].XYZ.Y - l.ofy;
		const bool step_x = GSLineWalk::Abs(x1 - x0) >= GSLineWalk::Abs(y1 - y0);
		const int m0 = step_x ? x0 : y0;
		const int dm = step_x ? (x1 - x0) : (y1 - y0);
		const int min_x = -(l.ofx >> 4), max_x = ((0xFFFF - l.ofx) >> 4) - 1;
		const int min_y = -(l.ofy >> 4), max_y = ((0xFFFF - l.ofy) >> 4) - 1;
		const bool colour_varies = !l.flat && l.rgba0 != l.rgba1;
		const bool fog_varies = l.fog && l.fog0 != l.fog1;
		std::map<Pixel, Value> want;
		const auto add = [&](int x, int y, int cov) {
			if (x < min_x || x > max_x || y < min_y || y > max_y)
				return;
			const s64 k = static_cast<s64>(step_x ? x : y) * 16 - m0;
			u32 rgba = colour_varies ? LineGradient8(l.rgba0, l.rgba1, k, dm) : l.rgba1;
			if (cov >= 0)
				rgba = LineCoverageAlpha(rgba, cov, l.abe);
			const u32 fog = fog_varies ? (LineGradient8(l.fog0, l.fog1, k, dm) & 0xFF) : (l.fog1 & 0xFF);
			want[{x, y}] = {rgba, fog};
		};
		if (l.aa1)
			GSLineWalk::WalkAA1(x0, y0, x1, y1, [&](int x, int y, int cov, int) { add(x, y, cov); });
		else
			GSLineWalk::Walk(x0, y0, x1, y1, [&](int x, int y) { add(x, y, -1); });
		t.lit += want.size();

		const auto fail = [&](const std::string& what) {
			if (t.failures++ < 20 && t.control == 0)
				ADD_FAILURE() << l.Describe() << ": " << what;
		};

		if (want.empty())
		{
			// A line that lights nothing gets a quad of no area.
			if (outcome != GSLineRuns::QuadOutcome::NothingLit)
				fail("lights nothing but converted");
			if (q[0].XYZ.X != q[1].XYZ.X && q[0].XYZ.Y != q[1].XYZ.Y)
				fail("lights nothing but its quad has an area");
			return;
		}
		if (outcome != GSLineRuns::QuadOutcome::Converted)
		{
			fail("lights pixels but did not convert");
			return;
		}

		// The quad: slot 0 holds its low corner, slot 1 its high one, both pixel boundaries.
		if (((q[0].XYZ.X - l.ofx) & 15) || ((q[0].XYZ.Y - l.ofy) & 15) || ((q[1].XYZ.X - l.ofx) & 15) ||
			((q[1].XYZ.Y - l.ofy) & 15))
		{
			fail("quad corner off the pixel grid");
			return;
		}
		const int bx0 = (q[0].XYZ.X - l.ofx) >> 4, by0 = (q[0].XYZ.Y - l.ofy) >> 4;
		const int bx1 = (q[1].XYZ.X - l.ofx) >> 4, by1 = (q[1].XYZ.Y - l.ofy) >> 4;
		const int major_lo = step_x ? bx0 : by0, minor_lo = step_x ? by0 : bx0;
		const int major_hi = step_x ? bx1 : by1, minor_hi = step_x ? by1 : bx1;
		const int rel_major_lo = static_cast<s16>(q[0].U), rel_minor_lo = static_cast<s16>(q[0].V);
		if (static_cast<s16>(q[1].U) != rel_major_lo + (major_hi - major_lo) ||
			static_cast<s16>(q[1].V) != rel_minor_lo + (minor_hi - minor_lo))
		{
			fail("the corners' relative coordinates disagree with their positions");
			return;
		}
		for (const auto& [p, val] : want)
		{
			if (p.first < bx0 || p.first >= bx1 || p.second < by0 || p.second >= by1)
			{
				fail("a lit pixel lies outside the quad");
				return;
			}
		}

		u32 r0[4], r1[4];
		std::memcpy(r0, &q[2].m[0], sizeof(r0));
		std::memcpy(r1, &q[2].m[1], sizeof(r1));
		if (t.control == 1)
			r0[2] += 1;
		else if (t.control == 2 && (r0[1] & 0xffffu) != 0)
			r0[1] -= 1;
		else if (t.control == 3)
			r1[2] ^= 1;

		const auto run = [&](int x, int y) {
			const int pm = step_x ? x : y, pn = step_x ? y : x;
			Value got;
			const bool lit = Program(r0, r1, rel_major_lo + (pm - major_lo), rel_minor_lo + (pn - minor_lo), got);
			t.checked++;
			const auto it = want.find({x, y});
			if (it == want.end())
			{
				if (lit)
					fail("lit (" + std::to_string(x) + "," + std::to_string(y) + "), which the walk does not");
				return;
			}
			if (!lit)
				fail("did not light (" + std::to_string(x) + "," + std::to_string(y) + ")");
			else if (!(got == it->second))
			{
				char buf[96];
				std::snprintf(buf, sizeof(buf), "(%d,%d): rgba %08x fog %02x, want %08x %02x", x, y, got.rgba, got.fog,
					it->second.rgba, it->second.fog);
				fail(buf);
			}
		};

		const s64 area = static_cast<s64>(bx1 - bx0) * (by1 - by0);
		if (area <= 1024)
		{
			for (int y = by0; y < by1; y++)
				for (int x = bx0; x < bx1; x++)
					run(x, y);
			return;
		}

		// A long line's quad: every lit pixel and two rows on each side of it, and the quad's first and
		// last columns along the major axis (up to 64 pixels in from each corner).
		std::map<Pixel, bool> band;
		for (const auto& [p, val] : want)
		{
			for (int d = -2; d <= 2; d++)
			{
				const int x = p.first + (step_x ? 0 : d), y = p.second + (step_x ? d : 0);
				if (x >= bx0 && x < bx1 && y >= by0 && y < by1)
					band[{x, y}] = true;
			}
		}
		for (int mn = minor_lo; mn < minor_hi && mn < minor_lo + 64; mn++)
		{
			for (const int m : {major_lo, major_hi - 1})
				band[{step_x ? m : mn, step_x ? mn : m}] = true;
		}
		for (int mn = std::max(minor_lo, minor_hi - 64); mn < minor_hi; mn++)
		{
			for (const int m : {major_lo, major_hi - 1})
				band[{step_x ? m : mn, step_x ? mn : m}] = true;
		}
		for (const auto& [p, b] : band)
			run(p.first, p.second);
	}

	void Report(const Totals& t, const char* name)
	{
		std::printf("[ line rule ] %s: %llu lines, %llu lit pixels, %llu quad pixels run, largest product %lld\n", name,
			static_cast<unsigned long long>(t.lines), static_cast<unsigned long long>(t.lit),
			static_cast<unsigned long long>(t.checked), static_cast<long long>(g_largest_product));
		EXPECT_EQ(t.failures, 0);
		EXPECT_EQ(g_overflows, 0u);
	}

	/// The attributes the line carries: gradients, flat lines, fog on and off, equal ends, the
	/// alpha 128 at which AA1 coverage replaces a blended alpha.
	void Dress(Line& l, std::mt19937& rng)
	{
		const auto pick = [&](u32 n) { return static_cast<u32>(rng() % n); };
		switch (pick(5))
		{
			case 0: l.rgba0 = rng(); l.rgba1 = rng(); break;
			case 1: l.rgba0 = l.rgba1 = rng(); break;
			case 2: l.rgba0 = (rng() & 0x00FFFFFFu) | 0x80000000u; l.rgba1 = (rng() & 0x00FFFFFFu) | 0x80000000u; break;
			case 3: l.rgba0 = pick(2) ? 0xFFFFFFFFu : 0u; l.rgba1 = pick(2) ? 0xFFFFFFFFu : 0u; break;
			default: l.rgba0 = rng(); l.rgba1 = l.rgba0 ^ (pick(2) ? 0x80000000u : 0x00010101u); break;
		}
		l.fog0 = pick(4) == 0 ? rng() : pick(256);
		l.fog1 = pick(4) == 0 ? l.fog0 : pick(256);
		l.flat = pick(4) == 0;
		l.fog = pick(2) != 0;
		l.abe = pick(2) != 0;
	}
} // namespace

// The walk's own sweep: every sub-pixel phase of the first endpoint on X, a spread on Y, both signs
// of both deltas, every octant and negative coordinates, without and with AA1.
TEST(GSLineRule, MatchesTheWalkOverTheWalkSweep)
{
	std::mt19937 rng(0x72756C65u);
	Totals t, t_aa1;
	for (int base : {-40 * 16, 3 * 16, 700 * 16})
	{
		for (int fx = 0; fx < 16; fx++)
		{
			for (int fy = 0; fy < 16; fy += 3)
			{
				for (int dx = -75; dx <= 75; dx += 5)
				{
					for (int dy = -75; dy <= 75; dy += 5)
					{
						Line l;
						l.ofx = 0x8000;
						l.ofy = 0x8000;
						l.x0 = 0x8000 + base + fx;
						l.y0 = 0x8000 + base + 7 * 16 + fy;
						l.x1 = l.x0 + dx + (dx & 3);
						l.y1 = l.y0 + dy - (dy & 5);
						Dress(l, rng);
						Check(l, t);
						l.aa1 = true;
						Check(l, t_aa1);
					}
				}
			}
		}
	}
	EXPECT_GT(t.lines, 100000u);
	Report(t, "walk sweep");
	Report(t_aa1, "walk sweep, AA1");
}

// gs_line_runs_tests.cpp's shapes: every direction at several lengths, every fractional endpoint,
// colour and fog extremes, under every flag.
TEST(GSLineRule, MatchesTheWalkOverTheRunShapes)
{
	const int c = 0x8000 + 16 * 100;
	const int dirs[][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}, {3, 1}, {-3, 1},
		{3, -1}, {-3, -1}, {1, 3}, {-1, 3}, {1, -3}, {-1, -3}, {7, 5}, {5, 7}, {-5, -7}, {-7, 5}};
	const u32 colours[] = {0x00000000u, 0xFFFFFFFFu, 0x80000000u, 0x80FFFFFFu, 0x00FF00FFu, 0xFF00FF00u, 0x7F7F7F7Fu,
		0x01010101u, 0xFEFEFEFEu, 0x80808080u};
	const u32 fogs[] = {0x00u, 0xFFu, 0x80u, 0x01u, 0xFFFFFFFFu, 0xFF00FF00u};
	Totals t;
	for (int bits = 0; bits < 16; bits++)
	{
		Line proto;
		proto.flat = bits & 1;
		proto.fog = bits & 2;
		proto.abe = bits & 4;
		proto.aa1 = bits & 8;
		proto.ofx = 0x8000;
		proto.ofy = 0x8000;
		int n = 0;
		for (const auto& dir : dirs)
		{
			for (const int len : {1, 2, 3, 17, 64, 333})
			{
				Line l = proto;
				l.rgba0 = colours[n % std::size(colours)];
				l.rgba1 = colours[(n / 3) % std::size(colours)];
				l.fog0 = fogs[n % std::size(fogs)];
				l.fog1 = fogs[(n / 5) % std::size(fogs)];
				n++;
				l.x0 = c;
				l.y0 = c;
				l.x1 = c + dir[0] * len * 16 / 3;
				l.y1 = c + dir[1] * len * 16 / 3;
				Check(l, t);
				l.x0 = c + 5;
				l.y0 = c + 11;
				l.x1 = c + 5 + dir[0] * len * 16;
				l.y1 = c + 11 + dir[1] * len * 16;
				Check(l, t);
			}
		}
		for (int f0 = 0; f0 < 16; f0++)
		{
			for (int f1 = 0; f1 < 16; f1++)
			{
				Line l = proto;
				l.rgba0 = colours[(f0 + f1) % std::size(colours)];
				l.rgba1 = colours[(f0 * 3 + f1) % std::size(colours)];
				l.fog0 = fogs[f0 % std::size(fogs)];
				l.fog1 = fogs[f1 % std::size(fogs)];
				const int e = 0x4000;
				l.ofx = l.ofy = 0x3000;
				l.x0 = e + f0, l.y0 = e + (f1 ^ 5), l.x1 = e + 16 * 9 + f1, l.y1 = e + 16 * 4 + (f0 ^ 3);
				Check(l, t);
				l.x0 = e + f0, l.y0 = e + f1, l.x1 = e + (f1 ^ 7), l.y1 = e + 16 * 6 + f0;
				Check(l, t);
				l.x0 = e + 16 * 3 + f0, l.y0 = e + f1, l.x1 = e + f1, l.y1 = e + f0;
				Check(l, t);
			}
		}
		for (const u32 ca : colours)
		{
			for (const u32 cb : colours)
			{
				for (const u32 fa : fogs)
				{
					const u32 fb = fogs[(fa * 7 + cb) % std::size(fogs)];
					for (const int len : {1, 5, 255, 256})
					{
						const int e = 0x8000 + 16 * 50;
						Line l = proto;
						l.rgba0 = ca, l.rgba1 = cb, l.fog0 = fa, l.fog1 = fb;
						l.x0 = e + 3, l.y0 = e + 9, l.x1 = e + 3 + len * 16 + 7, l.y1 = e + 9 + len * 5;
						Check(l, t);
						l.x0 = e + len * 16, l.y0 = e + 1, l.x1 = e + 2, l.y1 = e + len * 3;
						Check(l, t);
					}
				}
			}
		}
	}
	Report(t, "run shapes");
}

// Random lines anywhere in the 16-bit space and under any offset, short and up to 4,095 pixels:
// the 32-bit bound on the program's products, the quad's clipping at the 16-bit edges.
TEST(GSLineRule, MatchesTheWalkOverRandomLinesToTheSixteenBitEdges)
{
	std::mt19937 rng(0x6C696E65u);
	const auto pick = [&](u32 n) { return static_cast<u32>(rng() % n); };
	Totals t;
	for (int i = 0; i < 4000; i++)
	{
		Line l;
		Dress(l, rng);
		l.aa1 = pick(2) != 0;
		const int shape = pick(4);
		if (shape == 0)
		{
			l.ofx = pick(0x10000);
			l.ofy = pick(0x10000);
			l.x0 = pick(0x10000), l.y0 = pick(0x10000), l.x1 = pick(0x10000), l.y1 = pick(0x10000);
		}
		else
		{
			l.ofx = 0x8000 - 16 * 2048 + pick(64);
			l.ofy = 0x8000 - 16 * 2048 + pick(64);
			const int len = shape == 1 ? pick(16 * 20) : pick(16 * 700);
			l.x0 = 0x8000 - 16 * 32 + pick(16 * 700);
			l.y0 = 0x8000 - 16 * 32 + pick(16 * 500);
			const double a = (pick(3600) / 3600.0) * 6.283185307179586;
			l.x1 = std::clamp(l.x0 + static_cast<int>(len * std::cos(a)), 0, 0xFFFF);
			l.y1 = std::clamp(l.y0 + static_cast<int>(len * std::sin(a)), 0, 0xFFFF);
		}
		if (pick(8) == 0)
		{
			if (pick(2))
				l.y1 = l.y0;
			else
				l.x1 = l.x0;
		}
		Check(l, t);
	}
	for (const int of : {0, 8, 0x7F8, 0x8000, 0xFFF0, 0xFFFF})
	{
		for (const bool aa1 : {false, true})
		{
			const int ends[][4] = {{0, 0, 0xFFFF, 0xFFFF}, {0xFFFF, 3, 0, 0x7FFF}, {7, 0xFFFF, 0xFFF8, 0},
				{0x8000, 0, 0x8008, 0xFFFF}, {of, of, std::min(of + 16 * 4000, 0xFFFF), std::min(of + 16, 0xFFFF)}};
			for (const auto& e : ends)
			{
				Line l;
				Dress(l, rng);
				l.aa1 = aa1;
				l.ofx = of;
				l.ofy = 0xFFFF - of;
				l.x0 = e[0], l.y0 = e[1], l.x1 = e[2], l.y1 = e[3];
				Check(l, t);
			}
		}
	}
	Report(t, "random and 16-bit edges");
}

// The comparison sees an error: each control breaks the record in one way the program could get
// wrong, and must fail on the walk sweep.
// line_aa1_cov's corrected quotient against the correctly rounded one, for every decision value
// of the short lines and a spread of them for every major-axis delta, with the GPU's reciprocal and
// quotient off by a few ULP.
TEST(GSLineRule, Aa1CoverageMatchesTheCorrectlyRoundedQuotient)
{
	u64 checked = 0;
	int failures = 0;
	const auto check = [&](u32 a, u32 b, int q_ulps, int rb_ulps) {
		checked++;
		const int got = Aa1Cov(a, b, q_ulps, rb_ulps);
		const int want = Aa1CovReference(a, b);
		if (got != want && failures++ < 20)
			ADD_FAILURE() << "a " << a << " b " << b << " ulps " << q_ulps << "," << rb_ulps << ": " << got << ", want " << want;
	};
	// |D| runs from 0 to 16 den, b is 32 den, and den is the major-axis delta in 1/16 pixel (16 bits).
	for (u32 den = 1; den <= 512; den++)
		for (u32 a = 1; a <= 16 * den; a++)
			for (int q = -3; q <= 3; q += 3)
				check(a, 32 * den, q, 0);
	std::mt19937 rng(20261213);
	for (u32 den = 1; den <= 0xffff; den++)
	{
		const u32 top = 16 * den;
		const u32 r0 = static_cast<u32>(rng()), r1 = static_cast<u32>(rng()), r2 = static_cast<u32>(rng());
		const u32 picks[] = {1, 2, 3, top / 2, top - 1, top, r0 % top + 1, r1 % top + 1, r2 % std::min(top, 64u) + 1};
		for (const u32 a : picks)
			for (int q = -4; q <= 4; q++)
				for (int rb = -2; rb <= 2; rb += 2)
					check(a, 32 * den, q, rb);
	}
	EXPECT_EQ(failures, 0) << failures << " of " << checked;
	std::printf("AA1 coverage quotients checked: %llu\n", static_cast<unsigned long long>(checked));
}

TEST(GSLineRule, ControlsDiffer)
{
	for (const int control : {1, 2, 3})
	{
		std::mt19937 rng(0x72756C65u);
		Totals t;
		t.control = control;
		for (int fx = 0; fx < 16; fx += 3)
		{
			for (int dx = -75; dx <= 75; dx += 5)
			{
				for (int dy = -75; dy <= 75; dy += 5)
				{
					Line l;
					l.ofx = l.ofy = 0x8000;
					l.x0 = 0x8000 + 3 * 16 + fx;
					l.y0 = 0x8000 + 10 * 16 + (fx ^ 5);
					l.x1 = l.x0 + dx + (dx & 3);
					l.y1 = l.y0 + dy - (dy & 5);
					Dress(l, rng);
					l.flat = false;
					l.aa1 = (dx & 8) != 0;
					Check(l, t);
				}
			}
		}
		EXPECT_GT(t.failures, 0) << "control " << control;
	}
}
