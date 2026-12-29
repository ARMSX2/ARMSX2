// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Console-conformance pins for the CLUT (GSClut), from the gs-clut hardware
// capture (SCPH-30001, 2026-08-11).
//
// Two measured rules, and one measured non-rule kept as a guard:
//
//   - For an eight-bit index into a 32-bit palette, CSA is ORed into the CLUT
//     group an entry reads: group = (entry >> 4) | CSA. The shipped
//     add-and-clamp (min(group + CSA, 15)) agrees at CSA 0 and 15 and is wrong
//     everywhere between -- 1,536/1,536 readings for the OR against 1,312 for
//     the clamp, 1,504 of them separating. The capture's decoupled rows load
//     at one CSA and sample at another with CLD=0, which is what these tests
//     reproduce.
//   - CPSM decodes two bits: bit 1 selects the entry width (set means 16-bit)
//     and bit 3 selects the S block layout. Silicon loads the four
//     undocumented values 0x03/0x08/0x09/0x0B accordingly; our dispatch sent
//     them to WriteCLUT_NULL and the read expansion skipped them entirely.
//     (Measured one case per storage mode; CSM1 scope.)
//   - For a FOUR-bit index the CSA roles cancel (the load slot and the read
//     slot are the same), so the memory read does not move. Our model was
//     already right (512/512) -- pinned here so the OR fix never leaks into
//     the four-bit path.

#include "GS/GSClut.h"
#include "GS/GSLocalMemory.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <vector>

namespace
{
// Distinct, nonzero seed per texel so a palette entry sourced from the wrong
// word always reads as a different value, and unwritten memory (zero) never
// masquerades as a valid entry.
u32 Seed32(int x, int y)
{
	return 0x40000000u | ((u32)(y & 0xff) << 16) | ((u32)(x & 0xff) << 4) | 1u;
}

u16 Seed16(int x, int y)
{
	return (u16)(0x8000u | ((y & 0x1f) << 8) | ((x & 0x1f) << 2) | 1u);
}

GIFRegTEX0 ClutTEX0(u32 cbp, u32 cpsm, u32 csa, u32 cld, u32 psm)
{
	GIFRegTEX0 t = {};
	t.CBP = cbp;
	t.CPSM = cpsm;
	t.CSM = 0;
	t.CSA = csa;
	t.CLD = cld;
	t.PSM = psm;
	return t;
}

class GSClutTest : public ::testing::Test
{
protected:
	void SetUp() override
	{
		m_mem = new GSLocalMemory();
		m_clut = new GSClut(m_mem);
		m_texa.U64 = 0;
		m_texa.TA0 = 0x33;
		m_texa.TA1 = 0xcc;
	}

	void TearDown() override
	{
		delete m_clut;
		delete m_mem;
	}

	// Seed a 32x32 texel rect of the palette format at cbp, covering every
	// block a CSM1 load of any index width reads.
	void SeedPalette(u32 psm, u32 cbp)
	{
		const GSLocalMemory::psm_t& fmt = GSLocalMemory::m_psm[psm];
		for (int y = 0; y < 32; y++)
		{
			for (int x = 0; x < 32; x++)
			{
				const u32 v = (fmt.trbpp == 16) ? Seed16(x, y) : Seed32(x, y);
				(m_mem->*fmt.wp)(x, y, v, cbp, 1);
			}
		}
	}

	// The GSState sequence for a CSM1 load: decision, then the palette load
	// from local memory, then the read-side expansion.
	void Load(const GIFRegTEX0& t)
	{
		const GIFRegTEXCLUT tc = {};
		EXPECT_TRUE(m_clut->WriteTest(t, tc));
		m_clut->WriteDecision(t, tc);
		m_clut->WriteLoad(t, tc);
		m_clut->Read32(t, m_texa);
	}

	std::array<u32, 256> Snapshot() const
	{
		std::array<u32, 256> out;
		for (int i = 0; i < 256; i++)
			out[i] = (*m_clut)[i];
		return out;
	}

	// Reset, load under cpsm, and return the expanded palette -- so a refused
	// load leaves provable zeros rather than a previous case's contents.
	std::array<u32, 256> LoadAndExpand(u32 cpsm, u32 psm, u32 cbp)
	{
		m_clut->Reset();
		Load(ClutTEX0(cbp, cpsm, 0, 1, psm));
		return Snapshot();
	}

	GSLocalMemory* m_mem = nullptr;
	GSClut* m_clut = nullptr;
	GIFRegTEXA m_texa = {};
};

// gs-clut result 2: sampling an eight-bit index through a 32-bit palette at
// CSA k reads group (entry >> 4) | k of the loaded buffer. The capture's
// decoupled rows: load everything at CSA 0, then re-expand at another CSA
// with CLD=0 so nothing reloads.
TEST_F(GSClutTest, CSAOrsIntoTheGroupForT32I8)
{
	SeedPalette(PSMCT32, 0);
	Load(ClutTEX0(0, PSMCT32, 0, 1, PSMT8));
	const std::array<u32, 256> base = Snapshot();

	for (const u32 csa : {1u, 2u, 3u, 5u, 7u, 10u, 14u, 15u})
	{
		m_clut->Read32(ClutTEX0(0, PSMCT32, csa, 0, PSMT8), m_texa);
		for (int e = 0; e < 256; e++)
		{
			const int group = ((e >> 4) | csa) & 15;
			ASSERT_EQ((*m_clut)[e], base[(group << 4) | (e & 15)])
				<< "entry " << e << " at CSA " << csa;
		}
	}
}

TEST_F(GSClutTest, BlackPaletteFollowsTheExpandedEntryRange)
{
	// Only the last of 256 entries has colour. The first 16 have alpha only.
	for (int y = 0; y < 16; y++)
		for (int x = 0; x < 16; x++)
			m_mem->WritePixel32(x, y, 0x80000000, 0, 1);
	m_mem->WritePixel32(15, 15, 0x80000001, 0, 1);
	const GIFRegTEX0 wide = ClutTEX0(0, PSMCT32, 0, 1, PSMT8);
	Load(wide);
	EXPECT_FALSE(m_clut->IsBlack32());

	// Reinterpret the same loaded palette without writing it again.
	m_clut->Read32(ClutTEX0(0, PSMCT32, 0, 0, PSMT4), m_texa);
	EXPECT_TRUE(m_clut->IsBlack32());
	m_clut->Read32(wide, m_texa);
	EXPECT_FALSE(m_clut->IsBlack32());
}

// The 32-bit CSM1 loads checked against the actual palette layout, entry by entry.
TEST_F(GSClutTest, T32I8LoadsEveryEntryFromItsTexel)
{
	SeedPalette(PSMCT32, 0);
	Load(ClutTEX0(0, PSMCT32, 0, 1, PSMT8));
	for (int e = 0; e < 256; e++)
	{
		const int l = (e & 0xE7) | ((e & 0x08) << 1) | ((e & 0x10) >> 1);
		ASSERT_EQ((*m_clut)[e], Seed32(l & 15, l >> 4)) << "entry " << e;
	}
}

TEST_F(GSClutTest, T32I4LoadsEveryEntryFromItsTexel)
{
	SeedPalette(PSMCT32, 0);
	Load(ClutTEX0(0, PSMCT32, 0, 1, PSMT4));
	for (int e = 0; e < 16; e++)
		ASSERT_EQ((*m_clut)[e], Seed32(e & 7, e >> 3)) << "entry " << e;
}

// gs-clut result 2, four-bit half: CSA selects both the slot the load writes
// and the slot the sampler reads, so it cancels and the expanded palette is
// the same at every CSA. Already right before the OR fix; pinned so the OR
// never leaks into this path.
TEST_F(GSClutTest, CSACancelsForT32I4)
{
	SeedPalette(PSMCT32, 0);
	Load(ClutTEX0(0, PSMCT32, 0, 1, PSMT4));
	const std::array<u32, 256> base = Snapshot();

	for (const u32 csa : {1u, 5u, 15u})
	{
		m_clut->Reset();
		Load(ClutTEX0(0, PSMCT32, csa, 1, PSMT4));
		for (int e = 0; e < 16; e++)
			ASSERT_EQ((*m_clut)[e], base[e]) << "entry " << e << " at CSA " << csa;
	}
}

// gs-clut result 6: CPSM decodes bit 1 (entry width) and bit 3 (S layout);
// the undecoded bits do nothing. So 0x03 loads as PSMCT16, 0x0B as PSMCT16S,
// and 0x08/0x09 as PSMCT32 -- where we refused all four.
TEST_F(GSClutTest, UndocumentedCPSMValuesLoad16Bit)
{
	SeedPalette(PSMCT16, 0);
	const std::array<u32, 256> documented = LoadAndExpand(PSMCT16, PSMT8, 0);
	EXPECT_EQ(LoadAndExpand(0x03, PSMT8, 0), documented);

	SeedPalette(PSMCT16S, 32);
	const std::array<u32, 256> documented_s = LoadAndExpand(PSMCT16S, PSMT8, 32);
	EXPECT_EQ(LoadAndExpand(0x0B, PSMT8, 32), documented_s);
}

TEST_F(GSClutTest, UndocumentedCPSMValuesLoad32Bit)
{
	SeedPalette(PSMCT32, 0);
	const std::array<u32, 256> documented = LoadAndExpand(PSMCT32, PSMT8, 0);
	EXPECT_EQ(LoadAndExpand(0x08, PSMT8, 0), documented);
	EXPECT_EQ(LoadAndExpand(0x09, PSMT8, 0), documented);
}

// The CSM2 dispatch decodes the same two bits (capture cases with CSM=1 and
// the undocumented values loading).
TEST_F(GSClutTest, UndocumentedCPSMValuesLoadCSM2)
{
	GIFRegTEXCLUT tc;
	tc.U64 = 0;
	tc.CBW = 4;

	// A 256-entry CSM2 strip at row 0 of a 256-pixel-wide region.
	const GSLocalMemory::psm_t& fmt32 = GSLocalMemory::m_psm[PSMCT32];
	for (int x = 0; x < 256; x++)
		(m_mem->*fmt32.wp)(x, 0, Seed32(x & 31, x >> 5), 0, 4);

	const auto load_csm2 = [&](u32 cpsm) {
		m_clut->Reset();
		GIFRegTEX0 t = ClutTEX0(0, cpsm, 0, 1, PSMT8);
		t.CSM = 1;
		EXPECT_TRUE(m_clut->WriteTest(t, tc));
		m_clut->WriteDecision(t, tc);
		m_clut->WriteLoad(t, tc);
		m_clut->Read32(t, m_texa);
		return Snapshot();
	};

	const std::array<u32, 256> documented = load_csm2(PSMCT32);
	EXPECT_EQ(load_csm2(0x08), documented);
	EXPECT_EQ(load_csm2(0x09), documented);

	const GSLocalMemory::psm_t& fmt16 = GSLocalMemory::m_psm[PSMCT16];
	for (int x = 0; x < 256; x++)
		(m_mem->*fmt16.wp)(x, 0, Seed16(x & 31, x >> 5), 0, 4);

	const std::array<u32, 256> documented16 = load_csm2(PSMCT16);
	EXPECT_EQ(load_csm2(0x03), documented16);
}

// The four-bit dispatch row decodes the same two bits.
TEST_F(GSClutTest, UndocumentedCPSMValuesLoadI4)
{
	SeedPalette(PSMCT16, 0);
	m_clut->Reset();
	Load(ClutTEX0(0, PSMCT16, 0, 1, PSMT4));
	std::array<u32, 16> documented;
	for (int i = 0; i < 16; i++)
		documented[i] = (*m_clut)[i];

	m_clut->Reset();
	Load(ClutTEX0(0, 0x03, 0, 1, PSMT4));
	for (int i = 0; i < 16; i++)
		ASSERT_EQ((*m_clut)[i], documented[i]) << "entry " << i;
}

// A second console capture (SCPH-30001, 2026-08-12), result 2: a 32-bit CSM2
// palette read with an eight-bit index reads 128 source
// words starting 128 pixels past (COU*16, COV), and fills all 256 entries from
// them -- entry e and entry e+128 are the same word. Measured over 28 cases with
// COU swept, and the +128 is the same at CBW 1, 2, 4 and 8, so it is a constant
// in the coordinate rather than a row. Sony documents CSM2 as admitting 16-bit
// entries only, which is why this configuration alone behaves this way.
TEST_F(GSClutTest, CSM2With32BitPaletteAndEightBitIndexReads128WordsFrom128Along)
{
	GIFRegTEXCLUT tc;
	tc.U64 = 0;
	tc.CBW = 8; // 512 pixels wide, so the strip and its +128 origin both fit

	const GSLocalMemory::psm_t& fmt32 = GSLocalMemory::m_psm[PSMCT32];
	for (int x = 0; x < 512; x++)
		(m_mem->*fmt32.wp)(x, 0, Seed32(x & 0xff, x >> 8), 0, 8);

	m_clut->Reset();
	GIFRegTEX0 t = ClutTEX0(0, PSMCT32, 0, 1, PSMT8);
	t.CSM = 1;
	ASSERT_TRUE(m_clut->WriteTest(t, tc));
	m_clut->WriteDecision(t, tc);
	m_clut->WriteLoad(t, tc);
	m_clut->Read32(t, m_texa);

	for (u32 e = 0; e < 256; e++)
	{
		const u32 src = 128 + (e & 127);
		ASSERT_EQ((*m_clut)[e], Seed32(src & 0xff, src >> 8)) << "entry " << e;
	}
	for (u32 e = 0; e < 128; e++)
		ASSERT_EQ((*m_clut)[e], (*m_clut)[e + 128]) << "entries " << e << " and " << (e + 128);
}

// The other half of the same result, and the guard that keeps the offset out of
// the configurations the capture measured as landing on the origin: a 16-bit
// CSM2 strip starts exactly where (COU*16, COV) says and never repeats.
TEST_F(GSClutTest, CSM2With16BitPaletteStartsAtTheOriginAndDoesNotRepeat)
{
	GIFRegTEXCLUT tc;
	tc.U64 = 0;
	tc.CBW = 8;

	const GSLocalMemory::psm_t& fmt16 = GSLocalMemory::m_psm[PSMCT16];
	for (int x = 0; x < 512; x++)
		(m_mem->*fmt16.wp)(x, 0, Seed16(x & 0x1f, x >> 5), 0, 8);

	m_clut->Reset();
	GIFRegTEX0 t = ClutTEX0(0, PSMCT16, 0, 1, PSMT8);
	t.CSM = 1;
	ASSERT_TRUE(m_clut->WriteTest(t, tc));
	m_clut->WriteDecision(t, tc);
	m_clut->WriteLoad(t, tc);
	m_clut->Read32(t, m_texa);

	int repeats = 0;
	for (u32 e = 0; e < 128; e++)
		repeats += ((*m_clut)[e] == (*m_clut)[e + 128]) ? 1 : 0;
	ASSERT_EQ(repeats, 0);
}
} // namespace

// The read serial names the contents of the expanded palette: it moves whenever Read32 rebuilds the buffer, so a
// reader that saw the same serial before sees the same entries. The burst memo fingerprints the palette once per
// serial instead of once per draw.
TEST_F(GSClutTest, ReadSerialMovesWhenTheExpansionIsRebuilt)
{
	SeedPalette(PSMCT32, 0);
	const u32 start = m_clut->GetReadSerial();
	Load(ClutTEX0(0, PSMCT32, 0, 1, PSMT8));
	const u32 loaded = m_clut->GetReadSerial();
	EXPECT_NE(loaded, start);
	const std::array<u32, 256> first = Snapshot();

	// The same palette configuration again: nothing is rebuilt, and the entries are the ones read before.
	m_clut->Read32(ClutTEX0(0, PSMCT32, 0, 0, PSMT8), m_texa);
	EXPECT_EQ(m_clut->GetReadSerial(), loaded);
	EXPECT_EQ(Snapshot(), first);

	// Another CSA expands another part of the CLUT.
	m_clut->Read32(ClutTEX0(0, PSMCT32, 1, 0, PSMT8), m_texa);
	const u32 other_csa = m_clut->GetReadSerial();
	EXPECT_NE(other_csa, loaded);

	// A load from local memory dirties the read side, so the next read rebuilds even with the same
	// configuration as the last.
	SeedPalette(PSMCT32, 0x40);
	Load(ClutTEX0(0x40, PSMCT32, 1, 1, PSMT8));
	EXPECT_NE(m_clut->GetReadSerial(), other_csa);
}

// ---------------------------------------------------------------------------
// The GPU palette road's refusal predicate.
// ---------------------------------------------------------------------------

// GSClut::Read32 will only hand the texture cache a GPU-built palette where that palette
// is the same one the expansion above produces. The two console rules the shader does not
// implement -- the CSA OR and the CSM2 +128 origin -- both live in the eight-bit index
// into a 32-bit palette, so that is the configuration the road is refused for, and only
// there. This pins the predicate directly; if the shader ever learns either rule, this is
// the test that has to change with it.
// The alpha range of an expanded palette (what a draw's alpha test and blend decisions read): the smallest and
// largest top byte of its 256 or 16 entries, or TA0 for a 24-bit palette without AEM. Random palettes, every index
// width and entry width, several CSAs and TEXA values; the reference is computed here from the expanded entries.
TEST_F(GSClutTest, TheAlphaRangeIsThatOfTheExpandedEntries)
{
	u64 state = 0x0123456789ABCDEFull;
	const auto next = [&state]() {
		state ^= state << 13;
		state ^= state >> 7;
		state ^= state << 17;
		return state;
	};
	for (int trial = 0; trial < 200; trial++)
	{
		for (int y = 0; y < 32; y++)
		{
			for (int x = 0; x < 32; x++)
			{
				u32 v = static_cast<u32>(next());
				// Narrow alpha ranges too, so the extremes are not always 0 and 255.
				if (trial & 1)
					v = (v & 0x00FFFFFFu) | ((0x40u + static_cast<u32>(next() % 0x30u)) << 24);
				m_mem->WritePixel32(x, y, v, 0, 1);
			}
		}
		const u32 cpsm = (trial % 3 == 0) ? PSMCT16 : (trial % 3 == 1) ? PSMCT32 : PSMCT24;
		const u32 psm = (trial & 2) ? PSMT4 : PSMT8;
		const u32 csa = static_cast<u32>(next() % 16);
		m_texa.TA0 = static_cast<u32>(next() & 0xFF);
		m_texa.TA1 = static_cast<u32>(next() & 0xFF);
		m_texa.AEM = static_cast<u32>(next() & 1);

		m_clut->Reset();
		const GIFRegTEX0 t = ClutTEX0(0, cpsm, csa, 1, psm);
		const GIFRegTEXCLUT tc = {};
		m_clut->WriteTest(t, tc);
		m_clut->WriteDecision(t, tc);
		m_clut->WriteLoad(t, tc);
		m_clut->Read32(t, m_texa);

		const int n = (psm == PSMT8) ? 256 : 16;
		int lo = 255, hi = 0;
		for (int e = 0; e < n; e++)
		{
			const int a = static_cast<int>((*m_clut)[e] >> 24);
			lo = std::min(lo, a);
			hi = std::max(hi, a);
		}
		if (cpsm == PSMCT24 && !m_texa.AEM)
			lo = hi = static_cast<int>(m_texa.TA0);

		int amin = -1, amax = -1;
		m_clut->GetAlphaMinMax32(amin, amax);
		ASSERT_EQ(amin, lo) << "trial " << trial << " cpsm " << cpsm << " psm " << psm;
		ASSERT_EQ(amax, hi) << "trial " << trial << " cpsm " << cpsm << " psm " << psm;
	}
}

// The pixels a load says it reads are the pixels it reads: with any other changed the palette is the same, and with those
// changed it is not. In every entry and index width, from blocks and from a row of a buffer.
TEST_F(GSClutTest, ALoadReadsTheRectangleItNames)
{
	const auto load = [this](const GIFRegTEX0& t, const GIFRegTEXCLUT& tc) {
		m_clut->Reset();
		m_clut->WriteDecision(t, tc);
		m_clut->WriteLoad(t, tc);
		m_clut->Read32(t, m_texa);
		return Snapshot();
	};
	u32* const vm = m_mem->vm32();
	constexpr u32 WORDS = GSLocalMemory::m_vmsize / 4;
	std::vector<u32> random(WORDS);
	u32 state = 1;
	std::generate(random.begin(), random.end(), [&state]() { return state = state * 1664525u + 1013904223u; });

	for (const u32 cpsm : {u32(PSMCT32), u32(PSMCT24), u32(PSMCT16), u32(PSMCT16S), 0x03u, 0x08u, 0x0Bu})
	{
		for (const u32 psm : {PSMT8, PSMT4, PSMT8H, PSMT4HL})
		{
			for (const u32 csm : {0u, 1u})
			{
				GIFRegTEX0 t = ClutTEX0(0x47, cpsm, 0, 1, psm);
				t.CSM = csm;
				GIFRegTEXCLUT tc = {};
				tc.CBW = 10;
				tc.COU = csm ? 5 : 0;
				tc.COV = csm ? 77 : 0;
				GIFRegBITBLTBUF from = {};
				const GSVector4i r = GSClut::GetLoadRect(t, tc, from);
				SCOPED_TRACE(::testing::Message() << "cpsm " << cpsm << " psm " << psm << " csm " << csm);
				ASSERT_FALSE(r.rempty());

				// Which words the rectangle is in: a word is a pixel or two.
				std::vector<bool> named(WORDS);
				const GSOffset off = m_mem->GetOffset(from.SBP, from.SBW, from.SPSM);
				const int per_word = 32 / GSLocalMemory::m_psm[from.SPSM].bpp;
				for (int y = r.top; y < r.bottom; y++)
				{
					for (int x = r.left; x < r.right; x++)
						named[off.pa(x, y) / per_word] = true;
				}

				std::copy(random.begin(), random.end(), vm);
				const std::array<u32, 256> palette = load(t, tc);
				for (u32 i = 0; i < WORDS; i++)
					vm[i] = named[i] ? random[i] : ~random[i];
				EXPECT_EQ(load(t, tc), palette) << "read pixels outside the rectangle";
				for (u32 i = 0; i < WORDS; i++)
					vm[i] = named[i] ? ~random[i] : random[i];
				EXPECT_NE(load(t, tc), palette) << "read none of the rectangle";
			}
		}
	}
}

TEST(GSClutGPUPaletteRoad, RefusedExactlyWhereTheShaderCannotReproduceTheExpansion)
{
	constexpr u32 kIdx8[] = {PSMT8, PSMT8H};
	constexpr u32 kIdx4[] = {PSMT4, PSMT4HL, PSMT4HH};
	// Bit 1 clear is a 32-bit palette, including the undocumented values.
	constexpr u32 kPalette32[] = {PSMCT32, PSMCT24, 0x08, 0x09};
	constexpr u32 kPalette16[] = {PSMCT16, PSMCT16S, 0x03, 0x0B};

	for (u32 psm : kIdx8)
	{
		for (u32 cpsm : kPalette32)
		{
			// CSA 0 under CSM1 is the one point where OR and add agree and the strip
			// starts at the origin.
			EXPECT_TRUE(GSClut::GPUPaletteRoadIsExact(psm, cpsm, 0, 0))
				<< "psm " << psm << " cpsm " << cpsm;
			EXPECT_FALSE(GSClut::GPUPaletteRoadIsExact(psm, cpsm, 0, 1))
				<< "psm " << psm << " cpsm " << cpsm;
			for (u32 csa = 1; csa < 32; csa++)
			{
				EXPECT_FALSE(GSClut::GPUPaletteRoadIsExact(psm, cpsm, csa, 0))
					<< "psm " << psm << " cpsm " << cpsm << " csa " << csa;
				EXPECT_FALSE(GSClut::GPUPaletteRoadIsExact(psm, cpsm, csa, 1))
					<< "psm " << psm << " cpsm " << cpsm << " csa " << csa;
			}
		}

		// A 16-bit palette has neither rule: the CSA slots cancel and CSM2 admits it.
		for (u32 cpsm : kPalette16)
			for (u32 csa = 0; csa < 32; csa++)
				for (u32 csm = 0; csm < 2; csm++)
					EXPECT_TRUE(GSClut::GPUPaletteRoadIsExact(psm, cpsm, csa, csm))
						<< "psm " << psm << " cpsm " << cpsm << " csa " << csa << " csm " << csm;
	}

	// A four-bit index is exact at every CSA in either palette width: the load slot and
	// the read slot are the same, so the memory read does not move.
	for (u32 psm : kIdx4)
		for (u32 cpsm : {kPalette32[0], kPalette32[2], kPalette16[0], kPalette16[2]})
			for (u32 csa = 0; csa < 32; csa++)
				for (u32 csm = 0; csm < 2; csm++)
					EXPECT_TRUE(GSClut::GPUPaletteRoadIsExact(psm, cpsm, csa, csm))
						<< "psm " << psm << " cpsm " << cpsm << " csa " << csa << " csm " << csm;
}
