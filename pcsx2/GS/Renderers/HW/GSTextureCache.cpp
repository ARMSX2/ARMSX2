// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GSTextureCache.h"
#include "GSTextureReplacements.h"
#include "GSRendererHW.h"
#include "GS/GSState.h"
#include "GS/GSGL.h"
#include "GS/GSPerfMon.h"
#include "GS/GSUtil.h"
#include "GS/GSBlockId.h"
#include "GS/GSXXH.h"
#include "GSTargetRebase.h"
#include "GSDepthFormatMove.h"

#include "common/Console.h"
#include "common/BitUtils.h"
#include "common/HashCombine.h"
#include "common/SmallString.h"

#include <algorithm>
#include <atomic>

#include "fmt/format.h"

#include <bit>
#include <cinttypes>
#include <cstring>
#include <math.h>

#ifdef __APPLE__
#include <stdlib.h>
#else
#include <malloc.h>
#endif

std::unique_ptr<GSTextureCache> g_texture_cache;

static constexpr size_t UNSWIZZLE_BUFFER_SIZE = 9 * 1024 * 1024;
static u8* s_unswizzle_buffer;

namespace
{
	/// The texture level a hash pass expanded into s_unswizzle_buffer, so that PreloadTexture can upload it
	/// without expanding it a second time. Every other writer of the buffer clears it, and it only matches while
	/// local memory has not been written since the expansion.
	struct UnswizzledLevel
	{
		bool valid = false;
		bool palette = false; ///< Expanded to palette indices (rtxP) rather than colours (rtx).
		u32 tbp0 = 0, tbw = 0, psm = 0;
		u32 pitch = 0;
		u64 texa = 0;
		u64 write_seq = 0;
		const GSLocalMemory* mem = nullptr;
		GSVector4i block_rect = GSVector4i::zero();
	};
} // namespace

static UnswizzledLevel s_unswizzled_level;

/// List of candidates for purging when the hash cache gets too large.
static std::vector<std::pair<GSTextureCache::HashCacheMap::iterator, s32>> s_hash_cache_purge_list;

static GSTextureCache::HashCacheLimits s_hash_cache_limits;
static GSTextureCache::HashCacheStats s_hash_cache_stats;

void GSTextureCache::SetHashCacheLimits(const HashCacheLimits& limits)
{
	s_hash_cache_limits = limits;
}

GSTextureCache::HashCacheLimits GSTextureCache::GetHashCacheLimits()
{
	return s_hash_cache_limits;
}

GSTextureCache::HashCacheStats GSTextureCache::GetHashCacheStats()
{
	return s_hash_cache_stats;
}

static GSTextureCache::HashMemoVerifyReport s_hash_memo_verify_report;
static constexpr u64 HASH_MEMO_VERIFY_PRINT_LIMIT = 20; // lines printed per kind of finding

/// What the last sweep of verify mode saw of each page of local memory.
struct GSTextureCache::HashMemoSweep
{
	u64 hash[GS_MAX_PAGES];
	u64 stamp[GS_MAX_PAGES];
	bool primed = false;
};

void GSTextureCache::SetHashMemoVerify(bool enable)
{
	s_hash_memo_verify = enable;
	s_hash_memo_verify_report = {};
}

GSTextureCache::HashMemoVerifyReport GSTextureCache::GetHashMemoVerifyReport()
{
	return s_hash_memo_verify_report;
}

void GSTextureCache::VerifyWriteStamps(const GSLocalMemory& mem)
{
	if (!m_hash_memo_sweep)
		m_hash_memo_sweep = std::make_unique<HashMemoSweep>();
	HashMemoSweep& sweep = *m_hash_memo_sweep;

	s_hash_memo_verify_report.sweeps++;
	for (u32 page = 0; page < GS_MAX_PAGES; page++)
	{
		const u64 hash = GSXXH3_64bits(mem.m_vm8 + page * GS_PAGE_SIZE, GS_PAGE_SIZE);
		const u64 stamp = mem.PageStamp(page);

		// A mark always moves the stamp, so bytes that changed under the same stamp were stored unmarked.
		if (sweep.primed && hash != sweep.hash[page] && stamp == sweep.stamp[page])
		{
			if (++s_hash_memo_verify_report.missed_writers <= HASH_MEMO_VERIFY_PRINT_LIMIT)
				Console.Error("TC: hash memo MISSED WRITER: page %u changed with no mark (frame %u, stamp %" PRIu64 ")", page, static_cast<u32>(g_perfmon.GetFrame()), stamp);
		}

		sweep.hash[page] = hash;
		sweep.stamp[page] = stamp;
	}
	sweep.primed = true;
}

struct GSTextureCache::BlockHashCache
{
	/// GSLocalMemory::Id() of the memory the hashes describe. 0, which no memory has, before the first use.
	u32 mem_id = 0;
	/// The hash of each block of local memory. Valid where the hash-dirty bit of the memory is clear.
	std::unique_ptr<u64[]> hash{new u64[GS_MAX_BLOCKS]()};
};

static GSTextureCache::BlockHashStats s_block_hash_stats;
static GSTextureCache::BlockHashVerifyReport s_block_hash_verify_report;
static constexpr u64 BLOCK_HASH_VERIFY_PRINT_LIMIT = 20; // lines printed per kind of finding

/// Levels keyed through the cache so far; a counter that HashCacheKey::Create reads before and after a key to
/// tell whether the key used the cache at all.
static u64 s_block_hash_levels_cached = 0;

/// The block hashes of the level being keyed, in the order they are fed to the hash. Sized for a level of 1024
/// texels each way with the smallest block (the 32-bit formats', 8 x 8 texels), plus one block each way for a
/// window that starts away from a block edge. A level with more blocks is keyed without the cache (see
/// HashTextureLevel); no real level is that large.
static constexpr u32 BLOCK_HASH_GATHER_MAX = (1024 / 8 + 1) * (1024 / 8 + 1);
static u64 s_block_hash_gather[BLOCK_HASH_GATHER_MAX];
/// The blocks of the level being keyed: every block in visiting order (s_block_hash_pending_slot), and those whose
/// identities are taken now: where they are, their number, and the identities.
static const u8* s_block_hash_pending_ptr[BLOCK_HASH_GATHER_MAX];
static u32 s_block_hash_pending_slot[BLOCK_HASH_GATHER_MAX];
static u32 s_block_hash_pending_block[BLOCK_HASH_GATHER_MAX];
static u64 s_block_hash_pending_id[BLOCK_HASH_GATHER_MAX];

/// What verify mode has seen of the keys of both forms: the key without the cache to the key with it, and back.
/// Two lookups have the same window if and only if both maps keep one answer for the key.
static std::unordered_map<GSTextureCache::HashCacheKey, u64, GSTextureCache::HashCacheKeyHash> s_block_hash_verify_forward;
static std::unordered_map<GSTextureCache::HashCacheKey, u64, GSTextureCache::HashCacheKeyHash> s_block_hash_verify_reverse;

void GSTextureCache::SetBlockHashVerify(bool enable)
{
	s_block_hash_verify = enable;
	s_block_hash_verify_report = {};
	s_block_hash_verify_forward.clear();
	s_block_hash_verify_reverse.clear();
}

GSTextureCache::BlockHashVerifyReport GSTextureCache::GetBlockHashVerifyReport()
{
	return s_block_hash_verify_report;
}

GSTextureCache::BlockHashStats GSTextureCache::GetBlockHashStats()
{
	return s_block_hash_stats;
}

__fi static u64 HashOneBlock(const u8* block)
{
	return GSBlockId::Hash(block);
}

/// The cache, bound to `mem`: made at first use, with every hash invalidated if it described another memory.
/// Each memory has its own id, so this also catches a renderer that was replaced under a texture cache that
/// was kept.
GSTextureCache::BlockHashCache& GSTextureCache::SyncBlockHashCache(GSLocalMemory& mem)
{
	if (!m_block_hash_cache)
		m_block_hash_cache = std::make_unique<BlockHashCache>();

	BlockHashCache& cache = *m_block_hash_cache;
	if (cache.mem_id != mem.Id())
	{
		mem.MarkAllHashDirty();
		cache.mem_id = mem.Id();
	}
	return cache;
}

u64 GSTextureCache::BlockHash(GSLocalMemory& mem, u32 block)
{
	if (!m_held.empty() && &mem == &g_gs_renderer->m_mem)
		MaterialiseHeldBlocks(&block, 1);
	BlockHashCache& cache = SyncBlockHashCache(mem);
	block %= GS_MAX_BLOCKS;
	if (mem.TestAndClearHashDirty(block))
		cache.hash[block] = HashOneBlock(mem.BlockPtr(block));
	return cache.hash[block];
}

bool GSTextureCache::BlockHashesMatch(GSLocalMemory& mem, const u32* blocks, const u64* hashes, u32 count)
{
	if (!m_held.empty() && &mem == &g_gs_renderer->m_mem)
		MaterialiseHeldBlocks(blocks, count);
	BlockHashCache& cache = SyncBlockHashCache(mem);
	u64* const hash = cache.hash.get();
	for (u32 i = 0; i < count; i++)
	{
		const u32 block = blocks[i] % GS_MAX_BLOCKS;
		if (mem.TestAndClearHashDirty(block))
			hash[block] = HashOneBlock(mem.BlockPtr(block));
		if (hash[block] != hashes[i])
			return false;
	}
	return true;
}

void GSTextureCache::BlockHashes(GSLocalMemory& mem, const u32* blocks, u64* out, u32 count)
{
	if (!m_held.empty() && &mem == &g_gs_renderer->m_mem)
		MaterialiseHeldBlocks(blocks, count);
	BlockHashCache& cache = SyncBlockHashCache(mem);
	u64* const hash = cache.hash.get();
	for (u32 i = 0; i < count; i++)
	{
		const u32 block = blocks[i] % GS_MAX_BLOCKS;
		if (mem.TestAndClearHashDirty(block))
			hash[block] = HashOneBlock(mem.BlockPtr(block));
		out[i] = hash[block];
	}
}

void GSTextureCache::NoteBlocksFilled(GSLocalMemory& mem, u32 first_page, u32 count, u32 word)
{
	if (!s_block_hash_cache_enabled || count == 0)
		return;

	// The identity of a block of `word`, kept for the next fill of the same word (a game clears with few colours).
	static u32 s_last_word = 0;
	static u64 s_last_id = GSBlockId::HashFill(0);
	if (word != s_last_word)
	{
		s_last_id = GSBlockId::HashFill(word);
		s_last_word = word;
	}

	BlockHashCache& cache = SyncBlockHashCache(mem);
	u64* const hashes = cache.hash.get();
	for (u32 i = 0; i < std::min<u32>(count, GS_MAX_PAGES); i++)
	{
		const u32 first_block = ((first_page + i) % GS_MAX_PAGES) * GS_BLOCKS_PER_PAGE;
		for (u32 b = 0; b < GS_BLOCKS_PER_PAGE; b++)
			hashes[first_block + b] = s_last_id;
		mem.ClearPageHashDirty(first_page + i);
	}
}

/// Verify mode, one lookup: the key the cache gave the window (`cached`, whose TEX0Hash is the cached form) and
/// the hash it has without the cache. Checks that the two forms agree on which windows are one.
static void VerifyBlockHashKey(const GSTextureCache::HashCacheKey& cached, u64 uncached_hash)
{
	GSTextureCache::BlockHashVerifyReport& report = s_block_hash_verify_report;
	report.lookups++;

	GSTextureCache::HashCacheKey uncached = cached;
	uncached.TEX0Hash = uncached_hash;

	// Two windows with one key without the cache must have one with it, or a hit is lost.
	const auto forward = s_block_hash_verify_forward.emplace(uncached, cached.TEX0Hash);
	if (!forward.second && forward.first->second != cached.TEX0Hash)
	{
		if (++report.extra_misses <= BLOCK_HASH_VERIFY_PRINT_LIMIT)
			Console.Error("TC: block hash cache EXTRA MISS: tbp0 0x%x psm %u: one key without the cache, two with it", static_cast<u32>(cached.TEX0.TBP0), static_cast<u32>(cached.TEX0.PSM));
	}

	// Two windows with one key with the cache must have one without it, or a wrong texture is used.
	const auto reverse = s_block_hash_verify_reverse.emplace(cached, uncached_hash);
	if (!reverse.second && reverse.first->second != uncached_hash)
	{
		if (++report.false_hits <= BLOCK_HASH_VERIFY_PRINT_LIMIT)
			Console.Error("TC: block hash cache FALSE HIT: tbp0 0x%x psm %u: one key with the cache, two without it", static_cast<u32>(cached.TEX0.TBP0), static_cast<u32>(cached.TEX0.PSM));
	}
}

/// Counts a memo hit and compares its hash with the one computed afresh. False if they differ.
static bool VerifyHashMemoHit(const GIFRegTEX0& TEX0, u64 memo, u64 fresh)
{
	s_hash_memo_verify_report.hits++;
	if (memo == fresh)
		return true;

	if (++s_hash_memo_verify_report.mismatches <= HASH_MEMO_VERIFY_PRINT_LIMIT)
	{
		Console.Error("TC: hash memo MISMATCH: tbp0 0x%x psm %u tw %u th %u memo %016" PRIx64 " fresh %016" PRIx64,
			static_cast<u32>(TEX0.TBP0), static_cast<u32>(TEX0.PSM), static_cast<u32>(TEX0.TW), static_cast<u32>(TEX0.TH), memo, fresh);
	}
	return false;
}

#ifdef PCSX2_DEVBUILD
// We can only set one texture name per command buffer, which would break our fancy texture cache RT/DS/texture naming.
// So, when debug device is enabled, don't reuse any textures that are drawable.
__fi static bool PreferReusedLabelledTexture()
{
	return !GSConfig.UseDebugDevice;
}
#else
__fi static constexpr bool PreferReusedLabelledTexture()
{
	return true;
}
#endif

GSTextureCache::GSTextureCache()
{
	// In theory 4MB is enough but 9MB is safer for overflow (8MB
	// isn't enough in custom resolution)
	// Test: onimusha 3 PAL 60Hz
	s_unswizzle_buffer = (u8*)_aligned_malloc(UNSWIZZLE_BUFFER_SIZE, VECTOR_ALIGNMENT);
	pxAssertRel(s_unswizzle_buffer, "Failed to allocate unswizzle buffer");

	m_surface_offset_cache.reserve(S_SURFACE_OFFSET_CACHE_MAX_SIZE);
}

GSTextureCache::~GSTextureCache()
{
	RemoveAll(true, true, true);
	DropAllHeld();

	s_hash_cache_purge_list = {};
	_aligned_free(s_unswizzle_buffer);
}

void GSTextureCache::ReadbackAll()
{
	MaterialiseAllHeld();
	for (int type = 0; type < 2; type++)
	{
		for (auto t : m_dst[type])
		{
			// Callers (CSR reset, savestate freeze, renderer swap) consume local memory
			// straight after this, so these reads can never be deferred to a later frame.
			Read(t, t->m_drawn_since_read, true);
		}
	}
}

void GSTextureCache::RemoveAll(bool sources, bool targets, bool hash_cache)
{
	InvalidateTemporaryZ();
	if (targets)
		DiscardPendingDownloads();

	if (sources || targets)
	{
		m_src.RemoveAll();
		m_palette_map.Clear();
		m_source_memory_usage = 0;
	}

	if (targets)
	{
		for (int type = 0; type < 2; type++)
		{
			for (auto t : m_dst[type])
				delete t;

			m_dst[type].clear();
		}

		m_target_heights.clear();
		m_surface_offset_cache.clear();
		m_target_memory_usage = 0;
	}

	if (hash_cache)
	{
		for (auto it : m_hash_cache)
		{
			g_gs_device->Recycle(it.second.texture);
			if (it.second.native)
				g_gs_device->Recycle(it.second.native);
		}

		m_hash_cache.clear();
		m_hash_cache_memory_usage = 0;
		m_hash_cache_replacement_memory_usage = 0;
	}
}

void GSTextureCache::ReleaseKeptDeviceObjects()
{
	DropAllHeld();
	m_color_download_texture.reset();
	m_uint16_download_texture.reset();
	m_uint32_download_texture.reset();
}

bool GSTextureCache::FullRectDirty(Target* target, u32 rgba_mask)
{
	GSDirtyRect single;
	const bool is_single = target->m_dirty.Single(&single);

	// One complete dirty rect, not pieces (Add dirty rect function should be able to join these all together).
	if (is_single && (rgba_mask & single.rgba._u32) == rgba_mask && target->m_valid.rintersect(single.r).eq(target->m_valid))
	{
		if (rgba_mask == 0x8 && target->m_TEX0.PSM == PSMCT32)
		{
			target->m_valid_alpha_high = false;
			target->m_valid_alpha_low = false;
			return false;
		}
		return true;
	}

	// Check drawn areas on dst matches.
	if (target->m_was_dst_matched && is_single && target->m_drawn_since_read.rintersect(single.r).eq(target->m_drawn_since_read))
	{
		return true;
	}

	return false;
}

bool GSTextureCache::FullRectDirty(Target* target)
{
	return FullRectDirty(target, GSUtil::GetChannelMask(target->m_TEX0.PSM));
}

namespace
{
	constexpr u32 INDEX_PAGES = 2 * GS_MAX_PAGES;
	std::array<u16, INDEX_PAGES> s_index_count{};
	std::array<u64, INDEX_PAGES / 64> s_index_bits{};

	void IndexStep(u32 page, int delta)
	{
		const u16 before = s_index_count[page];
		const u16 after = static_cast<u16>(before + delta);
		s_index_count[page] = after;
		if ((before == 0) != (after == 0))
			s_index_bits[page >> 6] ^= u64(1) << (page & 63);
	}

} // namespace

__noinline void GSTextureCache::Surface::RangeChanged()
{
	// A source's block range is read by neither a lookup that finds it nor an invalidation that is skipped.
	if (m_is_target)
	{
		BumpTargetGeneration();
		GSTextureCache::ReindexTarget(static_cast<Target*>(this));
	}
}

void GSTextureCache::ReindexTarget(Target* t)
{
	const u32 lo = t->m_TEX0.TBP0 >> 5;
	const u32 hi = std::min(t->UnwrappedEndBlock() >> 5, INDEX_PAGES - 1);
	if (t->m_indexed && t->m_index_lo == lo && t->m_index_hi == hi)
		return;
	// Pages the old range had and the new one has not lose one; pages the new one has and the old had not gain one.
	const bool was = t->m_indexed;
	const u32 olo = t->m_index_lo, ohi = t->m_index_hi;
	if (was)
	{
		for (u32 p = olo; p <= ohi; p++)
			if (p < lo || p > hi)
				IndexStep(p, -1);
	}
	for (u32 p = lo; p <= hi; p++)
		if (!was || p < olo || p > ohi)
			IndexStep(p, +1);
	t->m_index_lo = static_cast<u16>(lo);
	t->m_index_hi = static_cast<u16>(hi);
	t->m_indexed = true;
}

void GSTextureCache::UnindexTarget(Target* t)
{
	if (t->m_indexed)
	{
		for (u32 p = t->m_index_lo; p <= t->m_index_hi; p++)
			IndexStep(p, -1);
		t->m_indexed = false;
	}
}

bool GSTextureCache::TargetsMayReach(u32 bp, u32 end_bp)
{
	const u32 lo = bp >> 5;
	const u32 hi = std::min(std::max(bp, end_bp) >> 5, INDEX_PAGES - 1);
	if (lo > hi)
		return false;
	const u32 w0 = lo >> 6, w1 = hi >> 6;
	for (u32 w = w0; w <= w1; w++)
	{
		u64 bits = s_index_bits[w];
		if (w == w0)
			bits &= ~u64(0) << (lo & 63);
		if (w == w1 && (hi & 63) != 63)
			bits &= (u64(1) << ((hi & 63) + 1)) - 1;
		if (bits)
			return true;
	}
	return false;
}

void GSTextureCache::NoteDirtyAdded(Target* target)
{
	if (target->m_drawn_since_read.rempty())
		return;

	// If we're covering the drawn area, clear it, in case of readback.
	const GSTargetDirty& dirty = target->m_dirty;
	if (dirty.FrontRGBA()._u32 == GSUtil::GetChannelMask(target->m_TEX0.PSM) &&
		target->m_drawn_since_read.rintersect(dirty.GetTotalRect(target->m_TEX0, target->m_unscaled_size)).eq(target->m_drawn_since_read))
	{
		// Probably not completely covered and is still relevant, so don't wipe it.
		if (dirty.MoreThanOne() && target->m_age == 0)
			return;

		target->m_drawn_since_read = GSVector4i::zero();
	}
}

bool GSTextureCache::MarkTargetDirty(Target* target, const GSVector4i& rect, u32 psm, u32 bw, RGBAMask rgba, bool req_linear)
{
	if (rect.rempty())
		return false;
	GL_INS("TC: Dirty rect added for BP %x rect %d,%d->%d->%d", target->m_TEX0.TBP0, rect.x, rect.y, rect.z, rect.w);
	if (!target->m_dirty.Mark(GSDirtyRect(rect, psm, bw, rgba, req_linear), target->m_TEX0.PSM, target->m_TEX0.TBW))
		return false;
	NoteDirtyAdded(target);
	return true;
}

bool GSTextureCache::DirtCoversTarget(Target* target)
{
	// One rectangle is FullRectDirty's case.
	return target->m_dirty.MoreThanOne() &&
		   target->m_dirty.Covers(target->m_valid, target->m_TEX0.PSM, GSUtil::GetChannelMask(target->m_TEX0.PSM));
}

namespace
{
	/// For each format, where block `s` of a page's swizzle (the block number before the Z formats' XOR, less the
	/// page's base) sits in the page, in blocks.
	struct BlockPlaces
	{
		std::array<std::array<GSVector2i, 32>, 64> place;
		std::array<u32, 64> xor_mask;
		std::array<bool, 64> built{};
	};

	const BlockPlaces& PlacesFor(u32 psm)
	{
		static BlockPlaces s_places;
		if (!s_places.built[psm])
		{
			const GSLocalMemory::psm_t& p = GSLocalMemory::m_psm[psm];
			// The Z formats XOR the block number with 0x18, which only moves blocks inside their page.
			const u32 xor_mask = p.depth ? 0x18 : 0;
			const GSOffset off(p.info, 0, std::max(64 / 64, p.pgs.x / 64) * 1u, psm);
			for (int by = 0; by < p.pgs.y / p.bs.y; by++)
			{
				for (int bx = 0; bx < p.pgs.x / p.bs.x; bx++)
				{
					const u32 s = (off.bn(bx * p.bs.x, by * p.bs.y) ^ xor_mask) & 31;
					s_places.place[psm][s] = GSVector2i(bx, by);
				}
			}
			s_places.xor_mask[psm] = xor_mask;
			s_places.built[psm] = true;
		}
		return s_places;
	}
} // namespace

void GSTextureCache::BuildWrittenBlocks(const GSOffset& off, const GSVector4i& rect)
{
	for (const u16 page : m_written.pages)
	{
		m_written.full[page] = 0;
		m_written.part[page] = 0;
	}
	m_written.pages.clear();

	const GSVector4i r = rect.rintersect(GSVector4i(0, 0, GSTargetDirty::MAX_COORD, GSTargetDirty::MAX_COORD));
	if (r.rempty())
		return;
	const GSLocalMemory::psm_t& p = GSLocalMemory::m_psm[off.psm()];
	const GSVector2i& bs = p.bs;
	const GSVector2i& pgs = p.pgs;
	// The Z formats XOR the block number with 0x18, which only moves blocks inside their page.
	const u32 xor_mask = p.depth ? 0x18 : 0;
	const u32 bp = off.bp();
	const auto add = [this](u32 page, u32 full, u32 part) {
		page %= GS_MAX_PAGES;
		if (!(m_written.full[page] | m_written.part[page]))
			m_written.pages.push_back(static_cast<u16>(page));
		m_written.full[page] |= full;
		m_written.part[page] = (m_written.part[page] | part) & ~m_written.full[page];
	};
	const GSVector4i cover = r.ralign<Align_Outside>(bs);
	if (cover.z - cover.x == bs.x && cover.w - cover.y == bs.y)
	{
		// One block, the usual CPU-road write.
		const u32 block = off.bn(cover.x, cover.y);
		const u32 bit = u32(1) << (block & 31);
		const bool whole = cover.eq(r);
		add(block >> 5, whole ? bit : 0, whole ? 0 : bit);
		return;
	}
	for (int py = cover.y & ~(pgs.y - 1); py < cover.w; py += pgs.y)
	{
		for (int px = cover.x & ~(pgs.x - 1); px < cover.z; px += pgs.x)
		{
			const GSVector4i page_rect(px, py, px + pgs.x, py + pgs.y);
			if (page_rect.rintersect(r).eq(page_rect))
			{
				// A whole page: its 32 blocks are the 32 block numbers from the page's base, which may start part
				// way through a physical page and run into the next.
				const u32 rel = ((off.bn(px, py) ^ xor_mask) - bp) & (GS_MAX_BLOCKS - 1);
				const u32 base = (bp + (rel & ~31u)) & (GS_MAX_BLOCKS - 1);
				const u32 phase = base & 31;
				u32 lo = ~0u << phase, hi = phase ? ~0u >> (32 - phase) : 0;
				if (xor_mask)
				{
					// XOR with 0x18 flips bits 3 and 4 of the block number: the four bytes of a page mask reverse.
					lo = __builtin_bswap32(lo);
					hi = __builtin_bswap32(hi);
				}
				add(base >> 5, lo, 0);
				if (hi)
					add((base >> 5) + 1, hi, 0);
				continue;
			}
			const GSVector4i part_rect = page_rect.rintersect(cover);
			for (int y = part_rect.y; y < part_rect.w; y += bs.y)
			{
				GSOffset::BNHelper bn = off.bnMulti(part_rect.x, y);
				for (int x = part_rect.x; x < part_rect.z; x += bs.x, bn.nextBlockX())
				{
					const u32 block = bn.value();
					const u32 bit = u32(1) << (block & 31);
					const bool whole = x >= r.x && y >= r.y && x + bs.x <= r.z && y + bs.y <= r.w;
					add(block >> 5, whole ? bit : 0, whole ? 0 : bit);
				}
			}
		}
	}
}

bool GSTextureCache::MarkWrittenBlocks(Target* t, const GSVector4i& region, RGBAMask rgba)
{
	const u32 tbp = t->m_TEX0.TBP0, tbw = t->m_TEX0.TBW, tpsm = t->m_TEX0.PSM;
	const GSLocalMemory::psm_t& p = GSLocalMemory::m_psm[tpsm];
	// Pages in a row of the target: its width in 64-pixel units over a page's width in them.
	const int row = static_cast<int>(tbw) >> (std::countr_zero(static_cast<u32>(p.pgs.x)) - 6);
	const GSVector4i area = region.ralign<Align_Outside>(p.bs).rintersect(GSVector4i(0, 0, GSTargetDirty::MAX_COORD, GSTargetDirty::MAX_COORD));
	if (area.rempty() || row <= 0)
		return false;

	GSTargetDirty& dirty = t->m_dirty;
	// Most writes land on blocks a write before them already dirtied in full.
	const u32 tmask = GSUtil::GetChannelMask(tpsm);
	const GSTargetDirty::AddressKey key{tbp, tbw, tpsm, tmask, area};
	if (dirty.AddressesAlreadyFull(key, m_written.full.data(), m_written.part.data(), m_written.pages) && (rgba._u32 & ~tmask) == 0)
		return false;

	if (dirty.empty())
		dirty.SetLayout(tpsm, tbw);
	// The blocks are laid out as the target was when its first dirt came; later dirt in another format is
	// marked as rectangles, which the store converts.
	const bool direct = dirty.Psm() == tpsm;
	const u8 value = static_cast<u8>(rgba._u32 & 0xf);
	const BlockPlaces& places = PlacesFor(tpsm);
	const u32 xor_mask = places.xor_mask[tpsm];
	const int pages_x = (area.z + p.pgs.x - 1) / p.pgs.x;

	bool any = false;
	for (const u16 page : m_written.pages)
	{
		const u32 written = m_written.full[page] | m_written.part[page];
		// Blocks the mirror already holds in full gain nothing from this write.
		u32 bits = (rgba._u32 & ~tmask) == 0 ? written & ~dirty.AddressesFull(page) : written;
		const u32 noted = bits;
		while (bits)
		{
			const u32 b = std::countr_zero(bits);
			bits &= bits - 1;
			const u32 block = (page << 5) | b;
			const u32 rel = ((block ^ xor_mask) - tbp) & (GS_MAX_BLOCKS - 1);
			const int lin = static_cast<int>(rel >> 5);
			const GSVector2i in_page = places.place[tpsm][rel & 31];
			// Every page position whose block address this is: x past the buffer width folds onto the rows below.
			for (int py = lin / row, px = lin % row; py >= 0 && px < pages_x; py--, px += row)
			{
				const int x = px * p.pgs.x + in_page.x * p.bs.x;
				const int y = py * p.pgs.y + in_page.y * p.bs.y;
				if (x < area.x || x >= area.z || y < area.y || y >= area.w)
					continue;
				if (direct)
				{
					any |= dirty.MarkBlock(x >> dirty.BlockShiftX(), y >> dirty.BlockShiftY(), value);
				}
				else
				{
					any |= dirty.Mark(GSDirtyRect(GSVector4i(x, y, x + p.bs.x, y + p.bs.y), tpsm, tbw, rgba, false), tpsm, tbw);
				}
			}
		}
		// Every block of the area at these addresses now holds the write's channels.
		if (direct && (value & tmask) == tmask && noted)
			dirty.NoteAddressesFull(page, noted);
	}
	return any;
}

void GSTextureCache::ResizeTarget(Target* t, GSVector4i rect, u32 tbp, u32 psm, u32 tbw)
{
	// Valid area isn't the whole texture anyway, no point in expanding.
	if (t->m_valid.z < t->m_unscaled_size.x || t->m_valid.w < t->m_unscaled_size.y)
		return;

	const GSVector2i size_delta = {std::max(0, (rect.z - t->m_valid.z)), std::max(0, (rect.w - t->m_valid.w))};
	// If it's 1 row, it's probably the texture bounds accounting for bilinear, ignore it.
	if (size_delta.x > 1 || size_delta.y > 1)
	{
		RGBAMask rgba;
		rgba._u32 = GSUtil::GetChannelMask(t->m_TEX0.PSM);
		// Dirty the expanded areas.
		MarkTargetDirty(t, GSVector4i(t->m_valid.x, t->m_valid.w, t->m_valid.z + std::max(0, size_delta.x), t->m_valid.w + std::max(0, size_delta.y)), t->m_TEX0.PSM, t->m_TEX0.TBW, rgba);
		MarkTargetDirty(t, GSVector4i(t->m_valid.z, t->m_valid.y, t->m_valid.z + std::max(0, size_delta.x), t->m_valid.w), t->m_TEX0.PSM, t->m_TEX0.TBW, rgba);
		const GSVector4i valid_rect = {t->m_valid.x, t->m_valid.y, t->m_valid.z + std::max(0, size_delta.x), t->m_valid.w + std::max(0, size_delta.y)};
		// Resizes of edges due to bilinear filtering and tex is rt could cause bad valid rects.
		t->UpdateValidity(valid_rect, size_delta.x > 2 || size_delta.y > 2);
		GetTargetSize(tbp, tbw, psm, valid_rect.z, valid_rect.w);
		const int new_w = std::max(t->m_unscaled_size.x, valid_rect.z);
		const int new_h = std::max(t->m_unscaled_size.y, valid_rect.w);
		t->ResizeTexture(new_w, new_h);
	}
}


bool GSTextureCache::CanTranslate(u32 bp, u32 bw, u32 spsm, GSVector4i r, u32 dbp, u32 dpsm, u32 dbw)
{
	const GSVector2i src_page_size = GSLocalMemory::m_psm[spsm].pgs;
	const GSVector2i dst_page_size = GSLocalMemory::m_psm[dpsm].pgs;
	const u32 src_bw = std::max(1U, bw);
	const u32 dst_bw = std::max(1U, dbw);
	const bool block_layout_match = GSLocalMemory::m_psm[spsm].bpp == GSLocalMemory::m_psm[dpsm].bpp;
	const bool bp_page_aligned_bp = ((bp & ~((1 << 5) - 1)) == bp) || bp == dbp || (block_layout_match && src_bw == dst_bw);
	const GSVector4i page_mask(GSVector4i((src_page_size.x - 1), (src_page_size.y - 1)).xyxy());
	const GSVector4i masked_rect(r & ~page_mask);
	const int src_pixel_width = src_bw * 64;
	const int dst_pixel_width = dst_bw * 64;
	// We can do this if:
	// The page width matches.
	// The rect width is less than the width of the destination texture and the height is less than or equal to 1 page high.
	// The rect width and height is equal to the page size and it covers the width of the incoming bw, so lines are sequential.
	const bool page_aligned_rect = masked_rect.xyxy().eq(r.xyxy());
	const bool width_match = (src_pixel_width / src_page_size.x) == (dst_pixel_width / dst_page_size.x);
	const bool sequential_pages = page_aligned_rect && r.x == 0 && r.z == src_pixel_width;
	const bool single_row = ((src_pixel_width / src_page_size.x) <= (dst_pixel_width / dst_page_size.x)) && r.width() <= src_pixel_width && r.height() <= src_page_size.y;
	const bool single_page_aligned = page_aligned_rect && r.z <= src_page_size.x && r.w <= src_page_size.y;
	if (block_layout_match)
	{
		// Same swizzle, so as long as the block is aligned and it's not a crazy size, we can translate it.
		return bp_page_aligned_bp && (width_match || single_row || single_page_aligned || sequential_pages);
	}
	else
	{
		// If the format is different, the rect needs to additionally aligned to the pages.
		return bp_page_aligned_bp && page_aligned_rect && (single_row || single_page_aligned || width_match || sequential_pages);
	}
}

GSVector4i GSTextureCache::TranslateAlignedRectByPage(u32 tbp, u32 tebp, u32 tbw, u32 tpsm, GSVector4i t_r, u32 sbp, u32 spsm, u32 sbw, GSVector4i src_r, bool is_invalidation)
{
	const GSVector2i src_page_size = GSLocalMemory::m_psm[spsm].pgs;
	const GSVector2i dst_page_size = GSLocalMemory::m_psm[tpsm].pgs;
	const int clamped_sbw = static_cast<int>(std::max(1U, sbw));
	const int clamped_tbw = static_cast<int>(std::max(1U, tbw));
	const int src_bw = clamped_sbw * 64;
	const int dst_bw = clamped_tbw * 64;
	const GSLocalMemory::psm_t& s_psm = GSLocalMemory::m_psm[spsm];
	const GSLocalMemory::psm_t& t_psm = GSLocalMemory::m_psm[tpsm];
	const int src_pgw = std::max(1, src_bw / src_page_size.x);
	const int dst_pgw = std::max(1, dst_bw / dst_page_size.x);
	GSVector4i in_rect = src_r;

	if (sbp < tebp && tebp < tbp)
		sbp += 0x4000;
	// DST = the target we're trying to fit in to.
	// SRC = the format being requested, so we want to from SRC to DST.
	int page_offset = (static_cast<int>(sbp) - static_cast<int>(tbp)) >> 5;
	const int block_offset = (static_cast<int>(sbp) - static_cast<int>(tbp)) & 0x1F;

	if (!(s_psm.bpp == t_psm.bpp) || block_offset)
	{
		if (block_offset)
			in_rect = in_rect.ralign<Align_Outside>(s_psm.bs);
		else
			in_rect = in_rect.ralign<Align_Outside>(s_psm.pgs);

		// Convert rect down in to pages and blocks.
		const GSVector4i in_pages = GSVector4i(in_rect.x / s_psm.pgs.x, in_rect.y / s_psm.pgs.y, in_rect.z / s_psm.pgs.x, in_rect.w / s_psm.pgs.y);
		in_rect -= GSVector4i(in_pages.x * s_psm.pgs.x, in_pages.y * s_psm.pgs.y, in_pages.z * s_psm.pgs.x, in_pages.w * s_psm.pgs.y);
		// Handle a minimum of 1 block, they are a different shape between 16 and 32bit. 8x8 vs 16x8.
		// FIXME: Block layouts are different between 32bit/8bit and other formats (8x4 instead of 4x8), so this could be a problem if the game invalidates too much.
		const GSVector4i in_blocks = GSVector4i(in_rect.x / s_psm.bs.x, in_rect.y / s_psm.bs.y, (in_rect.z + (s_psm.bs.x - 1)) / s_psm.bs.x, (in_rect.w + (s_psm.bs.y - 1)) / s_psm.bs.y);

		// Project Snowblind and Tomb Raider access the rect offset by 1 page and use a region to correct it, we need to account for that here.
		in_rect = GSVector4i(in_pages.x * t_psm.pgs.x, in_pages.y * t_psm.pgs.y, in_pages.z * t_psm.pgs.x, in_pages.w * t_psm.pgs.y);
		in_rect += GSVector4i(in_blocks.x * t_psm.bs.x, in_blocks.y * t_psm.bs.y, in_blocks.z * t_psm.bs.x, in_blocks.w * t_psm.bs.y);

		if (in_rect.rempty())
		{
			DevCon.Warning("Error translating rect");
			return GSVector4i::zero();
		}

		const bool block_matched_format = s_psm.bpp == t_psm.bpp && (clamped_sbw == clamped_tbw || clamped_sbw == 1);
		// If there is block offset left over, try to adjust to that.
		if (block_matched_format)
		{
			GSVector4i b2a_offset = GSVector4i::zero();

			// Compute surface offset elements used for caching.
			SurfaceOffsetKey sok;
			sok.elems[0].bp = sbp;
			sok.elems[0].bw = sbw;
			sok.elems[0].psm = spsm;
			sok.elems[0].rect = src_r;
			sok.elems[1].bp = tbp;
			sok.elems[1].bw = tbw;
			sok.elems[1].psm = tpsm;
			sok.elems[1].rect = t_r;

			// Check cache if we have an offset, if we do use that, otherwise create a new one.
			const auto it = m_surface_offset_cache.find(sok);
			if (it != m_surface_offset_cache.end())
			{
				b2a_offset = it->second.b2a_offset;
				in_rect = (in_rect + b2a_offset.xyxy()).max_i32(GSVector4i(0));
			}
			else
			{
				// No offset found, create a new one.
				const int y_page_offset = (page_offset / (src_bw / s_psm.pgs.x)) * s_psm.pgs.y;
				const GSVector4i target_rect = GSVector4i(0, y_page_offset, src_bw, 2048);
				bool new_b2a_offset_found = false;
				for (b2a_offset.y = target_rect.y; b2a_offset.y < target_rect.w; b2a_offset.y += s_psm.bs.y)
				{
					for (b2a_offset.x = target_rect.x; b2a_offset.x < target_rect.z; b2a_offset.x += s_psm.bs.x)
					{
						const u32 a_candidate_bp = s_psm.info.bn(b2a_offset.x, b2a_offset.y, tbp, sbw);
						if (sbp == a_candidate_bp)
						{
							new_b2a_offset_found = true;
							break;
						}
					}
					if (new_b2a_offset_found)
						break;
				}

				// Offset found/created, add it to cache then update the in_rect with the offset.
				if (new_b2a_offset_found)
				{
					SurfaceOffset so;
					so.is_valid = true;
					so.b2a_offset = b2a_offset;

					// Clear cache if size too big.
					if (m_surface_offset_cache.size() + 1 > S_SURFACE_OFFSET_CACHE_MAX_SIZE)
						m_surface_offset_cache.clear();

					m_surface_offset_cache.emplace(std::make_pair(sok, so));
					in_rect = (in_rect + b2a_offset.xyxy()).max_i32(GSVector4i(0));
				}
			}
		}
	}

	GSVector4i new_rect = GSVector4i::zero();

	if (src_pgw != dst_pgw)
	{
		const int horizontal_dst_page_offset = page_offset % clamped_tbw;
		const bool single_row = ((src_pgw + horizontal_dst_page_offset) <= clamped_tbw) && (in_rect.height() <= dst_page_size.y);
		const bool single_page = (in_rect.width() <= t_psm.pgs.x) && (in_rect.height() <= t_psm.pgs.y);
		const int vertical_offset = in_rect.y / t_psm.pgs.y;
		const int horizontal_offset = in_rect.x / t_psm.pgs.x;
		const int rect_offset = horizontal_offset + (vertical_offset * src_pgw);
		const int rect_pages = std::max(((in_rect.width() / t_psm.pgs.x) % src_pgw) + ((in_rect.height() / t_psm.pgs.y) * src_pgw), 1);
		page_offset += rect_offset;
		in_rect -= GSVector4i(horizontal_offset * t_psm.pgs.x, vertical_offset * t_psm.pgs.y).xyxy();

		if (sbw == 0) // Intentionally check this separately
		{
			// BW == 0 loops vertically on the first page. So just copy the whole page vertically.
			if (in_rect.z > dst_page_size.x)
			{
				new_rect.x = 0;
				new_rect.z = (dst_page_size.x);
			}
			else
			{
				new_rect.x = in_rect.x;
				new_rect.z = in_rect.z;
			}
			if (in_rect.w > dst_page_size.y)
			{
				new_rect.y = 0;
				new_rect.w = dst_page_size.y;
			}
			else
			{
				new_rect.y = in_rect.y;
				new_rect.w = in_rect.w;
			}
		}
		else if (src_pgw == 1 && (horizontal_dst_page_offset + rect_pages) <= clamped_tbw) // Intentionally check this separately
		{
			new_rect.x = (horizontal_dst_page_offset * t_psm.pgs.x) + in_rect.x;
			new_rect.z = new_rect.x + (rect_pages * t_psm.pgs.x);
			new_rect.y = (page_offset / dst_pgw) * t_psm.pgs.y;
			new_rect.w = new_rect.y + t_psm.pgs.y;
		}
		else if (single_row || single_page) // Single page and single row should be handled the same here
		{
			//The offsets will move this to the right place
			const GSVector2i start_page = GSVector2i(page_offset % dst_pgw, page_offset / dst_pgw);
			new_rect.x = (start_page.x * t_psm.pgs.x) + in_rect.x;
			new_rect.z = (start_page.x * t_psm.pgs.x) + in_rect.z;
			new_rect.y = (start_page.y * t_psm.pgs.y) + in_rect.y;
			new_rect.w = (start_page.y * t_psm.pgs.y) + in_rect.w;
		}
		else
		{


			// Fills full length, so count pages based on the width, adjust rect to fill original rect.
			// Battle Assault 3 does a move with BW 7 instead of 8 and does 448x512, instead of 512x448. Same result, but confusing for us.
			if ((in_rect.width() / dst_page_size.x) == src_pgw)
			{
				// The width is mismatched to the page.
				if (!is_invalidation && GSConfig.UserHacks_TextureInsideRt < GSTextureInRtMode::MergeTargets)
				{
					// Rate-limited: on render-target churn this fires thousands of times/second (Rogue Galaxy:
						// 5000+ per session) and a synchronous log per hit is itself a cost that drowns the log.
						// Lock-free geometric backoff — atomic, not a plain static, since the TC can be reached
						// off the GS back thread under pipelined GS. Each emitted line carries the running total.
						static std::atomic<u64> s_uneven_hits{0};
						const u64 uneven_n = s_uneven_hits.fetch_add(1, std::memory_order_relaxed) + 1;
						if ((uneven_n & (uneven_n - 1)) == 0)
							DevCon.Warning("Uneven pages mess up (#%llu) sbp %x dbp %x spgw %d dpgw %d src fmt %d dst fmt %d src_rect %d, %d, %d, %d draw %lld", uneven_n, sbp, tbp, src_pgw, dst_pgw, spsm, tpsm, in_rect.x, in_rect.y, in_rect.z, in_rect.w, GSRendererHW::GetInstance()->s_n);
					return GSVector4i::zero();
				}

				const GSVector2i start_page = GSVector2i(page_offset % dst_pgw, page_offset / dst_pgw);
				int page_count = (in_rect.height() / dst_page_size.y) * src_pgw;

				// Round up to a whole row, it's better than the alternative.
				// Busin 0 - Wizardry Alternative Neo moves with non even rows.
				const int horizontal_offset = (page_count % dst_pgw);
				if (horizontal_offset)
					page_count += dst_pgw - horizontal_offset;

				const int new_height = (page_count / dst_pgw) * dst_page_size.y;
				new_rect.x = 0;
				new_rect.z = dst_pgw * dst_page_size.x;
				new_rect.y = start_page.y * dst_page_size.y;
				new_rect.w = new_rect.y + new_height;
			}
			else
			{
				//TODO: Maybe control dirty blocks directly and add them page at a time for better granularity.
				const GSVector2i start_page = GSVector2i((page_offset + rect_offset) % dst_pgw, page_offset / dst_pgw);
				// Not easily translatable full pages and make sure the height is rounded upto encompass the half row.
				new_rect.x = start_page.x * dst_page_size.x;
				new_rect.z = new_rect.x + in_rect.z;
				new_rect.y = start_page.y * dst_page_size.y;
				new_rect.w = new_rect.y + in_rect.w;
			}
		}
	}
	else if (!block_offset) // Widths match
	{
		const int horizontal_dst_page_offset = page_offset % clamped_tbw;
		const int vertical_dst_page_offset = page_offset / clamped_tbw;
		GSVector4i offset_rect(horizontal_dst_page_offset * t_psm.pgs.x, vertical_dst_page_offset * t_psm.pgs.y);
		new_rect = in_rect + offset_rect.xyxy();
	}
	else
		new_rect = in_rect;

	if (new_rect.z > dst_bw)
	{
		if (new_rect.x >= dst_bw)
		{
			new_rect.x -= dst_bw;
			new_rect.z -= dst_bw;
			new_rect.y += t_psm.pgs.y;
			new_rect.w += t_psm.pgs.y;
		}
		else
		{
			new_rect.z = (dst_pgw * dst_page_size.x);
			new_rect.w += dst_page_size.y;
		}
	}
	return new_rect;
}

/*
GSVector4i GSTextureCache::TranslateAlignedRectByPage(u32 tbp, u32 tebp, u32 tbw, u32 tpsm, u32 sbp, u32 spsm, u32 sbw, GSVector4i src_r, bool is_invalidation)
{
	const GSVector2i src_page_size = GSLocalMemory::m_psm[spsm].pgs;
	const GSVector2i dst_page_size = GSLocalMemory::m_psm[tpsm].pgs;
	const int src_bw = static_cast<int>(std::max(1U, sbw) * 64);
	const int dst_bw = static_cast<int>(std::max(1U, tbw) * 64);
	const int src_pgw = std::max(1, src_bw / src_page_size.x);
	const int dst_pgw = std::max(1, dst_bw / dst_page_size.x);
	GSVector4i in_rect = src_r;

	if (sbp < tebp && tebp < tbp)
		sbp += 0x4000;

	int page_offset = (static_cast<int>(sbp) - static_cast<int>(tbp)) >> 5;
	bool single_page = (in_rect.width() / src_page_size.x) <= 1 && (in_rect.height() / src_page_size.y) <= 1;
	if (!single_page)
	{
		const int inc_vertical_offset = (page_offset / src_pgw) * src_page_size.y;
		const int inc_horizontal_offset = (page_offset % src_pgw) * src_page_size.x;
		in_rect = (in_rect + GSVector4i(0, inc_vertical_offset).xyxy()).max_i32(GSVector4i(0));
		in_rect = (in_rect + GSVector4i(inc_horizontal_offset, 0).xyxy()).max_i32(GSVector4i(0));

		// Project Snowblind and Tomb Raider access the rect offset by 1 page and use a region to correct it, we need to account for that here.
		if (in_rect.x >= (src_pgw * src_page_size.x))
		{
			in_rect.z -= src_pgw * src_page_size.x;
			in_rect.x -= src_pgw * src_page_size.x;
			in_rect.y += src_page_size.y;
			in_rect.w += src_page_size.y;
		}
		page_offset = 0;
		single_page = (in_rect.width() / src_page_size.x) <= 1 && (in_rect.height() / src_page_size.y) <= 1;
	}
	const int vertical_offset = (page_offset / dst_pgw) * dst_page_size.y;
	int horizontal_offset = (page_offset % dst_pgw) * dst_page_size.x;
	const GSVector4i rect_pages = GSVector4i(in_rect.x / src_page_size.x, in_rect.y / src_page_size.y, (in_rect.z + src_page_size.x - 1) / src_page_size.x, (in_rect.w + (src_page_size.y - 1)) / src_page_size.y);
	const bool block_layout_match = GSLocalMemory::m_psm[spsm].bpp == GSLocalMemory::m_psm[tpsm].bpp;
	GSVector4i new_rect = {};

	if (src_pgw != dst_pgw || sbw == 0)
	{
		if (sbw == 0) // Intentionally check this separately
		{
			// BW == 0 loops vertically on the first page. So just copy the whole page vertically.
			if (in_rect.z > dst_page_size.x)
			{
				new_rect.x = 0;
				new_rect.z = (dst_page_size.x);
			}
			else
			{
				new_rect.x = in_rect.x;
				new_rect.z = in_rect.z;
			}
			if (in_rect.w > dst_page_size.y)
			{
				new_rect.y = 0;
				new_rect.w = dst_page_size.y;
			}
			else
			{
				new_rect.y = in_rect.y;
				new_rect.w = in_rect.w;
			}
		}
		else if (static_cast<int>(src_pgw) == rect_pages.width())
		{

			const int totalpages = rect_pages.width() * rect_pages.height();
			const bool full_rows = in_rect.width() == (src_pgw * src_page_size.x);
			const bool single_row = in_rect.x == 0 && in_rect.y == 0 && totalpages <= dst_pgw;
			const bool uneven_pages = (horizontal_offset || (totalpages % dst_pgw) != 0) && !single_row;

			// Less than or equal a page and the block layout matches, just copy the rect
			if (block_layout_match && single_page)
			{
				new_rect = in_rect;
			}
			else if (uneven_pages)
			{
				// Results won't be square, if it's not invalidation, it's a texture, which is problematic to translate, so let's not (FIFA 2005).
				if (!is_invalidation)
				{
					// Rate-limited (see the sibling site above): lock-free geometric backoff.
					static std::atomic<u64> s_uneven_hits2{0};
					const u64 n = s_uneven_hits2.fetch_add(1, std::memory_order_relaxed) + 1;
					if ((n & (n - 1)) == 0)
						DevCon.Warning("Uneven pages mess up (#%llu) sbp %x dbp %x spgw %d dpgw %d", n, sbp, tbp, src_pgw, dst_pgw);
					return GSVector4i::zero();
				}

				//TODO: Maybe control dirty blocks directly and add them page at a time for better granularity.
				const u32 start_y_page = (rect_pages.y * src_pgw) / dst_pgw;
				const u32 end_y_page = ((rect_pages.w * src_pgw) + (dst_pgw - 1)) / dst_pgw;

				// Not easily translatable full pages and make sure the height is rounded upto encompass the half row.
				horizontal_offset = 0;
				new_rect.x = 0;
				new_rect.z = (dst_pgw * dst_page_size.x);
				new_rect.y = (start_y_page * dst_page_size.y);
				new_rect.w = (end_y_page * dst_page_size.y);
			}
			else
			{
				const u32 start_y_page = (rect_pages.y * src_bw) / dst_bw;
				// Full rows in original rect, so pages are sequential
				if (single_row || full_rows)
				{
					new_rect.x = 0;
					new_rect.z = std::min(totalpages * dst_page_size.x, dst_pgw * dst_page_size.x);
					new_rect.y = start_y_page * dst_page_size.y;
					new_rect.w = new_rect.y + (((totalpages + (dst_pgw - 1)) / dst_pgw) * dst_page_size.y);
				}
				else
				{
					DevCon.Warning("Panic! How did we get here?");
				}
			}
		}
		else if (single_page)
		{
			//The offsets will move this to the right place
			new_rect = GSVector4i(rect_pages.x * dst_page_size.x, rect_pages.y * dst_page_size.y, rect_pages.z * dst_page_size.x, rect_pages.w * dst_page_size.y);
		}
		else
			return GSVector4i::zero();
	}
	else
	{
		if (block_layout_match)
		{
			new_rect = in_rect;
			// The width is mismatched to the page.
			// Kinda scary but covering the whole row and the next one should be okay? :/ (Check with MVP 07, sbp == 0x39a0)
			if (rect_pages.z > dst_pgw)
			{
				if (!is_invalidation)
					return GSVector4i::zero();

				// const u32 offset = rect_pages.z - (dst_pgw);
				new_rect.x = 0;
				new_rect.z = dst_pgw * dst_page_size.x;
				new_rect.w += dst_page_size.y;
			}
		}
		else
		{
			new_rect = GSVector4i(rect_pages.x * dst_page_size.x, rect_pages.y * dst_page_size.y, rect_pages.z * dst_page_size.x, rect_pages.w * dst_page_size.y);
		}
	}

	new_rect = (new_rect + GSVector4i(0, vertical_offset).xyxy()).max_i32(GSVector4i(0));
	new_rect = (new_rect + GSVector4i(horizontal_offset, 0).xyxy()).max_i32(GSVector4i(0));

	if (new_rect.z > (static_cast<int>(tbw) * dst_page_size.x))
	{
		new_rect.z = (dst_pgw * dst_page_size.x);
		new_rect.w += dst_page_size.y;
	}

	return new_rect;
}*/

GSVector4i GSTextureCache::TranslateAlignedRectByPage(Target* t, u32 sbp, u32 spsm, u32 sbw, GSVector4i src_r, bool is_invalidation)
{
	return TranslateAlignedRectByPage(t->m_TEX0.TBP0, t->EndBlock(), t->m_TEX0.TBW, t->m_TEX0.PSM, t->m_valid, sbp, spsm, sbw, src_r, is_invalidation);
}

__ri static GSTextureCache::Source* FindSourceInMap(const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA,
	const GSLocalMemory::psm_t& psm_s, const u32* clut, const GSTexture* gpu_clut, const GSVector2i& compare_lod,
	const GSTextureCache::SourceRegion& region, u32 fixed_tex0, GSTextureCache::SourceMap& map, u32 page, const GIFRegCLAMP& CLAMP, GSVector4i read_area)
{
	GSTextureCache::Source* best_s = nullptr;

	const FastList<GSTextureCache::Source*>& list = map.List(page);
	for (auto i = list.begin(); i != list.end(); ++i)
	{
		GSTextureCache::Source* s = *i;
		if (((TEX0.U32[0] ^ s->m_TEX0.U32[0]) | ((TEX0.U32[1] ^ s->m_TEX0.U32[1]) & 3)) != 0) // TBP0 TBW PSM TW TH
			continue;

		// Target are converted (AEM & palette) on the fly by the GPU. They don't need extra check
		if (!s->m_target)
		{
			if (psm_s.pal > 0)
			{
				// If we're doing GPU CLUT, we don't want to use the CPU-converted version.
				if (gpu_clut && !s->m_palette)
					continue;

				// We request a palette texture (psm_s.pal). If the texture was
				// converted by the CPU (!s->m_palette), we need to ensure
				// palette content is the same.
				if (!s->m_palette && !s->ClutMatch({clut, psm_s.pal}))
					continue;
			}
			else
			{
				// We request a 24/16 bit RGBA texture. Alpha expansion was done by
				// the CPU.  We need to check that TEXA is identical
				if (psm_s.fmt > 0 && s->m_TEXA.U64 != TEXA.U64)
					continue;
			}

			// When fixed tex0 is used, we must find a matching region texture. The base likely
			// doesn't contain to the correct region. Bit cheeky here, avoid a logical or by
			// adding the invalid tex0 bit in.
			
			if (((s->m_region.bits | fixed_tex0) != 0))
			{
				const bool is_clamped = CLAMP.WMS == CLAMP_CLAMP && CLAMP.WMT == CLAMP_CLAMP;
				if (is_clamped && s->m_region.GetMinX() == 0 && s->m_region.GetMinY() == 0)
				{
					const GSVector4i read_region = GSVector4i(0, 0, read_area.z, read_area.w);
					const GSVector4i region_area = GSVector4i(s->m_region.GetMinX(), s->m_region.GetMinY(), s->m_region.HasX() ? s->m_region.GetMaxX() : (1 << s->m_TEX0.TW), s->m_region.HasY() ? s->m_region.GetMaxY() : (1 << s->m_TEX0.TW));

					if (!region_area.rintersect(read_region).eq(read_region))
						continue;
				}
				else if (((s->m_region.bits | fixed_tex0) != 0) && s->m_region.bits != region.bits)
				{
					continue;
				}
			}

			// Same base mip texture, but we need to check that MXL was the same as well.
			// When mipmapping is off, this will be 0,0 vs 0,0.
			if (s->m_lod != compare_lod)
				continue;
		}

		map.MoveFront(page, i.Index());
		return s;
	}

	if (best_s != nullptr)
		return best_s;
	else
		return nullptr;
}

GSTextureCache::Source* GSTextureCache::LookupDepthSource(const bool is_depth, const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA, const GIFRegCLAMP& CLAMP, const GSVector4i& r, const bool possible_shuffle, const bool linear, const GIFRegFRAME& frame, bool req_color, bool req_alpha, bool palette, bool* failed)
{
	if (failed)
		*failed = false;
	const auto fail = [failed]() -> Source* {
		if (failed)
			*failed = true;
		return nullptr;
	};
	if (GSConfig.UserHacks_DisableDepthSupport)
	{
		GL_CACHE("TC: LookupDepthSource not supported (0x%x, F:0x%x)", TEX0.TBP0, TEX0.PSM);
		return nullptr;
	}

	GL_CACHE("TC: Lookup Depth Source <%d,%d => %d,%d> (0x%x, %s, BW: %u, CBP: 0x%x, TW: %d, TH: %d)", r.x, r.y, r.z,
		r.w, TEX0.TBP0, GSUtil::GetPSMName(TEX0.PSM), TEX0.TBW, TEX0.CBP, 1 << TEX0.TW, 1 << TEX0.TH);

	const SourceRegion region = SourceRegion::Create(TEX0, CLAMP);
	const GSLocalMemory::psm_t& psm_s = GSLocalMemory::m_psm[TEX0.PSM];
	// Yes, this can get called with color PSMs that have palettes
	const u32* const clut = g_gs_renderer->m_mem.m_clut;
	GSTexture* const gpu_clut = (psm_s.pal > 0) ? g_gs_renderer->m_mem.m_clut.GetGPUTexture() : nullptr;
	Source* src = FindSourceInMap(TEX0, TEXA, psm_s, clut, gpu_clut, GSVector2i(0, 0), region,
		region.IsFixedTEX0(TEX0), m_src, TEX0.TBP0 >> 5, CLAMP, r);
	if (src)
	{
		GL_CACHE("TC: src hit: (0x%x, %s)", TEX0.TBP0, GSUtil::GetPSMName(TEX0.PSM));
		src->Update(r);
		return src;
	}

	Target* dst = nullptr;

	// Check only current frame, I guess it is only used as a postprocessing effect
	const u32 bp = TEX0.TBP0;
	const u32 psm = TEX0.PSM;
	bool inside_target = false;
	GSVector4i target_rc(r);

	GSVector4i block_boundary_rect = target_rc;
	block_boundary_rect.x = block_boundary_rect.x & ~(psm_s.bs.x - 1);
	block_boundary_rect.y = block_boundary_rect.y & ~(psm_s.bs.y - 1);
	// Round up to the nearst block boundary for lookup to avoid problems due to bilinear and inclusive rects.
	block_boundary_rect.z = std::max(target_rc.x + 1, (block_boundary_rect.z + (psm_s.bs.x / 2)) & ~(psm_s.bs.x - 1));
	block_boundary_rect.w = std::max(target_rc.y + 1, (block_boundary_rect.w + (psm_s.bs.y / 2)) & ~(psm_s.bs.y - 1));

	for (auto t : m_dst[DepthStencil])
	{
		if (!t->m_used || (!t->m_dirty.empty() && !is_depth))
			continue;

		if (GSUtil::HasSharedBits(bp, psm, t->m_TEX0.TBP0, t->m_TEX0.PSM))
		{
			GL_INS("TC: Found target in Depth list BP: %x but is RenderTarget", t->m_TEX0.TBP0);
			if (t->m_age == 0)
			{
				// Perfect Match
				dst = t;
				inside_target = false;
				break;
			}
			else if (t->m_age == 1)
			{
				// Better than nothing (Full Spectrum Warrior)
				dst = t;
				inside_target = false;
			}
		}
		else if (!dst && bp >= t->m_TEX0.TBP0 && bp < t->EndBlock())
		{
			const bool can_translate = CanTranslate(bp, TEX0.TBW, psm, r, t->m_TEX0.TBP0, t->m_TEX0.PSM, t->m_TEX0.TBW);
			const bool swizzle_match = psm_s.depth == GSLocalMemory::m_psm[t->m_TEX0.PSM].depth;
			GSVector4i new_rect = block_boundary_rect;

			if (can_translate)
			{
				if (swizzle_match)
				{
					block_boundary_rect = TranslateAlignedRectByPage(t, bp, psm, TEX0.TBW, new_rect);
				}
				else
				{
					const GSVector2i src_page_size = psm_s.pgs;
					new_rect.x &= ~(src_page_size.x - 1);
					new_rect.y &= ~(src_page_size.y - 1);
					new_rect.z = (new_rect.z + (src_page_size.x - 1)) & ~(src_page_size.x - 1);
					new_rect.w = (new_rect.w + (src_page_size.y - 1)) & ~(src_page_size.y - 1);
					block_boundary_rect = TranslateAlignedRectByPage(t, bp & ~((1 << 5) - 1), psm, TEX0.TBW, new_rect);
				}

				if (!block_boundary_rect.rempty())
				{
					dst = t;
					inside_target = true;
				}
			}
		}
	}

	if (dst && psm_s.trbpp != 24 && !dst->HasValidAlpha())
	{
		for (Target* t : m_dst[RenderTarget])
		{
			if (t->m_age <= 1 && t->m_TEX0.TBP0 == bp && t->m_TEX0.TBW == TEX0.TBW && t->HasValidAlpha())
			{
				GL_CACHE("TC: depth: Using RT %x instead of depth because of missing alpha", t->m_TEX0.TBP0);

				// Have to update here, because this is a source, it won't Update().
				if (FullRectDirty(t, 0x7))
				{
					if (!t->Update())
						return fail();
				}
				else if (!t->m_valid_rgb || dst->m_unscaled_size != t->m_unscaled_size)
				{
					if (dst->m_unscaled_size != t->m_unscaled_size)
					{
						t->ResizeTexture(t->m_unscaled_size.x, t->m_unscaled_size.y);
					}

					if (!CopyRGBFromDepthToColor(t, dst))
						return fail();
				}

				t->m_valid = t->m_valid.runion(dst->m_valid);
				dst = t;

				// Don't need to de-RTA here as we were actually copying the RGB over, preserving the existing alpha.
				inside_target = false;
				break;
			}
		}
	}

	if (!dst && is_depth)
	{
		// Retry on the render target (Silent Hill 4)
		for (auto t : m_dst[RenderTarget])
		{
			// FIXME: do I need to allow m_age == 1 as a potential match (as DepthStencil) ???
			if (t->m_age <= 1 && t->m_used && t->m_dirty.empty() && GSUtil::HasSharedBits(bp, psm, t->m_TEX0.TBP0, t->m_TEX0.PSM))
			{
				dst = t;
				inside_target = false;
				break;
			}
		}
	}

	if (dst)
	{
		GL_CACHE("TC: depth: dst %s hit: (0x%x, %s)", to_string(dst->m_type),
			TEX0.TBP0, GSUtil::GetPSMName(psm));

		// Create a shared texture source
		src = new Source(TEX0, TEXA);
		src->m_texture = dst->m_texture;
		src->m_scale = dst->m_scale;
		src->m_unscaled_size = dst->m_unscaled_size;
		src->m_shared_texture = true;
		src->m_target = true; // So renderer can check if a conversion is required
		src->m_target_direct = true;
		src->m_from_target = dst; // avoid complex condition on the renderer
		src->m_from_target_TEX0 = dst->m_TEX0;
		src->m_32_bits_fmt = dst->m_32_bits_fmt;
		src->m_valid_rect = dst->m_valid;
		src->SetEndBlock(dst->EndBlock());

		if (inside_target)
		{
			// Need to set it up as a region target.
			src->m_region.SetX(block_boundary_rect.x, std::max(src->m_from_target->m_valid.z, block_boundary_rect.z));
			src->m_region.SetY(block_boundary_rect.y, std::max(src->m_from_target->m_valid.w, block_boundary_rect.w));
		}

		if (GSRendererHW::GetInstance()->IsTBPFrameOrZ(dst->m_TEX0.TBP0))
		{
			m_temporary_source = src;
		}
		else
		{
			src->SetPages();
			m_src.Add(src, TEX0);
		}

		if (palette)
		{
			AttachPaletteToSource(src, psm_s.pal, true, true);
		}
	}
	else
	{
		// This is a bit of a worry, since it could load junk from local memory... but it's better than skipping the draw.
		return is_depth ? LookupSource(false, TEX0, TEXA, CLAMP, r, nullptr, possible_shuffle, linear, frame, req_color, req_alpha) : nullptr;
	}

	pxAssert(src->m_texture);
	pxAssert(src->m_scale == (dst ? dst->m_scale : 1.0f));

	return src;
}

GSTextureCache::Source* GSTextureCache::LookupSource(const bool is_color, const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA, const GIFRegCLAMP& CLAMP, const GSVector4i& r, const GSVector2i* lod, const bool possible_shuffle, const bool linear, const GIFRegFRAME& frame, bool req_color, bool req_alpha)
{
	GL_CACHE("TC: Lookup Source <%d,%d => %d,%d> (0x%x, %s, BW: %u, CBP: 0x%x, TW: %d, TH: %d)", r.x, r.y, r.z, r.w, TEX0.TBP0, GSUtil::GetPSMName(TEX0.PSM), TEX0.TBW, TEX0.CBP, 1 << TEX0.TW, 1 << TEX0.TH);

	const GSLocalMemory::psm_t& psm_s = GSLocalMemory::m_psm[TEX0.PSM];
	//const GSLocalMemory::psm_t& cpsm = psm.pal > 0 ? GSLocalMemory::m_psm[TEX0.CPSM] : psm;

	const u32* const clut = g_gs_renderer->m_mem.m_clut;
	GSTexture* const gpu_clut = (psm_s.pal > 0) ? g_gs_renderer->m_mem.m_clut.GetGPUTexture() : nullptr;

	SourceRegion region = SourceRegion::Create(TEX0, CLAMP);

	// Prevent everything going to rubbish if a game somehow sends a TW/TH above 10, and region isn't being used.
	if ((TEX0.TW > 10 && !region.HasX()) || (TEX0.TH > 10 && !region.HasY()))
	{
		GL_CACHE("TC: Invalid TEX0 size %ux%u without region, aborting draw.", TEX0.TW, TEX0.TH);
		return nullptr;
	}

	// Invalid values show up in dumps but it's unclear if it's a core issue or a bug in the games.
	// Return a temporary source to prevent the lookup from corrupting the TC.
	if (TEX0.TBW > 32 && !GSUtil::IsValidPSM(static_cast<int>(TEX0.PSM)))
	{
		GL_CACHE("TC: Invalid TEX0 (TBW=%d, PSM=%x), using temporary source.", TEX0.TBW, TEX0.PSM);
		return CreateSource(TEX0, TEXA, CLAMP, nullptr, 0, 0, nullptr, nullptr, nullptr, SourceRegion(), true);
	}

	const GSVector2i compare_lod(lod ? *lod : GSVector2i(0, 0));
	Source* src = nullptr;

	// Region textures might be placed in a different page, so check that first.
	const u32 lookup_page = TEX0.TBP0 >> 5;
	const bool is_fixed_tex0 = region.IsFixedTEX0(1 << TEX0.TW, 1 << TEX0.TH);
	if (region.GetMinX() != 0 || region.GetMinY() != 0)
	{
		const GSOffset offset(psm_s.info, TEX0.TBP0, TEX0.TBW, TEX0.PSM);
		const u32 region_page = offset.bn(region.GetMinX(), region.GetMinY()) >> 5;
		if (lookup_page != region_page)
			src = FindSourceInMap(TEX0, TEXA, psm_s, clut, gpu_clut, compare_lod, region, is_fixed_tex0, m_src, region_page, CLAMP, r);
	}
	if (!src)
		src = FindSourceInMap(TEX0, TEXA, psm_s, clut, gpu_clut, compare_lod, region, is_fixed_tex0, m_src, lookup_page, CLAMP, r);

	if (src && src->m_from_target && GSConfig.UserHacks_TextureInsideRt >= GSTextureInRtMode::MergeTargets && GSLocalMemory::GetUnwrappedEndBlockAddress(TEX0.TBP0, TEX0.TBW, TEX0.PSM, r) > src->m_from_target->EndBlock())
	{
		m_src.RemoveAt(src);
		src = nullptr;
	}

	Target* dst = nullptr;
	int x_offset = 0;
	int y_offset = 0;

	// Indicates that in looking for targets that match the source BP, we found a perfect BP match
	// but the target's valid area was outside the required area for the source. In such cases
	// we want to create a temporary source and load the data from memory.
	bool target_bp_hit_outside_valid_area = false;

#ifdef DISABLE_HW_TEXTURE_CACHE
	if (0)
#else
	if (!src && (GSConfig.UserHacks_CPUFBConversion || TEX0.PSM != PSMT4))
#endif
	{
		const u32 bp = TEX0.TBP0;
		const u32 psm = TEX0.PSM;
		const u32 bw = TEX0.TBW;

		GSVector4i req_rect = r;

		// The read area might be offset but the start of the texture is at the beginning of the space.
		req_rect.x = region.HasX() ? region.GetMinX() : 0;
		req_rect.y = region.HasY() ? region.GetMinY() : 0;

		GSVector4i block_boundary_rect = req_rect;
		block_boundary_rect.x = block_boundary_rect.x & ~(psm_s.bs.x - 1);
		block_boundary_rect.y = block_boundary_rect.y & ~(psm_s.bs.y - 1);
		// Round up to the nearst block boundary for lookup to avoid problems due to bilinear and inclusive rects.
		block_boundary_rect.z = std::max(req_rect.x + 1, (block_boundary_rect.z + (psm_s.bs.x / 2)) & ~(psm_s.bs.x - 1));
		block_boundary_rect.w = std::max(req_rect.y + 1, (block_boundary_rect.w + (psm_s.bs.y / 2)) & ~(psm_s.bs.y - 1));

		// Arc the Lad finds the wrong surface here when looking for a depth stencil.
		// Since we're currently not caching depth stencils (check ToDo in CreateSource) we should not look for it here.

		// (Simply not doing this code at all makes a lot of previsouly missing stuff show (but breaks pretty much everything
		// else.)

		bool found_t = false;
		bool tex_merge_rt = false;
		auto& list = m_dst[RenderTarget];
		for (auto i = list.begin(); i != list.end(); ++i)
		{
			Target* t = *i;
			// Make sure it is page aligned, otherwise things get messy with the pixel order (Tomb Raider Legend).
			if (t->m_used)
			{
				//const bool overlaps = t->Inside(bp, bw, psm, block_boundary_rect);
				const bool overlaps = t->Overlaps(bp, bw, psm, block_boundary_rect);
				// Try to make sure the target has available what we need, be careful of self referencing frames with font in the alpha.
				// Also is we have already found a target which we had to offset in to by using a region or exact address,
				// it's probable that's more correct than being inside (Tomb Raider Legends + Project Snowblind)
				// Vakyrie Profile 2 also has some in draws which get done on a different target due to a slight offset, so we need to make sure we have the newer one.
				if (!overlaps || (found_t && (GSRendererHW::GetInstance()->s_n - dst->m_last_draw) < (GSRendererHW::GetInstance()->s_n - t->m_last_draw)))
					continue;

				// If the BP is offset in to a page and the format does not match, trying to match up the correct position is very difficult since we don't swizzle.
				// Tomb Raider Legends does a block level BP in PSMT8 over a C16 target, which is just a nightmare to get right.
				// Baldurs Gate used to have this too, but now we can translate HW moves inside targets when the format matches.
				constexpr u32 addr_mask = GS_BLOCKS_PER_PAGE - 1;
				if (((bp & addr_mask) != (t->m_TEX0.TBP0 & addr_mask)) && (bp & addr_mask))
					continue;

				const bool width_match = (std::max(64U, bw * 64U) >> GSLocalMemory::m_psm[psm].info.pageShiftX()) ==
				                         (std::max(64U, t->m_TEX0.TBW * 64U) >> GSLocalMemory::m_psm[t->m_TEX0.PSM].info.pageShiftX());

				// Check for transfers that may have occurred within the textures valid area or completely outside it.
				// Transfers completely outside the valid area may not have been given a dirty rect, so we need both checks.
				const bool t_maybe_dirty = !t->m_dirty.empty() || !t->OverlapsValid(bp, bw, psm, req_rect);

				if (bp == t->m_TEX0.TBP0 && t_maybe_dirty && GSUtil::GetChannelMask(psm) == GSUtil::GetChannelMask(t->m_TEX0.PSM) && GSRendererHW::GetInstance()->m_draw_transfers.size() > 0)
				{
					bool can_use = true;

					if (!possible_shuffle && !(GSLocalMemory::m_psm[TEX0.PSM].bpp == 16 && GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp == 32) && !width_match && t_maybe_dirty && !t->m_dirty.GetTotalRect(t->m_TEX0, t->m_unscaled_size).eq(t->m_valid))
					{
						std::vector<GSState::GSUploadQueue>::reverse_iterator iter;

						const int start_draw = GSRendererHW::GetInstance()->m_draw_transfers.back().draw;

						for (iter = GSRendererHW::GetInstance()->m_draw_transfers.rbegin(); iter != GSRendererHW::GetInstance()->m_draw_transfers.rend();)
						{
							if (TEX0.TBP0 == iter->blit.DBP && GSUtil::HasCompatibleBits(iter->blit.DPSM, TEX0.PSM) && req_rect.rintersect(iter->rect).eq(req_rect))
							{
								can_use = false;
								break;
							}

							// Give up after checking recent draws
							if (start_draw - iter->draw > 0)
								break;

							++iter;
						}
					}

					if (!can_use)
					{
						InvalidateSourcesFromTarget(t);
						i = list.erase(i);
						delete t;
						continue;
					}
				}

				// Typical bug (MGS3 blue cloud):
				// 1/ RT used as 32 bits => alpha channel written
				// 2/ RT used as 24 bits => no update of alpha channel
				// 3/ Lookup of texture that used alpha channel as index, HasSharedBits will return false
				//    because of the previous draw call format
				//
				// Solution: consider the RT as 32 bits if the alpha was used in the past
				// We can render to the target as C32, but mask alpha, in which case, pretend like it doesn't have any.
				const u32 t_psm = t->HasValidAlpha() ? t->m_TEX0.PSM & ~0x1 : ((t->m_TEX0.PSM == PSMCT32) ? PSMCT24 : t->m_TEX0.PSM);
				bool rect_clean = GSUtil::HasSameSwizzleBits(psm, t_psm) || (t_psm == PSMCT32 && GSLocalMemory::m_psm[psm].bpp == 16 && possible_shuffle);
				const bool tex_overlaps = bp >= t->m_TEX0.TBP0 && bp < t->UnwrappedEndBlock();
				const bool real_fmt_match = (GSLocalMemory::m_psm[psm].trbpp == 16) == (t->m_32_bits_fmt == false);
				if (rect_clean && tex_overlaps && !t->m_dirty.empty() && width_match)
				{
					GSVector4i new_rect = req_rect;

					if (linear)
					{
						new_rect.z -= 1;
						new_rect.w -= 1;
					}

					bool partial = false;
					// If it's compatible and page aligned, then handle it this way.
					// It's quicker, and Surface Offsets can get it wrong.
					// Example doing PSMT8H to C32, BP 0x1c80, TBP 0x1d80, incoming rect 0,128 -> 128,256
					// Surface offsets translates it to 0, 128 -> 128, 128, not 0, 0 -> 128, 128.
					if (bp > t->m_TEX0.TBP0)
					{
						const GSVector2i page_size = GSLocalMemory::m_psm[t->m_TEX0.PSM].pgs;
						const bool can_translate = CanTranslate(bp, bw, psm, new_rect, t->m_TEX0.TBP0, t->m_TEX0.PSM, t->m_TEX0.TBW);
						const bool swizzle_match = GSLocalMemory::m_psm[psm].depth == GSLocalMemory::m_psm[t->m_TEX0.PSM].depth;

						if (can_translate)
						{
							if (swizzle_match)
							{
								new_rect = TranslateAlignedRectByPage(t, bp, psm, bw, new_rect);
							}
							else
							{
								// If it's not page aligned, grab the whole pages it covers, to be safe.
								if (GSLocalMemory::m_psm[psm].bpp != GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp)
								{
									const GSVector2i dst_page_size = GSLocalMemory::m_psm[psm].pgs;
									new_rect = GSVector4i(new_rect.x / page_size.x, new_rect.y / page_size.y, (new_rect.z + (page_size.x - 1)) / page_size.x, (new_rect.w + (page_size.y - 1)) / page_size.y);
									new_rect = GSVector4i(new_rect.x * dst_page_size.x, new_rect.y * dst_page_size.y, new_rect.z * dst_page_size.x, new_rect.w * dst_page_size.y);
								}
								else
								{
									new_rect.x &= ~(page_size.x - 1);
									new_rect.y &= ~(page_size.y - 1);
									new_rect.z = (new_rect.z + (page_size.x - 1)) & ~(page_size.x - 1);
									new_rect.w = (new_rect.w + (page_size.y - 1)) & ~(page_size.y - 1);
								}
								new_rect = TranslateAlignedRectByPage(t, bp & ~((1 << 5) - 1), psm, bw, new_rect);
							}

							rect_clean = !new_rect.eq(GSVector4i::zero());
						}
						else
						{
							SurfaceOffsetKey sok;
							sok.elems[0].bp = bp;
							sok.elems[0].bw = bw;
							sok.elems[0].psm = psm;
							sok.elems[0].rect = new_rect;
							sok.elems[1].bp = t->m_TEX0.TBP0;
							sok.elems[1].bw = t->m_TEX0.TBW;
							sok.elems[1].psm = t->m_TEX0.PSM;
							sok.elems[1].rect = t->m_valid;

							const SurfaceOffset so = ComputeSurfaceOffset(sok);
							if (so.is_valid)
							{
								new_rect = so.b2a_offset;
							}
						}
					}

					if (rect_clean)
					{
						bool can_use = true;
						for (auto& dirty : t->m_dirty)
						{
							const GSVector4i dirty_rect = dirty.GetDirtyRect(t->m_TEX0, t->m_TEX0.PSM != dirty.psm);
							if (!dirty_rect.rintersect(new_rect).rempty())
							{
								rect_clean = false;

								if (!dirty_rect.rintersect(t->m_valid).eq(t->m_valid) || GSUtil::GetChannelMask(t->m_TEX0.PSM) != t->m_dirty.GetDirtyChannels())
									partial |= !new_rect.rintersect(dirty_rect).eq(new_rect) || dirty_rect.eq(new_rect);
								else // Nothing is valid anymore, kill it.
								{
									can_use = false;
								}
								break;
							}
						}

						if (!can_use)
						{
							InvalidateSourcesFromTarget(t);
							i = list.erase(i);
							delete t;
							continue;
						}
					}

					const u32 channel_mask = GSUtil::GetChannelMask(psm);
					const u32 channels = t->m_dirty.GetDirtyChannels() & channel_mask;
					const bool dirty_overlap = !t->m_dirty.GetTotalRect(t->m_TEX0, t->m_unscaled_size).rintersect(new_rect).rempty();
					// If the source is reading the rt, make sure it's big enough.
					if (!possible_shuffle && t && GSUtil::HasCompatibleBits(psm, t->m_TEX0.PSM) && real_fmt_match)
					{
						// Be careful if a new texture has been uploaded that expands the current one (Valkyrie Profile 2 does this)
						GSVector4i dirty_rect = (!t->m_dirty.empty() && bw == t->m_TEX0.TBW) ? t->m_dirty.GetTotalRect(t->m_TEX0, GSVector2i(new_rect.z, new_rect.w)) : GSVector4i(GSVector4(t->m_valid) * GSVector4(2));
						// Try to clamp the size of the target when using repeat, we don't want it getting too huge.
						GSVector4i resize_rect = new_rect;
						if (CLAMP.WMS == 0 || CLAMP.WMS == 3)
							resize_rect.z = std::min(resize_rect.z, static_cast<int>(t->m_TEX0.TBW) * 64);
						if ((CLAMP.WMT == 0 || CLAMP.WMT == 3) && resize_rect.w > (t->m_valid.w * 2))
							resize_rect.w = std::min(resize_rect.w, std::max(t->m_valid.w * 2, dirty_rect.w));

						if (t->Overlaps(bp, bw, psm, new_rect))
							ResizeTarget(t, resize_rect, bp, psm, bw);
					}
					// If not all channels are clean/dirty or only part of the rect is dirty, we need to update the target.
					if (dirty_overlap && ((channels & channel_mask) != channel_mask || partial))
					{
						if (!t->Update())
							return nullptr;
						rect_clean = true;
					}

					if (linear)
					{
						new_rect.z += 1;
						new_rect.w += 1;
					}
				}
				else
				{
					rect_clean = t->m_dirty.empty();
					if (!possible_shuffle && frame.Block() != t->m_TEX0.TBP0 && rect_clean && bp == t->m_TEX0.TBP0 && t && GSUtil::HasCompatibleBits(psm, t->m_TEX0.PSM) && width_match && real_fmt_match)
					{
						if (!tex_merge_rt && t->Overlaps(bp, bw, psm, req_rect))
						{
							// Resize but be careful of +bilinear in req_rect, as it can screw valid areas.
							if (psm_s.bpp == GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp && !block_boundary_rect.rintersect(t->m_valid).eq(block_boundary_rect))
							{
								RGBAMask rgba_mask;
								rgba_mask.c.a = req_alpha;
								rgba_mask.c.r = rgba_mask.c.g = rgba_mask.c.b = req_color;
								if (block_boundary_rect.z > t->m_valid.z)
									MarkTargetDirty(t, GSVector4i(t->m_valid.z, t->m_valid.y, block_boundary_rect.z, std::max(block_boundary_rect.w, t->m_valid.w)), t->m_TEX0.PSM, t->m_TEX0.TBW, rgba_mask);
								if (block_boundary_rect.w > t->m_valid.w)
									MarkTargetDirty(t, GSVector4i(t->m_valid.x, t->m_valid.w, std::max(block_boundary_rect.z, t->m_valid.z), block_boundary_rect.w), t->m_TEX0.PSM, t->m_TEX0.TBW, rgba_mask);
							}

							// Try to clamp the size of the target when using repeat, we don't want it getting too huge.
							GSVector4i resize_rect = req_rect;
							if (CLAMP.WMS == 0 || CLAMP.WMS == 3)
								resize_rect.z = std::min(resize_rect.z, static_cast<int>(t->m_TEX0.TBW) * 64);
							if ((CLAMP.WMT == 0 || CLAMP.WMT == 3) && resize_rect.w > (t->m_valid.w * 2))
								resize_rect.w = std::min(resize_rect.w, t->m_valid.w * 2);

							// Resize including the extra pixel for bilinear.
							ResizeTarget(t, resize_rect, bp, psm, bw);
						}
					}
				}

				if (t->m_TEX0.TBP0 != frame.Block() && !possible_shuffle && bp > t->m_TEX0.TBP0 && t->Overlaps(bp, bw, psm, req_rect) && GSUtil::GetChannelMask(psm) == GSUtil::GetChannelMask(t->m_TEX0.PSM) && !width_match)
				{
					GSVector4i new_rect = req_rect;

					if (linear)
					{
						new_rect.z -= 1;
						new_rect.w -= 1;
					}

					const GSLocalMemory::psm_t* src_info = &GSLocalMemory::m_psm[psm];
					const int block_offset = static_cast<int>(bp) - static_cast<int>(t->m_TEX0.TBP0);
					const int page_offset = (block_offset) >> 5;
					const int start_page = page_offset + (new_rect.x / src_info->pgs.x) + ((new_rect.y / src_info->pgs.y) * std::max(static_cast<int>(bw), 1));
					const int src_page_width = std::max(static_cast<int>((bw * 64) / src_info->pgs.x), 1);
					const int dst_page_width = std::max(static_cast<int>((t->m_TEX0.TBW * 64) / GSLocalMemory::m_psm[t->m_TEX0.PSM].pgs.x), 1);
					if (((start_page % dst_page_width) + src_page_width) > dst_page_width)
					{
						const u32 read_start = GSLocalMemory::GetStartBlockAddress(bp, bw, psm, new_rect);
						const u32 read_end = GSLocalMemory::GetEndBlockAddress(bp, bw, psm, new_rect);

						if (read_start > t->m_TEX0.TBP0 && read_end < t->EndBlock())
						{
							// Probably a bad overlapping target.
							InvalidateSourcesFromTarget(t);
							i = list.erase(i);
							delete t;
							continue;
						}
					}
				}

				bool overlapping_dirty = true;

				if (!rect_clean)
				{
					const u32 read_start = GSLocalMemory::GetStartBlockAddress(bp, bw, psm, block_boundary_rect);
					const u32 read_end = GSLocalMemory::GetUnwrappedEndBlockAddress(bp, bw, psm, block_boundary_rect);
					const GSVector4i dirty_rect = t->m_dirty.GetTotalRect(t->m_TEX0, t->m_unscaled_size);
					const u32 dirty_start = GSLocalMemory::GetStartBlockAddress(t->m_TEX0.TBP0, t->m_TEX0.TBW, t->m_TEX0.PSM, dirty_rect);
					const u32 dirty_end = GSLocalMemory::GetUnwrappedEndBlockAddress(t->m_TEX0.TBP0, t->m_TEX0.TBW, t->m_TEX0.PSM, dirty_rect);

					overlapping_dirty = read_start <= dirty_end && read_end >= dirty_start;

					if (overlapping_dirty && (psm == PSMT8 || psm == PSMT4))
						continue;
				}

				const bool t_clean = ((t->m_dirty.GetDirtyChannels() & GSUtil::GetChannelMask(psm)) == 0) || rect_clean;
				const u32 color_psm = ((psm & 0x30) == 0x30) ? (psm & ~0x30) : psm;
				const u32 tex_color_psm = ((t->m_TEX0.PSM & 0x30) == 0x30) ? (t->m_TEX0.PSM & ~0x30) : t->m_TEX0.PSM;
				const bool can_convert = (GSUtil::HasCompatibleBits(psm, t_psm) && ((bw == t->m_TEX0.TBW) || (bw <= 1 && req_rect.w < GSLocalMemory::m_psm[psm].pgs.y))) ||
				                         (possible_shuffle && ((bw == t->m_TEX0.TBW) || (bw == (t->m_TEX0.TBW * 2) || bw <= 2)) && GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp == 32);

				if (t->m_was_dst_matched)
				{
					// If we don't need alpha, or the alpha is valid
					const bool indexed_format = psm_s.trbpp < 16;
					const bool alpha_ok = (!indexed_format && (!req_alpha || req_alpha == (t->m_valid_alpha_low || t->m_valid_alpha_high))) || (indexed_format && (t->m_valid_alpha_low || t->m_valid_alpha_high));
					if (((!indexed_format && req_color) || (psm == PSMT8 || psm == PSMT4)) && alpha_ok && !t->m_valid_rgb)
					{
						GL_CACHE("TC: Attempt to repopulate RGB for target [%x] on source lookup", t->m_TEX0.TBP0);
						for (Target* dst_match : m_dst[DepthStencil])
						{
							// Be careful of dirty overlap on the targets, we don't really want dirty data.
							if (dst_match->m_TEX0.TBP0 != t->m_TEX0.TBP0 || !dst_match->m_valid_rgb || (!dst_match->m_dirty.empty() && !dst_match->m_dirty.GetTotalRect(dst_match->m_TEX0, dst_match->m_unscaled_size).rintersect(block_boundary_rect).rempty()))
								continue;

							if (!CopyRGBFromDepthToColor(t, dst_match))
								return nullptr;
							t->SetTEX0(dst_match->m_TEX0);
							break;
						}
					}
				}

				// Match if we haven't already got a tex in rt
				if (((!t_clean && can_convert) || t_clean || !overlapping_dirty) && GSUtil::HasSharedBits(bp, psm, t->m_TEX0.TBP0, t_psm))
				{
					bool match = true;
					if (found_t && (bw != t->m_TEX0.TBW || t->m_TEX0.PSM != psm))
						match = false;

					// Situations where font has been uploaded to the alpha channel and they use a different buffer width, this can't currently be translated correctly.
					const GSLocalMemory::psm_t req_psm = GSLocalMemory::m_psm[psm];
					if (!possible_shuffle && req_psm.trbpp <= 8 && req_psm.bpp == 32 && t->m_TEX0.TBW != bw && static_cast<int>(bw * 64) != t->m_valid.z && r.w > req_psm.pgs.y)
						match = false;

					// Different swizzle, different width, and dirty, so probably not what we want.
					//	DevCon.Warning("Expected %x Got %x shuffle %d draw %d", psm, t_psm, possible_shuffle, GSRendererHW::GetInstance()->s_n);
					if (match)
					{
						// It is a complex to convert the code in shader. As a reference, let's do it on the CPU,
						// it will be slow but can work even with upscaling, also fine tune it so it's not enabled when not needed.
						if (psm == PSMT4 || (psm == PSMT8H && GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp == 16))
						{
							// Enable readbacks on PSMT4 as we don't have a dedicated shader (Beyond Good and Evil and Stuntman).
							// Enable readbacks on PSMT8H 16bit as we don't have a dedicated shader (History Channel - Battle for the Pacific, Sea World - Shamu's Big Adventure). 
							// Note: Stuntman no longer hits the PSMT4 code path.
							// Note2: Harry Potter is now properly handled with shader conversion and no need to enable frame buffer conversion.
							if (!t->m_drawn_since_read.rempty())
							{
								if (!t->UnscaleRTAlpha())
									return nullptr;

								// The CPU conversion below consumes local memory immediately, so
								// this one cannot be deferred to a later frame.
								Read(t, t->m_drawn_since_read, true);

								t->m_drawn_since_read = GSVector4i::zero();
							}
						}
						else
						{
							const bool outside_target = !t->OverlapsValid(bp, bw, psm, r);

							if (!possible_shuffle && outside_target)
							{
								// Hit a target but source required area outside the target's valid area.
								target_bp_hit_outside_valid_area = true;
								GL_CACHE(
									"TC: LookupSource: Target BP match but outside valid area;"
									" Source=(BP=%04x, BW=%d, PSM=%s, req=(%x,%x - %x,%x));"
									" Target=(BP=%04x, BW=%d, PSM=%s, valid_area=(%x,%x - %x,%x))",
									bp, bw, GSUtil::GetPSMName(psm), r.x, r.y, r.z, r.w,
									t->m_TEX0.TBP0, t->m_TEX0.TBW, GSUtil::GetPSMName(t->m_TEX0.PSM),
									t->m_valid.x, t->m_valid.y, t->m_valid.z, t->m_valid.w);
								continue;
							}
							else
							{
								if (!t->HasValidBitsForFormat(psm, req_color, req_alpha, t->m_TEX0.TBW == TEX0.TBW) && !(possible_shuffle && GSLocalMemory::m_psm[psm].bpp == 16 && GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp == 32))
									continue;

								dst = t;

								found_t = true;
								x_offset = 0;
								y_offset = 0;

								if (GSConfig.UserHacks_TextureInsideRt >= GSTextureInRtMode::MergeTargets && GSLocalMemory::GetUnwrappedEndBlockAddress(bp, bw, psm, req_rect) > dst->EndBlock())
									continue;
								else
								{
									tex_merge_rt = false;
									break;
								}
							}
						}
					}
				}
				// Make sure the texture actually is INSIDE the RT, it's possibly not valid if it isn't.
				// Also check BP >= TBP, create source isn't equpped to expand it backwards and all data comes from the target. (GH3)
				else if (GSConfig.UserHacks_TextureInsideRt >= GSTextureInRtMode::InsideTargets &&
				         (GSLocalMemory::m_psm[color_psm].bpp >= 16 || (/*possible_shuffle &&*/ GSLocalMemory::m_psm[color_psm].bpp == 8 && GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp >= 16)) && // Channel shuffles or non indexed lookups.
				         t->m_age <= 1 && (!found_t || t->m_last_draw > dst->m_last_draw) /*&& CanTranslate(bp, bw, psm, block_boundary_rect, t->m_TEX0.TBP0, t->m_TEX0.PSM, t->m_TEX0.TBW)*/)
				{
					const u32 end_block = GSLocalMemory::GetEndBlockAddress(bp, TEX0.TBW, TEX0.PSM, r);
					const u32 adj_bp = (end_block < t->m_TEX0.TBP0 && t->UnwrappedEndBlock() > GS_MAX_BLOCKS) ? (bp + GS_MAX_BLOCKS) : bp;
					u32 rt_tbw = std::max(1U, t->m_TEX0.TBW);
					u32 horz_page_offset = ((adj_bp - t->m_TEX0.TBP0) >> 5) % rt_tbw;

					if (GSLocalMemory::m_psm[psm].bpp == GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp && bw != rt_tbw && block_boundary_rect.height() > GSLocalMemory::m_psm[psm].pgs.y)
						continue;

					// Reading 16bit as 32bit, or vice versa (when there isn't a shuffle) isn't really possible and no conversion is done.
					if (!possible_shuffle && std::abs(GSLocalMemory::m_psm[psm].bpp - GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp) == 16)
						continue;

					if (GSLocalMemory::m_psm[color_psm].bpp == 16 && GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp == 32 && bw != 1 && 
					    ((t->m_TEX0.TBW < (horz_page_offset + ((block_boundary_rect.z + GSLocalMemory::m_psm[psm].pgs.x - 1) / GSLocalMemory::m_psm[psm].pgs.x)) ||
					      (t->m_TEX0.TBW != bw && block_boundary_rect.w > GSLocalMemory::m_psm[psm].pgs.y))))
					{
						DbgCon.Warning("BP %x - 16bit bad match for target bp %x bw %d src %d format %d", adj_bp, t->m_TEX0.TBP0, t->m_TEX0.TBW, bw, t->m_TEX0.PSM);
						continue;
					}
					// Keep note that 2 bw is basically 1 normal page, as bw is in 64 pixels, and 8bit pages are 128 pixels wide, aka 2 bw.
					// Also check for 4HH/HL and 8H which use the alpha channel, if the page order is wrong this can cause problems as well (Jak X font).
					else if (!possible_shuffle && GSLocalMemory::m_psm[psm].trbpp <= 8 &&
					         (GSUtil::GetChannelMask(t->m_TEX0.PSM) != 0xF ||
					          ((GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp != 16 || GSLocalMemory::m_psm[psm].bpp < 16) &&
					           (!(block_boundary_rect.w <= GSLocalMemory::m_psm[psm].pgs.y &&
					              ((GSLocalMemory::m_psm[psm].bpp == 32) ? bw : ((bw + 1) / 2)) <= t->m_TEX0.TBW) &&
					            !(((GSLocalMemory::m_psm[psm].bpp == 32) ? bw : ((bw + 1) / 2)) == rt_tbw)))))
					{
						DbgCon.Warning("BP %x - 8bit bad match for target bp %x bw %d src %d format %d", adj_bp, t->m_TEX0.TBP0, t->m_TEX0.TBW, bw, t->m_TEX0.PSM);
						continue;
					}
					else if (!possible_shuffle && GSLocalMemory::m_psm[psm].bpp <= 8 && TEX0.TBW == 1)
					{
						DbgCon.Warning("Too small for relocation, skipping");
						continue;
					}

					// PSM equality needed because CreateSource does not handle PSM conversion.
					// Only inclusive hit to limit false hits.
					GSVector4i rect = block_boundary_rect;
					u32 src_bw = bw;
					u32 src_psm = psm;

					// If the input is C16 and it's actually a shuffle of 32bits we need to correct the size.
					if ((tex_color_psm & 0xF) <= PSMCT24 && (psm & 0x7) == PSMCT16)
					{
						if (possible_shuffle)
						{
							src_psm = t->m_TEX0.PSM;
							// If it's taking double width for the shuffle, half that.
							if (src_bw == (rt_tbw * 2))
							{
								src_bw = rt_tbw;

								rect.x /= 2;
								rect.z /= 2;
							}
							else
							{
								rect.y /= 2;
								rect.w /= 2;
							}
						}
						else // Formats are not compatible for normal draws, only shuffles.
							continue;
					}
					if (adj_bp > t->m_TEX0.TBP0)
					{
						if (!region.HasEither() && GSLocalMemory::m_psm[psm].bpp == 32 && (t->m_TEX0.TBW - (((adj_bp - t->m_TEX0.TBP0) >> 5) % rt_tbw)) < static_cast<u32>((block_boundary_rect.width() + 63) / 64))
						{
							DbgCon.Warning("Bad alignmenet");
							continue;
						}

						// Make sure it's inside if not a shuffle, sometimes valid areas can get messy, like TOCA Race Driver 2 where it goes over to 480, but it's rounded up to 512 in the shuffle.
						if (!possible_shuffle && !t->Inside(adj_bp, bw, psm, block_boundary_rect))
							continue;

						GSVector4i new_rect = (GSLocalMemory::m_psm[color_psm].bpp != GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp && (psm & 0x7) != PSMCT16) ? block_boundary_rect : rect;

						// If the sizing is completely wrong on the frame vs the source when reading from alpha then it's likely the target has 2 different sizes for rgb and alpha.
						// This is just changing the target width for the rect translation, it has no bearing on the actual source read or the target itself.
						// Hitman Blood Money is an example of this in the theatre.
						rt_tbw = (possible_shuffle || bw == 1 || GSUtil::GetChannelMask(psm) != 0x8 || frame.FBW <= bw || frame.FBW == t->m_TEX0.TBW || bw == t->m_TEX0.TBW) ? t->m_TEX0.TBW : frame.FBW;

						const bool can_translate = CanTranslate(adj_bp, bw, src_psm, new_rect, t->m_TEX0.TBP0, t->m_TEX0.PSM, rt_tbw);
						if (can_translate)
						{
							const bool swizzle_match = GSLocalMemory::m_psm[src_psm].depth == GSLocalMemory::m_psm[t->m_TEX0.PSM].depth;
							const GSVector2i& page_size = GSLocalMemory::m_psm[t->m_TEX0.PSM].pgs;
							const GSVector4i page_mask(GSVector4i((page_size.x - 1), (page_size.y - 1)).xyxy());
							rect = new_rect & ~page_mask;

							if (swizzle_match)
							{
								rect = TranslateAlignedRectByPage(t->m_TEX0.TBP0, t->EndBlock(), rt_tbw, t->m_TEX0.PSM, t->m_valid, adj_bp, src_psm, bw, new_rect);
								rect.x -= new_rect.x;
								rect.y -= new_rect.y;
							}
							else
							{
								// If it's not page aligned, grab the whole pages it covers, to be safe.
								if (GSLocalMemory::m_psm[psm].bpp != GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp)
								{
									const GSVector2i& dst_page_size = GSLocalMemory::m_psm[t->m_TEX0.PSM].pgs;
									new_rect = GSVector4i(new_rect.x / page_size.x, new_rect.y / page_size.y, (new_rect.z + (page_size.x - 1)) / page_size.x, (new_rect.w + (page_size.y - 1)) / page_size.y);
									new_rect = GSVector4i(new_rect.x * dst_page_size.x, new_rect.y * dst_page_size.y, new_rect.z * dst_page_size.x, new_rect.w * dst_page_size.y);
								}
								else
								{
									new_rect.x &= ~(page_size.x - 1);
									new_rect.y &= ~(page_size.y - 1);
									new_rect.z = (new_rect.z + (page_size.x - 1)) & ~(page_size.x - 1);
									new_rect.w = (new_rect.w + (page_size.y - 1)) & ~(page_size.y - 1);
								}
								rect = TranslateAlignedRectByPage(t, adj_bp & ~((1 << 5) - 1), src_psm, bw, new_rect);
								rect.x -= new_rect.x & ~(page_size.x - 1);
								rect.y -= new_rect.y & ~(page_size.y - 1);
							}

							//rect = rect.rintersect(t->m_valid);

							if (rect.rintersect(t->m_valid - GSVector4i(0, 1).xyxy()).rempty())
								continue;

							if (!t->m_dirty.empty())
							{
								const GSVector4i dirty_rect = t->m_dirty.GetTotalRect(t->m_TEX0, GSVector2i(rect.z, rect.w)).rintersect(rect);
								if (dirty_rect.eq(rect))
									continue;
							}

							if (!t->HasValidBitsForFormat(psm, req_color, req_alpha, rt_tbw == TEX0.TBW) && !(possible_shuffle && GSLocalMemory::m_psm[psm].bpp == 16 && GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp == 32))
								continue;

							x_offset = rect.x;
							y_offset = rect.y;
							dst = t;
							tex_merge_rt = false;
							found_t = true;
							if (dst->m_TEX0.TBP0 == frame.Block() && possible_shuffle)
								break;
							else
								continue;
						}
						else
						{
							SurfaceOffset so = ComputeSurfaceOffset(adj_bp, bw, src_psm, new_rect, t);
							if (!so.is_valid && t->Wraps())
							{
								// Improves Beyond Good & Evil shadow.
								const u32 bp_unwrap = bp + GSTextureCache::MAX_BP + 0x1;
								so = ComputeSurfaceOffset(bp_unwrap, bw, src_psm, new_rect, t);
							}
							if (so.is_valid)
							{
								if (!t->HasValidBitsForFormat(psm, req_color, req_alpha, rt_tbw == TEX0.TBW) && !(possible_shuffle && GSLocalMemory::m_psm[psm].bpp == 16 && GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp == 32))
									continue;

								dst = t;
								// Offset from Target to Source in Target coords.
								x_offset = so.b2a_offset.x;
								y_offset = so.b2a_offset.y;
								tex_merge_rt = false;
								found_t = true;
								// Keep looking, just in case there is an exact match (Situation: Target frame drawn inside target frame, current makes a separate texture)
								if (dst->m_TEX0.TBP0 == frame.Block() && possible_shuffle)
									break;
								else
									continue;
							}
						}
					}
					else
					{

						GSVector4i inside_block_boundary_rect = r;
						inside_block_boundary_rect.x = (inside_block_boundary_rect.x + (psm_s.bs.x - 1)) & ~(psm_s.bs.x - 1);
						inside_block_boundary_rect.y = (inside_block_boundary_rect.y + (psm_s.bs.y - 1)) & ~(psm_s.bs.y - 1);
						// Round up to the nearst block boundary for lookup to avoid problems due to bilinear and inclusive rects.
						inside_block_boundary_rect.z = inside_block_boundary_rect.z & ~(psm_s.bs.x - 1);
						inside_block_boundary_rect.w = inside_block_boundary_rect.w & ~(psm_s.bs.y - 1);
						// Some games, such as Tomb Raider: Underworld, and Destroy All Humans shift the texture pointer
						// back behind the framebuffer, but then offset their texture coordinates to compensate. Why they
						// do this, I have no idea... but it's usually only a page wide/high of an offset. Thankfully,
						// they also seem to set region clamp with the offset as well, so we can use that to find the target
						// that they're expecting to read from. Example from Tomb Raider: TBP0 0xee0 with a TBW of 8, MINU/V
						// of 64,32, which means 9 pages down, or 0x1000, which lines up with the main framebuffer. Originally
						// I had a check on the end block too, but since the game's a bit rude, it channel shuffles into new
						// targets that it never regularly draws to, which means the end block for them won't be correct.
						// Omitting that check here seemed less risky than blowing CS targets out...
						const GSVector2i& page_size = GSLocalMemory::m_psm[src_psm].pgs;
						const GSOffset offset(GSLocalMemory::m_psm[src_psm].info, bp, bw, psm);
						const u32 offset_bp = offset.bn(region.GetMinX(), region.GetMinY());
						if (bp < t->m_TEX0.TBP0 && region.HasX() && region.HasY() &&
						    (region.GetMinX() & (page_size.x - 1)) == 0 && (region.GetMinY() & (page_size.y - 1)) == 0 &&
						    (offset.bn(region.GetMinX(), region.GetMinY()) == t->m_TEX0.TBP0 ||
						     ((offset_bp >= t->m_TEX0.TBP0) && ((((offset_bp - t->m_TEX0.TBP0) >> 5) % bw) + (rect.width() / page_size.x)) <= bw)))
						{
							GL_CACHE("TC: Target 0x%x detected in front of TBP 0x%x with %d,%d offset (%d pages)",
								t->m_TEX0.TBP0, TEX0.TBP0, region.GetMinX(), region.GetMinY(),
								(region.GetMinY() / page_size.y) * TEX0.TBW + (region.GetMinX() / page_size.x));

							if (!t->HasValidBitsForFormat(psm, req_color, req_alpha, t->m_TEX0.TBW == TEX0.TBW) && !(possible_shuffle && GSLocalMemory::m_psm[psm].bpp == 16 && GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp == 32))
								continue;

							x_offset = ((((offset_bp - t->m_TEX0.TBP0) >> 5) % bw) * page_size.x) - region.GetMinX();
							y_offset = ((((offset_bp - t->m_TEX0.TBP0) >> 5) / bw) * page_size.y) - region.GetMinY();
							dst = t;
							tex_merge_rt = false;
							found_t = true;

							// Catwoman offsets the RT as well as the texture.
							if (GSRendererHW::GetInstance()->GetCachedCtx()->FRAME.Block() == TEX0.TBP0)
							{
								// Should be page aligned.
								pxAssert(((t->m_TEX0.TBP0 - TEX0.TBP0) % 32) == 0);
								const s32 page_offset = (t->m_TEX0.TBP0 - TEX0.TBP0) >> 5;
								GL_CACHE("TC: RT also in front of TBP, offsetting draw by %d pages and [%d,%d].", page_offset, x_offset, y_offset);
								GSRendererHW::GetInstance()->OffsetDraw(page_offset, page_offset, x_offset, y_offset);
								break;
							}

							if (dst->m_TEX0.TBP0 == frame.Block() && possible_shuffle)
								break;
							else
								continue;
						}

						// Strictly speaking this path is no longer needed, but I'm leaving it here for now because Guitar
						// Hero III needs it to merge crowd textures.
						else if (GSConfig.UserHacks_TextureInsideRt >= GSTextureInRtMode::MergeTargets && !tex_merge_rt)
						{
							dst = t;
							x_offset = 0;
							y_offset = 0;
							tex_merge_rt = true;

							// Prefer a target inside over a target outside.
							found_t = false;
							if (dst->m_TEX0.TBP0 == frame.Block() && possible_shuffle)
								break;
							else
								continue;
						}
						// Else read it back, might be our only choice. Ridge Racer writes to the right side of 0x1a40 for headlights, then tries to access it with the base of 0x9a0
						// naturally, it misses here. But let's make sure the formats match well enough. coordinates could be too low by half a pixel when on the edge of the screen, so need a conservitive rect.
						else if (bw == t->m_TEX0.TBW && GSLocalMemory::m_psm[psm].bpp == GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp && t->Inside(bp, bw, psm, inside_block_boundary_rect))
						{
							if (!t->HasValidBitsForFormat(psm, req_color, req_alpha, true))
								continue;

							GIFRegCLAMP fake_CLAMP;
							fake_CLAMP.WMS = CLAMP_REGION_CLAMP;
							fake_CLAMP.WMT = CLAMP_REGION_CLAMP;
							fake_CLAMP.MINU = 0;
							fake_CLAMP.MINV = 0;
							fake_CLAMP.MAXV = std::min(static_cast<u32>(1u << TEX0.TH), 1022u);
							fake_CLAMP.MAXU = std::min(static_cast<u32>(1u << TEX0.TW), 1022u);
							region = SourceRegion::Create(TEX0, fake_CLAMP);

							const GSVector4i custom_offset_rect = TranslateAlignedRectByPage(t, bp, psm, bw, block_boundary_rect);
							x_offset = custom_offset_rect.x;
							y_offset = custom_offset_rect.y;
							dst = t;
							tex_merge_rt = false;
							found_t = true;
						}
					}
				}
			}
		}

		// Pure depth texture format will be fetched by LookupDepthSource.
		// However guess what, some games (GoW) read the depth as a standard
		// color format (instead of a depth format). All pixels are scrambled
		// (because color and depth don't have same location). They don't care
		// pixel will be several draw calls later.
		//
		// Sigh... They don't help us.

		if (!found_t && !dst && !GSConfig.UserHacks_DisableDepthSupport && !target_bp_hit_outside_valid_area)
		{
			// Let's try a trick to avoid to use wrongly a depth buffer
			// Unfortunately, I don't have any Arc the Lad testcase
			//
			// 1/ Check only current frame, I guess it is only used as a postprocessing effect
			if (is_color)
			{
				for (auto t : m_dst[DepthStencil])
				{
					if (t->m_age <= 1 && t->m_used && t->m_dirty.empty() && GSUtil::HasSharedBits(psm, t->m_TEX0.PSM) && t->Inside(bp, bw, psm, block_boundary_rect))
					{
						GL_INS("TC: Warning depth format read as color format. Pixels will be scrambled");
						// Let's fetch a depth format texture. Rational, it will avoid the texture allocation and the
						// rescaling of the current function.
						if (psm_s.bpp > 8)
						{
							GIFRegTEX0 depth_TEX0;
							depth_TEX0.U32[0] = TEX0.U32[0] | (0x30u << 20u);
							depth_TEX0.U32[1] = TEX0.U32[1];
							bool failed = false;
							src = LookupDepthSource(false, depth_TEX0, TEXA, CLAMP, block_boundary_rect, possible_shuffle, linear, frame, req_color, req_alpha, false, &failed);
							if (failed)
								return nullptr;

							if (src != nullptr)
							{

								if (TEX0.PSM == PSMT8H)
								{
									// Attach palette for GPU texture conversion
									AttachPaletteToSource(src, psm_s.pal, true, true);
								}

								return src;
							}
						}
						else
						{
							if (!possible_shuffle && TEX0.PSM == PSMT8 && (GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp != 32 || !(t->m_valid_alpha_high && t->m_valid_alpha_low && t->m_valid_rgb)))
							{
								continue;
							}
							else
							{
								bool failed = false;
								src = LookupDepthSource(false, TEX0, TEXA, CLAMP, block_boundary_rect, possible_shuffle, linear, frame, req_color, req_alpha, true, &failed);
								if (failed)
									return nullptr;

								if (src != nullptr)
								{
									if (TEX0.PSM == PSMT8H)
									{
										// Attach palette for GPU texture conversion
										AttachPaletteToSource(src, psm_s.pal, true, true);
									}

									return src;
								}
							}
						}
					}
				}
			}
		}

		if (tex_merge_rt)
			src = CreateMergedSource(TEX0, TEXA, region, dst->m_scale);
	}

	GSVector4i rect = r;

	if (!src)
	{
		// A Source has to be built: upload + swizzle. This is the expensive outcome.
		g_perfmon.Put(GSPerfMon::TCSourceMiss, 1);
		g_perfmon.Put(dst ? GSPerfMon::TCTargetHit : GSPerfMon::TCTargetMiss, 1);

#ifdef ENABLE_OGL_DEBUG
		if (dst)
		{
			GL_CACHE("TC: dst %s hit (OFF <%d,%d>): (0x%x, %s)",
				to_string(dst->m_type),
				x_offset,
				y_offset,
				TEX0.TBP0,
				GSUtil::GetPSMName(TEX0.PSM));
		}
		else
		{
			GL_CACHE("TC: src miss (0x%x, 0x%x, %s)", TEX0.TBP0, psm_s.pal > 0 ? TEX0.CBP : 0, GSUtil::GetPSMName(TEX0.PSM));
		}
#endif
		// This is for the condition where the target doesn't exist on a shuffle and it needs to load from memory.
		// The Godfather clears the depth buffer with a normal clear, so our depth target gets deleted, then because it finds no target
		// it assumes it really is 16bits, causing the texture to be full of garbage, and our shuffle handling becomes a mess.
		// In this case it's actually C24, but let's just assume it means C32, it shouldn't matter in this case.
		GIFRegTEX0 src_TEX0 = TEX0;
		if (possible_shuffle && !dst && psm_s.bpp == 16)
		{
			if (frame.FBW == src_TEX0.TBW && frame.FBW <= 14)
			{
				rect.y /= 2;
				rect.w /= 2;

				if (region.HasY())
				{
					const u32 min_y = region.GetMinY() / 2;
					const u32 max_y = region.GetMaxY() / 2;

					region.ClearY();
					region.SetY(min_y, max_y);
				}
			}
			else
			{
				rect.x /= 2;
				rect.z /= 2;

				if (region.HasX())
				{
					const u32 min_x = region.GetMinX() / 2;
					const u32 max_x = region.GetMaxX() / 2;

					region.ClearX();
					region.SetX(min_x, max_x);
				}
			}
			if (TEX0.TBP0 == frame.Block())
			{
				GIFRegTEX0 target_TEX0;
				target_TEX0.TBP0 = frame.Block();
				target_TEX0.PSM = PSMCT32;
				target_TEX0.TBW = frame.FBW;

				if (target_TEX0.TBW > 14)
					target_TEX0.TBW /= 2;

				dst = g_texture_cache->CreateTarget(target_TEX0, GSVector2i(rect.z, rect.w), GSVector2i(rect.z, rect.w), GSRendererHW::GetInstance()->GetUpscaleMultiplier(),
					GSLocalMemory::m_psm[TEX0.PSM].depth ? DepthStencil : RenderTarget, true, 0, false, true, possible_shuffle, rect, nullptr);
				if (!dst)
					return nullptr;
			}
			else
			{
				src_TEX0.PSM = PSMCT32;
			}
		}

		src = CreateSource(src_TEX0, TEXA, CLAMP, dst, x_offset, y_offset, lod, &rect, gpu_clut, region, target_bp_hit_outside_valid_area && TEX0.PSM != PSMT8);
		if (!src) [[unlikely]]
			return nullptr;
	}
	else
	{
		g_perfmon.Put(GSPerfMon::TCSourceHit, 1);

		GL_CACHE("TC: src hit: (0x%x, 0x%x, %s)",
			TEX0.TBP0, psm_s.pal > 0 ? TEX0.CBP : 0,
			GSUtil::GetPSMName(TEX0.PSM));

		// If it's an old source made from target make sure it isn't a palette,
		// alphas need to be used from the palette then.
		// If it's from a target, we need to make sure the alpha information is up to date,
		// especially in 16/24 bit formats where it can change draw to draw.
		// Guard against merged targets which don't actually link.
		if (!src->m_palette && src->m_target && src->m_from_target)
		{
			src->m_valid_alpha_minmax = true;
			if (src->m_target_direct)
				src->m_scale = src->m_from_target->GetScale();

			if ((src->m_TEX0.PSM & 0xf) == PSMCT24)
			{
				src->m_alpha_minmax.first = TEXA.AEM ? 0 : TEXA.TA0;
				src->m_alpha_minmax.second = TEXA.TA0;
			}
			else
			{
				src->m_alpha_minmax.first = src->m_from_target->m_alpha_min;
				src->m_alpha_minmax.second = src->m_from_target->m_alpha_max;

				if (!src->m_32_bits_fmt)
				{
					const bool using_both = (src->m_alpha_minmax.first ^ src->m_alpha_minmax.second) & 128;
					const bool using_ta1 = (src->m_alpha_minmax.second & 128);

					src->m_alpha_minmax.first = TEXA.AEM ? 0 : (using_both ? std::min(TEXA.TA1, TEXA.TA0) : (using_ta1 ? TEXA.TA1 : TEXA.TA0));
					src->m_alpha_minmax.second = (using_both ? std::max(TEXA.TA1, TEXA.TA0) : (using_ta1 ? TEXA.TA1 : TEXA.TA0));
				}
			}
		}

		if (src->m_from_target && src->m_target_direct)
		{
			GSVector4i req_rect = r;

			// The read area might be offset but the start of the texture is at the beginning of the space.
			req_rect.x = region.HasX() ? region.GetMinX() : 0;
			req_rect.y = region.HasY() ? region.GetMinY() : 0;

			const bool dirty_overlap = !src->m_from_target->m_dirty.GetTotalRect(src->m_from_target->m_TEX0, src->m_from_target->m_unscaled_size).rintersect(req_rect).rempty();

			if (dirty_overlap && !src->m_from_target->Update())
				return nullptr;

			// An upload can replace the target while this source is cached. Merge ownership
			// checks compare the texture pointers before the renderer refreshes them.
			if (src->m_shared_texture)
				src->m_texture = src->m_from_target->m_texture;

			if (src->m_region.HasEither())
			{
				if (src->m_from_target->m_TEX0.TBP0 == src->m_TEX0.TBP0)
				{
					src->m_region.bits = 0;
					src->m_region.SetX(0, region.HasX() ? region.GetMaxX() : (1 << TEX0.TW));
					src->m_region.SetY(0, region.HasY() ? region.GetMaxY() : (1 << TEX0.TH));
				}
				else if (src->m_TEX0.TBP0 > src->m_from_target->m_TEX0.TBP0)
				{
					GSVector4i dst_offset = TranslateAlignedRectByPage(src->m_from_target, src->m_TEX0.TBP0, src->m_TEX0.PSM, src->m_TEX0.TBW, GSVector4i(0, 0, 1, 1), false);
					src->m_region.bits = 0;
					src->m_region.SetX(dst_offset.x, dst_offset.x + (region.HasX() ? std::min(region.GetMaxX(), (1 << TEX0.TW)) : (1 << TEX0.TW)));
					src->m_region.SetY(dst_offset.y, dst_offset.y + (region.HasY() ? std::min(region.GetMaxY(), (1 << TEX0.TH)) : (1 << TEX0.TH)));
				}
			}
		}

		if (gpu_clut)
			AttachPaletteToSource(src, gpu_clut);
		else if (src->m_palette && (!src->m_palette_obj || !src->ClutMatch({clut, psm_s.pal})))
			AttachPaletteToSource(src, psm_s.pal, true, true);
	}

	src->Update(rect);
	return src;
}

namespace
{
	enum : u32
	{
		MEMO_LOD = 1,
		MEMO_ANY_RECT = 2, ///< the lookup reads neither the rectangle (no region test of it) nor any block (complete)
	};

	/// The TEX0 fields FindSourceInMap compares (TBP0, TBW, PSM, TW, TH), and for a paletted texture the palette's
	/// place (CBP, CPSM, CSM, CSA): a texture drawn with two palettes in turn keeps an entry for each.
	constexpr u64 MEMO_TEX0_BITS = 0x00000003FFFFFFFFULL;
	constexpr u64 MEMO_TEX0_PALETTE_BITS = 0x1FFFFFE000000000ULL;

	__fi bool RectInside(const GSVector4i& r, const GSVector4i& outer)
	{
		return r.x >= outer.x && r.y >= outer.y && r.z <= outer.z && r.w <= outer.w;
	}
} // namespace

bool GSTextureCache::SourceMemoHolds(SourceMemo& e, const GIFRegTEX0& TEX0, const GSVector4i& r, u32 pal, u32 serial)
{
	MemoStats& st = s_memo_stats;
	Source* const s = e.src;

	// The lookup's own effects on a source it finds: none for a source not made from a target whose palette is the
	// one attached and matches the palette loaded now (FindSourceInMap and the attach test both ask ClutMatch), and
	// none from Update() for a complete source or one already updated over a rectangle holding this one. Valid
	// blocks only clear with a move of the source's m_blocks_dropped, and a preloading source is complete once
	// preloaded. The source is still there while the version of the list it was found in stands.
	if (m_src.m_page_version[e.page] != e.page_version || s->m_blocks_dropped != e.blocks_dropped)
	{
		st.miss_page++;
		return false;
	}
	if (s->m_target || s->m_from_target || s->m_palette != e.palette || s->m_palette_obj.get() != e.palette_obj)
	{
		st.miss_source++;
		return false;
	}
	if (pal && e.clut_serial != serial)
	{
		// The palette was loaded again since: the answer stands if its contents are those of the source's palette.
		if (!s->ClutMatch({g_gs_renderer->m_mem.m_clut, static_cast<u16>(pal)}))
		{
			st.miss_palette++;
			return false;
		}
		if (!s_memo_check)
			e.clut_serial = serial;
	}
	const bool complete = s->m_from_hash_cache || (s->m_complete_layers & 1);
	if (!complete && s->CanPreload())
	{
		st.miss_source++;
		return false;
	}
	if (!(e.flags & MEMO_ANY_RECT) && !RectInside(r, e.r))
	{
		st.miss_rect++;
		return false;
	}

	// FindSourceInMap returns the first source in the page list whose texture fields match and which passes its
	// palette or TEXA test. Every source ahead of this one must fail one of those (any other test it might fail is
	// not tried here: such a source ends the answer), and the lookup moves the one it finds to the front.
	const FastList<Source*>& list = m_src.List(e.page);
	u32 steps = 0;
	for (auto i = list.begin(); i != list.end(); ++i)
	{
		Source* const t = *i;
		if (t == s)
		{
			if (!s_memo_check)
				m_src.MoveFront(e.page, i.Index());
			return true;
		}
		if (++steps == 8)
			break;
		if (((TEX0.U32[0] ^ t->m_TEX0.U32[0]) | ((TEX0.U32[1] ^ t->m_TEX0.U32[1]) & 3)) != 0)
			continue;
		if (t->m_target)
			break;
		if (pal ? (t->m_palette || t->ClutMatch({g_gs_renderer->m_mem.m_clut, static_cast<u16>(pal)})) :
		          (GSLocalMemory::m_psm[TEX0.PSM].fmt == 0 || t->m_TEXA.U64 == e.texa))
			break;
	}
	st.miss_list++;
	return false;
}

GSTextureCache::Source* GSTextureCache::LookupSourceForDraw(const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA, const GIFRegCLAMP& CLAMP,
	const GSVector4i& r, const GSVector2i* lod, bool possible_shuffle, bool linear, const GIFRegFRAME& frame, bool req_color, bool req_alpha)
{
	MemoStats& st = s_memo_stats;
	st.lookups++;

	// The key is what the lookup reads when it finds its source in the page lists: the TEX0 fields the lists are
	// searched by, TEXA, CLAMP (the region), the mipmap range and the palette's contents. The request flags,
	// possible_shuffle, the filter and FRAME are read only by the target search and by making a source, which a
	// remembered answer never stands for.
	const u32 pal = GSLocalMemory::m_psm[TEX0.PSM].pal;
	const GSClut& clut = g_gs_renderer->m_mem.m_clut;
	const u32 serial = pal ? clut.GetReadSerial() : 0;
	const GSVector2i lodv = lod ? *lod : GSVector2i(0, 0);
	const u32 flags = lod ? MEMO_LOD : 0;
	const u64 tex0 = TEX0.U64 & (MEMO_TEX0_BITS | (pal ? MEMO_TEX0_PALETTE_BITS : 0));
	// Two ways a set: the way whose key matches, else the one not used last is the one a miss records into.
	const u32 set = ((static_cast<u32>(tex0) ^ static_cast<u32>(tex0 >> 29) ^ CLAMP.U32[0] ^ CLAMP.U32[1]) * 0x9E3779B1u) >> 24;
	const auto key_matches = [&](const SourceMemo& m) {
		return m.tex0 == tex0 && m.texa == TEXA.U64 && m.clamp == CLAMP.U64 && (m.flags & MEMO_LOD) == flags && m.lod == lodv;
	};
	const u32 way = key_matches(m_source_memo[set * 2 + 1]) ? 1 : key_matches(m_source_memo[set * 2]) ? 0 : (m_source_memo_used[set] ^ 1);
	SourceMemo& e = m_source_memo[set * 2 + way];

	bool holds = false;
	if (!key_matches(e) || (pal && clut.GetGPUTexture()))
		st.miss_key++;
	else if (e.gen != s_generation)
		st.miss_gen++;
	else
		holds = SourceMemoHolds(e, TEX0, r, pal, serial);
	m_source_memo_used[set] = static_cast<u8>(way);

	if (holds)
	{
		st.hits++;
		if (!s_memo_check) [[likely]]
		{
			e.src->m_age = 0;
			g_perfmon.Put(GSPerfMon::TCSourceHit, 1);
			return e.src;
		}

		// Check mode: the full lookup runs, and whatever it changes the remembered answer would have left alone.
		Source* const s = e.src;
		const auto source_state = [](const Source* x) {
			u64 h = x->m_valid ? GSXXH3_64bits(x->m_valid.get(), GS_MAX_PAGES * sizeof(u32)) : 0;
			h ^= x->m_TEX0.U64 * 3 + x->m_region.bits * 5 + x->m_complete_layers * 7;
			h ^= reinterpret_cast<uptr>(x->m_palette) * 11 + reinterpret_cast<uptr>(x->m_palette_obj.get()) * 13;
			h ^= (static_cast<u64>(x->m_alpha_minmax.first) << 40) ^ (static_cast<u64>(x->m_alpha_minmax.second) << 48) ^
			     (static_cast<u64>(x->m_valid_alpha_minmax) << 56) ^ (static_cast<u64>(x->m_target) << 57) ^
			     (reinterpret_cast<uptr>(x->m_from_target) * 17);
			return h;
		};
		const u64 gen0 = SourceListsState();
		const u64 src0 = source_state(s);
		const u64 tgt0 = TargetListsState();
		const size_t held0 = m_held.size();
		Source* const got = LookupSource(true, TEX0, TEXA, CLAMP, r, lod, possible_shuffle, linear, frame, req_color, req_alpha);
		st.checked++;
		if (got != s)
		{
			st.pointer_diffs++;
			return got;
		}
		st.moved_gen += SourceListsState() != gen0;
		st.moved_source += source_state(s) != src0 || m_src.List(e.page).empty() || *m_src.List(e.page).begin() != s;
		st.moved_targets += TargetListsState() != tgt0;
		st.moved_held += m_held.size() != held0;
		return got;
	}

	Source* const src = LookupSource(true, TEX0, TEXA, CLAMP, r, lod, possible_shuffle, linear, frame, req_color, req_alpha);

	// Remember it when the lookup found or made a source at the front of the list it searches first: the list of the
	// region's first page when the region starts on another page, else the base page's. A source found in the base
	// page's list after the region's had none, one from a target, or one with the GPU palette is looked up again.
	if (!src || src->m_target || src->m_from_target || (pal && (clut.GetGPUTexture() || !src->m_palette_obj)))
		return src;
	const SourceRegion region = SourceRegion::Create(TEX0, CLAMP);
	u32 page = TEX0.TBP0 >> 5;
	if (region.GetMinX() != 0 || region.GetMinY() != 0)
	{
		const GSLocalMemory::psm_t& psm_s = GSLocalMemory::m_psm[TEX0.PSM];
		page = GSOffset(psm_s.info, TEX0.TBP0, TEX0.TBW, TEX0.PSM).bn(region.GetMinX(), region.GetMinY()) >> 5;
	}
	if (m_src.List(page).empty() || *m_src.List(page).begin() != src)
		return src;
	// FindSourceInMap reads the rectangle only for a region source (or a fixed TEX0) clamped on both axes whose region
	// starts at the origin; Update() reads it only for a source not complete.
	const bool complete = src->m_from_hash_cache || (src->m_complete_layers & 1);
	const bool reads_rect = (src->m_region.bits != 0 || region.IsFixedTEX0(1 << TEX0.TW, 1 << TEX0.TH)) &&
	                        CLAMP.WMS == CLAMP_CLAMP && CLAMP.WMT == CLAMP_CLAMP && src->m_region.GetMinX() == 0 &&
	                        src->m_region.GetMinY() == 0;
	const bool any_rect = complete && !reads_rect;
	e.gen = s_generation;
	e.tex0 = tex0;
	e.texa = TEXA.U64;
	e.clamp = CLAMP.U64;
	e.r = r;
	e.lod = lodv;
	e.flags = static_cast<u16>(flags | (any_rect ? MEMO_ANY_RECT : 0));
	e.clut_serial = serial;
	e.src = src;
	e.palette_obj = src->m_palette_obj.get();
	e.palette = src->m_palette;
	e.page = static_cast<u16>(page);
	e.page_version = m_src.m_page_version[page];
	e.blocks_dropped = src->m_blocks_dropped;
	return src;
}

GSTextureCache::Target* GSTextureCache::FindTargetOverlap(Target* target, int type, int psm)
{
	for (auto t : m_dst[type])
	{
		// Only checks that the texure starts at the requested bp, which shares data. Size isn't considered.
		if (t != target && t->m_TEX0.TBW == target->m_TEX0.TBW && t->m_TEX0.TBP0 >= target->m_TEX0.TBP0 &&
			t->UnwrappedEndBlock() <= target->UnwrappedEndBlock() && GSUtil::HasCompatibleBits(t->m_TEX0.PSM, psm))
			return t;
	}
	return nullptr;
}

int GSTextureCache::ScaleNativeToDevice(int native, float scale)
{
	return static_cast<int>(std::ceil(static_cast<float>(native) * scale));
}

int GSTextureCache::ScaleNativeSpanToDevice(int start, int length, float scale)
{
	return ScaleNativeToDevice(start + length, scale) - ScaleNativeToDevice(start, scale);
}

GSTextureCache::DeviceMove GSTextureCache::ScaleMoveToDevice(int sx, int sy, int dx, int dy, int w, int h, float scale)
{
	const int scaled_sx = ScaleNativeToDevice(sx, scale);
	const int scaled_sy = ScaleNativeToDevice(sy, scale);
	const int scaled_dx = ScaleNativeToDevice(dx, scale);
	const int scaled_dy = ScaleNativeToDevice(dy, scale);
	const int scaled_w = std::min(ScaleNativeSpanToDevice(sx, w, scale), ScaleNativeSpanToDevice(dx, w, scale));
	const int scaled_h = std::min(ScaleNativeSpanToDevice(sy, h, scale), ScaleNativeSpanToDevice(dy, h, scale));
	return {GSVector4i(scaled_sx, scaled_sy, scaled_sx + scaled_w, scaled_sy + scaled_h),
		GSVector4i(scaled_dx, scaled_dy, scaled_dx + scaled_w, scaled_dy + scaled_h)};
}

GSVector2i GSTextureCache::ScaleRenderTargetSize(const GSVector2i& sz, float scale)
{
	return GSVector2i(ScaleNativeToDevice(sz.x, scale), ScaleNativeToDevice(sz.y, scale));
}

static bool UpdateMergeInput(GSTextureCache::Target* t, GSTextureCache::Source* src)
{
	// Updating high alpha can replace the input texture even if a later merge fails.
	const bool shared = src && src->m_from_target == t && GSTextureCache::SourceSharesTargetTexture(src, t);
	if (!t->Update())
		return false;
	if (shared)
		src->m_texture = t->m_texture;
	return true;
}

bool GSTextureCache::CombineAlignedInsideTargets(Target* target, Source* src)
{
	return CombineAlignedInsideTargets(target, src, nullptr);
}

bool GSTextureCache::CombineAlignedInsideTargets(Target* target, Source* src, const Preload* pending)
{
	if (GSConfig.UserHacks_TextureInsideRt < GSTextureInRtMode::InsideTargets)
		return true;

	// Resolve all uploads before changing an existing target. Project the growing bounds
	// during the same walk so each following candidate sees the previous copy's extent.
	struct Merge
	{
		FastListIterator<Target*> input;
		GSVector4i rect;
	};
	std::vector<Merge> merges;
	auto& list = m_dst[target->m_type];
	GSVector4i valid = target->m_valid;
	u32 end = target->UnwrappedEndBlock();
	size_t retired = 0;
	size_t suffix = 0;
	for (auto i = list.begin(); i != list.end(); ++i)
	{
		Target* t = *i;
		if (pending && retired < pending->retire.size() && *pending->retire[retired] == t)
		{
			++retired;
			continue;
		}
		// A later copy can grow the destination bounds over a pending suffix.
		if (pending && suffix < pending->suffixes.size() && pending->suffixes[suffix].target == t)
		{
			++suffix;
			continue;
		}
		if (t == target || t->m_TEX0.TBP0 < target->m_TEX0.TBP0 || t->UnwrappedEndBlock() > end)
			continue;
		const auto& psm = GSLocalMemory::m_psm[target->m_TEX0.PSM];
		if ((t->m_TEX0.TBW != target->m_TEX0.TBW && t->m_TEX0.TBW != 1) || GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp != psm.bpp)
			continue;
		const u32 pages = (t->m_TEX0.TBP0 - target->m_TEX0.TBP0) >> 5;
		const u32 width = std::max(1U, target->m_TEX0.TBW);
		const u32 page_width = (t->m_valid.z + psm.pgs.x - 1) / psm.pgs.x;
		if (pages % width + page_width > target->m_TEX0.TBW)
			continue;

		GSVector4i rect = GSVector4i::zero();
		if ((t->m_last_draw > target->m_last_draw || t->m_valid.rintersect(valid).rempty()) && !t->m_drawn_since_read.rempty())
		{
			if (!UpdateMergeInput(t, src))
				return false;
			rect = t->m_drawn_since_read + GSVector4i((pages % width) * psm.pgs.x, (pages / width) * psm.pgs.y).xyxy();
			valid = valid.eq(GSVector4i::zero()) ? rect : valid.runion(rect);
			end = GSLocalMemory::GetUnwrappedEndBlockAddress(target->m_TEX0.TBP0, target->m_TEX0.TBW, target->m_TEX0.PSM, valid);
		}
		merges.push_back({i, rect});
	}

	for (const auto& [i, target_drect_unscaled] : merges)
	{
		Target* t = *i;
		if (!target_drect_unscaled.rempty())
		{
			const GSVector4 source_rect = GSVector4(t->m_drawn_since_read) / GSVector4(t->m_unscaled_size).xyxy();
			const GSVector4 target_drect = GSVector4(target_drect_unscaled) * target->m_scale;

			const bool valid_color = t->m_valid_rgb;
			const bool valid_alpha = (t->m_valid_alpha_high || t->m_valid_alpha_low) && (GSUtil::GetChannelMask(t->m_TEX0.PSM) & 0x8);

			GL_CACHE("Combining %x-%x in to %x-%x draw %lld", t->m_TEX0.TBP0, t->EndBlock(), target->m_TEX0.TBP0, target->EndBlock(), GSRendererHW::GetInstance()->s_n);

			if (target->m_type == RenderTarget)
			{
				g_gs_device->StretchRectAutoMask(t->m_texture, source_rect, target->m_texture,
					target_drect, valid_color, valid_color, valid_color, valid_alpha);
				target->m_alpha_rects.Clear();
			}
			else
			{
				if (!valid_color || (!valid_alpha && (GSUtil::GetChannelMask(t->m_TEX0.PSM) & 0x8)))
					GL_CACHE("Warning: CombineAlignedInsideTargets: Depth copy with invalid lower 24 bits or invalid upper 8 bits.");
				g_gs_device->StretchRectAuto(t->m_texture, source_rect, target->m_texture, target_drect, Nearest);
			}

			target->m_valid_rgb |= t->m_valid_rgb;
			target->m_valid_alpha_high |= t->m_valid_alpha_high;
			target->m_valid_alpha_low |= t->m_valid_alpha_low;

			target->UpdateValidity(target_drect_unscaled);
			target->UpdateDrawn(target_drect_unscaled);
		}

		if (src && src->m_from_target == t)
		{
			if (SourceTakesTargetTexture(src, t))
				t->m_texture = nullptr;
			src->m_from_target = target;
		}
		InvalidateSourcesFromTarget(t);
		list.erase(i);
		delete t;
	}
	return true;
}

GSTextureCache::RescaleHelper::RescaleHelper(const GSVector2i& size, float scale)
	: m_size(size)
	, m_scale(scale)
{
}

void GSTextureCache::RescaleHelper::CalcRescale(const Target* tgt)
{
	// TODO Possible optimization: rescale only the validity rectangle of the old target texture into the new one.
	m_clear = (m_size.x > tgt->m_unscaled_size.x || m_size.y > tgt->m_unscaled_size.y);
	SetNewSize(m_size.max(tgt->m_unscaled_size), m_scale);
	m_dRect = (GSVector4(GSVector4i::loadh(tgt->m_unscaled_size)) * GSVector4(m_scale)).ceil();
	GL_INS("TC: Rescale: %dx%d: %dx%d @ %f -> %dx%d @ %f",
		tgt->m_unscaled_size.x, tgt->m_unscaled_size.y,
		tgt->m_texture->GetWidth(), tgt->m_texture->GetHeight(), tgt->m_scale,
		m_new_scaled_size.x, m_new_scaled_size.y, m_scale);
}

void GSTextureCache::RescaleHelper::SetNewSize(const GSVector2i& new_size, float scale)
{
	m_new_size = AlignTargetSize(new_size, scale);
	m_new_scaled_size = ScaleRenderTargetSize(m_new_size, scale);
}

void GSTextureCache::CommitTargetRebase(Target* target, GSTexture* texture,
	const GSTargetRebase::Plan& plan)
{
	GSTexture* const old_texture = target->m_texture;
	// Sources still describe the old BP and allocation. Remove them before publishing
	// the replacement; recycle only after no cache source can retain the old texture.
	InvalidateSourcesFromTarget(target);
	m_target_memory_usage = m_target_memory_usage - old_texture->GetMemUsage() + texture->GetMemUsage();
	target->m_texture = texture;
	target->SetTBP0(plan.preserved_start);
	target->m_unscaled_size = GSVector2i(plan.rebased[2], plan.rebased[3]);
	target->m_valid = GSVector4i(plan.rebased[0], plan.rebased[1], plan.rebased[2], plan.rebased[3]);
	target->m_drawn_since_read = target->m_valid;
	target->SetEndBlock(GSLocalMemory::GetEndBlockAddress(target->m_TEX0.TBP0,
		target->m_TEX0.TBW, target->m_TEX0.PSM, target->m_valid));
	// Retain existing RGB/alpha authority, alpha scale and known bits. A copy proves no new channels.
	g_gs_device->Recycle(old_texture);
#ifdef PCSX2_DEVBUILD
	if (GSConfig.UseDebugDevice)
		target->m_texture->SetDebugName(SmallString::from_format("RT 0x{:X} {} BW={} {}x{}",
			static_cast<u32>(target->m_TEX0.TBP0), GSUtil::GetPSMName(target->m_TEX0.PSM),
			static_cast<u32>(target->m_TEX0.TBW), target->m_unscaled_size.x, target->m_unscaled_size.y));
#endif
}

bool GSTextureCache::TryRebaseTargetForOverwrite(Target* target, const GIFRegTEX0& incoming,
	const GSVector4i& draw_rect, const Source* source, const Target* depth,
	u32 width_page_offset, bool is_shuffle)
{
	const GSVector4i& valid = target->m_valid;
	const GSVector4i& drawn = target->m_drawn_since_read;
	GSTargetRebase::Safety safety;
	safety.clean = target->m_dirty.empty();
	safety.non_shuffle = !is_shuffle;
	safety.zero_width_page_offset = width_page_offset == 0;
	safety.no_current_source_reference = !source || source->m_from_target != target;
	safety.no_bound_depth_reference = depth != target;
	safety.existing_color_target = target->m_type == RenderTarget;
	safety.native_scale = target->m_scale == 1.0f;
	safety.native_extent_matches_valid = target->m_texture &&
		target->m_unscaled_size.x == valid.z && target->m_unscaled_size.y == valid.w &&
		target->m_texture->GetWidth() == valid.z && target->m_texture->GetHeight() == valid.w;
	safety.valid_rgb = target->m_valid_rgb;
	const GSTargetRebase::Plan plan = GSTargetRebase::MakeRebasePlan(
		{target->m_TEX0.TBP0, target->m_TEX0.TBW, target->m_TEX0.PSM},
		{valid.x, valid.y, valid.z, valid.w}, {drawn.x, drawn.y, drawn.z, drawn.w},
		{incoming.TBP0, incoming.TBW, incoming.PSM},
		{draw_rect.x, draw_rect.y, draw_rect.z, draw_rect.w}, safety);
	if (plan.reason != GSTargetRebase::Reason::Preserve)
		return false;

	// Reuse CreateTarget's suffix-copy pattern at native scale, with a disjoint page
	// proof before allocation and no cache mutation if allocation fails.
	const GSVector2i size(plan.rebased[2], plan.rebased[3]);
	GSTexture* const texture = g_gs_device->CreateCompatible(target->m_texture, size, false, PreferReusedLabelledTexture());
	if (!texture)
		return false;
	const GSVector4i copy_source(plan.preserved[0], plan.preserved[1], plan.preserved[2], plan.preserved[3]);
	g_gs_device->CopyRect(target->m_texture, texture, copy_source, 0, 0);
	CommitTargetRebase(target, texture, plan);
	return true;
}

// The front of the list answers the lookup at once when the walk below would return it having done nothing to
// the cache but three writes to it. Read against LookupDrawTargetWalk and ProcessTargetAfterLookup:
//  - The walk starts at the front. With the base block equal it takes the exact-address branch, and with the
//    buffer width equal every test in that branch that can refuse or delete the target is false (each has
//    `TEX0.TBW != t->m_TEX0.TBW` as a factor). So it takes this target, moves it to the front, where it is, and
//    ors in the 32-bit flag.
//  - ProcessTargetAfterLookup then rescales only if the scales differ, converts only if the formats differ,
//    repopulates RGB only if the target's RGB is not valid, and drops dirt or invalidates the texture only if
//    nothing is preserved and the draw covers the whole valid area.
//  - What is left is the tail of the lookup: the used flag and the readback counter.
GSTextureCache::Target* GSTextureCache::FrontDrawTarget(const GIFRegTEX0& TEX0, float scale, int type, bool preserve_target,
	const GSVector4i& draw_rect) const
{
	const TargetList& list = m_dst[type];
	if (list.empty())
		return nullptr;

	Target* const t = *list.begin();
	if (t->m_TEX0.TBP0 != TEX0.TBP0 || t->m_TEX0.TBW != TEX0.TBW || t->m_TEX0.PSM != TEX0.PSM || t->m_scale != scale || !t->m_valid_rgb)
		return nullptr;
	if (!preserve_target && draw_rect.rintersect(t->m_valid).eq(t->m_valid))
		return nullptr;

	return t;
}

GSTextureCache::Target* GSTextureCache::LookupDrawTarget(GIFRegTEX0 TEX0, const GSVector2i& size, float scale, int type,
	bool used, u32 fbmask, bool preload, bool preserve_rgb, bool preserve_alpha, const GSVector4i draw_rect,
	bool is_shuffle, bool possible_clear, bool preserve_scale, GSTextureCache::Source* src, GSTextureCache::Target* held, int offset, bool* failed)
{
	if (failed)
		*failed = false;
	// The lean path: where the front target answers, the walk would return it with only these three writes.
	Target* const front = FrontDrawTarget(TEX0, scale, type, preserve_rgb || preserve_alpha, draw_rect);
	if (front)
	{
		front->m_32_bits_fmt |= (GSLocalMemory::m_psm[TEX0.PSM].bpp != 16);
		front->m_used |= used;
		front->readbacks_since_draw = 0;
		return front;
	}
	return LookupDrawTargetWalk(TEX0, size, scale, type, used, fbmask, preload, preserve_rgb, preserve_alpha, draw_rect,
		is_shuffle, possible_clear, preserve_scale, src, held, offset, failed);
}

GSTextureCache::Target* GSTextureCache::LookupDrawTargetWalk(GIFRegTEX0 TEX0, const GSVector2i& size, float scale, int type,
	bool used, u32 fbmask, bool preload, bool preserve_rgb, bool preserve_alpha, const GSVector4i draw_rect,
	bool is_shuffle, bool possible_clear, bool preserve_scale, GSTextureCache::Source* src, GSTextureCache::Target* held, int offset, bool* failed)
{
	const GSLocalMemory::psm_t& psm_s = GSLocalMemory::m_psm[TEX0.PSM];
	const u32 bp = TEX0.TBP0;
	
	RescaleHelper rescaler(size, scale);

	Target* dst = nullptr;
	Target* dst_match = nullptr;
	auto* list = &m_dst[type];

	const GSVector4i min_rect = draw_rect.max_u32(GSVector4i(0, 0, draw_rect.x, draw_rect.y));

	// Two iterations: one for the same type and one for the opposite type.
	for (int iteration = 0; iteration < 2; iteration++)
	{
		if (dst != nullptr)
			break;

		auto& new_dst = iteration == 0 ? dst : dst_match;
		list = &m_dst[iteration == 0 ? type : (1 - type)];
		for (auto i = list->begin(); i != list->end();)
		{
			Target* t = *i;
			if (bp == t->m_TEX0.TBP0)
			{
				bool can_use = true;

				if (new_dst && ((GSRendererHW::GetInstance()->s_n - new_dst->m_last_draw) < (GSRendererHW::GetInstance()->s_n - t->m_last_draw) && new_dst->m_TEX0.TBP0 <= bp))
				{
					DevCon.Warning("Ignoring target at %x as one at %x is newer", t->m_TEX0.TBP0, new_dst->m_TEX0.TBP0);
					i++;
					continue;
				}
					
				// If there's no valid RGB, it can't be interchanged between RT and Depth
				if (iteration == 1)
				{
					const u32 valid_mask = (t->m_valid_rgb ? 0x7 : 0x0) | ((t->m_valid_alpha_low || t->m_valid_alpha_high) ? 0x8 : 0x0);
					if ((!(valid_mask & GSUtil::GetChannelMask(TEX0.PSM)) || (!is_shuffle && TEX0.TBW < (t->m_TEX0.TBW / 2))) || 
						(!is_shuffle && GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp != GSLocalMemory::m_psm[TEX0.PSM].bpp))
					{
						if (t != held && !preserve_rgb && !preserve_alpha && (!src || src->m_from_target != t) && (valid_mask & GSUtil::GetChannelMask(TEX0.PSM)))
						{
							InvalidateSourcesFromTarget(t);
							i = list->erase(i);
							delete t;
						}
						else
							i++;
						continue;
					}
				}

				// if It's an old target and it's being completely overwritten, kill it.
				// Dragon Quest 8 reuses a render-target sized buffer as a single-page buffer, without clearing it. But,
				// it does dirty it by writing over the 64x64 region. So while we can't use this heuristic for tossing
				// targets at BW=1 because it breaks other games, we can when the *new* buffer area is completely dirty.
				if (((!preserve_rgb && !preserve_alpha) || (t->m_was_dst_matched && fbmask == 0xffffff)) && TEX0.TBW != t->m_TEX0.TBW)
				{
					// Old targets or shrunk targets where Y draw height goes outside the page.
					if (TEX0.TBW > 1 && (t->m_age >= 1 || (type == RenderTarget && draw_rect.w > GSLocalMemory::m_psm[t->m_TEX0.PSM].pgs.y && TEX0.TBW < t->m_TEX0.TBW)))
					{
						can_use = false;
					}
					else if (!t->m_dirty.empty())
					{
						const GSVector4i size_rect = GSVector4i::loadh(size);
						can_use = !t->m_dirty.GetTotalRect(TEX0, size).rintersect(size_rect).eq(size_rect);
					}
				}
				else if (type == RenderTarget && (fbmask == 0xffffff && !t->m_was_dst_matched && TEX0.TBW != t->m_TEX0.TBW))
				{
					// When returning to being matched with the Z buffer in width, we need to make sure the RGB is up to date as it could get used later (Hitman Contracts).
					auto& rev_list = m_dst[1 - type];
					for (auto j = rev_list.begin(); j != rev_list.end(); ++j)
					{
						Target* ds = *j;

						if (t->m_TEX0.TBP0 != ds->m_TEX0.TBP0 || !ds->m_valid_rgb || TEX0.TBW != ds->m_TEX0.TBW)
							continue;

						t->m_was_dst_matched = true;
						t->m_valid_rgb = false;
						break;
					}
				}
				// TODO: What might be a nicer solution than this, is to rearrange the targets to match the new layout, however this comes with some caviets:
				// 1. They can draw wider than the FBW
				// 2. The dirty+valid rects will need to also be rearranged
				// 3. This could mean larger targets hanging around more
				// 4. Sources which reference a target may become invalid and will need to be removed
				// 5. Potential performance implications from additional render passes/copying
				//
				// But the bonuses are:
				// 1. Rearranging the page layout will fix quite a few games which do this
				// 2. Preserved data will be in the correct place (in most cases)
				// 3. Less deleting sources/targets
				// 4. We can basically do clears in hardware, if they aren't insane ones
				bool dirtied_area = !t->m_dirty.empty();

				// Check it covers the whole area of the new draw
				if (!is_shuffle && dirtied_area)
				{
					const u32 draw_start = GSLocalMemory::GetStartBlockAddress(TEX0.TBP0, TEX0.TBW, TEX0.PSM, draw_rect);
					const u32 draw_end = GSLocalMemory::GetEndBlockAddress(TEX0.TBP0, TEX0.TBW, TEX0.PSM, draw_rect);

					const GSVector4i dirty_rect = t->m_dirty.GetTotalRect(t->m_TEX0, t->m_unscaled_size);
					const u32 dirty_start = GSLocalMemory::GetStartBlockAddress(t->m_TEX0.TBP0, t->m_TEX0.TBW, t->m_TEX0.PSM, dirty_rect);
					const u32 dirty_end = GSLocalMemory::GetEndBlockAddress(t->m_TEX0.TBP0, t->m_TEX0.TBW, t->m_TEX0.PSM, dirty_rect);

					if (dirty_end < draw_end || dirty_start > draw_start)
						dirtied_area = false;
				}

				if (can_use && ((!is_shuffle && dirtied_area) || (is_shuffle && src && GSLocalMemory::m_psm[src->m_TEX0.PSM].bpp == 8 && GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp == 16)) && ((preserve_alpha && preserve_rgb) || (draw_rect.w > GSLocalMemory::m_psm[t->m_TEX0.PSM].pgs.y && !possible_clear)) && TEX0.TBW != t->m_TEX0.TBW)
				{
					can_use = false;
				}

				if (can_use)
				{
					if (used)
						list->MoveFront(i.Index());

					new_dst = t;
					new_dst->m_32_bits_fmt |= (psm_s.bpp != 16);

					break;
				}
				else if (t != held && !(src && src->m_from_target == t))
				{
					GL_INS("TC: Deleting RT BP 0x%x BW %d PSM %s due to change in target", t->m_TEX0.TBP0, t->m_TEX0.TBW, GSUtil::GetPSMName(t->m_TEX0.PSM));
					InvalidateSourcesFromTarget(t);
					i = list->erase(i);
					delete t;

					continue;
				}
			}
			// Probably pointing to half way through the target
			else if (!min_rect.rempty() && GSConfig.UserHacks_TextureInsideRt >= GSTextureInRtMode::InsideTargets)
			{
				// Some games misuse the scissor so it ends up valid 1 pixel over, which causes hell for us. So check if it still overlaps without the extra pixel.
				const GSVector4i adjusted_valid = GSVector4i(t->m_valid.x, t->m_valid.y, std::min(t->m_valid.z, static_cast<int>(t->m_TEX0.TBW) * 64), t->m_valid.w - 1);
				u32 adjusted_endblock = GSLocalMemory::GetUnwrappedEndBlockAddress(t->m_TEX0.TBP0, t->m_TEX0.TBW, t->m_TEX0.PSM, adjusted_valid);
				if (adjusted_endblock <= bp)
				{
					i++;
					continue;
				}
				const GSVector4i adjusted_rect = GSVector4i(min_rect.x, min_rect.y, std::min(min_rect.z, static_cast<int>(t->m_TEX0.TBW) * 64), min_rect.w - 1);
				// Also check the offset from the bp to the current request to see if it overlaps the begining of the selected target.
				adjusted_endblock = GSLocalMemory::GetUnwrappedEndBlockAddress(TEX0.TBP0, TEX0.TBW, TEX0.PSM, adjusted_rect);
				if (adjusted_endblock <= t->m_TEX0.TBP0)
				{
					i++;
					continue;
				}

				const GSLocalMemory::psm_t& s_psm = GSLocalMemory::m_psm[TEX0.PSM];
				const u32 widthpage_offset = (std::abs(static_cast<int>(bp - t->m_TEX0.TBP0)) >> 5) % std::max(t->m_TEX0.TBW, 1U);
				const bool is_aligned_ok = widthpage_offset == 0 || ((min_rect.width() <= static_cast<int>((t->m_TEX0.TBW - widthpage_offset) * 64) && (t->m_TEX0.TBW == TEX0.TBW || TEX0.TBW == 1)) && bp >= t->m_TEX0.TBP0);
				const bool no_target_or_newer = (!new_dst || ((GSRendererHW::GetInstance()->s_n - new_dst->m_last_draw) < (GSRendererHW::GetInstance()->s_n - t->m_last_draw)));
				const bool width_match = (t->m_TEX0.TBW == TEX0.TBW || (TEX0.TBW == 1 && draw_rect.w <= GSLocalMemory::m_psm[t->m_TEX0.PSM].pgs.y));
				const bool ds_offset = !held || offset != 0;
				const bool is_double_buffer = TEX0.TBP0 == ((((t->EndBlock() + 1) - t->m_TEX0.TBP0) / 2) + t->m_TEX0.TBP0);
				const bool source_match = src && src->m_TEX0.TBP0 <= bp && src->EndBlock() > bp && src->m_TEX0.TBW == TEX0.TBW && src->m_from_target && src->m_from_target == t && t->Inside(bp, TEX0.TBW, TEX0.PSM, min_rect);
				const bool was_used_last_draw = t->m_last_draw == (GSRendererHW::GetInstance()->s_n - 1);
				// if it's a shuffle, some games tend to offset back by a page, such as Tomb Raider, for no disernable reason, but it then causes problems.
				// This can also happen horizontally (Catwoman moves everything one page left with shuffles), but this is too messy to deal with right now.
				const bool overlaps = t->Overlaps(bp, TEX0.TBW, TEX0.PSM, min_rect) || (is_shuffle && src && GSLocalMemory::m_psm[src->m_TEX0.PSM].bpp == 8 && t->Overlaps(bp, TEX0.TBW, TEX0.PSM, min_rect + GSVector4i(0, 0, 0, s_psm.pgs.y - (min_rect.w & (s_psm.pgs.y - 1)))));
				if (source_match || (no_target_or_newer && is_aligned_ok && width_match && overlaps && (is_shuffle || ds_offset || is_double_buffer || was_used_last_draw)))
				{
					// If it overlaps but the target is huge and the Z isn't offset, we need to split the buffer, so let's shrink this one down.
					// 896 is just 448 * 2,just gives the buffer chance to be larger than normal, in case they do something like 640x640, or something ridiculous.
					if (!is_shuffle && (held && offset == 0 && (t->m_valid.w >= 896) && ((((t->EndBlock() + 1) - t->m_TEX0.TBP0) >> 1) + t->m_TEX0.TBP0) <= bp))
					{
						const u32 local_offset = (((bp - t->m_TEX0.TBP0) >> 5) / std::max(t->m_TEX0.TBW, 1U)) * s_psm.pgs.y;
						new_dst = CreateTarget(TEX0, GSVector2i(t->m_valid.z, t->m_valid.w - local_offset), GSVector2i(t->m_valid.z, t->m_valid.w - local_offset), rescaler.m_scale, type, true, fbmask, false, false, preserve_rgb || preserve_alpha, GSVector4i::zero(), src);
						if (!new_dst)
						{
							if (failed)
								*failed = true;
							return nullptr;
						}
						new_dst->m_32_bits_fmt |= (psm_s.bpp != 16);

						break;
					}

					// I know what you're thinking, and I hate the guy who wrote it too (me). Project Snowblind, Tomb Raider etc decide to offset where they're drawing using a channel shuffle, and this gets messy, so best just to kill the old target.
					if (is_shuffle && src && src->m_TEX0.PSM == PSMT8 && GSRendererHW::GetInstance()->m_context->FRAME.FBW == 1 && t->m_last_draw != (GSRendererHW::GetInstance()->s_n - 1) && src->m_from_target && (src->m_from_target->m_TEX0.TBP0 == src->m_TEX0.TBP0 || (((src->m_TEX0.TBP0 - src->m_from_target->m_TEX0.TBP0) >> 5) % std::max(src->m_from_target->m_TEX0.TBW, 1U) == 0)) && widthpage_offset && src->m_from_target != t)
					{
						if (iteration == 0)
						{
							GL_INS("TC: Deleting RT BP 0x%x BW %d PSM %s offset overwrite shuffle", t->m_TEX0.TBP0, t->m_TEX0.TBW, GSUtil::GetPSMName(t->m_TEX0.PSM));
							InvalidateSourcesFromTarget(t);
							i = list->erase(i);
							delete t;
						}
						else
							i++;
						continue;
					}

					if (!is_shuffle && (!GSUtil::HasSameSwizzleBits(t->m_TEX0.PSM, TEX0.PSM) ||
											((widthpage_offset % std::max(t->m_TEX0.TBW, 1U)) != 0 && ((widthpage_offset + (min_rect.width() + (s_psm.pgs.x - 1)) / s_psm.pgs.x)) > t->m_TEX0.TBW)))
					{
						const int page_offset = TEX0.TBP0 - t->m_TEX0.TBP0;
						const int number_pages = page_offset / 32;
						const u32 tbw = std::max(t->m_TEX0.TBW, 1u);
						const int row_offset = number_pages / tbw;
						const int page_height = GSLocalMemory::m_psm[t->m_TEX0.PSM].pgs.y;
						const int vertical_position = row_offset * page_height;

						if (src && src->m_from_target == t && src->m_target_direct && vertical_position >= t->m_valid.w / 2)
						{
							// Valids and drawn since last read doesn't match, keep the target but resize it.
							src->m_valid_rect.w = std::min(vertical_position, src->m_valid_rect.w);
							t->m_valid.w = std::min(vertical_position, t->m_valid.w);
							t->ResizeValidity(t->m_valid);
							t->ResizeDrawn(t->m_valid);
							++i;
						}
						else
						{
							if (iteration == 0)
							{
								if (TryRebaseTargetForOverwrite(t, TEX0, draw_rect, src, held, widthpage_offset, is_shuffle))
								{
									++i;
									continue;
								}
								GL_INS("TC: Deleting RT BP 0x%x BW %d PSM %s due to change in target", t->m_TEX0.TBP0, t->m_TEX0.TBW, GSUtil::GetPSMName(t->m_TEX0.PSM));
								InvalidateSourcesFromTarget(t, src);
								i = list->erase(i);
								delete t;
							}
							else
								i++;
						}

						continue;
					}

					GSVector4i lookup_rect = min_rect;

					if (is_shuffle)
						lookup_rect = lookup_rect & GSVector4i(~8);

					const GSVector4i translated_rect = GSVector4i(0, 0, 0, 0).max_i32(TranslateAlignedRectByPage(t, TEX0.TBP0, TEX0.PSM, TEX0.TBW, lookup_rect));
					const GSVector4i dirty_rect = t->m_dirty.empty() ? GSVector4i::zero() : t->m_dirty.GetTotalRect(t->m_TEX0, t->m_unscaled_size);
					const bool all_dirty = dirty_rect.eq(t->m_valid);


					if (t != held && !is_shuffle && !dirty_rect.rempty() && (!preserve_alpha && !preserve_rgb) && (GSRendererHW::GetInstance()->s_n - 3) > t->m_last_draw)
					{
						GL_INS("TC: Deleting RT BP 0x%x BW %d PSM %s due to dirty areas not preserved (Likely change in target)", t->m_TEX0.TBP0, t->m_TEX0.TBW, GSUtil::GetPSMName(t->m_TEX0.PSM));
						InvalidateSourcesFromTarget(t, src);
						i = list->erase(i);
						delete t;

						continue;
					}

					if (!all_dirty && ((translated_rect.w <= t->m_valid.w) || widthpage_offset == 0 || (GSRendererHW::GetInstance()->s_n - 3) <= t->m_last_draw))
					{
						if (TEX0.TBW == t->m_TEX0.TBW && !is_shuffle && widthpage_offset == 0 && ((min_rect.w + 63) / 64) > 1)
						{
							// Beyond Good and Evil does this awful thing where it puts one framebuffer at 0xf00, with the first row of pages blanked out, and the whole thing goes down to 0x2080
							// which is a problem, because it then puts the Z buffer at 0x1fc0, then offsets THAT by 1 row of pages, so it starts at, you guessed it, 2080.
							// So let's check the *real* start.
							u32 real_start_address = GSLocalMemory::GetStartBlockAddress(t->m_TEX0.TBP0, t->m_TEX0.TBW, t->m_TEX0.PSM, t->m_drawn_since_read);
							u32 new_end_address = GSLocalMemory::GetEndBlockAddress(TEX0.TBP0, TEX0.TBW, TEX0.PSM, min_rect);

							// Not really overlapping.
							if (real_start_address > new_end_address)
							{
								i++;
								continue;
							}
						}

						//DevCon.Warning("Here draw %d wanted %x PSM %x got %x PSM %x offset of %d pages width %d pages draw width %d", GSRendererHW::GetInstance()->s_n, bp, TEX0.PSM, t->m_TEX0.TBP0, t->m_TEX0.PSM, (bp - t->m_TEX0.TBP0) >> 5, t->m_TEX0.TBW, draw_rect.width());
						new_dst = t;
						new_dst->m_32_bits_fmt |= (psm_s.bpp != 16);

						//Continue just in case there's a newer target
						if (used)
							list->MoveFront(i.Index());
						if (t->m_TEX0.TBP0 <= bp || GSLocalMemory::GetStartBlockAddress(TEX0.TBP0, TEX0.TBW, TEX0.PSM, min_rect) >= bp)
							break;
						else
							continue;
					}
				}
			}

			i++;
		}
	}

	if (dst)
	{
		dst = ProcessTargetAfterLookup(rescaler, dst, TEX0, size, type, used, fbmask, false, preload, preserve_rgb,
			preserve_alpha, draw_rect, is_shuffle, possible_clear, preserve_scale, src, held, offset);
		if (!dst && failed)
			*failed = true;
	}
	else if (!GSConfig.UserHacks_DisableDepthSupport)
	{
		if (!dst_match)
		{
			const int rev_type = (type == DepthStencil) ? RenderTarget : DepthStencil;
			// Depth stencil/RT can be an older RT/DS but only check recent RT/DS to avoid to pick
			// some bad data.
			auto& rev_list = m_dst[rev_type];
			for (auto i = rev_list.begin(); i != rev_list.end(); ++i)
			{
				Target* t = *i;
				// Don't pull in targets without valid lower 24 bits unless the Z is 32bits and the alpha is valid, it makes no sense to convert them otherwise.
				// FIXME: Technically the difference in size is fine, but if the target gets reinterpreted, the hw renderer doesn't rearrange the target.
				// This does cause some extra uploads in some games (like Burnout), but without this, bad data gets displayed in games like Transformers.
				if (bp != t->m_TEX0.TBP0 || (!t->m_valid_rgb && (!(GSUtil::GetChannelMask(TEX0.PSM) & 0x8) || !(t->m_valid_alpha_low || t->m_valid_alpha_high))) ||
					(!is_shuffle && t->m_TEX0.TBW != TEX0.TBW && (possible_clear || ((~GSLocalMemory::m_psm[t->m_TEX0.PSM].fmsk | fbmask) == 0xffffffff))))
				{
					continue;
				}
				// If the format is completely different, but it's the same location, it's likely just overwriting it, so get rid.
				// Make sure it's not currently in use, that could be bad.
				if (!is_shuffle && t != held &&
					t->m_TEX0.TBW != TEX0.TBW && TEX0.TBW != 1 && !preserve_rgb && min_rect.w > GSLocalMemory::m_psm[t->m_TEX0.PSM].pgs.y)
				{
					GL_CACHE("TC: Deleting Z draw %d", GSRendererHW::GetInstance()->s_n);
					InvalidateSourcesFromTarget(t, src);
					i = rev_list.erase(i);
					delete t;
					continue;
				}
				const GSLocalMemory::psm_t& t_psm_s = GSLocalMemory::m_psm[t->m_TEX0.PSM];
				if (t_psm_s.bpp != psm_s.bpp)
				{
					bool remove_target = possible_clear || (used && !is_shuffle);

					// If we have a BW change, and it's not a multiple of 2 (for a shuffle), the game's going to get a jigsaw
					// puzzle of pages and can't be expecting to have legitimate data. Tokimeki Memorial 3 reuses a BW 17
					// buffer as BW 10, and if we don't discard the BW 17 buffer, the BW 10 buffer ends up twice the size.
					const u32 shuffle_bw = (psm_s.bpp > t_psm_s.bpp) ? (TEX0.TBW / 2u) : (TEX0.TBW * 2u);
					if (t->m_TEX0.TBW != TEX0.TBW && (t->m_TEX0.TBW != shuffle_bw && !is_shuffle))
					{
						// But we'll make sure the whole existing target's actually being drawn over to be safe.
						const u32 end_block = GSLocalMemory::GetUnwrappedEndBlockAddress(TEX0.TBP0, TEX0.TBW, TEX0.PSM, draw_rect);
						if (end_block >= t->UnwrappedEndBlock())
						{
							GL_CACHE("TC: Not converting %s at %x TBW %u with end block of %x when we're drawing through %x",
								to_string(rev_type), t->m_TEX0.TBP0, t->m_TEX0.TBW, t->UnwrappedEndBlock(), end_block);
							remove_target = true;
						}
					}

					// Probably an old target, get rid of it, unless this draw holds it.
					if (remove_target && t != held)
					{
						// DT Racer hits this path and causes a crash when RT in RT is disabled: the draw's source keeps
						// the target's texture.
						InvalidateSourcesFromTarget(t, src);
						i = rev_list.erase(i);
						delete t;
						continue;
					}
				}

				if (t->m_age == 0)
				{
					dst_match = t;
					break;
				}
				else if (t->m_age == 1 && (preserve_rgb || (preserve_alpha && (t->m_valid_alpha_low || t->m_valid_alpha_high))))
				{
					dst_match = t;
				}
			}
		}

		if (dst_match)
		{
			// dst_match, we only want to use a matched target if it's actually being used.

			rescaler.CalcRescale(dst_match);

			// If we don't need A, and the existing target doesn't have valid alpha, don't bother converting it.
			const bool has_alpha = dst_match->HasValidAlpha();
			const bool preserve_target = (preserve_rgb || (preserve_alpha && has_alpha)) ||
			                             !draw_rect.rintersect(dst_match->m_valid).eq(dst_match->m_valid);

			bool half_width = false;

			if (GSLocalMemory::m_psm[TEX0.PSM].bpp == 32 && GSLocalMemory::m_psm[dst_match->m_TEX0.PSM].bpp == 16)
				if (dst_match->m_valid.z == ((TEX0.TBW * 64) * 2))
					half_width = true;

			// Clear instead of invalidating if there is anything which isn't touched.
			rescaler.m_clear |= (!preserve_target && fbmask != 0);
			GIFRegTEX0 new_TEX0;
			new_TEX0.TBP0 = GSConfig.UserHacks_TextureInsideRt >= GSTextureInRtMode::InsideTargets ? dst_match->m_TEX0.TBP0 : TEX0.TBP0;
			new_TEX0.TBW = (!half_width) ? dst_match->m_TEX0.TBW : TEX0.TBW;
			new_TEX0.PSM = is_shuffle ? dst_match->m_TEX0.PSM : TEX0.PSM;

			const auto fail = [&]() -> Target* {
				if (dst)
					RemoveTarget(dst);
				if (failed)
					*failed = true;
				return nullptr;
			};

			dst = Target::Create(new_TEX0, rescaler.m_new_size.x, rescaler.m_new_size.y, rescaler.m_scale, type, rescaler.m_clear);
			if (!dst)
				return fail();

			dst->m_32_bits_fmt = dst_match->m_32_bits_fmt;
			dst->OffsetHack_modxy = dst_match->OffsetHack_modxy;
			dst->SetEndBlock(dst_match->EndBlock()); // If we're copying the size, we need to keep the end block.
			dst->m_valid = dst_match->m_valid;
			dst->m_valid_alpha_low = dst_match->m_valid_alpha_low; //&& psm_s.trbpp != 24;
			dst->m_valid_alpha_high = dst_match->m_valid_alpha_high; //&& psm_s.trbpp != 24;
			dst->m_valid_rgb = dst_match->m_valid_rgb && (dst->m_TEX0.TBW == TEX0.TBW || min_rect.w <= GSLocalMemory::m_psm[dst_match->m_TEX0.PSM].pgs.y);
			dst->m_was_dst_matched = !dst_match->m_was_dst_matched;

			if (GSLocalMemory::m_psm[dst->m_TEX0.PSM].bpp == 16 && GSLocalMemory::m_psm[dst_match->m_TEX0.PSM].bpp > 16)
				dst->m_TEX0.TBW = dst_match->m_TEX0.TBW; // Be careful of shuffles of the depth as C16, but using a buffer width of 16 (Mercenaries).
			else if (GSLocalMemory::m_psm[dst->m_TEX0.PSM].bpp == 32 && GSLocalMemory::m_psm[dst_match->m_TEX0.PSM].bpp == 16)
			{
				// If we're coming from a 16bit target to 32bit, one of the dimensions is smaller.
				if (half_width)
					dst->m_valid.z /= 2;
				else
					dst->m_valid.w /= 2;

				dst->UpdateValidity(dst->m_valid);
			}

			// m_32_bits_fmt gets set on a shuffle or if the format isn't 16bit.
			// In this case it needs to make sure it isn't part of a shuffle, where it needs to be interpreted as 32bits.
			const bool fmt_16_bits = (psm_s.bpp == 16 && GSLocalMemory::m_psm[dst_match->m_TEX0.PSM].bpp == 16 && !dst->m_32_bits_fmt);

			u32 src_bpp = fmt_16_bits ? 16 : 32;

			u32 dst_bpp;

			if (type == DepthStencil)
			{
				GL_CACHE("TC: Lookup Target(Depth) %dx%d, hit Color (0x%x, TBW %d, %s was %s)",
					rescaler.m_new_size.x, rescaler.m_new_size.y,
					bp, TEX0.TBW, GSUtil::GetPSMName(TEX0.PSM), GSUtil::GetPSMName(dst_match->m_TEX0.PSM));
				dst_bpp = fmt_16_bits ? 16 : psm_s.trbpp;
			}
			else
			{
				GL_CACHE("TC: Lookup Target(Color) %dx%d, hit Depth (0x%x, TBW %d, FBMSK %0x, %s was %s)",
					rescaler.m_new_size.x, rescaler.m_new_size.y, bp, TEX0.TBW, fbmask,
					GSUtil::GetPSMName(TEX0.PSM), GSUtil::GetPSMName(dst_match->m_TEX0.PSM));
				dst_bpp = fmt_16_bits ? 16 : 32;
			}

			if (!preserve_target)
			{
				GL_INS("TC: Not converting existing %s[%x] because it's fully overwritten.", to_string(!type), dst->m_TEX0.TBP0);
			}
			else
			{
				// The old target's going to get invalidated (at least until we handle concurrent frame+depth at the same BP),
				// so just move the dirty rects across, unless the format is different, in which case we need to update it.
				if (dst->m_TEX0.PSM != dst_match->m_TEX0.PSM && !dst_match->Update())
					return fail();

				// The old target's dirt, in its own layout: the same blocks and rectangles.
				dst->m_dirty.clear();
				for (const GSDirtyRect& dirty : dst_match->m_dirty)
					dst->m_dirty.Mark(dirty, dst_match->m_dirty.Psm(), dst_match->m_dirty.Bw());
				dst->m_alpha_max = dst_match->m_alpha_max;
				dst->m_alpha_min = dst_match->m_alpha_min;
				// The range is inherited; the per-bit knowledge is not, because what actually lands
				// here depends on dirty rects and a possible format conversion.
				dst->ResetAlphaKnown(GSAlphaKnownBits::Known::Nothing());

				// Don't bother copying the old target in if the whole thing is dirty.
				if (dst->m_dirty.empty() || (~dst->m_dirty.GetDirtyChannels() & GSUtil::GetChannelMask(TEX0.PSM)) != 0 ||
					!dst->m_dirty.GetDirtyRect(0, TEX0, dst->GetUnscaledRect(), false).eq(dst->GetUnscaledRect()))
				{
					// If the old target was cleared, simply propagate that through.
					if (dst_match->m_texture->GetState() == GSTexture::State::Cleared)
					{
						if (type == DepthStencil)
						{
							const u32 cc = dst_match->m_texture->GetClearColor();
							const float cd = ConvertColorToDepth(cc, src_bpp, dst_bpp);
							GL_INS("TC: Convert clear color[%08X] to depth[%f]", cc, cd);
							g_gs_device->ClearDepth(dst->m_texture, cd);
						}
						else
						{
							const float cd = dst_match->m_texture->GetClearDepth();
							const u32 cc = ConvertDepthToColor(cd, dst_bpp);
							GL_INS("TC: Convert clear depth[%f] to color[%08X]", cd, cc);
							g_gs_device->ClearRenderTarget(dst->m_texture, cc);
						}
					}
					else if (dst_match->m_texture->GetState() == GSTexture::State::Dirty)
					{
						if (!dst_match->UnscaleRTAlpha())
							return fail();
						g_gs_device->StretchRectAuto(dst_match->m_texture, FullSrcRect, dst->m_texture,
							rescaler.m_dRect, Nearest, src_bpp, dst_bpp);
					}
				}

				// Now pull in any dirty areas in the new format.
				if (!dst->Update())
					return fail();
				dst_match->m_dirty.clear();
			}
			dst_match->m_valid_rgb = preserve_rgb;
		}
	}

	if (dst)
	{
		dst->m_used |= used;
		dst->readbacks_since_draw = 0;

		pxAssert(dst->m_texture && dst->m_scale == rescaler.m_scale);
	}

	return dst;
}

GSTextureCache::Target* GSTextureCache::ProcessTargetAfterLookup(RescaleHelper& rescaler, Target* dst, GIFRegTEX0 TEX0, const GSVector2i& size,
	int type, bool used, u32 fbmask, bool is_frame, bool preload, bool preserve_rgb, bool preserve_alpha,
	const GSVector4i draw_rect, bool is_shuffle, bool possible_clear, bool preserve_scale,
	GSTextureCache::Source* src, GSTextureCache::Target* ds, int offset)
{
	pxAssert(dst);

	const GSLocalMemory::psm_t& psm_s = GSLocalMemory::m_psm[TEX0.PSM];
	const u32 bp = TEX0.TBP0;

	if (type == DepthStencil)
	{
		GL_CACHE("TC: Lookup Target(Depth) %dx%d (0x%x, BW:%u, %s) hit (0x%x, BW:%d, %s)", size.x, size.y, bp,
			TEX0.TBW, GSUtil::GetPSMName(TEX0.PSM), dst->m_TEX0.TBP0, dst->m_TEX0.TBW, GSUtil::GetPSMName(dst->m_TEX0.PSM));
	}
	else
	{
		GL_CACHE("TC: Lookup %s(Color) %dx%d (0x%x, BW:%u, FBMSK %08x, %s) hit (0x%x, BW:%d, %s)",
			is_frame ? "Frame" : "Target", size.x, size.y, bp, TEX0.TBW, fbmask, GSUtil::GetPSMName(TEX0.PSM),
			dst->m_TEX0.TBP0, dst->m_TEX0.TBW, GSUtil::GetPSMName(dst->m_TEX0.PSM));
	}

	if (dst->m_scale != rescaler.m_scale && (!preserve_scale || (type == RenderTarget && (is_shuffle || !dst->m_downscaled || TEX0.TBW != dst->m_TEX0.TBW))))
	{
		rescaler.CalcRescale(dst);
		GSTexture* tex = g_gs_device->CreateCompatible(dst->m_texture, rescaler.m_new_scaled_size, rescaler.m_clear);
		if (!tex)
			return nullptr;

		// Can't box filter a fractional scale: the shader steps the source by an integer number of
		// texels per output pixel, so a truncated factor reads the wrong texel and, below 1x,
		// truncates to a zero-wide box. Stretch those, the same way the draw's downscale-source
		// copy does.
		if (rescaler.m_scale == 1.0f && type == RenderTarget && std::floor(dst->GetScale()) == dst->GetScale())
		{
			// When using native HPO, the top-left column/row of pixels are often not drawn. Clamp these away to avoid sampling black,
			// causing bleeding into the edges of the downsampled texture.
			const u32 downsample_factor = static_cast<u32>(dst->GetScale());
			const GSVector2i clamp_min = (GSConfig.UserHacks_HalfPixelOffset != GSHalfPixelOffset::Native) ?
				GSVector2i(0, 0) :
				GSVector2i(downsample_factor, downsample_factor);

			const GSVector4 dRect = GSVector4(dst->GetUnscaledRect());

			g_gs_device->FilteredDownsampleTexture(dst->m_texture, tex, downsample_factor, clamp_min, dRect);
		}
		else
		{
			g_gs_device->StretchRectAuto(dst->m_texture, FullSrcRect, tex, rescaler.m_dRect,
				BilnIf(type == RenderTarget && !preserve_scale));
		}

		m_target_memory_usage = (m_target_memory_usage - dst->m_texture->GetMemUsage()) + tex->GetMemUsage();

		// If we're changing resolution scale, just toss the texture, it's not going to get reused.
		if ((!GSConfig.UserHacks_NativePaletteDraw && !dst->m_downscaled && rescaler.m_scale != 1.0f) ||
			(dst->m_scale != 1.0f && rescaler.m_scale != 1.0f))
			delete dst->m_texture;
		else
			g_gs_device->Recycle(dst->m_texture);

		dst->m_texture = tex;
		dst->m_scale = rescaler.m_scale;
		dst->m_unscaled_size = rescaler.m_new_size;
		dst->m_downscaled = rescaler.m_scale == 1.0f && g_gs_renderer->GetUpscaleMultiplier() > 1.0f;

		if (src && src->m_target && src->m_from_target == dst && src->m_shared_texture)
		{
			src->m_texture = dst->m_texture;
			src->m_scale = dst->m_scale;
		}
	}
	else if (dst->m_scale != rescaler.m_scale)
		rescaler.m_scale = dst->m_scale;

	// Game is changing from 32bit depth to 24bit, meaning any top values in the depth will no longer be valid, I hope no games rely on these values being maintained, else we're screwed.
	if (type == DepthStencil && dst->m_type == DepthStencil && GSLocalMemory::m_psm[dst->m_TEX0.PSM].trbpp == 32 && GSLocalMemory::m_psm[TEX0.PSM].trbpp == 24 && dst->m_alpha_max > 0)
	{
		rescaler.CalcRescale(dst);
		GSTexture* tex = g_gs_device->CreateCompatible(dst->m_texture, rescaler.m_new_scaled_size, false);
		if (!tex)
			return nullptr;
		g_gs_device->StretchRectAuto(dst->m_texture, FullSrcRect, tex, rescaler.m_dRect, Nearest, 32, 24);
		g_gs_device->Recycle(dst->m_texture);

		dst->m_texture = tex;
		dst->m_alpha_min = 0;
		dst->m_alpha_max = 0;
		dst->ResetAlphaKnown(GSAlphaKnownBits::Known::Nothing());
	}
	else if ((used || type == GSTextureCache::DepthStencil) && (std::abs(static_cast<s16>(GSLocalMemory::m_psm[dst->m_TEX0.PSM].bpp - GSLocalMemory::m_psm[TEX0.PSM].bpp)) == 16))
	{
		if (!dst->Update(dst->m_alpha_max <= 128))
			return nullptr;

		const bool scale_down = GSLocalMemory::m_psm[dst->m_TEX0.PSM].bpp > GSLocalMemory::m_psm[TEX0.PSM].bpp;
		bool req_copy = true;
		rescaler.SetNewSize(dst->m_unscaled_size, dst->m_scale);
		rescaler.m_dRect = (GSVector4(dst->m_valid) * GSVector4(dst->m_scale)).ceil();
		GSVector4 source_rect = GSVector4(
			static_cast<float>(dst->m_valid.x) / static_cast<float>(dst->m_unscaled_size.x),
			static_cast<float>(dst->m_valid.y) / static_cast<float>(dst->m_unscaled_size.y),
			static_cast<float>(dst->m_valid.z) / static_cast<float>(dst->m_unscaled_size.x),
			static_cast<float>(dst->m_valid.w) / static_cast<float>(dst->m_unscaled_size.y));
		GSVector4i valid = dst->m_valid;
		if (!is_shuffle || GSLocalMemory::m_psm[dst->m_TEX0.PSM].bpp == 16)
		{
			if (scale_down)
			{
				valid.y *= 2;
				valid.w *= 2;
				rescaler.m_dRect.y *= 2;
				rescaler.m_dRect.w *= 2;

				if (rescaler.m_new_size.y < valid.w)
				{
					rescaler.m_new_size.y = valid.w;
					rescaler.SetNewSize(rescaler.m_new_size, dst->m_scale);
					// Using our resize texture only really works if we're scaling exactly.
					req_copy = source_rect.w != 1.0f;
				}
			}
			else
			{
				rescaler.m_dRect.y /= 2;
				rescaler.m_dRect.w /= 2;
				valid.y /= 2;
				valid.w /= 2;
				req_copy = true;
				/*new_size.y /= 2;
				new_scaled_size.y = new_size.y * dst->m_scale;*/
			}
		}
		if (!is_shuffle)
		{
			GL_INS("TC: Convert to 16bit: %dx%d: %dx%d @ %f -> %dx%d @ %f",
				dst->m_unscaled_size.x, dst->m_unscaled_size.y,
				dst->m_texture->GetWidth(), dst->m_texture->GetHeight(), dst->m_scale,
				rescaler.m_new_scaled_size.x, rescaler.m_new_scaled_size.y, rescaler.m_scale);

			// Transfer ownership only once the target has a replacement.
			const bool keep_old = src && src->m_from_target == dst && SourceSharesTargetTexture(src, dst);
			if (!req_copy)
			{
				if (!dst->ResizeTexture(rescaler.m_new_size.x, rescaler.m_new_size.y, true, true, GSVector4i(rescaler.m_dRect), keep_old))
					return nullptr;
			}
			else
			{
				GSTexture* tex = g_gs_device->CreateCompatible(dst->m_texture, rescaler.m_new_scaled_size, rescaler.m_clear);
				if (!tex)
					return nullptr;

				g_gs_device->StretchRectAuto(dst->m_texture, source_rect, tex, rescaler.m_dRect, Nearest);
				m_target_memory_usage += tex->GetMemUsage();
				if (!keep_old)
				{
					m_target_memory_usage -= dst->m_texture->GetMemUsage();
					g_gs_device->Recycle(dst->m_texture);
				}
				dst->m_texture = tex;
				dst->m_unscaled_size = rescaler.m_new_size;
			}
			if (keep_old)
			{
				src->m_target_direct = false;
				src->m_shared_texture = false;
			}
		}
		dst->m_valid = valid;

		// New format or doing a shuffle to a 32bit target that used to be 16bit
		if ((!is_shuffle && (GSLocalMemory::m_psm[dst->m_TEX0.PSM].bpp != GSLocalMemory::m_psm[TEX0.PSM].bpp || GSLocalMemory::m_psm[dst->m_TEX0.PSM].depth != GSLocalMemory::m_psm[TEX0.PSM].depth)) ||
			(is_shuffle && GSLocalMemory::m_psm[dst->m_TEX0.PSM].bpp == 16))
		{
			if (GSLocalMemory::m_psm[dst->m_TEX0.PSM].depth != GSLocalMemory::m_psm[TEX0.PSM].depth || dst->m_TEX0.TBW != TEX0.TBW)
				dst->m_32_bits_fmt = GSLocalMemory::m_psm[TEX0.PSM].bpp != 16;

			if (!is_shuffle || (is_shuffle && GSLocalMemory::m_psm[dst->m_TEX0.PSM].bpp == 16))
			{
				dst->m_TEX0.PSM = TEX0.PSM;
				dst->m_TEX0.TBW = TEX0.TBW;
			}
		}
		// LEGO Dome Racers does a copy to a target as 8bit in alpha only, this doesn't really work great for us, so let's make it 32bit with invalid RGB.
		else if (dst->m_TEX0.PSM == PSMT8H)
		{
			dst->m_TEX0.PSM = PSMCT32;
			dst->m_valid_rgb = false;
		}
	}

	// If our RGB was invalidated, we need to pull it from depth.
	// Terminator 3 will reuse our dst_matched target with the RGB masked, then later use the full ARGB area, so we need to update the depth.
	const bool preserve_target = preserve_rgb || preserve_alpha;
	const u32 mask = GSLocalMemory::m_psm[TEX0.PSM].fmsk;

	if ((preserve_target || !dst->m_valid.rintersect(draw_rect).eq(dst->m_valid)) &&
		!dst->m_valid_rgb && !FullRectDirty(dst, 0x7) &&
		(GSLocalMemory::m_psm[TEX0.PSM].trbpp < 24 || ((fbmask & 0x00FFFFFFu) != 0x00FFFFFFu)))
	{
		// Neo Contra clears 0x1400 with Z16S, then uses that address to upload C32 frames, this gets confused and makes a mess of it.
		// TODO: Look in to making sure bad format conversions don't happen.
		if (!is_frame)
		{
			GL_CACHE("TC: Attempt to repopulate RGB for %s[%x]", to_string(type), dst->m_TEX0.TBP0);
			for (Target* dst_match : m_dst[1 - type])
			{
				if (dst_match->m_TEX0.TBP0 != dst->m_TEX0.TBP0 || !dst_match->m_valid_rgb)
					continue;

				dst->m_TEX0.TBW = dst_match->m_TEX0.TBW;
				// Force the valid rect to the new size in case of shrinkage.
				dst->m_valid = dst_match->m_valid;
				dst->UpdateValidity(dst_match->m_valid);

				if (type == RenderTarget)
				{
					if (!CopyRGBFromDepthToColor(dst, dst_match))
						return nullptr;
					dst_match->m_valid_rgb = (fbmask & mask) == (mask & 0x00FFFFFFu);
					dst->m_was_dst_matched = true;
				}
				else
				{
					if (!dst->Update())
						return nullptr;
					dst_match->m_valid_rgb &= (fbmask & mask) == (mask & 0x00FFFFFFu);

					if (!dst->ResizeTexture(dst_match->m_unscaled_size.x, dst_match->m_unscaled_size.y))
					{
						// Needed new texture and memory allocation failed.
						return nullptr;
					}

					g_gs_device->StretchRectAuto(dst_match->m_texture, GSVector4(0, 0, 1, 1),
						dst->m_texture, GSVector4(dst->GetUnscaledRect()) * GSVector4(dst->GetScale()),
						Nearest, 32, GSLocalMemory::m_psm[dst->m_TEX0.PSM].trbpp);

					dst_match->m_valid_rgb = !used;
					dst_match->m_was_dst_matched = true;
					dst->m_valid_rgb = true;
					dst->m_32_bits_fmt = dst_match->m_32_bits_fmt;
				}
				break;
			}
		}

		if (!dst->m_valid_rgb && ((fbmask & 0x00FFFFFF) & mask) != (mask & 0x00FFFFFF))
		{
			GL_CACHE("TC: Cannot find RGB target for %s[%x], clearing.", to_string(type), dst->m_TEX0.TBP0);

			// We couldn't get RGB from any depth targets. So clear and preload.
			// Unfortunately, we still have an alpha channel to preserve, and we can't clear RGB...
			// So, create a new target, clear/preload it, and copy RGB in.
			GSTexture* tex = g_gs_device->CreateCompatible(dst->m_texture, true);
			if (!tex)
				return nullptr;

			const bool shared = SourceSharesTargetTexture(src, dst);
			std::swap(dst->m_texture, tex);
			Preload pending;
			const bool loaded = PreloadTarget(TEX0, size, GSVector2i(dst->m_valid.z, dst->m_valid.w), is_frame, preload,
				preserve_target, draw_rect, dst, src, pending);
			if (loaded)
				CommitPreload(dst, src, pending);
			g_gs_device->StretchRectAutoMask(tex, GSVector4::cxpr(0.0f, 0.0f, 1.0f, 1.0f), dst->m_texture,
				GSVector4(dst->m_texture->GetRect()), false, false, false, true);
			if (shared)
				src->m_texture = dst->m_texture;
			g_gs_device->Recycle(tex);
			dst->m_valid_rgb = loaded;
			if (!loaded)
				return nullptr;
		}
	}

	// Drop dirty rect if we're overwriting the whole target.
	if (!preserve_target && draw_rect.rintersect(dst->m_valid).eq(dst->m_valid))
	{
		// Preserve alpha if this is a 32-bit target being used as 24-bit.
		const bool dont_invalidate_alpha = (dst->HasValidAlpha() && (psm_s.fmt == GSLocalMemory::PSM_FMT_24 || (fbmask & 0xFF000000u) != 0));
		if (dont_invalidate_alpha)
		{
			GL_INS("TC: Preserving alpha on 24-bit/masked %s[%x] because it was previously valid.", to_string(type), dst->m_TEX0.TBP0);

			// We can still toss all dirty RGB writes though. Gotta save those uploads.
			if (!dst->m_dirty.empty())
			{
				GL_INS("TC: Clearing RGB dirty list for %s[%x] because we're overwriting the whole target.", to_string(type), dst->m_TEX0.TBP0);
				dst->m_dirty.EditRects([](std::vector<GSDirtyRect>& rects) {
					std::erase_if(rects, [](const GSDirtyRect& d) { return !d.rgba.c.a; });
				}, dst->m_TEX0.PSM, dst->m_TEX0.TBW);
			}
		}
		else
		{
			if (!dst->m_dirty.empty() && bp == dst->m_TEX0.TBP0)
			{
				GL_INS("TC: Clearing dirty list for %s[%x] because we're overwriting the whole target.", to_string(type), dst->m_TEX0.TBP0);
				dst->m_dirty.clear();
			}

			// And invalidate the target, we're drawing over it so we don't care what's there.
			// We can't do this when upscaling: the vertex offset can leave device rows/columns of
			// the target undrawn even though the draw covers every native pixel, so an invalidate
			// leaves the merge sampling whatever the texture pool last left in that allocation.
			// Native (mode 4) is the mode that misses the most: its offset is half a NATIVE pixel,
			// a whole device pixel at 2x, so device row 0 and column 0 are never covered. Clear for
			// every mode except NativeWTexOffset (mode 5), whose offset is half a DEVICE pixel, so
			// row 0 and column 0 are always drawn and the clear would cost those titles for nothing.
			// If a mode-5 hole is ever measured, this is the line that changes.
			GL_INS("TC: Invalidating%s target %s[%x] because it's completely overwritten.", to_string(type),
				(rescaler.m_scale > 1.0f && GSConfig.UserHacks_HalfPixelOffset != GSHalfPixelOffset::NativeWTexOffset) ? "[clearing] " : "", dst->m_TEX0.TBP0);
			if (rescaler.m_scale > 1.0f && GSConfig.UserHacks_HalfPixelOffset != GSHalfPixelOffset::NativeWTexOffset)
			{
				if (dst->m_type == RenderTarget)
					g_gs_device->ClearRenderTarget(dst->m_texture, 0);
				else
					g_gs_device->ClearDepth(dst->m_texture, 0.0f);
			}
			else
			{
				g_gs_device->InvalidateRenderTarget(dst->m_texture);
			}
			dst->m_alpha_rects.Clear();
		}
	}

	return dst;
}

GSTextureCache::Target* GSTextureCache::CreateTarget(GIFRegTEX0 TEX0, const GSVector2i& size, const GSVector2i& valid_size, float scale, int type,
	bool used, u32 fbmask, bool is_frame, bool preload, bool preserve_target, const GSVector4i draw_rect, GSTextureCache::Source* src)
{
	if (type == DepthStencil)
	{
		GL_CACHE("TC: Lookup Target(Depth) %dx%d, miss (0x%x, TBW %d, %s) draw %lld", size.x, size.y, TEX0.TBP0,
			TEX0.TBW, GSUtil::GetPSMName(TEX0.PSM), g_gs_renderer->s_n);
	}
	else
	{
		GL_CACHE("TC: Lookup %s(Color) %dx%d FBMSK %08x, miss (0x%x, TBW %d, %s) draw %lld", is_frame ? "Frame" : "Target",
			size.x, size.y, fbmask, TEX0.TBP0, TEX0.TBW, GSUtil::GetPSMName(TEX0.PSM), g_gs_renderer->s_n);
	}
	// Avoid making garbage targets (usually PCRTC).
	if (GSVector4i::loadh(size).rempty())
		return nullptr;

	Target* dst = Target::Create(TEX0, size.x, size.y, scale, type, true);
	if (!dst) [[unlikely]]
		return nullptr;

	Preload pending;
	if (!PreloadTarget(TEX0, size, valid_size, is_frame, preload, preserve_target, draw_rect, dst, src, pending))
	{
		RemoveTarget(dst);
		return nullptr;
	}
	const bool was_clear = pending.was_clear;

	dst->m_is_frame = is_frame;

	dst->m_used |= used;

	if (!is_frame)
	{
		// Not having this valid could make things explode, but I do enjoy watching the world burn (and this is actually more correct).
		const u32 mask = GSLocalMemory::m_psm[TEX0.PSM].fmsk;
		dst->m_valid_rgb |= GSLocalMemory::m_psm[TEX0.PSM].depth || ((fbmask & 0x00FFFFFF) & mask) != (mask & 0x00FFFFFF) || (dst->m_dirty.GetDirtyChannels() & 0x7);

		// If there is an opposite target without valid RGB, we need to match them up
		auto& rev_list = m_dst[1 - type];
		for (auto j = rev_list.begin(); j != rev_list.end();)
		{
			Target* const rev_t = *j;
			if (rev_t->m_TEX0.TBP0 == dst->m_TEX0.TBP0 && GSLocalMemory::m_psm[rev_t->m_TEX0.PSM].bpp == GSLocalMemory::m_psm[dst->m_TEX0.PSM].bpp)
			{
				if (!rev_t->m_valid_rgb && dst->m_valid_rgb)
					rev_t->m_was_dst_matched = true;

				break;
			}
			++j;
		}

		const int bpp = GSLocalMemory::m_psm[TEX0.PSM].trbpp;

		// If the alpha is masked and preloaded, we need to say it's valid else textures might fail to use the whole texture if RGB is valid.
		if (((fbmask & 0xFF000000) & mask) != (mask & 0xFF000000) && bpp != 24)
		{
			dst->m_valid_alpha_high |= ((~(fbmask & mask) & 0xf0000000) & mask) != 0;
			dst->m_valid_alpha_low |= ((~(fbmask & mask) & 0x0f000000) & mask) != 0;

			if (bpp == 16)
				dst->m_valid_alpha_low = dst->m_valid_alpha_high;
		}
		else if ((dst->m_dirty.GetDirtyChannels() & 0x8) && bpp != 24)
		{
			if (!preload || was_clear)
			{
				dst->m_valid_alpha_high = true;
				dst->m_valid_alpha_low = true;
			}
			else
			{
				std::vector<GSState::GSUploadQueue>::reverse_iterator iter;
				const int start_transfer = g_gs_renderer->s_transfer_n;
				const u32 tex_end = GSLocalMemory::GetUnwrappedEndBlockAddress(TEX0.TBP0, TEX0.TBW, TEX0.PSM, GSVector4i::loadh(size));
				for (iter = GSRendererHW::GetInstance()->m_draw_transfers.rbegin(); iter != GSRendererHW::GetInstance()->m_draw_transfers.rend();)
				{
					const u32 transfer_end = GSLocalMemory::GetUnwrappedEndBlockAddress(iter->blit.DBP, iter->blit.DBW, iter->blit.DPSM, iter->rect);
					// If the format, and location doesn't overlap
					if (TEX0.TBP0 == iter->blit.DBP && GSUtil::HasCompatibleBits(iter->blit.DPSM, TEX0.PSM) && (iter->blit.DBW == dst->m_TEX0.TBW || (transfer_end >= tex_end && (iter->blit.DBW * 64) == iter->rect.z)))
					{
						dst->m_valid_alpha_high |= iter->blit.DPSM != PSMT4HL;
						dst->m_valid_alpha_low |= iter->blit.DPSM != PSMT4HH;
						break;
					}

					if ((start_transfer - iter->draw) > 100)
						break;

					++iter;
				}
			}
		}
		if (was_clear)
		{
			GL_INS("TC: Clear dirty list on new target %x, because it was a zero clear", TEX0.TBP0);
			dst->m_dirty.clear();
		}
	}

	dst->readbacks_since_draw = 0;

	dst->m_last_draw = GSRendererHW::GetInstance()->s_n;

	if (dst->m_dirty.empty() && GSLocalMemory::m_psm[TEX0.PSM].depth == 0 && (GSUtil::GetChannelMask(TEX0.PSM) & 0x8))
		dst->m_rt_alpha_scale = true;
	else
		dst->m_last_draw += 1; // If we preload and it needs to decorrect and we couldn't catch it early, we need to make sure it decorrects the data.

	if (!CombineAlignedInsideTargets(dst, src, &pending))
	{
		RemoveTarget(dst);
		return nullptr;
	}
	CommitPreload(dst, src, pending);

	pxAssert(dst && dst->m_texture && dst->m_scale == scale);
	return dst;
}

void GSTextureCache::CommitPreload(Target* dst, Source* src, Preload& pending)
{
	if (pending.consumed_transfer >= 0)
	{
		auto& transfers = GSRendererHW::GetInstance()->m_draw_transfers;
		transfers.erase(transfers.begin() + pending.consumed_transfer);
	}
	for (auto& suffix : pending.suffixes)
	{
		Target* t = suffix.target;
		InvalidateSourcesFromTarget(t);
		g_gs_device->Recycle(t->m_texture);
		t->m_texture = suffix.texture.release();
		t->SetTBP0(suffix.base);
		const GSVector4i offset = GSVector4i(0, suffix.rows).xyxy();
		t->m_valid = (t->m_valid - offset).max_i32(GSVector4i::zero());
		t->m_drawn_since_read = (t->m_drawn_since_read - offset).max_i32(GSVector4i::zero());
		if (t->m_drawn_since_read.rempty())
			t->m_drawn_since_read = GSVector4i::zero();
		t->m_alpha_rects.Clear();
	}
	// These targets start before dst, so the aligned merge cannot have retired them.
	for (const auto& trim : pending.trims)
	{
		if (trim.valid_only)
			trim.target->m_valid = trim.valid;
		else
			trim.target->ResizeValidity(trim.valid);
	}
	for (auto i : pending.retire)
	{
		Target* old = *i;
		if (src && src->m_from_target == old)
		{
			// Converted sources own their texture. A direct source follows the final allocation.
			if (SourceSharesTargetTexture(src, old))
			{
				const auto offset = pending.source_offset;
				src->m_texture = dst->m_texture;
				const GSVector4i region = src->GetRegionRect();
				if (offset.y)
				{
					src->m_region.ClearY();
					src->m_region.SetY(region.y + offset.y, region.w + offset.y);
				}
				if (offset.x)
				{
					src->m_region.ClearX();
					src->m_region.SetX(region.x + offset.x, region.z + offset.x);
				}
			}
			src->m_from_target = dst;
		}
		InvalidateSourcesFromTarget(old);
		m_dst[old->m_type].erase(i);
		delete old;
	}
}

bool GSTextureCache::PreloadTarget(GIFRegTEX0 TEX0, const GSVector2i& size, const GSVector2i& valid_size, bool is_frame,
	bool preload, bool preserve_target, const GSVector4i draw_rect, Target* dst, GSTextureCache::Source* src, Preload& pending)
{
	const GSLocalMemory::psm_t& psm_s = GSLocalMemory::m_psm[TEX0.PSM];
	const bool supported_fmt = !GSConfig.UserHacks_DisableDepthSupport || psm_s.depth == 0;
	std::optional<bool> hw_clear;
	const bool valid_draw_size = TEX0.TBW > 0 || (psm_s.pgs.x >= size.x && psm_s.pgs.y >= size.y);

	if (valid_draw_size && supported_fmt)
	{
		const GSVector4i newrect = GSVector4i::loadh(size);
		const u32 rect_end = GSLocalMemory::GetUnwrappedEndBlockAddress(TEX0.TBP0, TEX0.TBW, TEX0.PSM, newrect);

		RGBAMask rgba;
		rgba._u32 = GSUtil::GetChannelMask(TEX0.PSM);

		dst->UpdateValidity(GSVector4i::loadh(valid_size));

		if (!is_frame && !preload/* && !(src && src->m_TEX0.TBP0 == dst->m_TEX0.TBP0)*/)
		{
			if ((preserve_target || !draw_rect.eq(GSVector4i::loadh(valid_size))) && GSRendererHW::GetInstance()->m_draw_transfers.size() > 0)
			{
				auto& transfers = GSRendererHW::GetInstance()->m_draw_transfers;
				const int last_draw = transfers.back().draw;
				GSVector4i eerect = GSVector4i::zero();

				for (auto iter = transfers.rbegin(); iter != transfers.rend(); ++iter)
				{
					// Would be nice to make this 100, but B-Boy seems to rely on data uploaded ~200 draws ago. Making it bigger for now to be safe.
					if (last_draw - iter->draw > 500)
						break;

					const u32 transfer_end = GSLocalMemory::GetUnwrappedEndBlockAddress(iter->blit.DBP, iter->blit.DBW, iter->blit.DPSM, iter->rect);
					const u32 transfer_start = GSLocalMemory::GetStartBlockAddress(iter->blit.DBP, iter->blit.DBW, iter->blit.DPSM, iter->rect);
					// If the format, and location doesn't overlap
					if (transfer_end >= TEX0.TBP0 && transfer_start <= rect_end && GSUtil::HasCompatibleBits(iter->blit.DPSM, TEX0.PSM))
					{
						GSVector4i targetr = {};
						const bool can_translate = CanTranslate(iter->blit.DBP, iter->blit.DBW, iter->blit.DPSM, iter->rect, TEX0.TBP0, TEX0.PSM, TEX0.TBW);
						const bool swizzle_match = GSLocalMemory::m_psm[iter->blit.DPSM].depth == GSLocalMemory::m_psm[TEX0.PSM].depth;
						if (can_translate)
						{
							if (swizzle_match)
							{
								targetr = TranslateAlignedRectByPage(dst, iter->blit.DBP, iter->blit.DPSM, iter->blit.DBW, iter->rect, true);
							}
							else
							{
								// If it's not page aligned, grab the whole pages it covers, to be safe.
								GSVector4i new_rect = iter->rect;
								const GSVector2i page_size = GSLocalMemory::m_psm[iter->blit.DPSM].pgs;

								if (GSLocalMemory::m_psm[iter->blit.DPSM].bpp != GSLocalMemory::m_psm[TEX0.PSM].bpp)
								{
									const GSVector2i dst_page_size = GSLocalMemory::m_psm[iter->blit.DPSM].pgs;
									new_rect = GSVector4i(new_rect.x / page_size.x, new_rect.y / page_size.y, (new_rect.z + (page_size.x - 1)) / page_size.x, (new_rect.w + (page_size.y - 1)) / page_size.y);
									new_rect = GSVector4i(new_rect.x * dst_page_size.x, new_rect.y * dst_page_size.y, new_rect.z * dst_page_size.x, new_rect.w * dst_page_size.y);
								}
								else
								{
									new_rect.x &= ~(page_size.x - 1);
									new_rect.y &= ~(page_size.y - 1);
									new_rect.z = (new_rect.z + (page_size.x - 1)) & ~(page_size.x - 1);
									new_rect.w = (new_rect.w + (page_size.y - 1)) & ~(page_size.y - 1);
								}
								targetr = TranslateAlignedRectByPage(dst, iter->blit.DBP & ~((1 << 5) - 1), iter->blit.DPSM, iter->blit.DBW, new_rect, true);
							}
						}
						else
						{
							GSTextureCache::SurfaceOffsetKey sok;
							sok.elems[0].bp = iter->blit.DBP;
							sok.elems[0].bw = iter->blit.DBW;
							sok.elems[0].psm = iter->blit.DPSM;
							sok.elems[0].rect = iter->rect;
							sok.elems[1].bp = TEX0.TBP0;
							sok.elems[1].bw = TEX0.TBW;
							sok.elems[1].psm = TEX0.PSM;
							sok.elems[1].rect = newrect;

							// Calculate the rect offset if the BP doesn't match.
							targetr = (iter->blit.DBP == TEX0.TBP0) ? iter->rect : ComputeSurfaceOffset(sok).b2a_offset;
						}

						if (eerect.rempty())
							eerect = targetr;
						else
							eerect = eerect.runion(targetr);

						const bool transfer_is_clear = iter->transfer_type == GSRendererHW::GetInstance()->EEGS_TransferType::Clear;
						// Later writes might be partial over a previously cleared area. We want to upload in these cases.
						hw_clear = hw_clear.has_value() ? (hw_clear.value() && transfer_is_clear) : transfer_is_clear;

						// When the write covers the entire target, don't bother checking any earlier writes.
						if (iter->blit.DBP <= TEX0.TBP0 && transfer_end >= rect_end)
						{
							// If it was an exact upload then we can assume this the target size.
							if (iter->blit.DBP == TEX0.TBP0 && iter->blit.DBW == TEX0.TBW && iter->blit.DPSM == TEX0.PSM)
								dst->UpdateValidity(iter->rect);

							// Some games clear RT and Z at the same time, only erase if it's specifically this target.
							if (iter->blit.DBP == TEX0.TBP0 && transfer_end == rect_end)
								pending.consumed_transfer = static_cast<int>(iter.base() - transfers.begin()) - 1;

							break;
						}

						if (eerect.rintersect(newrect).eq(newrect))
							break;
					}
				}

				// It's possible some games (like Valkyrie Profile 2) will dirty an area outside of the valid area, which we don't care about.
				eerect = eerect.rintersect(newrect);

				if (!eerect.rempty())
				{
					const GSVector4i save_rect = preserve_target ? newrect : eerect;

					GL_INS("TC: Preloading the RT DATA from updated GS Memory");

					MarkTargetDirty(dst, save_rect, TEX0.PSM, TEX0.TBW, rgba, GSLocalMemory::m_psm[TEX0.PSM].trbpp >= 16);
				}
			}
		}
		else
		{
			if (GSRendererHW::GetInstance()->m_draw_transfers.size() > 0)
			{
				auto& transfers = GSRendererHW::GetInstance()->m_draw_transfers;

				for (auto iter = transfers.rbegin(); iter != transfers.rend(); ++iter)
				{
					if (iter->draw < (GSRendererHW::GetInstance()->s_n - 1))
						break;

					if (iter->transfer_type == GSRendererHW::GetInstance()->EEGS_TransferType::Clear && iter->blit.DBP == TEX0.TBP0 && iter->blit.DBW == TEX0.TBW)
					{
						hw_clear = true;
						pending.consumed_transfer = static_cast<int>(iter.base() - transfers.begin()) - 1;
						break;
					}
				}
			}
			GL_INS("TC: Preloading the RT DATA");

			// Don't set valid here, because we have no guarantee this is the data we want.
			MarkTargetDirty(dst, newrect, TEX0.PSM, TEX0.TBW, rgba, GSLocalMemory::m_psm[TEX0.PSM].trbpp >= 16);
		}
	}

	const GSVector4i dst_valid = dst->m_valid.rempty() ? GSVector4i::loadh(valid_size) : dst->m_valid;
	u32 dst_end_block = GSLocalMemory::GetEndBlockAddress(dst->m_TEX0.TBP0, dst->m_TEX0.TBW, dst->m_TEX0.PSM, dst_valid);
	if (dst_end_block < dst->m_TEX0.TBP0)
		dst_end_block += GS_MAX_BLOCKS;

	// Check all old targets to determine if we can load from them.
	// May remove old targets than can be incorporated into the new one.
	// Removing a target removes the sources made from it, and the draw goes on to read its own source: the target
	// that source was made from is removed here only after the source is moved onto the new target or given the old
	// target's texture.
	const auto source_reads = [src](const Target* t) { return src && src->m_from_target == t; };
	if (psm_s.depth == 0)
	{
		// New target is a color format.
		for (int type = 0; type < 2; type++)
		{
			auto& list = m_dst[type];
			for (auto i = list.begin(); i != list.end();)
			{
				auto j = i;
				Target* old_dst = *j;

				// Don't modify the target we're preloading here.
				if (dst == old_dst)
				{
					i++;
					continue;
				}

				// Make sure there's sufficient compatibility/overlap between the old target and the new target
				// to warrant loading from the old target.
				const u32 old_buffer_width = std::max(1U, old_dst->m_TEX0.TBW);

				if (old_dst->m_TEX0.PSM != dst->m_TEX0.PSM ||
					!old_dst->Overlaps(dst->m_TEX0.TBP0, dst->m_TEX0.TBW, dst->m_TEX0.PSM, dst_valid))
				{
					if (old_dst->m_TEX0.TBP0 == dst->m_TEX0.TBP0 && dst_end_block >= old_dst->EndBlock() && !source_reads(old_dst))
					{
						pending.retire.push_back(j);
						++i;
						continue;
					}
					
					if (old_dst->Overlaps(dst->m_TEX0.TBP0, dst->m_TEX0.TBW, dst->m_TEX0.PSM, dst_valid))
					{
						const GSLocalMemory::psm_t& psm_o = GSLocalMemory::m_psm[old_dst->m_TEX0.PSM];
						if (dst->m_TEX0.TBP0 > old_dst->m_TEX0.TBP0)
						{
							const int block_diff = dst->m_TEX0.TBP0 - old_dst->m_TEX0.TBP0;
							const u32 old_pages_wide = old_buffer_width * 64 / psm_o.pgs.x;
							if ((block_diff % (GS_BLOCKS_PER_PAGE * old_pages_wide)) == 0) // Check for left alignment.
							{
								const int new_height = block_diff / (GS_BLOCKS_PER_PAGE * old_pages_wide) * psm_o.pgs.y;
								pending.trims.push_back({old_dst, GSVector4i(old_dst->m_valid.x, old_dst->m_valid.y, old_dst->m_valid.z, new_height), false});
							}
						}
						else // new target is behind the old one, so need to move the start of the old one to the end block of the new.
						{
							const int block_diff = dst_end_block - old_dst->m_TEX0.TBP0;
							const u32 old_pages_wide = old_buffer_width * 64 / psm_o.pgs.x;

							if (block_diff > 0 && !source_reads(old_dst) && (block_diff % (GS_BLOCKS_PER_PAGE * old_pages_wide)) == 0)
							{
								const int rows = block_diff / (GS_BLOCKS_PER_PAGE * old_pages_wide) * psm_o.pgs.y;
								if (rows >= old_dst->m_valid.w)
								{
									// The draw may already hold a depth attachment.
									if (type == RenderTarget)
										pending.retire.push_back(j);
								}
								else
								{
									// Resolve dirty rows at their original address. Keep the old allocation
									// and its aliases intact until every other merge input has succeeded.
									if (!old_dst->m_dirty.empty() && !old_dst->Update())
										return false;
									const GSVector2i scaled = ScaleRenderTargetSize(old_dst->m_unscaled_size, old_dst->m_scale);
									GSDevice::RecycledTexture tex(g_gs_device->CreateCompatible(old_dst->m_texture, scaled, true));
									if (!tex)
										return false;
									const int y = ScaleNativeToDevice(rows, old_dst->m_scale);
									g_gs_device->CopyRect(old_dst->m_texture, tex.get(), GSVector4i(0, y, scaled.x, scaled.y), 0, 0);
									pending.suffixes.push_back({old_dst, std::move(tex), dst_end_block, rows});
								}
							}
						}
					}
					i++;
					continue;
				}

				const int page_diff = std::abs(static_cast<int>(old_dst->m_TEX0.TBP0 - dst->m_TEX0.TBP0)) >> 5;
				const u32 new_buffer_width = std::max(1U, dst->m_TEX0.TBW);

				// Handle cases where the buffer widths don't match.
				if (new_buffer_width != old_buffer_width)
				{
					i++;

					// Probably best we don't poke the beast if it's being used as the current source.
					if (src && src->m_target_direct && src->m_from_target == old_dst)
						continue;

					// Check if the new target points to the left edge of the old target and try to resize the old target.
					if (dst->m_TEX0.TBP0 > old_dst->m_TEX0.TBP0 && dst_end_block >= old_dst->UnwrappedEndBlock())
					{
						const int block_diff = dst->m_TEX0.TBP0 - old_dst->m_TEX0.TBP0;
						const u32 old_pages_wide = old_buffer_width * 64 / psm_s.pgs.x;
						if ((block_diff % (32 * old_pages_wide)) == 0) // Check for left alignment.
						{
							const int new_height = block_diff / (GS_BLOCKS_PER_PAGE * old_pages_wide) * psm_s.pgs.y;
							const GSVector4i valid = old_dst->m_valid.rintersect(GSVector4i(0, 0, old_dst->GetUnscaledWidth(), new_height));
							if (valid.rempty() && !source_reads(old_dst))
								pending.retire.push_back(j);
							else
								pending.trims.push_back({old_dst, valid, true});
						}
						continue;
					}

					// Check if this got messed with at some point, if it did just nuke it.
					if (!preserve_target && old_dst->m_age > 0 && !source_reads(old_dst))
					{
						pending.retire.push_back(j);
					}

					continue;
				}

				// Old and new buffer widths are identical at this point.
				// Determine whether we can merge the two targets in some way or discard the old target.

				// If the two targets are misaligned, it's likely a relocation, so we can just kill the old target.
				// Kill targets that are overlapping new targets, but ignore the copy if the old target is dirty because we favour GS memory.
				const u32 horizontal_page_offset_start = page_diff % new_buffer_width;
				const u32 horizontal_page_offset_end = horizontal_page_offset_start + (draw_rect.width() / psm_s.pgs.x);
				if (horizontal_page_offset_start > 0 && horizontal_page_offset_end > new_buffer_width && !old_dst->m_dirty.empty())
				{
					if (source_reads(old_dst))
					{
						i++;
						continue;
					}

					pending.retire.push_back(j);
					++i;

					continue;
				}

				// Could be overwriting a double buffer, so if it's the second half of it, just reduce the size down to half.
				// Don't split/resize buffer when TBW is 0, textures wrap within a single page.
				const u32 old_midpoint = (((old_dst->UnwrappedEndBlock() + 1) - old_dst->m_TEX0.TBP0) >> 1) + old_dst->m_TEX0.TBP0;
				if (dst->m_TEX0.TBP0 == old_midpoint && dst->m_TEX0.TBW == old_dst->m_TEX0.TBW && dst->m_TEX0.TBW != 0)
				{
					GSVector4i new_valid = old_dst->m_valid;
					new_valid.w /= 2;
					if (preserve_target && old_dst->m_scale == dst->m_scale && dst->m_type == old_dst->m_type && !new_valid.rcontains(old_dst->m_drawn_since_read))
					{
						// Clamp the copy inside the source and destination.
						// Left truncating on purpose, unlike the other native-to-device conversions in this
						// file: copy_rect is scaled here but then used in BOTH spaces below - as a device rect
						// for the CopyRect, and as an unscaled rect against m_dirty, m_valid and
						// MarkTargetDirty, which are all native. The two only agree at 1x. Rounding it one
						// way or the other does not settle which space it is in, so changing it here would
						// move the native uses for no stated reason. The unit mismatch is the finding; fix
						// that first, then this line follows from whichever space survives.
						const GSVector4i copy_rect = GSVector4i(GSVector4((new_valid + GSVector4i(0, new_valid.w).xyxy()).rintersect(old_dst->m_drawn_since_read).rintersect(GSVector4i(0, 0, dst->m_unscaled_size.x, new_valid.w + dst->m_unscaled_size.y))) * dst->m_scale);
						// Copy over the double buffer data, in case we need it.
						// Clear the dirty first
						bool copy_target = true;

						if (!old_dst->m_dirty.empty())
						{
							const GSVector4i old_dirty = old_dst->m_dirty.GetTotalRect(old_dst->m_TEX0, old_dst->m_unscaled_size);
							if (copy_rect.rintersect(old_dirty).eq(copy_rect))
							{
								copy_target = false;
								// This might do nothing, but no point in copying from the target if this area is completel dirty.
								RGBAMask rgba;
								rgba._u32 = GSUtil::GetChannelMask(dst->m_TEX0.PSM);
								MarkTargetDirty(dst, copy_rect - GSVector4i(0, new_valid.w).xyxy(), dst->m_TEX0.PSM, dst->m_TEX0.TBW, rgba, GSLocalMemory::m_psm[dst->m_TEX0.PSM].trbpp >= 16);
							}
						}

						if (copy_target)
						{
							// Copy over the double buffer data, in case we need it.
							// Clear the dirty first
							if (!UpdateMergeInput(old_dst, src))
								return false;

							if (dst->m_valid.rintersect(copy_rect - GSVector4i(0, new_valid.w).xyxy()).eq(dst->m_valid))
								dst->m_dirty.clear();
							else if (!dst->Update())
								return false;

							dst->m_valid_rgb = old_dst->m_valid_rgb;
							dst->m_valid_alpha_low = old_dst->m_valid_alpha_low;
							dst->m_valid_alpha_high = old_dst->m_valid_alpha_high;
							dst->m_alpha_max = old_dst->m_alpha_max;
							dst->m_alpha_min = old_dst->m_alpha_min;
							dst->ResetAlphaKnown(GSAlphaKnownBits::Known::Nothing());
							dst->m_rt_alpha_scale = old_dst->m_rt_alpha_scale;

							g_gs_device->CopyRect(old_dst->m_texture, dst->m_texture, copy_rect, 0, 0);
						}
					}
					GL_INS("TC: RT resize buffer for FBP 0x%x, %dx%d => %d,%d", old_dst->m_TEX0.TBP0, old_dst->m_valid.width(), old_dst->m_valid.height(), new_valid.width(), new_valid.height());
					old_dst->ResizeValidity(new_valid);
					pending.was_clear = hw_clear.value_or(false);
					return true;
				}
				
				// The new texture is behind it but engulfs the whole thing, shrink the new target so it grows in the HW Draw resize.
				if (dst->m_TEX0.TBP0 < old_dst->m_TEX0.TBP0 && dst_end_block > old_dst->m_TEX0.TBP0)
				{
					const int old_pages = ((old_dst->UnwrappedEndBlock() + 1) - old_dst->m_TEX0.TBP0) >> 5;
					const int overlapping_pages = std::min(old_pages, static_cast<int>(dst_end_block - old_dst->m_TEX0.TBP0) >> 5);
					const int overlapping_pages_height = ((overlapping_pages + (new_buffer_width - 1)) / new_buffer_width) * GSLocalMemory::m_psm[old_dst->m_TEX0.PSM].pgs.y;

					if (overlapping_pages_height == 0 || (overlapping_pages % new_buffer_width))
					{
						// No overlap top copy or the widths don't match.
						i++;
						continue;
					}

					const int dst_offset_height = ((page_diff / new_buffer_width) * GSLocalMemory::m_psm[old_dst->m_TEX0.PSM].pgs.y);
					const int texture_height = (dst->m_TEX0.TBW == old_dst->m_TEX0.TBW) ? (dst_offset_height + old_dst->m_valid.w) : (dst_offset_height + overlapping_pages_height);

					if (texture_height > dst->m_unscaled_size.y && !dst->ResizeTexture(dst->m_unscaled_size.x, texture_height, true))
					{
						return false;
					}

					const int dst_offset_width = (page_diff % new_buffer_width) * GSLocalMemory::m_psm[old_dst->m_TEX0.PSM].pgs.x;
					const int dst_offset_scaled_width = ScaleNativeToDevice(dst_offset_width, dst->m_scale);
					const int dst_offset_scaled_height = ScaleNativeToDevice(dst_offset_height, dst->m_scale);
					const GSVector4i dst_rect_scale = GSVector4i(old_dst->m_valid.x, dst_offset_height, old_dst->m_valid.z, texture_height);

					if (((!hw_clear && (preserve_target || preload)) || dst_rect_scale.rintersect(draw_rect).rempty()) && dst->GetScale() == old_dst->GetScale())
					{
						int copy_width = ((old_dst->m_texture->GetWidth()) > (dst->m_texture->GetWidth()) ? (dst->m_texture->GetWidth()) : old_dst->m_texture->GetWidth()) - dst_offset_scaled_width;
						// The old target's rows from native 0 land at native dst_offset_height in the new one.
						// Copy what both of those native spans own on the device grid, as a move does.
						const int copy_rows = texture_height - dst_offset_height;
						int copy_height = std::min(ScaleNativeSpanToDevice(0, copy_rows, old_dst->m_scale),
							ScaleNativeSpanToDevice(dst_offset_height, copy_rows, dst->m_scale));

						GL_INS("TC: RT double buffer copy from FBP 0x%x, %dx%d => %d,%d", old_dst->m_TEX0.TBP0, copy_width, copy_height, 0, dst_offset_scaled_height);

						// Clear the dirty first
						if (!UpdateMergeInput(old_dst, src) || !dst->Update())
							return false;

						dst->m_valid_rgb |= old_dst->m_valid_rgb;
						dst->m_valid_alpha_low |= old_dst->m_valid_alpha_low;
						dst->m_valid_alpha_high |= old_dst->m_valid_alpha_high;

						// Clamp it if it gets too small, shouldn't happen but stranger things have happened.
						if (copy_width < 0)
						{
							copy_width = 0;
						}

						// Invalidate has been moved to after DrawPrims(), because we might kill the current sources' backing.
						if (!old_dst->m_valid_rgb || !(old_dst->m_valid_alpha_high || old_dst->m_valid_alpha_low) || old_dst->m_scale != dst->m_scale)
						{
							const GSVector4 src_rect = GSVector4(0, 0, copy_width, copy_height) / (GSVector4(old_dst->m_texture->GetSize()).xyxy());
							const GSVector4 dst_rect = GSVector4(dst_offset_scaled_width, dst_offset_scaled_height, dst_offset_scaled_width + copy_width, dst_offset_scaled_height + copy_height);
							g_gs_device->StretchRectAutoMask(old_dst->m_texture, src_rect, dst->m_texture, dst_rect, old_dst->m_valid_rgb, old_dst->m_valid_rgb, old_dst->m_valid_rgb, old_dst->m_valid_alpha_high || old_dst->m_valid_alpha_low);
						}
						else
						{
							// The bound being protected is the destination texture, which was allocated at
							// ceil(unscaled * scale) per axis. Recomputing it with a truncating multiply put the
							// clamp a pixel inside the real texture at a fractional scale.
							const int dst_scaled_width = ScaleNativeToDevice(dst->m_unscaled_size.x, dst->m_scale);
							const int dst_scaled_height = ScaleNativeToDevice(dst->m_unscaled_size.y, dst->m_scale);
							if ((copy_width + dst_offset_scaled_width) > dst_scaled_width || (copy_height + dst_offset_scaled_height) > dst_scaled_height)
							{
								copy_width = std::min(copy_width, dst_scaled_width - dst_offset_scaled_width);
								copy_height = std::min(copy_height, dst_scaled_height - dst_offset_scaled_height);
							}

							g_gs_device->CopyRect(old_dst->m_texture, dst->m_texture, GSVector4i(0, 0, copy_width, copy_height), dst_offset_scaled_width, dst_offset_scaled_height);
							dst->m_alpha_rects.Clear();
						}
					}

					if (source_reads(old_dst))
						pending.source_offset = GSVector2i(dst_offset_width, dst_offset_height);
					pending.retire.push_back(j);
					++i;
					continue;
				}

				// No cases matched.
				i++;
			}
		}
	}
	else
	{
		// Handle new target being a depth format.
		for (int type = 0; type < 2; type++)
		{
			auto& list = m_dst[type];
			for (auto i = list.begin(); i != list.end();)
			{
				auto j = i;
				Target* old_dst = *j;
				if (old_dst != dst && old_dst->Overlaps(dst->m_TEX0.TBP0, dst->m_TEX0.TBW, dst->m_TEX0.PSM, dst_valid) && GSUtil::HasSharedBits(dst->m_TEX0.PSM, old_dst->m_TEX0.PSM))
				{
					if (dst->m_TEX0.TBP0 > old_dst->m_TEX0.TBP0 && dst->m_TEX0.TBW == old_dst->m_TEX0.TBW &&
						((((dst->m_TEX0.TBP0 - old_dst->m_TEX0.TBP0) >> 5) % std::max(old_dst->m_TEX0.TBW, 1U)) + (dst_valid.z / 64)) <= dst->m_TEX0.TBW)
					{
						// Probably a render target which was previously a Z.
						if (GSConfig.UserHacks_TextureInsideRt >= GSTextureInRtMode::InsideTargets && old_dst->Inside(dst->m_TEX0.TBP0, dst->m_TEX0.TBW, dst->m_TEX0.PSM, dst->m_valid) &&
							GSLocalMemory::m_psm[old_dst->m_TEX0.PSM].bpp == GSLocalMemory::m_psm[dst->m_TEX0.PSM].bpp)
						{
							dst->SetTBP0(old_dst->m_TEX0.TBP0);
							dst->m_valid = old_dst->m_valid;
							dst->m_drawn_since_read = old_dst->m_drawn_since_read;
							dst->SetEndBlock(old_dst->EndBlock());
							dst->m_valid_rgb = true;
							old_dst->m_valid_rgb = false;
							old_dst->m_was_dst_matched = true;

							dst->ResizeTexture(old_dst->m_unscaled_size.x, old_dst->m_unscaled_size.y);

							const u32 dst_bpp = GSLocalMemory::m_psm[dst->m_TEX0.PSM].trbpp;
							const u32 src_bpp = (dst_bpp == 16) ? 16 : 32;
							g_gs_device->StretchRectAuto(old_dst->m_texture, GSVector4(0, 0, 1, 1),
								dst->m_texture, GSVector4(old_dst->GetUnscaledRect()) * GSVector4(dst->GetScale()), Nearest, src_bpp, dst_bpp);

							break;
						}
						else
						{
							const int height_adjust = (((dst->m_TEX0.TBP0 - old_dst->m_TEX0.TBP0) >> 5) / std::max(old_dst->m_TEX0.TBW, 1U)) * GSLocalMemory::m_psm[old_dst->m_TEX0.PSM].pgs.y;

							old_dst->m_valid.w = std::min(height_adjust, old_dst->m_valid.w);
							old_dst->ResizeValidity(old_dst->m_valid);
						}
					}
					else if (dst->m_TEX0.TBP0 < old_dst->m_TEX0.TBP0 && (((old_dst->m_TEX0.TBP0 - dst->m_TEX0.TBP0) >> 5) % std::max(old_dst->m_TEX0.TBW, 1U)) == 0)
					{
						if (GSUtil::GetChannelMask(dst->m_TEX0.PSM) == 0x7 && (old_dst->m_valid_alpha_high || old_dst->m_valid_alpha_low))
						{
							if (GSLocalMemory::m_psm[dst->m_TEX0.PSM].depth == GSLocalMemory::m_psm[old_dst->m_TEX0.PSM].depth)
								old_dst->m_valid_rgb = false;

							i++;
							continue;
						}

						const int height_adjust = ((((dst_end_block + 31) - old_dst->m_TEX0.TBP0) >> 5) / std::max(old_dst->m_TEX0.TBW, 1U)) * GSLocalMemory::m_psm[old_dst->m_TEX0.PSM].pgs.y;

						// If it's only a partial overlap, we don't want to change the TBP, it needs to be on a page boundary, we can just lump it.
						const GSVector4i dst_valid_rounded = GSVector4i(dst_valid.x, dst_valid.y, dst_valid.z, dst_valid.w & ~(GSLocalMemory::m_psm[dst->m_TEX0.PSM].pgs.y - 1));
						const u32 dst_end_block_rounded = GSLocalMemory::GetEndBlockAddress(dst->m_TEX0.TBP0, dst->m_TEX0.TBW, dst->m_TEX0.PSM, dst_valid_rounded) + 1;
						bool delete_target = (static_cast<int>(dst_end_block_rounded - old_dst->m_TEX0.TBP0) / 16) >= 1;

						if (height_adjust < old_dst->m_unscaled_size.y && delete_target)
						{
							old_dst->SetTBP0(GSLocalMemory::GetStartBlockAddress(old_dst->m_TEX0.TBP0, old_dst->m_TEX0.TBW, old_dst->m_TEX0.PSM, GSVector4i(0, height_adjust, old_dst->m_valid.z, old_dst->m_valid.w)));
							old_dst->m_valid.w -= height_adjust;
							old_dst->ResizeValidity(old_dst->m_valid);

							if (!old_dst->m_valid.rempty())
							{
								delete_target = false;
								if (GSTexture* tex = g_gs_device->CreateCompatible(old_dst->m_texture, true))
								{
									// Same shape as the preload copy above: the rows from native row height_adjust
									// down survive, and that row starts at device row ceil(height_adjust * scale).
									g_gs_device->CopyRect(old_dst->m_texture, tex, GSVector4i(0, ScaleNativeToDevice(height_adjust, old_dst->m_scale), old_dst->m_texture->GetWidth(), old_dst->m_texture->GetHeight()), 0, 0);
									// The draw's source keeps the old texture when it shares it.
									if (!source_reads(old_dst) || !SourceTakesTargetTexture(src, old_dst))
										g_gs_device->Recycle(old_dst->m_texture);
									old_dst->m_texture = tex;
								}
							}
						}
						
						if (delete_target)
						{
							InvalidateSourcesFromTarget(old_dst, src);
							i = list.erase(j);
							delete old_dst;
							continue;
						}
					}
				}
				i++;
			}
		}
	}

	pending.was_clear = hw_clear.value_or(false);
	return true;
}

GSTextureCache::Target* GSTextureCache::LookupDisplayTarget(GIFRegTEX0 TEX0, const GSVector2i& size, float scale, bool is_feedback)
{
	const u32 bp = TEX0.TBP0;

	Target* dst = nullptr;
	auto* list = &m_dst[RenderTarget];

	// Let's try to find a perfect frame that contains valid data
	for (auto i = list->begin(); i != list->end(); ++i)
	{
		Target* t = *i;

		// Only checks that the texure starts at the requested bp, size isn't considered.
		if (bp == t->m_TEX0.TBP0 && t->EndBlock() >= bp)
		{
			if (TEX0.TBW != t->m_TEX0.TBW && t->m_TEX0.TBW > 1 && t->m_age > 0)
			{
				// If frame is old and dirty, probably modified by the EE, so kill the wrong dimension version.
				if (!t->m_dirty.empty())
				{
					const GSVector4i dirty_rect = t->m_dirty.GetTotalRect(t->m_TEX0, t->m_unscaled_size);
					// It's dirty with the data we want at the right width, so just change it to that.
					// Prince of Persia - Sands of Time
					if (GSDirtyRect single; t->m_dirty.Single(&single) && single.bw == TEX0.TBW)
					{
						t->m_TEX0.TBW = TEX0.TBW;
						t->m_valid = dirty_rect;
						t->SetEndBlock(GSLocalMemory::GetEndBlockAddress(t->m_TEX0.TBP0, t->m_TEX0.TBW, t->m_TEX0.PSM, t->m_valid));
						t->m_drawn_since_read = GSVector4i::zero();
					}
					else
					{
						DevCon.Warning("Wanted %x psm %x bw %x, got %x psm %x bw %x, deleting", TEX0.TBP0, TEX0.PSM, TEX0.TBW, t->m_TEX0.TBP0, t->m_TEX0.PSM, t->m_TEX0.TBW);
						InvalidateSourcesFromTarget(t);
						i = list->erase(i);
						delete t;
						continue;
					}
				}
			}
			dst = t;
			GL_CACHE("TC: Lookup Frame %dx%d, perfect hit: (0x%x -> 0x%x %s)", size.x, size.y, bp, t->EndBlock(), GSUtil::GetPSMName(TEX0.PSM));
			if (size.x > 0 || size.y > 0)
				ScaleTargetForDisplay(dst, TEX0, size.x, size.y);

			break;
		}
	}

	// 2nd try ! Try to find a frame at the requested bp -> bp + size is inside of (or equal to)
	if (!dst)
	{
		for (auto i = list->begin(); i != list->end(); ++i)
		{
			Target* t = *i;
			const u32 end_block = GSLocalMemory::GetEndBlockAddress(bp, TEX0.TBW, TEX0.PSM, GSVector4i(0, size.y, size.x, size.y + 1));
			const u32 bp_adj = (end_block < t->m_TEX0.TBP0 && t->UnwrappedEndBlock() > GS_MAX_BLOCKS) ? (bp + GS_MAX_BLOCKS) : bp;
			const bool half_buffer_match = GSConfig.UserHacks_TextureInsideRt >= GSTextureInRtMode::InsideTargets && TEX0.TBW == t->m_TEX0.TBW && TEX0.PSM == t->m_TEX0.PSM &&
				bp == GSLocalMemory::GetStartBlockAddress(t->m_TEX0.TBP0, t->m_TEX0.TBW, t->m_TEX0.PSM, GSVector4i(0, size.y, size.x, size.y + 1));
			// Make sure the target is inside the texture
			if (t->m_TEX0.TBP0 <= bp_adj && bp_adj <= t->UnwrappedEndBlock() && (half_buffer_match || t->Inside(bp_adj, TEX0.TBW, TEX0.PSM, GSVector4i::loadh(size))))
			{
				if (dst && (GSRendererHW::GetInstance()->s_n - dst->m_last_draw) < (GSRendererHW::GetInstance()->s_n - t->m_last_draw))
					continue;

				if (TEX0.TBW != t->m_TEX0.TBW && t->m_TEX0.TBW > 1 && t->m_age > 0)
				{
					// If frame is old and dirty, probably modified by the EE, so kill the wrong dimension version.
					if (!t->m_dirty.empty())
					{
						DevCon.Warning("2 Wanted %x psm %x bw %x, got %x psm %x bw %x, deleting", TEX0.TBP0, TEX0.PSM, TEX0.TBW, t->m_TEX0.TBP0, t->m_TEX0.PSM, t->m_TEX0.TBW);
						InvalidateSourcesFromTarget(t);
						i = list->erase(i);
						delete t;
						continue;
					}
				}

				dst = t;
				GL_CACHE("TC: Lookup Frame %dx%d, inclusive hit: (0x%x, took 0x%x -> 0x%x %s)", size.x, size.y, bp, t->m_TEX0.TBP0, t->EndBlock(), GSUtil::GetPSMName(TEX0.PSM));

				if (size.x > 0 || size.y > 0)
					ScaleTargetForDisplay(dst, TEX0, size.x, size.y);

				continue;
			}
		}
	}

	// 3rd try ! Try to find a frame that doesn't contain valid data (honestly I'm not sure we need to do it)
	if (!dst)
	{
		for (auto i = list->begin(); i != list->end(); ++i)
		{
			Target* t = *i;
			if (bp == t->m_TEX0.TBP0 && TEX0.TBW == t->m_TEX0.TBW)
			{
				if (TEX0.TBW != t->m_TEX0.TBW && t->m_TEX0.TBW > 1 && t->m_age > 0)
				{
					// If frame is old and dirty, probably modified by the EE, so kill the wrong dimension version.
					if (!t->m_dirty.empty())
					{
						DevCon.Warning("3 Wanted %x psm %x bw %x, got %x psm %x bw %x, deleting", TEX0.TBP0, TEX0.PSM, TEX0.TBW, t->m_TEX0.TBP0, t->m_TEX0.PSM, t->m_TEX0.TBW);
						InvalidateSourcesFromTarget(t);
						i = list->erase(i);
						delete t;
						continue;
					}
				}

				dst = t;
				GL_CACHE("TC: Lookup Frame %dx%d, empty hit: (0x%x -> 0x%x %s)", size.x, size.y, bp, t->EndBlock(), GSUtil::GetPSMName(TEX0.PSM));
				break;
			}
		}
	}

	if (dst)
	{
		RescaleHelper rescaler(size, scale);
		dst = ProcessTargetAfterLookup(rescaler, dst, TEX0, size, RenderTarget, true, 0, true, GSConfig.PreloadFrameWithGSData);
		if (!dst)
			return nullptr;

		// Something the renderer drew is on screen from here on, so the cold-start rule below
		// is done: a later display that finds nothing means the game has not produced that
		// buffer yet, not that the picture is sitting in local memory.
		if (!is_feedback)
			m_no_display_hit_since_purge = false;

		return dst;
	}

	// Didn't find a target, check if the frame was uploaded.

	bool can_create = is_feedback;
	bool refused_by_transfer = false;
	bool exact_match = false;
	u32 exact_match_psm = 0;
	GSVector2i new_size = size;

	if (!is_feedback && GSRendererHW::GetInstance()->m_draw_transfers.size() > 0)
	{
		const GSVector4i newrect = GSVector4i::loadh(size);
		const u32 rect_end = GSLocalMemory::GetUnwrappedEndBlockAddress(TEX0.TBP0, TEX0.TBW, TEX0.PSM, newrect);

		std::vector<GSState::GSUploadQueue>::reverse_iterator iter;
		GSVector4i eerect = GSVector4i::zero();
		const u64 last_draw = GSRendererHW::GetInstance()->m_draw_transfers.back().draw;

		for (iter = GSRendererHW::GetInstance()->m_draw_transfers.rbegin(); iter != GSRendererHW::GetInstance()->m_draw_transfers.rend();)
		{
			// Would be nice to make this 100, but B-Boy seems to rely on data uploaded ~200 draws ago. Making it bigger for now to be safe.
			if (last_draw - iter->draw > 500)
				break;

			const u32 transfer_end = GSLocalMemory::GetUnwrappedEndBlockAddress(iter->blit.DBP, iter->blit.DBW, iter->blit.DPSM, iter->rect);

			// If the format, and location doesn't overlap
			if (transfer_end >= TEX0.TBP0 && iter->blit.DBP <= rect_end && GSUtil::HasCompatibleBits(iter->blit.DPSM, TEX0.PSM))
			{
				const GSVector4i targetr = iter->rect;

				if (eerect.rempty())
					eerect = targetr;
				else
					eerect = eerect.runion(targetr);

				if (iter->transfer_type == GSRendererHW::GetInstance()->EEGS_TransferType::Clear && iter->draw == last_draw)
				{
					can_create = false;
					refused_by_transfer = true;
					break;
				}

				if (iter->blit.DBP == TEX0.TBP0 && transfer_end == rect_end)
				{
					exact_match = true;
					exact_match_psm = iter->blit.DPSM;
					iter = std::vector<GSState::GSUploadQueue>::reverse_iterator(GSRendererHW::GetInstance()->m_draw_transfers.erase(iter.base() - 1));
				}
				// Double buffers, usually FMV's, if checking for the upper buffer, creating another target could mess things up.
				else if (GSLocalMemory::GetStartBlockAddress(iter->blit.DBP, iter->blit.DBW, iter->blit.DPSM, iter->rect) <= TEX0.TBP0 && transfer_end >= rect_end && iter->rect.width() == size.x)
				{
					GSTextureCache::Target* tgt = g_texture_cache->GetExactTarget(iter->blit.DBP, iter->blit.DBW, GSTextureCache::RenderTarget, iter->blit.DBP + 1);

					if (tgt) // Make this target bigger.
					{
						RGBAMask mask;
						mask._u32 = GSUtil::GetChannelMask(iter->blit.DPSM);
						tgt->UpdateValidity(iter->rect, true);
						new_size.y = iter->rect.w;
						tgt->ResizeTexture(new_size.x, new_size.y);
						MarkTargetDirty(tgt, iter->rect, iter->blit.DPSM, iter->blit.DBW, mask, false);
						return tgt->Update() ? tgt : nullptr;
					}
				}

				// In theory it might not be a full rect, but it should be enough to display *something*.
				// It's also possible we haven't saved enough of the transfers to fill the rect if the game draws the picture in lots of small transfers.
				can_create = true;
				break;
			}
			else
				++iter;
		}
	}

	// Nothing above found a target or an upload to build one from. Normally that means the game
	// has not produced this frame yet and there is nothing to show. Before the first display hit
	// since a renderer reset it means the opposite: the reset came with local memory being
	// replaced wholesale (savestate or GS-dump load), and nothing the renderer has drawn has reached the
	// screen yet, so the buffer the CRTC is pointing at was filled before the snapshot and lives
	// only in local memory. Only a frame target preloaded from it can present it. Double-buffered
	// games hit this on the first pass over a dump: the buffer shown at the first vsync was drawn
	// before the capture started, while the draws that have run since went to the other buffer.
	// A transfer that just cleared the area is left alone -- that is a decision about this frame,
	// not an absence of one.
	if (!can_create && !refused_by_transfer && !is_feedback && m_no_display_hit_since_purge)
		can_create = true;

	if (can_create)
	{
		Target* tgt = CreateTarget(TEX0, new_size, new_size, scale, RenderTarget, true, 0, true);
		if (tgt && exact_match)
		{
			// Exact match, so it's likely that the game uploaded the whole frame to memory.
			// Since we will be loading this from memory, flag the data as valid.
			// Needed in case the game draws on top of the frame (e.g. for a pause screen) to prevent
			// the loaded data from being nuked because it's assumed to be invalid.
			const u32 channel_mask = GSUtil::GetChannelMask(exact_match_psm);
			if (channel_mask & 7)
			{
				tgt->m_valid_rgb = true;
			}
			if (channel_mask & 8)
			{
				tgt->m_valid_alpha_low = true;
				tgt->m_valid_alpha_high = true;
			}
		}
		return tgt;
	}
	else
	{
		return nullptr;
	}

	if (dst)
	{
		dst->m_used = true;
		dst->readbacks_since_draw = 0;

		pxAssert(dst->m_texture && dst->m_scale == scale);
	}

	return dst;
}

void GSTextureCache::Target::ScaleRTAlpha()
{
	if (!m_rt_alpha_scale && m_type == RenderTarget)
	{
		if (m_alpha_max > 0)
		{
			const GSVector2i rtsize(m_texture->GetSize());
			// Ceil, like every other native-to-device rect in the cache: truncating the far edge left
			// the last device column and row of the valid area un-corrected at a fractional scale.
			const GSVector4i valid_rect = GSVector4i((GSVector4(m_valid) * GSVector4(m_scale)).ceil());
			GL_PUSH("TC: ScaleRTAlpha(valid=(%dx%d %d,%d=>%d,%d))", m_valid.width(), m_valid.height(), m_valid.x, m_valid.y, m_valid.z, m_valid.w);

			if (GSTexture* temp_rt = g_gs_device->CreateCompatible(m_texture, rtsize, !GSVector4i::loadh(rtsize).eq(valid_rect)))
			{
				// Only copy up the valid area, since there's no point in "correcting" nothing.
				const GSVector4 dRect(m_texture->GetRect().rintersect(valid_rect));
				const GSVector4 sRect = dRect / GSVector4(rtsize.x, rtsize.y).xyxy();
				g_gs_device->StretchRect(m_texture, sRect, temp_rt, dRect, ShaderConvert::RTA_CORRECTION, Nearest);
				g_gs_device->Recycle(m_texture);
				const GSAlphaKnownRects::Key old_key = AlphaRectsKey();
				m_texture = temp_rt;
				// The conversion keeps alpha values, over the valid area it copies.
				m_alpha_rects.Moved(old_key, AlphaRectsKey(), m_valid);
			}
		}

		m_rt_alpha_scale = true;
	}
}

bool GSTextureCache::Target::UnscaleRTAlpha()
{
	if (m_rt_alpha_scale && m_type == RenderTarget)
	{
		if (m_alpha_max > 0)
		{
			const GSVector2i rtsize(m_texture->GetSize());
			// Ceil, for the same reason as ScaleRTAlpha above.
			const GSVector4i valid_rect = GSVector4i((GSVector4(m_valid) * GSVector4(m_scale)).ceil());
			GL_PUSH("TC: UnscaleRTAlpha(valid=(%dx%d %d,%d=>%d,%d))", valid_rect.width(), valid_rect.height(), valid_rect.x, valid_rect.y, valid_rect.z, valid_rect.w);

			if (GSTexture* temp_rt = g_gs_device->CreateCompatible(m_texture, rtsize, !GSVector4i::loadh(rtsize).eq(valid_rect)))
			{
				// Only copy up the valid area, since there's no point in "correcting" nothing.
				const GSVector4 dRect(m_texture->GetRect().rintersect(valid_rect));
				const GSVector4 sRect = dRect / GSVector4(rtsize.x, rtsize.y).xyxy();
				g_gs_device->StretchRect(m_texture, sRect, temp_rt, dRect, ShaderConvert::RTA_DECORRECTION, Nearest);
				g_gs_device->Recycle(m_texture);
				const GSAlphaKnownRects::Key old_key = AlphaRectsKey();
				m_texture = temp_rt;
				// The conversion keeps alpha values, over the valid area it copies.
				m_alpha_rects.Moved(old_key, AlphaRectsKey(), m_valid);
			}
			else
			{
				return false;
			}
		}

		m_rt_alpha_scale = false;
	}
	return true;
}

void GSTextureCache::ScaleTargetForDisplay(Target* t, const GIFRegTEX0& dispfb, int real_w, int real_h)
{
	// This handles a case where you have two images stacked on top of one another (usually FMVs), and
	// the size of the top framebuffer is larger than the height of the image. Usually happens when
	// conservative FB is on, as off it'll create a 1280 high framebuffer.

	// The game alternates DISPFB between the top image, where the block pointer matches the target,
	// but when it switches to the other buffer, LookupTarget() will score a partial match on the target
	// because e.g. 448 < 512, but the target doesn't actually contain the full image. This usually leads
	// to flickering. Test case: Neo Contra intro FMVs.

	// So, for these cases, we simply expand the target to include both images, based on the read height.
	// It won't affect normal rendering, since that doesn't go through this path.

	// Compute offset into the target that we'll start reading from.
	const int delta = dispfb.TBP0 - t->m_TEX0.TBP0;
	int y_offset = 0;
	if (delta > 0 && t->m_TEX0.TBW != 0)
	{
		const int pages = delta >> 5u;
		const int y_pages = pages / t->m_TEX0.TBW;
		y_offset = y_pages * GSLocalMemory::m_psm[t->m_TEX0.PSM].pgs.y;
	}

	// Take that into consideration to find the extent of the target which will be sampled.
	GSTexture* old_texture = t->m_texture;
	const float scale = t->m_scale;
	const int old_width = t->m_unscaled_size.x;
	const int old_height = t->m_unscaled_size.y;
	const int needed_height = std::min(real_h + y_offset, GSRendererHW::MAX_FRAMEBUFFER_HEIGHT);
	const int needed_width = std::min(real_w, static_cast<int>(dispfb.TBW * 64));
	if (needed_height <= t->m_unscaled_size.y && needed_width <= t->m_unscaled_size.x)
		return;
	// We're expanding, so create a new texture.
	const int new_height = GSAlignTargetSize(std::max(t->m_unscaled_size.y, needed_height), scale);
	const int new_width = GSAlignTargetSize(std::max(t->m_unscaled_size.x, needed_width), scale);
	const int scaled_new_height = static_cast<int>(std::ceil(static_cast<float>(new_height) * scale));
	const int scaled_new_width = static_cast<int>(std::ceil(static_cast<float>(new_width) * scale));
	GSTexture* new_texture = g_gs_device->CreateCompatible(old_texture, scaled_new_width, scaled_new_height, false);
	if (!new_texture)
	{
		// Memory allocation failure, do our best to hobble along.
		return;
	}

	GL_CACHE("TC: Expanding target for display output, target height %d @ 0x%X, display %d @ 0x%X offset %d needed %d",
		t->m_unscaled_size.y, t->m_TEX0.TBP0, real_h, dispfb.TBP0, y_offset, needed_height);

	// Fill the new texture with the old data, and discard the old texture.
	g_gs_device->StretchRectAuto(old_texture, new_texture, GSVector4(old_texture->GetSize()).zwxy(), Nearest);
	m_target_memory_usage = (m_target_memory_usage - old_texture->GetMemUsage()) + new_texture->GetMemUsage();
	g_gs_device->Recycle(old_texture);
	t->m_texture = new_texture;
	t->m_unscaled_size = GSVector2i(new_width, new_height);

	RGBAMask rgba;
	rgba._u32 = GSUtil::GetChannelMask(t->m_TEX0.PSM);
	// We unconditionally preload the frame here, because otherwise we'll end up with blackness for one frame (when the expand happens).
	const int preload_width = t->m_TEX0.TBW * 64;
	if (old_width < preload_width && old_height < needed_height)
	{
		const GSVector4i right(old_width, 0, preload_width, needed_height);
		const GSVector4i bottom(0, old_height, old_width, needed_height);

		t->UpdateValidity(right.rintersect(bottom));

		MarkTargetDirty(t, right, t->m_TEX0.PSM, t->m_TEX0.TBW, rgba);
		MarkTargetDirty(t, bottom, t->m_TEX0.PSM, t->m_TEX0.TBW, rgba);
	}
	else
	{
		const GSVector4i newrect = GSVector4i((old_height < new_height) ? 0 : old_width,
			(old_width < preload_width) ? 0 : old_height,
			preload_width, needed_height);

		t->UpdateValidity(newrect);

		MarkTargetDirty(t, newrect, t->m_TEX0.PSM, t->m_TEX0.TBW, rgba);
	}

	// Inject the new size back into the cache.
	GetTargetSize(t->m_TEX0.TBP0, t->m_TEX0.TBW, t->m_TEX0.PSM, new_width, static_cast<u32>(needed_height));
}

float GSTextureCache::ConvertColorToDepth(u32 c, u32 src_bpp, u32 dst_bpp)
{
	const float mult = std::exp2(-32.0f);
	switch (dst_bpp)
	{
		case 32:
		default:
			pxAssert(src_bpp == 32);
			return static_cast<float>(c) * mult;

		case 24:
			pxAssert(src_bpp == 32);
			return static_cast<float>(c & 0x00FFFFFF) * mult;

		case 16:
			pxAssert(src_bpp == 16 || src_bpp == 32);
			if (src_bpp == 16)
			{
				const u32 r = (c >>  3) & 0x001Fu;
				const u32 g = (c >>  6) & 0x03E0u;
				const u32 b = (c >>  9) & 0x7C00u;
				const u32 a = (c >> 16) & 0x8000u;
				return static_cast<float>(r | g | b | a) * mult;
			}
			else
			{
				return static_cast<float>(c & 0x0000ffff) * mult;
			}
	}
}

u32 GSTextureCache::ConvertDepthToColor(float d, u32 dst_bpp)
{
	pxAssert(dst_bpp == 32 || dst_bpp == 16);
	const u32 cc = static_cast<u32>(d * 0x1p32);
	if (dst_bpp == 16)
	{
		const u32 r = (cc <<  3) & 0x000000FF;
		const u32 g = (cc <<  6) & 0x0000F800;
		const u32 b = (cc <<  9) & 0x00F80000;
		const u32 a = (cc << 16) & 0x80000000;
		return r | g | b | a;
	}
	else
	{
		return cc;
	}
}

bool GSTextureCache::CopyRGBFromDepthToColor(Target* dst, Target* depth_src)
{
	GL_CACHE("TC: Copy RGB from %dx%d %s[%x, %s] to %dx%d %s[%x, %s]", depth_src->GetUnscaledWidth(),
		depth_src->GetUnscaledHeight(), to_string(depth_src->m_type), depth_src->m_TEX0.TBP0,
		GSUtil::GetPSMName(depth_src->m_TEX0.PSM), dst->GetUnscaledWidth(), dst->GetUnscaledHeight(), to_string(dst->m_type),
		dst->m_TEX0.TBP0, GSUtil::GetPSMName(dst->m_TEX0.PSM));

	if (!depth_src->Update())
		return false;

	// The depth target might be larger (Driv3r).
	const GSVector2i new_size = AlignTargetSize(
		dst->GetUnscaledSize().max(GSVector2i(depth_src->m_valid.z, depth_src->m_valid.w)), dst->GetScale());
	const GSVector2i new_scaled_size = ScaleRenderTargetSize(new_size, dst->GetScale());
	const bool needs_new_tex = (new_size != dst->m_unscaled_size);
	GSTexture* tex = dst->m_texture;
	if (needs_new_tex)
	{
		tex = g_gs_device->CreateCompatible(dst->m_texture, new_scaled_size,
			new_size != dst->m_unscaled_size || new_size != depth_src->m_unscaled_size);
		if (!tex)
			return false;

		m_target_memory_usage = (m_target_memory_usage - dst->m_texture->GetMemUsage()) + tex->GetMemUsage();

		// Inject new size into hash cache to avoid future resizes.
		GetTargetSize(dst->m_TEX0.TBP0, dst->m_TEX0.TBW, dst->m_TEX0.PSM, new_size.x, new_size.y);
	}

	// Remove any dirty rectangles contained by this update, we don't want to pull from local memory.
	const GSVector4i clear_dirty_rc = GSVector4i::loadh(depth_src->GetUnscaledSize());
	if (!dst->m_dirty.empty())
	{
		dst->m_dirty.EditRects([&](std::vector<GSDirtyRect>& rects) {
			std::erase_if(rects, [&](GSDirtyRect& dr) {
				const GSVector4i drc = dr.GetDirtyRect(dst->m_TEX0, false);
				if (drc.rintersect(clear_dirty_rc).rempty())
					return false;
				dr.rgba._u32 &= ~0x7;
				return dr.rgba._u32 == 0;
			});
		}, dst->m_TEX0.PSM, dst->m_TEX0.TBW);
	}

	if (depth_src->m_texture->GetState() == GSTexture::State::Cleared)
	{
		g_gs_device->ClearRenderTarget(tex, ConvertDepthToColor(depth_src->m_texture->GetClearDepth(), 32));
	}
	else if (depth_src->m_texture->GetState() != GSTexture::State::Invalidated)
	{
		const GSVector4 convert_rect = GSVector4(depth_src->GetUnscaledRect().rintersect(GSVector4i::loadh(new_size)));
		// Update RGB bits only.
		g_gs_device->StretchRectAuto(
			depth_src->m_texture, convert_rect / GSVector4(depth_src->GetUnscaledSize()).xyxy(),
			tex, convert_rect * GSVector4(dst->GetScale()), Nearest, 32, 24);
	}

	// Copy in alpha if we're a new texture.
	if (needs_new_tex)
	{
		if (dst->m_valid_alpha_low || dst->m_valid_alpha_high)
		{
			const GSVector4 copy_rect = GSVector4(tex->GetRect().rintersect(dst->m_texture->GetRect()));
			const GSVector4 dst_dims = GSVector4(GSVector4i(dst->m_texture->GetSize()).xyxy());
			g_gs_device->StretchRectAutoMask(dst->m_texture, copy_rect / dst_dims,
				tex, copy_rect, false, false, false, true);
		}

		g_gs_device->Recycle(dst->m_texture);
		dst->m_texture = tex;
	}

	dst->m_unscaled_size = new_size;
	dst->m_valid_rgb = true;
	dst->m_32_bits_fmt = true;
	return true;
}

bool GSTextureCache::PrepareDownloadTexture(u32 width, u32 height, GSTexture::Format format, std::unique_ptr<GSDownloadTexture>* tex)
{
	GSDownloadTexture* ctex = tex->get();
	if (ctex && ctex->GetWidth() >= width && ctex->GetHeight() >= height)
		return true;

	// In the case of oddly sized texture reads, we'll keep the larger dimension.
	const u32 new_width = ctex ? std::max(ctex->GetWidth(), width) : width;
	const u32 new_height = ctex ? std::max(ctex->GetHeight(), height) : height;
	tex->reset();
	*tex = g_gs_device->CreateDownloadTexture(new_width, new_height, format);
	if (!tex)
	{
		Console.WriteLn("TC: Failed to create %ux%u download texture", new_width, new_height);
		return false;
	}

#ifdef PCSX2_DEVBUILD
	(*tex)->SetDebugName(TinyString::from_format("Texture Cache {}x{} {} Readback",
		new_width, new_height, GSTexture::GetFormatName(format)));
#endif

	return true;
}

void GSTextureCache::ApplyPendingDownload(PendingDownload& download)
{
	// An EE upload or a local->local move issued after this GPU copy is authoritative for
	// those pages. Don't let the delayed result roll them back to an older frame.
	if (!g_gs_renderer->AreAsyncReadbackPagesCurrent(
			download.page_generations, download.tex0, download.target_rect))
	{
		return;
	}

	if (!download.texture->Map(download.read_rect))
		return;

	const GIFRegTEX0& TEX0 = download.tex0;
	const u8* bits = download.texture->GetMapPointer();
	const u32 pitch = download.texture->GetMapPitch();

	// Mirrors the synchronous write-back in Read(), including our CPU RGB5A1 pack.
	std::vector<u16> packed;
	if (download.cpu_convert_rgb5a1)
	{
		const u32 w = static_cast<u32>(download.read_rect.z);
		const u32 h = static_cast<u32>(download.read_rect.w);
		packed.resize(static_cast<size_t>(w) * h);
		for (u32 y = 0; y < h; y++)
		{
			const u32* src_px = reinterpret_cast<const u32*>(bits + y * pitch);
			u16* dst_px = &packed[static_cast<size_t>(y) * w];
			for (u32 x = 0; x < w; x++)
			{
				const u32 c = src_px[x];
				dst_px[x] = static_cast<u16>(
					((c >> 3) & 0x001Fu) | ((c >> 6) & 0x03E0u) | ((c >> 9) & 0x7C00u) | ((c >> 16) & 0x8000u));
			}
		}
	}

	// Publish the complete result atomically into the EE-facing shadow. This is a CPU-only
	// lock around the swizzle/copy and never turns into a GPU wait.
	{
		GSLocalMemory& local_mem = g_gs_renderer->GetAsyncReadbackMemory();
		const std::lock_guard lock(g_gs_renderer->GetAsyncReadbackMutex());
		const GSOffset off = local_mem.GetOffset(TEX0.TBP0, TEX0.TBW, TEX0.PSM);
		switch (TEX0.PSM)
		{
			case PSMCT32:
			case PSMZ32:
			case PSMCT24:
			case PSMZ24:
				local_mem.WritePixel32(const_cast<u8*>(bits), pitch, off, download.target_rect, download.write_mask);
				break;
			case PSMCT16:
			case PSMCT16S:
			case PSMZ16:
			case PSMZ16S:
				if (download.cpu_convert_rgb5a1)
				{
					local_mem.WritePixel16(reinterpret_cast<u8*>(packed.data()),
						static_cast<u32>(download.read_rect.z) * sizeof(u16), off, download.target_rect);
				}
				else
				{
					local_mem.WritePixel16(const_cast<u8*>(bits), pitch, off, download.target_rect);
				}
				break;
			default:
				Console.Error("TC: Unknown PSM %u on asynchronous readback", TEX0.PSM);
				break;
		}

		g_gs_renderer->MarkAsyncReadbackPagesWrittenLocked(TEX0, download.target_rect);
	}

	download.texture->Unmap();
}

void GSTextureCache::ProcessPendingDownloads()
{
	if (m_pending_downloads.empty())
		return;

	// Publish only on VSync. If several snapshots of the same range completed during one
	// frame, skip the intermediate versions and expose only the newest one.
	const u64 current_frame = static_cast<u64>(g_perfmon.GetFrame());
	// While the queue is saturated Read() is dropping every new snapshot, so retire at least
	// the head unconditionally. Without this, a backend with no real Poll() (or a frame
	// counter that got reset under us) could wedge the pipeline permanently.
	const bool force_head = m_pending_downloads.size() >= MAX_PENDING_DOWNLOADS;
	size_t ready_count = 0;
	for (PendingDownload& download : m_pending_downloads)
	{
		const bool force = force_head && ready_count == 0;
		const u64 age = current_frame >= download.queued_frame ? current_frame - download.queued_frame : 0;
		const bool visibility_query = download.target_rect.width() == 1 && download.target_rect.height() == 1;
		if (visibility_query && age < VISIBILITY_QUERY_LATENCY_FRAMES && !force)
			break;

		if (!download.texture->Poll())
		{
			if (age < MAX_PENDING_DOWNLOAD_FRAMES && !force)
				break;

			// Backend can't test completion (or the GPU is badly behind): retire it here on
			// the GS thread rather than stalling the pipeline forever.
			download.texture->Flush();
		}
		ready_count++;
	}

	while (ready_count > 0)
	{
		PendingDownload& download = m_pending_downloads.front();
		const bool has_newer_snapshot = std::any_of(
			std::next(m_pending_downloads.begin()),
			std::next(m_pending_downloads.begin(), static_cast<ptrdiff_t>(ready_count)),
			[&download](const PendingDownload& newer) {
				return newer.tex0.U64 == download.tex0.U64 && newer.target_rect.eq(download.target_rect);
			});

		if (!has_newer_snapshot)
			ApplyPendingDownload(download);

		std::unique_ptr<GSDownloadTexture> completed_texture = std::move(download.texture);
		m_pending_downloads.pop_front();
		if (completed_texture && m_async_download_texture_pool.size() < MAX_PENDING_DOWNLOADS)
			m_async_download_texture_pool.push_back(std::move(completed_texture));
		ready_count--;
	}
}

void GSTextureCache::DiscardPendingDownloads()
{
	m_pending_downloads.clear();
	m_async_download_texture_pool.clear();
	m_read_pool.clear();
	m_read_stash = {};
}

/*void GSTextureCache::InvalidateContainedTargets(u32 start_bp, u32 end_bp, u32 write_psm, u32 write_bw)
{
	const bool preserve_alpha = (GSLocalMemory::m_psm[write_psm].trbpp == 24);
	for (int type = 0; type < 2; type++)
	{
		auto& list = m_dst[type];
		for (auto i = list.begin(); i != list.end();)
		{
			Target* const t = *i;
			if ((start_bp > t->UnwrappedEndBlock() || end_bp < t->m_TEX0.TBP0) || (start_bp != t->m_TEX0.TBP0 && (t->m_TEX0.TBP0 < start_bp || t->UnwrappedEndBlock() > end_bp) && t->m_dirty.empty()))
			{
				++i;
				continue;
			}

			//const u32 total_pages = ((end_bp + 1) - t->m_TEX0.TBP0) >> 5;
			// Not covering the whole target, and a different format, so just dirty it.
			//if (start_bp >= t->m_TEX0.TBP0 && (t->UnwrappedEndBlock() > end_bp) && write_psm != t->m_TEX0.PSM && write_bw == t->m_TEX0.TBW)
			//{
			//	const GSLocalMemory::psm_t& target_psm = GSLocalMemory::m_psm[write_psm];
			//	const u32 page_offset = ((start_bp - t->m_TEX0.TBP0) >> 5);
			//	const u32 vertical_offset = (page_offset / t->m_TEX0.TBW) * target_psm.pgs.y;
			//	GSVector4i dirty_area = GSVector4i(page_offset % t->m_TEX0.TBW, vertical_offset, t->m_valid.z, vertical_offset + ((total_pages / t->m_TEX0.TBW) * target_psm.pgs.y));
			//	InvalidateVideoMem(g_gs_renderer->m_mem.GetOffset(t->m_TEX0.TBP0, t->m_TEX0.TBW, t->m_TEX0.PSM), dirty_area, true);
			//	++i;
			//	continue;
			//}

			InvalidateSourcesFromTarget(t);

			t->m_valid_alpha_low &= preserve_alpha;
			t->m_valid_alpha_high &= preserve_alpha;
			t->m_valid_rgb &= !(t->m_TEX0.TBP0 == start_bp);

			// Don't keep partial depth buffers around.
			if ((!t->m_valid_alpha_low && !t->m_valid_alpha_high && !t->m_valid_rgb) || type == DepthStencil)
			{
				auto& rev_list = m_dst[1 - type];
				for (auto j = rev_list.begin(); j != rev_list.end();)
				{
					Target* const rev_t = *j;
					if (rev_t->m_TEX0.TBP0 == t->m_TEX0.TBP0 && GSLocalMemory::m_psm[rev_t->m_TEX0.PSM].bpp == GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp)
					{
						rev_t->m_was_dst_matched = false;
						break;
					}
					++j;
				}

				GL_CACHE("TC: InvalidateContainedTargets: Remove Target %s[%x, %s]", to_string(type), t->m_TEX0.TBP0, GSUtil::GetPSMName(t->m_TEX0.PSM));
				i = list.erase(i);
				delete t;
				continue;
			}

			GL_CACHE("TC: InvalidateContainedTargets: Clear RGB valid on %s[%x, %s]", to_string(type), t->m_TEX0.TBP0, GSUtil::GetPSMName(t->m_TEX0.PSM));
			++i;
		}
	}
}*/
void GSTextureCache::InvalidateContainedTargets(u32 start_bp, u32 end_bp, u32 write_psm, u32 write_bw, u32 fb_mask, bool ignore_exact)
{
	const bool preserve_alpha = (GSLocalMemory::m_psm[write_psm].trbpp == 24) || (fb_mask & 0xFF000000);
	for (int type = 0; type < (ignore_exact ? 1 : 2); type++)
	{
		auto& list = m_dst[type];
		for (auto i = list.begin(); i != list.end();)
		{
			Target* const t = *i;

			if ((ignore_exact && start_bp == t->m_TEX0.TBP0) || (start_bp != t->m_TEX0.TBP0 && (t->m_TEX0.TBP0 > end_bp || t->UnwrappedEndBlock() < start_bp)))
			{
				++i;
				continue;
			}

			const bool compatible_fmt = GSUtil::HasCompatibleBits(t->m_TEX0.PSM, write_psm);
			const bool compatible_width = std::max(t->m_TEX0.TBW, 1U) == std::max(write_bw, 1U);

			// If not fully contained but they are aligned and or clean, just dirty the area.
			if ((type != DepthStencil || !compatible_fmt || !compatible_width) && start_bp != t->m_TEX0.TBP0 && (t->m_TEX0.TBP0 < start_bp || t->UnwrappedEndBlock() > end_bp))
			{
				const u32 offset = (std::abs(static_cast<int>(start_bp - t->m_TEX0.TBP0)) >> 5) % std::max(1U, t->m_TEX0.TBW);
				const GSVector4i dirty_rect = t->m_dirty.GetTotalRect(t->m_TEX0, t->m_unscaled_size).rintersect(t->m_valid);
				const u32 end_page_offset = ((end_bp - start_bp) >> 5);
				const u32 end_width = write_bw * 64;
				const u32 end_height = ((end_page_offset / std::max(write_bw, 1U)) * GSLocalMemory::m_psm[write_psm].pgs.y) + GSLocalMemory::m_psm[write_psm].pgs.y;
				const GSVector4i r = GSVector4i(0, 0, end_width, end_height);
				// ★ is_invalidation=TRUE. This used to pass false with the comment "it is invalidation
				// but we need a real rect" — but when the source and destination page widths differ
				// there IS no real rect: the source region is a staircase in destination space, so
				// TranslateAlignedRectByPage bails and returns zero(). An empty invalidate_r then
				// makes MarkTargetDirty below a no-op (a GS memory clear silently fails to
				// invalidate the target it overlaps) and, when the dirty rect misses, lets control
				// fall through to the delete path — destroying a target that was never read back.
				// Passing true takes the conservative whole-row band instead: a SUPERSET, which is
				// exactly what dirtying wants, and strictly safer than deleting. This is also the
				// dominant emitter of the "Uneven pages mess up" spam.
				const GSVector4i invalidate_r = TranslateAlignedRectByPage(t, start_bp, write_psm, write_bw, r, true).rintersect(t->m_valid);

				if (offset == 0 || dirty_rect.rempty() || !dirty_rect.rintersect(invalidate_r).rempty())
				{
					if (write_bw == t->m_TEX0.TBW && GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp == GSLocalMemory::m_psm[write_psm].bpp)
					{

						RGBAMask mask;
						mask._u32 = GSUtil::GetChannelMask(write_psm, fb_mask);
						MarkTargetDirty(t, invalidate_r, t->m_TEX0.PSM, t->m_TEX0.TBW, mask, false);
					}

					++i;
					continue;
				}
			}

			// This is an annoying edge case where developers don't know how to use SCISSOR correctly, so it's one pixel over size, making the end block too late.
			// In this case we *don't* want to nuke the depth, but just adjust the size so it's not 1 pixel over.
			// Prince of Persia - Sands of Time suffers from this.
			if (type == DepthStencil && t->m_TEX0.TBP0 < start_bp && t->EndBlock() > start_bp)
			{
				const GSVector4i masked_valid = GSVector4i(t->m_valid.x, t->m_valid.y, t->m_valid.z & ~1, t->m_valid.w & ~1);
				const u32 reduced_endblock = GSLocalMemory::GetEndBlockAddress(t->m_TEX0.TBP0, t->m_TEX0.TBW, t->m_TEX0.PSM, masked_valid);

				if (reduced_endblock <= start_bp)
				{
					t->ResizeValidity(masked_valid);
					t->ResizeDrawn(masked_valid);
					++i;
					continue;
				}
			}

			InvalidateSourcesFromTarget(t);

			if (type == DepthStencil || start_bp == t->m_TEX0.TBP0 || (start_bp < t->m_TEX0.TBP0 && t->UnwrappedEndBlock() <= end_bp))
			{
				const bool compatible_channel_swizzle = GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp == GSLocalMemory::m_psm[write_psm].bpp;
				t->m_valid_alpha_low &= preserve_alpha && compatible_channel_swizzle;
				t->m_valid_alpha_high &= preserve_alpha && compatible_channel_swizzle;
				t->m_valid_rgb &= (fb_mask & 0x00FFFFFF) != 0 && compatible_channel_swizzle;
				t->m_was_dst_matched = false;
			}

			// Don't keep partial depth buffers around.
			if ((!t->m_valid_alpha_low && !t->m_valid_alpha_high && !t->m_valid_rgb) || type == DepthStencil)
			{
				auto& rev_list = m_dst[1 - type];
				for (auto j = rev_list.begin(); j != rev_list.end();)
				{
					Target* const rev_t = *j;
					if (rev_t->m_TEX0.TBP0 == t->m_TEX0.TBP0 && GSLocalMemory::m_psm[rev_t->m_TEX0.PSM].bpp == GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp)
					{
						if (t->m_last_draw > rev_t->m_last_draw && GSUtil::GetChannelMask(t->m_TEX0.PSM) == GSUtil::GetChannelMask(rev_t->m_TEX0.PSM))
						{
							if (type == DepthStencil && GSUtil::GetChannelMask(t->m_TEX0.PSM) == 0x7)
							{
								rev_t->m_valid_rgb = false;
								rev_t->m_was_dst_matched = false;
							}
							else
							{
								GL_CACHE("TC: InvalidateContainedTargets: Remove Target %s[%x, %s]", to_string(1 - type), rev_t->m_TEX0.TBP0, GSUtil::GetPSMName(rev_t->m_TEX0.PSM));
								rev_list.erase(j);
								delete rev_t;
							}
						}
						else
							rev_t->m_was_dst_matched = false;
						break;
					}
					++j;
				}

				GL_CACHE("TC: InvalidateContainedTargets: Remove Target %s[%x, %s]", to_string(type), t->m_TEX0.TBP0, GSUtil::GetPSMName(t->m_TEX0.PSM));
				i = list.erase(i);
				delete t;
				continue;
			}
			else if (ignore_exact && GSUtil::HasCompatibleBits(t->m_TEX0.PSM, write_psm))
			{
				RGBAMask mask;
				mask._u32 = GSUtil::GetChannelMask(write_psm, fb_mask);

				MarkTargetDirty(t, t->m_valid, t->m_TEX0.PSM, t->m_TEX0.TBW, mask, false);
				t->m_valid_rgb |= !!(mask._u32 & 0x7);
				t->m_valid_alpha_low |= mask.c.a;
				t->m_valid_alpha_high |= mask.c.a;
			}

			GL_CACHE("TC: InvalidateContainedTargets: Clear RGB valid on %s[%x, %s]", to_string(type), t->m_TEX0.TBP0, GSUtil::GetPSMName(t->m_TEX0.PSM));
			++i;
		}
	}
}

// Goal: Depth And Target at the same address is not possible. On GS it is
// the same memory but not on the Dx/GL. Therefore a write to the Depth/Target
// must invalidate the Target/Depth respectively
namespace
{
	__fi u8 TargetValidBits(const GSTextureCache::Target* t)
	{
		return static_cast<u8>(t->m_valid_alpha_low | (t->m_valid_alpha_high << 1) | (t->m_valid_rgb << 2));
	}
} // namespace

void GSTextureCache::InvalidateVideoMemType(int type, u32 bp, u32 write_psm, u32 write_fbmsk, bool dirty_only)
{
	if (dirty_only)
	{
		InvalidateVideoMemTypeFull(type, bp, write_psm, write_fbmsk, true, nullptr);
		return;
	}

	// The same call changed nothing at this target generation: the list and its block addresses are as they were, so
	// it finds the same target (or none), and does nothing again if that target's PSM and valid channels stand.
	MemoStats& st = s_memo_stats;
	st.ivmt_calls++;
	TypeMemo& m = m_type_memo[(static_cast<u32>(type) + (bp >> 5)) & 3];
	if (m.gen == s_target_generation && m.type == static_cast<u32>(type) && m.bp == bp && m.psm == write_psm &&
		m.fbmsk == write_fbmsk && (!m.t || (m.t->m_TEX0.PSM == m.t_psm && TargetValidBits(m.t) == m.t_valid)))
	{
		st.ivmt_skips++;
		if (!s_memo_check) [[likely]]
			return;
		const u64 src0 = SourceListsState();
		const u64 tgt0 = TargetListsState();
		InvalidateVideoMemTypeFull(type, bp, write_psm, write_fbmsk, false, nullptr);
		st.ivmt_checked++;
		st.ivmt_moved += SourceListsState() != src0 || TargetListsState() != tgt0;
		return;
	}
	InvalidateVideoMemTypeFull(type, bp, write_psm, write_fbmsk, false, &m);
}

void GSTextureCache::InvalidateVideoMemTypeFull(int type, u32 bp, u32 write_psm, u32 write_fbmsk, bool dirty_only, TypeMemo* record)
{
	auto& list = m_dst[type];
	const Target* found = nullptr;
	for (auto i = list.begin(); i != list.end(); ++i)
	{
		Target* const t = *i;
		if (bp != t->m_TEX0.TBP0 || (dirty_only && t->m_dirty.empty()))
			continue;
		found = t;

		const GSLocalMemory::psm_t& psm_s = GSLocalMemory::m_psm[write_psm];
		const bool new_valid_alpha_low = t->m_valid_alpha_low && (psm_s.trbpp == 24 || (psm_s.trbpp == 32 && (write_fbmsk & 0x0F000000) == 0x0F000000));
		const bool new_valid_alpha_high = t->m_valid_alpha_high && (psm_s.trbpp == 24 || (psm_s.trbpp == 32 && (write_fbmsk & 0xF0000000) == 0xF0000000));
		const bool new_valid_rgb = t->m_valid_rgb && (psm_s.trbpp >= 24 && (write_fbmsk & 0x00FFFFFF) == 0x00FFFFFF);

		// Don't bother trying to keep partial depth buffers around.
		if ((new_valid_alpha_low || new_valid_alpha_high || new_valid_rgb) &&
			(type != DepthStencil || (GSLocalMemory::m_psm[t->m_TEX0.PSM].trbpp == 24 && new_valid_rgb)))
		{
			if (t->m_valid_alpha_low != new_valid_alpha_low || t->m_valid_alpha_high != new_valid_alpha_high || t->m_valid_rgb != new_valid_rgb)
			{
				GL_CACHE("TC: InvalidateVideoMemType: Partial Remove Target(%s) (0x%x) RGB: %s->%s, Alow: %s->%s Ahigh: %s->%s",
					to_string(type), t->m_TEX0.TBP0, t->m_valid_rgb ? "valid" : "invalid", new_valid_rgb ? "valid" : "invalid",
					t->m_valid_alpha_low ? "valid" : "invalid", new_valid_alpha_low ? "valid" : "invalid",
					t->m_valid_alpha_high ? "valid" : "invalid", new_valid_alpha_high ? "valid" : "invalid");
				record = nullptr;
			}

			t->m_valid_alpha_low = new_valid_alpha_low;
			t->m_valid_alpha_high = new_valid_alpha_high;
			t->m_valid_rgb = new_valid_rgb;
			break;
		}


		GL_CACHE("TC: InvalidateVideoMemType: Remove Target(%s) (0x%x)", to_string(type),
			t->m_TEX0.TBP0);

		InvalidateTarget(t);
		return;
	}

	if (record)
		*record = {s_target_generation, static_cast<u32>(type), bp, write_psm, write_fbmsk, found, found ? found->m_TEX0.PSM : 0u,
			found ? TargetValidBits(found) : u8(0)};
}

void GSTextureCache::InvalidateTarget(Target* t)
{
	auto& list = m_dst[t->m_type];
	for (auto i = list.begin(); i != list.end(); ++i)
	{
		if (*i != t)
			continue;

		// Need to also remove any sources which reference this target.
		InvalidateSourcesFromTarget(t);

		// If we dst_matched and copied, no need to keep it marked as a copy if the original no longer exists.
		for (Target* const rev_t : m_dst[1 - t->m_type])
		{
			if (rev_t->m_TEX0.TBP0 == t->m_TEX0.TBP0 && GSLocalMemory::m_psm[rev_t->m_TEX0.PSM].bpp == GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp)
			{
				rev_t->m_was_dst_matched = false;
				break;
			}
		}

		list.erase(i);
		delete t;
		return;
	}
}

bool GSTextureCache::SourceMap::AnyPageUsed(u32 first, u32 count) const
{
	if (count >= GS_MAX_PAGES)
	{
		for (const u64 word : m_page_used)
			if (word)
				return true;
		return false;
	}

	u32 page = first % GS_MAX_PAGES;
	while (count > 0)
	{
		// The bits of this word from `page` up, as many as are still wanted.
		const u32 bit = page & 63;
		const u32 take = std::min<u32>(64 - bit, count);
		const u64 mask = (take == 64 ? ~u64(0) : ((u64(1) << take) - 1)) << bit;
		if (m_page_used[page >> 6] & mask)
			return true;
		count -= take;
		page = (page + take) % GS_MAX_PAGES;
	}
	return false;
}

// The lists InvalidateVideoMem's two source walks visit after a draw (target off), as page runs:
//  - the first walk: `pages` lists from the buffer's base page, and with a buffer 16 or more pages wide the list of
//    the block half way along it;
//  - the second walk: the pages of the rectangle, all inside the looper's span.
// A run may hold pages the walks do not visit, which only costs a hit.
bool GSTextureCache::NoSourceUnderWrite(const GSOffset& off, const GSVector4i& rect, u32 start_bp, u32 end_bp) const
{
	const u32 bp = off.bp();
	const u32 bw = off.bw();

	const int pages = (end_bp + ((1 << 5) - 1) - start_bp) >> 5;
	if (pages > 0)
	{
		if (pages > static_cast<int>(GS_MAX_PAGES) || m_src.AnyPageUsed(bp >> 5, static_cast<u32>(pages)))
			return false;

		const u32 bbp = bp + bw * 0x10;
		if (bw >= 16 && bbp < 16384 && !m_src.List(bbp >> 5).empty())
			return false;
	}

	u32 first, count;
	if (!off.pageLooperForRect(rect).pageSpan(first, count))
		return false;

	return !m_src.AnyPageUsed(first, count);
}

// Goal: invalidate data sent to the GPU when the source (GS memory) is modified
// Called each time you want to write to the GS memory
void GSTextureCache::InvalidateVideoMem(const GSOffset& off, const GSVector4i& rect, bool target)
{
	if (target)
	{
		InvalidateVideoMemFull(off, rect, true);
		return;
	}

	// After a draw (target off) the call only visits source lists, and does nothing when they are empty. For a
	// rectangle inside the layout's width, in a layout with 64-pixel-wide pages, every block it writes is below
	// bp + rows * bw pages (rows: the page rows down to its bottom edge), so both walks stay in the pages from the
	// base page up to rows * bw of them, one more when the base block is not page aligned; the half-width list is
	// among them. The area must end before the end of local memory, where a start block wraps and the first walk
	// would cover more. This is the test NoSourceUnderWrite makes, without the block addresses and the page looper.
	MemoStats& st = s_memo_stats;
	st.ivm_calls++;
	const u32 bp = off.bp();
	const u32 bw = off.bw();
	const GSVector2i& pgs = GSLocalMemory::m_psm[off.psm()].pgs;
	if (bw != 0 && pgs.x == 64 && rect.x >= 0 && rect.y >= 0 && rect.x < rect.z && rect.y < rect.w &&
		rect.z <= static_cast<int>(bw) * 64)
	{
		const u32 pages = (static_cast<u32>(rect.w) + pgs.y - 1) / static_cast<u32>(pgs.y) * bw + ((bp & 31) != 0);
		if ((bp >> 5) + pages <= GS_MAX_PAGES && !m_src.AnyPageUsed(bp >> 5, pages))
		{
			st.ivm_skips++;
			m_read_stash.valid = false;
			if (!s_memo_check) [[likely]]
				return;
			const u64 src0 = SourceListsState();
			const u64 tgt0 = TargetListsState();
			InvalidateVideoMemFull(off, rect, false);
			st.ivm_checked++;
			st.ivm_moved += SourceListsState() != src0 || TargetListsState() != tgt0;
			return;
		}
	}
	InvalidateVideoMemFull(off, rect, false);
}

u64 GSTextureCache::SourceListsState() const
{
	u64 h = s_generation * 0x9E3779B97F4A7C15ull + s_target_generation * 0xC2B2AE3D27D4EB4Full + m_src.m_surfaces.size();
	for (const u32 v : m_src.m_page_version)
		h = h * 31 + v;
	return h;
}

u64 GSTextureCache::TargetListsState() const
{
	u64 h = m_read_stash.valid;
	for (int type = 0; type < 2; type++)
	{
		for (const Target* t : m_dst[type])
		{
			h = h * 31 + reinterpret_cast<uptr>(t) + t->m_dirty.size() * 7 + t->m_TEX0.TBP0 + (static_cast<u64>(t->EndBlock()) << 20) +
			    (static_cast<u64>(t->m_TEX0.PSM) << 40) + (static_cast<u64>(TargetValidBits(t)) << 48);
		}
	}
	return h;
}

void GSTextureCache::InvalidateVideoMemFull(const GSOffset& off, const GSVector4i& rect, bool target)
{
	// A write into local memory may be one the stashed read's target holds next.
	m_read_stash.valid = false;

	const u32 bp = off.bp();
	const u32 bw = off.bw();
	const u32 psm = off.psm();

	// Get the bounds that we're invalidating in blocks, so we can remove any targets which are completely contained.
	// Unfortunately sometimes the draw rect is incorrect, and since the end block gets the rect -1, it'll underflow,
	// so we need to prevent that from happening. Just make it a single block in that case, and hope for the best.
	const u32 start_bp = GSLocalMemory::GetStartBlockAddress(off.bp(), off.bw(), off.psm(), rect);
	const u32 end_bp = rect.rempty() ? start_bp : GSLocalMemory::GetUnwrappedEndBlockAddress(off.bp(), off.bw(), off.psm(), rect);

	// Both source walks below only remove or mark sources they find in the page lists they visit, and with target
	// off nothing follows them. If none of those lists holds a source they do nothing.
	if (!target && NoSourceUnderWrite(off, rect, start_bp, end_bp))
		return;

	if (!target)
	{
		const int pages = (end_bp + ((1<<5)-1) - start_bp) >> 5;
		// Remove Source that have same BP as the render target (color&dss)
		/// rendering will dirty the copy
		for (int pgs = 0; pgs < pages; pgs++)
		{
			const auto& list = m_src.List(((bp >> 5) + pgs) & 0x1ff);
			for (auto i = list.begin(); i != list.end();)
			{
				Source* s = *i;
				++i;

				if ((GSUtil::HasSharedBits(psm, s->m_TEX0.PSM) && (end_bp > s->m_TEX0.TBP0 && start_bp < s->UnwrappedEndBlock()) && !s->m_target) ||
					(GSUtil::HasSharedBits(bp, psm, s->m_from_target_TEX0.TBP0, s->m_TEX0.PSM) && s->m_target))
				{
					m_src.RemoveAt(s);
				}
			}

			const u32 bbp = bp + bw * 0x10;
			if (bw >= 16 && bbp < 16384)
			{
				// Detect half of the render target (fix snow engine game)
				// Target Page (8KB) have always a width of 64 pixels
				// Half of the Target is TBW/2 pages * 8KB / (1 block * 256B) = 0x10
				const auto& list = m_src.List(bbp >> 5);
				for (auto i = list.begin(); i != list.end();)
				{
					Source* s = *i;
					++i;

					if (GSUtil::HasSharedBits(bbp, psm, s->m_TEX0.TBP0, s->m_TEX0.PSM))
					{
						m_src.RemoveAt(s);
					}
				}
			}
		}
	}

	bool found = false;
	// Previously: rect.ralign<Align_Outside>((bp & 31) == 0 ? GSLocalMemory::m_psm[psm].pgs : GSLocalMemory::m_psm[psm].bs)
	// But this causes rects to be too big, especially in WRC games, I don't think there's any need to align them here.
	GSVector4i r = rect;

	off.loopPages(rect, [this, &rect, bp, bw, psm, &found](u32 page) {
		const auto& list = m_src.List(page);
		for (auto i = list.begin(); i != list.end();)
		{
			Source* s = *i;
			++i;

			if (GSUtil::HasSharedBits(psm, s->m_TEX0.PSM))
			{
				bool b = bp == s->m_TEX0.TBP0;

				if (!s->m_target)
				{
					found |= b;

					// No point keeping invalidated sources around when the hash cache is active,
					// we can just re-hash and create a new source from the cached texture.
					if (s->m_from_hash_cache || (GSConfig.UserHacks_DisablePartialInvalidation && s->m_repeating))
					{
						m_src.RemoveAt(s);
					}
					else
					{
						m_src.ClearBlocks(s, page);
					}
				}
				else
				{
					// render target used as input texture
					b |= bp == s->m_from_target_TEX0.TBP0;

					if (!b)
						b = s->Overlaps(bp, bw, psm, rect);

					if (b)
					{
						m_src.RemoveAt(s);
					}
				}
			}
		}
	});

	if (!target)
		return;


	// Most CPU writes land where no target is: then no target is in reach and there is nothing to walk.
	if (!TargetsMayReach(bp, end_bp))
		return;

	RGBAMask rgba;
	rgba._u32 = GSUtil::GetChannelMask(psm);
	// The blocks the write touched, found once for every target it reaches.
	bool written_built = false;

	for (int type = 0; type < 2; type++)
	{
		auto& list = m_dst[type];
		for (auto i = list.begin(); i != list.end();)
		{
			auto j = i;
			Target* t = *j;

			// Don't bother checking any further if the target doesn't overlap with the write/invalidation.
			if ((bp < t->m_TEX0.TBP0 && end_bp < t->m_TEX0.TBP0) || bp > t->UnwrappedEndBlock())
			{
				++i;
				continue;
			}

			++i;

			if (GSUtil::HasSharedBits(psm, t->m_TEX0.PSM))
			{
				if (bp == t->m_TEX0.TBP0)
				{
					if (GSUtil::HasCompatibleBits(psm, t->m_TEX0.PSM) && bw == std::max(t->m_TEX0.TBW, 1U))
					{
						GL_CACHE("TC: Dirty Target(%s) (0x%x) r(%d,%d,%d,%d)", to_string(type),
							t->m_TEX0.TBP0, r.x, r.y, r.z, r.w);

						if (t->m_type == DepthStencil && GetTemporaryZ() != nullptr)
						{
							if (GetTemporaryZInfo().ZBP == t->m_TEX0.TBP0)
								InvalidateTemporaryZ();
						}

						// Same base, width and layout: the write's rectangle is the target's. A write that adds no dirt
						// leaves the answer of the last retire test as it was.
						if (MarkTargetDirty(t, r, psm, bw, rgba) && (FullRectDirty(t) || DirtCoversTarget(t)))
						{
							InvalidateSourcesFromTarget(t);
							i = list.erase(j);
							GL_CACHE("TC: Remove Target(%s) (0x%x)", to_string(type),
								t->m_TEX0.TBP0);
							delete t;
						}

						continue;
					}
				}

				if (t->Overlaps(bp, bw, psm, r))
				{
					// The blocks of the target's valid area whose memory the write touched.
					if (!written_built)
					{
						BuildWrittenBlocks(off, r);
						written_built = true;
					}
					if (!MarkWrittenBlocks(t, t->m_valid, rgba))
						continue;
					NoteDirtyAdded(t);

					if (FullRectDirty(t, rgba._u32) || DirtCoversTarget(t))
					{
						InvalidateSourcesFromTarget(t);
						i = list.erase(j);
						GL_CACHE("TC: Remove Target(%s) (0x%x)", to_string(type),
							t->m_TEX0.TBP0);
						delete t;
					}
				}
			}
			// This is a situation where it is uploading in to the alpha channel but that is not part of the mask for the target format.
			// So we need to make sure the alpha is not marked as valid. (Juiced does a shuffle on the Z24 depth, making the alpha valid data).
			else if (GSUtil::GetChannelMask(psm) == 0x8 && GSUtil::GetChannelMask(t->m_TEX0.PSM) == 0x7 && t->Overlaps(bp, bw, psm, r))
			{
				t->m_valid_alpha_high &= !(psm == PSMT8H || psm == PSMT4HH);
				t->m_valid_alpha_low &= !(psm == PSMT8H || psm == PSMT4HL);
			}
		}
	}
}

// Goal: retrive the data from the GPU to the GS memory.
// Called each time you want to read from the GS memory.
// full_flush is set when it's a Local->Local stransfer and both src and destination are the same.
bool GSTextureCache::InvalidateLocalMem(
	const GSOffset& off, const GSVector4i& r, bool full_flush, bool force_synchronous)
{
	const u32 bp = off.bp();
	const u32 psm = off.psm();
	[[maybe_unused]] const u32 bw = off.bw();

	// Held words first: the reads below may write target pixels over them, which are newer.
	MaterialiseHeldPages(bp, bw, psm, r);
	const u32 read_start = GSLocalMemory::m_psm[psm].info.bn(r.x, r.y, bp, bw);
	const u32 read_end = GSLocalMemory::m_psm[psm].info.bn(r.z - 1, r.w - 1, bp, bw);

	GL_CACHE("TC: InvalidateLocalMem off(0x%x, %u, %s) r(%d, %d => %d, %d)",
		bp,
		bw,
		GSUtil::GetPSMName(psm),
		r.x,
		r.y,
		r.z,
		r.w);

	// A transfer can address a page inside the target through its own base pointer.
	// IssueRead cannot download a rectangle with pending uploads.
	const auto same_layout = [=](const Target* t) {
		const auto& tex = t->m_TEX0;
		return bp == tex.TBP0 || (bp > tex.TBP0 && (bp - tex.TBP0) % GS_BLOCKS_PER_PAGE == 0 &&
			tex.TBW == bw && tex.PSM == psm && read_start >= bp && read_end >= bp && read_end <= t->EndBlock());
	};

	// Every target read this request makes shares one GPU round trip.
	ReadBatchScope read_batch(*this);

	// Could be reading Z24/32 back as CT32 (Gundam Battle Assault 3)
	if (GSLocalMemory::m_psm[psm].bpp >= 16)
	{
		if (!IsHardwareDownloadReadbackEnabled(GSConfig.HWDownloadMode))
		{
			DevCon.Error("TC: Skipping depth readback of %ux%u @ %u,%u", r.width(), r.height(), r.left, r.top);
			return true;
		}

		bool z_found = false;

		if (!GSConfig.UserHacks_DisableDepthSupport)
		{
			auto& dss = m_dst[DepthStencil];
			for (auto it = dss.rbegin(); it != dss.rend(); ++it) // Iterate targets from LRU to MRU.
			{
				Target* t = *it;

				if (t->m_32_bits_fmt && t->m_TEX0.PSM > PSMZ24)
					t->m_TEX0.PSM = PSMZ32;

				// Check the offset of the read, if they're not pointing at or inside this texture, it's probably not what we want.
				//const bool expecting_this_tex = ((bp <= t->m_TEX0.TBP0 && read_start >= t->m_TEX0.TBP0) || bp >= t->m_TEX0.TBP0) && read_end <= t->EndBlock();
				const bool bpp_match = GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp == GSLocalMemory::m_psm[psm].bpp && GSUtil::GetChannelMask(psm) & GSUtil::GetChannelMask(t->m_TEX0.PSM);
				const u32 page_mask = ((1 << 5) - 1);
				const bool expecting_this_tex = bpp_match && (((read_start & ~page_mask) == t->m_TEX0.TBP0) || (bp >= t->m_TEX0.TBP0 && ((read_end + page_mask) & ~page_mask) <= ((t->EndBlock() + page_mask) & ~page_mask)));
				if (!expecting_this_tex)
					continue;

				t->readbacks_since_draw++;

				GSVector2i page_size = GSLocalMemory::m_psm[t->m_TEX0.PSM].pgs;
				const bool can_translate = CanTranslate(bp, bw, psm, r, t->m_TEX0.TBP0, t->m_TEX0.PSM, t->m_TEX0.TBW);
				const bool swizzle_match = GSLocalMemory::m_psm[psm].depth == GSLocalMemory::m_psm[t->m_TEX0.PSM].depth;
				// Calculate the rect offset if the BP doesn't match.
				GSVector4i targetr = {};
				if (full_flush || GSConfig.HWDownloadMode == GSHardwareDownloadMode::EnabledForceFull ||  t->readbacks_since_draw > 1)
				{
					targetr = t->m_drawn_since_read;
				}
				else if (can_translate)
				{
					if (swizzle_match)
					{
						targetr = TranslateAlignedRectByPage(t, bp, psm, bw, r, true);
					}
					else
					{
						// If it's not page aligned, grab the whole pages it covers, to be safe.
						GSVector4i new_rect = r;

						if (GSLocalMemory::m_psm[psm].bpp != GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp)
						{
							const GSVector2i dst_page_size = GSLocalMemory::m_psm[psm].pgs;
							new_rect = GSVector4i(new_rect.x / page_size.x, new_rect.y / page_size.y, (new_rect.z + (page_size.x - 1)) / page_size.x, (new_rect.w + (page_size.y - 1)) / page_size.y);
							new_rect = GSVector4i(new_rect.x * dst_page_size.x, new_rect.y * dst_page_size.y, new_rect.z * dst_page_size.x, new_rect.w * dst_page_size.y);
						}
						else
						{
							new_rect.x &= ~(page_size.x - 1);
							new_rect.y &= ~(page_size.y - 1);
							new_rect.z = (r.z + (page_size.x - 1)) & ~(page_size.x - 1);
							new_rect.w = (r.w + (page_size.y - 1)) & ~(page_size.y - 1);
						}
						if (new_rect.eq(GSVector4i::zero()))
						{

							SurfaceOffsetKey sok;
							sok.elems[0].bp = bp;
							sok.elems[0].bw = bw;
							sok.elems[0].psm = psm;
							sok.elems[0].rect = r;
							sok.elems[1].bp = t->m_TEX0.TBP0;
							sok.elems[1].bw = t->m_TEX0.TBW;
							sok.elems[1].psm = t->m_TEX0.PSM;
							sok.elems[1].rect = t->m_valid;

							new_rect = ComputeSurfaceOffset(sok).b2a_offset;
						}
						targetr = TranslateAlignedRectByPage(t, bp & ~((1 << 5) - 1), psm, bw, new_rect, true);
					}
				}
				else
				{
					targetr = t->m_drawn_since_read;
				}

				const GSVector4i draw_rect = (t->readbacks_since_draw > 1) ? t->m_drawn_since_read : targetr.rintersect(t->m_drawn_since_read);
				const GSVector4i dirty_rect = t->m_dirty.GetTotalRect(t->m_TEX0, t->m_unscaled_size);

				// Getaway (J) stores a Z texture at 0x2800 which it uses and the next frame it stores the reflection map in
				// 0x2800, so this will misdetect. So if it's not expecting a Z, check for RT's too.
				z_found = read_start >= t->m_TEX0.TBP0 && read_end <= t->EndBlock() && GSLocalMemory::m_psm[psm].depth == GSLocalMemory::m_psm[t->m_TEX0.PSM].depth;

				// Recently made this section dirty, no need to read it.
				if (z_found && draw_rect.rintersect(dirty_rect).eq(draw_rect))
					return true;

				if (t->m_drawn_since_read.eq(GSVector4i::zero()))
				{
					if (z_found && draw_rect.rintersect(t->m_valid).eq(draw_rect))
						return true;
					else
						continue;
				}

				if (!draw_rect.rempty())
				{
					// The draw rect and read rect overlap somewhat, we should update the target before downloading it.
					if (!dirty_rect.rintersect(targetr).rempty() && same_layout(t))
					{
						FlushReadBatch(); // the update reads local memory the reads before it write
						if (!t->Update())
						{
							--t->readbacks_since_draw;
							return false;
						}
					}

					if (t->readbacks_since_draw == 1)
						t->m_first_read_rect = draw_rect;
					else
						SetBurstFirstRead(t, t->m_first_read_rect, true);

					Read(t, draw_rect, force_synchronous);

					if (draw_rect.rintersect(t->m_drawn_since_read).eq(t->m_drawn_since_read))
						t->m_drawn_since_read = GSVector4i::zero();

					if (t->readbacks_since_draw == 1)
						StashRead(t);
				}
			}
		}
		if (z_found)
			return true;
	}

	// Games of note that use this for various effects/transfers which may cause problems.
	// Silent Hill Shattered Memories
	// Chaos Legion
	// Busin 0: Wizardry Alternative
	// Kingdom Hearts 2
	// Final Fantasy X
	// Dark Cloud 2
	// Dog's Life
	// SOCOM 2
	// Fatal Frame series
	auto& rts = m_dst[RenderTarget];

	for (int pass = 0; pass < 2; pass++)
	{
		for (auto it = rts.rbegin(); it != rts.rend(); it++) // Iterate targets from LRU to MRU.
		{
			Target* t = *it;

			const bool exact_bp = t->m_TEX0.TBP0 == bp;
			// pass 0 == Exact match, pass 1 == partial match
			if (pass == 0)
			{
				// Check exact match first
				const bool bpp_match = GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp == GSLocalMemory::m_psm[psm].bpp && GSUtil::GetChannelMask(psm) & GSUtil::GetChannelMask(t->m_TEX0.PSM);
				const u32 page_mask = ((1 << 5) - 1);
				const bool exact_mem_match = (read_start & ~page_mask) == (t->m_TEX0.TBP0 & ~page_mask) && ((read_end + (page_mask - 1)) & ~page_mask) <= t->EndBlock();
				const bool expecting_this_tex = exact_mem_match || (bpp_match && bw == t->m_TEX0.TBW && (((read_start & ~page_mask) == t->m_TEX0.TBP0) || (bp >= t->m_TEX0.TBP0 && ((read_end + page_mask) & ~page_mask) <= ((t->EndBlock() + page_mask) & ~page_mask))));

				if (!expecting_this_tex)
					continue;
			}
			else
			{
				// Check loose matches if we still haven't got all the data.
				const bool expecting_this_tex = t->Overlaps(bp, bw, psm, r);

				if (!expecting_this_tex || !GSUtil::HasSharedBits(psm, t->m_TEX0.PSM))
					continue;
			}

			t->readbacks_since_draw++;

			GSVector2i page_size = GSLocalMemory::m_psm[t->m_TEX0.PSM].pgs;
			const bool can_translate = CanTranslate(bp, bw, psm, r, t->m_TEX0.TBP0, t->m_TEX0.PSM, t->m_TEX0.TBW);
			const bool swizzle_match = GSLocalMemory::m_psm[psm].depth == GSLocalMemory::m_psm[t->m_TEX0.PSM].depth;
			// Calculate the rect offset if the BP doesn't match.
			GSVector4i targetr = {};
			if (full_flush || t->readbacks_since_draw > 1)
			{
				targetr = t->m_drawn_since_read;
			}
			else if (can_translate)
			{
				if (swizzle_match)
				{
					if (exact_bp && GSUtil::HasSameSwizzleBits(psm, t->m_TEX0.PSM) && bw == t->m_TEX0.TBW)
						targetr = r;
					else
						targetr = TranslateAlignedRectByPage(t, bp, psm, bw, r, true);
				}
				else
				{
					// If it's not page aligned, grab the whole pages it covers, to be safe.
					GSVector4i new_rect = r;

					if (GSLocalMemory::m_psm[psm].bpp != GSLocalMemory::m_psm[t->m_TEX0.PSM].bpp)
					{
						const GSVector2i dst_page_size = GSLocalMemory::m_psm[psm].pgs;
						new_rect = GSVector4i(new_rect.x / page_size.x, new_rect.y / page_size.y, (new_rect.z + (page_size.x - 1)) / page_size.x, (new_rect.w + (page_size.y - 1)) / page_size.y);
						new_rect = GSVector4i(new_rect.x * dst_page_size.x, new_rect.y * dst_page_size.y, new_rect.z * dst_page_size.x, new_rect.w * dst_page_size.y);
					}
					else
					{
						new_rect.x &= ~(page_size.x - 1);
						new_rect.y &= ~(page_size.y - 1);
						new_rect.z = (r.z + (page_size.x - 1)) & ~(page_size.x - 1);
						new_rect.w = (r.w + (page_size.y - 1)) & ~(page_size.y - 1);
					}
					if (new_rect.eq(GSVector4i::zero()))
					{

						SurfaceOffsetKey sok;
						sok.elems[0].bp = bp;
						sok.elems[0].bw = bw;
						sok.elems[0].psm = psm;
						sok.elems[0].rect = r;
						sok.elems[1].bp = t->m_TEX0.TBP0;
						sok.elems[1].bw = t->m_TEX0.TBW;
						sok.elems[1].psm = t->m_TEX0.PSM;
						sok.elems[1].rect = t->m_valid;

						new_rect = ComputeSurfaceOffset(sok).b2a_offset;
					}
					targetr = TranslateAlignedRectByPage(t, bp & ~((1 << 5) - 1), psm, bw, new_rect, true);
				}
			}
			else
			{
				targetr = t->m_drawn_since_read;
			}

			if (t->m_drawn_since_read.eq(GSVector4i::zero()))
			{
				if (targetr.rintersect(t->m_valid).eq(targetr) && exact_bp)
					return true;
				else
					continue;
			}

			const GSVector4i dirty_rect = t->m_dirty.GetTotalRect(t->m_TEX0, t->m_unscaled_size);
			// Recently made this section dirty, no need to read it.
			if (targetr.rintersect(dirty_rect).eq(targetr))
			{
				if (exact_bp)
					return true;
				else
					continue;
			}

			// Need to check the drawn area first.
			// Shadow Hearts From the New World tries to double buffer, then because we don't support rendering inside an RT, it makes a new one.
			// This makes sure any misdetection doesn't accidentally break the drawn area or skip download completely.
			targetr = targetr.rintersect(t->m_drawn_since_read);

			if (!targetr.rempty())
			{
				// We can skip the download if all pages that are read from are not dirty.
				if (!t->m_dirty.empty())
				{
					bool only_in_dirty_area = true;
					off.pageLooperForRect(r).loopPagesWithBreak([t, &dirty_rect, &only_in_dirty_area](u32 page) {
						const GSVector4i page_rect = GSLocalMemory::GetRectForPageOffset(t->m_TEX0.TBP0,
							page * GS_BLOCKS_PER_PAGE, t->m_TEX0.TBW, t->m_TEX0.PSM);
						if (!dirty_rect.rintersect(page_rect).eq(page_rect))
						{
							only_in_dirty_area = false;
							return false;
						}
						return true;
					});

					if (only_in_dirty_area)
					{
						if (exact_bp)
							return true;
						else
							continue;
					}
				}

				if (!IsHardwareDownloadReadbackEnabled(GSConfig.HWDownloadMode))
				{
					DevCon.Error("TC: Skipping depth readback of %ux%u @ %u,%u", targetr.width(), targetr.height(), targetr.left, targetr.top);
					continue;
				}

				// The draw rect and read rect overlap somewhat, we should update the target before downloading it.
				if (!dirty_rect.rintersect(targetr).rempty() && same_layout(t))
				{
					FlushReadBatch(); // the update reads local memory the reads before it write
					if (!t->Update())
					{
						--t->readbacks_since_draw;
						return false;
					}
				}

				if (t->readbacks_since_draw == 1)
					t->m_first_read_rect = targetr;
				else
					SetBurstFirstRead(t, t->m_first_read_rect, true);

				Read(t, targetr, force_synchronous);

				// Try to cut down how much we read next, if we can.
				// Fatal Frame reads in vertical strips, SOCOM 2 does horizontal, so we can handle that below.
				if (t->m_drawn_since_read.rintersect(targetr).eq(t->m_drawn_since_read))
				{
					t->m_drawn_since_read = GSVector4i::zero();
				}
				else if (targetr.xzxz().eq(t->m_drawn_since_read.xzxz()) && targetr.w >= t->m_drawn_since_read.y)
				{
					if (targetr.y <= t->m_drawn_since_read.y)
						t->m_drawn_since_read.y = targetr.w;
					else if (targetr.w >= t->m_drawn_since_read.w)
						t->m_drawn_since_read.w = targetr.y;
				}
				else if (targetr.ywyw().eq(t->m_drawn_since_read.ywyw()) && targetr.z >= t->m_drawn_since_read.x)
				{
					if (targetr.x <= t->m_drawn_since_read.x)
						t->m_drawn_since_read.x = targetr.z;
					else if (targetr.z >= t->m_drawn_since_read.z)
						t->m_drawn_since_read.z = targetr.x;
				}

				if (t->readbacks_since_draw == 1)
					StashRead(t);

				if (exact_bp && read_end <= t->EndBlock())
					return true;
			}
		}
	}
	return true;
}

bool GSTextureCache::Move(u32 SBP, u32 SBW, u32 SPSM, int sx, int sy, u32 DBP, u32 DBW, u32 DPSM, int dx, int dy, int w, int h)
{
	BumpGeneration();
	if (SPSM == PSMZ24 && DPSM == PSMZ24 && GSDepthFormatMove::WholePages(SBP, SBW, sx, sy, DBP, DBW, dx, dy, w, h) &&
		MoveColourPagesIntoDepthTarget(SBP, SBW, sx, sy, DBP, DBW, dx, dy, w, h))
	{
		return true;
	}

	if (SBP == DBP && SPSM == DPSM && !GSLocalMemory::m_psm[SPSM].depth && ShuffleMove(SBP, SBW, SPSM, sx, sy, dx, dy, w, h))
		return true;

	if (SPSM == DPSM && SBW == 1 && SBW == DBW && PageMove(SBP, DBP, SBW, SPSM, sx, sy, dx, dy, w, h))
		return true;

	bool alpha_only = false;

	if (SPSM == PSMT8H && SPSM == DPSM)
		alpha_only = true;

	// TODO: In theory we could do channel swapping on the GPU, but we haven't found anything which needs it so far.
	// Not even going to go down the rabbit hole of palette formats on the GPU.. We shouldn't have any targets with P4/P8 anyway.
	const GSLocalMemory::psm_t& spsm_s = GSLocalMemory::m_psm[SPSM];
	const GSLocalMemory::psm_t& dpsm_s = GSLocalMemory::m_psm[DPSM];
	if (GSLocalMemory::m_psm[SPSM].bpp != GSLocalMemory::m_psm[DPSM].bpp || ((spsm_s.pal + dpsm_s.pal) != 0 && !alpha_only))
	{
		GL_CACHE("TC: Skipping HW move from 0x%X to 0x%X with SPSM=%s DPSM=%s", SBP, DBP, GSUtil::GetPSMName(SPSM), GSUtil::GetPSMName(DPSM));
		return false;
	}

	bool req_resize = false;

	// Save for later in case of page copy.
	const u32 start_SBP = SBP;
	const u32 start_DBP = DBP;

	if (m_expected_src_bp == static_cast<int>(SBP) && m_expected_dst_bp == static_cast<int>(DBP))
	{
		// Get the new position so we can work out the offset.
		GSVector4i rect_offset = TranslateAlignedRectByPage(m_remembered_src_bp, m_remembered_src_bp + 1, SBW, SPSM, GSVector4i(0, 0, SBW * 64, dy + h), SBP, SPSM, SBW, GSVector4i(sx, sy, sx + w, sy + h), false);
		rect_offset.x = rect_offset.x - sx;
		rect_offset.y = rect_offset.y - sy;
		sx += rect_offset.x;
		sy += rect_offset.y;
		dx += rect_offset.x;
		dy += rect_offset.y;
		req_resize = true;
		GL_INS("TC: Detected striped move, realigning from SBP %x->%x DBP %x->%x", SBP, m_remembered_src_bp, DBP, m_remembered_dst_bp);

		SBP = m_remembered_src_bp;
		DBP = m_remembered_dst_bp;
	}

	m_expected_src_bp = -1;
	m_remembered_src_bp = -1;
	m_expected_dst_bp = -1;
	m_remembered_dst_bp = -1;

	// Look for an exact match on the targets.
	GSTextureCache::Target* src = GetExactTarget(SBP, SBW, spsm_s.depth ? DepthStencil : RenderTarget, SBP);
	GSTextureCache::Target* dst = GetExactTarget(DBP, DBW, dpsm_s.depth ? DepthStencil : RenderTarget, DBP);

	if (alpha_only && (!dst || GSLocalMemory::m_psm[dst->m_TEX0.PSM].bpp != 32))
		return false;

	// Beware of the case where a game might create a larger texture by moving a bunch of chunks around.
	if (dst && DBP == SBP && dy > dst->m_unscaled_size.y)
	{
		const u32 new_DBP = DBP + (((dy / GSLocalMemory::m_psm[dst->m_TEX0.PSM].pgs.y) * DBW) << 5);

		dst = nullptr;

		DBP = new_DBP;
		dy = 0;

		dst = GetExactTarget(DBP, DBW, dpsm_s.depth ? DepthStencil : RenderTarget, DBP);
	}

	// Beware of the case where a game might create a larger texture by moving a bunch of chunks around.
	// We use dx/dy == 0 and the TBW check as a safeguard to make sure these go through to local memory.
	// We can also recreate the target if it's previously been created in the height cache with a valid size.
	// Good test case for this is the Xenosaga I cutscene transitions, or Gradius V.
	if (src && !dst && ((((dx == 0 && dy == 0) || (dx == sx && dy == sy && DBW == src->m_TEX0.TBW)) && ((static_cast<u32>(w) + 63) / 64) <= DBW) || HasTargetInHeightCache(DBP, DBW, DPSM, 10)))
	{
		GIFRegTEX0 new_TEX0 = {};
		new_TEX0.TBP0 = DBP;
		new_TEX0.TBW = DBW;
		new_TEX0.PSM = DPSM;

		const GSVector2i target_size = (dx == 0 && dy == 0) ? GetTargetSize(DBP, DBW, DPSM, Common::AlignUpPow2(w, 64), h) : GSVector2i(src->m_valid.z, src->m_valid.w);
		bool failed = false;
		dst = LookupDrawTarget(new_TEX0, target_size, src->m_scale, src->m_type, true, 0,
			GSConfig.PreloadFrameWithGSData, true, true, GSVector4i::zero(), false, false, false, nullptr, nullptr, -1, &failed);
		if (failed)
			return false;
		if (!dst)
		{
			dst = Target::Create(new_TEX0, target_size.x, target_size.y, src->m_scale, GSLocalMemory::m_psm[DPSM].depth, true);
			if (!dst) [[unlikely]]
				return false;
		}
		else // Expand if necessary (Silent hill 4 takes an old target which is smaller).
		{
			req_resize = true;

			// If it was matched to an old target, make sure to clear the other type and update its information.
			// Also update information if the buffer width of the new data is larger than the existing target.
			if (dst->m_was_dst_matched || static_cast<u32>(Common::AlignUpPow2(w, 64) / GSLocalMemory::m_psm[new_TEX0.PSM].pgs.x) > dst->m_TEX0.TBW)
			{
				dst->SetTEX0(new_TEX0);
			}
		}

		if (!dst)
			return false;

		dst->UpdateValidity(GSVector4i(dx, dy, dx + w, dy + h));
		dst->OffsetHack_modxy = src->OffsetHack_modxy;
	}

	if (!src || !dst || src->m_scale != dst->m_scale)
		return false;

	// If we have an offset, adjust the base positions
	if (src->m_TEX0.TBP0 != SBP)
	{
		const GSVector4i offset = TranslateAlignedRectByPage(src, SBP, SPSM, SBW, GSVector4i(0, 1).xxyy(), false);

		sx += offset.x;
		sy += offset.y;
	}

	if (dst->m_TEX0.TBP0 != DBP)
	{
		const GSVector4i offset = TranslateAlignedRectByPage(dst, DBP, DPSM, DBW, GSVector4i(0, 1).xxyy(), false);

		dx += offset.x;
		dy += offset.y;
		req_resize = true;
	}

	// Scale coordinates. Each offset names the first device pixel its native pixel owns, and the
	// extent is what both native rects own on the device grid (see ScaleMoveToDevice). An extent of
	// ceil(w * scale) is the span of a rect starting at native 0; at a fractional scale a rect
	// starting elsewhere can own one pixel fewer, and the extra pixel pushed a one-row scroll of a
	// full target one row past the texture and onto the CPU path.
	const float scale = src->m_scale;
	const DeviceMove device_move = ScaleMoveToDevice(sx, sy, dx, dy, w, h, scale);
	const int scaled_sx = device_move.src.x;
	const int scaled_sy = device_move.src.y;
	const int scaled_dx = device_move.dst.x;
	const int scaled_dy = device_move.dst.y;
	const int scaled_w = device_move.src.width();
	const int scaled_h = device_move.src.height();

	// The source isn't in our texture, otherwise it could falsely expand the texture causing a misdetection later, which then renders black.
	if ((scaled_sx + scaled_w) > src->m_texture->GetWidth() || (scaled_sy + scaled_h) > src->m_texture->GetHeight())
		return false;

	if (req_resize)
	{
		const GSVector2i target_size = GetTargetSize(DBP, DBW, DPSM, Common::AlignUpPow2(dx + w, 64), dy + h);
		dst->ResizeTexture(std::max(dst->m_unscaled_size.x, target_size.x), std::max(dst->m_unscaled_size.y, target_size.y));
	}
	// We don't want to copy "old" data that the game has overwritten with writes,
	// so flush any overlapping dirty area.
	if (!src->UpdateIfDirtyIntersects(GSVector4i(sx, sy, sx + w, sy + h)))
		return false;

	// The main point of HW moves is so GPU data can get used as sources. If we don't flush all writes,
	// we're not going to be able to use it as a source.
	if (!dst->Update())
		return false;

	// Invalidate any opposite targets.
	g_texture_cache->InvalidateVideoMemType(GSTextureCache::DepthStencil - dst->m_type, dst->m_TEX0.TBP0);

	// Expand the target when we used a more conservative size. Width grows too, as long as the
	// move stays inside the destination's buffer width: a small target the game later moves a
	// wider block into would otherwise send the move to the CPU, behind a synchronous readback.
	const int required_dw = scaled_dx + scaled_w;
	const int required_dh = scaled_dy + scaled_h;
	const bool grow_w = required_dw > dst->m_texture->GetWidth() && (dx + w) <= static_cast<int>(DBW * 64);
	if ((required_dw <= dst->m_texture->GetWidth() || grow_w) &&
		(grow_w || required_dh > dst->m_texture->GetHeight()))
	{
		int new_height = std::max(dy + h, dst->m_unscaled_size.y);
		if (new_height > GSRendererHW::MAX_FRAMEBUFFER_HEIGHT)
			return false;

		// Align height to page size, that way we don't do too many small resizes (Dark Cloud).
		new_height = Common::AlignUpPow2(new_height, static_cast<unsigned>(GSLocalMemory::m_psm[DPSM].bs.y));
		const int new_width = grow_w ?
			std::max(dst->m_unscaled_size.x, Common::AlignUpPow2(dx + w, static_cast<unsigned>(GSLocalMemory::m_psm[DPSM].pgs.x))) :
			dst->m_unscaled_size.x;

		// We don't recycle the old texture here, because the height cache will track the new size,
		// so the old size won't get created again.
		GL_INS("TC: Resize %dx%d target to %dx%d for move", dst->m_unscaled_size.x, dst->m_unscaled_size.y, new_width, new_height);
		GetTargetSize(DBP, DBW, DPSM, grow_w ? new_width : 0, new_height);

		if (!dst->ResizeTexture(new_width, new_height, false))
		{
			// Resize failed, probably ran out of VRAM, better luck next time. Fall back to CPU.
			// We injected the new height into the cache, so hopefully won't happen again.
			return false;
		}
	}

	// Make sure the copy doesn't go out of bounds (it shouldn't).
	if ((scaled_dx + scaled_w) > dst->m_texture->GetWidth() || (scaled_dy + scaled_h) > dst->m_texture->GetHeight())
		return false;
	GL_CACHE("TC: HW Move after draw %lld 0x%x[BW:%u PSM:%s] to 0x%x[BW:%u PSM:%s] <%d,%d->%d,%d> -> <%d,%d->%d,%d>", GSRendererHW::GetInstance()->s_n, SBP, SBW,
		GSUtil::GetPSMName(SPSM), DBP, DBW, GSUtil::GetPSMName(DPSM), sx, sy, sx + w, sy + h, dx, dy, dx + w, dy + h);

	const bool cover_whole_target = dst->m_type == RenderTarget && GSVector4i(dx, dy, dx + w, dy + h).rintersect(dst->m_valid).eq(dst->m_valid);
	if (!cover_whole_target && (!src->UnscaleRTAlpha() || !dst->UnscaleRTAlpha()))
		return false;

	// If the copies overlap, this is a validation error, so we need to copy to a temporary texture first.
	// Direct3D11 can't do partial depth copies so use a blit shader copy instead.
	// Direct3D12 can do partial depth copies but only with ProgrammableSamplePositions tier 1 so use blit shader copy instead.
	// Direct3D11/12 can't copy to the same texture it's reading from (except potentially with enhanced barriers with D3D12).
	// Performance is about the same between a gpu and shader copy so just always use shader copy to reduce complexity.
	const GSRendererType renderer = GSGetCurrentRenderer();
	const bool renderer_is_directx = (renderer == GSRendererType::DX11 || renderer == GSRendererType::DX12);
	if (SBP == DBP && (!(GSVector4i(sx, sy, sx + w, sy + h).rintersect(GSVector4i(dx, dy, dx + w, dy + h))).rempty() || renderer_is_directx))
	{
		GSTexture* tmp_texture = g_gs_device->CreateCompatible(src->m_texture, false);
		if (!tmp_texture)
		{
			Console.Error("(HW Move) Failed to allocate temporary %dx%d texture on HW move", w, h);
			return false;
		}

		if (tmp_texture->IsDepthLike())
		{
			const GSVector4 src_rect = GSVector4(scaled_sx, scaled_sy, scaled_sx + scaled_w, scaled_sy + scaled_h);
			const GSVector4 tmp_rect = src_rect / (GSVector4(tmp_texture->GetSize()).xyxy());
			const GSVector4 dst_rect = GSVector4(scaled_dx, scaled_dy, (scaled_dx + scaled_w), (scaled_dy + scaled_h));
			g_gs_device->StretchRectAuto(src->m_texture, tmp_rect, tmp_texture, src_rect, Nearest);
			g_gs_device->StretchRectAuto(tmp_texture, tmp_rect, dst->m_texture, dst_rect, Nearest);
		}
		else
		{
			if (SPSM == PSMT8H && SPSM == DPSM)
			{
				const GSVector4 src_rect = GSVector4(scaled_sx, scaled_sy, scaled_sx + scaled_w, scaled_sy + scaled_h);
				const GSVector4 tmp_rect = src_rect / (GSVector4(tmp_texture->GetSize()).xyxy());
				const GSVector4 dst_rect = GSVector4(scaled_dx, scaled_dy, (scaled_dx + scaled_w), (scaled_dy + scaled_h));
				g_gs_device->StretchRectAutoMask(src->m_texture, tmp_rect, tmp_texture, src_rect, false, false, false, true);
				g_gs_device->StretchRectAutoMask(tmp_texture, tmp_rect, dst->m_texture, dst_rect, false, false, false, true);
			}
			else
			{
				const GSVector4i src_rect = GSVector4i(scaled_sx, scaled_sy, scaled_sx + scaled_w, scaled_sy + scaled_h);
				// Fast memcpy()-like path for color targets.
				g_gs_device->CopyRect(src->m_texture, tmp_texture, src_rect, scaled_sx, scaled_sy);
				g_gs_device->CopyRect(tmp_texture, dst->m_texture, src_rect, scaled_dx, scaled_dy);
			}
		}

		g_gs_device->Recycle(tmp_texture);
	}
	else
	{
		const GSVector4 scaled_src_rect = GSVector4(scaled_sx, scaled_sy, scaled_sx + scaled_w, scaled_sy + scaled_h);
		const GSVector4 src_rect = scaled_src_rect / (GSVector4(src->m_texture->GetSize()).xyxy());
		if (SPSM == PSMT8H && SPSM == DPSM)
		{
			const GSVector4 dst_rect = GSVector4(scaled_dx, scaled_dy, (scaled_dx + scaled_w), (scaled_dy + scaled_h));
			g_gs_device->StretchRectAutoMask(src->m_texture, src_rect, dst->m_texture, dst_rect, false, false, false, true);
		}
		else if (src->m_type != dst->m_type)
		{
			const GSVector4 dst_rect = GSVector4(scaled_dx, scaled_dy, (scaled_dx + scaled_w), (scaled_dy + scaled_h));
			g_gs_device->StretchRectAuto(src->m_texture, src_rect, dst->m_texture, dst_rect,
				Nearest, dpsm_s.trbpp == 16 ? 16 : 32, dpsm_s.trbpp);
		}
		else if (src->m_texture->IsDepthLike())
		{
			const GSVector4 dst_rect = GSVector4(scaled_dx, scaled_dy, (scaled_dx + scaled_w), (scaled_dy + scaled_h));
			g_gs_device->StretchRectAuto(src->m_texture, src_rect, dst->m_texture, dst_rect, Nearest);
		}
		else
		{
			g_gs_device->CopyRect(src->m_texture, dst->m_texture, static_cast<GSVector4i>(scaled_src_rect), scaled_dx, scaled_dy);
		}
	}

	// You'd think we'd update to use the source valid bits, but it's not, because it might be copying some data which was uploaded and dirtied the target.
	// An example of this is Cross Channel - To All People where it renders a picture with 0x7f000000 FBMSK at 0x1180, which was all cleared to black on boot,
	// Then it moves it to 0x2e80, where some garbage has been loaded underneath, so we can't assume that's the only valid data.
	// We need to be cautious of the validity of the channels vs the format it's using, you don't want to set the alpha to true if it's only copying RGB.
	if (GSUtil::GetChannelMask(DPSM) & 0x7)
		dst->m_valid_rgb |= src->m_valid_rgb;

	// The copies above write every channel of the destination texture whatever DPSM says (a
	// PSMCT24 move finds 32-bit targets by base and width alone), and a move covers a rectangle,
	// not the valid rect, so no per-pixel claim about alpha survives it.
	dst->ResetAlphaKnown(GSAlphaKnownBits::Known::Nothing());

	if (GSUtil::GetChannelMask(DPSM) & 0x8)
	{
		if (DPSM != PSMT4HH)
			dst->m_valid_alpha_low |= src->m_valid_alpha_low;
		if (DPSM != PSMT4HL)
			dst->m_valid_alpha_high |= src->m_valid_alpha_high;
		dst->m_alpha_max = src->m_alpha_max;
		dst->m_alpha_min = src->m_alpha_min;
		dst->m_alpha_range |= src->m_alpha_range;
	}

	u32 page_mask = GSLocalMemory::IsPageAlignedMasked(src->m_TEX0.PSM, GSVector4i(sx, sy, sx + w, sy + h));
	if (((page_mask & 0x0f0f) == 0x0f0f || (page_mask & 0xf0f0) == 0xf0f0) && (w == GSLocalMemory::m_psm[src->m_TEX0.PSM].pgs.x || h == GSLocalMemory::m_psm[src->m_TEX0.PSM].pgs.y))
	{
		// Page copy
		if (w == GSLocalMemory::m_psm[src->m_TEX0.PSM].pgs.x && h == GSLocalMemory::m_psm[src->m_TEX0.PSM].pgs.y)
		{
			m_expected_src_bp = start_SBP + GS_BLOCKS_PER_PAGE;
			m_expected_dst_bp = start_DBP + GS_BLOCKS_PER_PAGE;
		}
		// Vertical Strips.
		else if (w == GSLocalMemory::m_psm[src->m_TEX0.PSM].pgs.x)
		{
			m_expected_src_bp = GSLocalMemory::GetStartBlockAddress(src->m_TEX0.TBP0, src->m_TEX0.TBW, src->m_TEX0.PSM, GSVector4i(sx + w, 0, sx + w + w, h));
			m_expected_dst_bp = GSLocalMemory::GetStartBlockAddress(dst->m_TEX0.TBP0, dst->m_TEX0.TBW, dst->m_TEX0.PSM, GSVector4i(dx + w, 0, dx + w + w, h));
		}
		// Horizontal Strips.
		else
		{
			m_expected_src_bp = GSLocalMemory::GetStartBlockAddress(src->m_TEX0.TBP0, src->m_TEX0.TBW, src->m_TEX0.PSM, GSVector4i(0, sy + h, w, sy + h + h));
			m_expected_dst_bp = GSLocalMemory::GetStartBlockAddress(dst->m_TEX0.TBP0, dst->m_TEX0.TBW, dst->m_TEX0.PSM, GSVector4i(0, dy + h, w, dy + h + h));
		}

		// Only check the source, the destination might need expanding.
		if (static_cast<u32>(m_expected_src_bp) < src->UnwrappedEndBlock() && static_cast<u32>(m_expected_src_bp) >= src->m_TEX0.TBP0)
		{
			m_remembered_src_bp = src->m_TEX0.TBP0;
			m_remembered_dst_bp = dst->m_TEX0.TBP0;
		}
		else // If the expected BP is not inside the source, don't bother
		{
			m_expected_src_bp = -1;
			m_remembered_src_bp = -1;
			m_expected_dst_bp = -1;
			m_remembered_dst_bp = -1;
		}
	}
	dst->UpdateValidity(GSVector4i(dx, dy, dx + w, dy + h));
	dst->UpdateDrawn(GSVector4i(dx, dy, dx + w, dy + h));

	if (cover_whole_target)
		dst->m_rt_alpha_scale = src->m_rt_alpha_scale;

	// Invalidate any sources that overlap with the target (since they're now stale).
	InvalidateVideoMem(g_gs_renderer->m_mem.GetOffset(DBP, DBW, DPSM), GSVector4i(dx, dy, dx + w, dy + h), false);
	// The move has already committed. A failed merge leaves the other target in the cache.
	CombineAlignedInsideTargets(dst);
	return true;
}

bool GSTextureCache::MoveColourPagesIntoDepthTarget(u32 SBP, u32 SBW, int sx, int sy, u32 DBP, u32 DBW, int dx, int dy, int w, int h)
{
	// The depth target has to end up exactly as the CPU fallback leaves it once it is uploaded again:
	// GSRendererHW::Move reads the colour target back into local memory (the drawn part of the
	// rectangle, unless dirty), GSLocalMemory::Move copies the low 24 bits of each word, the depth
	// target is marked dirty, and Target::Update later reads local memory in the depth layout and draws
	// it into the target. Every input of that chain has to be one this can reproduce on the GPU, or the
	// CPU path runs.

	// A depth target at the source is a depth-to-depth move, for the rest of Move().
	if (GetExactTarget(SBP, SBW, DepthStencil, SBP))
		return false;

	Target* const src = GetExactTarget(SBP, SBW, RenderTarget, SBP);
	Target* const dst = GetExactTarget(DBP, DBW, DepthStencil, DBP);
	if (!src || !dst || src->m_TEX0.TBP0 != SBP || dst->m_TEX0.TBP0 != DBP || src->m_scale != dst->m_scale)
		return false;
	if ((src->m_TEX0.PSM != PSMCT32 && src->m_TEX0.PSM != PSMCT24) || dst->m_TEX0.PSM != PSMZ24)
		return false;

	const GSVector4i src_r(sx, sy, sx + w, sy + h);
	const GSVector4i dst_r(dx, dy, dx + w, dy + h);

	// The readback takes the whole rectangle from the GPU only when all of it was drawn since the last
	// read and none of it is dirty; otherwise some of it would come from local memory.
	if (!src->m_drawn_since_read.rintersect(src_r).eq(src_r))
		return false;
	if (!src->m_dirty.empty() && !src->m_dirty.GetTotalRect(src->m_TEX0, src->m_unscaled_size).rintersect(src_r).rempty())
		return false;
	// Older uploads into the depth target would be drawn together with the moved data.
	if (!dst->m_dirty.empty())
		return false;
	if (src_r.z > src->m_unscaled_size.x || src_r.w > src->m_unscaled_size.y || dst_r.z > dst->m_unscaled_size.x ||
		dst_r.w > dst->m_unscaled_size.y)
	{
		return false;
	}
	// Target::Update also refreshes the temporary Z copy of its address.
	if (GetTemporaryZ() && GetTemporaryZInfo().ZBP == DBP)
		return false;

	// No other target may hold pages of either end: the readback would read it too, and the
	// destination's invalidation would mark or drop it.
	for (int type = 0; type < 2; type++)
	{
		for (Target* t : m_dst[type])
		{
			if (t == src || t == dst)
				continue;
			if (t->Overlaps(SBP, SBW, PSMCT32, src_r) || t->Overlaps(DBP, DBW, PSMZ24, dst_r))
				return false;
		}
	}

	// Holds left by earlier moves into these pages: one this move replaces in full holds nothing anyone will
	// read (the CPU move overwrites the same low 24 bits), anything else is written out first.
	BeforeLocalMemoryWrite(g_gs_renderer->m_mem.GetOffset(DBP, DBW, PSMZ24), dst_r, true);

	GSTexture* const native = g_gs_device->CreateRenderTarget(w, h, GSTexture::Format::Color, false);
	GSTexture* const words = g_gs_device->CreateRenderTarget(w, h, GSTexture::Format::Color, true);
	if (!native || !words) [[unlikely]]
	{
		if (native)
			g_gs_device->Recycle(native);
		if (words)
			g_gs_device->Recycle(words);
		return false;
	}

	GL_CACHE("TC: Z24 move of colour pages into a depth target on the GPU after draw %lld 0x%x[BW:%u] <%d,%d->%d,%d> -> 0x%x[BW:%u] <%d,%d>",
		GSRendererHW::GetInstance()->s_n, SBP, SBW, sx, sy, sx + w, sy + h, DBP, DBW, dx, dy);

	// What the readback hands local memory: the colour target point-sampled at native resolution
	// (GSTextureCache::Read). Only its RGB is moved.
	const float scale = src->m_scale;
	const GSVector4 src_uv = GSVector4(src_r) * GSVector4(scale) / GSVector4(src->m_texture->GetSize()).xyxy();
	g_gs_device->StretchRect(src->m_texture, src_uv, native, GSVector4(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h)),
		ShaderConvert::COPY, Nearest);

	// What Target::Update reads from local memory in the depth layout after the move: each 8x8 block of
	// a page takes the RGB of the colour block GSDepthFormatMove names, and the top byte, which a Z24
	// read expands from TEXA.TA0 = 0, is zero (the texture starts cleared and only RGB is written).
	const u32 pages = static_cast<u32>((w / GSDepthFormatMove::kPageW) * (h / GSDepthFormatMove::kPageH));
	const u32 nblocks = pages * GSDepthFormatMove::kBlocksX * GSDepthFormatMove::kBlocksY;
	std::vector<GSDevice::MultiStretchRect> blocks(nblocks);
	const GSVector4 inv_size = GSVector4(1.0f / static_cast<float>(w), 1.0f / static_cast<float>(h)).xyxy();
	u32 n = 0;
	for (int py = 0; py < h; py += GSDepthFormatMove::kPageH)
	{
		for (int px = 0; px < w; px += GSDepthFormatMove::kPageW)
		{
			for (int by = 0; by < GSDepthFormatMove::kBlocksY; by++)
			{
				for (int bx = 0; bx < GSDepthFormatMove::kBlocksX; bx++)
				{
					const GSVector2i cb = GSDepthFormatMove::ColourBlockForDepthBlock(bx, by);
					const GSVector4i from(px + cb.x * GSDepthFormatMove::kBlockW, py + cb.y * GSDepthFormatMove::kBlockH,
						px + (cb.x + 1) * GSDepthFormatMove::kBlockW, py + (cb.y + 1) * GSDepthFormatMove::kBlockH);
					const GSVector4i to(px + bx * GSDepthFormatMove::kBlockW, py + by * GSDepthFormatMove::kBlockH,
						px + (bx + 1) * GSDepthFormatMove::kBlockW, py + (by + 1) * GSDepthFormatMove::kBlockH);
					GSDevice::MultiStretchRect& b = blocks[n++];
					b.src = native;
					b.src_rect = GSVector4(from) * inv_size;
					b.dst_rect = GSVector4(to);
					b.filter = Nearest;
					b.wmask = static_cast<u8>(0x7);
				}
			}
		}
	}
	g_gs_device->DrawMultiStretchRects(blocks.data(), n, words, ShaderConvert::COPY);
	g_gs_device->Recycle(native);

	// Target::Update's draw of a depth target's dirty rectangle: stretched to its scale, bilinear when
	// upscaled, through the colour-to-depth conversion of the target's bit depth. Upscaled, the
	// conversion filters in the shader from fetched texels (SAMPLE_RGBA_DEPTH_BILN), which is what the
	// selector's filter picks; the sampler's own filter then reads nothing, so it is left at point.
	const bool upscaled = scale != 1.0f;
	GSDevice::MultiStretchRect drect;
	drect.src = words;
	drect.src_rect = GSVector4(0.0f, 0.0f, 1.0f, 1.0f);
	drect.dst_rect = GSVector4(dst_r) * GSVector4(scale);
	drect.filter = Nearest;
	drect.wmask = static_cast<u8>(0xF);
	const u32 bpp = GSLocalMemory::m_psm[dst->m_TEX0.PSM].bpp;
	const ShaderConvertSelector shader = GetConvertShader(GSTexture::Format::Color, dst->m_texture->GetFormat(), bpp, bpp, 0xF, BilnIf(upscaled));
	g_gs_device->DrawMultiStretchRects(&drect, 1, dst->m_texture, shader);
	dst->m_alpha_rects.Clear();

	// The target now holds what Target::Update would have drawn from local memory after the CPU move.
	dst->m_valid_rgb = true;
	dst->UpdateValidity(dst_r);

	// Its drawn-since-read area is what the CPU move leaves too: the move's dirty rectangle clears it when it
	// covers it (NoteDirtyAdded; the destination had no dirty rectangles, so this one is the only one), and
	// Target::Update does not add to it. The moved words are not in it: a readback of the target is not
	// exact for them once upscaled (the depth was drawn through the bilinear conversion), so they are held
	// apart, at native size, and written into local memory before anything reads or writes it there.
	if (dst->m_drawn_since_read.rintersect(dst_r).eq(dst->m_drawn_since_read))
		dst->m_drawn_since_read = GSVector4i::zero();
	HoldPages(dst, words, DBP, DBW, dst_r);

	// Sources over the destination are stale, as after any move.
	InvalidateVideoMem(g_gs_renderer->m_mem.GetOffset(DBP, DBW, PSMZ24), dst_r, false);
	return true;
}

namespace
{
	using PageBits = std::array<u64, GS_MAX_PAGES / 64>;

	void AddPages(PageBits& bits, u32 bp, u32 bw, u32 psm, const GSVector4i& r)
	{
		if (r.rempty())
			return;
		g_gs_renderer->m_mem.GetOffset(bp, bw, psm).loopPages(r, [&bits](u32 page) {
			page %= GS_MAX_PAGES;
			bits[page >> 6] |= u64(1) << (page & 63);
		});
	}

	bool PagesMeet(const PageBits& a, const PageBits& b)
	{
		for (size_t i = 0; i < a.size(); i++)
		{
			if (a[i] & b[i])
				return true;
		}
		return false;
	}
} // namespace

void GSTextureCache::HoldPages(Target* t, GSTexture* words, u32 bp, u32 bw, const GSVector4i& rect)
{
	HeldWords h;
	h.target = t;
	h.words = words;
	h.rect = rect;
	h.bp = bp;
	h.bw = bw;
	m_held.push_back(h);
	BumpGeneration();
	RebuildHeldPages();
	m_held_stats.held++;
}

void GSTextureCache::RebuildHeldPages()
{
	m_held_pages = {};
	m_held_block_lo = ~0u;
	m_held_block_hi = 0;
	for (const HeldWords& h : m_held)
	{
		AddPages(m_held_pages, h.bp, h.bw, PSMZ24, h.rect);
		m_held_block_lo = std::min(m_held_block_lo, GSLocalMemory::GetStartBlockAddress(h.bp, h.bw, PSMZ24, h.rect));
		m_held_block_hi = std::max(m_held_block_hi, GSLocalMemory::GetUnwrappedEndBlockAddress(h.bp, h.bw, PSMZ24, h.rect));
	}
}

const GSTextureCache::HeldWords* GSTextureCache::HeldBy(const Target* t) const
{
	for (const HeldWords& h : m_held)
	{
		if (h.target == t)
			return &h;
	}
	return nullptr;
}

void GSTextureCache::ReleaseHeld(Target* t)
{
	// The words stay held: local memory outlives the target, and they are what a CPU move left there.
	for (HeldWords& h : m_held)
	{
		if (h.target == t)
			h.target = nullptr;
	}
}

void GSTextureCache::DropHold(size_t i)
{
	GSTexture* const words = m_held[i].words;
	m_held.erase(m_held.begin() + static_cast<std::ptrdiff_t>(i));
	BumpGeneration();
	RebuildHeldPages();
	g_gs_device->Recycle(words);
	m_held_stats.dropped++;
}

void GSTextureCache::DropAllHeld()
{
	while (!m_held.empty())
		DropHold(m_held.size() - 1);
}

void GSTextureCache::MaterialiseHold(size_t i)
{
	// Readbacks are off: no target is ever written back, and these words are no different.
	if (!IsHardwareDownloadReadbackEnabled(GSConfig.HWDownloadMode))
	{
		DropHold(i);
		return;
	}

	const HeldWords h = m_held[i];
	m_held.erase(m_held.begin() + static_cast<std::ptrdiff_t>(i));
	BumpGeneration();
	RebuildHeldPages();

	GIFRegTEX0 TEX0 = {};
	TEX0.TBP0 = h.bp;
	TEX0.TBW = h.bw;
	TEX0.PSM = PSMZ24;

	// The words as the CPU move writes them: the low 24 bits of each, the top byte left alone. Synchronous,
	// like any read the reader would otherwise have made of the target.
	const GSVector4i& r = h.rect;
	const GSVector4i drc(0, 0, r.width(), r.height());
	std::unique_ptr<GSDownloadTexture> dl = g_gs_device->CreateDownloadTexture(drc.z, drc.w, GSTexture::Format::Color);
	if (dl)
	{
		g_gs_device->FlushBeforeReadback();
		dl->CopyFromTexture(drc, h.words, drc, 0, true);
		dl->Flush();
		if (dl->Map(drc))
		{
			WriteReadPixels(TEX0, r, drc, 0x00FFFFFFu, false, const_cast<u8*>(dl->GetMapPointer()), dl->GetMapPitch());
			dl->Unmap();
		}
	}
	else
	{
		Console.Error("TC: failed to download %dx%d held depth words at 0x%x", drc.z, drc.w, TEX0.TBP0);
	}

	g_gs_device->Recycle(h.words);
	m_held_stats.materialised++;
}

bool GSTextureCache::AnyHeldPage(u32 bp, u32 bw, u32 psm, const GSVector4i& r) const
{
	if (r.rempty())
		return false;
	// Every block of a held page is held, so a block range that misses the held ones misses their pages too.
	// This is what most callers get (a texture lookup per draw while a hold lasts); a range that wraps the
	// end of memory goes on to the page walk.
	const u32 lo = GSLocalMemory::GetStartBlockAddress(bp, bw, psm, r);
	const u32 hi = GSLocalMemory::GetUnwrappedEndBlockAddress(bp, bw, psm, r);
	if (hi < GS_MAX_BLOCKS && m_held_block_hi < GS_MAX_BLOCKS && (hi < m_held_block_lo || lo > m_held_block_hi))
		return false;
	bool hit = false;
	g_gs_renderer->m_mem.GetOffset(bp, bw, psm).pageLooperForRect(r).loopPagesWithBreak([this, &hit](u32 page) {
		page %= GS_MAX_PAGES;
		hit = (m_held_pages[page >> 6] >> (page & 63)) & 1;
		return !hit;
	});
	return hit;
}

void GSTextureCache::MaterialiseHeldPages(u32 bp, u32 bw, u32 psm, const GSVector4i& r)
{
	if (m_held.empty() || !AnyHeldPage(bp, bw, psm, r))
		return;

	PageBits asked = {};
	AddPages(asked, bp, bw, psm, r);
	for (size_t i = 0; i < m_held.size();)
	{
		PageBits held = {};
		AddPages(held, m_held[i].bp, m_held[i].bw, PSMZ24, m_held[i].rect);
		if (PagesMeet(asked, held))
			MaterialiseHold(i); // removes it
		else
			i++;
	}
}

void GSTextureCache::MaterialiseHeldBlocks(const u32* blocks, u32 count)
{
	if (m_held.empty())
		return;

	PageBits asked = {};
	bool any = false;
	for (u32 i = 0; i < count; i++)
	{
		const u32 page = (blocks[i] % GS_MAX_BLOCKS) / GS_BLOCKS_PER_PAGE;
		if ((m_held_pages[page >> 6] >> (page & 63)) & 1)
		{
			asked[page >> 6] |= u64(1) << (page & 63);
			any = true;
		}
	}
	if (!any)
		return;

	for (size_t i = 0; i < m_held.size();)
	{
		PageBits held = {};
		AddPages(held, m_held[i].bp, m_held[i].bw, PSMZ24, m_held[i].rect);
		if (PagesMeet(asked, held))
			MaterialiseHold(i);
		else
			i++;
	}
}

void GSTextureCache::MaterialiseHeldTexture(const GIFRegTEX0& TEX0, const GSVector2i* lod)
{
	if (m_held.empty())
		return;

	const auto level = [this](const GIFRegTEX0& L) {
		MaterialiseHeldPages(L.TBP0, L.TBW, L.PSM, GSVector4i(0, 0, 1 << L.TW, 1 << L.TH));
	};
	level(TEX0);
	if (lod)
	{
		for (int i = lod->x + 1; i <= lod->y && !m_held.empty(); i++)
			level(g_gs_renderer->GetTex0Layer(i));
	}
}

void GSTextureCache::MaterialiseAllHeld()
{
	while (!m_held.empty())
		MaterialiseHold(m_held.size() - 1);
}

void GSTextureCache::BeforeLocalMemoryWrite(const GSOffset& off, const GSVector4i& r, bool all_low_24)
{
	if (m_held.empty() || !AnyHeldPage(off.bp(), off.bw(), off.psm(), r))
		return;

	// Every 32-bit format has the same 64x32 page, so a rectangle of one that contains a whole-page held
	// rectangle at the same base and width writes every word of it, and at least its low 24 bits.
	const u32 psm = off.psm();
	const bool writes_low_24 = all_low_24 && (psm == PSMCT32 || psm == PSMCT24 || psm == PSMZ32 || psm == PSMZ24);
	PageBits asked = {};
	AddPages(asked, off.bp(), off.bw(), psm, r);
	for (size_t i = 0; i < m_held.size();)
	{
		const HeldWords& h = m_held[i];
		PageBits held = {};
		AddPages(held, h.bp, h.bw, PSMZ24, h.rect);
		if (!PagesMeet(asked, held))
		{
			i++;
			continue;
		}
		if (writes_low_24 && off.bp() == h.bp && off.bw() == h.bw && r.rintersect(h.rect).eq(h.rect))
			DropHold(i);
		else
			MaterialiseHold(i);
	}
}

bool GSTextureCache::ShuffleMove(u32 BP, u32 BW, u32 PSM, int sx, int sy, int dx, int dy, int w, int h)
{
	// What are we doing here? Final Fantasy XII uses moves to copy the contents of the RG channels to the BA channels,
	// by rendering in PSMCT32, and doing a PSMCT16 move with an 8x0 offset on the destination. This effectively reads
	// from the original red/green channels, and writes to the blue/alpha channels. Who knows why they did it this way,
	// when they could've used sprites, but it means that they had to offset the block pointer for each move. So, we
	// need to use tex-in-rt here to figure out what the offset into the original PSMCT32 texture was, and HLE the move.
	if (PSM != PSMCT16)
		return false;

	GL_CACHE("TC: Trying ShuffleMove: BP=%04X BW=%u PSM=%u SX=%d SY=%d DX=%d DY=%d W=%d H=%d", BP, BW, PSM, sx, sy, dx, dy, w, h);

	GSTextureCache::Target* tgt = nullptr;
	for (auto t : m_dst[RenderTarget])
	{
		if (t->m_TEX0.PSM == PSMCT32 && BP >= t->m_TEX0.TBP0 && BP <= t->EndBlock())
		{
			const SurfaceOffset so(ComputeSurfaceOffset(BP, BW, PSM, GSVector4i(sx, sy, sx + w, sy + h), t));
			if (so.is_valid)
			{
				tgt = t;
				GL_CACHE("TC: ShuffleMove: Surface offset %d,%d from BP %04X - %04X", so.b2a_offset.x, so.b2a_offset.y, BP, t->m_TEX0.TBP0);
				sx += so.b2a_offset.x;
				sy += so.b2a_offset.y;
				dx += so.b2a_offset.x;
				dy += so.b2a_offset.y;
				break;
			}
		}
	}
	if (!tgt)
	{
		GL_CACHE("TC: ShuffleMove: No target found");
		return false;
	}

	// Since we're only concerned with 32->16 shuffles, the difference should be 8x8 for this to work.
	const s32 diff_x = (dx - sx);
	if (std::abs(diff_x) != 8 || sy != dy)
	{
		GL_CACHE("TC: ShuffleMove: Difference is not 8 pixels");
		return false;
	}

	const bool read_ba = (diff_x < 0);
	const bool write_rg = (diff_x < 0);

	const GSVector4i bbox = write_rg ? GSVector4i(dx, dy, dx + w, dy + h) : GSVector4i(sx, sy, sx + w, sy + h);

	if ((read_ba || !write_rg) && !tgt->UnscaleRTAlpha())
		return false;

	if (!tgt->Update())
		return false;

	GSHWDrawConfig& config = GSRendererHW::GetInstance()->BeginHLEHardwareDraw(tgt->m_texture, nullptr, tgt->m_scale, tgt->m_texture, tgt->m_scale, bbox);
	config.colormask.wrgba = (write_rg ? (1 | 2) : (4 | 8));
	config.ps.process_ba = read_ba ? 1 : 0;
	config.ps.process_rg = !read_ba ? 1 : 0;
	config.ps.process_ba = !write_rg ? 2 : 0;
	config.ps.process_rg = write_rg ? 2 : 0;
	config.ps.shuffle_across = true;
	config.ps.write_rg = write_rg;
	config.ps.shuffle = true;
	GSRendererHW::GetInstance()->EndHLEHardwareDraw(false);

	if (!write_rg)
	{
		// Because we don't know the new alpha value which came from green, just go full paranoid.
		tgt->m_alpha_min = 0;
		tgt->m_alpha_max = 255;
		tgt->ResetAlphaKnown(GSAlphaKnownBits::Known::Nothing());
		tgt->m_alpha_range = true;
	}

	return true;
}

bool GSTextureCache::PageMove(u32 SBP, u32 DBP, u32 BW, u32 PSM, int sx, int sy, int dx, int dy, int w, int h)
{
	// Only supports 1-wide at the moment.
	pxAssert(BW == 1);

	const GSVector4i src = GSVector4i(sx, sy, sx + w, sy + h);
	const GSVector4i drc = GSVector4i(dx, dy, dx + w, dy + h);
	if (!GSLocalMemory::IsPageAligned(PSM, src) || !GSLocalMemory::IsPageAligned(PSM, drc))
		return false;

	// How many pages are we dealing with?
	const GSVector2i& pgs = GSLocalMemory::m_psm[PSM].pgs;
	const u32 num_pages = (h / pgs.y) * BW;
	const u32 src_page_offset = ((sy / pgs.y) * BW) + (sx / pgs.x);
	const u32 src_block_end = SBP + (((src_page_offset + num_pages) * GS_BLOCKS_PER_PAGE) - 1);
	const u32 dst_page_offset = ((dy / pgs.y) * BW) + (dx / pgs.x);
	const u32 dst_block_end = DBP + (((dst_page_offset + num_pages) * GS_BLOCKS_PER_PAGE) - 1);
	pxAssert(num_pages > 0);
	GL_PUSH("TC: GSTextureCache::PageMove(): %u pages, with offset of %u src %u dst", num_pages, src_page_offset,
		dst_page_offset);

	// Find our targets.
	Target* stgt = nullptr;
	Target* dtgt = nullptr;
	for (int type = 0; type < 2; type++)
	{
		for (Target* tgt : m_dst[type])
		{
			// We _could_ do compatible bits here maybe?
			if (tgt->m_TEX0.PSM != PSM)
				continue;

			// Check that the end block is in range. If it's not, we can't do this, and have to fall back to local memory.
			const u32 tgt_end = tgt->UnwrappedEndBlock();
			if (tgt->m_TEX0.TBP0 <= SBP && src_block_end <= tgt_end)
				stgt = tgt;
			if (tgt->m_TEX0.TBP0 <= DBP && dst_block_end <= tgt_end)
				dtgt = tgt;

			if (stgt && dtgt)
				break;
		}

		if (stgt && dtgt)
			break;
	}
	if (!stgt || !dtgt)
	{
		GL_INS("TC: Targets not found.");
		return false;
	}

	// Double-check that we're not copying to a non-page-aligned target.
	if (((SBP - stgt->m_TEX0.TBP0) % GS_BLOCKS_PER_PAGE) != 0 || ((DBP - dtgt->m_TEX0.TBP0) % GS_BLOCKS_PER_PAGE) != 0)
	{
		GL_INS("TC: Effective SBP of %x or DBP of %x is not page aligned.", SBP - stgt->m_TEX0.TBP0, DBP - dtgt->m_TEX0.TBP0);
		return false;
	}

	// We don't want to copy "old" data that the game has overwritten with writes,
	// so flush any overlapping dirty area.
	// We pass that this is an invalidation to the translate function just to get a rough rect, we don't care if it's slightly for an overlap check.
	if (!stgt->UpdateIfDirtyIntersects(TranslateAlignedRectByPage(stgt, SBP, PSM, BW, GSVector4i(sx, sy, sx + w, sy + h), true)))
		return false;

	// The main point of HW moves is so GPU data can get used as sources. If we don't flush all writes,
	// we're not going to be able to use it as a source.
	if (!dtgt->Update())
		return false;

	// Need to offset based on the target's actual BP.
	const u32 real_src_offset = ((SBP - stgt->m_TEX0.TBP0) / GS_BLOCKS_PER_PAGE) + src_page_offset;
	const u32 real_dst_offset = ((DBP - dtgt->m_TEX0.TBP0) / GS_BLOCKS_PER_PAGE) + dst_page_offset;
	CopyPages(stgt, stgt->m_TEX0.TBW, real_src_offset, dtgt, dtgt->m_TEX0.TBW, real_dst_offset, num_pages);
	return true;
}

void GSTextureCache::CopyPages(Target* src, u32 sbw, u32 src_offset, Target* dst, u32 dbw, u32 dst_offset, u32 num_pages, ShaderConvert shader)
{
	GL_PUSH("TC: GSTextureCache::CopyPages(): %u pages at %x[eff %x] BW %u to %x[eff %x] BW %u", num_pages,
		src->m_TEX0.TBP0, src->m_TEX0.TBP0 + src_offset, sbw, dst->m_TEX0.TBP0, dst->m_TEX0.TBP0 + dst_offset, dbw);

	// Create rectangles for the pages.
	const GSVector2i& pgs = GSLocalMemory::m_psm[dst->m_TEX0.PSM].pgs;
	const GSVector4i page_rc = GSVector4i::loadh(pgs);
	const GSVector4 src_size = GSVector4(src->GetUnscaledSize()).xyxy();
	const GSVector4 dst_scale = GSVector4(dst->GetScale());
	GSDevice::MultiStretchRect* rects = static_cast<GSDevice::MultiStretchRect*>(alloca(sizeof(GSDevice::MultiStretchRect) * num_pages));
	for (u32 i = 0; i < num_pages; i++)
	{
		const u32 src_page_num = src_offset + i;
		const GSVector2i src_offset = GSVector2i((src_page_num % sbw) * pgs.x, (src_page_num / sbw) * pgs.y);
		const u32 dst_page_num = dst_offset + i;
		const GSVector2i dst_offset = GSVector2i((dst_page_num % dbw) * pgs.x, (dst_page_num / dbw) * pgs.y);

		const GSVector4i src_rect = page_rc + GSVector4i(src_offset).xyxy();
		const GSVector4i dst_rect = page_rc + GSVector4i(dst_offset).xyxy();

		GL_INS("TC: Copy page %u @ <%d,%d=>%d,%d> to %u @ <%d,%d=>%d,%d>", src_page_num, src_rect.x, src_rect.y, src_rect.z,
			src_rect.w, dst_page_num, dst_rect.x, dst_rect.y, dst_rect.z, dst_rect.w);

		GSDevice::MultiStretchRect& rc = rects[i];
		rc.src = src->m_texture;
		rc.src_rect = GSVector4(src_rect) / src_size;
		rc.dst_rect = GSVector4(dst_rect) * dst_scale;
		rc.filter = Nearest;
		rc.wmask.wrgba = 0xf;
	}

	// No need to sort here, it's all from the same texture.
	g_gs_device->DrawMultiStretchRects(rects, num_pages, dst->m_texture, shader);
	dst->m_alpha_rects.Clear();
}

GSTextureCache::Target* GSTextureCache::GetExactTarget(u32 BP, u32 BW, int type, u32 end_bp)
{
	auto& rts = m_dst[type];
	for (auto it = rts.begin(); it != rts.end(); ++it) // Iterate targets from MRU to LRU.
	{
		Target* t = *it;
		const u32 tgt_bw = std::max(t->m_TEX0.TBW, 1U);
		if ((t->m_TEX0.TBP0 == BP || (GSConfig.UserHacks_TextureInsideRt >= GSTextureInRtMode::InsideTargets && t->m_TEX0.TBP0 < BP && !(BP & 0x1f) && (((BP - t->m_TEX0.TBP0) >> 5) % tgt_bw) == 0)) && tgt_bw == BW && t->UnwrappedEndBlock() >= end_bp)
		{
			rts.MoveFront(it.Index());
			return t;
		}
	}

	return nullptr;
}

GSTextureCache::Target* GSTextureCache::GetTargetWithSharedBits(u32 BP, u32 PSM) const
{
	auto& rts = m_dst[GSLocalMemory::m_psm[PSM].depth ? DepthStencil : RenderTarget];
	for (auto it = rts.begin(); it != rts.end(); ++it) // Iterate targets from MRU to LRU.
	{
		Target* t = *it;
		const u32 t_psm = (t->HasValidAlpha()) ? t->m_TEX0.PSM & ~0x1 : t->m_TEX0.PSM;
		if (GSUtil::HasSharedBits(PSM, t_psm) && (t->m_TEX0.TBP0 == BP || (GSConfig.UserHacks_TextureInsideRt >= GSTextureInRtMode::InsideTargets && t->m_TEX0.TBP0 < BP && t->UnwrappedEndBlock() > BP)))
			return t;
	}

	return nullptr;
}

GSTextureCache::Target* GSTextureCache::FindOverlappingTarget(GSTextureCache::Target* target) const
{
	for (int i = 0; i < 2; i++)
	{
		for (Target* tgt : m_dst[i])
		{
			if (tgt == target)
				continue;

			if (CheckOverlap(tgt->m_TEX0.TBP0, tgt->EndBlock(), target->m_TEX0.TBP0, target->EndBlock()))
				return tgt;
		}
	}

	return nullptr;
}

GSTextureCache::Target* GSTextureCache::FindOverlappingTarget(u32 BP, u32 end_bp) const
{
	for (int i = 0; i < 2; i++)
	{
		for (Target* tgt : m_dst[i])
		{
			if (CheckOverlap(tgt->m_TEX0.TBP0, tgt->EndBlock(), BP, end_bp))
				return tgt;
		}
	}

	return nullptr;
}

GSTextureCache::Target* GSTextureCache::FindOverlappingTarget(u32 BP, u32 BW, u32 PSM, GSVector4i rc) const
{
	const u32 end_bp = GSLocalMemory::GetUnwrappedEndBlockAddress(BP, BW, PSM, rc);
	return FindOverlappingTarget(BP, end_bp);
}

GSVector2i GSTextureCache::GetTargetSize(u32 bp, u32 fbw, u32 psm, s32 min_width, s32 min_height, bool can_expand)
{
	TargetHeightElem search = {};
	search.bp = bp;
	search.fbw = fbw;
	search.psm = psm;
	search.width = min_width;
	search.height = min_height;

	for (auto it = m_target_heights.begin(); it != m_target_heights.end(); ++it)
	{
		TargetHeightElem& elem = const_cast<TargetHeightElem&>(*it);
		if (elem.bits == search.bits)
		{
			if (can_expand)
			{
				if (elem.width < min_width || elem.height < min_height)
				{
					DbgCon.WriteLn("TC: Expand size at %x %u %u from %ux%u to %ux%u", bp, fbw, psm, elem.width, elem.height,
						min_width, min_height);
				}

				elem.width = std::max(elem.width, min_width);
				elem.height = std::max(elem.height, min_height);
			}

			m_target_heights.MoveFront(it.Index());
			elem.age = 0;
			return GSVector2i(elem.width, elem.height);
		}
	}

	DbgCon.WriteLn("TC: New size at %x %u %u: %ux%u draw %lld", bp, fbw, psm, min_width, min_height, GSRendererHW::GetInstance()->s_n);
	m_target_heights.push_front(search);
	return GSVector2i(min_width, min_height);
}

GSVector4i GSTextureCache::PeekTargetHeight(u32 bp, u32 fbw, u32 psm) const
{
	TargetHeightElem search = {};
	search.bp = bp;
	search.fbw = fbw;
	search.psm = psm;

	for (auto it = m_target_heights.begin(); it != m_target_heights.end(); ++it)
	{
		const TargetHeightElem& elem = *it;
		if (elem.bits == search.bits)
			return GSVector4i(elem.width, elem.height, static_cast<int>(elem.age), 1);
	}
	return GSVector4i::zero();
}

bool GSTextureCache::HasTargetInHeightCache(u32 bp, u32 fbw, u32 psm, u32 max_age, bool move_front)
{
	TargetHeightElem search = {};
	search.bp = bp;
	search.fbw = fbw;
	search.psm = psm;

	for (auto it = m_target_heights.begin(); it != m_target_heights.end(); ++it)
	{
		TargetHeightElem& elem = const_cast<TargetHeightElem&>(*it);
		if (elem.bits == search.bits)
		{
			if (elem.age > max_age)
				return false;

			if (move_front)
				m_target_heights.MoveFront(it.Index());

			return true;
		}
	}

	return false;
}

bool GSTextureCache::Has32BitTarget(u32 bp)
{
	// Look for 32-bit targets at the matching block.
	for (auto i = m_dst[RenderTarget].begin(); i != m_dst[RenderTarget].end(); ++i)
	{
		const Target* const t = *i;
		if (bp == t->m_TEX0.TBP0 && t->m_32_bits_fmt)
		{
			// May as well move it to the front, because we're going to be looking it up again.
			m_dst[RenderTarget].MoveFront(i.Index());
			return true;
		}
	}

	// Try depth.
	for (auto i = m_dst[DepthStencil].begin(); i != m_dst[DepthStencil].end(); ++i)
	{
		const Target* const t = *i;
		if (bp == t->m_TEX0.TBP0 && t->m_32_bits_fmt)
		{
			// May as well move it to the front, because we're going to be looking it up again.
			m_dst[DepthStencil].MoveFront(i.Index());
			return true;
		}
	}

	return false;
}

// Hack: remove Target that are strictly included in current rt. Typically uses for FMV
// For example, game is rendered at 0x800->0x1000, fmv will be uploaded to 0x0->0x2800
// FIXME In theory, we ought to report the data from the sub rt to the main rt. But let's
// postpone it for later.
void GSTextureCache::InvalidateVideoMemSubTarget(GSTextureCache::Target* rt)
{
	if (!rt)
		return;

	auto& list = m_dst[RenderTarget];

	for (auto i = list.begin(); i != list.end();)
	{
		Target* t = *i;

		if ((t->m_TEX0.TBP0 > rt->m_TEX0.TBP0) && (t->EndBlock() < rt->EndBlock()) && (t->m_TEX0.TBW == rt->m_TEX0.TBW) && (t->m_TEX0.TBP0 < t->EndBlock()))
		{
			GL_INS("TC: InvalidateVideoMemSubTarget: rt 0x%x -> 0x%x, sub rt 0x%x -> 0x%x",
				rt->m_TEX0.TBP0, rt->EndBlock(), t->m_TEX0.TBP0, t->EndBlock());

			// Need to also remove any sources which reference this target.
			InvalidateSourcesFromTarget(t);

			i = list.erase(i);
			delete t;
		}
		else
		{
			++i;
		}
	}
}

void GSTextureCache::RemoveTarget(Target* t)
{
	if (!t)
		return;

	m_read_stash.valid = false;
	InvalidateSourcesFromTarget(t);

	auto& list = m_dst[t->m_type];
	for (auto i = list.begin(); i != list.end(); ++i)
	{
		if (*i == t)
		{
			list.erase(i);
			delete t;
			return;
		}
	}
}

bool GSTextureCache::SourceTakesTargetTexture(Source* src, const Target* t)
{
	if (!SourceSharesTargetTexture(src, t))
		return false;
	src->m_target_direct = false;
	src->m_shared_texture = false;
	return true;
}

void GSTextureCache::InvalidateSourcesFromTarget(Target* t, Source* keep)
{
	if (keep && keep->m_from_target == t)
	{
		if (SourceTakesTargetTexture(keep, t))
			t->m_texture = nullptr;
		keep->m_from_target = nullptr;
	}

	for (auto it = m_src.m_surfaces.begin(); it != m_src.m_surfaces.end();)
	{
		Source* src = *it++;
		if (src->m_from_target == t)
		{
			GL_CACHE("TC: Removing source at %x referencing target", src->m_TEX0.TBP0);
			m_src.RemoveAt(src);
		}
	}
}

void GSTextureCache::ReplaceSourceTexture(Source* s, GSTexture* new_texture, float new_scale,
	const GSVector2i& new_unscaled_size, HashCacheEntry* hc_entry, bool new_texture_is_shared)
{
	pxAssert(!hc_entry || !new_texture_is_shared);
	BumpGeneration();

	if (s->m_from_hash_cache)
	{
		pxAssert(s->m_from_hash_cache->refcount > 0);
		if ((--s->m_from_hash_cache->refcount) == 0)
			s->m_from_hash_cache->age = 0;
	}
	else if (!s->m_shared_texture)
	{
		m_source_memory_usage -= s->m_texture->GetMemUsage();
		g_gs_device->Recycle(s->m_texture);
	}

	s->m_texture = new_texture;
	s->m_shared_texture = new_texture_is_shared;
	s->m_from_hash_cache = hc_entry;
	s->m_unscaled_size = new_unscaled_size;
	s->m_scale = new_scale;

	if (s->m_from_hash_cache)
		s->m_from_hash_cache->refcount++;
	else if (!s->m_shared_texture)
		m_source_memory_usage += s->m_texture->GetMemUsage();
}

void GSTextureCache::SetSourceTexture(Source* s, GSTexture* texture, const GSVector2i& unscaled_size, u32 psm)
{
	BumpGeneration();
	s->m_texture = texture;
	s->m_unscaled_size = unscaled_size;
	s->m_TEX0.PSM = psm;
}

void GSTextureCache::IncAge()
{
	static constexpr int max_age = 3;
	static constexpr int max_preload_age = 30;

	// You can't use m_map[page] because Source* are duplicated on several pages.
	for (auto i = m_src.m_surfaces.begin(); i != m_src.m_surfaces.end();)
	{
		Source* s = *i;

		++i;
		if (++s->m_age > ((!s->m_from_hash_cache && s->CanPreload()) ? max_preload_age : max_age))
			m_src.RemoveAt(s);
	}

	AgeHashCache();

	// As of 04/15/2024 this is s et to 60 (just 1 second of targets), which should be fine now as it doesn't destroy targets which haven't been covered.
	//
	// For reference, here are some games sensitive to killing old targets:
	// Original maxage was 4 here, Xenosaga 2 needs at least 240, else it flickers on scene transitions.
	// ffx intro scene changes leave the old image untouched for a couple of frames and only then start using it
	// Disgaea 2 fmv when booting the game through the BIOS
	static constexpr int max_rt_age = 60;

	// Toss and recompute sizes after 2 seconds of not being used. Should be sufficient for most loading screens.
	static constexpr int max_size_age = 120;

	for (int type = 0; type < 2; type++)
	{
		auto& list = m_dst[type];
		for (auto i = list.begin(); i != list.end();)
		{
			Target* t = *i;

			if (++t->m_age > max_rt_age)
			{
				const Target* overlapping_tgt = FindOverlappingTarget(t);

				if (overlapping_tgt != nullptr || t->m_dirty.GetTotalRect(t->m_TEX0, GSVector2i(t->m_valid.width(), t->m_valid.height())).rintersect(t->m_valid).eq(t->m_valid))
				{
					i = list.erase(i);
					GL_CACHE("TC: Remove Target(%s): (0x%x) due to age", to_string(type),
						t->m_TEX0.TBP0);

					delete t;
				}
				else
				{
					GL_CACHE("TC: Extending life of target for %x", t->m_TEX0.TBP0);
					t->m_age = 10;
					++i;
				}
			}
			else
			{
				++i;
			}
		}
	}

	for (auto it = m_target_heights.begin(); it != m_target_heights.end();)
	{
		TargetHeightElem& elem = const_cast<TargetHeightElem&>(*it);
		if (elem.age >= max_size_age)
		{
			it = m_target_heights.erase(it);
		}
		else
		{
			elem.age++;
			++it;
		}
	}
}

//Fixme: Several issues in here. Not handling depth stencil, pitch conversion doesnt work.
GSTextureCache::Source* GSTextureCache::CreateSource(const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA, const GIFRegCLAMP& CLAMP, Target* dst, int x_offset, int y_offset, const GSVector2i* lod, const GSVector4i* src_range, GSTexture* gpu_clut, SourceRegion region, bool force_temp)
{
	const GSLocalMemory::psm_t& psm = GSLocalMemory::m_psm[TEX0.PSM];
	Source* src = new Source(TEX0, TEXA);

	// For debugging, we have an option to force copies instead of sampling the target directly.
	static constexpr bool force_target_copy = false;

	// Normally we wouldn't use the region with targets, but for the case where we're drawing UVs and the
	// clamp rectangle exceeds the TW/TH (which is now unused), we do need to use it. Timesplitters 2 does
	// its frame blending effect using a smaller TW/TH, *and* triangles instead of sprites just to be extra
	// annoying.
	// Be careful with offset targets as we can end up sampling the wrong part/not enough, but TW/TH can be nonsense, so we take the biggest one if there is an RT(dst).
	// DBZ BT3 uses a region clamp offset when processing 2 player split screen and they set it 1 pixel too wide, meaning this code gets triggered.
	// TS2 has junk small TW and TH, but the region makes more sense for the draw.
	int tw = std::max(region.IsFixedTEX0W(1 << TEX0.TW) ? static_cast<int>(region.GetWidth()) : (1 << TEX0.TW), dst ? (1 << TEX0.TW) : 0);
	int th = std::max(region.IsFixedTEX0H(1 << TEX0.TH) ? static_cast<int>(region.GetHeight()) : (1 << TEX0.TH), dst ? (1 << TEX0.TH) : 0);

	int tlevels = 1;
	if (lod)
	{
		// lod won't contain the full range when using basic mipmapping, only that
		// which is hashed, so we just allocate the full thing.
		tlevels = GSConfig.HWMipmap ? std::min(lod->y - lod->x + 1, GSDevice::GetMipmapLevelsForSize(tw, th)) : -1;
		src->m_lod = *lod;
	}

	bool hack = false;
	bool channel_shuffle = dst && (TEX0.PSM == PSMT8) && (GSRendererHW::GetInstance()->TestChannelShuffle(dst));

	if (dst && (x_offset != 0 || y_offset != 0) && (TEX0.PSM != PSMT8 || channel_shuffle))
	{
		const float scale = dst->m_scale;
		// The offset names the first device pixel its native pixel owns, and the extent is what the
		// native rect owns from there. Truncating the offset read the copy one device column and row
		// early, out of the previous native pixel; ceiling the extent on its own read one past the
		// rect's far edge.
		const int x = ScaleNativeToDevice(x_offset, scale);
		const int y = ScaleNativeToDevice(y_offset, scale);
		const int w = ScaleNativeSpanToDevice(x_offset, tw, scale);
		const int h = ScaleNativeSpanToDevice(y_offset, th, scale);

		const GSVector4i read_rect = GSVector4i(x_offset, y_offset, x_offset + tw, y_offset + th);
		// Do this first as we could be adding in alpha from an upgraded 24bit target. if the rect intersects a dirty area.
		if (!dst->m_dirty.empty() && !read_rect.rintersect(dst->m_dirty.GetTotalRect(dst->m_TEX0, dst->m_unscaled_size)).rempty() && !dst->Update())
		{
			delete src;
			return nullptr;
		}

		// If we have a source larger than the target (from tex-in-rt), texelFetch() for target region will return black.
		if constexpr (force_target_copy)
		{
			// If we have a source larger than the target, we need to clear it, otherwise we'll read junk
			const bool outside_target = ((x + w) > dst->m_texture->GetWidth() || (y + h) > dst->m_texture->GetHeight());
			GSTexture::Usage usage = outside_target ? dst->m_texture->GetUsage() : GSTexture::Texture;
			GSTexture* sTex = dst->m_texture;
			GSTexture* dTex = g_gs_device->FetchSurface(usage, w, h, outside_target ? 1 : tlevels, sTex->GetFormat(), true, PreferReusedLabelledTexture());
			if (!dTex) [[unlikely]]
			{
				Console.Error("Failed to allocate %dx%d texture for offset source", w, h);
				delete src;
				return nullptr;
			}

			m_target_memory_usage += dTex->GetMemUsage();

			// copy the rt in
			const GSVector4i area(GSVector4i(x, y, x + w, y + h).rintersect(GSVector4i(sTex->GetSize()).zwxy()));
			if (!area.rempty())
			{
				if (dst->m_rt_alpha_scale)
				{
					const GSVector4 sRectF = GSVector4(area) / GSVector4(1, 1, sTex->GetWidth(), sTex->GetHeight());
					g_gs_device->StretchRect(sTex, sRectF, dTex, GSVector4(area), ShaderConvert::RTA_DECORRECTION, Nearest);
				}
				else
					g_gs_device->CopyRect(sTex, dTex, area, 0, 0);
			}

			src->m_texture = dTex;
			src->m_unscaled_size = GSVector2i(tw, th);
		}
		else
		{
			GL_CACHE("TC: Sample offset (%d,%d) reduced region directly from target: %dx%d -> %dx%d @ %d,%d",
				dst->m_texture->GetWidth(), x_offset, y_offset, dst->m_texture->GetHeight(), w, h, x_offset, y_offset);

			if (!GSRendererHW::GetInstance()->IsTBPFrameOrZ(TEX0.TBP0) || !channel_shuffle)
			{
				if (x_offset < 0)
					src->m_region.SetX(x_offset, region.GetMaxX() + x_offset);
				else
					src->m_region.SetX(x_offset, x_offset + tw);
				if (y_offset < 0)
					src->m_region.SetY(y_offset, region.GetMaxY() + y_offset);
				else
					src->m_region.SetY(y_offset, y_offset + th);
			}

			src->m_target_direct = true;
			src->m_texture = dst->m_texture;
			src->m_unscaled_size = dst->m_unscaled_size;
			src->m_shared_texture = true;

			if (channel_shuffle)
				m_temporary_source = src;
		}

		// Invalidate immediately on recursive draws, because if we don't here, InvalidateVideoMem() will.
		if (GSRendererHW::GetInstance()->IsTBPFrameOrZ(dst->m_TEX0.TBP0))
			m_temporary_source = src;

		// Keep a trace of origin of the texture
		src->m_scale = scale;
		src->SetEndBlock(dst->EndBlock());
		src->m_target = true;
		src->m_from_target = dst;
		src->m_from_target_TEX0 = dst->m_TEX0;

		src->m_valid_alpha_minmax = true;
		if ((src->m_TEX0.PSM & 0xf) == PSMCT24)
		{
			src->m_alpha_minmax.first = TEXA.AEM ? 0 : TEXA.TA0;
			src->m_alpha_minmax.second = TEXA.TA0;
		}
		else
		{
			src->m_alpha_minmax.first = dst->m_alpha_min;
			src->m_alpha_minmax.second = dst->m_alpha_max;

			if (!dst->m_32_bits_fmt)
			{
				const bool using_both = (src->m_alpha_minmax.first ^ src->m_alpha_minmax.second) & 128;
				const bool using_ta1 = (src->m_alpha_minmax.second & 128);

				src->m_alpha_minmax.first = TEXA.AEM ? 0 : (using_both ? std::min(TEXA.TA1, TEXA.TA0) : (using_ta1 ? TEXA.TA1 : TEXA.TA0));
				src->m_alpha_minmax.second = (using_both ? std::max(TEXA.TA1, TEXA.TA0) : (using_ta1 ? TEXA.TA1 : TEXA.TA0));
			}
		}
		src->m_32_bits_fmt = dst->m_32_bits_fmt;

		if (psm.pal > 0)
		{
			// Attach palette for GPU texture conversion
			AttachPaletteToSource(src, psm.pal, true, true);
		}

#ifdef PCSX2_DEVBUILD
		if (GSConfig.UseDebugDevice)
		{
			if (psm.pal > 0)
			{
				src->m_texture->SetDebugName(TinyString::from_format("Offset {},{} from 0x{:X} {} CBP 0x{:X}", x_offset, y_offset,
					static_cast<u32>(TEX0.TBP0), GSUtil::GetPSMName(TEX0.PSM), static_cast<u32>(TEX0.CBP)));
			}
			else
			{
				src->m_texture->SetDebugName(TinyString::from_format("Offset {},{} from 0x{:X} {} ", x_offset, y_offset,
					static_cast<u32>(TEX0.TBP0), GSUtil::GetPSMName(TEX0.PSM), static_cast<u32>(TEX0.CBP)));
			}
		}
#endif
	}
	else if (dst)
	{
		// TODO: clean up this mess

		ShaderConvertSelector shader = GetConvertShader(dst->m_texture->GetFormat(), GSTexture::Format::Color);
		channel_shuffle = GSRendererHW::GetInstance()->TestChannelShuffle(dst);

		const bool is_8bits = TEX0.PSM == PSMT8 && !channel_shuffle;
		if (is_8bits)
		{
			GL_INS("TC: Reading RT as a packed-indexed 8 bits format");
			shader = GSLocalMemory::m_psm[dst->m_TEX0.PSM].bpp == 16 ? ShaderConvert::RGB5A1_TO_8I : ShaderConvert::RGBA_TO_8I;
		}

#ifdef ENABLE_OGL_DEBUG
		if (TEX0.PSM == PSMT4)
		{
			GL_INS("TC: ERROR: Reading RT as a packed-indexed 4 bits format is not supported");
		}
#endif

		if (GSLocalMemory::m_psm[TEX0.PSM].bpp > 8)
		{
			src->m_32_bits_fmt = dst->m_32_bits_fmt;
		}

		// Keep a trace of origin of the texture
		src->m_target = true;
		src->m_unscaled_size = GSVector2i(std::min(dst->m_unscaled_size.x, tw), std::min(dst->m_unscaled_size.y, th));
		src->m_from_target = dst;
		src->m_from_target_TEX0 = dst->m_TEX0;
		src->m_valid_rect = dst->m_valid;
		src->SetEndBlock(dst->EndBlock());

		// Do this first as we could be adding in alpha from an upgraded 24bit target. if the rect intersects a dirty area.
		if (!dst->m_dirty.empty() && !src_range->rintersect(dst->m_dirty.GetTotalRect(dst->m_TEX0, dst->m_unscaled_size)).rempty() && !dst->Update())
		{
			delete src;
			return nullptr;
		}

		src->m_valid_alpha_minmax = true;
		if ((src->m_TEX0.PSM & 0xf) == PSMCT24)
		{
			src->m_alpha_minmax.first = TEXA.AEM ? 0 : TEXA.TA0;
			src->m_alpha_minmax.second = TEXA.TA0;
		}
		else
		{
			src->m_alpha_minmax.first = dst->m_alpha_min;
			src->m_alpha_minmax.second = dst->m_alpha_max;

			if (!dst->m_32_bits_fmt)
			{
				const bool using_both = (src->m_alpha_minmax.first ^ src->m_alpha_minmax.second) & 128;
				const bool using_ta1 = (src->m_alpha_minmax.second & 128);

				src->m_alpha_minmax.first = TEXA.AEM ? 0 : (using_both ? std::min(TEXA.TA1, TEXA.TA0) : (using_ta1 ? TEXA.TA1 : TEXA.TA0));
				src->m_alpha_minmax.second = (using_both ? std::max(TEXA.TA1, TEXA.TA0) : (using_ta1 ? TEXA.TA1 : TEXA.TA0));
			}
		}
		src->m_32_bits_fmt = dst->m_32_bits_fmt;

		// Rounding up should never exceed the texture size (since it itself should be rounded up), but just in case.
		GSVector2i new_size(
			std::min(static_cast<int>(std::ceil(static_cast<float>(src->m_unscaled_size.x) * dst->m_scale)),
				dst->m_texture->GetWidth()),
			std::min(static_cast<int>(std::ceil(static_cast<float>(src->m_unscaled_size.y) * dst->m_scale)),
				dst->m_texture->GetHeight()));

		if (is_8bits)
		{
			if (dst->m_TEX0.TBP0 == TEX0.TBP0)
			{
				// Unscale 8 bits textures, quality won't be nice but format is really awful
				src->m_unscaled_size.x = tw;
				src->m_unscaled_size.y = th;
				new_size.x = tw;
				new_size.y = th;
			}
			else
			{
				// We're inside the target, so conversion needs to happen on the entire target so we can offset properly.
				src->m_unscaled_size.x = dst->m_unscaled_size.x * 2;
				if (GSLocalMemory::m_psm[dst->m_TEX0.PSM].bpp == 32)
					src->m_unscaled_size.y = dst->m_unscaled_size.y * 2;
				else
					src->m_unscaled_size.y = dst->m_unscaled_size.y;

				new_size.x = src->m_unscaled_size.x;
				new_size.y = src->m_unscaled_size.y;
			}
		}

		// pitch conversion

		if (dst->m_TEX0.TBW != TEX0.TBW) // && dst->m_TEX0.PSM == TEX0.PSM
		{
			// This is so broken :p
			////Better not do the code below, "fixes" like every game that ever gets here..
			////Edit: Ratchet and Clank needs this to show most of it's graphics at all.
			////Someone else fix this please, I can't :p
			////delete src; return NULL;

			//// sfex3 uses this trick (bw: 10 -> 5, wraps the right side below the left)

			//ASSERT(dst->m_TEX0.TBW > TEX0.TBW); // otherwise scale.x need to be reduced to make the larger texture fit (TODO)

			//src->m_texture = g_gs_device->CreateRenderTarget(dstsize.x, dstsize.y, false);

			//GSVector4 size = GSVector4(dstsize).xyxy();
			//GSVector4 scale = GSVector4(dst->m_texture->GetScale()).xyxy();

			//int blockWidth  = 64;
			//int blockHeight = TEX0.PSM == PSMCT32 || TEX0.PSM == PSMCT24 ? 32 : 64;

			//GSVector4i br(0, 0, blockWidth, blockHeight);

			//int sw = (int)dst->m_TEX0.TBW << 6;

			//int dw = (int)TEX0.TBW << 6;
			//int dh = 1 << TEX0.TH;

			//if (sw != 0)
			//for (int dy = 0; dy < dh; dy += blockHeight)
			//{
			//	for (int dx = 0; dx < dw; dx += blockWidth)
			//	{
			//		int off = dy * dw / blockHeight + dx;

			//		int sx = off % sw;
			//		int sy = off / sw;

			//		GSVector4 sRect = GSVector4(GSVector4i(sx, sy).xyxy() + br) * scale / size;
			//		GSVector4 dRect = GSVector4(GSVector4i(dx, dy).xyxy() + br) * scale;

			//		g_gs_device->StretchRect(dst->m_texture, sRect, src->m_texture, dRect);

			//		// TODO: this is quite a lot of StretchRect, do it with one Draw
			//	}
			//}
		}
		else if (tw < 1024)
		{
			// FIXME: timesplitters blurs the render target by blending itself over a couple of times
			hack = true;
			//if (tw == 256 && th == 128 && (TEX0.TBP0 == 0 || TEX0.TBP0 == 0x00e00))
			//{
			//	delete src;
			//	return NULL;
			//}
		}
		// width/height conversion

		const float scale = is_8bits ? 1.0f : dst->m_scale;
		src->m_scale = scale;

		GSVector4i sRect = GSVector4i::loadh(new_size);
		int destX = 0;
		int destY = 0;

		// Create a cleared RT if we somehow end up with an empty source rect (because the RT isn't large enough).
		const bool source_rect_empty = sRect.rempty();
		const bool use_texture = (shader.Shader() == ShaderConvert::COPY && !source_rect_empty);
		GSVector4i region_rect = GSVector4i(0, 0, tw, th);

		// Assuming everything matches up, instead of copying the target, we can just sample it directly.
		// It's the same as doing the copy first, except we save GPU time.
		// TODO: We still need to copy if the TBW is mismatched. Except when TBW <= 1 (Jak 2).
		const GSVector2i dst_texture_size = dst->m_texture->GetSize();
		if (use_texture && // not reinterpreting the RT
			!force_target_copy)
		{
			// sample the target directly
			src->m_texture = dst->m_texture;
			src->m_target_direct = true;
			src->m_scale = dst->m_scale;
			src->m_unscaled_size = dst->m_unscaled_size;
			src->m_shared_texture = true;
			src->m_32_bits_fmt = dst->m_32_bits_fmt;

			if (new_size != dst_texture_size)
			{
				// if the size doesn't match, we need to engage shader sampling.
				GL_CACHE("TC: Sample reduced region directly from target: %dx%d -> %dx%d", dst_texture_size.x,
					dst_texture_size.y, new_size.x, new_size.y);

				if (new_size.x != dst_texture_size.x)
					src->m_region.SetX(region_rect.x, region_rect.z);
				if (new_size.y != dst_texture_size.y)
					src->m_region.SetY(region_rect.y, region_rect.w);
			}

			// kill source immediately if it's the RT/DS, because that'll get invalidated immediately
			if (GSRendererHW::GetInstance()->IsTBPFrameOrZ(dst->m_TEX0.TBP0) || channel_shuffle)
			{
				GL_CACHE("TC: Source is RT or ZBUF, invalidating after draw.");
				m_temporary_source = src;
			}
		}
		else
		{
			// Don't be fooled by the name. 'dst' is the old target (hence the input)
			// 'src' is the new texture cache entry (hence the output)
			GSTexture::Usage usage = use_texture ? GSTexture::Texture : dst->m_texture->GetUsage();
			GSTexture* sTex = dst->m_texture;
			GSTexture* dTex = g_gs_device->FetchSurface(usage, new_size, 1, sTex->GetFormat(), source_rect_empty || destX != 0 || destY != 0, PreferReusedLabelledTexture());
			if (!dTex) [[unlikely]]
			{
				Console.Error("Failed to allocate %dx%d texture for target copy to source", new_size.x, new_size.y);
				delete src;
				return nullptr;
			}

			src->m_shared_texture = false;
			src->m_target_direct = false;
			m_target_memory_usage += dTex->GetMemUsage();
			src->m_texture = dTex;

			if (use_texture)
			{
				if (dst->m_rt_alpha_scale)
				{
					const GSVector4 sRectF = GSVector4(sRect) / GSVector4(1, 1, sTex->GetWidth(), sTex->GetHeight());
					g_gs_device->StretchRect(
						sTex, sRectF, dTex, GSVector4(destX, destY, sRect.width(), sRect.height()), ShaderConvert::RTA_DECORRECTION, Nearest);
				}
				else
					g_gs_device->CopyRect(sTex, dTex, sRect, destX, destY);

#ifdef PCSX2_DEVBUILD
				if (GSConfig.UseDebugDevice)
				{
					src->m_texture->SetDebugName(TinyString::from_format("{}x{} copy of 0x{:X} {}", new_size.x, new_size.y,
						static_cast<u32>(TEX0.TBP0), GSUtil::GetPSMName(TEX0.PSM)));
				}
#endif
			}
			else if (!source_rect_empty)
			{
				if (is_8bits)
				{
					if (dst->m_rt_alpha_scale)
					{
						if (!dst->UnscaleRTAlpha())
						{
							delete src;
							return nullptr;
						}
						sTex = dst->m_texture;
					}

					const u32 destination_tbw = (dst->m_TEX0.TBP0 == TEX0.TBP0) ? (std::max<u32>(TEX0.TBW, 1u) * 64) : std::max<u32>(dst->m_TEX0.TBW, 1u) * 128;
					if (!GSConfig.UserHacks_NativePaletteDraw && dst->GetScale() > 1.0f)
					{
						GSTexture::Usage usage = use_texture ? GSTexture::Texture : dst->m_texture->GetUsage();
						GSTexture* tmpTex = g_gs_device->FetchSurface(usage, dst->m_unscaled_size, 1, dst->m_texture->GetFormat(), false, PreferReusedLabelledTexture());

						const GSVector4 dRect = GSVector4(GSVector4i::loadh(dst->m_unscaled_size));

						// Same rule as the other two downsample sites: the box filter only has a whole
						// number of source texels per output pixel at an integer scale, so a fractional
						// one goes through the stretch below instead.
						if (GSConfig.UserHacks_NativeScaling != GSNativeScaling::Off && std::floor(dst->GetScale()) == dst->GetScale())
						{
							const u32 downsample_factor = static_cast<u32>(dst->GetScale());

							g_gs_device->FilteredDownsampleTexture(dst->m_texture, tmpTex, downsample_factor, GSVector2i(0, 0), dRect);
						}
						else
							g_gs_device->StretchRectAuto(sTex, tmpTex, dRect, Nearest);

						g_gs_device->ConvertToIndexedTexture(tmpTex, 1, x_offset, y_offset,
							std::max<u32>(dst->m_TEX0.TBW, 1u) * 64, dst->m_TEX0.PSM, dTex,
							destination_tbw, TEX0.PSM);

						g_gs_device->Recycle(tmpTex);
					}
					else
						g_gs_device->ConvertToIndexedTexture(sTex, dst->GetScale(), x_offset, y_offset,
							std::max<u32>(dst->m_TEX0.TBW, 1u) * 64, dst->m_TEX0.PSM, dTex,
							destination_tbw, TEX0.PSM);

					// Adjust to match a PSMT8 texture (coordinates are double C32, we shouldn't be converting from anything else).
					x_offset *= 2;
					if (GSLocalMemory::m_psm[dst->m_TEX0.PSM].bpp == 32)
						y_offset *= 2;

					src->m_region.SetX(x_offset, x_offset + tw);
					src->m_region.SetY(y_offset, y_offset + th);

					if (!GSConfig.UserHacks_NativePaletteDraw && tlevels > 1 && ((tw >> 1) > dst->m_valid.z || (th >> 1) > dst->m_valid.w))
						m_temporary_source = src;
				}
				else
				{
					if (dst->m_rt_alpha_scale && shader.Shader() == ShaderConvert::COPY)
						shader = ShaderConvert::RTA_DECORRECTION;

					const GSVector4 sRectF = GSVector4(sRect) / GSVector4(1, 1, sTex->GetWidth(), sTex->GetHeight());
					g_gs_device->StretchRect(sTex, sRectF, dTex, GSVector4(destX, destY, new_size.x, new_size.y), shader, Nearest);
				}

#ifdef PCSX2_DEVBUILD
				if (GSConfig.UseDebugDevice)
				{
					if (psm.pal > 0)
					{
						src->m_texture->SetDebugName(TinyString::from_format("Reinterpret 0x{:X} from {} to {} CBP 0x{:X}",
							static_cast<u32>(TEX0.TBP0), GSUtil::GetPSMName(dst->m_TEX0.PSM), GSUtil::GetPSMName(TEX0.PSM), static_cast<u32>(TEX0.CBP)));
					}
					else
					{
						src->m_texture->SetDebugName(TinyString::from_format("Reinterpret 0x{:X} from {} to {}",
							static_cast<u32>(TEX0.TBP0), GSUtil::GetPSMName(dst->m_TEX0.PSM), GSUtil::GetPSMName(TEX0.PSM)));
					}
				}
#endif
			}
		}

		// GH: by default (m_paltex == 0) GS converts texture to the 32 bit format
		// However it is different here. We want to reuse a Render Target as a texture.
		// Because the texture is already on the GPU, CPU can't convert it.
		if (psm.pal > 0)
		{
			AttachPaletteToSource(src, psm.pal, true, true);
		}

		// Offset hack. Can be enabled via GS options.
		// The offset will be used in Draw().
		dst->OffsetHack_modxy = hack ? g_gs_renderer->GetModXYOffset() : 0.0f;
	}
	else
	{
		if (GSUtil::GetChannelMask(TEX0.PSM) == 0xf && TEX0.TBP0 != GSRendererHW::GetInstance()->GetCachedCtx()->FRAME.Block() && TEX0.TBP0 != GSRendererHW::GetInstance()->GetCachedCtx()->ZBUF.Block() && !force_temp)
		{
			// Kill any possible targets we missed, they might be wrong now.
			g_texture_cache->InvalidateVideoMemType(GSTextureCache::RenderTarget, TEX0.TBP0, TEX0.PSM, GSRendererHW::GetInstance()->GetCachedCtx()->FRAME.FBMSK, true);
			g_texture_cache->InvalidateVideoMemType(GSTextureCache::DepthStencil, TEX0.TBP0, TEX0.PSM, GSRendererHW::GetInstance()->GetCachedCtx()->FRAME.FBMSK, true);
		}

		// kill source immediately after the draw if it's the RT, because that'll get invalidated immediately.
		if (force_temp || (GSRendererHW::GetInstance()->IsTBPFrameOrZ(TEX0.TBP0, true) && GSRendererHW::GetInstance()->ChannelsSharedTEX0FRAME()))
		{
			GL_CACHE("TC: Source == RT before RT creation, invalidating after draw.");
			m_temporary_source = src;
		}

		// We can check for a recent upload to see if we can find out out what the actual size is.
		if (!region.HasEither() && m_temporary_source == nullptr && CLAMP.WMS == CLAMP_CLAMP && CLAMP.WMT == CLAMP_CLAMP)
		{
			if (src_range->z < tw && src_range->w < th)
			{
				auto& transfers = GSRendererHW::GetInstance()->m_draw_transfers;

				if (transfers.size() > 0)
				{
					const int last_draw = transfers.back().draw;

					for (auto iter = transfers.rbegin(); iter != transfers.rend(); ++iter)
					{
						if (last_draw - iter->draw > 10)
							break;

						// If the format, and location doesn't overlap
						if (iter->blit.DBP == TEX0.TBP0 && iter->blit.DBW == TEX0.TBW && iter->blit.DPSM == TEX0.PSM)
						{
							const int new_max_x = std::min(tw, std::max(iter->rect.z, Common::AlignUpPow2(src_range->z, psm.pgs.x)));
							const int new_max_y = std::min(th, std::max(iter->rect.w, Common::AlignUpPow2(src_range->w, psm.pgs.y)));

							if (new_max_x != tw && new_max_y != th)
							{
								region.SetX(0, new_max_x);
								region.SetY(0, new_max_y);
							}

							break;
						}
					}
				}
			}
		}

		// maintain the clut even when paltex is on for the dump/replacement texture lookup
		bool paltex = (GSConfig.GPUPaletteConversion && psm.pal > 0) || gpu_clut;
		const u32* clut = (psm.pal > 0) ? static_cast<const u32*>(g_gs_renderer->m_mem.m_clut) : nullptr;

		// adjust texture size to fit
		tw = region.HasX() ? region.GetWidth() : tw;
		th = region.HasY() ? region.GetHeight() : th;
		src->m_region = region;
		src->m_unscaled_size = GSVector2i(tw, th);
		src->m_scale = 1.0f;

		// A source from local memory: the hash cache and the upload read it.
		MaterialiseHeldTexture(TEX0, lod);

		// try the hash cache
		if ((src->m_from_hash_cache = LookupHashCache(TEX0, TEXA, paltex, clut, lod, region)) != nullptr)
		{
			src->m_texture = src->m_from_hash_cache->texture;
			src->m_alpha_minmax = src->m_from_hash_cache->alpha_minmax;
			src->m_valid_alpha_minmax = src->m_from_hash_cache->valid_alpha_minmax;

			if (gpu_clut)
				AttachPaletteToSource(src, gpu_clut);
			else if (psm.pal > 0)
				AttachPaletteToSource(src, psm.pal, paltex, false);
		}
		else if (paltex)
		{
			src->m_texture = g_gs_device->CreateTexture(tw, th, tlevels, GSTexture::Format::UNorm8);
			if (!src->m_texture) [[unlikely]]
			{
				Console.Error("Failed to allocate %dx%d paltex texture", tw, th);
				delete src;
				return nullptr;
			}

			m_source_memory_usage += src->m_texture->GetMemUsage();
			if (gpu_clut)
				AttachPaletteToSource(src, gpu_clut);
			else
				AttachPaletteToSource(src, psm.pal, true, true);
		}
		else
		{
			src->m_texture = g_gs_device->CreateTexture(tw, th, tlevels, GSTexture::Format::Color);
			if (!src->m_texture) [[unlikely]]
			{
				Console.Error("Failed to allocate %dx%d source texture", tw, th);
				delete src;
				return nullptr;
			}

			m_source_memory_usage += src->m_texture->GetMemUsage();
			if (gpu_clut)
				AttachPaletteToSource(src, gpu_clut);
			else if (psm.pal > 0)
				AttachPaletteToSource(src, psm.pal, false, true);
		}

#ifdef PCSX2_DEVBUILD
		if (GSConfig.UseDebugDevice)
		{
			if (psm.pal > 0)
			{
				src->m_texture->SetDebugName(TinyString::from_format("{}x{} {} @ 0x{:X} TBW={} CBP=0x{:X}",
					tw, th, GSUtil::GetPSMName(TEX0.PSM), static_cast<u32>(TEX0.TBP0), static_cast<u32>(TEX0.TBW),
					static_cast<u32>(TEX0.CBP)));
			}
			else
			{
				src->m_texture->SetDebugName(TinyString::from_format("{}x{} {} @ 0x{:X} TBW={}",
					tw, th, GSUtil::GetPSMName(TEX0.PSM), static_cast<u32>(TEX0.TBP0), static_cast<u32>(TEX0.TBW)));
			}
		}
#endif
	}

	pxAssert(src->m_texture);
	pxAssert(src->m_target == (dst != nullptr));
	pxAssert(src->m_from_target == dst);
	pxAssert(src->m_scale == ((!dst || (TEX0.PSM == PSMT8 && !channel_shuffle)) ? 1.0f : dst->m_scale));

	if (src != m_temporary_source)
	{
		src->SetPages();
		m_src.Add(src, TEX0);
	}

	return src;
}

GSTextureCache::Source* GSTextureCache::CreateMergedSource(GIFRegTEX0 TEX0, GIFRegTEXA TEXA, SourceRegion region, float scale)
{
	// We *should* be able to use the TBW here as an indicator of size... except Destroy All Humans 2 sets
	// TBW to 10, and samples from 64 through 703... which means it'd be grabbing the next row at the end.
	// Round the size up to the next block
	const GSLocalMemory::psm_t& psm_s = GSLocalMemory::m_psm[TEX0.PSM];
	const int tex_width = (std::max<int>(64 * TEX0.TBW, region.GetMaxX()) + (psm_s.bs.x - 1)) & ~(psm_s.bs.x - 1);
	const int tex_height = ((region.HasY() ? region.GetHeight() : (1 << TEX0.TH)) + (psm_s.bs.y - 1)) & ~(psm_s.bs.y - 1);
	// Ceil: the page copies queued below land at rect * scale in this texture, so a truncated
	// allocation would be smaller than what gets written into it.
	const int scaled_width = ScaleNativeToDevice(tex_width, scale);
	const int scaled_height = ScaleNativeToDevice(tex_height, scale);

	// Compute new end block based on size.
	const u32 end_block = GSLocalMemory::m_psm[TEX0.PSM].info.bn(tex_width - 1, tex_height - 1, TEX0.TBP0, TEX0.TBW);
	GL_PUSH("TC: Merging targets from %x through %x", TEX0.TBP0, end_block);

	const GSLocalMemory::psm_t& psm = GSLocalMemory::m_psm[TEX0.PSM];
	const int page_width = psm.pgs.x;
	const int page_height = psm.pgs.y;
	constexpr int page_blocks = 32;

	// Number of pages to increment by for each row. This may be smaller than tex_width.
	const int row_page_increment = TEX0.TBW;
	const int page_block_increment = row_page_increment * page_blocks;
	const int width_in_pages = (tex_width + (page_width - 1)) / page_width;
	const int height_in_pages = (tex_height + (page_height - 1)) / page_height;
	const int num_pages = width_in_pages * height_in_pages;
	const GSVector4i page_rect(GSVector4i(psm.pgs).zwxy());

	// Temporary texture for preloading local memory.
	const GSOffset lm_off(psm.info, TEX0.TBP0, TEX0.TBW, TEX0.PSM);
	GSTexture* lmtex = nullptr;
	GSTexture::GSMap lmtex_map;
	bool lmtex_mapped = false;

	u8* pages_done = static_cast<u8*>(alloca((num_pages + 7) / 8));
	std::memset(pages_done, 0, (num_pages + 7) / 8);

	// Queue of rectangles to copy, we try to batch as many at once as possible.
	// Multiply by 2 in case we need to preload.
	GSDevice::MultiStretchRect* copy_queue =
		static_cast<GSDevice::MultiStretchRect*>(alloca(sizeof(GSDevice::MultiStretchRect) * num_pages * 2));
	u32 copy_count = 0;

	// Page counters.
	u32 start_TBP0 = TEX0.TBP0;
	u32 current_TBP0 = start_TBP0;
	int page_x = 0;
	int page_y = 0;

	// Helper to preload a page.
	auto preload_page = [&TEXA, scale, &psm, &lm_off, &lmtex, &lmtex_map, &lmtex_mapped,
							page_width, page_height, tex_width, tex_height, copy_queue, &copy_count](int dst_x, int dst_y) {
		if (!lmtex)
		{
			lmtex = g_gs_device->CreateTexture(tex_width, tex_height, 1, GSTexture::Format::Color, false);
			if (!lmtex) [[unlikely]]
			{
				Console.Error("Failed to allocate %dx%d texture for page preloading", tex_width, tex_height);
				return;
			}

			lmtex_mapped = lmtex->Map(lmtex_map);
		}

		const GSVector4i rect(
			dst_x, dst_y, std::min(dst_x + page_width, tex_width), std::min(dst_y + page_height, tex_height));

		if (lmtex_mapped)
		{
			psm.rtx(g_gs_renderer->m_mem, lm_off, rect, lmtex_map.bits + dst_y * lmtex_map.pitch + dst_x * sizeof(u32),
				lmtex_map.pitch, TEXA);
		}
		else
		{
			// Slow for DX11... page_width * 4 should still be 32 byte aligned for AVX.
			const int pitch = page_width * sizeof(u32);
			s_unswizzled_level.valid = false;
			psm.rtx(g_gs_renderer->m_mem, lm_off, rect, s_unswizzle_buffer, pitch, TEXA);
			lmtex->Update(rect, s_unswizzle_buffer, pitch);
		}

		// Upload texture -> render target.
		const bool linear = (scale != 1.0f);
		copy_queue[copy_count++] = {GSVector4(rect) / GSVector4(lmtex->GetSize()).xyxy(),
			GSVector4(rect) * GSVector4(scale).xyxy(), lmtex, BilnIf(linear), 0xf};
	};

	// The idea: loop through pages that this texture covers, find targets which overlap, and copy them in.
	// For pages which don't have any targets covering, if preloading is enabled, load that page from local memory.
	// Try to batch as much as possible, ideally this shouldn't be more than a handful of draw calls.
	for (int page_num = 0; page_num < num_pages; page_num++)
	{
		const u32 this_start_block = current_TBP0;
		const u32 this_end_block = (current_TBP0 + page_blocks) - 1;
		bool found = false;

		if (pages_done[page_num / 8] & (1u << (page_num % 8)))
			goto next_page;

		GL_INS("TC: Searching for block range %x - %x for (%u,%u)", this_start_block, this_end_block, page_x * page_width,
			page_y * page_height);

		for (auto i = m_dst[RenderTarget].begin(); i != m_dst[RenderTarget].end(); ++i)
		{
			Target* const t = *i;
			if (this_start_block >= t->m_TEX0.TBP0 && this_end_block <= t->EndBlock() && GSUtil::HasCompatibleBits(t->m_TEX0.PSM, TEX0.PSM))
			{
				GL_INS("TC: Candidate at BP %x BW %d PSM %d", t->m_TEX0.TBP0, t->m_TEX0.TBW, t->m_TEX0.PSM);

				// Can't copy multiple pages when we're past the TBW.. only grab one page at a time then.
				GSVector4i src_rect(page_rect);
				bool copy_multiple_pages = (t->m_TEX0.TBW == TEX0.TBW && page_x < row_page_increment);
				int available_pages_x = 1;
				int available_pages_y = 1;
				if (copy_multiple_pages)
				{
					// TBW matches, we can copy multiple pages.
					available_pages_x = (row_page_increment - page_x);
					available_pages_y = (height_in_pages - page_y);
					src_rect.z = available_pages_x * page_width;
					src_rect.w = available_pages_y * page_height;
				}

				// Why do we do this? Things go really haywire when we try to get surface offsets when
				// the valid rect isn't starting at 0. In most cases, the target has been cleared anyway,
				// so we really should be setting this to 0, not the draw...
				//
				// Guitar Hero needs it, the player meshes don't necessarily touch the corner, and so
				// does Aqua Teen Hunger Force.
				//
				const GSVector4i t_rect(t->m_valid.insert64<0>(0));

				SurfaceOffset so;
				if (this_start_block > t->m_TEX0.TBP0)
				{
					SurfaceOffsetKey sok;
					sok.elems[0].bp = this_start_block;
					sok.elems[0].bw = TEX0.TBW;
					sok.elems[0].psm = TEX0.PSM;
					sok.elems[0].rect = src_rect;
					sok.elems[1].bp = t->m_TEX0.TBP0;
					sok.elems[1].bw = t->m_TEX0.TBW;
					sok.elems[1].psm = t->m_TEX0.PSM;
					sok.elems[1].rect = t_rect;
					so = ComputeSurfaceOffset(sok);
					if (!so.is_valid)
						goto next_page;
				}
				else
				{
					so.is_valid = true;
					so.b2a_offset = src_rect.rintersect(t_rect);
				}

				// Adjust to what the target actually has.
				if (copy_multiple_pages)
				{
					// Min here because we don't want to go off the end of the target.
					available_pages_x = std::min(available_pages_x, (so.b2a_offset.width() + (psm.pgs.x - 1)) / psm.pgs.x);
					available_pages_y = std::min(available_pages_y, (so.b2a_offset.height() + (psm.pgs.y - 1)) / psm.pgs.y);
				}

				// We might not even have a full page valid..
				const bool linear = (scale != t->m_scale);
				const int src_x_end = so.b2a_offset.z;
				const int src_y_end = so.b2a_offset.w;
				int src_y = so.b2a_offset.y;
				int dst_y = page_y * page_height;
				int current_copy_page = page_num;

				for (int copy_page_y = 0; copy_page_y < available_pages_y; copy_page_y++)
				{
					if (src_y >= src_y_end)
						break;

					const int wanted_height = std::min(tex_height - dst_y, page_height);
					const int copy_height = std::min(src_y_end - src_y, wanted_height);
					int src_x = so.b2a_offset.x;
					int dst_x = page_x * page_width;
					int row_page = current_copy_page;
					pxAssert(dst_y < tex_height && copy_height > 0);

					for (int copy_page_x = 0; copy_page_x < available_pages_x; copy_page_x++)
					{
						if (src_x >= src_x_end)
							break;

						if ((pages_done[row_page / 8] & (1u << (row_page % 8))) == 0)
						{
							pages_done[row_page / 8] |= (1u << (row_page % 8));

							// In case a whole page isn't valid.
							const int wanted_width = std::min(tex_width - dst_x, page_width);
							const int copy_width = std::min(src_x_end - src_x, wanted_width);
							pxAssert(dst_x < tex_width && copy_width > 0);

							// Preload any missing parts. This will  happen when the valid rect isn't page aligned.
							if (GSConfig.PreloadFrameWithGSData &&
								(copy_width < wanted_width || copy_height < wanted_height))
							{
								preload_page(dst_x, dst_y);
							}

							GL_INS("TC:  Copy from %d,%d -> %d,%d (%dx%d)", src_x, src_y, dst_x, dst_y, copy_width, copy_height);
							copy_queue[copy_count++] = {
								(GSVector4(src_x, src_y, src_x + copy_width, src_y + copy_height) *
									GSVector4(t->m_scale).xyxy()) /
									GSVector4(t->m_texture->GetSize()).xyxy(),
								GSVector4(dst_x, dst_y, dst_x + copy_width, dst_y + copy_height) *
									GSVector4(scale).xyxy(),
								t->m_texture, BilnIf(linear), 0xf};
						}

						row_page++;
						src_x += page_width;
						dst_x += page_width;
					}

					current_copy_page += width_in_pages;
					src_y += page_height;
					dst_y += page_height;
				}

				found = true;
				break;
			}
		}

		if (!found)
		{
			if (GSConfig.PreloadFrameWithGSData)
			{
				pages_done[page_num / 8] |= (1u << (page_num % 8));

				GL_INS("TC:  *** NOT FOUND, preloading from local memory");
				const int dst_x = page_x * page_width;
				const int dst_y = page_y * page_height;
				preload_page(dst_x, dst_y);
			}
			else
			{
				GL_INS("TC:  *** NOT FOUND");
			}
		}

	next_page:
		current_TBP0 += page_blocks;
		page_x++;
		if (page_x == width_in_pages)
		{
			start_TBP0 += page_block_increment;
			current_TBP0 = start_TBP0;
			page_x = 0;
			page_y++;
		}
	}

	// If we didn't find anything, abort.
	if (copy_count == 0)
	{
		GL_INS("TC: No sources found.");
		return nullptr;
	}

	// Actually do the drawing.
	if (lmtex_mapped)
		lmtex->Unmap();

	// Allocate our render target for drawing everything to.
	GSTexture* dtex = g_gs_device->CreateFeedbackTarget(scaled_width, scaled_height, GSTexture::Format::Color, true);
	if (!dtex) [[unlikely]]
	{
		Console.Error("Failed to allocate %dx%d merged dest texture", scaled_width, scaled_height);
		return nullptr;
	}
	DevCon.Warning("Merged %d", m_source_memory_usage);
	m_source_memory_usage += dtex->GetMemUsage();

	// Sort rect list by the texture, we want to batch as many as possible together.
	g_gs_device->SortMultiStretchRects(copy_queue, copy_count);
	g_gs_device->DrawMultiStretchRects(copy_queue, copy_count, dtex);

	if (lmtex)
		g_gs_device->Recycle(lmtex);

	Source* src = new Source(TEX0, TEXA);
	src->m_texture = dtex;
	src->m_scale = scale;
	src->m_unscaled_size = GSVector2i(tex_width, tex_height);
	src->SetEndBlock(end_block);
	src->m_target = true;

	// Can't use the normal SetPages() here, it'll try to use TW/TH, which might be bad.
	const GSOffset offset = g_gs_renderer->m_mem.GetOffset(TEX0.TBP0, TEX0.TBW, TEX0.PSM);
	src->m_pages = offset.pageLooperForRect(GSVector4i(0, 0, tex_width, tex_height));
	m_src.Add(src, TEX0);

	return src;
}

// This really needs a better home...
extern bool FMVstarted;

GSTextureCache::HashCacheEntry* GSTextureCache::LookupHashCache(const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA, bool& paltex, const u32* clut, const GSVector2i* lod, SourceRegion region)
{
	const int tw = region.HasX() ? region.GetWidth() : (1 << TEX0.TW);
	const int th = region.HasY() ? region.GetHeight() : (1 << TEX0.TH);

	// don't bother hashing if we're not dumping or replacing.
	const bool dump = GSConfig.DumpReplaceableTextures && (!FMVstarted || GSConfig.DumpTexturesWithFMVActive) &&
	                  (clut ? GSConfig.DumpPaletteTextures : GSConfig.DumpDirectTextures);
	const bool replace = GSConfig.LoadTextureReplacements && GSTextureReplacements::HasAnyReplacementTextures();

	// Upscaled textures come back the way pack textures do, so they are keyed the same way, palette
	// included. Not while an FMV plays (every frame is a new texture), and not when the palette
	// lives on the GPU: the CPU copy that would be hashed is not the one the draw will use.
	const bool upscale = GSTextureReplacements::IsUpscaleActive() && !FMVstarted &&
	                     !(clut && g_gs_renderer->m_mem.m_clut.GetGPUTexture()) &&
	                     GSTextureReplacements::CanUpscaleTexture(tw, th);
	bool can_cache = (TEX0.PSM >= PSMT8H && TEX0.PSM <= PSMT4HH) ? CanPreloadTextureSize(TEX0.TW, TEX0.TH) : CanCacheTextureSize(TEX0.TW, TEX0.TH);
	if (!dump && !replace && !upscale && !can_cache)
		return nullptr;

	// need the hash either for replacing, dumping or caching.
	// if dumping/replacing is on, we compute the clut hash regardless, since replacements aren't indexed
	// Textures that are dumped, replaced or upscaled are named by the hash of their texels, so those lookups
	// hash texels. Every other paletted window is keyed by the bytes of its blocks, which needs no unswizzle.
	HashCacheKey key{HashCacheKey::Create(TEX0, TEXA, (dump || replace || upscale || !paltex) ? clut : nullptr, lod, region,
		!dump && !replace && !upscale)};

	// handle dumping first, this is mostly isolated.
	if (dump)
	{
		// dump base level
		GSTextureReplacements::DumpTexture(key, TEX0, TEXA, region, g_gs_renderer->m_mem, 0);

		// and the mips
		if (lod && GSConfig.DumpReplaceableMipmaps)
		{
			const int basemip = lod->x;
			const int nmips = lod->y - lod->x + 1;
			for (int mip = 1; mip < nmips; mip++)
			{
				const GIFRegTEX0 MIP_TEX0{g_gs_renderer->GetTex0Layer(basemip + mip)};
				GSTextureReplacements::DumpTexture(key, MIP_TEX0, TEXA, region, g_gs_renderer->m_mem, mip);
			}
		}
	}

	// check with the full key
	auto it = m_hash_cache.find(key);

	// if this fails, and paltex is on, try indexed texture
	const bool needs_second_lookup = paltex && (dump || replace || upscale);
	if (needs_second_lookup && it == m_hash_cache.end())
		it = m_hash_cache.find(key.WithRemovedCLUTHash());

	// did we find either a replacement, cached/indexed texture?
	if (it != m_hash_cache.end())
	{
		// super easy, cache hit. remove paltex if it's a replacement texture.
		g_perfmon.Put(GSPerfMon::HashCacheHit, 1);
		GL_CACHE("TC: HC Hit: %" PRIx64 " %" PRIx64 " R-%ux%u", key.TEX0Hash, key.CLUTHash, key.region_width, key.region_height);
		HashCacheEntry* entry = &it->second;
		paltex &= (entry->texture->GetFormat() == GSTexture::Format::UNorm8);
		entry->refcount++;
		return entry;
	}

	// cache miss.
	g_perfmon.Put(GSPerfMon::HashCacheMiss, 1);
	GL_CACHE("TC: HC Miss: %" PRIx64 " %" PRIx64 " R-%ux%u", key.TEX0Hash, key.CLUTHash, key.region_width, key.region_height);

	// check for a replacement texture with the full clut key
	bool replacement_texture_pending = false;
	if (replace)
	{
		std::pair<u8, u8> alpha_minmax;
		GSTexture* replacement_tex = GSTextureReplacements::LookupReplacementTexture(key, lod != nullptr,
			&replacement_texture_pending, &alpha_minmax);
		if (replacement_tex)
		{
			// found a replacement texture! insert it into the hash cache, and clear paltex (since it's not indexed)
			paltex = false;
			const HashCacheEntry entry{replacement_tex, 1u, 0u, alpha_minmax, true, true};
			m_hash_cache_replacement_memory_usage += entry.texture->GetMemUsage();
			return &m_hash_cache.emplace(key, entry).first->second;
		}
		else if (
			replacement_texture_pending ||

			// With preloading + paltex; when there's multiple textures with the same vram data, but different
			// palettes, if we don't replace all of them, the first one to get loaded in will prevent any of the
			// others from getting tested for replacement. So, disable paltex for the textures when any of the
			// palette variants have replacements.
			(paltex && GSTextureReplacements::HasReplacementTextureWithOtherPalette(key)))
		{
			// We didn't have a texture immediately, but there is a replacement available (and being loaded).
			// so clear paltex, since when it gets injected back, it's not going to be indexed.
			paltex = false;

			// If the hash cache is disabled, this will be false, and we need to force it to be cached,
			// so that when the replacement comes back, there's something for it to swap with.
			can_cache = true;
		}
	}

	// No pack texture for this one, and none on its way, so it can be upscaled. A finished result is
	// used as it stands; otherwise one is queued, the native texture is used meanwhile, and the
	// result is swapped in when it lands, as for a pack texture loaded asynchronously.
	if (upscale && !replacement_texture_pending)
	{
		GSTextureReplacements::UpscaleRequest request = {};
		request.key = key;
		request.TEXA = TEXA;
		request.region = region;
		request.mipmap = (lod != nullptr);
		request.cpu_mips = (lod != nullptr && !GSConfig.HWMipmap);

		// The levels the native path would upload: the base, plus the guest mips when the lod range
		// is set and hardware mipmapping is on.
		request.guest_levels = 1;
		request.level_tex0[0] = TEX0;
		if (lod && GSConfig.HWMipmap)
		{
			const int levels = std::min(lod->y - lod->x + 1, GSDevice::GetMipmapLevelsForSize(tw, th));
			request.guest_levels = static_cast<u32>(std::clamp(levels, 1, static_cast<int>(std::size(request.level_tex0))));
			for (u32 i = 1; i < request.guest_levels; i++)
				request.level_tex0[i] = g_gs_renderer->GetTex0Layer(lod->x + i);
		}

		bool upscale_pending = false;
		std::pair<u8, u8> upscale_alpha_minmax;
		GSTexture* upscaled_tex = GSTextureReplacements::LookupUpscaledTexture(request, g_gs_renderer->m_mem,
			&upscale_pending, &upscale_alpha_minmax);
		if (upscaled_tex)
		{
			// Same as a found pack texture: it is not indexed, so paltex goes.
			paltex = false;
			const HashCacheEntry entry{upscaled_tex, 1u, 0u, upscale_alpha_minmax, true, true, true};
			m_hash_cache_replacement_memory_usage += entry.texture->GetMemUsage();
			return &m_hash_cache.emplace(key, entry).first->second;
		}
		else if (upscale_pending)
		{
			// The upscaled texture is not indexed either, so what gets drawn meanwhile must not be,
			// and it has to be in the hash cache for the result to swap with.
			paltex = false;
			can_cache = true;
		}
	}

	// Using paltex without full preloading is a disaster case here. basically, unless *all* textures are
	// replaced, any texture can get populated without the hash cache, which means it'll get partial invalidated,
	// and unless it's 100% removed, this partial texture will always take precedence over future hash cache
	// lookups, making replacements impossible.
	if (paltex && !can_cache && TEX0.TW <= MAXIMUM_TEXTURE_HASH_CACHE_SIZE && TEX0.TH <= MAXIMUM_TEXTURE_HASH_CACHE_SIZE)
	{
		// We only need to remove paltex here if we're dumping, because we need all the palette permutations.
		paltex &= !dump;

		// We need to get it into the hash cache for dumping and replacing, because of the issue above.
		can_cache = true;
	}

	// if this texture isn't cacheable, bail out now since we don't want to waste time preloading it
	if (!can_cache)
		return nullptr;

	// expand/upload texture
	const int tlevels = lod ? (GSConfig.HWMipmap ? std::min(lod->y - lod->x + 1, GSDevice::GetMipmapLevelsForSize(tw, th)) : -1) : 1;
	GSTexture* tex = g_gs_device->CreateTexture(tw, th, tlevels, paltex ? GSTexture::Format::UNorm8 : GSTexture::Format::Color);
	if (!tex)
	{
		// out of video memory if we hit here
		return nullptr;
	}

	// compute alpha minmax on all textures, unless paltex is on, because not all CLUT colors are used.
	const bool compute_alpha_minmax = !paltex;
	std::pair<u8, u8> alpha_minmax = {0u, 255u};

	// upload base level
	PreloadTexture(TEX0, TEXA, region, g_gs_renderer->m_mem, paltex, tex, 0, compute_alpha_minmax ? &alpha_minmax : nullptr);

	// upload mips if present
	if (lod)
	{
		const int basemip = lod->x;
		for (int mip = 1; mip < tlevels; mip++)
		{
			const GIFRegTEX0 MIP_TEX0{g_gs_renderer->GetTex0Layer(basemip + mip)};
			std::pair<u8, u8> mip_alpha_minmax;
			PreloadTexture(MIP_TEX0, TEXA, region.AdjustForMipmap(mip), g_gs_renderer->m_mem, paltex, tex, mip,
				compute_alpha_minmax ? &mip_alpha_minmax : nullptr);
			if (compute_alpha_minmax)
			{
				alpha_minmax.first = std::min(alpha_minmax.first, mip_alpha_minmax.first);
				alpha_minmax.second = std::max(alpha_minmax.second, mip_alpha_minmax.second);
			}
		}

		tex->ClearMipmapGenerationFlag();
	}

	// remove the palette hash when using paltex/indexed
	if (paltex)
		key.RemoveCLUTHash();

	// insert into the cache cache, and we're done
	const HashCacheEntry entry{tex, 1u, 0u, alpha_minmax, compute_alpha_minmax, false};
	m_hash_cache_memory_usage += tex->GetMemUsage();
	return &m_hash_cache.emplace(key, entry).first->second;
}

GSTexture* GSTextureCache::GetNativeTexture(const Source* s)
{
	HashCacheEntry* const e = s->m_from_hash_cache;
	if (!e || !e->generated)
		return nullptr;

	if (!e->native)
	{
		const SourceRegion& region = s->m_region;
		const int tw = region.HasX() ? region.GetWidth() : (1 << s->m_TEX0.TW);
		const int th = region.HasY() ? region.GetHeight() : (1 << s->m_TEX0.TH);

		GSTexture* tex = g_gs_device->CreateTexture(tw, th, 1, GSTexture::Format::Color);
		if (!tex)
			return nullptr;

		// The CPU palette expansion LookupHashCache's own upload does. A texture that gets a
		// generated upscale never uses paltex, so its source has no palette texture to match.
		MaterialiseHeldTexture(s->m_TEX0, nullptr);
		PreloadTexture(s->m_TEX0, s->m_TEXA, region, g_gs_renderer->m_mem, false, tex, 0, nullptr);
		e->native = tex;
		m_hash_cache_memory_usage += tex->GetMemUsage();
	}

	return e->native;
}

GSTextureCache::HashCacheMap::iterator GSTextureCache::RemoveFromHashCache(HashCacheMap::iterator it)
{
	HashCacheEntry& e = it->second;
	const u32 mem_usage = e.texture->GetMemUsage();
	if (e.is_replacement)
		m_hash_cache_replacement_memory_usage -= mem_usage;
	else
		m_hash_cache_memory_usage -= mem_usage;
	g_gs_device->Recycle(e.texture);
	if (e.native)
	{
		m_hash_cache_memory_usage -= e.native->GetMemUsage();
		g_gs_device->Recycle(e.native);
	}
	return m_hash_cache.erase(it);
}

void GSTextureCache::AgeHashCache()
{
	constexpr u32 MAX_HASH_CACHE_AGE = 30;

	{
		const u64 hash_bytes = GetTotalHashCacheMemoryUsage();
		HashCacheStats& st = s_hash_cache_stats;
		st.peak_entries = std::max<u64>(st.peak_entries, m_hash_cache.size());
		st.peak_bytes = std::max(st.peak_bytes, hash_bytes);
		st.peak_total_bytes = std::max(st.peak_total_bytes,
			m_target_memory_usage + m_source_memory_usage + hash_bytes + (g_gs_device ? g_gs_device->GetPoolMemoryUsage() : 0));
		st.frames++;
		st.sum_bytes += hash_bytes;
	}

	// Nothing is dropped for memory while the cache has no more than floor_entries. Above that it may grow to
	// max_entries while the textures stay under max_bytes, so a title that comes back to the same windows
	// within 30 frames finds them instead of decoding and uploading them again.
	const HashCacheLimits limits = s_hash_cache_limits;
	const auto over_limit = [&]() {
		const size_t entries = m_hash_cache.size();
		return (limits.max_entries != 0 && entries > limits.max_entries) ||
		       (limits.max_bytes != 0 && entries > limits.floor_entries && GetTotalHashCacheMemoryUsage() > limits.max_bytes);
	};

	bool might_need_cache_purge = over_limit();
	if (might_need_cache_purge)
		s_hash_cache_purge_list.clear();

	for (auto it = m_hash_cache.begin(); it != m_hash_cache.end();)
	{
		HashCacheEntry& e = it->second;
		if (e.refcount > 0)
		{
			++it;
			continue;
		}

		if (++e.age > MAX_HASH_CACHE_AGE)
		{
			it = RemoveFromHashCache(it);
			continue;
		}

		// We might free up enough just with "normal" removals above.
		if (might_need_cache_purge)
		{
			might_need_cache_purge = over_limit();
			if (might_need_cache_purge)
				s_hash_cache_purge_list.emplace_back(it, static_cast<s32>(e.age));
		}

		++it;
	}

	// Pushing to a list, sorting, and removing ends up faster than re-iterating the map.
	if (might_need_cache_purge)
	{
		std::sort(s_hash_cache_purge_list.begin(), s_hash_cache_purge_list.end(),
			[](const auto& lhs, const auto& rhs) { return lhs.second > rhs.second; });

		for (size_t i = 0; i < s_hash_cache_purge_list.size() && over_limit(); i++)
			RemoveFromHashCache(s_hash_cache_purge_list[i].first);
	}
}

GSTextureCache::Target* GSTextureCache::Target::Create(GIFRegTEX0 TEX0, int w, int h, float scale, int type, bool clear)
{
	pxAssert(type == RenderTarget || type == DepthStencil);

	w = GSAlignTargetSize(w, scale);
	h = GSAlignTargetSize(h, scale);
	const int scaled_w = static_cast<int>(std::ceil(static_cast<float>(w) * scale));
	const int scaled_h = static_cast<int>(std::ceil(static_cast<float>(h) * scale));
	GSTexture::Usage usage = type == RenderTarget ? GSTexture::FeedbackTarget : g_gs_device->GetDepthStencilUsage();
	GSTexture::Format format = type == RenderTarget ? GSTexture::Format::Color : GSTexture::Format::DepthStencil;
	GSTexture* texture = g_gs_device->FetchSurface(usage, scaled_w, scaled_h, 1, format, clear, PreferReusedLabelledTexture());
	if (!texture)
		return nullptr;

	Target* t = new Target(TEX0, type, GSVector2i(w, h), scale, texture);

	// FetchSurface cleared the whole surface, so every alpha bit holds the value the constructor
	// recorded as the range. Without the clear the contents are whatever the pool handed back.
	if (clear && type == RenderTarget)
	{
		t->ResetAlphaKnown(GSAlphaKnownBits::Known::All(static_cast<u8>(t->m_alpha_min)));
	}

	g_texture_cache->m_target_memory_usage += t->m_texture->GetMemUsage();

	g_texture_cache->m_dst[type].push_front(t);

	t->UpdateTextureDebugName();

	return t;
}

GSTexture* GSTextureCache::LookupPaletteSource(u32 CBP, u32 CPSM, u32 CBW, GSVector2i& offset, float* scale, const GSVector2i& size)
{
	for (auto t : m_dst[RenderTarget])
	{
		if (!t->m_used)
			continue;

		GSVector2i this_offset;
		if (t->m_TEX0.TBP0 == CBP)
		{
			// Exact match, this one's likely fine, unless the format is different.
			if (t->m_TEX0.PSM != CPSM || (CBW != 0 && t->m_TEX0.TBW != CBW))
				continue;

			GL_INS("TC: Exact match on BP 0x%04x BW %u", t->m_TEX0.TBP0, t->m_TEX0.TBW);
			this_offset.x = 0;
			this_offset.y = 0;

			// If we're using native scaling we can take this opertunity to downscale the target, it should maintain this.
			if (GSConfig.UserHacks_NativeScaling != GSNativeScaling::Off && t->m_scale > 1.0f)
			{
				GSTexture* tex = g_gs_device->CreateCompatible(t->m_texture, t->GetUnscaledSize(), false);
				if (!tex)
					return nullptr;

				g_gs_device->StretchRectAuto(t->m_texture, tex, Nearest);
				m_target_memory_usage = (m_target_memory_usage - t->m_texture->GetMemUsage()) + tex->GetMemUsage();
				g_gs_device->Recycle(t->m_texture);
			
				t->m_texture = tex;
				t->m_scale = 1.0f;
				t->m_downscaled = true;
			}
		}
		else if (GSConfig.UserHacks_GPUTargetCLUTMode == GSGPUTargetCLUTMode::InsideTarget &&
				 t->m_TEX0.TBP0 < CBP && t->EndBlock() >= CBP)
		{
			// If it's more than one group of 4 blocks, it's probably going to fail, horribly.
			if ((size.x > GSLocalMemory::m_psm[CPSM].bs.x || size.y > GSLocalMemory::m_psm[CPSM].bs.y) && (CBP & 0x3) != (t->m_TEX0.TBP0 & 0x3))
				continue;
			// Somewhere within this target, can we find it?
			const GSVector4i rc(0, 0, size.x, size.y);
			SurfaceOffset so = ComputeSurfaceOffset(CBP, std::max<u32>(CBW, 0), CPSM, rc, t);
			if (!so.is_valid)
				continue;

			GL_INS("TC: Match inside RT at BP 0x%04X-0x%04X BW %u", t->m_TEX0.TBP0, t->EndBlock(), t->m_TEX0.TBW);
			this_offset.x = so.b2a_offset.left;
			this_offset.y = so.b2a_offset.top;
		}
		else
		{
			// Not inside this target or not aligned, skip.
			continue;
		}

		// Make sure the clut isn't in an area of the target where the EE has overwritten it.
		// Otherwise, we'll be using stale data on the CPU.
		if (!t->m_dirty.empty())
		{
			GL_INS("TC: Candidate is dirty, checking");

			const GSVector4i clut_rc(this_offset.x, this_offset.y, this_offset.x + size.x, this_offset.y + size.y);
			bool is_dirty = false;
			for (const GSDirtyRect& dirty : t->m_dirty)
			{
				if (!dirty.GetDirtyRect(t->m_TEX0, false).rintersect(clut_rc).rempty())
				{
					GL_INS("TC: Dirty rectangle overlaps CLUT rectangle, skipping");
					is_dirty = true;
					break;
				}
			}
			if (is_dirty)
				continue;
		}

		if (!t->UnscaleRTAlpha())
			return nullptr;

		GSRendererHW::GetInstance()->m_mem.m_clut.SetGPUTextureDirty(t->m_last_draw, t->m_texture);

		offset = this_offset;
		*scale = t->m_scale;

		return t->m_texture;
	}

	return nullptr;
}

std::shared_ptr<GSTextureCache::Palette> GSTextureCache::LookupPaletteObject(const u32* clut, u16 pal, bool need_gs_texture)
{
	return m_palette_map.LookupPalette(clut, pal, need_gs_texture);
}

void GSTextureCache::Read(Target* t, const GSVector4i& r, bool force_synchronous)
{
	const bool batched = m_read_batch_depth > 0;
	ReadOp op;
	if (IssueRead(t, r, force_synchronous, batched, op) != ReadIssue::Pending)
		return;
	if (batched)
		m_read_batch.push_back(std::move(op));
	else
		CompleteRead(op);
}

GSTextureCache::ReadIssue GSTextureCache::IssueRead(Target* t, const GSVector4i& r, bool force_synchronous, bool pooled, ReadOp& op)
{
	// The read writes local memory, after any held words under it.
	MaterialiseHeldPages(t->m_TEX0.TBP0, t->m_TEX0.TBW, t->m_TEX0.PSM, r);

	if ((!t->m_dirty.empty() && !t->m_dirty.GetTotalRect(t->m_TEX0, t->m_unscaled_size).rintersect(r).rempty()) || r.width() == 0 || r.height() == 0)
		return ReadIssue::None;

	const GIFRegTEX0& TEX0 = t->m_TEX0;
	const bool is_depth = (t->m_type == DepthStencil);

	GSTexture::Format fmt;
	ShaderConvert ps_shader;
	std::unique_ptr<GSDownloadTexture>* dltex;
	switch (TEX0.PSM)
	{
		case PSMCT32:
		case PSMCT24:
		case PSMZ32:
		case PSMZ24:
		{
			// If we're downloading a depth buffer that's been reinterpreted as a color
			// format, convert it to integer. The format/swizzle is likely wrong, but it's
			// better than writing back FP values to local memory.
			if (is_depth)
			{
				fmt = GSTexture::Format::UInt32;
				ps_shader = ShaderConvert::DEPTH32_TO_32_BITS;
				dltex = &m_uint32_download_texture;
			}
			else
			{
				fmt = GSTexture::Format::Color;
				if (t->m_rt_alpha_scale)
					ps_shader = ShaderConvert::RTA_DECORRECTION;
				else
					ps_shader = ShaderConvert::COPY;

				dltex = &m_color_download_texture;
			}
		}
		break;

		case PSMCT16:
		case PSMCT16S:
		case PSMZ16:
		case PSMZ16S:
		{
			fmt = GSTexture::Format::UInt16;
			ps_shader = is_depth ? ShaderConvert::DEPTH32_TO_16_BITS : ShaderConvert::RGB5A1_TO_16_BITS;
			dltex = &m_uint16_download_texture;
		}
		break;

		default:
			return ReadIssue::None;
	}

	// Don't overwrite bits which aren't used in the target's format.
	// Stops Burnout 3's sky from breaking when flushing targets to local memory.
	const u32 write_mask = (t->m_valid_rgb ? 0x00FFFFFFu : 0) | (t->m_valid_alpha_low ? 0x0F000000u : 0) | (t->m_valid_alpha_high ? 0xF0000000u : 0);
	if (write_mask == 0)
	{
		DbgCon.Warning("Not reading back target %x PSM %s due to no write mask", TEX0.TBP0, GSUtil::GetPSMName(TEX0.PSM));
		return ReadIssue::None;
	}

	GL_PERF("TC: Read Back Target: (0x%x)[fmt: 0x%x]. Size %dx%d", TEX0.TBP0, TEX0.PSM, r.width(), r.height());

	const GSVector4 src(GSVector4(r) * GSVector4(t->m_scale) / GSVector4(t->m_texture->GetSize()).xyxy());
	const GSVector4i drc(0, 0, r.width(), r.height());

	// A 16-bit color readback at native scale doesn't need the GPU format-convert pass:
	// copy the RGBA8 target directly and pack to RGB5A1 on the CPU below. The StretchRect
	// pass otherwise sits inside the synchronous readback window (submit -> fence wait),
	// where a whole extra render pass costs far more than packing a small rect on the CPU
	// (games that read back every frame pay it 3+ times per frame, e.g. OutRun 2006).
	const bool cpu_convert_rgb5a1 = ps_shader == ShaderConvert::RGB5A1_TO_16_BITS &&
		t->m_type == RenderTarget && t->m_scale == 1.0f &&
		t->m_texture->GetFormat() == GSTexture::Format::Color;
	if (cpu_convert_rgb5a1)
	{
		fmt = GSTexture::Format::Color;
		dltex = &m_color_download_texture;
	}

	const bool direct_read =
		(t->m_type == RenderTarget && t->m_scale == 1.0f && ps_shader == ShaderConvert::COPY) || cpu_convert_rgb5a1;

	// GSHardwareDownloadMode::Asynchronous: issue the copy into a throwaway staging texture
	// and retire it at a later VSync, so nothing here ever waits on a fence.
	const bool asynchronous = !force_synchronous &&
		GSConfig.HWDownloadMode == GSHardwareDownloadMode::Asynchronous &&
		g_gs_renderer->IsAsyncReadbackReady();

	// The same pixels already downloaded, in the round trip of the read before this one.
	if (!asynchronous && ServeReadFromStash(t, r, write_mask))
		return ReadIssue::None;

	std::unique_ptr<GSDownloadTexture> asynchronous_dltex;
	if (asynchronous)
	{
		if (m_pending_downloads.size() >= MAX_PENDING_DOWNLOADS)
		{
			// Keep the already-issued copies alive until their fences complete: dropping an
			// incoming snapshot is safer than destroying an in-flight staging allocation, and
			// it must never degrade back into a blocking readback when the GPU falls behind.
			return ReadIssue::None;
		}

		// Only recycle a staging texture of the same format — PrepareDownloadTexture() sizes
		// but does not re-format, so a mismatched buffer would be read with the wrong pitch.
		for (auto it = m_async_download_texture_pool.begin(); it != m_async_download_texture_pool.end(); ++it)
		{
			if ((*it)->GetFormat() != fmt)
				continue;

			asynchronous_dltex = std::move(*it);
			m_async_download_texture_pool.erase(it);
			break;
		}

		dltex = &asynchronous_dltex;
	}
	else if (pooled)
	{
		// A batched read keeps its pixels until the batch completes, so it needs a download texture
		// of its own. The same format only, as above.
		for (auto it = m_read_pool.begin(); it != m_read_pool.end(); ++it)
		{
			if ((*it)->GetFormat() != fmt)
				continue;

			op.owned = std::move(*it);
			m_read_pool.erase(it);
			break;
		}
		dltex = &op.owned;
	}

	if (!PrepareDownloadTexture(drc.z, drc.w, fmt, dltex))
		return ReadIssue::None;

	// PrepareDownloadTexture() reports success even when CreateDownloadTexture() returned
	// null (it null-checks the pointer-to-unique_ptr, not the unique_ptr). Don't let that
	// put a null texture into the pending queue, where Poll() would dereference it.
	if (!dltex->get())
		return ReadIssue::None;

	g_gs_device->FlushBeforeReadback();

	if (direct_read)
	{
		dltex->get()->CopyFromTexture(drc, t->m_texture, r, 0, true);
	}
	else
	{
		GSTexture* tmp = g_gs_device->CreateRenderTarget(drc.z, drc.w, fmt, false);
		if (tmp)
		{
			g_gs_device->StretchRect(t->m_texture, src, tmp, GSVector4(drc), ps_shader, Nearest);
			dltex->get()->CopyFromTexture(drc, tmp, drc, 0, true);
			g_gs_device->Recycle(tmp);
		}
		else
		{
			Console.Error("Failed to allocate temporary %dx%d target for read.", drc.z, drc.w);
			if (op.owned)
				m_read_pool.push_back(std::move(op.owned));
			return ReadIssue::None;
		}
	}

	if (asynchronous)
	{
		m_pending_downloads.push_back({std::move(asynchronous_dltex), TEX0, drc, r, write_mask,
			static_cast<u64>(g_perfmon.GetFrame()), cpu_convert_rgb5a1,
			g_gs_renderer->CaptureAsyncReadbackPageGenerations()});
		return ReadIssue::None;
	}

	op.t = t;
	op.TEX0 = TEX0;
	op.r = r;
	op.drc = drc;
	op.write_mask = write_mask;
	op.cpu_convert_rgb5a1 = cpu_convert_rgb5a1;
	op.direct = direct_read;
	op.dltex = op.owned ? nullptr : dltex;
	return ReadIssue::Pending;
}

void GSTextureCache::CompleteRead(ReadOp& op)
{
	// A batched read owns its texture (op.dltex then pointed at the op's own member, which the move into
	// the batch left behind).
	GSDownloadTexture* const dl = op.owned ? op.owned.get() : op.dltex->get();
	dl->Flush();

	if (dl->Map(op.drc))
	{
		// Why does WritePixelNN() not take a const pointer?
		u8* const bits = const_cast<u8*>(dl->GetMapPointer());
		const u32 pitch = dl->GetMapPitch();
		if (op.stash)
		{
			// Row by row: the map is only as long as the copy, whose last row is not padded to the pitch.
			const u32 row = static_cast<u32>(op.drc.z) * (dl->GetFormat() == GSTexture::Format::UInt16 ? 2u : 4u);
			m_read_stash.pitch = row;
			m_read_stash.bytes.resize(static_cast<size_t>(row) * static_cast<size_t>(op.drc.w));
			for (int y = 0; y < op.drc.w; y++)
				std::memcpy(&m_read_stash.bytes[static_cast<size_t>(y) * row], bits + static_cast<size_t>(y) * pitch, row);
		}
		else
		{
			WriteReadPixels(op.TEX0, op.r, op.drc, op.write_mask, op.cpu_convert_rgb5a1, bits, pitch);
		}
		dl->Unmap();
	}
	else if (op.stash)
	{
		m_read_stash.valid = false;
	}
	m_read_stash_stats.stashed += op.stash ? 1 : 0;

	if (op.owned)
		m_read_pool.push_back(std::move(op.owned));
}

void GSTextureCache::WriteReadPixels(const GIFRegTEX0& TEX0, const GSVector4i& r, const GSVector4i& drc, u32 write_mask,
	bool cpu_convert_rgb5a1, u8* bits, u32 pitch)
{
	std::vector<u16> packed;
	if (cpu_convert_rgb5a1)
	{
		// Bit-identical to ps_convert_rgb5a1_16bits: the shader truncates each
		// unorm channel back to its byte and packs (r&0xF8)>>3 | (g&0xF8)<<2 |
		// (b&0xF8)<<7 | (a&0x80)<<8; here c already holds those bytes.
		const u32 w = static_cast<u32>(drc.z);
		const u32 h = static_cast<u32>(drc.w);
		packed.resize(static_cast<size_t>(w) * h);
		for (u32 y = 0; y < h; y++)
		{
			const u32* src_px = reinterpret_cast<const u32*>(bits + y * pitch);
			u16* dst_px = &packed[static_cast<size_t>(y) * w];
			for (u32 x = 0; x < w; x++)
			{
				const u32 c = src_px[x];
				dst_px[x] = static_cast<u16>(
					((c >> 3) & 0x001Fu) | ((c >> 6) & 0x03E0u) | ((c >> 9) & 0x7C00u) | ((c >> 16) & 0x8000u));
			}
		}
	}

	const auto write_download = [&](GSLocalMemory& local_mem) {
		const GSOffset off = local_mem.GetOffset(TEX0.TBP0, TEX0.TBW, TEX0.PSM);
		switch (TEX0.PSM)
		{
			case PSMCT32:
			case PSMZ32:
			case PSMCT24:
			case PSMZ24:
				local_mem.WritePixel32(bits, pitch, off, r, write_mask);
				break;
			case PSMCT16:
			case PSMCT16S:
			case PSMZ16:
			case PSMZ16S:
				if (cpu_convert_rgb5a1)
				{
					local_mem.WritePixel16(reinterpret_cast<u8*>(packed.data()),
						static_cast<u32>(drc.z) * sizeof(u16), off, r);
				}
				else
				{
					local_mem.WritePixel16(bits, pitch, off, r);
				}
				break;

			default:
				Console.Error("Unknown PSM %u on Read", TEX0.PSM);
				break;
		}
	};

	write_download(g_gs_renderer->m_mem);

	// A forced-synchronous read under Asynchronous mode is authoritative too: publish it and
	// bump the page generations so an older in-flight download can't overwrite it later.
	if (GSConfig.HWDownloadMode == GSHardwareDownloadMode::Asynchronous && g_gs_renderer->IsAsyncReadbackReady())
	{
		const std::lock_guard lock(g_gs_renderer->GetAsyncReadbackMutex());
		write_download(g_gs_renderer->GetAsyncReadbackMemory());
		g_gs_renderer->MarkAsyncReadbackPagesWrittenLocked(TEX0, r);
	}
}

void GSTextureCache::FlushReadBatch()
{
	// In issue order, so local memory receives the pixels in the order the reads were asked for.
	for (ReadOp& op : m_read_batch)
		CompleteRead(op);
	m_read_batch.clear();
}

bool GSTextureCache::IsBurstFirstRead(const Target* t, const GSVector4i& r) const
{
	if (r.rempty())
		return false;
	for (const BurstFirstRead& b : m_burst_first_reads)
	{
		if (b.bp == t->m_TEX0.TBP0 && b.bw == t->m_TEX0.TBW && b.psm == t->m_TEX0.PSM && b.r.eq(r))
			return true;
	}
	return false;
}

void GSTextureCache::SetBurstFirstRead(const Target* t, const GSVector4i& r, bool burst)
{
	if (r.rempty())
		return;
	for (BurstFirstRead& b : m_burst_first_reads)
	{
		if (b.bp == t->m_TEX0.TBP0 && b.bw == t->m_TEX0.TBW && b.psm == t->m_TEX0.PSM && b.r.eq(r))
		{
			if (!burst)
				b = {};
			return;
		}
	}
	if (burst)
	{
		m_burst_first_reads[m_burst_next] = {t->m_TEX0.TBP0, t->m_TEX0.TBW, t->m_TEX0.PSM, r};
		m_burst_next = (m_burst_next + 1) % static_cast<u32>(m_burst_first_reads.size());
	}
}

void GSTextureCache::StashRead(Target* t)
{
	// A stash the next read never took says that first read is not followed by a second one.
	const ReadStash& prev = m_read_stash;
	if (!prev.used && !prev.bytes.empty() && prev.TEX0.TBP0 == t->m_TEX0.TBP0 && prev.TEX0.TBW == t->m_TEX0.TBW &&
		prev.TEX0.PSM == t->m_TEX0.PSM)
	{
		SetBurstFirstRead(t, prev.first_read, false);
	}
	m_read_stash.bytes.clear();
	m_read_stash.valid = false;
	m_read_stash.t = nullptr;

	if (GSConfig.HWDownloadMode == GSHardwareDownloadMode::Asynchronous || m_read_batch_depth == 0 ||
		!IsBurstFirstRead(t, t->m_first_read_rect) || t->m_drawn_since_read.rempty())
	{
		return;
	}

	const GSVector4i r = t->m_drawn_since_read;
	ReadOp op;
	if (IssueRead(t, r, false, true, op) != ReadIssue::Pending)
		return;

	op.stash = true;
	ReadStash& st = m_read_stash;
	st.valid = true;
	st.used = false;
	st.t = t;
	st.texture = t->m_texture;
	st.TEX0 = t->m_TEX0;
	st.r = r;
	st.first_read = t->m_first_read_rect;
	st.write_mask = op.write_mask;
	st.scale = t->m_scale;
	st.rta = t->m_rt_alpha_scale;
	st.cpu_convert_rgb5a1 = op.cpu_convert_rgb5a1;
	st.draw = g_gs_renderer->s_n;
	st.transfer = g_gs_renderer->s_transfer_n;
	st.frame = static_cast<u64>(g_perfmon.GetFrame());
	st.bytes.clear();
	m_read_batch.push_back(std::move(op));
}

bool GSTextureCache::ServeReadFromStash(Target* t, const GSVector4i& r, u32 write_mask)
{
	ReadStash& st = m_read_stash;
	if (!st.valid || st.t != t || st.bytes.empty())
		return false;
	if (st.texture != t->m_texture || st.TEX0.U64 != t->m_TEX0.U64 || !st.r.eq(r) || st.write_mask != write_mask ||
		st.scale != t->m_scale || st.rta != t->m_rt_alpha_scale || st.draw != g_gs_renderer->s_n ||
		st.transfer != g_gs_renderer->s_transfer_n || st.frame != static_cast<u64>(g_perfmon.GetFrame()))
	{
		st.valid = false;
		return false;
	}

	// The read the stash was made for: the same target, format and conversion, so IssueRead made the
	// same cpu_convert_rgb5a1 decision for it.
	const GSVector4i drc(0, 0, r.width(), r.height());
	WriteReadPixels(t->m_TEX0, r, drc, write_mask, st.cpu_convert_rgb5a1, st.bytes.data(), st.pitch);
	st.used = true;
	m_read_stash_stats.served++;
	return true;
}

void GSTextureCache::Read(Source* t, const GSVector4i& r)
{
	if (r.rempty())
		return;
	MaterialiseHeldPages(t->m_TEX0.TBP0, t->m_TEX0.TBW, t->m_TEX0.PSM, r);

	const GSVector4i drc(0, 0, r.width(), r.height());

	if (!PrepareDownloadTexture(drc.z, drc.w, GSTexture::Format::Color, &m_color_download_texture))
		return;

	m_color_download_texture->CopyFromTexture(drc, t->m_texture, r, 0, true);
	m_color_download_texture->Flush();

	if (m_color_download_texture->Map(drc))
	{
		const GSOffset off = g_gs_renderer->m_mem.GetOffset(t->m_TEX0.TBP0, t->m_TEX0.TBW, t->m_TEX0.PSM);
		g_gs_renderer->m_mem.WritePixel32(
			const_cast<u8*>(m_color_download_texture->GetMapPointer()), m_color_download_texture->GetMapPitch(), off, r);
		m_color_download_texture->Unmap();
	}
}

// GSTextureCache::Surface

GSTextureCache::Surface::Surface() = default;

GSTextureCache::Surface::~Surface() = default;

bool GSTextureCache::Surface::Inside(u32 bp, u32 bw, u32 psm, const GSVector4i& rect) const
{
	// Valid only for color formats.
	const GSOffset off(GSLocalMemory::m_psm[psm].info, bp, bw, psm);
	const u32 start_block = off.bnNoWrap(rect.x, rect.y);
	const u32 end_block = off.bnNoWrap(rect.z - 1, rect.w - 1);
	return start_block >= m_TEX0.TBP0 && end_block <= UnwrappedEndBlock();
}

bool GSTextureCache::Surface::OverlapsHelper(u32 start_block0, u32 end_block0, u32 bp, u32 bw, u32 psm, const GSVector4i& rect) const
{
	const GSOffset off(GSLocalMemory::m_psm[psm].info, bp, bw, psm);

	// Computing the end block from the bottom-right pixel will not be correct for Z formats,
	// as the block swizzle is not sequential.
	u32 end_block = off.bnNoWrap(rect.z - 1, rect.w - 1);
	u32 start_block = off.bnNoWrap(rect.x, rect.y);

	// So, if the rectangle we're checking is page-aligned, round the block number up to the end of the page.
	const GSVector2i page_size = GSLocalMemory::m_psm[psm].pgs;
	if ((rect.z & (page_size.x - 1)) == 0 && (rect.w & (page_size.y - 1)) == 0)
	{
		constexpr u32 page_mask = (1 << 5) - 1;
		end_block = (((end_block + page_mask) & ~page_mask)) - 1;
	}
	// Due to block ordering, end can be below start in a page, so if it's within a page, swap them.
	else if (end_block < start_block && ((start_block - end_block) < (1 << 5)))
	{
		std::swap(start_block, end_block);
	}

	// Wrapping around to the beginning of memory.
	if (end_block > GS_MAX_BLOCKS && bp < EndBlock() && EndBlock() < m_TEX0.TBP0)
		bp += GS_MAX_BLOCKS;

	return GSTextureCache::CheckOverlap(start_block0, end_block0, start_block, end_block);
}

bool GSTextureCache::Surface::Overlaps(u32 bp, u32 bw, u32 psm, const GSVector4i& rect) const
{
	return OverlapsHelper(m_TEX0.TBP0, UnwrappedEndBlock(), bp, bw, psm, rect);
}

// GSTextureCache::Source

GSTextureCache::Source::Source(const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA)
{
	m_TEX0 = TEX0;
	m_TEXA = TEXA;
}

GSTextureCache::Source::~Source()
{
	_aligned_free(m_write.rect);

	// Shared textures are pointers copy. Therefore no allocation
	// to recycle.
	if (!m_shared_texture && !m_from_hash_cache && m_texture)
	{
		if (m_from_target)
			g_texture_cache->m_target_memory_usage -= m_texture->GetMemUsage();
		else
			g_texture_cache->m_source_memory_usage -= m_texture->GetMemUsage();
		g_gs_device->Recycle(m_texture);
	}
}

bool GSTextureCache::Source::IsPaletteFormat() const
{
	return (GSLocalMemory::m_psm[m_TEX0.PSM].pal > 0);
}

void GSTextureCache::Source::SetPages()
{
	const int tw = 1 << m_TEX0.TW;
	const int th = 1 << m_TEX0.TH;

	m_repeating = !m_from_hash_cache && m_TEX0.IsRepeating() && !m_region.IsFixedTEX0(tw, th);

	if (m_repeating && !m_target && !CanPreload())
	{
		// TODO: wrong for lupin/invalid tex0
		m_p2t = g_gs_renderer->m_mem.GetPage2TileMap(m_TEX0);
	}

	// Target regions are inverted - we're pointing to an area from the target BP, which might be offset,
	// not an area from the source BP which is definitely offset. So use the target's BP instead, otherwise
	// if the target gets invalidated, and we're offset, and the area doesn't cover us, we won't get removed.
	const GSOffset offset =
		(m_target && m_region.HasEither()) ?
			g_gs_renderer->m_mem.GetOffset(m_from_target_TEX0.TBP0, m_from_target_TEX0.TBW, m_from_target_TEX0.PSM) :
			g_gs_renderer->m_mem.GetOffset(m_TEX0.TBP0, m_TEX0.TBW, m_TEX0.PSM);
	const GSVector4i rect = m_region.GetRect(tw, th);
	m_pages = offset.pageLooperForRect(rect);
}

void GSTextureCache::Source::Update(const GSVector4i& rect, int level)
{
	m_age = 0;
	if (m_from_target)
		m_from_target->m_age = 0;

	if (m_target || m_from_hash_cache || (m_complete_layers & (1u << level)))
		return;

	// m_TEX0 is the level's (UpdateLayer sets it).
	g_texture_cache->MaterialiseHeldTexture(m_TEX0, nullptr);

	if (CanPreload())
	{
		PreloadLevel(level);
		return;
	}

	const GSVector2i& bs = GSLocalMemory::m_psm[m_TEX0.PSM].bs;
	const int tw = 1 << m_TEX0.TW;
	const int th = 1 << m_TEX0.TH;

	GSVector4i r(rect);
	const GSVector4i region_rect(m_region.GetRect(tw, th));

	// Clamp to region, the input rect should already be moved to it.
	if (m_region.HasEither())
		r = r.rintersect(region_rect);

	r = r.ralign<Align_Outside>(bs);

	if (region_rect.eq(r.rintersect(region_rect)))
		m_complete_layers |= (1u << level);

	const GSOffset off = g_gs_renderer->m_mem.GetOffset(m_TEX0.TBP0, m_TEX0.TBW, m_TEX0.PSM);
	GSOffset::BNHelper bn = off.bnMulti(r.left, r.top);

	u32 blocks = 0;

	if (!m_valid)
		m_valid = std::make_unique<u32[]>(GS_MAX_PAGES);

	if (m_repeating)
	{
		for (int y = r.top; y < r.bottom; y += bs.y, bn.nextBlockY())
		{
			for (int x = r.left; x < r.right; bn.nextBlockX(), x += bs.x)
			{
				const int i = (bn.blkY() << 7) + bn.blkX();
				const u32 addr = i % GS_MAX_BLOCKS;

				const u32 row = addr >> 5u;
				const u32 col = 1 << (addr & 31u);

				if ((m_valid[row] & col) == 0)
				{
					m_valid[row] |= col;

					Write(GSVector4i(x, y, x + bs.x, y + bs.y), level, off);

					blocks++;
				}
			}
		}
	}
	else
	{
		for (int y = r.top; y < r.bottom; y += bs.y, bn.nextBlockY())
		{
			for (int x = r.left; x < r.right; x += bs.x, bn.nextBlockX())
			{
				const u32 block = bn.value();
				const u32 row = block >> 5u;
				const u32 col = 1 << (block & 31u);

				if ((m_valid[row] & col) == 0)
				{
					m_valid[row] |= col;

					Write(GSVector4i(x, y, x + bs.x, y + bs.y), level, off);

					blocks++;
				}
			}
		}
	}

	if (blocks > 0)
	{
		g_perfmon.Put(GSPerfMon::Unswizzle, bs.x * bs.y * blocks << (m_palette ? 2 : 0));
		Flush(m_write.count, level, off);
	}
}

void GSTextureCache::Source::UpdateLayer(const GIFRegTEX0& TEX0, const GSVector4i& rect, int layer)
{
	if (layer > 6)
		return;

	if (m_target) // Yeah keep dreaming
		return;

	if (TEX0 == m_layer_TEX0[layer])
		return;

	const GIFRegTEX0 old_TEX0 = m_TEX0;

	m_layer_TEX0[layer] = TEX0;
	m_TEX0 = TEX0;

	Update(rect, layer);

	m_TEX0 = old_TEX0;
}

void GSTextureCache::Source::Write(const GSVector4i& r, int layer, const GSOffset& off)
{
	if (!m_write.rect)
		m_write.rect = static_cast<GSVector4i*>(_aligned_malloc(3 * sizeof(GSVector4i), 16));

	m_write.rect[m_write.count++] = r;

	while (m_write.count >= 2)
	{
		GSVector4i& a = m_write.rect[m_write.count - 2];
		GSVector4i& b = m_write.rect[m_write.count - 1];

		if ((a == b.zyxw()).mask() == 0xfff0)
		{
			a.right = b.right; // extend right

			m_write.count--;
		}
		else if ((a == b.xwzy()).mask() == 0xff0f)
		{
			a.bottom = b.bottom; // extend down

			m_write.count--;
		}
		else
		{
			break;
		}
	}

	if (m_write.count > 2)
	{
		Flush(1, layer, off);
	}
}

void GSTextureCache::Source::Flush(u32 count, int layer, const GSOffset& off)
{
	// This function as written will not work for paletted formats copied from framebuffers
	// because they are 8 or 4 bit formats on the GS and the GS local memory module reads
	// these into an 8 bit format while the D3D surfaces are 32 bit.
	// However the function is never called for these cases.  This is just for information
	// should someone wish to use this function for these cases later.
	const GSLocalMemory::psm_t& psm = GSLocalMemory::m_psm[m_TEX0.PSM];
	const SourceRegion region((layer == 0) ? m_region : m_region.AdjustForMipmap(layer));

	// For the invalid tex0 case, the region might be larger than TEX0.TW/TH.
	// Clamp TW/TH to 11, as GS memory loops around 2048,
	// anything higher than 12 causes a crash when texture mapping isn't supported like in Direct3D11.
	const GSVector2i tex0_tw_th = GSVector2i(std::min(static_cast<int>(m_TEX0.TW), 11), std::min(static_cast<int>(m_TEX0.TH), 11));
	const int tw = std::max(region.GetWidth(), 1 << tex0_tw_th.x);
	const int th = std::max(region.GetHeight(), 1 << tex0_tw_th.y);
	const GSVector4i tex_r(region.GetRect(tw, th));

	int pitch = std::max(tw, psm.bs.x) * sizeof(u32);

	GSLocalMemory& mem = g_gs_renderer->m_mem;

	GSLocalMemory::readTexture rtx = psm.rtx;

	if (m_palette)
	{
		pitch >>= 2;
		rtx = psm.rtxP;
	}

	pitch = VectorAlign(pitch);

	for (u32 i = 0; i < count; i++)
	{
		const GSVector4i r(m_write.rect[i]);

		// if update rect lies to the left/above of the region rectangle, or extends past the texture bounds, we can't use a direct map
		if (((r > tex_r).mask() & 0xff00) == 0 && ((tex_r > r).mask() & 0x00ff) == 0)
		{
			GSTexture::GSMap m;
			const GSVector4i map_r(r - tex_r.xyxy());
			if (m_texture->Map(m, &map_r, layer))
			{
				rtx(mem, off, r, m.bits, m.pitch, m_TEXA);
				m_texture->Unmap();
				continue;
			}
		}

		const GSVector4i rint(r.rintersect(tex_r));
		if (rint.width() == 0 || rint.height() == 0)
			continue;

		s_unswizzled_level.valid = false;
		rtx(mem, off, r, s_unswizzle_buffer, pitch, m_TEXA);

		// need to offset if we're a region texture
		const u8* src = s_unswizzle_buffer + (pitch * static_cast<u32>(std::max(tex_r.top - r.top, 0))) +
		                (static_cast<u32>(std::max(tex_r.left - r.left, 0)) << (m_palette ? 0 : 2));
		m_texture->Update(rint - tex_r.xyxy(), src, pitch, layer);
	}

	if (count < m_write.count)
	{
		// Warning src and destination overlap. Memmove must be used instead of memcpy
		memmove(&m_write.rect[0], &m_write.rect[count], (m_write.count - count) * sizeof(m_write.rect[0]));
	}

	m_write.count -= count;
}

void GSTextureCache::Source::PreloadLevel(int level)
{
	// m_TEX0 is adjusted for mips (messy, should be changed).
	const HashType hash = HashTexture(m_TEX0, m_TEXA, m_region);

	// Layer is complete again, regardless of whether the hash matches or not (and we reupload).
	const u8 layer_bit = static_cast<u8>(1) << level;
	m_complete_layers |= layer_bit;

	// Check whether the hash matches. Black textures will be 0, so check the valid bit.
	if ((m_valid_hashes & layer_bit) && m_layer_hash[level] == hash)
		return;

	m_valid_hashes |= layer_bit;
	m_layer_hash[level] = hash;

	// And upload the texture.
	if (!m_valid_alpha_minmax)
	{
		PreloadTexture(m_TEX0, m_TEXA, m_region.AdjustForMipmap(level), g_gs_renderer->m_mem, m_palette != nullptr,
			m_texture, level, nullptr);
	}
	else
	{
		std::pair<u8, u8> mip_alpha_minmax;
		PreloadTexture(m_TEX0, m_TEXA, m_region.AdjustForMipmap(level), g_gs_renderer->m_mem, m_palette != nullptr,
			m_texture, level, &mip_alpha_minmax);
		// The entire alpha is always recalculated
		m_alpha_minmax.first = std::min(m_alpha_minmax.first, mip_alpha_minmax.first);
		m_alpha_minmax.second = std::max(m_alpha_minmax.second, mip_alpha_minmax.second);
	}
}

bool GSTextureCache::Source::ClutMatch(const PaletteKey& palette_key)
{
	return PaletteKeyEqual()(palette_key, m_palette_obj->GetPaletteKey());
}

// GSTextureCache::Target

GSTextureCache::Target::Target(GIFRegTEX0 TEX0, int type, const GSVector2i& unscaled_size, float scale, GSTexture* texture)
	: m_type(type)
	, m_used(type == RenderTarget) // FIXME
	, m_valid(GSVector4i::zero())
{
	m_is_target = true;
	SetTEX0(TEX0);
	SetEndBlock(m_TEX0.TBP0);
	m_unscaled_size = unscaled_size;
	m_scale = scale;
	m_texture = texture;
	m_downscaled = scale == 1.0f && g_gs_renderer->GetUpscaleMultiplier() > 1.0f;

	if ((m_TEX0.PSM & 0xf) == PSMCT24)
	{
		m_alpha_min = 128;
		m_alpha_max = 128;
	}
	else
	{
		m_alpha_min = 0;
		m_alpha_max = 0;
	}
	m_32_bits_fmt |= (GSLocalMemory::m_psm[TEX0.PSM].trbpp != 16);
}

GSTextureCache::Target::~Target()
{
	GSTextureCache::UnindexTarget(this);

	// The renderer is gone already when its destructor frees the cache.
	if (GSRendererHW* const renderer = GSRendererHW::GetInstance())
		renderer->ForgetRowTarget(this);

	// Words it held for local memory stay held without it (local memory outlives the target).
	if (g_texture_cache)
		g_texture_cache->ReleaseHeld(this);

	// Targets should never be shared.
	pxAssert(!m_shared_texture);

	if (m_texture)
	{
		g_texture_cache->m_target_memory_usage -= m_texture->GetMemUsage();
		g_gs_device->Recycle(m_texture);
	}

#ifdef PCSX2_DEVBUILD
	// Make sure all sources referencing this target have been removed.
	for (GSTextureCache::Source* src : g_texture_cache->m_src.m_surfaces)
	{
		if (src->m_from_target == this)
		{
			pxFail(fmt::format("Source at TBP {:x} for target at TBP {:x} on target invalidation",
				static_cast<u32>(src->m_TEX0.TBP0), static_cast<u32>(m_TEX0.TBP0)
			).c_str());
			break;
		}
	}
#endif
}

bool GSTextureCache::Target::OverlapsValid(u32 bp, u32 bw, u32 psm, const GSVector4i& rect) const
{
	const u32 valid_start_block = GSLocalMemory::GetStartBlockAddress(m_TEX0.TBP0, m_TEX0.TBW, m_TEX0.PSM, m_valid);
	return OverlapsHelper(valid_start_block, UnwrappedEndBlock(), bp, bw, psm, rect);
}

bool GSTextureCache::Target::Update(bool cannot_scale)
{
	m_age = 0;

	// FIXME: the union of the rects may also update wrong parts of the render target (but a lot faster :)
	// GH: it must be doable
	// 1/ rescale the new t to the good size
	// 2/ copy each rectangle (rescale the rectangle) (use CopyRect or multiple vertex)
	// Alternate
	// 1/ uses multiple vertex rectangle

	if (m_dirty.empty())
		return true;

	// The dirty rectangles are drawn from local memory.
	if (g_texture_cache->HasHeldPages())
	{
		g_texture_cache->MaterialiseHeldPages(m_TEX0.TBP0, m_TEX0.TBW, m_TEX0.PSM,
			m_dirty.GetTotalRect(m_TEX0, m_unscaled_size));
	}

	// No handling please
	if (m_type == DepthStencil && GSConfig.UserHacks_DisableDepthSupport)
	{
		// do the most likely thing a direct write would do, clear it
		GL_INS("TC: ERROR: Update DepthStencil dummy");
		m_dirty.clear();
		return true;
	}

	const GSVector4i total_rect = m_dirty.GetTotalRect(m_TEX0, m_unscaled_size);
	if (total_rect.rempty())
	{
		GL_INS("TC: ERROR: Nothing to update?");
		m_dirty.clear();
		return true;
	}

	const GSVector4i t_offset(total_rect.xyxy());
	const GSVector4i t_size(total_rect - t_offset);
	const GSVector4 t_sizef(t_size.zwzw());

	// This'll leave undefined data in pixels that we're not reading from... shouldn't hurt anything.
	GSTexture* const t = g_gs_device->CreateTexture(t_size.z, t_size.w, 1, GSTexture::Format::Color);
	if (!t) [[unlikely]]
	{
		Console.Error("Failed to allocate %dx%d for update source", t_size.z, t_size.w);
		return false;
	}

	// FetchSurface can clamp a request to the device limit.
	if (t->GetWidth() != t_size.z || t->GetHeight() != t_size.w) [[unlikely]]
	{
		g_gs_device->Recycle(t);
		return false;
	}

	GIFRegTEXA TEXA = {};
	TEXA.AEM = 0;
	TEXA.TA0 = 0;
	TEXA.TA1 = 0x80;

	// Bilinear filtering this is probably not a good thing, at least in native, but upscaling Nearest can be gross and messy.
	// It's needed for depth, though.. filtering depth doesn't make much sense, but SMT3 needs it..
	const bool upscaled = (m_scale != 1.0f);
	const bool is_depth = m_type == DepthStencil;
	const bool override_linear = (upscaled && GSConfig.UserHacks_BilinearHack == GSBilinearDirtyMode::ForceBilinear);
	const bool linear = (upscaled && ((!is_depth && GSConfig.UserHacks_BilinearHack != GSBilinearDirtyMode::ForceNearest) || is_depth));

	GSDevice::MultiStretchRect* drects = static_cast<GSDevice::MultiStretchRect*>(
		alloca(sizeof(GSDevice::MultiStretchRect) * static_cast<u32>(m_dirty.size())));
	u32 ndrects = 0;

	// There are cases where the alpha gets populated with font data, and the target has previously been PSMCT32 (or will be) so we need to make sure it gets filled in.
	const u32 psm = (m_TEX0.PSM == PSMCT24) ? PSMCT32 : m_TEX0.PSM;
	const GSOffset off(g_gs_renderer->m_mem.GetOffset(m_TEX0.TBP0, m_TEX0.TBW, psm));
	const u32 bpp = GSLocalMemory::m_psm[m_TEX0.PSM].bpp;

	std::pair<u8, u8> alpha_minmax = {255, 0};
	bool transferring_alpha = false;

	for (size_t i = 0; i < m_dirty.size(); i++)
	{
		// Don't align the area we write to the target to the block size. If the format matches, the writes don't need
		// to be block aligned. We still read the whole thing in, because that's the granularity that ReadTexture
		// operates at, but discard those pixels when updating the framebuffer. Onimusha 2 does this dance where it
		// uploads the left 4 pixels to the middle of the image, then moves it to the left, and because we process
		// the move in hardware, local memory never gets updated, and thus is stale.
		const GSVector4i update_r = m_dirty.GetDirtyRect(i, m_TEX0, total_rect, false);
		if (update_r.rempty())
			continue;

		transferring_alpha |= m_dirty[i].rgba.c.a;

		const GSVector4i read_r = m_dirty.GetDirtyRect(i, m_TEX0, total_rect, true);

		// Keep the usual single upload. Only split a read that cannot fit in scratch,
		// and cut between blocks so only the final strip can end inside a block.
		const int pitch = VectorAlign(read_r.width() * sizeof(u32));
		int rows = read_r.height();
		if (static_cast<size_t>(pitch) * rows > UNSWIZZLE_BUFFER_SIZE) [[unlikely]]
		{
			const int block_height = GSLocalMemory::m_psm[psm].bs.y;
			rows = static_cast<int>(UNSWIZZLE_BUFFER_SIZE / pitch);
			rows -= rows % block_height;
			if (!rows)
			{
				g_gs_device->Recycle(t);
				return false;
			}
		}

		const bool read_alpha = ((m_TEX0.PSM & 0xf) != PSMCT24 || m_valid_alpha_high || m_valid_alpha_low) &&
			m_dirty[i].rgba.c.a && bpp >= 16;
		s_unswizzled_level.valid = false;
		for (int y = read_r.top; y < read_r.bottom; y += rows)
		{
			const GSVector4i strip(read_r.left, y, read_r.right, std::min(y + rows, read_r.bottom));
			g_gs_renderer->m_mem.ReadTexture(off, strip, s_unswizzle_buffer, pitch, TEXA);
			if (read_alpha)
			{
				const auto range = GSGetRGBA8AlphaMinMax(s_unswizzle_buffer, strip.width(), strip.height(), pitch);
				alpha_minmax.first = std::min(alpha_minmax.first, range.first);
				alpha_minmax.second = std::max(alpha_minmax.second, range.second);
			}

			if (!t->Update(strip - t_offset, s_unswizzle_buffer, pitch)) [[unlikely]]
			{
				g_gs_device->Recycle(t);
				return false;
			}
		}

		GSDevice::MultiStretchRect& drect = drects[ndrects++];
		drect.src = t;
		drect.src_rect = GSVector4(update_r - t_offset) / t_sizef;
		drect.dst_rect = GSVector4(update_r) * GSVector4(m_scale);
		drect.filter = BilnIf(linear && (is_depth || m_dirty[i].req_linear || override_linear));

		// Copy the new GS memory content into the destination texture.
		if (m_type == RenderTarget)
		{
			GL_INS("TC: ERROR: Update RenderTarget 0x%x bw:%d (%d,%d => %d,%d)", m_TEX0.TBP0, m_TEX0.TBW,
				update_r.x, update_r.y, update_r.z, update_r.w);
			drect.wmask = static_cast<u8>(m_dirty[i].rgba._u32);
		}
		else if (m_type == DepthStencil)
		{
			GL_INS("TC: ERROR: Update DepthStencil 0x%x", m_TEX0.TBP0);
			drect.wmask = 0xF;
		}
	}

	if (ndrects > 0)
	{
		if (m_type == RenderTarget && transferring_alpha && bpp >= 16)
		{
			if (alpha_minmax.second > 128 || (m_TEX0.PSM & 0xf) == PSMCT24)
			{
				if (!UnscaleRTAlpha()) [[unlikely]]
				{
					g_gs_device->Recycle(t);
					return false;
				}
			}
			else if (!cannot_scale && total_rect.rintersect(m_valid).eq(m_valid))
				m_rt_alpha_scale = true;
		}

		// No need to sort here, it's all the one texture.
		// A colour target is always uploaded as RGBA8 whatever its PSM says (the 16-bit
		// formats are expanded by ReadTexture above), and GetConvertShader asserts a
		// 32-bit Color->Color pair; only the depth conversions select on the bpp.
		const u32 convert_bpp = (m_type == RenderTarget) ? 32 : bpp;
		ShaderConvertSelector shader = GetConvertShader(GSTexture::Format::Color, m_texture->GetFormat(), convert_bpp, convert_bpp, 0xF, drects[0].filter);

		if (m_type == RenderTarget && m_rt_alpha_scale && shader.Shader() == ShaderConvert::COPY)
		{
			shader = shader.SetShader(ShaderConvert::RTA_CORRECTION);
		}

		g_gs_device->DrawMultiStretchRects(drects, ndrects, m_texture, shader);
	}

	const bool full_alpha_upload = transferring_alpha && bpp >= 16 && !m_dirty.MoreThanOne() && total_rect.eq(m_valid);
	if (transferring_alpha && bpp >= 16)
	{
		// A 24-bit target with no valid alpha is not read for it: alpha_minmax is still empty (255 to 0), and the
		// range stays where the format fixed it, as the merge below leaves it.
		const bool alpha_read = alpha_minmax.first <= alpha_minmax.second;
		if (!full_alpha_upload || !alpha_read)
		{
			m_alpha_min = std::min(static_cast<int>(alpha_minmax.first), m_alpha_min);
			m_alpha_max = std::max(static_cast<int>(alpha_minmax.second), m_alpha_max);
		}
		else
		{
			m_alpha_min = alpha_minmax.first;
			m_alpha_max = alpha_minmax.second;
		}

		m_alpha_known = GSAlphaKnownBits::AfterUpload(
			m_alpha_known, alpha_minmax.first, alpha_minmax.second, full_alpha_upload);
		m_alpha_rects.AfterUpload(total_rect, alpha_minmax.first, alpha_minmax.second);
		if (full_alpha_upload)
			m_alpha_known_via_union = false;

		m_alpha_range |= alpha_minmax.first != alpha_minmax.second;
	}

	g_gs_device->Recycle(t);

	if (m_type == DepthStencil && g_texture_cache->GetTemporaryZ() != nullptr)
	{
		if (g_texture_cache->GetTemporaryZInfo().ZBP == m_TEX0.TBP0)
		{
			const GSTextureCache::TempZAddress z_address_info = g_texture_cache->GetTemporaryZInfo();
			if (m_TEX0.TBP0 == z_address_info.ZBP)
			{
				//GL_CACHE("TC: RT in RT Updating Z copy on draw %lld z_offset %d", s_n, z_address_info.offset);
				const GSVector4i dRect = GSVector4i(
					total_rect.x * m_scale,
					(z_address_info.offset + total_rect.y) * m_scale,
					(total_rect.z + (1.0f / m_scale)) * m_scale,
					(z_address_info.offset + total_rect.w + (1.0f / m_scale)) * m_scale);
				g_gs_device->StretchRectAuto(m_texture,
					GSVector4(total_rect.x / static_cast<float>(m_unscaled_size.x),
					          total_rect.y / static_cast<float>(m_unscaled_size.y),
					          (total_rect.z + (1.0f / m_scale)) / static_cast<float>(m_unscaled_size.x),
					          (total_rect.w + (1.0f / m_scale)) / static_cast<float>(m_unscaled_size.y)),
					g_texture_cache->GetTemporaryZ(), GSVector4(dRect), Nearest);
			}
		}
	}

	m_dirty.clear();
	return true;
}

bool GSTextureCache::Target::UpdateIfDirtyIntersects(const GSVector4i& rc)
{
	m_age = 0;

	for (auto& dirty : m_dirty)
	{
		const GSVector4i dirty_rc(dirty.GetDirtyRect(m_TEX0, false));
		if (dirty_rc.rintersect(rc).rempty())
			continue;

		// strictly speaking, we only need to update the area outside of the move.
		// but, to keep things simple, just update the whole thing
		GL_CACHE("TC: Update dirty rectangle [%d,%d,%d,%d] due to intersection with [%d,%d,%d,%d]",
			dirty_rc.x, dirty_rc.y, dirty_rc.z, dirty_rc.w, rc.x, rc.y, rc.z, rc.w);
		return Update();
	}
	return true;
}

void GSTextureCache::Target::UpdateValidChannels(u32 psm, u32 fbmsk)
{
	const GSLocalMemory::psm_t& psm_s = GSLocalMemory::m_psm[psm];
	m_valid_alpha_low |= (psm_s.trbpp == 32 && (fbmsk & 0x0F000000) != 0x0F000000) || (psm_s.trbpp == 16);
	m_valid_alpha_high |= (psm_s.trbpp == 32 && (fbmsk & 0xF0000000) != 0xF0000000) || (psm_s.trbpp == 16);
	m_valid_rgb |= (psm_s.trbpp >= 24 && (fbmsk & 0x00FFFFFF) != 0x00FFFFFF) || (psm_s.trbpp == 16);
}

bool GSTextureCache::Target::HasValidBitsForFormat(u32 psm, bool req_color, bool req_alpha, bool width_match)
{
	// Grab validities..
	bool alpha_valid = false;
	bool color_valid = false;

	switch (psm)
	{
		case PSMT4:
			return (m_valid_rgb && m_valid_alpha_low && m_valid_alpha_high);
		case PSMT8H:
			return m_valid_alpha_low || m_valid_alpha_high;
		case PSMT4HL:
			return m_valid_alpha_low;
		case PSMT4HH:
			return m_valid_alpha_high;
		case PSMT8: // Down here because of channel shuffles.
		default:
			alpha_valid = m_valid_alpha_low || m_valid_alpha_high;
			color_valid = m_valid_rgb;

			if (req_alpha && !alpha_valid && color_valid && (m_TEX0.PSM & 0xF) <= PSMCT24 && (psm & 0xF) == PSMCT32)
			{
				RGBAMask mask;
				mask._u32 = 0x8;
				m_TEX0.PSM &= ~PSMCT24;

				if (!(m_dirty.GetDirtyChannels() & 0x8))
					MarkTargetDirty(this, m_valid, m_TEX0.PSM, m_TEX0.TBW, mask, false);

				alpha_valid = true; // This is going to get resolved going forward.
			}
			break;
	}

	return (!req_color || color_valid) && (!req_alpha || alpha_valid);
}

void GSTextureCache::Target::ResizeDrawn(const GSVector4i& rect)
{
	m_drawn_since_read = m_drawn_since_read.rintersect(rect);
}


void GSTextureCache::Target::UpdateDrawn(const GSVector4i& rect, bool can_update_size)
{
	if (m_drawn_since_read.rempty())
	{
		m_drawn_since_read = rect.rintersect(m_valid);
	}
	else if (can_update_size)
	{
		m_drawn_since_read = m_drawn_since_read.runion(rect);
	}
}

void GSTextureCache::Target::AssertAlphaKnownAgreesWithRange(const char* site) const
{
#ifdef PCSX2_DEVBUILD
	if (!GSAlphaKnownBits::RangeAdmits(m_alpha_min, m_alpha_max, m_alpha_known))
	{
		Console.Error("TC: target 0x%x alpha known bits %02x=%02x contradict range %d-%d at %s", m_TEX0.TBP0,
			m_alpha_known.bits, m_alpha_known.value, m_alpha_min, m_alpha_max, site);
		pxFailRel("alpha known bits contradict the alpha range");
	}
#else
	(void)site;
#endif
}

// GetEndBlockAddress of the target's layout and valid area. It is a function of those four values alone, and the
// draw path asks for it three times a draw with none of them changed, so the last answer is kept beside its inputs.
u32 GSTextureCache::Target::EndBlockOfValid()
{
	const u32 layout = m_TEX0.U32[0] & 0x3ffffff; // TBP0, TBW, PSM
	if (!m_end_of_valid_known || layout != m_end_of_valid_layout || !m_valid.eq(m_end_of_valid_rect))
	{
		m_end_of_valid = GSLocalMemory::GetEndBlockAddress(m_TEX0.TBP0, m_TEX0.TBW, m_TEX0.PSM, m_valid);
		m_end_of_valid_layout = layout;
		m_end_of_valid_rect = m_valid;
		m_end_of_valid_known = true;
	}
	return m_end_of_valid;
}

void GSTextureCache::Target::ResizeValidity(const GSVector4i& rect)
{
	if (!m_valid.eq(GSVector4i::zero()))
	{
		m_valid = m_valid.rintersect(rect);
		m_drawn_since_read = m_drawn_since_read.rintersect(rect);
		SetEndBlock(EndBlockOfValid());
	}

	// Else No valid size, so need to resize down.

	// GL_CACHE("TC: ResizeValidity (0x%x->0x%x) from R:%d,%d Valid: %d,%d", m_TEX0.TBP0, EndBlock(), rect.z, rect.w, m_valid.z, m_valid.w);
}

void GSTextureCache::Target::UpdateValidity(const GSVector4i& rect, bool can_resize)
{
	const GSVector4i old_valid = m_valid;

	if (m_valid.eq(GSVector4i::zero()))
	{
		m_valid = rect;

		SetEndBlock(EndBlockOfValid());
	}
	else if (can_resize)
	{
		m_valid = m_valid.runion(rect);

		SetEndBlock(EndBlockOfValid());
	}

	// Growth matters to any claim of the form "every pixel of this target holds X": the
	// pixels the rect just gained have had nothing written to them.
	if (!m_valid.eq(old_valid))
	{
		m_alpha_known = GSAlphaKnownBits::AfterGrow(m_alpha_known);
	}

	// GL_CACHE("TC: UpdateValidity (0x%x->0x%x) from R:%d,%d Valid: %d,%d", m_TEX0.TBP0, EndBlock(), rect.z, rect.w, m_valid.z, m_valid.w);
}

bool GSTextureCache::Target::ResizeTexture(int new_unscaled_width, int new_unscaled_height, bool recycle_old, bool require_new_rect, GSVector4i new_rect, bool keep_old)
{
	const GSVector2i size = m_texture->GetSize();
	const GSVector2i new_unscaled_size = AlignTargetSize(GSVector2i(new_unscaled_width, new_unscaled_height), m_scale);
	const GSVector2i new_size = ScaleRenderTargetSize(new_unscaled_size, m_scale);

	if (size.x == new_size.x && size.y == new_size.y && !require_new_rect)
		return true;
	BumpTargetGeneration();

	const bool clear = (new_size.x > size.x || new_size.y > size.y);

	GSTexture* tex = g_gs_device->CreateCompatible(m_texture, new_size, clear, PreferReusedLabelledTexture());
	const GSAlphaKnownRects::Key old_alpha_rects_key = AlphaRectsKey();
	if (!tex)
	{
		Console.Error("(ResizeTexture) Failed to allocate %dx%d texture from %dx%d texture", size.x, size.y, new_size.x, new_size.y);
		return false;
	}

	// Only need to copy if it's been written to.
	const bool copied_in_place = m_texture->GetState() == GSTexture::State::Dirty && !require_new_rect && !tex->IsDepthLike();
	if (m_texture->GetState() == GSTexture::State::Dirty)
	{
		const GSVector4i rc = require_new_rect ? new_rect : GSVector4i::loadh(size.min(new_size));
		if (tex->IsDepthLike())
		{
			// Can't do partial copies in DirectX for depth textures, and it's probably not ideal in other
			// APIs either. So use a fullscreen quad setting depth instead.
			// Use bilinear to avoid artifacts with upscaling during native scaling.
			const bool req_bilinear = m_downscaled && m_scale < g_gs_renderer->GetUpscaleMultiplier();
			g_gs_device->StretchRectAuto(m_texture, tex, GSVector4(rc), req_bilinear ? Biln : Nearest);
		}
		else
		{
			if (require_new_rect)
			{
				g_gs_device->StretchRectAuto(m_texture, tex, GSVector4(rc), Nearest);
			}
			else
			{
				// Fast memcpy()-like path for color targets.
				g_gs_device->CopyRect(m_texture, tex, rc, 0, 0);
			}
		}
	}
	else if (m_texture->GetState() == GSTexture::State::Cleared)
	{
		// Otherwise just pass the clear through.
		if (tex->IsDepthLike())
			g_gs_device->ClearDepth(tex, m_texture->GetClearDepth());
		else
			g_gs_device->ClearRenderTarget(tex, m_texture->GetClearColor());
	}
	else
	{
		g_gs_device->InvalidateRenderTarget(tex);
	}


	if (!keep_old)
	{
		g_texture_cache->m_target_memory_usage = (g_texture_cache->m_target_memory_usage - m_texture->GetMemUsage()) + tex->GetMemUsage();

		if (recycle_old)
			g_gs_device->Recycle(m_texture);
		else
			delete m_texture;
	}
	else
		g_texture_cache->m_target_memory_usage += tex->GetMemUsage();

	const GSVector2i old_unscaled_size = m_unscaled_size;
	m_texture = tex;
	m_unscaled_size = new_unscaled_size;

	// A plain copy keeps every pixel where it was, up to the smaller of the two sizes. Anything
	// else (a stretch to a new rect, a pending clear, no contents) leaves the rectangles nothing.
	if (copied_in_place)
		m_alpha_rects.Moved(old_alpha_rects_key, AlphaRectsKey(), GSVector4i::loadh(old_unscaled_size.min(new_unscaled_size)));
	else
		m_alpha_rects.Clear();

	// The pixels a larger allocation gained are the zero it was cleared to.
	if (clear)
	{
		m_alpha_known = GSAlphaKnownBits::AfterGrow(m_alpha_known);
	}

	UpdateTextureDebugName();

	return true;
}

void GSTextureCache::Target::UpdateTextureDebugName()
{
#ifdef PCSX2_DEVBUILD
	if (GSConfig.UseDebugDevice)
	{
		m_texture->SetDebugName(SmallString::from_format("{} 0x{:X} {} BW={} {}x{}",
			m_type ? "DS" : "RT", static_cast<u32>(m_TEX0.TBP0), GSUtil::GetPSMName(m_TEX0.PSM), static_cast<u32>(m_TEX0.TBW),
			m_unscaled_size.x, m_unscaled_size.y));
	}
#endif
}

// GSTextureCache::TargetList

void GSTextureCache::TargetList::push_front(Target* t)
{
	BumpTargetGeneration();
	m_list.push_front(t);
}

FastListIterator<GSTextureCache::Target*> GSTextureCache::TargetList::erase(FastListIterator<Target*> i)
{
	BumpTargetGeneration();
	return m_list.erase(i);
}

void GSTextureCache::TargetList::clear()
{
	BumpTargetGeneration();
	m_list.clear();
}

void GSTextureCache::TargetList::MoveFront(u16 index)
{
	if (m_list.begin().Index() != index)
		BumpTargetGeneration();
	m_list.MoveFront(index);
}

// GSTextureCache::SourceMap

void GSTextureCache::SourceMap::Add(Source* s, const GIFRegTEX0& TEX0)
{
	m_surfaces.insert(s);

	// The source pointer will be stored/duplicated in all m_map[array of pages]. A page's version stays: the source
	// goes in at the front, and a remembered lookup walks the sources ahead of the one it found.
	s->m_pages.loopPages([this, s](u32 page) {
		s->m_erase_it[page] = m_map[page].InsertFront(s);
		m_page_used[page >> 6] |= u64(1) << (page & 63);
	});
}

void GSTextureCache::SourceMap::SwapTexture(GSTexture* old_tex, GSTexture* new_tex)
{
	for (auto s : m_surfaces)
	{
		if (s->m_texture == old_tex)
			s->m_texture = new_tex;
	}
}

void GSTextureCache::SourceMap::RemoveAll()
{
	BumpGeneration();
	for (auto s : m_surfaces)
	{
		if (s->m_from_hash_cache)
		{
			pxAssert(s->m_from_hash_cache->refcount > 0);
			if ((--s->m_from_hash_cache->refcount) == 0)
				s->m_from_hash_cache->age = 0;
		}

		delete s;
	}

	m_surfaces.clear();

	for (FastList<Source*>& item : m_map)
	{
		item.clear();
	}
	m_page_used.fill(0);
}

void GSTextureCache::SourceMap::RemoveAt(Source* s)
{
	m_surfaces.erase(s);

	GL_CACHE("TC: Remove Src Texture: 0x%x TBW %u PSM %s",
		s->m_TEX0.TBP0, s->m_TEX0.TBW, GSUtil::GetPSMName(s->m_TEX0.PSM));

	s->m_pages.loopPages([this, s](u32 page) {
		m_map[page].EraseIndex(s->m_erase_it[page]);
		if (m_map[page].empty())
			m_page_used[page >> 6] &= ~(u64(1) << (page & 63));
		m_page_version[page]++;
	});

	if (s->m_from_hash_cache)
	{
		pxAssert(s->m_from_hash_cache->refcount > 0);
		if ((--s->m_from_hash_cache->refcount) == 0)
			s->m_from_hash_cache->age = 0;
	}

	delete s;
}

void GSTextureCache::SourceMap::ClearBlocks(Source* s, u32 page)
{
	u32* RESTRICT valid = s->m_valid.get();

	if (valid && !s->CanPreload())
	{
		// Invalidate data of input texture
		if (s->m_repeating)
		{
			// Note: very hot path on snowbling engine game
			for (const GSVector2i& k : s->m_p2t[page])
			{
				valid[k.x] &= k.y;
			}
		}
		else
		{
			valid[page] = 0;
		}
	}

	s->m_complete_layers = 0;
	s->m_blocks_dropped++;
}

void GSTextureCache::AttachPaletteToSource(Source* s, u16 pal, bool need_gs_texture, bool update_alpha_minmax)
{
	s->m_palette_obj = m_palette_map.LookupPalette(pal, need_gs_texture);
	s->m_palette = need_gs_texture ? s->m_palette_obj->GetPaletteGSTexture() : nullptr;
	if (update_alpha_minmax)
	{
		s->m_alpha_minmax = s->m_palette_obj->GetAlphaMinMax();
		s->m_valid_alpha_minmax = true;

		// Pretty unlikely, but if we know the RT's alpha, we can reduce the range of the palette to only the alpha's RT range.
		if (s->m_TEX0.PSM == PSMT8H && s->m_from_target && s->m_from_target->HasValidAlpha())
		{
			s->m_alpha_minmax = s->m_palette_obj->GetAlphaMinMax(static_cast<u8>(s->m_from_target->m_alpha_min), static_cast<u8>(s->m_from_target->m_alpha_max));
		}
	}
}

void GSTextureCache::AttachPaletteToSource(Source* s, GSTexture* gpu_clut)
{
	s->m_palette_obj = nullptr;
	s->m_palette = gpu_clut;

	// Unknown.
	s->m_valid_alpha_minmax = false;
	s->m_alpha_minmax.first = 0;
	s->m_alpha_minmax.second = 255;
}

GSTextureCache::SurfaceOffset GSTextureCache::ComputeSurfaceOffset(const GSOffset& off, const GSVector4i& r, const Target* t)
{
	// Computes offset from Target to offset+rectangle in Target coords.
	if (!t)
		return {false};
	const SurfaceOffset so = ComputeSurfaceOffset(off.bp(), off.bw(), off.psm(), r, t);
	return so;
}

GSTextureCache::SurfaceOffset GSTextureCache::ComputeSurfaceOffset(const uint32_t bp, const uint32_t bw, const uint32_t psm, const GSVector4i& r, const Target* t)
{
	// Computes offset from Target to bp+bw+psm+r in Target coords.
	if (!t)
		return {false};
	SurfaceOffsetKey sok;
	sok.elems[0].bp = bp;
	sok.elems[0].bw = bw;
	sok.elems[0].psm = psm;
	sok.elems[0].rect = r;
	sok.elems[1].bp = t->m_TEX0.TBP0;
	sok.elems[1].bw = t->m_TEX0.TBW;
	sok.elems[1].psm = t->m_TEX0.PSM;
	sok.elems[1].rect = t->m_valid;
	const SurfaceOffset so = ComputeSurfaceOffset(sok);
	// Check if any dirty rect in the target overlaps with the offset.
	if (so.is_valid && !t->m_dirty.empty())
	{
		const SurfaceOffsetKeyElem& t_sok = sok.elems[1];
		const GSLocalMemory::psm_t& t_psm_s = GSLocalMemory::m_psm[t_sok.psm];
		const u32 so_bp = t_psm_s.info.bn(so.b2a_offset.x, so.b2a_offset.y, t_sok.bp, t_sok.bw);
		const u32 so_bp_end = t_psm_s.info.bn(so.b2a_offset.z - 1, so.b2a_offset.w - 1, t_sok.bp, t_sok.bw);
		for (const auto& dr : t->m_dirty)
		{
			const GSLocalMemory::psm_t& dr_psm_s = GSLocalMemory::m_psm[dr.psm];
			const u32 dr_bp = dr_psm_s.info.bn(dr.r.x, dr.r.y, t_sok.bp, dr.bw);
			const u32 dr_bp_end = dr_psm_s.info.bn(dr.r.z - 1, dr.r.w - 1, t_sok.bp, dr.bw);
			const bool overlap = GSTextureCache::CheckOverlap(dr_bp, dr_bp_end, so_bp, so_bp_end);
			if (overlap)
			{
				// Dirty rectangle in target overlaps with the found offset.
				return {false};
			}
		}
	}
	return so;
}

GSTextureCache::SurfaceOffset GSTextureCache::ComputeSurfaceOffset(const SurfaceOffsetKey& sok)
{
	const SurfaceOffsetKeyElem& a_el = sok.elems[0];
	const SurfaceOffsetKeyElem& b_el = sok.elems[1];
	const GSLocalMemory::psm_t& a_psm_s = GSLocalMemory::m_psm[a_el.psm];
	const GSLocalMemory::psm_t& b_psm_s = GSLocalMemory::m_psm[b_el.psm];
	const GSVector4i a_rect = a_el.rect.ralign<Align_Outside>(a_psm_s.bs);
	const GSVector4i b_rect = b_el.rect.ralign<Align_Outside>(b_psm_s.bs);
	if (a_rect.width() <= 0 || a_rect.height() <= 0 || a_rect.x < 0 || a_rect.y < 0)
		return {false}; // Invalid A rectangle.
	if (b_rect.width() <= 0 || b_rect.height() <= 0 || b_rect.x < 0 || b_rect.y < 0)
		return {false}; // Invalid B rectangle.
	const u32 a_bp_end = a_psm_s.info.bn(a_rect.z - 1, a_rect.w - 1, a_el.bp, a_el.bw);
	const u32 b_bp_end = b_psm_s.info.bn(b_rect.z - 1, b_rect.w - 1, b_el.bp, b_el.bw);
	const bool overlap = GSTextureCache::CheckOverlap(a_el.bp, a_bp_end, b_el.bp, b_bp_end);
	if (!overlap)
		return {false}; // A and B do not overlap.

	// Key parameter is valid.
	const auto it = m_surface_offset_cache.find(sok);
	if (it != m_surface_offset_cache.end())
		return it->second; // Cache HIT.

	// Cache MISS.
	// Search for a valid <x,y> offset from B to A in B coordinates.
	SurfaceOffset so;
	so.is_valid = false;
	const int dx = b_psm_s.bs.x;
	const int dy = b_psm_s.bs.y;
	GSVector4i b2a_offset = GSVector4i::zero();
	if (a_el.bp >= b_el.bp)
	{
		// A starts after B, search <x,y> offset from B to A in B coords.
		const u32 b_bw = b_psm_s.trbpp > 8 ? std::max(1U, b_el.bw) : std::max(1U, b_el.bw / 2);
		const int y_page_offset = std::max(b_rect.y, static_cast<int>((((a_el.bp >= b_el.bp) >> 5) / b_bw) * b_psm_s.pgs.y));
		for (b2a_offset.y = y_page_offset; b2a_offset.y < b_rect.w; b2a_offset.y += dy)
		{
			for (b2a_offset.x = b_rect.x; b2a_offset.x < b_rect.z; b2a_offset.x += dx)
			{
				const u32 a_candidate_bp = b_psm_s.info.bn(b2a_offset.x, b2a_offset.y, b_el.bp, b_el.bw);
				if (a_el.bp == a_candidate_bp)
				{
					so.is_valid = true; // Sweep search HIT: <x,y> offset found.
					break;
				}
			}
			if (so.is_valid)
				break;
		}
	}
	else
	{
		// B starts after A, suppose <x,y> offset is <x,y> of the B validity rectangle.
		so.is_valid = true;
		b2a_offset.x = b_rect.x;
		b2a_offset.y = b_rect.y;
	}

	pxAssert(!so.is_valid || b2a_offset.x >= b_rect.x);
	pxAssert(!so.is_valid || b2a_offset.x < b_rect.z);
	pxAssert(!so.is_valid || b2a_offset.y >= b_rect.y);
	pxAssert(!so.is_valid || b2a_offset.y < b_rect.w);

	if (so.is_valid)
	{
		// Search for a valid <z,w> offset from B to the end of A in B coordinates.
		if (a_bp_end >= b_bp_end)
		{
			// A ends after B, suppose <z,w> offset is <z,w> of the B validity rectangle.
			b2a_offset.z = b_rect.z;
			b2a_offset.w = b_rect.w;
		}
		else
		{
			// B ends after A, sweep search <z,w> offset in B coordinates.
			so.is_valid = false;
			for (b2a_offset.w = b2a_offset.y; b2a_offset.w <= b_rect.w; b2a_offset.w += dy)
			{
				for (b2a_offset.z = b2a_offset.x; b2a_offset.z <= b_rect.z; b2a_offset.z += dx)
				{
					const u32 a_candidate_bp_end = b_psm_s.info.bn(b2a_offset.z - 1, b2a_offset.w - 1, b_el.bp, b_el.bw);
					if (a_bp_end == a_candidate_bp_end)
					{
						// Align b2a_offset outside.
						if (b2a_offset.z == b2a_offset.x)
							++b2a_offset.z;
						if (b2a_offset.w == b2a_offset.y)
							++b2a_offset.w;
						b2a_offset = b2a_offset.ralign<Align_Outside>(b_psm_s.bs);
						so.is_valid = true; // Sweep search HIT: <z,w> offset found.
						break;
					}
				}
				if (so.is_valid)
					break;
			}
			if (!so.is_valid)
			{
				// Sweep search <z,w> MISS.
				GL_CACHE("TC: ComputeSurfaceOffset - Could not find <z,w> offset.");
				b2a_offset.z = b_rect.z;
				b2a_offset.w = b_rect.w;
			}
		}
	}

	pxAssert(!so.is_valid || b2a_offset.z > b2a_offset.x);
	pxAssert(!so.is_valid || b2a_offset.z <= b_rect.z);
	pxAssert(!so.is_valid || b2a_offset.w > b_rect.y);
	pxAssert(!so.is_valid || b2a_offset.w <= b_rect.w);

	so.b2a_offset = b2a_offset;

	const GSVector4i& r1 = so.b2a_offset;
	const GSVector4i& r2 = b_rect;
	[[maybe_unused]] const GSVector4i ri = r1.rintersect(r2);
	pxAssert(!so.is_valid || (r1.eq(ri) && r1.x >= 0 && r1.y >= 0 && r1.z > 0 && r1.w > 0));

	// Clear cache if size too big.
	if (m_surface_offset_cache.size() + 1 > S_SURFACE_OFFSET_CACHE_MAX_SIZE)
	{
		GL_PERF("TC: ComputeSurfaceOffset - Size of cache %d too big, clearing it.", m_surface_offset_cache.size());
		m_surface_offset_cache.clear();
	}
	m_surface_offset_cache.emplace(std::make_pair(sok, so));
	if (so.is_valid)
	{
		GL_CACHE("TC: ComputeSurfaceOffset - Cached HIT element (size %d), [B] BW %d, PSM %s, BP 0x%x (END 0x%x) + OFF <%d,%d => %d,%d> ---> [A] BP 0x%x (END: 0x%x).",
			m_surface_offset_cache.size(), b_el.bw, GSUtil::GetPSMName(b_el.psm), b_el.bp, b_bp_end,
			so.b2a_offset.x, so.b2a_offset.y, so.b2a_offset.z, so.b2a_offset.w,
			a_el.bp, a_bp_end);
	}
	else
	{
		GL_CACHE("TC: ComputeSurfaceOffset - Cached MISS element (size %d), [B] BW %d, PSM %s, BP 0x%x (END 0x%x) -/-> [A] BP 0x%x (END: 0x%x).",
			m_surface_offset_cache.size(), b_el.bw, GSUtil::GetPSMName(b_el.psm), b_el.bp, b_bp_end,
			a_el.bp, a_bp_end);
	}
	return so;
}

void GSTextureCache::InvalidateTemporarySource()
{
	if (!m_temporary_source)
		return;

	delete m_temporary_source;
	m_temporary_source = nullptr;
}

GSTextureCache::TempZAddress GSTextureCache::GetTemporaryZInfo()
{
	return m_temporary_z_info;
}

void GSTextureCache::SetTemporaryZInfo(u32 address, u32 offset, u32 rt_offset)
{
	m_temporary_z_info.ZBP = address;
	m_temporary_z_info.offset = offset;
	m_temporary_z_info.rt_offset = rt_offset;
	m_temporary_z_info.rect_since = GSVector4i::zero();
}
void GSTextureCache::SetTemporaryZInfo(TempZAddress address_info)
{
	m_temporary_z_info = address_info;
}

void GSTextureCache::SetTemporaryZ(GSTexture* temp_z)
{
	m_temporary_z = temp_z;
}

GSTexture* GSTextureCache::GetTemporaryZ()
{
	if (!m_temporary_z)
		return nullptr;

	return m_temporary_z;
}


void GSTextureCache::InvalidateTemporaryZ()
{
	if (!m_temporary_z)
		return;
	BumpTargetGeneration();

	g_gs_device->Recycle(m_temporary_z);
	m_temporary_z = nullptr;
}

void GSTextureCache::InjectHashCacheTexture(const HashCacheKey& key, GSTexture* tex, const std::pair<u8, u8>& alpha_minmax, bool generated)
{
	// When we insert we update memory usage. Old texture gets removed below.
	m_hash_cache_replacement_memory_usage += tex->GetMemUsage();

	auto it = m_hash_cache.find(key);
	if (it == m_hash_cache.end())
	{
		// We must've got evicted before we finished loading. No matter, add it in there anyway;
		// if it's not used again, it'll get tossed out later. No source holds it, so it starts
		// unreferenced: AgeHashCache never ages an entry with a reference.
		const HashCacheEntry entry{tex, 0u, 0u, alpha_minmax, true, true, generated};
		m_hash_cache.emplace(key, entry);
		return;
	}

	// Reset age so we don't get thrown out too early.
	it->second.age = 0;
	it->second.alpha_minmax = alpha_minmax;
	it->second.valid_alpha_minmax = true;

	// Update memory usage, swap the textures, and recycle the old one for reuse.
	if (!it->second.is_replacement)
		m_hash_cache_memory_usage -= it->second.texture->GetMemUsage();
	else
		m_hash_cache_replacement_memory_usage -= it->second.texture->GetMemUsage();

	it->second.is_replacement = true;
	it->second.generated = generated;
	m_src.SwapTexture(it->second.texture, tex);
	g_gs_device->Recycle(it->second.texture);
	it->second.texture = tex;
}

// GSTextureCache::Palette

GSTextureCache::Palette::Palette(const u32* clut, u16 pal, bool need_gs_texture)
	: m_tex_palette(nullptr)
	, m_pal(pal)
{
	const u16 palette_size = pal * sizeof(u32);
	m_clut = (u32*)_aligned_malloc(palette_size, 64);
	memcpy(m_clut, clut, palette_size);
	if (need_gs_texture)
	{
		InitializeTexture();
	}

	m_alpha_minmax = GSGetRGBA8AlphaMinMax(m_clut, pal, 1, 0);
}

GSTextureCache::Palette::~Palette()
{
	if (m_tex_palette)
	{
		g_texture_cache->m_source_memory_usage -= m_tex_palette->GetMemUsage();
		g_gs_device->Recycle(m_tex_palette);
	}

	_aligned_free(m_clut);
}

std::pair<u8, u8> GSTextureCache::Palette::GetAlphaMinMax(u8 min_index, u8 max_index) const
{
	pxAssert(min_index <= max_index);
	return GSGetRGBA8AlphaMinMax(m_clut + min_index, max_index - min_index + 1, 1, 0);
}

GSTexture* GSTextureCache::Palette::GetPaletteGSTexture()
{
	return m_tex_palette;
}

GSTextureCache::PaletteKey GSTextureCache::Palette::GetPaletteKey()
{
	return {m_clut, m_pal};
}

void GSTextureCache::Palette::InitializeTexture()
{
	if (!m_tex_palette)
	{
		// A palette texture is always created with dimensions 256x1 (also in the case that m_pal is 16, thus a 16x1 texture
		// would be enough to store the CLUT data) because the coordinates that the shader uses for
		// sampling such texture are always normalized by 255.
		// This is because indexes are stored as normalized values of an RGBA texture (e.g. index 15 will be read as (15/255),
		// and therefore will read texel 15/255 * texture size).
		m_tex_palette = g_gs_device->CreateTexture(m_pal, 1, 1, GSTexture::Format::Color);
		if (!m_tex_palette) [[unlikely]]
		{
			Console.Error("Failed to allocate %ux1 texture for palette", m_pal);
			return;
		}

		m_tex_palette->Update(GSVector4i(0, 0, m_pal, 1), m_clut, m_pal * sizeof(m_clut[0]));

		g_texture_cache->m_source_memory_usage += m_tex_palette->GetMemUsage();
	}
}

// GSTextureCache::PaletteKeyHash

u64 GSTextureCache::PaletteKeyHash::operator()(const PaletteKey& key) const
{
	pxAssert(key.pal == 16 || key.pal == 256);
	return key.pal == 16 ?
	           GSXXH3_64bits(key.clut, sizeof(key.clut[0]) * 16) :
	           GSXXH3_64bits(key.clut, sizeof(key.clut[0]) * 256);
};

// GSTextureCache::PaletteKeyEqual

bool GSTextureCache::PaletteKeyEqual::operator()(const PaletteKey& lhs, const PaletteKey& rhs) const
{
	if (lhs.pal != rhs.pal)
	{
		return false;
	}

	return GSVector4i::compare64(lhs.clut, rhs.clut, lhs.pal * sizeof(lhs.clut[0]));
};

// GSTextureCache::PaletteMap

GSTextureCache::PaletteMap::PaletteMap()
{
	for (auto& map : m_maps)
	{
		map.reserve(MAX_CACHED_PALETES);
	}
}

std::shared_ptr<GSTextureCache::Palette> GSTextureCache::PaletteMap::LookupPalette(u16 pal, bool need_gs_texture)
{
	const GSClut& clut = g_gs_renderer->m_mem.m_clut;
	if (m_memo && m_memo_pal == pal && m_memo_serial == clut.GetReadSerial())
	{
		if (need_gs_texture && !m_memo->GetPaletteGSTexture())
			m_memo->InitializeTexture();
		return m_memo;
	}
	std::shared_ptr<Palette> palette = LookupPalette(clut, pal, need_gs_texture);
	m_memo = palette;
	m_memo_pal = pal;
	m_memo_serial = clut.GetReadSerial();
	return palette;
}

std::shared_ptr<GSTextureCache::Palette> GSTextureCache::PaletteMap::LookupPalette(const u32* clut, u16 pal, bool need_gs_texture)
{
	pxAssert(pal == 16 || pal == 256);

	// Choose which hash map search into:
	//    pal == 16  : index 0
	//    pal == 256 : index 1
	auto& map = m_maps[pal == 16 ? 0 : 1];

	// Create PaletteKey for searching into map (clut is actually not copied, so do not store this key into the map)
	const PaletteKey palette_key = {clut, pal};

	const auto& it1 = map.find(palette_key);

	if (it1 != map.end())
	{
		// Clut content match, HIT
		if (need_gs_texture && !it1->second->GetPaletteGSTexture())
		{
			// Generate GSTexture and upload clut content if needed and not done yet
			it1->second->InitializeTexture();
		}
		return it1->second;
	}

	// No palette with matching clut content, MISS

	if (map.size() > MAX_CACHED_PALETES)
	{
		// If the map is too big, try to clean it by disposing and removing unused palettes, before adding the new one
		GL_INS("TC: WARNING, %u-bit PaletteMap (Size %u): Max size %u exceeded, clearing unused palettes.", pal * sizeof(u32), map.size(), MAX_CACHED_PALETES);

		const u32 current_size = map.size();

		for (auto it = map.begin(); it != map.end();)
		{
			// If the palette is unused, there is only one shared pointers holding a reference to the unused Palette object,
			// and this shared pointer is the one stored in the map itself
			if (it->second.use_count() <= 1)
			{
				// Palette is unused
				it = map.erase(it); // Erase element from map
				// The palette object should now be gone as the shared pointer to the object in the map is deleted
			}
			else
			{
				++it;
			}
		}

		const u32 cleared_palette_count = current_size - static_cast<u32>(map.size());

		if (cleared_palette_count == 0)
		{
			GL_INS("TC: ERROR, %u-bit PaletteMap (Size %u): Max size %u exceeded, could not clear any palette, negative performance impact.", pal * sizeof(u32), map.size(), MAX_CACHED_PALETES);
		}
		else
		{
			map.reserve(MAX_CACHED_PALETES); // Ensure map capacity is not modified by the clearing
			GL_INS("TC: INFO, %u-bit PaletteMap (Size %u): Cleared %u palettes.", pal * sizeof(u32), map.size(), cleared_palette_count);
		}
	}

	std::shared_ptr<Palette> palette = std::make_shared<Palette>(clut, pal, need_gs_texture);

	map.emplace(palette->GetPaletteKey(), palette);

	GL_CACHE("TC: , %u-bit PaletteMap (Size %u): Added new palette.", pal * sizeof(u32), map.size());

	return palette;
}

void GSTextureCache::PaletteMap::Clear()
{
	m_memo.reset();
	for (auto& map : m_maps)
	{
		map.clear(); // Clear all the nodes of the map, deleting Palette objects managed by shared pointers as they should be unused elsewhere
		map.reserve(MAX_CACHED_PALETES); // Ensure map capacity is not modified by the clearing
	}
}

std::size_t GSTextureCache::SurfaceOffsetKeyHash::operator()(const GSTextureCache::SurfaceOffsetKey& key) const
{
	std::hash<u32> hash_fn_u32;
	std::hash<int> hash_fn_int;
	std::hash<size_t> hash_fn_szt;
	size_t hash = 0x9e3779b9;
	for (const SurfaceOffsetKeyElem& elem : key.elems)
	{
		hash = hash ^ hash_fn_u32(elem.bp) << 1;
		hash = hash ^ hash_fn_u32(elem.bw) << 1;
		hash = hash ^ hash_fn_u32(elem.psm) << 1;
		hash = hash ^ hash_fn_int(elem.rect.x) << 1;
		hash = hash ^ hash_fn_int(elem.rect.y) << 1;
		hash = hash ^ hash_fn_int(elem.rect.z) << 1;
		hash = hash ^ hash_fn_int(elem.rect.w) << 1;
	}
	return hash_fn_szt(hash);
}

bool GSTextureCache::SurfaceOffsetKeyEqual::operator()(const GSTextureCache::SurfaceOffsetKey& lhs, const GSTextureCache::SurfaceOffsetKey& rhs) const
{
	for (size_t i = 0; i < lhs.elems.size(); ++i)
	{
		const SurfaceOffsetKeyElem& lhs_elem = lhs.elems[i];
		const SurfaceOffsetKeyElem& rhs_elem = rhs.elems[i];
		if (lhs_elem.bp != rhs_elem.bp || lhs_elem.bw != rhs_elem.bw || lhs_elem.psm != rhs_elem.psm || !lhs_elem.rect.eq(rhs_elem.rect))
			return false;
	}
	return true;
}

bool GSTextureCache::SourceRegion::IsFixedTEX0(GIFRegTEX0 TEX0) const
{
	return IsFixedTEX0(1 << TEX0.TW, 1 << TEX0.TH);
}

bool GSTextureCache::SourceRegion::IsFixedTEX0(int tw, int th) const
{
	return IsFixedTEX0W(tw) || IsFixedTEX0H(th);
}

bool GSTextureCache::SourceRegion::IsFixedTEX0W(int tw) const
{
	return (GetMaxX() > tw);
}

bool GSTextureCache::SourceRegion::IsFixedTEX0H(int th) const
{
	return (GetMaxY() > th);
}

GSVector2i GSTextureCache::SourceRegion::GetSize(int tw, int th) const
{
	return GSVector2i(HasX() ? GetWidth() : tw, HasY() ? GetHeight() : th);
}

GSVector4i GSTextureCache::SourceRegion::GetRect(int tw, int th) const
{
	return GSVector4i(HasX() ? GetMinX() : 0, HasY() ? GetMinY() : 0, HasX() ? GetMaxX() : tw, HasY() ? GetMaxY() : th);
}

GSVector4i GSTextureCache::SourceRegion::GetOffset(int tw, int th) const
{
	const int xoffs = (GetMaxX() > tw) ? GetMinX() : 0;
	const int yoffs = (GetMaxY() > th) ? GetMinY() : 0;
	return GSVector4i(xoffs, yoffs, xoffs, yoffs);
}

GSTextureCache::SourceRegion GSTextureCache::SourceRegion::AdjustForMipmap(u32 level) const
{
	// Texture levels must be at least one pixel wide/high.
	SourceRegion ret = {};
	if (HasX())
	{
		const s32 new_minx = GetMinX() >> level;
		const s32 new_maxx = new_minx + std::max(GetWidth() >> level, 1);
		ret.SetX(new_minx, new_maxx);
	}
	if (HasY())
	{
		const s32 new_miny = GetMinY() >> level;
		const s32 new_maxy = new_miny + std::max(GetHeight() >> level, 1);
		ret.SetY(new_miny, new_maxy);
	}
	return ret;
}

void GSTextureCache::SourceRegion::AdjustTEX0(GIFRegTEX0* TEX0) const
{
	const GSOffset offset(GSLocalMemory::m_psm[TEX0->PSM].info, TEX0->TBP0, TEX0->TBW, TEX0->PSM);
	TEX0->TBP0 += offset.bn(GetMinX(), GetMinY());
}

GSTextureCache::SourceRegion GSTextureCache::SourceRegion::Create(GIFRegTEX0 TEX0, GIFRegCLAMP CLAMP)
{
	SourceRegion region = {};

	if (CLAMP.WMS == CLAMP_REGION_CLAMP && CLAMP.MAXU >= CLAMP.MINU)
	{
		// Another Lupin case here, it uses region clamp with UV (not ST), puts a clamp region further
		// into the texture, but a smaller TW/TH. Catch this by looking for a clamp range above TW.
		const u32 rw = CLAMP.MAXU - CLAMP.MINU + 1;
		if (rw < (1u << TEX0.TW) || CLAMP.MAXU >= (1u << TEX0.TW))
		{
			region.SetX(CLAMP.MINU, CLAMP.MAXU + 1);
			GL_CACHE("TC: Region clamp optimization: %d width -> %d", 1 << TEX0.TW, region.GetWidth());
		}
	}
	else if (CLAMP.WMS == CLAMP_REGION_REPEAT && CLAMP.MINU != 0)
	{
		// Lupin the 3rd is really evil, it sets TW/TH to the texture size, but then uses region repeat
		// to offset the actual texture data to elsewhere. So, we'll just force any cases like this down
		// the region texture path.
		const u32 rw = ((CLAMP.MINU | CLAMP.MAXU) - CLAMP.MAXU) + 1;
		if (rw < (1u << TEX0.TW) || (CLAMP.MAXU != 0 && (rw <= (1u << TEX0.TW))))
		{
			region.SetX(CLAMP.MAXU, (CLAMP.MINU | CLAMP.MAXU) + 1);
			GL_CACHE("TC: Region repeat optimization: %d width -> %d", 1 << TEX0.TW, region.GetWidth());
		}
	}

	if (CLAMP.WMT == CLAMP_REGION_CLAMP && CLAMP.MAXV >= CLAMP.MINV)
	{
		const u32 rh = CLAMP.MAXV - CLAMP.MINV + 1;
		if (rh < (1u << TEX0.TH) || CLAMP.MAXV >= (1u << TEX0.TH))
		{
			region.SetY(CLAMP.MINV, CLAMP.MAXV + 1);
			GL_CACHE("TC: Region clamp optimization: %d height -> %d", 1 << TEX0.TW, region.GetHeight());
		}
	}
	else if (CLAMP.WMT == CLAMP_REGION_REPEAT && CLAMP.MINV != 0)
	{
		const u32 rh = ((CLAMP.MINV | CLAMP.MAXV) - CLAMP.MAXV) + 1;
		if (rh < (1u << TEX0.TH) || (CLAMP.MAXV != 0 && (rh <= (1u << TEX0.TH))))
		{
			region.SetY(CLAMP.MAXV, (CLAMP.MINV | CLAMP.MAXV) + 1);
			GL_CACHE("TC: Region repeat optimization: %d height -> %d", 1 << TEX0.TW, region.GetHeight());
		}
	}

	return region;
}

using BlockHashState = GSXXH3BlockState;

__fi static void BlockHashReset(BlockHashState& st)
{
	GSXXH3_block_reset(st);
}

__fi static void BlockHashAccumulate(BlockHashState& st, const u8* bp)
{
	static_assert(GS_BLOCK_SIZE == 256, "GSXXH3_64bits_block hashes exactly 256 bytes");
	GSXXH3_64bits_block(&st, bp);
}

__fi static void BlockHashAccumulate(BlockHashState& st, const u8* bp, u32 size)
{
	GSXXH3_64bits_update(&st, bp, size);
}

__fi static GSTextureCache::HashType FinishBlockHash(BlockHashState& st)
{
	return GSXXH3_64bits_digest(&st);
}

namespace
{
	struct HashLevelGeometry
	{
		int tw, th;
		GSVector4i rect; ///< The texels, relative to the base pointer.
		GSVector4i block_rect; ///< The same texels widened to whole blocks.
	};
} // namespace

static HashLevelGeometry GetHashLevelGeometry(const GIFRegTEX0& TEX0, GSTextureCache::SourceRegion region)
{
	const GSLocalMemory::psm_t& psm = GSLocalMemory::m_psm[TEX0.PSM];
	const int tw = region.HasX() ? region.GetWidth() : (1 << TEX0.TW);
	const int th = region.HasY() ? region.GetHeight() : (1 << TEX0.TH);

	// From GSLocalMemory foreachBlock(), used for reading textures.
	// We want to hash the exact same blocks here.
	const GSVector4i rect(region.GetRect(tw, th));
	return {tw, th, rect, rect.ralign<Align_Outside>(psm.bs)};
}

// True if the level needs expanding to texels before it can be hashed: smaller than a block, a format that
// shares its words with other data, or a window that starts away from the origin. HashLevelIsRaw() picks
// out the ones that are hashed from raw blocks instead.
static bool HashLevelIsExpanded(const GSLocalMemory::psm_t& psm, const HashLevelGeometry& geometry, const GSTextureCache::SourceRegion& region)
{
	return geometry.tw < psm.bs.x || geometry.th < psm.bs.y || psm.fmsk != 0xFFFFFFFFu || region.GetMaxX() > 0 || region.GetMinY() > 0;
}

// True if the level is keyed by the identities of its blocks (see HashTextureLevel): a window of any format of
// at least a block each way, in a lookup that is not dumped, replaced or upscaled (raw_blocks). Such a key lives
// inside one run and names nothing.
static bool HashLevelIsRaw(const GSLocalMemory::psm_t& psm, const HashLevelGeometry& geometry, bool raw_blocks)
{
	return raw_blocks && geometry.tw >= psm.bs.x && geometry.th >= psm.bs.y;
}

// The bits of each 32-bit word of local memory that the format's texels are made of. psm.fmsk is a mask of the
// 32-bit colour for the 16-bit formats (0x80F8F8F8), not of memory: every bit of a 16-bit word is texel data.
static u32 HashMemoryMask(const GSLocalMemory::psm_t& psm)
{
	return psm.bpp == 32 ? psm.fmsk : 0xFFFFFFFFu;
}

// Hashes the texture level into hash_st, and returns where its window starts inside its first block as
// x | y << 8, or 0 if the level is not hashed from raw blocks.
static u32 HashTextureLevel(const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA, GSTextureCache::SourceRegion region, BlockHashState& hash_st, u8* temp, bool raw_blocks, GSTextureCache::BlockHashCache* block_hashes = nullptr)
{
	const GSLocalMemory::psm_t& psm = GSLocalMemory::m_psm[TEX0.PSM];
	const HashLevelGeometry geometry = GetHashLevelGeometry(TEX0, region);
	const int tw = geometry.tw;
	const int th = geometry.th;
	const GSVector4i& rect = geometry.rect;
	const GSVector4i& block_rect = geometry.block_rect;
	GSLocalMemory& mem = g_gs_renderer->m_mem;
	const GSOffset off = mem.GetOffset(TEX0.TBP0, TEX0.TBW, TEX0.PSM);

	// A window of at least one block each way, in a lookup that names nothing (raw_blocks), is keyed by the
	// identities of its blocks (GSBlockId), in unswizzle order, with no unswizzle. Its texels depend only on
	// those blocks' bytes (the format's bits of them), the format, TEXA, the window size and where it starts
	// inside its first block, so equal identities and equal offsets (returned below) mean equal texels, up to
	// the identity's odds of a collision. Blocks go in whole, so bytes outside the window can only turn a hit
	// into a miss, never the reverse.
	const bool raw = HashLevelIsRaw(psm, geometry, raw_blocks);

	// With the block hash cache, the identity of a full-mask block is kept until its bytes are marked
	// written, so blocks not written since the last lookup are not read. The key is the same with the cache
	// and without it: an identity depends only on the block's bytes.
	const int right = block_rect.right >> off.blockShiftX();
	const int bottom = block_rect.bottom >> off.blockShiftY();
	if (raw &&
		static_cast<u64>((block_rect.width() >> off.blockShiftX())) * static_cast<u64>((block_rect.height() >> off.blockShiftY())) <= BLOCK_HASH_GATHER_MAX)
	{
		const u32 fmsk = HashMemoryMask(psm);
		GSOffset::BNHelper bn = off.bnMulti(block_rect.left, block_rect.top);
		u64* out = s_block_hash_gather;
		u64 rehashed = 0;

		// First the walk: every block's slot in the gather, its cached identity where it has one, and the blocks
		// whose identity must be taken now. Then those identities, in one call.
		u32 pending = 0;
		if (fmsk == 0xFFFFFFFFu && block_hashes)
		{
			// A window wider than its buffer reads some blocks twice, so the gather is filled from the cache only
			// after every pending identity is in it: a second visit of a block finds its bit already cleared.
			u64* const hashes = block_hashes->hash.get();
			u32* const blocks = s_block_hash_pending_slot;
			u32 visited = 0;
			for (; bn.blkY() < bottom; bn.nextBlockY())
			{
				for (; bn.blkX() < right; bn.nextBlockX())
				{
					const u32 block = bn.value();
					blocks[visited++] = block;
					if (mem.TestAndClearHashDirty(block))
					{
						s_block_hash_pending_ptr[pending] = mem.BlockPtr(block);
						s_block_hash_pending_block[pending] = block;
						pending++;
					}
				}
			}
			GSBlockId::HashMany(s_block_hash_pending_ptr, s_block_hash_pending_id, pending, fmsk);
			for (u32 i = 0; i < pending; i++)
				hashes[s_block_hash_pending_block[i]] = s_block_hash_pending_id[i];
			for (u32 i = 0; i < visited; i++)
				*out++ = hashes[blocks[i]];
		}
		else
		{
			// No cache, or a format whose words it shares with other data (the H and 24-bit ones): their other
			// bits change without the format's own changing, so a cached identity would be dirtied by writes that
			// are not the format's. Every block's identity (of the format's bits only) is taken afresh.
			for (; bn.blkY() < bottom; bn.nextBlockY())
			{
				for (; bn.blkX() < right; bn.nextBlockX())
				{
					s_block_hash_pending_ptr[pending++] = mem.BlockPtr(bn.value());
					out++;
				}
			}
			GSBlockId::HashMany(s_block_hash_pending_ptr, s_block_hash_gather, pending, fmsk);
		}
		rehashed = pending;

		// The level goes into the key as one value made from its identities in order.
		const u64 count = static_cast<u64>(out - s_block_hash_gather);
		const u64 level_id = GSBlockId::Combine(s_block_hash_gather, static_cast<u32>(count));
		BlockHashAccumulate(hash_st, reinterpret_cast<const u8*>(&level_id), sizeof(level_id));

		if (block_hashes)
		{
			s_block_hash_levels_cached++;
			s_block_hash_stats.levels++;
			s_block_hash_stats.blocks += count;
			s_block_hash_stats.rehashed += rehashed;
		}

		if (GSTextureCache::IsBlockHashVerify() && block_hashes) [[unlikely]]
		{
			// Each block of the full-mask formats, hashed afresh, against the hash the key was made from. A
			// difference is a store into local memory that nothing marked. The cached hash is put right
			// after, so a missed store is counted once and not once per lookup.
			GSTextureCache::BlockHashVerifyReport& report = s_block_hash_verify_report;
			report.levels++;
			if (fmsk == 0xFFFFFFFFu)
			{
				u64* const hashes = block_hashes->hash.get();
				GSOffset::BNHelper check = off.bnMulti(block_rect.left, block_rect.top);
				const u64* used = s_block_hash_gather;
				for (; check.blkY() < bottom; check.nextBlockY())
				{
					for (; check.blkX() < right; check.nextBlockX(), used++)
					{
						const u32 block = check.value();
						const u64 fresh = HashOneBlock(mem.BlockPtr(block));
						report.blocks++;
						if (fresh != *used)
						{
							if (++report.stale_blocks <= BLOCK_HASH_VERIFY_PRINT_LIMIT)
							{
								Console.Error("TC: block hash cache STALE: block %u of tbp0 0x%x psm %u has bytes that changed with no mark (frame %u)",
									block, static_cast<u32>(TEX0.TBP0), static_cast<u32>(TEX0.PSM), static_cast<u32>(g_perfmon.GetFrame()));
							}
							hashes[block] = fresh;
						}
					}
				}
			}
		}

		return static_cast<u32>(rect.left - block_rect.left) | (static_cast<u32>(rect.top - block_rect.top) << 8);
	}

	// For textures which are smaller than the block size, we expand and then hash.
	// This is because otherwise we get the padding bytes, which can be random junk.
	// We also expand formats where the bits contributing to the texture do not cover
	// all the 32 bits, as otherwise we'll get differing hash values if game overlap
	// the texture data with other textures/framebuffers/etc (which is common).
	// Even though you might think this would be slower than just hashing for the hash
	// cache, it actually ends up faster (unswizzling is faster than hashing).
	if (!raw && HashLevelIsExpanded(psm, geometry, region))
	{
		// Expand texture indices. Align to 32 bytes for AVX2.
		const bool palette = (psm.pal > 0);
		const u32 pitch = VectorAlign(static_cast<u32>(block_rect.z) << (palette ? 0 : 2));
		const u32 row_size = static_cast<u32>(tw) << (palette ? 0 : 2);
		const GSLocalMemory::readTexture rtx = palette ? psm.rtxP : psm.rtx;

		// Use temp buffer for expanding, since we may not need to update.
		rtx(mem, off, block_rect, temp, pitch, TEXA);
		if (temp == s_unswizzle_buffer)
		{
			s_unswizzled_level = {true, palette, TEX0.TBP0, TEX0.TBW, TEX0.PSM, pitch, TEXA.U64, mem.WriteSeq(), &mem,
				block_rect};
		}

		// Hash the expanded texture.
		u8* ptr = temp + (pitch * static_cast<u32>(rect.top - block_rect.top)) +
		          static_cast<u32>(rect.left - block_rect.left);
		if (pitch == row_size)
		{
			BlockHashAccumulate(hash_st, ptr, pitch * static_cast<u32>(th));
		}
		else
		{
			for (int y = 0; y < th; y++, ptr += pitch)
				BlockHashAccumulate(hash_st, ptr, row_size);
		}
		return 0;
	}

	GSOffset::BNHelper bn = off.bnMulti(block_rect.left, block_rect.top);

	// Only a raw level too large for the gather comes here with a format whose words are not all its own (a texel
	// level of one is expanded above), so the mask is the memory mask.
	if (HashMemoryMask(psm) == 0xFFFFFFFFu)
	{
		for (; bn.blkY() < bottom; bn.nextBlockY())
		{
			for (; bn.blkX() < right; bn.nextBlockX())
			{
				BlockHashAccumulate(hash_st, mem.BlockPtr(bn.value()));
			}
		}
	}
	else
	{
		// The H formats keep their indices in some bits of 32-bit words and share the rest with other data,
		// often a frame buffer's colour. Hash only the format's bits. The update copies what it is given, so
		// the masked block does not have to outlive the call.
		const u32 fmsk = HashMemoryMask(psm);
		alignas(16) u32 masked[GS_BLOCK_SIZE / sizeof(u32)];
		for (; bn.blkY() < bottom; bn.nextBlockY())
		{
			for (; bn.blkX() < right; bn.nextBlockX())
			{
				const u32* block = reinterpret_cast<const u32*>(mem.BlockPtr(bn.value()));
				for (u32 i = 0; i < GS_BLOCK_SIZE / sizeof(u32); i++)
					masked[i] = block[i] & fmsk;
				BlockHashAccumulate(hash_st, reinterpret_cast<const u8*>(masked), GS_BLOCK_SIZE);
			}
		}
	}

	return raw ? static_cast<u32>(rect.left - block_rect.left) | (static_cast<u32>(rect.top - block_rect.top) << 8) : 0;
}

GSTextureCache::HashType GSTextureCache::HashTexture(const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA, SourceRegion region)
{
	BlockHashState hash_st;
	BlockHashReset(hash_st);
	HashTextureLevel(TEX0, TEXA, region, hash_st, s_unswizzle_buffer, false);
	return FinishBlockHash(hash_st);
}

void GSTextureCache::PreloadTexture(const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA, SourceRegion region, GSLocalMemory& mem,
	bool paltex, GSTexture* tex, u32 level, std::pair<u8, u8>* alpha_minmax)
{
	// m_TEX0 is adjusted for mips (messy, should be changed).
	const GSLocalMemory::psm_t& psm = GSLocalMemory::m_psm[TEX0.PSM];
	const GSVector2i& bs = psm.bs;
	const int tw = region.HasX() ? region.GetWidth() : (1 << TEX0.TW);
	const int th = region.HasY() ? region.GetHeight() : (1 << TEX0.TH);

	// Expand texture/apply palette.
	const GSVector4i rect(region.GetRect(tw, th));
	const GSVector4i block_rect(rect.ralign<Align_Outside>(bs));
	const GSOffset off(mem.GetOffset(TEX0.TBP0, TEX0.TBW, TEX0.PSM));
	const int read_width = block_rect.width();
	u32 pitch = static_cast<u32>(read_width) * sizeof(u32);
	GSLocalMemory::readTexture rtx = psm.rtx;
	if (paltex)
	{
		pitch >>= 2;
		rtx = psm.rtxP;
	}

	// If we can stream it directly to GPU memory, do so, otherwise go through a temp buffer.
	const GSVector4i unoffset_rect(0, 0, tw, th);
	GSTexture::GSMap map;
	if (rect.eq(block_rect) && !alpha_minmax && tex->Map(map, &unoffset_rect, level))
	{
		rtx(mem, off, block_rect, map.bits, map.pitch, TEXA);
		tex->Unmap();

		// Temporary, can't read the texture here so we need to come up with a smarter solution, but this will get around it being broken.
		if (alpha_minmax)
			*alpha_minmax = std::make_pair<u8, u8>(0, 255);
	}
	else
	{
		pitch = VectorAlign(pitch);

		// A hash of this level on a cache miss has usually just expanded it into the buffer the same way.
		u8* buff = s_unswizzle_buffer;
		const UnswizzledLevel& ul = s_unswizzled_level;
		if (ul.valid && ul.mem == &mem && ul.write_seq == mem.WriteSeq() && ul.palette == paltex &&
			ul.tbp0 == TEX0.TBP0 && ul.tbw == TEX0.TBW && ul.psm == TEX0.PSM && ul.texa == TEXA.U64 &&
			ul.block_rect.eq(block_rect))
		{
			pitch = ul.pitch;
		}
		else
		{
			s_unswizzled_level.valid = false;
			rtx(mem, off, block_rect, buff, pitch, TEXA);
		}

		const u8* ptr = buff + (pitch * static_cast<u32>(rect.top - block_rect.top)) +
		                (static_cast<u32>(rect.left - block_rect.left) << (paltex ? 0 : 2));

		if (alpha_minmax)
			*alpha_minmax = GSGetRGBA8AlphaMinMax(ptr, unoffset_rect.width(), unoffset_rect.height(), pitch);

		tex->Update(unoffset_rect, ptr, pitch, level);
	}
}

GSTextureCache::HashCacheKey::HashCacheKey()
	: TEX0Hash(0)
	, CLUTHash(0)
	, region_width(0)
	, region_height(0)
{
	TEX0.U64 = 0;
	TEXA.U64 = 0;
}

// True if a hash of the level has not been read from pages written since step `seq` of local memory.
static bool HashLevelUnwritten(const GSLocalMemory& mem, const GIFRegTEX0& TEX0, const GSVector4i& block_rect, u64 seq)
{
	bool unwritten = true;
	mem.GetOffset(TEX0.TBP0, TEX0.TBW, TEX0.PSM).pageLooperForRect(block_rect).loopPagesWithBreak([&](u32 page) {
		unwritten = mem.PageStamp(page) <= seq;
		return unwritten;
	});
	return unwritten;
}

// The palette's hash in a key (PaletteKeyHash: XXH3 of its 16 or 256 entries, which names paletted textures). Most
// lookups pass the renderer's own expanded palette, which GSClut rewrites only in Read32 (and Reset), moving its read
// serial; while the serial has not moved the hash is the one taken last. The memo is bound to the local memory that
// owns the palette by GSLocalMemory::Id(), which no later memory reuses, so a new renderer never inherits it.
static u64 PaletteHash(const u32* clut, u16 pal)
{
	static u32 s_mem_id = 0; // no memory has id 0
	static u32 s_serial = 0;
	static u16 s_pal = 0;
	static u64 s_hash = 0;

	const GSLocalMemory& mem = g_gs_renderer->m_mem;
	if (clut != static_cast<const u32*>(mem.m_clut))
		return GSTextureCache::PaletteKeyHash{}({clut, pal});

	if (s_mem_id != mem.Id() || s_serial != mem.m_clut.GetReadSerial() || s_pal != pal)
	{
		s_hash = GSTextureCache::PaletteKeyHash{}({clut, pal});
		s_mem_id = mem.Id();
		s_serial = mem.m_clut.GetReadSerial();
		s_pal = pal;
	}
	return s_hash;
}

// The bits of TEX0 that HashTextureLevel reads: TBP0, TBW, PSM, TW and TH.
static constexpr u64 HASH_MEMO_TEX0_BITS = 0x00000003FFFFFFFFULL;
// The bits of TEXA that the texture reads can depend on: TA0, AEM and TA1.
static constexpr u64 HASH_MEMO_TEXA_BITS = 0x000000FF000080FFULL;

// Set in HashCacheKey::TEX0, in a bit of TBP0 that the key does not otherwise carry, for every key of a lookup
// that is not dumped, replaced or upscaled (raw_blocks). Such a key is made from block identities (GSBlockId)
// and lives inside one run; the others are texel hashes that name dumped and replacement textures. A key of one
// kind must never equal one of the other, even by a hash collision.
static constexpr u64 HASH_KEY_RAW_BLOCKS = 1;

GSTextureCache::HashCacheKey GSTextureCache::HashCacheKey::Create(const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA, const u32* clut, const GSVector2i* lod, SourceRegion region, bool raw_blocks)
{
	const GSLocalMemory::psm_t& psm = GSLocalMemory::m_psm[TEX0.PSM];
	const HashLevelGeometry base_geometry = GetHashLevelGeometry(TEX0, region);

	HashCacheKey ret;
	ret.TEX0.U64 = TEX0.U64 & 0x00000003FFF00000ULL; // PSM, TW, TH
	static_assert((0x00000003FFF00000ULL & HASH_KEY_RAW_BLOCKS) == 0, "the tag must be a bit the key does not carry");
	if (raw_blocks)
		ret.TEX0.U64 |= HASH_KEY_RAW_BLOCKS;
	ret.TEXA.U64 = (psm.pal == 0 && psm.fmt > 0) ? (TEXA.U64 & 0x000000FF000080FFULL) : 0;
	ret.CLUTHash = clut ? PaletteHash(clut, psm.pal) : 0;
	ret.region_width = static_cast<u16>(region.GetWidth());
	ret.region_height = static_cast<u16>(region.GetHeight());

	const int basemip = lod ? lod->x : 0;
	const u32 levels = lod ? static_cast<u32>(std::max(lod->y - lod->x, 0)) + 1 : 1;

	GIFRegTEX0 level_tex0[HASH_MEMO_MAX_LEVELS];
	level_tex0[0] = TEX0;
	for (u32 i = 1; i < std::min(levels, HASH_MEMO_MAX_LEVELS); i++)
		level_tex0[i] = g_gs_renderer->GetTex0Layer(basemip + i);

	// The raw levels of a lookup are keyed through the block hash cache when it is on.
	GSTextureCache* const tc = g_texture_cache.get();
	GSTextureCache::BlockHashCache* const block_hashes =
		(raw_blocks && s_block_hash_cache_enabled && tc) ? &tc->SyncBlockHashCache(g_gs_renderer->m_mem) : nullptr;

	const auto hash_levels = [&](GSTextureCache::BlockHashCache* cache) {
		BlockHashState hash_st;
		BlockHashReset(hash_st);

		u64 window_offsets = HashTextureLevel(TEX0, TEXA, region, hash_st, s_unswizzle_buffer, raw_blocks, cache);

		// hash and combine full mipmaps when enabled
		for (u32 i = 1; i < levels; i++)
		{
			const GIFRegTEX0 MIP_TEX0 = (i < HASH_MEMO_MAX_LEVELS) ? level_tex0[i] : g_gs_renderer->GetTex0Layer(basemip + i);
			const u32 offset = HashTextureLevel(MIP_TEX0, TEXA, region.AdjustForMipmap(i), hash_st, s_unswizzle_buffer, raw_blocks, cache);
			window_offsets = window_offsets * 0x100000001B3ULL + offset;
		}

		// Where each raw level's window starts inside its first block, which the blocks do not say. It goes in
		// after the last block, because a block fed after any other input takes the slow path. It is zero, and
		// adds nothing, for a window that starts on a block edge and for levels hashed as texels.
		if (window_offsets)
			BlockHashAccumulate(hash_st, reinterpret_cast<const u8*>(&window_offsets), sizeof(window_offsets));

		return FinishBlockHash(hash_st);
	};

	// A texture whose memory has not been written since it was last hashed hashes to the same value, so
	// that value is reused. The hash is a function of the bytes of the pages the levels cover, and of
	// everything HashTextureLevel reads besides them: the TEX0 bits above, the TEXA bits, and the region
	// (the clut is not part of TEX0Hash). Only a match of the whole key counts.
	//
	// Only a texture of some size is memoised: small ones are mostly written again before the next lookup,
	// so they would push the large textures that do hit out of the 32-entry memo.
	const int base_blocks = (base_geometry.block_rect.width() / psm.bs.x) * (base_geometry.block_rect.height() / psm.bs.y);

	// Verify mode of the block hash cache: every lookup, memo or not, is keyed both ways and the two are compared.
	if (s_block_hash_verify && block_hashes) [[unlikely]]
	{
		const u64 cached_levels = s_block_hash_levels_cached;
		ret.TEX0Hash = hash_levels(block_hashes);
		if (s_block_hash_levels_cached != cached_levels)
			VerifyBlockHashKey(ret, hash_levels(nullptr));
		return ret;
	}

	if (!tc || levels > HASH_MEMO_MAX_LEVELS || base_blocks < HASH_MEMO_MIN_BLOCKS)
	{
		ret.TEX0Hash = hash_levels(block_hashes);
		return ret;
	}

	const auto level_geometry = [&](u32 i) { return i ? GetHashLevelGeometry(level_tex0[i], region.AdjustForMipmap(i)) : base_geometry; };

	HashMemo& memo = tc->m_hash_memo;
	GSLocalMemory& mem = g_gs_renderer->m_mem;
	const u64 texa = TEXA.U64 & HASH_MEMO_TEXA_BITS;
	const u64 base_tex0 = TEX0.U64 & HASH_MEMO_TEX0_BITS;
	HashMemoEntry& entry = memo.entries[((base_tex0 * 0x9E3779B97F4A7C15ULL) ^ (region.bits * 0xC2B2AE3D27D4EB4FULL) ^ (levels * 0x165667B19E3779F9ULL)) >> (64 - 5)];
	static_assert(HASH_MEMO_ENTRIES == 32, "the index above takes 5 bits");
	memo.stats.lookups++;

	bool key_matches = entry.levels == levels && entry.texa == texa && entry.region == region.bits && entry.raw_blocks == raw_blocks &&
	                   entry.block_hash_cache == (block_hashes != nullptr);
	for (u32 i = 0; key_matches && i < levels; i++)
		key_matches = entry.tex0[i] == (level_tex0[i].U64 & HASH_MEMO_TEX0_BITS);

	if (key_matches)
	{
		// The pages each level reads, from the same rectangle HashTextureLevel reads. A level whose rectangle
		// has no page set was never stored, so a matching entry has one for every level.
		bool unwritten = true;
		for (u32 i = 0; unwritten && i < levels; i++)
		{
			unwritten = HashLevelUnwritten(mem, level_tex0[i], level_geometry(i).block_rect, entry.seq);
		}

		if (unwritten)
		{
			memo.stats.hits++;
			ret.TEX0Hash = entry.hash;

			if (s_hash_memo_verify) [[unlikely]]
			{
				const HashType fresh = hash_levels(block_hashes);
				if (!VerifyHashMemoHit(TEX0, entry.hash, fresh))
				{
					ret.TEX0Hash = fresh;
					entry.levels = 0;
				}
			}
			return ret;
		}

		memo.stats.stale++;
	}

	// The sequence is noted before the pages are read: a store after this has a stamp past it.
	const u64 seq = mem.WriteSeq();
	ret.TEX0Hash = hash_levels(block_hashes);

	bool has_page_sets = true;
	for (u32 i = 0; has_page_sets && i < levels; i++)
		has_page_sets = GSLocalMemory::HasPageSet(level_geometry(i).block_rect);

	if (has_page_sets)
	{
		entry.seq = seq;
		entry.hash = ret.TEX0Hash;
		entry.texa = texa;
		entry.region = region.bits;
		entry.raw_blocks = raw_blocks;
		entry.block_hash_cache = (block_hashes != nullptr);
		entry.levels = levels;
		for (u32 i = 0; i < levels; i++)
			entry.tex0[i] = level_tex0[i].U64 & HASH_MEMO_TEX0_BITS;
	}

	return ret;
}

GSTextureCache::HashCacheKey GSTextureCache::HashCacheKey::WithRemovedCLUTHash() const
{
	HashCacheKey ret{*this};
	ret.CLUTHash = 0;
	return ret;
}

void GSTextureCache::HashCacheKey::RemoveCLUTHash()
{
	CLUTHash = 0;
}

u64 GSTextureCache::HashCacheKeyHash::operator()(const HashCacheKey& key) const
{
	std::size_t h = 0;
	HashCombine(h, key.TEX0Hash, key.CLUTHash, key.TEX0.U64, key.TEXA.U64,
		static_cast<u64>(key.region_width) | (static_cast<u64>(key.region_height) << 16));
	return h;
}
