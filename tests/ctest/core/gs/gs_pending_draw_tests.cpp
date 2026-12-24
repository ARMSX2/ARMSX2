// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What ends the draw that waits in the vertex buffer, and what is left there after it.
//
// A point that is not drawn, because it is off screen or its skip bit is set, does not end the pending draw. The next
// primitive that is drawn goes on with the draw if it has its state. What reads or writes GS memory in between still
// comes after the draw, and a draw that reads its own target is split at the point.
//
// All of it goes through Transfer, on every road a point can arrive by. Rides gs_vertex_tests.

#include <gtest/gtest.h>

#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

#include "GS/GS.h"
#include "GS/GSState.h"
#include "GS/Renderers/Null/GSDeviceNone.h"
#include "SaveState.h"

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

	struct Pos
	{
		int x, y;
		bool operator==(const Pos& o) const { return x == o.x && y == o.y; }
	};

	constexpr Pos kOffScreen = {600, 100};
	constexpr Pos kOnScreen = {300, 300};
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
		bool InvalidateLocalMem(const GIFRegBITBLTBUF&, const GSVector4i&, bool clut) override
		{
			const char* const what = clut ? "palette " : "read ";
			if (!m_order.ends_with(what)) // a palette asks once a block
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
				Reg(GIF_A_D_REG_XYZ2, r);
			}
		}

		// Two points at `p`, on the given road. The layouts with an F field have kPointFog in it.
		void Points(Road road, Pos p, bool skip_bit, u32 context = 0)
		{
			Prim(GS_POINTLIST, false, context);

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
			const GIFPackedReg rgba = {};
			constexpr u64 stq_rgba = u64(GIF_REG_STQ) | (u64(GIF_REG_RGBA) << 4);

			switch (road)
			{
				case Road::AddressData:
					Reg(skip_bit ? GIF_A_D_REG_XYZ3 : GIF_A_D_REG_XYZ2, reg);
					Reg(skip_bit ? GIF_A_D_REG_XYZF3 : GIF_A_D_REG_XYZF2, reg_fog);
					break;
				case Road::RegList:
				{
					GIFPackedReg two;
					two.U64[0] = two.U64[1] = reg.U64;
					Send(2, GIF_FLG_REGLIST, 1, skip_bit ? GIF_REG_XYZ3 : GIF_REG_XYZ2, {two});
					break;
				}
				case Road::PackedXYZ2:
				case Road::PackedXYZF2:
					Send(2, GIF_FLG_PACKED, 1, road == Road::PackedXYZ2 ? GIF_REG_XYZ2 : GIF_REG_XYZF2, {xyz, xyz});
					break;
				case Road::FusedXYZ2:
				case Road::FusedXYZF2:
					Send(2, GIF_FLG_PACKED, 3, stq_rgba | (u64(road == Road::FusedXYZ2 ? GIF_REG_XYZ2 : GIF_REG_XYZF2) << 8),
						{st, rgba, xyz, st, rgba, xyz});
					break;
			}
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
			Reg(GIF_A_D_REG_TEX0_1, r);
			Reg(GIF_A_D_REG_TEX1_1, Value(mip_block ? 1 << 2 | 2 << 6 : 0)); // MXL 1, MMIN 2
			Reg(GIF_A_D_REG_MIPTBP1_1, Value(mip_block | 1 << 14));
			Reg(GIF_A_D_REG_CLAMP_1, clamp);
		}

		// 16 bits a texel. With such a palette loaded the palette code does not see that a pending draw to the 32-bit frame
		// buffer writes the next one.
		void LoadPalette(u32 block)
		{
			GIFReg r = {};
			r.TEX0.TBP0 = kTextureBlock;
			r.TEX0.TBW = 2;
			r.TEX0.PSM = PSMT8;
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

	private:
		GSHWAutoFlushLevel m_level;
		std::unique_ptr<GSPrivRegSet> m_regs_storage;
	};

	const std::vector<Pos> kFirst = {{10, 10}, {60, 10}, {10, 60}, {60, 60}, {110, 10}};
	const std::vector<Pos> kSecond = {{210, 110}, {260, 110}, {210, 160}, {260, 160}, {310, 110}};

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

// The triangles after the point read what the ones before it wrote, whatever the engine's auto-flush level says and
// wherever a TEXFLUSH comes.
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
			for (const char* const texflush : {"none", "before the point", "after the point"})
			{
				SCOPED_TRACE(std::string(c.name) + ", TEXFLUSH " + texflush + ", level " + std::to_string(static_cast<int>(level)));
				DrawProbe p(level);
				p.Texture(c.texture, c.mip, c.clamp);
				p.Shape(GS_TRIANGLELIST, {kFirst[0], kFirst[1], kFirst[2]}, true);
				if (texflush[0] == 'b')
					p.Reg(GIF_A_D_REG_TEXFLUSH, {});
				p.UndrawnPoints();
				EXPECT_EQ(p.m_draws.size(), c.split ? 1u : 0u);
				if (texflush[0] == 'a')
					p.Reg(GIF_A_D_REG_TEXFLUSH, {});
				p.Shape(GS_TRIANGLELIST, {kSecond[0], kSecond[1], kSecond[2]}, true);
				p.FinishDraw();
				EXPECT_EQ(p.m_draws.size(), c.split ? 2u : 1u);
			}
		}
	}
}

// Right after the point, and after a primitive has gone on with the draw. The draw ends as the point used to end it: for a
// change of the registers.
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
		{"draw upload ", [](DrawProbe& p) { p.StartTransfer(0); p.Send(4, GIF_FLG_IMAGE, 0, 0, std::vector<GIFPackedReg>(4)); }},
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

	for (const bool went_on : {false, true})
	{
		for (const Case& c : cases)
		{
			SCOPED_TRACE(std::to_string(&c - cases) + c.order + (went_on ? "after the draw went on" : "after the point"));
			DrawProbe p;
			p.LoadPalette(kPaletteBlock);
			p.m_order.clear();
			p.Shape(GS_TRIANGLESTRIP, kFirst);
			p.UndrawnPoints();
			if (went_on)
				p.Shape(GS_TRIANGLESTRIP, kSecond);
			EXPECT_EQ(p.m_order, "");

			c.access(p);
			EXPECT_EQ(p.m_order, c.order);
			ASSERT_EQ(p.m_draws.size(), 1u);
			EXPECT_EQ(p.m_draws[0].corners, went_on ? BothCorners(GS_TRIANGLESTRIP) : Corners(GS_TRIANGLESTRIP, kFirst));
			EXPECT_EQ(p.m_draws[0].reason, GSState::CONTEXTCHANGE);
		}
	}
}

// Draw buffering looks for an earlier draw with the state of the new one, and reorders. It never looked past a point.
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
