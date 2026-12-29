// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What ends the draw that waits in the vertex buffer, and what is left there after it.
//
// A primitive that is not drawn does not end the pending draw: a point that is off screen or has its skip bit set, or an
// antialiased line that smooths triangles just drawn, whose coverage the renderer cannot draw. The next primitive that is
// drawn goes on with the draw if it has its state. What reads or writes GS memory in between still comes after the draw,
// and a draw that reads its own target is split at the undrawn primitive.
//
// All of it goes through Transfer, on every road a vertex can arrive by. Rides gs_vertex_tests.

#include <gtest/gtest.h>

#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

#include "GS/GS.h"
#include "GS/GSState.h"
#include "GS/MultiISA.h"
#include "GS/Renderers/Null/GSDeviceNone.h"
#include "SaveState.h"
#include "gs_hw_draw_harness.h"

namespace
{
	enum class Road
	{
		AddressData,
		RegList,
		PackedXYZ2,
		PackedXYZF2,
		FusedXYZ2,
		FusedXYZF2,
	};

	// What is sent and not drawn.
	enum class Undrawns
	{
		Points,
		Lines,
	};

	struct Pos
	{
		int x, y;
		bool operator==(const Pos& o) const { return x == o.x && y == o.y; }
	};

	constexpr Pos kOffScreen = {600, 100};
	constexpr Pos kOnScreen = {300, 300};
	const std::vector<Pos> kFirst = {{10, 10}, {60, 10}, {10, 60}, {60, 60}, {110, 10}};
	const std::vector<Pos> kSecond = {{210, 110}, {260, 110}, {210, 160}, {260, 160}, {310, 110}};
	// Round the first triangle of a shape, whatever its type. Every line of a strip or a list of them is an edge.
	std::vector<Pos> Around(const std::vector<Pos>& v) { return {v[0], v[1], v[2], v[0]}; }
	constexpr Pos kElsewhere = {150, 200};
	constexpr Pos kFurther = {170, 210};
	constexpr u8 kPointFog = 77;
	constexpr u32 kPage = GS_BLOCKS_PER_PAGE;
	constexpr u32 kFrameBlock = 0;
	constexpr u32 kDepthBlock = 0x2000;
	constexpr u32 kTextureBlock = 0x3000;
	constexpr u32 kPaletteBlock = 0x3800;

	// Register values.
	GIFReg Value(u64 value)
	{
		GIFReg r = {};
		r.U64 = value;
		return r;
	}
	GIFReg Clamp(u64 mode, u64 min_v, u64 max_v) { return Value(mode << 2 | min_v << 24 | max_v << 34); }
	GIFReg DepthTest(u64 ztst) { return Value(1 << 16 | ztst << 17); }
	GIFReg Scissor(u64 x0, u64 x1) { return Value(x0 | x1 << 16 | u64(415) << 48); }

	class DrawProbe final : public GSState
	{
	public:
		struct DrawSeen
		{
			std::vector<Pos> corners;
			u8 last_fog;
			GSFlushReason reason;
		};

		explicit DrawProbe(GSHWAutoFlushLevel level = GSHWAutoFlushLevel::SpritesOnly)
			: m_level(level)
			, m_regs_storage(std::make_unique<GSPrivRegSet>())
		{
			std::memset(m_regs_storage.get(), 0, sizeof(GSPrivRegSet));
			m_regs = m_regs_storage.get();
			m_nativeres = true;

			Reg(GIF_A_D_REG_PRMODECONT, Value(1));
			Reg(GIF_A_D_REG_SCISSOR_1, Scissor(0, 511));
			Reg(GIF_A_D_REG_FRAME_1, Value(kFrameBlock / kPage | 8 << 16));
			Reg(GIF_A_D_REG_ZBUF_1, Value(kDepthBlock / kPage));
			Reg(GIF_A_D_REG_TEST_1, DepthTest(ZTST_GEQUAL));
			Texture(kTextureBlock);
		}

		void Draw() override
		{
			DrawSeen& draw = m_draws.emplace_back();
			for (u32 i = 0; i < m_index->tail; i++)
			{
				const GSVertex& v = m_vertex->buff[m_index->buff[i]];
				draw.corners.push_back({v.XYZ.X >> 4, v.XYZ.Y >> 4});
				draw.last_fog = v.FOG;
			}
			draw.reason = m_state_flush_reason;
			m_order += "draw ";
		}

		void InvalidateVideoMem(const GIFRegBITBLTBUF&, const GSVector4i&) override { m_order += "upload "; }
		bool InvalidateLocalMem(const GIFRegBITBLTBUF&, const GSVector4i& r, bool clut) override
		{
			m_read_rect = r;
			const char* const what = clut ? "palette " : "read ";
			if (!m_order.ends_with(what)) // a palette may ask for several rectangles
				m_order += what;
			return true;
		}
		void Move() override
		{
			m_order += "move ";
			m_env.TRXDIR.XDIR = 3;
		}
		GSHWAutoFlushLevel GetAutoFlushLevel() const override { return m_level; }
		bool IsCoverageAlphaSupported() override { return false; }
		bool LineCoverageIsVertexAlpha() const override { return m_line_coverage_is_vertex_alpha; }

		// A tag of `nloop` loops over the registers in `regs`, then its data.
		void Send(u32 nloop, u32 flg, u32 nreg, u64 regs, std::vector<GIFPackedReg> data)
		{
			GIFTag t = {};
			t.NLOOP = nloop;
			t.EOP = 1;
			t.FLG = flg;
			t.NREG = nreg;
			t.REGS = regs;
			GIFPackedReg tag;
			std::memcpy(&tag, &t, sizeof(tag));
			data.insert(data.begin(), tag);
			Transfer<3>(reinterpret_cast<const u8*>(data.data()), static_cast<u32>(data.size()));
		}

		void Reg(u32 address, const GIFReg& value)
		{
			GIFPackedReg r = {};
			r.U64[0] = value.U64;
			r.U64[1] = address;
			Send(1, GIF_FLG_PACKED, 1, GIF_REG_A_D, {r});
		}

		void Prim(u32 prim, bool texture = false, u32 context = 0)
		{
			GIFReg r = {};
			r.PRIM.PRIM = prim;
			r.PRIM.TME = texture;
			r.PRIM.FST = texture;
			r.PRIM.CTXT = context;
			Reg(GIF_A_D_REG_PRIM, r);
		}

		// A primitive type and vertices of it.
		void Shape(u32 prim, const std::vector<Pos>& verts, bool texture = false)
		{
			Prim(prim, texture);
			Vertices(verts);
		}

		void Vertices(const std::vector<Pos>& verts)
		{
			for (const Pos& p : verts)
			{
				GIFReg r = {};
				r.XYZ.X = static_cast<u16>(p.x << 4);
				r.XYZ.Y = static_cast<u16>(p.y << 4);
				r.XYZ.Z = m_depth;
				Reg(GIF_A_D_REG_XYZ2, r);
			}
		}

		struct FusedVertex
		{
			Pos pos;
			u32 red = 0;
			float s = 0.0f;
		};

		// One tag of vertices on a road that takes texture coordinates, colour and position together.
		void FusedVertices(Road road, const std::vector<FusedVertex>& verts)
		{
			std::vector<GIFPackedReg> data;
			for (const FusedVertex& v : verts)
			{
				Vertex(road, v.pos, false, 0, data);
				data[data.size() - 3].STQ.S = v.s;
				data[data.size() - 2].U32[0] = v.red;
			}
			constexpr u64 stq_rgba = u64(GIF_REG_STQ) | (u64(GIF_REG_RGBA) << 4);
			Send(static_cast<u32>(verts.size()), GIF_FLG_PACKED, 3,
				stq_rgba | (u64(road == Road::FusedXYZ2 ? GIF_REG_XYZ2 : GIF_REG_XYZF2) << 8), data);
		}

		// Vertices on the given road. The layouts with an F field have kPointFog in it.
		void Vertices(Road road, const std::vector<Pos>& verts, bool skip_bit = false)
		{
			std::vector<GIFPackedReg> data;
			for (const Pos& p : verts)
				Vertex(road, p, skip_bit, &p - verts.data(), data);
			const u32 count = static_cast<u32>(verts.size());
			constexpr u64 stq_rgba = u64(GIF_REG_STQ) | (u64(GIF_REG_RGBA) << 4);
			switch (road)
			{
				case Road::AddressData:
					break;
				case Road::RegList:
					Send(count, GIF_FLG_REGLIST, 1, skip_bit ? GIF_REG_XYZ3 : GIF_REG_XYZ2, data);
					break;
				case Road::PackedXYZ2:
				case Road::PackedXYZF2:
					Send(count, GIF_FLG_PACKED, 1, road == Road::PackedXYZ2 ? GIF_REG_XYZ2 : GIF_REG_XYZF2, data);
					break;
				case Road::FusedXYZ2:
				case Road::FusedXYZF2:
					Send(count, GIF_FLG_PACKED, 3, stq_rgba | (u64(road == Road::FusedXYZ2 ? GIF_REG_XYZ2 : GIF_REG_XYZF2) << 8), data);
					break;
			}
		}

		void Vertex(Road road, Pos p, bool skip_bit, size_t index, std::vector<GIFPackedReg>& data)
		{
			GIFReg reg = {};
			reg.XYZ.X = static_cast<u16>(p.x << 4);
			reg.XYZ.Y = static_cast<u16>(p.y << 4);
			GIFReg reg_fog = reg;
			reg_fog.XYZF.F = kPointFog;
			GIFPackedReg xyz = {};
			xyz.U32[0] = p.x << 4;
			xyz.U32[1] = p.y << 4;
			xyz.U32[3] = (skip_bit ? 0x8000 : 0) | (kPointFog << 4);
			GIFPackedReg st = {};
			st.STQ.Q = 1.0f;

			switch (road)
			{
				case Road::AddressData:
					if (index & 1)
						Reg(skip_bit ? GIF_A_D_REG_XYZF3 : GIF_A_D_REG_XYZF2, reg_fog);
					else
						Reg(skip_bit ? GIF_A_D_REG_XYZ3 : GIF_A_D_REG_XYZ2, reg);
					break;
				case Road::RegList:
					if (index & 1)
						data.back().U64[1] = reg.U64;
					else
						data.emplace_back().U64[0] = reg.U64;
					break;
				case Road::PackedXYZ2:
				case Road::PackedXYZF2:
					data.push_back(xyz);
					break;
				case Road::FusedXYZ2:
				case Road::FusedXYZF2:
					data.insert(data.end(), {st, GIFPackedReg{}, xyz});
					break;
			}
		}

		// Two points at `p`.
		void Points(Road road, Pos p, bool skip_bit, u32 context = 0)
		{
			Prim(GS_POINTLIST, false, context);
			Vertices(road, {p, p}, skip_bit);
		}

		void Colour(u32 rgba)
		{
			GIFReg r = {};
			r.RGBAQ.U32[0] = rgba;
			r.RGBAQ.Q = 1.0f;
			Reg(GIF_A_D_REG_RGBAQ, r);
		}

		void TextureCoordinates(u32 u, u32 v) { Reg(GIF_A_D_REG_UV, Value(u << 4 | v << 20)); }

		// A line type. The renderer cannot draw the coverage of these lines unless something says otherwise.
		void Lines(u32 prim, bool texture = true, bool antialiased = true, u32 other_bits = 0)
		{
			GIFReg r = {};
			r.PRIM.U32[0] = other_bits;
			r.PRIM.PRIM = prim;
			r.PRIM.TME = texture;
			r.PRIM.FST = texture;
			r.PRIM.AA1 = antialiased;
			Reg(GIF_A_D_REG_PRIM, r);
		}

		void Upload()
		{
			StartTransfer(0);
			Send(4, GIF_FLG_IMAGE, 0, 0, std::vector<GIFPackedReg>(4));
		}

		// What the roads give a vertex that send more than its position.
		void AttributesOfEveryRoad()
		{
			Reg(GIF_A_D_REG_FOG, Value(u64(kPointFog) << 56));
			Colour(0);
		}

		// Whether the texture has alpha of its own.
		void TextureAlpha(bool tcc)
		{
			GIFReg r = m_tex0;
			r.TEX0.TCC = tcc;
			Reg(GIF_A_D_REG_TEX0_1, r);
		}

		void Undrawn(Undrawns kind)
		{
			if (kind == Undrawns::Points)
				return UndrawnPoints();
			Lines(GS_LINESTRIP);
			Vertices(Road::PackedXYZ2, Around(kFirst));
		}

		void UndrawnPoints(Road road = Road::PackedXYZ2, bool skip_bit = false)
		{
			Points(road, skip_bit ? kOnScreen : kOffScreen, skip_bit);
		}

		// 128x128 texels, two pages wide. The smaller level, if any, is one page wide.
		void Texture(u32 block, u32 mip_block = 0, const GIFReg& clamp = {})
		{
			GIFReg r = {};
			r.TEX0.TBP0 = block;
			r.TEX0.TBW = 2;
			r.TEX0.TW = 7;
			r.TEX0.TH = 7;
			r.TEX0.TCC = 1;
			m_tex0 = r;
			Reg(GIF_A_D_REG_TEX0_1, r);
			Reg(GIF_A_D_REG_TEX1_1, Value(mip_block ? 1 << 2 | 2 << 6 : 0)); // MXL 1, MMIN 2
			Reg(GIF_A_D_REG_MIPTBP1_1, Value(mip_block | 1 << 14));
			Reg(GIF_A_D_REG_CLAMP_1, clamp);
		}

		void TextureInOtherContext() { Reg(GIF_A_D_REG_TEX0_2, m_tex0); }

		// 16 bits a texel. With such a palette loaded the palette code does not see that a pending draw to the 32-bit frame
		// buffer writes the next one.
		void LoadPalette(u32 block)
		{
			GIFReg r = {};
			r.TEX0.TBP0 = kTextureBlock;
			r.TEX0.TBW = 2;
			r.TEX0.PSM = PSMT8;
			r.TEX0.TCC = 1;
			r.TEX0.CPSM = PSMCT16;
			r.TEX0.CBP = block;
			r.TEX0.CLD = 1;
			Reg(GIF_A_D_REG_TEX0_1, r);
		}

		// 8x2 pixels, away from every target: upload (0), read (1) or move (2).
		void StartTransfer(u32 dir)
		{
			GIFReg r = {};
			r.BITBLTBUF.SBP = 0x2C00;
			r.BITBLTBUF.SBW = 1;
			r.BITBLTBUF.DBP = 0x2800;
			r.BITBLTBUF.DBW = 1;
			Reg(GIF_A_D_REG_BITBLTBUF, r);
			Reg(GIF_A_D_REG_TRXREG, Value(8 | u64(2) << 32));
			Reg(GIF_A_D_REG_TRXDIR, Value(dir));
		}

		void FinishDraw() { Flush(GSFlushReason::CONTEXTCHANGE); }

		std::tuple<u32, u32, u32, u32> Cursor() const
		{
			return {m_vertex->head, m_vertex->tail, m_vertex->next, m_index->tail};
		}

		std::vector<DrawSeen> m_draws;
		std::string m_order;
		GSVector4i m_read_rect = GSVector4i::zero(); ///< of the last InvalidateLocalMem
		bool m_line_coverage_is_vertex_alpha = true;
		u32 m_depth = 0; // of the vertices that name no road

	private:
		GSHWAutoFlushLevel m_level;
		std::unique_ptr<GSPrivRegSet> m_regs_storage;
		GIFReg m_tex0 = {};
	};

	// The corners that five vertices of a triangle type name, in order. A list leaves two of them waiting.
	std::vector<Pos> Corners(u32 prim, const std::vector<Pos>& v)
	{
		switch (prim)
		{
			case GS_TRIANGLELIST:
				return {v[0], v[1], v[2]};
			case GS_TRIANGLESTRIP:
				return {v[0], v[1], v[2], v[1], v[2], v[3], v[2], v[3], v[4]};
			default:
				return {v[0], v[1], v[2], v[0], v[2], v[3], v[0], v[3], v[4]};
		}
	}

	std::vector<Pos> StripCorners(const std::vector<Pos>& v)
	{
		std::vector<Pos> corners;
		for (size_t i = 1; i < v.size(); i++)
			corners.insert(corners.end(), {v[i - 1], v[i]});
		return corners;
	}

	std::vector<Pos> BothCorners(u32 prim)
	{
		std::vector<Pos> a = Corners(prim, kFirst);
		const std::vector<Pos> b = Corners(prim, kSecond);
		a.insert(a.end(), b.begin(), b.end());
		return a;
	}

	using GsUndrawnPointRoads = ::testing::TestWithParam<std::tuple<Road, bool, u32>>;

	// The transfer code writes debug messages to the device.
	class GsPendingDraw : public ::testing::Test
	{
	protected:
		void SetUp() override { g_gs_device = std::make_unique<GSDeviceNone>(); }
		void TearDown() override
		{
			g_gs_device.reset();
			GSConfig.UserHacks_DrawBuffering = false;
		}
	};
} // namespace

TEST_P(GsUndrawnPointRoads, TheDrawGoesOnWhenTheStateIsBack)
{
	const auto [road, skip_bit, prim] = GetParam();
	DrawProbe p;

	p.Shape(prim, kFirst);
	p.Prim(GS_POINTLIST);
	const auto before = p.Cursor();
	p.Reg(GIF_A_D_REG_TEST_1, DepthTest(ZTST_ALWAYS));
	p.UndrawnPoints(road, skip_bit);
	EXPECT_EQ(p.Cursor(), before);
	p.Reg(GIF_A_D_REG_TEST_1, DepthTest(ZTST_GEQUAL));
	p.UndrawnPoints(road, skip_bit);
	EXPECT_EQ(p.Cursor(), before);
	p.Shape(prim, kSecond);
	p.FinishDraw();

	ASSERT_EQ(p.m_draws.size(), 1u);
	EXPECT_EQ(p.m_draws[0].corners, BothCorners(prim));
	// XYZ2 takes the fog the last vertex left, drawn or not.
	const bool has_fog = road == Road::AddressData || road == Road::PackedXYZF2 || road == Road::FusedXYZF2;
	EXPECT_EQ(p.m_draws[0].last_fog, has_fog ? kPointFog : 0);
}

TEST_P(GsUndrawnPointRoads, AnotherStateOrADrawnPointEndsTheDraw)
{
	const auto [road, skip_bit, prim] = GetParam();
	DrawProbe p;

	p.Shape(prim, kFirst);
	p.UndrawnPoints(road, skip_bit);
	p.Reg(GIF_A_D_REG_TEST_1, DepthTest(ZTST_ALWAYS));
	EXPECT_TRUE(p.m_draws.empty());
	p.Shape(prim, kSecond);
	p.UndrawnPoints(road, skip_bit);
	p.Points(road, kOnScreen, false);
	p.UndrawnPoints(road, skip_bit);
	p.Points(road, kOnScreen, false);
	p.Shape(prim, kFirst);
	p.FinishDraw();

	ASSERT_EQ(p.m_draws.size(), 4u);
	EXPECT_EQ(p.m_draws[0].corners, Corners(prim, kFirst));
	EXPECT_EQ(p.m_draws[1].corners, Corners(prim, kSecond));
	EXPECT_EQ(p.m_draws[2].corners, std::vector<Pos>(4, kOnScreen));
	EXPECT_EQ(p.m_draws[3].corners, Corners(prim, kFirst));
}

INSTANTIATE_TEST_SUITE_P(Roads, GsUndrawnPointRoads,
	::testing::Combine(::testing::Values(Road::AddressData, Road::RegList, Road::PackedXYZ2, Road::PackedXYZF2,
						   Road::FusedXYZ2, Road::FusedXYZF2),
		::testing::Bool(), // off screen, or on it with the skip bit set
		::testing::Values(u32(GS_TRIANGLELIST), u32(GS_TRIANGLESTRIP), u32(GS_TRIANGLEFAN))));

// The point's own offset and scissor say whether it is drawn, not those of the pending draw.
TEST_F(GsPendingDraw, APointInTheOtherContext)
{
	struct Case
	{
		const char* name;
		u32 offset;
		GIFReg scissor;
		Pos point;
		size_t draws;
	};
	const Case cases[] = {
		{"the offset takes it off the screen", 400, Scissor(0, 511), kOnScreen, 1},
		{"the offset brings it onto the screen", 400, Scissor(0, 511), kOffScreen, 3},
		{"outside the scissor", 0, Scissor(0, 99), kOnScreen, 1},
		{"inside a wider scissor", 0, Scissor(0, 639), kOffScreen, 3},
		{"a scissor with nothing in it", 0, Scissor(301, 300), kOnScreen, 1},
	};
	for (const Case& c : cases)
	{
		SCOPED_TRACE(c.name);
		DrawProbe p;
		p.Reg(GIF_A_D_REG_XYOFFSET_2, Value(c.offset << 4));
		p.Reg(GIF_A_D_REG_SCISSOR_2, c.scissor);
		p.Shape(GS_TRIANGLESTRIP, kFirst);
		p.Points(Road::PackedXYZ2, c.point, false, 1);
		p.Shape(GS_TRIANGLESTRIP, kSecond);
		p.FinishDraw();
		EXPECT_EQ(p.m_draws.size(), c.draws);
	}
}

// The triangles after the undrawn primitive read what the ones before it wrote, whatever the engine's auto-flush level says and
// wherever a TEXFLUSH comes. The draw has ended before a line is compared with its triangles, so the lines are drawn there.
TEST_F(GsPendingDraw, ADrawThatReadsItsOwnTargetIsSplit)
{
	struct Case
	{
		const char* name;
		u32 texture, mip;
		GIFReg clamp;
		bool split;
	};
	// A texture that starts one row of pages before the depth buffer has its line 32 in it.
	const Case cases[] = {
		{"elsewhere", kTextureBlock, 0, {}, false},
		{"colour", kFrameBlock, 0, {}, true},
		{"inside the colour buffer", kFrameBlock + 2 * kPage, 0, {}, true},
		{"depth", kDepthBlock, 0, {}, true},
		{"smaller level in the colour buffer", kTextureBlock, kFrameBlock + 2 * kPage, {}, true},
		{"region clamp, last line before the depth buffer", kDepthBlock - 2 * kPage, 0, Clamp(CLAMP_REGION_CLAMP, 0, 31), false},
		{"region clamp, last line in the depth buffer", kDepthBlock - 2 * kPage, 0, Clamp(CLAMP_REGION_CLAMP, 0, 32), true},
		{"region repeat, last line in the depth buffer", kDepthBlock - 2 * kPage, 0, Clamp(CLAMP_REGION_REPEAT, 0, 32), true},
		{"smaller level, last line in the depth buffer", kTextureBlock, kDepthBlock - kPage, Clamp(CLAMP_REGION_CLAMP, 0, 64), true},
	};

	for (const GSHWAutoFlushLevel level : {GSHWAutoFlushLevel::Disabled, GSHWAutoFlushLevel::SpritesOnly, GSHWAutoFlushLevel::Enabled})
	{
		for (const Case& c : cases)
		{
			for (const auto& [texflush, kind] : {std::pair{"none", Undrawns::Points}, {"before", Undrawns::Points}, {"after", Undrawns::Points},
					 {"none", Undrawns::Lines}, {"before", Undrawns::Lines}, {"after", Undrawns::Lines}})
			{
				SCOPED_TRACE(std::string(c.name) + ", TEXFLUSH " + texflush + (kind == Undrawns::Lines ? ", lines" : ", points") + ", level " +
							 std::to_string(static_cast<int>(level)));
				DrawProbe p(level);
				p.Texture(c.texture, c.mip, c.clamp);
				p.Shape(GS_TRIANGLELIST, {kFirst[0], kFirst[1], kFirst[2]}, true);
				if (texflush[0] == 'b')
					p.Reg(GIF_A_D_REG_TEXFLUSH, {});
				p.Undrawn(kind);
				EXPECT_EQ(p.m_draws.size(), c.split ? 1u : 0u);
				if (texflush[0] == 'a')
					p.Reg(GIF_A_D_REG_TEXFLUSH, {});
				p.Shape(GS_TRIANGLELIST, {kSecond[0], kSecond[1], kSecond[2]}, true);
				p.FinishDraw();
				EXPECT_EQ(p.m_draws.size(), !c.split ? 1u : kind == Undrawns::Lines ? 3u : 2u);
			}
		}
	}
}

// Right after the undrawn primitives, and after a drawn one has gone on with the draw. The draw ends for a change of the
// registers, as at a primitive that is drawn.
// A palette that lies in a buffer as a row of pixels. The renderer is told which pixels the load is about to read: the
// software renderer waits for the threads that still draw there.
TEST_F(GsPendingDraw, APaletteInABufferNamesThePixelsItReads)
{
	DrawProbe p;
	GIFReg r = {};
	r.TEXCLUT.CBW = 10;
	r.TEXCLUT.COU = 4;
	r.TEXCLUT.COV = 100;
	p.Reg(GIF_A_D_REG_TEXCLUT, r);
	r.U64 = 0;
	r.TEX0.TBP0 = kTextureBlock;
	r.TEX0.TBW = 2;
	r.TEX0.PSM = PSMT8;
	r.TEX0.CPSM = PSMCT16;
	r.TEX0.CBP = kPaletteBlock;
	r.TEX0.CSM = 1;
	r.TEX0.CLD = 1;
	p.Reg(GIF_A_D_REG_TEX0_1, r);
	EXPECT_TRUE(p.m_read_rect.eq(GSVector4i(64, 100, 64 + 256, 101)))
		<< p.m_read_rect.x << "," << p.m_read_rect.y << " to " << p.m_read_rect.z << "," << p.m_read_rect.w;
}

TEST_F(GsPendingDraw, AnAccessComesAfterTheDraw)
{
	alignas(16) u8 out[64];
	struct Case
	{
		const char* order;
		std::function<void(DrawProbe&)> access;
	};
	const Case cases[] = {
		{"draw palette ", [](DrawProbe& p) { p.LoadPalette(kFrameBlock); }},
		{"draw upload ", [](DrawProbe& p) { p.Upload(); }},
		{"draw read ", [&out](DrawProbe& p) { p.StartTransfer(1); p.InitReadFIFO(out, sizeof(out)); }},
		{"draw move ", [](DrawProbe& p) { p.StartTransfer(2); }},
		// A vsync leaves a draw pending when no display shows its target. The point ended this one.
		{"draw ", [](DrawProbe& p) { p.Flush(GSState::VSYNC); }},
		// A saved state holds GS memory with the draw in it.
		{"draw ", [](DrawProbe& p) {
			 freezeData fd = {};
			 ASSERT_EQ(p.Freeze(&fd, true), 0);
			 std::vector<u8> bytes(fd.size);
			 fd.data = bytes.data();
			 ASSERT_EQ(p.Freeze(&fd, false), 0);
		 }},
	};

	for (const auto& [kind, went_on] : {std::pair{Undrawns::Points, false}, {Undrawns::Points, true}, {Undrawns::Lines, false}, {Undrawns::Lines, true}})
	{
		for (const Case& c : cases)
		{
			SCOPED_TRACE(std::to_string(&c - cases) + c.order + (kind == Undrawns::Lines ? "lines" : "points") + (went_on ? ", the draw went on" : ""));
			DrawProbe p;
			p.LoadPalette(kPaletteBlock);
			p.m_order.clear();
			p.Shape(GS_TRIANGLESTRIP, kFirst, true);
			p.Undrawn(kind);
			if (went_on)
				p.Shape(GS_TRIANGLESTRIP, kSecond, true);
			EXPECT_EQ(p.m_order, "");

			c.access(p);
			EXPECT_EQ(p.m_order, c.order);
			ASSERT_EQ(p.m_draws.size(), 1u);
			EXPECT_EQ(p.m_draws[0].corners, went_on ? BothCorners(GS_TRIANGLESTRIP) : Corners(GS_TRIANGLESTRIP, kFirst));
			EXPECT_EQ(p.m_draws[0].reason, GSState::CONTEXTCHANGE);
		}
	}
}

// Draw buffering looks for an earlier draw with the state of the new one, and reorders. It never looked past a primitive
// that is not drawn. Every line is drawn there.
TEST_F(GsPendingDraw, DrawBufferingKeepsItsRule)
{
	GSConfig.UserHacks_DrawBuffering = true;
	DrawProbe after_triangles;
	after_triangles.Shape(GS_TRIANGLESTRIP, kFirst);
	after_triangles.UndrawnPoints();
	EXPECT_EQ(after_triangles.m_order, "draw ");

	// A point with its skip bit set does not end a draw of points.
	DrawProbe after_points;
	after_points.Points(Road::PackedXYZ2, kOnScreen, false);
	after_points.Reg(GIF_A_D_REG_TEST_1, DepthTest(ZTST_ALWAYS));
	after_points.UndrawnPoints(Road::PackedXYZ2, true);
	EXPECT_EQ(after_points.m_order, "");
	after_points.UndrawnPoints();
	EXPECT_EQ(after_points.m_order, "draw ");

	DrawProbe lines;
	lines.Shape(GS_TRIANGLESTRIP, kFirst, true);
	lines.Undrawn(Undrawns::Lines);
	EXPECT_EQ(lines.m_order, "draw ");
	lines.FinishDraw();
	ASSERT_EQ(lines.m_draws.size(), 2u);
	EXPECT_EQ(lines.m_draws[1].corners, StripCorners(Around(kFirst)));

	// Nor does a skipped vertex mark the draw of a line, which would end it at the next upload.
	DrawProbe skipped;
	skipped.Lines(GS_LINESTRIP);
	skipped.Vertices(Road::PackedXYZ2, {kElsewhere, kFurther});
	skipped.Reg(GIF_A_D_REG_TEST_1, DepthTest(ZTST_ALWAYS));
	skipped.Vertices(Road::PackedXYZ2, {kElsewhere}, true);
	skipped.Upload();
	EXPECT_EQ(skipped.m_order, "upload ");
}

// A strip and a fan of one state are one draw. When it ends inside the fan, the fan goes on from its own first vertex.
TEST_F(GsPendingDraw, AFanGoesOnAfterADrawThatBeganWithAnotherType)
{
	for (const u32 first : {GS_TRIANGLELIST, GS_TRIANGLESTRIP, GS_TRIANGLEFAN})
	{
		SCOPED_TRACE(first);
		DrawProbe p;
		p.Shape(first, kFirst);
		p.Shape(GS_TRIANGLEFAN, {kSecond[0], kSecond[1], kSecond[2]});
		p.Reg(GIF_A_D_REG_TEST_1, DepthTest(ZTST_ALWAYS));
		p.Vertices({kSecond[3]});
		p.FinishDraw();

		std::vector<Pos> before = Corners(first, kFirst);
		before.insert(before.end(), kSecond.begin(), kSecond.begin() + 3);
		ASSERT_EQ(p.m_draws.size(), 2u);
		EXPECT_EQ(p.m_draws[0].corners, before);
		EXPECT_EQ(p.m_draws[1].corners, (std::vector<Pos>{kSecond[0], kSecond[2], kSecond[3]}));
	}
}

// With draw buffering two draws can wait, and the one that is sent can be the older. The vertices of a primitive that is not
// complete are of the type that is sent, and belong to that draw alone.
TEST_F(GsPendingDraw, TheWaitingVerticesOfABufferedDraw)
{
	GSConfig.UserHacks_DrawBuffering = true;
	const GIFReg first_state = Value(0 | 2 << 2 | 0 << 4 | 1 << 6); // Cs * As + Cd
	const GIFReg second_state = Value(0 | 1 << 2 | 0 << 4 | 1 << 6); // (Cs - Cd) * As + Cd
	const std::vector<Pos> third = {{410, 310}, {460, 310}, {410, 360}, {460, 360}};
	const auto blended = [](DrawProbe& p, u32 prim) {
		GIFReg r = {};
		r.PRIM.PRIM = prim;
		r.PRIM.ABE = 1;
		p.Reg(GIF_A_D_REG_PRIM, r);
	};
	const auto two_draws = [&](DrawProbe& p) {
		p.Reg(GIF_A_D_REG_ALPHA_1, first_state);
		blended(p, GS_TRIANGLESTRIP);
		p.Vertices(kFirst);
		p.Reg(GIF_A_D_REG_ALPHA_1, second_state);
		blended(p, GS_TRIANGLESTRIP);
		p.Vertices(kSecond);
		p.Reg(GIF_A_D_REG_ALPHA_1, first_state);
		blended(p, GS_TRIANGLESTRIP);
	};
	std::vector<Pos> with_third = Corners(GS_TRIANGLESTRIP, kFirst);
	with_third.insert(with_third.end(), third.begin(), third.begin() + 3);

	{
		// The first two vertices do not ask whether the state is another, so they still go to the second draw.
		SCOPED_TRACE("a point after a strip that began with skipped vertices");
		DrawProbe p;
		two_draws(p);
		for (const Pos& v : {third[0], third[1]})
			p.Reg(GIF_A_D_REG_XYZ3, Value(v.x << 4 | v.y << 20));
		p.Vertices({third[2]});
		EXPECT_TRUE(p.m_draws.empty());
		blended(p, GS_POINTLIST);
		p.Vertices({kOnScreen});
		p.FinishDraw();
		ASSERT_EQ(p.m_draws.size(), 3u);
		EXPECT_EQ(p.m_draws[0].corners, with_third);
		EXPECT_EQ(p.m_draws[1].corners, Corners(GS_TRIANGLESTRIP, kSecond));
		EXPECT_EQ(p.m_draws[2].corners, std::vector<Pos>{kOnScreen});
	}
	{
		SCOPED_TRACE("a fan that goes on after the older draw");
		DrawProbe p;
		two_draws(p);
		p.Vertices({third[0], third[1], third[2]});
		blended(p, GS_TRIANGLEFAN);
		p.Vertices({third[0], third[1], third[2]});
		EXPECT_TRUE(p.m_draws.empty());
		p.Reg(GIF_A_D_REG_TEST_1, DepthTest(ZTST_ALWAYS));
		p.Vertices({third[3]});
		p.FinishDraw();
		with_third.insert(with_third.end(), third.begin(), third.begin() + 3);
		ASSERT_EQ(p.m_draws.size(), 3u);
		EXPECT_EQ(p.m_draws[0].corners, with_third);
		EXPECT_EQ(p.m_draws[1].corners, Corners(GS_TRIANGLESTRIP, kSecond));
		EXPECT_EQ(p.m_draws[2].corners, (std::vector<Pos>{third[0], third[2], third[3]}));
	}
}

using GsLeftOutLines = ::testing::TestWithParam<std::tuple<Road, u32, u32, GSHWAutoFlushLevel>>;

TEST_P(GsLeftOutLines, TheDrawGoesOnAfterThem)
{
	const auto [road, line, prim, level] = GetParam();
	DrawProbe p(level);
	p.AttributesOfEveryRoad();

	p.Shape(prim, kFirst, true);
	p.Lines(line);
	p.Vertices(road, Around(kFirst));
	p.Shape(prim, kSecond, true);
	p.Lines(line);
	p.Vertices(road, Around(kSecond));
	p.Lines(line);
	p.Vertices(road, {kFirst[0], kFirst[1], kFirst[2]});
	p.Reg(GIF_A_D_REG_TEST_1, DepthTest(ZTST_ALWAYS));
	EXPECT_TRUE(p.m_draws.empty());
	p.Shape(prim, kFirst, true);
	p.FinishDraw();

	ASSERT_EQ(p.m_draws.size(), 2u);
	EXPECT_EQ(p.m_draws[0].corners, BothCorners(prim));
	EXPECT_EQ(p.m_draws[1].corners, Corners(prim, kFirst));
}

TEST_P(GsLeftOutLines, ALineOfAnotherKindIsDrawn)
{
	const auto [road, line, prim, level] = GetParam();
	const std::vector<Pos> corners = (line == GS_LINELIST) ? Around(kFirst) : StripCorners(Around(kFirst));
	struct Case
	{
		const char* name;
		bool vertex_alpha, texture, texture_alpha, antialiased;
	};
	const Case cases[] = {
		{"the renderer draws the coverage", false, true, true, true},
		{"no texture", true, false, true, true},
		{"a texture without alpha", true, true, false, true},
		{"not antialiased", true, true, true, false},
	};
	for (const Case& c : cases)
	{
		SCOPED_TRACE(c.name);
		DrawProbe p(level);
		p.AttributesOfEveryRoad();
		p.m_line_coverage_is_vertex_alpha = c.vertex_alpha;
		p.TextureAlpha(c.texture_alpha);
		p.Shape(prim, kFirst, true);
		p.Lines(line, c.texture, c.antialiased);
		p.Vertices(road, Around(kFirst));
		p.Shape(prim, kSecond, true);
		p.FinishDraw();

		ASSERT_EQ(p.m_draws.size(), 3u);
		EXPECT_EQ(p.m_draws[0].corners, Corners(prim, kFirst));
		EXPECT_EQ(p.m_draws[1].corners, corners);
		EXPECT_EQ(p.m_draws[2].corners, Corners(prim, kSecond));
	}
}

// A line that lies along no edge just drawn is a thing of its own, such as a wire. It ends the draw before it.
TEST_P(GsLeftOutLines, ALineOfItsOwnIsDrawn)
{
	const auto [road, line, prim, level] = GetParam();
	const std::vector<Pos> with_a_corner = {kFirst[0], kElsewhere};
	const std::vector<Pos> from_one_to_the_other = {kFirst[0], kSecond[0]};
	const std::vector<Pos> edge = {kFirst[0], kFirst[1]};
	struct Case
	{
		const char* name;
		std::vector<Pos> line;
		std::function<void(DrawProbe&)> change; // between the triangles and the line
	};
	const Case cases[] = {
		{"shares one end", with_a_corner, [](DrawProbe&) {}},
		{"joins two triangles", from_one_to_the_other, [](DrawProbe&) {}},
		{"another texture", edge, [](DrawProbe& p) { p.Texture(kTextureBlock + kPage); }},
		{"another depth test", edge, [](DrawProbe& p) { p.Reg(GIF_A_D_REG_TEST_1, DepthTest(ZTST_ALWAYS)); }},
		{"another target", edge, [](DrawProbe& p) { p.Reg(GIF_A_D_REG_FRAME_1, Value(4 | 8 << 16)); }},
		{"no length, at a corner", {kFirst[0], kFirst[0]}, [](DrawProbe&) {}},
	};
	for (const Case& c : cases)
	{
		SCOPED_TRACE(c.name);
		DrawProbe p(level);
		p.AttributesOfEveryRoad();
		p.Shape(prim, kFirst, true);
		p.Shape(prim, kSecond, true);
		c.change(p);
		p.Lines(line);
		p.Vertices(road, c.line);
		p.Lines(line);
		p.Vertices(road, c.line); // nor does the first line make the second one an edge
		p.Shape(prim, kFirst, true);
		p.FinishDraw();

		ASSERT_EQ(p.m_draws.size(), 3u);
		EXPECT_EQ(p.m_draws[0].corners, BothCorners(prim));
		EXPECT_EQ(p.m_draws[1].corners, (std::vector<Pos>{c.line[0], c.line[1], c.line[0], c.line[1]}));
		EXPECT_EQ(p.m_draws[2].corners, Corners(prim, kFirst));
	}
}

// The lines between two primitives that are drawn are a batch. From the first one along an edge on, its lines are left out.
TEST_P(GsLeftOutLines, ABatchBeginsWithItsFirstEdge)
{
	const auto [road, line, prim, level] = GetParam();
	const std::vector<Pos> edge = {kFirst[0], kFirst[1]};
	const std::vector<Pos> own = {kElsewhere, kFurther};
	using Step = std::function<void(DrawProbe&)>;
	const auto lines = [line, road](const std::vector<Pos>& v) -> Step {
		return [line, road, v](DrawProbe& p) {
			p.Lines(line);
			p.Vertices(road, v);
		};
	};
	const auto triangles = [prim](const std::vector<Pos>& v) -> Step { return [prim, v](DrawProbe& p) { p.Shape(prim, v, true); }; };
	const Step other_state = [](DrawProbe& p) { p.Reg(GIF_A_D_REG_TEST_1, DepthTest(ZTST_ALWAYS)); };
	const Step state_back = [](DrawProbe& p) { p.Reg(GIF_A_D_REG_TEST_1, DepthTest(ZTST_GEQUAL)); };
	const std::vector<Pos> first = Corners(prim, kFirst), second = Corners(prim, kSecond);
	const std::vector<Pos> own_twice = {own[0], own[1], own[0], own[1]};
	struct Case
	{
		const char* name;
		std::vector<Step> steps; // after the first triangles
		std::vector<std::vector<Pos>> draws;
	};
	const Case cases[] = {
		{"the first line has an edge", {lines(edge), lines(own), lines(own)}, {first}},
		{"the second line has an edge", {lines(own), lines(edge), lines(own)}, {first, own}},
		{"the third line has an edge", {lines(own), lines(own), lines(edge), lines(own)}, {first, own_twice}},
		{"no line has an edge", {lines(own), lines(own)}, {first, own_twice}},
		{"an edge of the triangles before the last ones", {lines(own), triangles(kSecond), lines(own), lines(edge)}, {first, own, second, {own[0], own[1], edge[0], edge[1]}}},
		{"another state", {lines(edge), other_state, lines(own), lines(own)}, {first, own_twice}},
		{"another state, no line in it", {lines(edge), other_state, state_back, lines(own)}, {first}},
		{"a triangle elsewhere", {lines(edge), triangles(kSecond), lines(own)}, {BothCorners(prim), own}},
		{"a triangle elsewhere, then its edge", {lines(edge), triangles(kSecond), lines({kSecond[1], kSecond[0]}), lines(own)}, {BothCorners(prim)}},
		{"a culled triangle", {lines(edge), triangles(std::vector<Pos>(3, kOffScreen)), lines(own)}, {first}},
		{"a sprite", {lines(edge), [&own](DrawProbe& p) { p.Shape(GS_SPRITE, own, true); }, lines(own), lines(edge)}, {first, own, {own[0], own[1], edge[0], edge[1]}}},
		{"a sprite after a line of its own", {lines(own), [&own](DrawProbe& p) { p.Shape(GS_SPRITE, own, true); }, lines(edge)}, {first, own, own, edge}},
		{"the draw ends", {lines(edge), [](DrawProbe& p) { p.FinishDraw(); }, lines(own)}, {first, own}},
		{"the draw ends, and one as large follows", {lines(edge), [](DrawProbe& p) { p.FinishDraw(); }, triangles(kSecond), lines(own)}, {first, second, own}},
	};
	for (const Case& c : cases)
	{
		SCOPED_TRACE(c.name);
		DrawProbe p(level);
		p.AttributesOfEveryRoad();
		p.Shape(prim, kFirst, true);
		for (const Step& step : c.steps)
			step(p);
		p.FinishDraw();

		ASSERT_EQ(p.m_draws.size(), c.draws.size());
		for (size_t i = 0; i < c.draws.size(); i++)
			EXPECT_EQ(p.m_draws[i].corners, c.draws[i]);
	}
}

// The skip bit, or a register that does not draw, leaves out the line that the vertex completes. The strip goes on from it.
TEST_P(GsLeftOutLines, SkippedVertices)
{
	const auto [road, line, prim, level] = GetParam();
	DrawProbe p(level);
	p.AttributesOfEveryRoad();
	p.Shape(prim, kFirst, true);
	p.Lines(line);
	p.Vertices(road, Around(kFirst), true);
	p.Lines(line);
	p.Vertices(road, {kElsewhere, kFurther}, true);
	p.Vertices(road, {kFurther, kFirst[0], kFirst[1], kFirst[2]}, true); // a list has a whole number of lines
	p.Shape(prim, kSecond, true);
	EXPECT_TRUE(p.m_draws.empty());

	// Only the skipped line had an edge.
	p.Lines(line);
	p.Vertices(road, {kSecond[0], kSecond[1]}, true);
	p.Lines(line);
	p.Vertices(road, {kElsewhere, kFurther});
	p.FinishDraw();
	ASSERT_EQ(p.m_draws.size(), 2u);
	EXPECT_EQ(p.m_draws[0].corners, BothCorners(prim));
	EXPECT_EQ(p.m_draws[1].corners, (std::vector<Pos>{kElsewhere, kFurther}));

	// The vertex that completes the line says whether it is skipped. Its first vertex can have the bit.
	for (const bool edge : {true, false})
	{
		SCOPED_TRACE(edge);
		DrawProbe mixed(level);
		mixed.AttributesOfEveryRoad();
		mixed.Shape(prim, kFirst, true);
		mixed.Lines(line);
		mixed.Vertices(road, {edge ? kFirst[0] : kElsewhere}, true);
		mixed.Vertices(road, {edge ? kFirst[1] : kFurther});
		mixed.FinishDraw();
		ASSERT_EQ(mixed.m_draws.size(), edge ? 1u : 2u);
		if (!edge)
			EXPECT_EQ(mixed.m_draws[1].corners, (std::vector<Pos>{kElsewhere, kFurther}));
	}
}

INSTANTIATE_TEST_SUITE_P(Roads, GsLeftOutLines,
	::testing::Combine(::testing::Values(Road::AddressData, Road::RegList, Road::PackedXYZ2, Road::PackedXYZF2,
						   Road::FusedXYZ2, Road::FusedXYZF2),
		::testing::Values(u32(GS_LINELIST), u32(GS_LINESTRIP)), ::testing::Values(u32(GS_TRIANGLESTRIP), u32(GS_TRIANGLEFAN)),
		::testing::Values(GSHWAutoFlushLevel::Disabled, GSHWAutoFlushLevel::SpritesOnly, GSHWAutoFlushLevel::Enabled)));

// Whatever comes before the line and is no textured triangle that was drawn.
TEST_F(GsPendingDraw, ALineWithNoTriangleIsDrawn)
{
	const std::vector<Pos> line = {{60, 60}, {10, 10}};
	struct Case
	{
		const char* name;
		size_t draws;
		std::function<void(DrawProbe&)> before;
	};
	const Case cases[] = {
		{"nothing", 0, [](DrawProbe&) {}},
		{"points", 1, [&line](DrawProbe& p) { p.Shape(GS_POINTLIST, line, true); }},
		{"a sprite", 1, [&line](DrawProbe& p) { p.Shape(GS_SPRITE, line, true); }},
		{"the same line, not antialiased", 1, [&line](DrawProbe& p) { p.Shape(GS_LINELIST, line, true); }},
		{"a triangle without a texture", 1, [](DrawProbe& p) { p.Shape(GS_TRIANGLELIST, {{10, 10}, {60, 60}, {10, 60}}); }},
		{"a triangle with nothing in it", 0, [&line](DrawProbe& p) { p.Shape(GS_TRIANGLELIST, {line[0], line[1], line[0]}, true); }},
		{"the draw before the last", 2, [](DrawProbe& p) {
			 p.Shape(GS_TRIANGLELIST, {{10, 10}, {60, 60}, {10, 60}}, true);
			 p.Shape(GS_SPRITE, {{100, 100}, {120, 120}}, true);
		 }},
	};
	for (const Case& c : cases)
	{
		SCOPED_TRACE(c.name);
		DrawProbe p;
		c.before(p);
		p.Lines(GS_LINELIST);
		p.Vertices(line);
		p.FinishDraw();
		ASSERT_EQ(p.m_draws.size(), c.draws + 1);
		EXPECT_EQ(p.m_draws.back().corners, line);
	}
}

// The ends of the line are vertices of the triangle in everything. A frame round a picture has the corners of the picture and
// a colour of its own.
TEST_F(GsPendingDraw, ALineWithOtherVerticesIsDrawn)
{
	struct Case
	{
		const char* name;
		bool drawn;
		std::function<void(DrawProbe&)> first_end, second_end;
	};
	const auto nothing = [](DrawProbe&) {};
	const Case cases[] = {
		{"the same", false, nothing, nothing},
		{"another colour", true, [](DrawProbe& p) { p.Colour(0x80FFFFFF); }, nothing},
		{"another alpha", true, [](DrawProbe& p) { p.Colour(0x40808080); }, nothing},
		{"another colour at the second end", true, nothing, [](DrawProbe& p) { p.Colour(0x80FFFFFF); }},
		{"other texture coordinates", true, [](DrawProbe& p) { p.TextureCoordinates(9, 9); }, nothing},
		{"other texture coordinates at the second end", true, nothing, [](DrawProbe& p) { p.TextureCoordinates(9, 9); }},
		{"another depth", true, [](DrawProbe& p) { p.m_depth = 7; }, nothing},
		{"another depth at the second end", true, nothing, [](DrawProbe& p) { p.m_depth = 7; }},
		{"another fog", true, [](DrawProbe& p) { p.Reg(GIF_A_D_REG_FOG, Value(u64(9) << 56)); }, nothing},
		{"another fog at the second end", true, nothing, [](DrawProbe& p) { p.Reg(GIF_A_D_REG_FOG, Value(u64(9) << 56)); }},
	};
	for (const Case& c : cases)
	{
		for (const bool after_a_miss : {false, true})
		{
			SCOPED_TRACE(std::string(c.name) + (after_a_miss ? ", after a line of its own" : ""));
			DrawProbe p;
			p.Colour(0x80808080);
			p.TextureCoordinates(5, 5);
			p.Shape(GS_TRIANGLESTRIP, kFirst, true);
			if (after_a_miss)
			{
				p.Lines(GS_LINELIST);
				p.Vertices({kElsewhere, kFurther});
			}
			p.Lines(GS_LINELIST);
			c.first_end(p);
			p.Vertices({kFirst[0]});
			c.second_end(p);
			p.Vertices({kFirst[1]});
			p.FinishDraw();
			ASSERT_EQ(p.m_draws.size(), 1u + (c.drawn || after_a_miss));
			std::vector<Pos> lines;
			if (after_a_miss)
				lines = {kElsewhere, kFurther};
			if (c.drawn)
				lines.insert(lines.end(), {kFirst[0], kFirst[1]});
			if (!lines.empty())
				EXPECT_EQ(p.m_draws[1].corners, lines);
		}
	}
}

// The same where the whole vertex comes at once, and is not in the vertex registers before its kick.
TEST_F(GsPendingDraw, ALineWithOtherVerticesOnAFusedRoad)
{
	using V = DrawProbe::FusedVertex;
	const V a = {kFirst[0]}, b = {kFirst[1]};
	struct Case
	{
		const char* name;
		bool drawn;
		V first, second;
	};
	const Case cases[] = {
		{"the same", false, a, b},
		{"another colour", true, {a.pos, 9}, b},
		{"another colour at the second end", true, a, {b.pos, 9}},
		{"other texture coordinates", true, {a.pos, 0, 0.5f}, b},
		{"other texture coordinates at the second end", true, a, {b.pos, 0, 0.5f}},
	};
	for (const Road road : {Road::FusedXYZ2, Road::FusedXYZF2})
	{
		for (const Case& c : cases)
		{
			SCOPED_TRACE(std::string(c.name) + (road == Road::FusedXYZ2 ? ", XYZ2" : ", XYZF2"));
			DrawProbe p;
			p.Prim(GS_TRIANGLESTRIP, true);
			p.FusedVertices(road, {a, b, {kFirst[2]}});
			p.Lines(GS_LINELIST);
			p.FusedVertices(road, {c.first, c.second});
			p.FinishDraw();
			ASSERT_EQ(p.m_draws.size(), c.drawn ? 2u : 1u);
			if (c.drawn)
				EXPECT_EQ(p.m_draws[1].corners, (std::vector<Pos>{a.pos, b.pos}));
		}
	}
}

// Everything in PRIM but the type and the antialiasing.
TEST_F(GsPendingDraw, ALineWithAnotherPrimIsDrawn)
{
	constexpr u32 IIP = 1 << 3, FGE = 1 << 5, ABE = 1 << 6, CTXT = 1 << 9;
	for (const u32 bit : {0u, IIP, FGE, ABE, CTXT})
	{
		SCOPED_TRACE(bit);
		DrawProbe p;
		// The other context has the same registers.
		p.Reg(GIF_A_D_REG_SCISSOR_2, Scissor(0, 511));
		p.Reg(GIF_A_D_REG_FRAME_2, Value(kFrameBlock / kPage | 8 << 16));
		p.Reg(GIF_A_D_REG_ZBUF_2, Value(kDepthBlock / kPage));
		p.Reg(GIF_A_D_REG_TEST_2, DepthTest(ZTST_GEQUAL));
		p.TextureInOtherContext();
		p.Shape(GS_TRIANGLESTRIP, kFirst, true);
		p.Lines(GS_LINELIST, true, true, bit);
		p.Vertices({kFirst[0], kFirst[1]});
		p.FinishDraw();
		EXPECT_EQ(p.m_draws.size(), bit ? 2u : 1u);
	}
}

// The last 64 triangles of the draw are looked at, those that came since the last line among them.
TEST_F(GsPendingDraw, HowFarBackAnEdgeCanBe)
{
	const std::vector<Pos> triangle = {kFirst[0], kFirst[1], kFirst[2]};
	const auto others = [](DrawProbe& p, int count) {
		p.Prim(GS_TRIANGLELIST, true);
		for (int i = 0; i < count; i++)
			p.Vertices({{100 + i, 100}, {150 + i, 100}, {100 + i, 150}});
	};
	const auto lines = [](DrawProbe& p, const std::vector<Pos>& of) {
		p.Lines(GS_LINESTRIP);
		p.Vertices(Around(of));
	};
	for (const int already : {0, 1, 63, 64, 100})
	{
		for (const int after : {0, 1, 63, 64, 100})
		{
			SCOPED_TRACE(std::to_string(already) + " triangles before it, " + std::to_string(after) + " after");
			DrawProbe p;
			others(p, already);
			if (already)
				lines(p, {{99 + already, 100}, {149 + already, 100}, {99 + already, 150}});
			p.Shape(GS_TRIANGLELIST, triangle, true);
			others(p, after);
			EXPECT_TRUE(p.m_draws.empty());
			lines(p, triangle);
			EXPECT_EQ(p.m_draws.size(), after < 64 ? 0u : 1u);
			p.FinishDraw();
			EXPECT_EQ(p.m_draws.size(), after < 64 ? 1u : 2u);
		}
	}
}

// What comes between the triangles and the line has another texture, and the line has it too.
TEST_F(GsPendingDraw, AnEdgeWithATextureThatCameLater)
{
	struct Case
	{
		const char* name;
		size_t draws;
		std::function<void(DrawProbe&)> between;
	};
	const Case cases[] = {
		{"a culled triangle, after the draw has ended", 1, [](DrawProbe& p) {
			 p.FinishDraw();
			 p.Texture(kTextureBlock + kPage);
			 p.Shape(GS_TRIANGLESTRIP, std::vector<Pos>(3, kOffScreen), true);
		 }},
		{"a sprite", 2, [](DrawProbe& p) {
			 p.Texture(kTextureBlock + kPage);
			 p.Shape(GS_SPRITE, {kElsewhere, kFurther}, true);
		 }},
		{"a line that is not antialiased", 2, [](DrawProbe& p) {
			 p.Texture(kTextureBlock + kPage);
			 p.Shape(GS_LINELIST, {kElsewhere, kFurther}, true);
		 }},
	};
	for (const Case& c : cases)
	{
		for (const bool drawn_line_first : {false, true})
		{
			SCOPED_TRACE(std::string(c.name) + (drawn_line_first ? ", then a line of its own" : ""));
			DrawProbe p;
			p.Shape(GS_TRIANGLESTRIP, kFirst, true);
			p.Undrawn(Undrawns::Lines);
			EXPECT_TRUE(p.m_draws.empty());
			c.between(p);
			std::vector<Pos> strip = Around(kFirst);
			if (drawn_line_first)
				strip.insert(strip.begin(), kElsewhere);
			p.Lines(GS_LINESTRIP);
			p.Vertices(strip);
			p.FinishDraw();
			EXPECT_EQ(p.m_draws.size(), c.draws + 1);
			EXPECT_EQ(p.m_draws.back().corners, StripCorners(strip));
		}
	}
}

// A vsync leaves a draw pending when no display shows its target. Lines that were not drawn while no draw was pending do not
// change that for the draw after them.
TEST_F(GsPendingDraw, LinesWithNoDrawBeforeThem)
{
	DrawProbe p;
	p.Lines(GS_LINESTRIP);
	p.Vertices({kOffScreen, kOffScreen, kOffScreen});
	p.Shape(GS_TRIANGLESTRIP, kFirst, true);
	p.Flush(GSState::VSYNC);
	EXPECT_TRUE(p.m_draws.empty());
	p.FinishDraw();
	EXPECT_EQ(p.m_draws.size(), 1u);
}

// The draw before a line that is drawn ends when the line is complete, with its first vertex waiting. That vertex can be the
// last one of a line that was left out.
TEST_F(GsPendingDraw, ADrawnLineKeepsItsFirstVertex)
{
	for (const u32 before : {GS_POINTLIST, GS_LINELIST, GS_LINESTRIP, GS_TRIANGLELIST, GS_TRIANGLESTRIP, GS_TRIANGLEFAN, GS_SPRITE})
	{
		for (const bool upload : {false, true})
		{
			for (const bool after_an_edge : {false, true})
			{
				if (after_an_edge && GSUtil::GetPrimClass(before) != GS_TRIANGLE_CLASS)
					continue;
				SCOPED_TRACE(std::to_string(before) + (upload ? ", upload" : "") + (after_an_edge ? ", after an edge" : ""));
				DrawProbe p;
				p.Shape(before, {{10, 10}, {60, 60}, {110, 20}, {160, 90}, {210, 10}}, true);
				p.Lines(GS_LINESTRIP);
				if (after_an_edge)
					p.Vertices({{10, 10}, {60, 60}});
				p.Vertices({{110, 20}});
				EXPECT_TRUE(p.m_draws.empty());
				if (upload)
				{
					p.Upload();
					EXPECT_EQ(p.m_draws.size(), 1u);
				}
				if (after_an_edge)
					p.Reg(GIF_A_D_REG_TEST_1, DepthTest(ZTST_ALWAYS));
				p.Vertices({kElsewhere});
				p.FinishDraw();

				ASSERT_EQ(p.m_draws.size(), 2u);
				EXPECT_EQ(p.m_draws[1].corners, (std::vector<Pos>{{110, 20}, kElsewhere}));
			}
		}
	}
}

// The hardware renderer and the software one, and the hardware renderer with the GS thread split. A device that expands the
// lines in its vertex shader draws their coverage.
class GsLeftOutLinesByRenderer : public GSHWDrawHarness::Fixture, public ::testing::WithParamInterface<bool>
{
protected:
	void TearDown() override
	{
		g_gs_front.reset();
		Fixture::TearDown();
	}
};

TEST_P(GsLeftOutLinesByRenderer, WhereTheCoverageCannotBeDrawn)
{
	GSConfig.BackThread = GetParam();
	GSConfig.BackThreadResolved = GetParam();
	m_device_api = GetParam() ? RenderAPI::Vulkan : RenderAPI::None;
	BringUp();
	ASSERT_EQ(m_gs->IsBackThreadRunning(), GetParam());
	if (GetParam())
	{
		g_gs_front = std::make_unique<GSFrontState>(m_gs);
		g_gs_front->SetRegsMem(reinterpret_cast<u8*>(m_priv_regs.get()));
		g_gs_front->ResetPCRTC();
	}
	GSState& gs = g_gs_front ? static_cast<GSState&>(*g_gs_front) : *m_gs;

	const auto send = [&gs](u32 type, bool texture, int moved = 0) {
		GSHWDrawHarness::Packet p;
		Environment(p, 0, PSMCT32);
		Texture(p, 0x3000, PSMCT32);
		for (const Pos& v : kFirst)
			p.Vertex((v.x + moved) << 4, v.y << 4, 0, v.x << 4, v.y << 4);
		GIFRegPRIM prim = {};
		prim.PRIM = type;
		prim.TME = texture;
		prim.FST = 1;
		prim.AA1 = type == GS_LINESTRIP;
		p.Queue(gs, prim);
	};
	const auto draws = [&](bool texture, int moved = 0) {
		send(GS_TRIANGLESTRIP, true);
		send(GS_LINESTRIP, texture, moved);
		send(GS_TRIANGLESTRIP, true);
		gs.Flush(GSState::CONTEXTCHANGE);
		gs.DrainBackQueue();
		return std::exchange(m_device->m_draws, 0u);
	};

	EXPECT_EQ(draws(true), 1u);
	EXPECT_EQ(draws(false), 3u);
	EXPECT_EQ(draws(true, 7), 3u); // along no edge
	m_device->MutableFeatures().vs_expand = true;
	m_device->MutableFeatures().texture_barrier = true;
	m_device->MutableFeatures().aa1 = true;
	EXPECT_EQ(draws(true), 3u);
	m_device->MutableFeatures().aa1 = false;
	EXPECT_EQ(draws(true), 1u);
}

INSTANTIATE_TEST_SUITE_P(Split, GsLeftOutLinesByRenderer, ::testing::Bool());

TEST_F(GsPendingDraw, TheSoftwareRendererDrawsEveryLine)
{
	const std::unique_ptr<GSRenderer> sw(MULTI_ISA_SELECT(makeGSRendererSW)(0));
	EXPECT_FALSE(sw->LineCoverageIsVertexAlpha());
}
