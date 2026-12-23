// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/GS.h"
#include "GS/GSLocalMemory.h"
#include "GS/GSExtra.h"
#include "GS/GSPng.h"
#include <algorithm>
#include <atomic>
#include <mutex>
#include <unordered_set>

template <typename Fn>
static void foreachBlock(const GSOffset& off, GSLocalMemory* mem, const GSVector4i& r, u8* dst, int dstpitch, int bpp, Fn&& fn)
{
	pxAssert(off.isBlockAligned(r));
	GSOffset::BNHelper bn = off.bnMulti(r.left, r.top);
	int right = r.right >> off.blockShiftX();
	int bottom = r.bottom >> off.blockShiftY();

	int offset = dstpitch << off.blockShiftY();
	int xAdd = (1 << off.blockShiftX()) * (bpp / 8);

	for (; bn.blkY() < bottom; bn.nextBlockY(), dst += offset)
	{
		for (int x = 0; bn.blkX() < right; bn.nextBlockX(), x += xAdd)
		{
			const u8* src = mem->BlockPtr(bn.value());
			u8* read_dst = dst + x;
			fn(read_dst, src);
		}
	}
}

//

constexpr GSSwizzleInfo GSLocalMemory::swizzle32;
constexpr GSSwizzleInfo GSLocalMemory::swizzle32Z;
constexpr GSSwizzleInfo GSLocalMemory::swizzle16;
constexpr GSSwizzleInfo GSLocalMemory::swizzle16S;
constexpr GSSwizzleInfo GSLocalMemory::swizzle16Z;
constexpr GSSwizzleInfo GSLocalMemory::swizzle16SZ;
constexpr GSSwizzleInfo GSLocalMemory::swizzle8;
constexpr GSSwizzleInfo GSLocalMemory::swizzle4;

//

GSLocalMemory::psm_t GSLocalMemory::m_psm[64];
GSLocalMemory::readImage GSLocalMemory::m_readImageX;
GSLocalMemory::writeBlocksOfPixel GSLocalMemory::m_writeBlocksOfPixel32;
GSLocalMemory::writeBlocksOfPixel GSLocalMemory::m_writeBlocksOfPixel16;

//

GSLocalMemory::GSLocalMemory()
	: m_clut(this)
{
	// The memset below is not a mark, so a fresh memory reads as entirely unseen by the dirty bitmap.
	static std::atomic<u32> s_next_id{0};
	m_id = ++s_next_id;
	std::fill(std::begin(m_hash_dirty), std::end(m_hash_dirty), ~u64(0));

	m_vm8 = (u8*)GSAllocateWrappedMemory(m_vmsize, 4);
	if (!m_vm8)
		pxFailRel("Failed to allocate GS memory storage.");

	memset(m_vm8, 0, m_vmsize);

	// Every GS memory shares the format table, and a second one can be made while other threads read it.
	static std::once_flag s_format_table_once;
	std::call_once(s_format_table_once, [this] { BuildFormatTable(); });
}

void GSLocalMemory::BuildFormatTable()
{
	MULTI_ISA_SELECT(GSLocalMemoryPopulateFunctions)(*this);

	for (psm_t& psm : m_psm)
	{
		psm.info = GSLocalMemory::swizzle32;
		psm.rp = &GSLocalMemory::ReadPixel32;
		psm.rpa = &GSLocalMemory::ReadPixel32;
		psm.wp = &GSLocalMemory::WritePixel32;
		psm.wpa = &GSLocalMemory::WritePixel32;
		psm.rt = &GSLocalMemory::ReadTexel32;
		psm.rta = &GSLocalMemory::ReadTexel32;
		psm.wfa = &GSLocalMemory::WritePixel32;
		psm.bpp = psm.trbpp = 32;
		psm.pal = 0;
		psm.cs = GSVector2i(8, 2);
		psm.bs = GSVector2i(8, 8);
		psm.pgs = GSVector2i(64, 32);
		psm.msk = 0xff;
		psm.depth = 0;
		psm.fmsk = 0xffffffff;
	}

	m_psm[PSGPU24].info = GSLocalMemory::swizzle16;
	m_psm[PSMCT16].info = GSLocalMemory::swizzle16;
	m_psm[PSMCT16S].info = GSLocalMemory::swizzle16S;
	m_psm[PSMT8].info = GSLocalMemory::swizzle8;
	m_psm[PSMT4].info = GSLocalMemory::swizzle4;
	m_psm[PSMZ32].info = GSLocalMemory::swizzle32Z;
	m_psm[PSMZ24].info = GSLocalMemory::swizzle32Z;
	m_psm[PSMZ16].info = GSLocalMemory::swizzle16Z;
	m_psm[PSMZ16S].info = GSLocalMemory::swizzle16SZ;

	m_psm[PSMCT24].rp = &GSLocalMemory::ReadPixel24;
	m_psm[PSMCT16].rp = &GSLocalMemory::ReadPixel16;
	m_psm[PSMCT16S].rp = &GSLocalMemory::ReadPixel16S;
	m_psm[PSMT8].rp = &GSLocalMemory::ReadPixel8;
	m_psm[PSMT4].rp = &GSLocalMemory::ReadPixel4;
	m_psm[PSMT8H].rp = &GSLocalMemory::ReadPixel8H;
	m_psm[PSMT4HL].rp = &GSLocalMemory::ReadPixel4HL;
	m_psm[PSMT4HH].rp = &GSLocalMemory::ReadPixel4HH;
	m_psm[PSMZ32].rp = &GSLocalMemory::ReadPixel32Z;
	m_psm[PSMZ24].rp = &GSLocalMemory::ReadPixel24Z;
	m_psm[PSMZ16].rp = &GSLocalMemory::ReadPixel16Z;
	m_psm[PSMZ16S].rp = &GSLocalMemory::ReadPixel16SZ;

	m_psm[PSMCT24].rpa = &GSLocalMemory::ReadPixel24;
	m_psm[PSMCT16].rpa = &GSLocalMemory::ReadPixel16;
	m_psm[PSMCT16S].rpa = &GSLocalMemory::ReadPixel16;
	m_psm[PSMT8].rpa = &GSLocalMemory::ReadPixel8;
	m_psm[PSMT4].rpa = &GSLocalMemory::ReadPixel4;
	m_psm[PSMT8H].rpa = &GSLocalMemory::ReadPixel8H;
	m_psm[PSMT4HL].rpa = &GSLocalMemory::ReadPixel4HL;
	m_psm[PSMT4HH].rpa = &GSLocalMemory::ReadPixel4HH;
	m_psm[PSMZ32].rpa = &GSLocalMemory::ReadPixel32;
	m_psm[PSMZ24].rpa = &GSLocalMemory::ReadPixel24;
	m_psm[PSMZ16].rpa = &GSLocalMemory::ReadPixel16;
	m_psm[PSMZ16S].rpa = &GSLocalMemory::ReadPixel16;

	m_psm[PSMCT32].wp = &GSLocalMemory::WritePixel32;
	m_psm[PSMCT24].wp = &GSLocalMemory::WritePixel24;
	m_psm[PSMCT16].wp = &GSLocalMemory::WritePixel16;
	m_psm[PSMCT16S].wp = &GSLocalMemory::WritePixel16S;
	m_psm[PSMT8].wp = &GSLocalMemory::WritePixel8;
	m_psm[PSMT4].wp = &GSLocalMemory::WritePixel4;
	m_psm[PSMT8H].wp = &GSLocalMemory::WritePixel8H;
	m_psm[PSMT4HL].wp = &GSLocalMemory::WritePixel4HL;
	m_psm[PSMT4HH].wp = &GSLocalMemory::WritePixel4HH;
	m_psm[PSMZ32].wp = &GSLocalMemory::WritePixel32Z;
	m_psm[PSMZ24].wp = &GSLocalMemory::WritePixel24Z;
	m_psm[PSMZ16].wp = &GSLocalMemory::WritePixel16Z;
	m_psm[PSMZ16S].wp = &GSLocalMemory::WritePixel16SZ;

	m_psm[PSMCT32].wpa = &GSLocalMemory::WritePixel32;
	m_psm[PSMCT24].wpa = &GSLocalMemory::WritePixel24;
	m_psm[PSMCT16].wpa = &GSLocalMemory::WritePixel16;
	m_psm[PSMCT16S].wpa = &GSLocalMemory::WritePixel16;
	m_psm[PSMT8].wpa = &GSLocalMemory::WritePixel8;
	m_psm[PSMT4].wpa = &GSLocalMemory::WritePixel4;
	m_psm[PSMT8H].wpa = &GSLocalMemory::WritePixel8H;
	m_psm[PSMT4HL].wpa = &GSLocalMemory::WritePixel4HL;
	m_psm[PSMT4HH].wpa = &GSLocalMemory::WritePixel4HH;
	m_psm[PSMZ32].wpa = &GSLocalMemory::WritePixel32;
	m_psm[PSMZ24].wpa = &GSLocalMemory::WritePixel24;
	m_psm[PSMZ16].wpa = &GSLocalMemory::WritePixel16;
	m_psm[PSMZ16S].wpa = &GSLocalMemory::WritePixel16;

	m_psm[PSMCT24].rt = &GSLocalMemory::ReadTexel24;
	m_psm[PSMCT16].rt = &GSLocalMemory::ReadTexel16;
	m_psm[PSMCT16S].rt = &GSLocalMemory::ReadTexel16S;
	m_psm[PSMT8].rt = &GSLocalMemory::ReadTexel8;
	m_psm[PSMT4].rt = &GSLocalMemory::ReadTexel4;
	m_psm[PSMT8H].rt = &GSLocalMemory::ReadTexel8H;
	m_psm[PSMT4HL].rt = &GSLocalMemory::ReadTexel4HL;
	m_psm[PSMT4HH].rt = &GSLocalMemory::ReadTexel4HH;
	m_psm[PSMZ32].rt = &GSLocalMemory::ReadTexel32Z;
	m_psm[PSMZ24].rt = &GSLocalMemory::ReadTexel24Z;
	m_psm[PSMZ16].rt = &GSLocalMemory::ReadTexel16Z;
	m_psm[PSMZ16S].rt = &GSLocalMemory::ReadTexel16SZ;

	m_psm[PSMCT24].rta = &GSLocalMemory::ReadTexel24;
	m_psm[PSMCT16].rta = &GSLocalMemory::ReadTexel16;
	m_psm[PSMCT16S].rta = &GSLocalMemory::ReadTexel16;
	m_psm[PSMT8].rta = &GSLocalMemory::ReadTexel8;
	m_psm[PSMT4].rta = &GSLocalMemory::ReadTexel4;
	m_psm[PSMT8H].rta = &GSLocalMemory::ReadTexel8H;
	m_psm[PSMT4HL].rta = &GSLocalMemory::ReadTexel4HL;
	m_psm[PSMT4HH].rta = &GSLocalMemory::ReadTexel4HH;
	m_psm[PSMZ24].rta = &GSLocalMemory::ReadTexel24;
	m_psm[PSMZ16].rta = &GSLocalMemory::ReadTexel16;
	m_psm[PSMZ16S].rta = &GSLocalMemory::ReadTexel16;

	m_psm[PSMCT24].wfa = &GSLocalMemory::WritePixel24;
	m_psm[PSMCT16].wfa = &GSLocalMemory::WriteFrame16;
	m_psm[PSMCT16S].wfa = &GSLocalMemory::WriteFrame16;
	m_psm[PSMZ24].wfa = &GSLocalMemory::WritePixel24;
	m_psm[PSMZ16].wfa = &GSLocalMemory::WriteFrame16;
	m_psm[PSMZ16S].wfa = &GSLocalMemory::WriteFrame16;

	m_psm[PSGPU24].bpp = 16;
	m_psm[PSMCT16].bpp = m_psm[PSMCT16S].bpp = 16;
	m_psm[PSMT8].bpp = 8;
	m_psm[PSMT4].bpp = 4;
	m_psm[PSMZ16].bpp = m_psm[PSMZ16S].bpp = 16;

	m_psm[PSMCT24].trbpp = 24;
	m_psm[PSGPU24].trbpp = 16;
	m_psm[PSMCT16].trbpp = m_psm[PSMCT16S].trbpp = 16;
	m_psm[PSMT8].trbpp = m_psm[PSMT8H].trbpp = 8;
	m_psm[PSMT4].trbpp = m_psm[PSMT4HL].trbpp = m_psm[PSMT4HH].trbpp = 4;
	m_psm[PSMZ24].trbpp = 24;
	m_psm[PSMZ16].trbpp = m_psm[PSMZ16S].trbpp = 16;

	m_psm[PSMT8].pal = m_psm[PSMT8H].pal = 256;
	m_psm[PSMT4].pal = m_psm[PSMT4HL].pal = m_psm[PSMT4HH].pal = 16;

	for (psm_t& psm : m_psm)
		psm.fmt = 3;
	m_psm[PSMCT32].fmt = m_psm[PSMZ32].fmt = PSM_FMT_32;
	m_psm[PSMCT24].fmt = m_psm[PSMZ24].fmt = PSM_FMT_24;
	m_psm[PSMCT16].fmt = m_psm[PSMZ16].fmt = PSM_FMT_16;
	m_psm[PSMCT16S].fmt = m_psm[PSMZ16S].fmt = PSM_FMT_16;

	m_psm[PSGPU24].cs = GSVector2i(16, 2);
	m_psm[PSMCT16].cs = m_psm[PSMCT16S].bs = GSVector2i(16, 2);
	m_psm[PSMT8].cs = GSVector2i(16, 4);
	m_psm[PSMT4].cs = GSVector2i(32, 4);
	m_psm[PSMZ16].cs = m_psm[PSMZ16S].bs = GSVector2i(16, 2);

	m_psm[PSGPU24].bs = GSVector2i(16, 8);
	m_psm[PSMCT16].bs = m_psm[PSMCT16S].bs = GSVector2i(16, 8);
	m_psm[PSMT8].bs = GSVector2i(16, 16);
	m_psm[PSMT4].bs = GSVector2i(32, 16);
	m_psm[PSMZ16].bs = m_psm[PSMZ16S].bs = GSVector2i(16, 8);

	m_psm[PSGPU24].pgs = GSVector2i(64, 64);
	m_psm[PSMCT16].pgs = m_psm[PSMCT16S].pgs = GSVector2i(64, 64);
	m_psm[PSMT8].pgs = GSVector2i(128, 64);
	m_psm[PSMT4].pgs = GSVector2i(128, 128);
	m_psm[PSMZ16].pgs = m_psm[PSMZ16S].pgs = GSVector2i(64, 64);

	m_psm[PSMCT24].msk = 0x3f;
	m_psm[PSMZ24].msk = 0x3f;
	m_psm[PSMT8H].msk = 0xc0;
	m_psm[PSMT4HL].msk = 0x40;
	m_psm[PSMT4HH].msk = 0x80;

	m_psm[PSMZ32].depth  = 1;
	m_psm[PSMZ24].depth  = 1;
	m_psm[PSMZ16].depth  = 1;
	m_psm[PSMZ16S].depth = 1;

	m_psm[PSMCT24].fmsk = 0x00FFFFFF;
	m_psm[PSGPU24].fmsk = 0x00FFFFFF;
	m_psm[PSMCT16].fmsk = 0x80F8F8F8;
	m_psm[PSMCT16S].fmsk = 0x80F8F8F8;
	m_psm[PSMT8H].fmsk = 0xFF000000;
	m_psm[PSMT4HL].fmsk = 0x0F000000;
	m_psm[PSMT4HH].fmsk = 0xF0000000;
	m_psm[PSMZ24].fmsk = 0x00FFFFFF;
	m_psm[PSMZ16].fmsk = 0x80F8F8F8;
	m_psm[PSMZ16S].fmsk = 0x80F8F8F8;
}

GSLocalMemory::~GSLocalMemory()
{
	if (m_vm8)
		GSFreeWrappedMemory(m_vm8, m_vmsize, 4);

	for (auto& i : m_pomap)
		_aligned_free(i.second);
	for (auto& i : m_po4map)
		_aligned_free(i.second);

	for (auto& i : m_p2tmap)
	{
		delete[] i.second;
	}
}

GSPixelOffset* GSLocalMemory::GetPixelOffset(const GIFRegFRAME& FRAME, const GIFRegZBUF& ZBUF)
{
	u32 fbp = FRAME.Block();
	u32 zbp = ZBUF.Block();
	u32 fpsm = FRAME.PSM;
	u32 zpsm = ZBUF.PSM;
	u32 bw = FRAME.FBW;

	pxAssert(m_psm[fpsm].trbpp > 8 || m_psm[zpsm].trbpp > 8);

	// "(psm & 0x0f) ^ ((psm & 0xf0) >> 2)" creates 4 bit unique identifiers for render target formats (only)

	u32 fpsm_hash = (fpsm & 0x0f) ^ ((fpsm & 0x30) >> 2);
	u32 zpsm_hash = (zpsm & 0x0f) ^ ((zpsm & 0x30) >> 2);

	u32 hash = (FRAME.FBP << 0) | (ZBUF.ZBP << 9) | (bw << 18) | (fpsm_hash << 24) | (zpsm_hash << 28);

	auto it = m_pomap.find(hash);

	if (it != m_pomap.end())
	{
		return it->second;
	}

	GSPixelOffset* off = (GSPixelOffset*)_aligned_malloc(sizeof(GSPixelOffset), VECTOR_ALIGNMENT);

	off->hash = hash;
	off->fbp = fbp;
	off->zbp = zbp;
	off->fpsm = fpsm;
	off->zpsm = zpsm;
	off->bw = bw;

	int fs = m_psm[fpsm].bpp >> 5;
	int zs = m_psm[zpsm].bpp >> 5;

	for (int i = 0; i < 2048; i++)
	{
		off->row[i].x = (int)m_psm[fpsm].info.pa(0, i, fbp, bw) << fs;
		off->row[i].y = (int)m_psm[zpsm].info.pa(0, i, zbp, bw) << zs;
	}

	for (int i = 0; i < 2048; i++)
	{
		off->col[i].x = (m_psm[fpsm].info.pa(i, 0, 0, 32) - m_psm[fpsm].info.pa(0, 0, 0, 32)) << fs;
		off->col[i].y = (m_psm[zpsm].info.pa(i, 0, 0, 32) - m_psm[zpsm].info.pa(0, 0, 0, 32)) << zs;
	}

	m_pomap[hash] = off;

	return off;
}

GSPixelOffset4* GSLocalMemory::GetPixelOffset4(const GIFRegFRAME& FRAME, const GIFRegZBUF& ZBUF)
{
	u32 fbp = FRAME.Block();
	u32 zbp = ZBUF.Block();
	u32 fpsm = FRAME.PSM;
	u32 zpsm = ZBUF.PSM;
	u32 bw = FRAME.FBW;

	pxAssert(m_psm[fpsm].trbpp > 8 || m_psm[zpsm].trbpp > 8);

	// "(psm & 0x0f) ^ ((psm & 0xf0) >> 2)" creates 4 bit unique identifiers for render target formats (only)

	u32 fpsm_hash = (fpsm & 0x0f) ^ ((fpsm & 0x30) >> 2);
	u32 zpsm_hash = (zpsm & 0x0f) ^ ((zpsm & 0x30) >> 2);

	u32 hash = (FRAME.FBP << 0) | (ZBUF.ZBP << 9) | (bw << 18) | (fpsm_hash << 24) | (zpsm_hash << 28);

	auto it = m_po4map.find(hash);

	if (it != m_po4map.end())
	{
		return it->second;
	}

	GSPixelOffset4* off = (GSPixelOffset4*)_aligned_malloc(sizeof(GSPixelOffset4), VECTOR_ALIGNMENT);

	off->hash = hash;
	off->fbp = fbp;
	off->zbp = zbp;
	off->fpsm = fpsm;
	off->zpsm = zpsm;
	off->bw = bw;

	int fs = m_psm[fpsm].bpp >> 5;
	int zs = m_psm[zpsm].bpp >> 5;

	for (int i = 0; i < 2048; i++)
	{
		off->row[i].x = (int)m_psm[fpsm].info.pa(0, i, fbp, bw) << fs;
		off->row[i].y = (int)m_psm[zpsm].info.pa(0, i, zbp, bw) << zs;
	}

	for (int i = 0; i < 512; i++)
	{
		off->col[i].x = (m_psm[fpsm].info.pa(i * 4, 0, 0, 32) - m_psm[fpsm].info.pa(0, 0, 0, 32)) << fs;
		off->col[i].y = (m_psm[zpsm].info.pa(i * 4, 0, 0, 32) - m_psm[zpsm].info.pa(0, 0, 0, 32)) << zs;
	}

	m_po4map[hash] = off;

	return off;
}

std::vector<GSVector2i>* GSLocalMemory::GetPage2TileMap(const GIFRegTEX0& TEX0)
{
	u64 hash = TEX0.U64 & 0x3ffffffffull; // TBP0 TBW PSM TW TH

	auto it = m_p2tmap.find(hash);

	if (it != m_p2tmap.end())
	{
		return it->second;
	}

	GSVector2i bs = m_psm[TEX0.PSM].bs;

	int tw = std::max<int>(1 << TEX0.TW, bs.x);
	int th = std::max<int>(1 << TEX0.TH, bs.y);

	// Limit the size to the maximum size of the GS memory, there's no point in mapping more than this.
	if ((tw * th) > static_cast<int>(VM_SIZE))
	{
		tw = 2048;
		th = 2048;
	}

	GSOffset off = GetOffset(TEX0.TBP0, TEX0.TBW, TEX0.PSM);
	GSOffset::BNHelper bn = off.bnMulti(0, 0);

	std::unordered_map<u32, std::unordered_set<u32>> tmp; // key = page, value = y:x, 7 bits each, max 128x128 tiles for the worst case (1024x1024 32bpp 8x8 blocks)

	for (; bn.blkY() < (th >> off.blockShiftY()); bn.nextBlockY())
	{
		for (; bn.blkX() < (tw >> off.blockShiftX()); bn.nextBlockX())
		{
			u32 page = (bn.value() >> 5) % GS_MAX_PAGES;

			tmp[page].insert((bn.blkY() << 7) + bn.blkX());
		}
	}

	// combine the lower 5 bits of the address into a 9:5 pointer:mask form, so the "valid bits" can be tested against an u32 array

	auto p2t = new std::vector<GSVector2i>[GS_MAX_PAGES];

	for (const auto& i : tmp)
	{
		u32 page = i.first;

		auto& tiles = i.second;

		std::unordered_map<u32, u32> m;

		for (const auto addr : tiles)
		{
			u32 row = addr >> 5;
			u32 col = 1 << (addr & 31);

			auto k = m.find(row);

			if (k != m.end())
			{
				k->second |= col;
			}
			else
			{
				m[row] = col;
			}
		}

		// Allocate vector with initial size
		p2t[page].reserve(m.size());

		// sort by x and flip the mask (it will be used to erase a lot of bits in a loop, [x] &= ~y)

		for (const auto& j : m)
		{
			p2t[page].push_back(GSVector2i(j.first, ~j.second));
		}

		std::sort(p2t[page].begin(), p2t[page].end(), [](const GSVector2i& a, const GSVector2i& b) { return a.x < b.x; });
	}

	m_p2tmap[hash] = p2t;

	return p2t;
}

u32 GSLocalMemory::IsPageAlignedMasked(u32 psm, const GSVector4i& rc)
{
	const psm_t& psm_s = m_psm[psm];
	const GSVector4i pgmsk = GSVector4i(psm_s.pgs).xyxy() - GSVector4i(1);
	return ((rc & pgmsk) == GSVector4i::zero()).mask();
}

bool GSLocalMemory::IsPageAligned(u32 psm, const GSVector4i& rc)
{
	const psm_t& psm_s = m_psm[psm];
	const GSVector4i pgmsk = GSVector4i(psm_s.pgs).xyxy() - GSVector4i(1);
	return (rc & pgmsk).eq(GSVector4i::zero());
}

/// Whether the blocks of a page are numbered so that the top left block of any rectangle is its first and the bottom
/// right block its last. The depth formats swap the halves of the page, and the 16S formats interleave its rows.
static bool BlocksInReadingOrder(u32 psm)
{
	return !GSLocalMemory::m_psm[psm].depth && psm != PSMCT16S;
}

/// In a buffer narrower than a page every row of pages is the same memory. A rectangle that crosses from one row to the
/// next is made one whole page high, so that its corners are in order again.
static GSVector4i FoldPageRows(u32 bw, const GSVector2i& pgs, const GSVector4i& rect)
{
	if (static_cast<int>(bw * 64) >= pgs.x || ((rect.y ^ (rect.w - 1)) & ~(pgs.y - 1)) == 0)
		return rect;
	return GSVector4i(rect.x, 0, rect.z, pgs.y);
}

/// The first or last block of `part`, which lies inside one page. Not wrapped at the end of memory.
static u32 OutermostBlock(u32 bp, u32 bw, u32 psm, const GSVector4i& part, bool last)
{
	const GSLocalMemory::psm_t& p = GSLocalMemory::m_psm[psm];
	const GSOffset off(p.info, bp, bw, psm);
	const bool base_on_page = (bp & (GS_BLOCKS_PER_PAGE - 1)) == 0;
	if (psm != PSMCT16S && psm != PSMZ16S && base_on_page)
	{
		// A depth buffer. The right half of the page comes before the left, and the lower half before the upper. This runs
		// for each target on each draw, and the search below is far too slow for that.
		const int half_x = (part.x & ~(p.pgs.x - 1)) + p.pgs.x / 2;
		const int half_y = (part.y & ~(p.pgs.y - 1)) + p.pgs.y / 2;
		const bool split_x = part.x < half_x && part.z > half_x;
		const bool split_y = part.y < half_y && part.w > half_y;
		return last ? off.bnNoWrap((split_x ? half_x : part.z) - 1, (split_y ? half_y : part.w) - 1) :
			off.bnNoWrap(split_x ? half_x : part.x, split_y ? half_y : part.y);
	}

	const int right = (part.z + p.bs.x - 1) / p.bs.x;
	const int bottom = (part.w + p.bs.y - 1) / p.bs.y;
	GSOffset::BNHelper bn = off.bnMulti(part.x, part.y);
	u32 best = bn.valueNoWrap();
	for (; bn.blkY() < bottom; bn.nextBlockY())
	{
		for (; bn.blkX() < right; bn.nextBlockX())
			best = last ? std::max(best, bn.valueNoWrap()) : std::min(best, bn.valueNoWrap());
	}
	if (!p.depth || base_on_page)
		return best;

	// With the base off a page, the halves are swapped in the pages of memory and not in those of the rectangle, and
	// the next page of the rectangle can hold the outermost block. It is in the same page of memory.
	return last ? (best | (GS_BLOCKS_PER_PAGE - 1)) : (best & ~(GS_BLOCKS_PER_PAGE - 1));
}

u32 GSLocalMemory::FirstBlockNoWrap(u32 bp, u32 bw, u32 psm, const GSVector4i& r)
{
	const GSVector2i& pgs = m_psm[psm].pgs;
	const GSVector4i rect = FoldPageRows(bw, pgs, r);
	if (BlocksInReadingOrder(psm))
		return GSOffset(m_psm[psm].info, bp, bw, psm).bnNoWrap(rect.x, rect.y);

	// It is in the page of the top left corner.
	const GSVector4i part(rect.x, rect.y, std::min(rect.z, (rect.x | (pgs.x - 1)) + 1), std::min(rect.w, (rect.y | (pgs.y - 1)) + 1));
	return OutermostBlock(bp, bw, psm, part, false);
}

u32 GSLocalMemory::LastBlockNoWrap(u32 bp, u32 bw, u32 psm, const GSVector4i& r)
{
	const GSVector2i& pgs = m_psm[psm].pgs;
	const GSVector4i rect = FoldPageRows(bw, pgs, r);
	if (BlocksInReadingOrder(psm))
		return GSOffset(m_psm[psm].info, bp, bw, psm).bnNoWrap(rect.z - 1, rect.w - 1);

	// It is in the page of the bottom right corner.
	const GSVector4i part(std::max(rect.x, (rect.z - 1) & ~(pgs.x - 1)), std::max(rect.y, (rect.w - 1) & ~(pgs.y - 1)), rect.z, rect.w);
	return OutermostBlock(bp, bw, psm, part, true);
}

u32 GSLocalMemory::GetStartBlockAddress(u32 bp, u32 bw, u32 psm, GSVector4i rect)
{
	// If rect is page aligned, we can assume it's the start of the page. Z formats don't place block 0
	// in the top-left, so we have to round them down.
	const GSVector2i page_size = GSLocalMemory::m_psm[psm].pgs;
	if ((rect.x & (page_size.x - 1)) == 0 && (rect.y & (page_size.y - 1)) == 0)
		return m_psm[psm].info.bn(rect.x, rect.y, bp, bw) & ~(GS_BLOCKS_PER_PAGE - 1);

	return FirstBlockNoWrap(bp, bw, psm, rect) & (GS_MAX_BLOCKS - 1);
}

u32 GSLocalMemory::GetEndBlockAddress(u32 bp, u32 bw, u32 psm, GSVector4i rect)
{
	// If rect is page aligned, we can assume it ends on the last block of a page of memory.
	// Using real end point for Z formats causes problems because it's a lower value.
	const GSVector2i page_size = GSLocalMemory::m_psm[psm].pgs;
	if ((rect.z & (page_size.x - 1)) == 0 && (rect.w & (page_size.y - 1)) == 0)
		return m_psm[psm].info.bn(rect.z - 1, rect.w - 1, bp, bw) | (GS_BLOCKS_PER_PAGE - 1);

	return LastBlockNoWrap(bp, bw, psm, rect) & (GS_MAX_BLOCKS - 1);
}

u32 GSLocalMemory::GetUnwrappedEndBlockAddress(u32 bp, u32 bw, u32 psm, GSVector4i rect)
{
	const u32 result = GetEndBlockAddress(bp, bw, psm, rect);
	return (result < bp) ? (result + GS_MAX_BLOCKS) : result;
}

GSVector4i GSLocalMemory::GetRectForPageOffset(u32 base_bp, u32 offset_bp, u32 bw, u32 psm)
{
	pxAssert((base_bp % GS_BLOCKS_PER_PAGE) == 0 && (offset_bp % GS_BLOCKS_PER_PAGE) == 0);

	const u32 page_offset = (offset_bp - base_bp) >> 5;
	const GSVector2i& pgs = m_psm[psm].pgs;
	const u32 valid_bw = std::max(1U, bw);
	const GSVector2i page_offset_xy = GSVector2i(page_offset % valid_bw, page_offset / std::max(1U, valid_bw));
	return GSVector4i(pgs * page_offset_xy).xyxy() + GSVector4i::loadh(pgs);
}

bool GSLocalMemory::HasOverlap(const u32 src_bp, const u32 src_bw, const u32 src_psm, const GSVector4i src_rect,
                               const u32 dst_bp, const u32 dst_bw, const u32 dst_psm, const GSVector4i dst_rect)
{
	u32 src_start_bp = GSLocalMemory::GetStartBlockAddress(src_bp, src_bw, src_psm, src_rect) & ~(GS_BLOCKS_PER_PAGE - 1);
	u32 dst_start_bp = GSLocalMemory::GetStartBlockAddress(dst_bp, dst_bw, dst_psm, dst_rect) & ~(GS_BLOCKS_PER_PAGE - 1);

	u32 src_end_bp = ((GSLocalMemory::GetUnwrappedEndBlockAddress(src_bp, src_bw, src_psm, src_rect) + 1) + (GS_BLOCKS_PER_PAGE - 1)) & ~(GS_BLOCKS_PER_PAGE - 1);
	u32 dst_end_bp = ((GSLocalMemory::GetUnwrappedEndBlockAddress(dst_bp, dst_bw, dst_psm, dst_rect) + 1) + (GS_BLOCKS_PER_PAGE - 1)) & ~(GS_BLOCKS_PER_PAGE - 1);

	if (dst_end_bp > GS_MAX_BLOCKS && src_end_bp < dst_start_bp)
	{
		src_start_bp += GS_MAX_BLOCKS;
		src_end_bp += GS_MAX_BLOCKS;
	}
	else if (src_end_bp > GS_MAX_BLOCKS && dst_end_bp < src_start_bp)
	{
		dst_start_bp += GS_MAX_BLOCKS;
		dst_end_bp += GS_MAX_BLOCKS;
	}

	if (src_start_bp < dst_end_bp && dst_start_bp < src_end_bp)
		return true;

	return false;
}

///////////////////

void GSLocalMemory::Move(const GIFRegBITBLTBUF& BITBLTBUF, const GIFRegTRXPOS& TRXPOS, const GIFRegTRXREG& TRXREG)
{
	// Measured on silicon (SCPH-30001, gs-mem hardware capture 2026-08-11): the GS
	// stages a local-to-local transfer through a 128-PIXEL buffer -- it reads 128
	// pixels in walk order, writes them, then reads the next 128. Overlap inside a
	// chunk therefore behaves like a snapshot, and overlap across a chunk boundary
	// smears by exactly one chunk. The buffer is 128 pixels at every pixel depth
	// (512/256/128 bytes at 32/16/8 bpp -- pixels, not bytes), TRXPOS.DIR is
	// honoured literally in both axes, and a cross-format copy moves the low
	// min(src,dst) bits of each pixel, leaving the rest of the destination pixel
	// untouched (a 16->32 copy keeps the destination's top sixteen bits). One
	// parameter explains all 163,840 words of the capture's local-to-local section;
	// the previous scan-order heuristics were 5,800 words wrong on its six
	// overlapping copies.

	const int w = TRXREG.RRW;
	const int h = TRXREG.RRH;

	const int xinc = TRXPOS.DIRX ? -1 : 1;
	const int yinc = TRXPOS.DIRY ? -1 : 1;
	const int sx = TRXPOS.DIRX ? (TRXPOS.SSAX + w - 1) : TRXPOS.SSAX;
	const int dx = TRXPOS.DIRX ? (TRXPOS.DSAX + w - 1) : TRXPOS.DSAX;
	const int sy = TRXPOS.DIRY ? (TRXPOS.SSAY + h - 1) : TRXPOS.SSAY;
	const int dy = TRXPOS.DIRY ? (TRXPOS.DSAY + h - 1) : TRXPOS.DSAY;

	const psm_t& spsm = m_psm[BITBLTBUF.SPSM];
	const psm_t& dpsm = m_psm[BITBLTBUF.DPSM];

	const int sbp = BITBLTBUF.SBP;
	const int sbw = BITBLTBUF.SBW;
	const int dbp = BITBLTBUF.DBP;
	const int dbw = BITBLTBUF.DBW;
	const GSOffset spo = GetOffset(sbp, sbw, BITBLTBUF.SPSM);
	const GSOffset dpo = GetOffset(dbp, dbw, BITBLTBUF.DPSM);

	// The chunked walk. Source values and destination addresses are gathered for
	// up to 128 pixels before any store happens, which is what makes in-chunk
	// overlap read pre-copy data while later chunks see earlier chunks' stores.
	// Chunks run straight across row boundaries; only the pixel count matters.
	static constexpr int kChunkPixels = 128;
	const auto copy = [sx, sy, dx, dy, w, h, xinc, yinc](const GSOffset& dpo, const GSOffset& spo, auto&& readPx, auto&& writePx)
	{
		u32 vals[kChunkPixels];
		u32 daddr[kChunkPixels];
		int n = 0;
		int _sy = sy, _dy = dy;
		for (int y = 0; y < h; y++, _sy += yinc, _dy += yinc)
		{
			GSOffset::PAHelper s = spo.paMulti(0, _sy);
			GSOffset::PAHelper d = dpo.paMulti(0, _dy);
			int _sx = sx, _dx = dx;
			for (int x = 0; x < w; x++, _sx += xinc, _dx += xinc)
			{
				vals[n] = readPx(s.value(_sx & 2047));
				daddr[n] = d.value(_dx & 2047);
				if (++n == kChunkPixels)
				{
					for (int i = 0; i < n; i++)
						writePx(daddr[i], vals[i]);
					n = 0;
				}
			}
		}
		for (int i = 0; i < n; i++)
			writePx(daddr[i], vals[i]);
	};

	if (spsm.trbpp == dpsm.trbpp && spsm.trbpp >= 16)
	{
		if (spsm.trbpp == 32)
		{
			u32* vm = vm32();
			copy(dpo.assertSizesMatch(GSLocalMemory::swizzle32), spo.assertSizesMatch(GSLocalMemory::swizzle32),
				[vm](u32 soff) { return vm[soff]; },
				[vm](u32 doff, u32 v) { vm[doff] = v; });
		}
		else if (spsm.trbpp == 24)
		{
			u32* vm = vm32();
			copy(dpo.assertSizesMatch(GSLocalMemory::swizzle32), spo.assertSizesMatch(GSLocalMemory::swizzle32),
				[vm](u32 soff) { return vm[soff]; },
				[vm](u32 doff, u32 v) { vm[doff] = (vm[doff] & 0xff000000) | (v & 0x00ffffff); });
		}
		else // if (spsm.trbpp == 16)
		{
			u16* vm = vm16();
			copy(dpo.assertSizesMatch(GSLocalMemory::swizzle16), spo.assertSizesMatch(GSLocalMemory::swizzle16),
				[vm](u32 soff) -> u32 { return vm[soff]; },
				[vm](u32 doff, u32 v) { vm[doff] = static_cast<u16>(v); });
		}
	}
	else if (BITBLTBUF.SPSM == PSMT8 && BITBLTBUF.DPSM == PSMT8)
	{
		u8* vm = m_vm8;
		copy(GSOffset::fromKnownPSM(dbp, dbw, PSMT8), GSOffset::fromKnownPSM(sbp, sbw, PSMT8),
			[vm](u32 soff) -> u32 { return vm[soff]; },
			[vm](u32 doff, u32 v) { vm[doff] = static_cast<u8>(v); });
	}
	else if (BITBLTBUF.SPSM == PSMT4 && BITBLTBUF.DPSM == PSMT4)
	{
		copy(GSOffset::fromKnownPSM(dbp, dbw, PSMT4), GSOffset::fromKnownPSM(sbp, sbw, PSMT4),
			[this](u32 soff) { return ReadPixel4(soff); },
			[this](u32 doff, u32 v) { WritePixel4(doff, v); });
	}
	else
	{
		// Cross-format: only the low min(src,dst) bits of each pixel move; the
		// destination pixel keeps its remaining bits (console-measured -- a
		// narrower source does NOT zero-extend into a wider destination).
		const u32 move_bits = std::min(spsm.trbpp, dpsm.trbpp);
		const u32 mask = (move_bits >= 32) ? 0xffffffffu : ((1u << move_bits) - 1);
		copy(dpo, spo,
			[this, &spsm, mask](u32 soff) { return (this->*spsm.rpa)(soff) & mask; },
			[this, &dpsm, mask](u32 doff, u32 v) { (this->*dpsm.wpa)(doff, ((this->*dpsm.rpa)(doff) & ~mask) | v); });
	}

	// The direction only changes the order of the walk, not the set of pixels it writes.
	if (w > 0 && h > 0)
		MarkPagesWritten(dpo, GSVector4i(TRXPOS.DSAX, TRXPOS.DSAY, TRXPOS.DSAX + w, TRXPOS.DSAY + h));
}

void GSLocalMemory::MarkPagesWritten(const GSOffset& off, const GSVector4i& r)
{
	if (!HasPageSet(r)) [[unlikely]]
	{
		MarkAllPagesWritten();
		return;
	}

	// A page whose blocks are all set already holds every mark this rectangle can add, so the walk over the
	// blocks is skipped.
	const u64 seq = ++m_write_seq;
	bool all_marked = true;
	off.loopPages(r, [this, seq, &all_marked](u32 page) {
		m_page_stamp[page] = seq;
		all_marked &= PageBlocksAllMarked(page);
	});
	if (all_marked)
		return;

	// loopBlocks walks the swizzle of `off`, so this marks exactly the blocks a pixel of `r` lives in (the
	// page set above is sometimes a page larger).
	off.loopBlocks(r, [this](u32 block) { SetBlockMarks(block); });
}

void GSLocalMemory::MarkPageRangeWritten(u32 first_page, u32 count)
{
	if (count == 0)
		return;

	if (count >= GS_MAX_PAGES) [[unlikely]]
	{
		MarkAllPagesWritten();
		return;
	}

	const u64 seq = ++m_write_seq;
	for (u32 i = 0, page = first_page % GS_MAX_PAGES; i < count; i++, page = (page + 1) % GS_MAX_PAGES)
	{
		m_page_stamp[page] = seq;
		SetPageBlockMarks(page);
	}
}

void GSLocalMemory::MarkAllPagesWritten()
{
	const u64 seq = ++m_write_seq;
	std::fill(std::begin(m_page_stamp), std::end(m_page_stamp), seq);
	MarkAllHashDirty();
	m_mark_all_events++;
	s_total_mark_all_events.fetch_add(1, std::memory_order_relaxed);
}

void GSLocalMemory::MarkAllHashDirty()
{
	std::fill(std::begin(m_hash_dirty), std::end(m_hash_dirty), ~u64(0));
}

void GSLocalMemory::ReadTexture(const GSOffset& off, const GSVector4i& r, u8* dst, int dstpitch, const GIFRegTEXA& TEXA)
{
	const psm_t& psm = m_psm[off.psm()];

	readTexel rt = psm.rt;
	readTexture rtx = psm.rtx;

	if (r.width() < psm.bs.x || r.height() < psm.bs.y || (r.left & (psm.bs.x - 1)) || (r.top & (psm.bs.y - 1)) || (r.right & (psm.bs.x - 1)) || (r.bottom & (psm.bs.y - 1)))
	{
		GIFRegTEX0 TEX0;

		TEX0.TBP0 = off.bp();
		TEX0.TBW = off.bw();
		TEX0.PSM = off.psm();

		GSVector4i cr = r.ralign<Align_Inside>(psm.bs);

		bool aligned = ((size_t)(dst + (cr.left - r.left) * sizeof(u32)) & 0xf) == 0;

		if (cr.rempty() || !aligned)
		{
			// TODO: expand r to block size, read into temp buffer

			if (!aligned)
				printf("unaligned memory pointer passed to ReadTexture\n");

			for (int y = r.top; y < r.bottom; y++, dst += dstpitch)
			{
				for (int x = r.left, i = 0; x < r.right; x++, i++)
				{
					((u32*)dst)[i] = (this->*rt)(x, y, TEX0, TEXA);
				}
			}
		}
		else
		{
			u8* crdst = dst;

			for (int y = r.top; y < cr.top; y++, dst += dstpitch)
			{
				for (int x = r.left, i = 0; x < r.right; x++, i++)
				{
					((u32*)dst)[i] = (this->*rt)(x, y, TEX0, TEXA);
				}
			}

			for (int y = cr.top; y < cr.bottom; y++, dst += dstpitch)
			{
				for (int x = r.left, i = 0; x < cr.left; x++, i++)
				{
					((u32*)dst)[i] = (this->*rt)(x, y, TEX0, TEXA);
				}

				for (int x = cr.right, i = x - r.left; x < r.right; x++, i++)
				{
					((u32*)dst)[i] = (this->*rt)(x, y, TEX0, TEXA);
				}
			}

			for (int y = cr.bottom; y < r.bottom; y++, dst += dstpitch)
			{
				for (int x = r.left, i = 0; x < r.right; x++, i++)
				{
					((u32*)dst)[i] = (this->*rt)(x, y, TEX0, TEXA);
				}
			}

			if (!cr.rempty())
			{
				crdst += dstpitch * (cr.top - r.top);
				crdst += sizeof(u32) * (cr.left - r.left);
				rtx(*this, off, cr, crdst, dstpitch, TEXA);
			}
		}
	}
	else
	{
		rtx(*this, off, r, dst, dstpitch, TEXA);
	}
}

//

void GSLocalMemory::SaveBMP(const std::string& fn, u32 bp, u32 bw, u32 psm, int w, int h, int x, int y)
{
	int pitch = w * 4;
	int size = pitch * h;
	void* bits = _aligned_malloc(size, VECTOR_ALIGNMENT);

	GIFRegTEX0 TEX0;

	TEX0.TBP0 = bp;
	TEX0.TBW = bw;
	TEX0.PSM = psm;

	readPixel rp = m_psm[psm].rp;

	u8* p = (u8*)bits;

	for (int j = 0; j < h; j++, p += pitch)
	{
		for (int i = 0; i < w; i++)
		{
			((u32*)p)[i] = (this->*rp)(x + i, y + j, TEX0.TBP0, TEX0.TBW);
		}
	}

	GSPng::Save((IsDevBuild || GSConfig.SaveAlpha) ? GSPng::RGB_A_PNG : GSPng::RGB_PNG, fn, static_cast<u8*>(bits), w, h, pitch, GSConfig.PNGCompressionLevel, false);

	_aligned_free(bits);
}

// GSOffset

namespace
{
	/// Helper for GSOffset::pageLooperForRect
	struct alignas(16) TextureAligned
	{
		int ox1, oy1, ox2, oy2; ///< Block-aligned outer rect (smallest rectangle containing the original that is block-aligned)
		int ix1, iy1, ix2, iy2; ///< Page-aligned inner rect (largest rectangle inside original that is page-aligned)
	};

	/// Helper for GSOffset::pageLooperForRect
	TextureAligned align(const GSVector4i& rect, const GSVector2i& blockMask, const GSVector2i& pageMask, int blockShiftX, int blockShiftY)
	{
		GSVector4i outer = rect.ralign_presub<Align_Outside>(blockMask);
		GSVector4i inner = outer.ralign_presub<Align_Inside>(pageMask);
#if _M_SSE >= 0x501
		GSVector4i shift = GSVector4i(blockShiftX, blockShiftY).xyxy();
		outer = outer.srav32(shift);
		inner = inner.srav32(shift);
		return {
			outer.x,
			outer.y,
			outer.z,
			outer.w,
			inner.x,
			inner.y,
			inner.z,
			inner.w,
		};
#else
		GSVector4i outerX = outer.sra32(blockShiftX);
		GSVector4i outerY = outer.sra32(blockShiftY);
		GSVector4i innerX = inner.sra32(blockShiftX);
		GSVector4i innerY = inner.sra32(blockShiftY);
		return {
			outerX.x,
			outerY.y,
			outerX.z,
			outerY.w,
			innerX.x,
			innerY.y,
			innerX.z,
			innerY.w,
		};
#endif
	}

} // namespace

GSOffset::PageLooper GSOffset::pageLooperForRect(const GSVector4i& rect) const
{
	// Plan:
	// - Split texture into tiles on page lines
	// - When bp is not page-aligned, each page-sized tile of texture may touch the page on either side of it
	//   e.g. if bp is 1 on PSMCT32, the top left tile uses page 1 if the rect covers the bottom right block, and uses page 0 if the rect covers any block other than the bottom right
	// - Center tiles (ones that aren't first or last) cover all blocks that the first and last do in a row
	//   Therefore, if the first tile in a row touches the higher of its two pages, subsequent non-last tiles will at least touch the higher of their pages as well (and same for center to last, etc)
	// - Based on the above, we calculate the range of pages a row could touch with full coverage, then add one to the start if the first tile doesn't touch its lower page, and subtract one from the end if the last tile doesn't touch its upper page
	// - This is done separately for the first and last rows in the y axis, as they may not have the same coverage as a row in the middle

	PageLooper out;
	const int topPg = rect.top >> m_pageShiftY;
	const int botPg = (rect.bottom + m_pageMask.y) >> m_pageShiftY;
	const int blockOff = m_bp & 0x1f;
	const int invBlockOff = 32 - blockOff;
	const bool aligned = blockOff == 0;

	out.bp = (m_bp >> 5) + topPg * m_bwPg;
	out.yInc = m_bwPg;
	out.yCnt = botPg - topPg;
	out.firstRowPgXStart = out.midRowPgXStart = out.lastRowPgXStart = rect.left >> m_pageShiftX;
	out.firstRowPgXEnd = out.midRowPgXEnd = out.lastRowPgXEnd = ((rect.right + m_pageMask.x) >> m_pageShiftX) + !aligned;
	out.slowPath = static_cast<u32>(out.yCnt * out.yInc + out.midRowPgXEnd - out.midRowPgXStart) > GS_MAX_PAGES;

	// Page-aligned bp is easy, all tiles touch their lower page but not the upper
	if (aligned)
		return out;

	TextureAligned a = align(rect, m_blockMask, m_pageMask, m_blockShiftX, m_blockShiftY);

	const int shiftX = m_pageShiftX - m_blockShiftX;
	const int shiftY = m_pageShiftY - m_blockShiftY;
	const int blkW = 1 << shiftX;
	const int blkH = 1 << shiftY;

	/// Does the given rect in the texture touch the given page?
	auto rectUsesPage = [&](int x1, int x2, int y1, int y2, bool lowPage) -> bool
	{
		for (int y = y1; y < y2; y++)
			for (int x = x1; x < x2; x++)
				if ((m_blockSwizzle->lookup(x, y) < invBlockOff) == lowPage)
					return true;
		return false;
	};

	/// Do the given coordinates stay within the boundaries of one page?
	auto staysWithinOnePage = [](int o1, int o2, int i1, int i2) -> bool
	{
		// Inner rect being inside out indicates staying within one page
		if (i2 < i1)
			return true;
		// If there's no inner rect, stays in one page if only one side of the page line is used
		if (i2 == i1)
			return o1 == i1 || o2 == i1;
		return false;
	};

	const bool onePageX = staysWithinOnePage(a.ox1, a.ox2, a.ix1, a.ix2);
	/// Adjusts start/end values for lines that don't touch their first/last page
	/// (e.g. if the texture only touches the bottom-left corner of its top-right page, depending on the bp, it may not have any pixels that actually use the last page in the row)
	auto adjustStartEnd = [&](int& start, int& end, int y1, int y2)
	{
		int startAdj1, startAdj2, endAdj1, endAdj2;
		if (onePageX)
		{
			startAdj1 = endAdj1 = a.ox1;
			startAdj2 = endAdj2 = a.ox2;
		}
		else
		{
			startAdj1 = (a.ox1 == a.ix1) ? 0    : a.ox1;
			startAdj2 = (a.ox1 == a.ix1) ? blkW : a.ix1;
			endAdj1   = (a.ox2 == a.ix2) ? 0    : a.ix2;
			endAdj2   = (a.ox2 == a.ix2) ? blkW : a.ox2;
		}

		if (!rectUsesPage(startAdj1, startAdj2, y1, y2, true))
			start++;
		if (!rectUsesPage(endAdj1, endAdj2, y1, y2, false))
			end--;
	};

	// If y stays within one page, loop functions will only look at the `first` fields
	if (staysWithinOnePage(a.oy1, a.oy2, a.iy1, a.iy2))
	{
		adjustStartEnd(out.firstRowPgXStart, out.firstRowPgXEnd, a.oy1, a.oy2);
		return out;
	}

	// Mid rows (if any) will always have full range of y
	adjustStartEnd(out.midRowPgXStart, out.midRowPgXEnd, 0, blkH);
	// For first and last rows, either copy mid if they are full height or separately calculate them with their smaller ranges
	if (a.oy1 != a.iy1)
	{
		adjustStartEnd(out.firstRowPgXStart, out.firstRowPgXEnd, a.oy1, a.iy1);
	}
	else
	{
		out.firstRowPgXStart = out.midRowPgXStart;
		out.firstRowPgXEnd   = out.midRowPgXEnd;
	}
	if (a.oy2 != a.iy2)
	{
		adjustStartEnd(out.lastRowPgXStart, out.lastRowPgXEnd, a.iy2, a.oy2);
	}
	else
	{
		out.lastRowPgXStart = out.midRowPgXStart;
		out.lastRowPgXEnd   = out.midRowPgXEnd;
	}
	return out;
}
