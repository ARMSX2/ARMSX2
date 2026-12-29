// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/Renderers/HW/GSDepthWindow.h"
#include "GS/Renderers/Common/GSRenderer.h"
#include "GS/Renderers/Common/GSFastList.h"
#include "GS/Renderers/Common/GSDirtyRect.h"
#include "GS/Renderers/Common/GSTargetSizePolicy.h"
#include "GS/Renderers/HW/GSAlphaKnownBits.h"
#include "GS/Renderers/HW/GSAlphaKnownRects.h"

#include <array>
#include <deque>
#include <optional>
#include <unordered_set>
#include <utility>
#include <limits>

namespace GSTargetRebase
{
struct Plan;
}

class GSHwHack;

class GSTextureCache
{
public:
	friend GSHwHack;

	enum
	{
		RenderTarget,
		DepthStencil
	};

	constexpr static u32 MAX_BP = 0x3fff;

	/// Reads made ahead into the stash and reads answered from it (StashRead), for tests and measurement.
	struct ReadStashStats
	{
		u64 stashed = 0;
		u64 served = 0;
	};

	/// Words held for local memory (MaterialiseHeldPages): what a CPU move would have left in the pages of
	/// `rect` in the layout (bp, bw, PSMZ24), at native size, RGB = the 24-bit depth word. `target` is the
	/// depth target the move drew them into, null once it is gone (the words stay held: local memory outlives it).
	class Target;
	struct HeldWords
	{
		Target* target = nullptr;
		GSTexture* words = nullptr;
		GSVector4i rect = GSVector4i::zero();
		u32 bp = 0;
		u32 bw = 0;
	};

	/// The range of depths drawn into the 32-bit depth buffer at a page, from which its texture's depth base is chosen.
	/// Kept by address: many games' depth targets are made anew every frame.
	GSDepthWindow& DepthWindowAt(u32 bp) { return m_depth_windows[(bp / GS_BLOCKS_PER_PAGE) % GS_MAX_PAGES]; }

	/// Held pages made, materialised and dropped (MaterialiseHeldPages), for tests.
	struct HeldStats
	{
		u64 held = 0;
		u64 materialised = 0;
		u64 dropped = 0;
	};

	constexpr static GSVector4 FullSrcRect = GSVector4::cxpr(0.0f, 0.0f, 1.0f, 1.0f);

	constexpr static bool CheckOverlap(const u32 a_bp, const u32 a_bp_end, const u32 b_bp, const u32 b_bp_end) noexcept
	{
		u32 b_bp_start_synced = b_bp;
		u32 b_bp_end_synced = b_bp_end;

		// Check for wrapping
		if (a_bp_end > GS_MAX_BLOCKS && b_bp_end < a_bp)
		{
			b_bp_start_synced += GS_MAX_BLOCKS;
			b_bp_end_synced += GS_MAX_BLOCKS;
		}

		const bool valid = a_bp <= a_bp_end && b_bp_start_synced <= b_bp_end_synced;
		const bool overlap = a_bp <= b_bp_end_synced && a_bp_end >= b_bp_start_synced;
		return valid && overlap;
	}

	struct SourceRegion
	{
		u64 bits;

		bool HasX() const { return static_cast<u32>(bits) != 0; }
		bool HasY() const { return static_cast<u32>(bits >> 32) != 0; }
		bool HasEither() const { return (bits != 0); }

		void ClearX() { bits &= ~0xFFFFFFFFULL; }
		void ClearY() { bits &= 0xFFFFFFFFULL; }

		void SetX(s32 min, s32 max) { bits |= (static_cast<u64>(static_cast<u16>(min)) | (static_cast<u64>(static_cast<u16>(max) << 16))); }
		void SetY(s32 min, s32 max) { bits |= ((static_cast<u64>(static_cast<u16>(min)) << 32) | (static_cast<u64>(static_cast<u16>(max)) << 48)); }

		s32 GetMinX() const { return static_cast<s16>(bits); }
		s32 GetMaxX() const { return static_cast<s16>((bits >> 16) & 0xFFFFu); }
		s32 GetMinY() const { return static_cast<s16>((bits >> 32) & 0xFFFFu); }
		s32 GetMaxY() const { return static_cast<s16>(bits >> 48); }

		s32 GetWidth() const { return (GetMaxX() - GetMinX()); }
		s32 GetHeight() const { return (GetMaxY() - GetMinY()); }

		/// Returns true if the area of the region exceeds the TW/TH size (i.e. "fixed tex0").
		bool IsFixedTEX0(GIFRegTEX0 TEX0) const;
		bool IsFixedTEX0(int tw, int th) const;
		bool IsFixedTEX0W(int tw) const;
		bool IsFixedTEX0H(int th) const;

		/// Returns the size that the region occupies.
		GSVector2i GetSize(int tw, int th) const;

		/// Returns the rectangle relative to the texture base pointer that the region occupies.
		GSVector4i GetRect(int tw, int th) const;

		/// Reduces the range of texels relative to the specified mipmap level.
		SourceRegion AdjustForMipmap(u32 level) const;

		/// Creates a new source region based on the CLAMP register.
		static SourceRegion Create(GIFRegTEX0 TEX0, GIFRegCLAMP CLAMP);
	};

	using HashType = u64;

	struct HashCacheKey
	{
		HashType TEX0Hash, CLUTHash;
		GIFRegTEX0 TEX0;
		GIFRegTEXA TEXA;
		u32 region_width;
		u32 region_height;

		HashCacheKey();

		/// `raw_blocks` lets a window of any format, at least one block in each direction, be keyed by the
		/// identities of its blocks in local memory (GSBlockId) instead of by the texels they unswizzle to.
		/// Windows with the same blocks, starting at the same place inside the first, have the same texels, so it
		/// works as a cache key without an unswizzle. It is not the texel hash that names texture pack files and
		/// upscaler results, so lookups for those pass false.
		static HashCacheKey Create(const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA, const u32* clut, const GSVector2i* lod, SourceRegion region, bool raw_blocks);

		HashCacheKey WithRemovedCLUTHash() const;
		void RemoveCLUTHash();

		__fi bool operator==(const HashCacheKey& e) const { return std::memcmp(this, &e, sizeof(*this)) == 0; }
		__fi bool operator!=(const HashCacheKey& e) const { return std::memcmp(this, &e, sizeof(*this)) != 0; }
		__fi bool operator<(const HashCacheKey& e) const { return std::memcmp(this, &e, sizeof(*this)) < 0; }
	};
	static_assert(sizeof(HashCacheKey) == 40, "HashCacheKey has no padding");

	struct HashCacheKeyHash
	{
		u64 operator()(const HashCacheKey& key) const;
	};

	struct HashCacheEntry
	{
		GSTexture* texture;
		u32 refcount;
		u16 age;
		std::pair<u8, u8> alpha_minmax;
		bool valid_alpha_minmax;
		bool is_replacement;

		/// The texture is an upscale the texture upscaler generated, not a texture pack's.
		bool generated = false;

		/// The level of the replacement that stands for this texture's first one, when it was made for a larger level.
		u8 replacement_first_level = 0;

		/// The guest's own texels, uploaded the first time a draw reads this texture as colours
		/// (GetNativeTexture). Owned by the entry; null until then and for any other entry.
		GSTexture* native = nullptr;
	};

	using HashCacheMap = std::unordered_map<HashCacheKey, HashCacheEntry, HashCacheKeyHash>;

	/// What HashCacheKey::Create did with the memo of texture hashes of this cache.
	struct HashMemoStats
	{
		u64 lookups = 0; ///< Texture hashes asked for of a texture large enough to be memoised.
		u64 hits = 0; ///< Answered by the memo, without reading local memory.
		u64 stale = 0; ///< Had a memo entry whose pages were written since.
	};

	/// What verify mode found. Totals over every cache of the process.
	struct HashMemoVerifyReport
	{
		u64 hits = 0; ///< Memo hits whose hash was computed afresh and compared.
		u64 mismatches = 0; ///< Of those, how many differed.
		u64 sweeps = 0; ///< Frame boundaries at which the pages of local memory were hashed.
		u64 missed_writers = 0; ///< Pages whose bytes changed between two sweeps with no mark in between.
		u64 wrong_fills = 0; ///< Pages that did not hold the word a fill was known to have left in them.
	};

	/// The block hash cache: a 64-bit hash for each 256-byte block of local memory. A window keyed by its blocks
	/// (see HashCacheKey::Create) is keyed from these, unless its format shares its words with other data; then
	/// its blocks are hashed every time. A block is hashed again only when its hash-dirty bit in GSLocalMemory is
	/// set, so a window looked up last frame costs only the blocks written since. This relies on every writer of
	/// local memory setting those marks, on every backend. Defined in the .cpp.
	struct BlockHashCache;

	/// What the block hash cache did, over every cache of the process.
	struct BlockHashStats
	{
		u64 levels = 0; ///< Texture levels keyed through the cache.
		u64 blocks = 0; ///< Blocks of those levels.
		u64 rehashed = 0; ///< Of those, how many had to be hashed: their hash-dirty bit was set, or the format is an H or 24-bit one.
	};

	/// What -verify-block-hash found. Totals over every cache of the process.
	struct BlockHashVerifyReport
	{
		u64 levels = 0; ///< Levels whose cached block hashes were each compared with a fresh hash.
		u64 blocks = 0; ///< Blocks compared.
		u64 stale_blocks = 0; ///< Of those, how many cached hashes differed: a store into local memory that was not marked.
		u64 lookups = 0; ///< Keys made through the cache and compared with the key made without it.
		u64 mismatches = 0; ///< Of those, how many differed.
	};

	class Surface : public GSAlignedClass<32>
	{
	protected:
		Surface();
		~Surface();

		bool OverlapsHelper(u32 start_block0, u32 end_block0, u32 bp, u32 bw, u32 psm, const GSVector4i& rect) const;

		/// Set by Target's constructor: a target's block range is kept in the texture cache's target page index,
		/// so every change of its base block or end block goes through RangeChanged().
		bool m_is_target = false;

	private:
		u32 m_end_block = MAX_BP; // Hint of the surface area.

		/// Tells the target page index that a target's base block or end block may have changed.
		void RangeChanged();

	public:
		GSTexture* m_texture = nullptr;
		/// Read freely. Write the base block only through SetTEX0() or SetTBP0(), which keep the target page index
		/// right; the other fields do not move the block range.
		GIFRegTEX0 m_TEX0 = {};
		GIFRegTEXA m_TEXA = {};
		GSVector2i m_unscaled_size = {};
		float m_scale = 0.0f;
		int m_age = 0;

		/// The end block: a hint of the surface area.
		u32 EndBlock() const { return m_end_block; }
		void SetEndBlock(u32 end_block)
		{
			if (m_end_block == end_block)
				return;
			m_end_block = end_block;
			RangeChanged();
		}
		void SetTBP0(u32 tbp)
		{
			if (m_TEX0.TBP0 == tbp)
				return;
			m_TEX0.TBP0 = tbp;
			RangeChanged();
		}
		void SetTEX0(const GIFRegTEX0& TEX0)
		{
			const bool moved = m_TEX0.TBP0 != TEX0.TBP0;
			m_TEX0 = TEX0;
			if (moved)
				RangeChanged();
		}

		bool m_32_bits_fmt = false; // Allow to detect the casting of 32 bits as 16 bits texture
		bool m_was_dst_matched = false;
		bool m_shared_texture = false;

		__fi GSTexture* GetTexture() const { return m_texture; }
		__fi int GetUnscaledWidth() const { return m_unscaled_size.x; }
		__fi int GetUnscaledHeight() const { return m_unscaled_size.y; }
		__fi const GSVector2i& GetUnscaledSize() const { return m_unscaled_size; }
		__fi GSVector4i GetUnscaledRect() const { return GSVector4i::loadh(m_unscaled_size); }
		__fi float GetScale() const { return m_scale; }

		/// Returns true if the target wraps around the end of GS memory.
		bool Wraps() const { return (m_end_block < m_TEX0.TBP0); }

		/// Returns the end block for the target, but doesn't wrap at 0x3FFF.
		/// Can be used for overlap tests.
		u32 UnwrappedEndBlock() const { return (m_end_block + (Wraps() ? GS_MAX_BLOCKS : 0)); }

		bool Inside(u32 bp, u32 bw, u32 psm, const GSVector4i& rect) const;
		bool Overlaps(u32 bp, u32 bw, u32 psm, const GSVector4i& rect) const;
		/// The same with another last block than the surface's own.
		bool OverlapsUpTo(u32 end_block, u32 bp, u32 bw, u32 psm, const GSVector4i& rect) const;
	};

	struct PaletteKey
	{
		const u32* clut;
		u16 pal;
	};

	class Palette
	{
	private:
		u32* m_clut;
		GSTexture* m_tex_palette;
		u16 m_pal;
		std::pair<u8, u8> m_alpha_minmax;

	public:
		Palette(const u32* clut, u16 pal, bool need_gs_texture);
		~Palette();

		__fi std::pair<u8, u8> GetAlphaMinMax() const { return m_alpha_minmax; }
		std::pair<u8, u8> GetAlphaMinMax(u8 min_index, u8 max_index) const;

		// Disable copy constructor and copy operator
		Palette(const Palette&) = delete;
		Palette& operator=(const Palette&) = delete;

		// Disable move constructor and move operator
		Palette(const Palette&&) = delete;
		Palette& operator=(const Palette&&) = delete;

		GSTexture* GetPaletteGSTexture();

		PaletteKey GetPaletteKey();

		void InitializeTexture();
	};

	struct PaletteKeyHash
	{
		// Calculate hash
		u64 operator()(const PaletteKey& key) const;
	};

	struct PaletteKeyEqual
	{
		// Compare pal value and clut contents
		bool operator()(const PaletteKey& lhs, const PaletteKey& rhs) const;
	};

	/// The temporary depth buffer is laid out as the colour target: pixel p of a draw's frame and depth buffer is at
	/// rt_pos + p in it, and at z_pos + p in the depth target it stands in for.
	struct TempZLayout
	{
		GSVector2i z_pos;
		GSVector2i rt_pos;

		/// A rectangle of the temporary buffer, in the depth target.
		GSVector4i ToDepthTarget(const GSVector4i& r) const
		{
			return r + GSVector4i(z_pos.x - rt_pos.x, z_pos.y - rt_pos.y).xyxy();
		}
		/// The device pixels of a rectangle of the depth target, in both textures. Pixels it covers only in part are included.
		/// The two rectangles have the same size, so a copy between them does not stretch.
		struct Pixels
		{
			GSVector4i depth_target;
			GSVector4i temporary;
		};
		Pixels ToPixels(const GSVector4i& r, float scale) const
		{
			const GSVector4 scaled = GSVector4(r) * scale;
			const GSVector4i pixels(scaled.blend32<0xc>(scaled.ceil()));
			return {pixels, pixels - GSVector4i(GSVector4(ToDepthTarget(GSVector4i::zero())) * scale)};
		}
	};

	struct TempZAddress
	{
		u32 ZBP;
		int offset; ///< pages from the depth target's start to ZBUF
		int rt_offset; ///< pages from the colour target's start to FRAME
		GSVector2i size; ///< unscaled, as Target::m_unscaled_size
		TempZLayout layout; ///< of the draw it was made for
		/// The part of the depth target the buffer stands in for: what was copied in, and what lay past the target's edge
		/// then. The rest of the buffer never held the target's depth.
		GSVector4i area;
		GSVector4i rect_since;
	};

	class Target : public Surface
	{
	public:
		const int m_type = 0;
		int m_alpha_max = 0;
		int m_alpha_min = 0;
		bool m_alpha_range = false;

		/// Which alpha bits every pixel in m_valid is known to hold, and what they hold. A strict
		/// refinement of m_alpha_min/max, maintained beside it at the same sites: the range cannot
		/// carry a bit through a partial alpha mask and this can. Nothing reads it but the exact
		/// FBMSK-drop rule -- the range stays authoritative for DATE, alpha scaling and source
		/// seeding. See GSAlphaKnownBits.h.
		GSAlphaKnownBits::Known m_alpha_known;

		/// Whether what m_alpha_known currently holds rests on a sprite-union cover
		/// (GSState::m_primitive_union_covers_rect). Sticky: a write that narrows the pair keeps
		/// the provenance, one that replaces or destroys it sets its own. The exact FBMSK-drop
		/// rule reads it to decide whether the drop it is about to take is one this target could
		/// answer for before the union test existed -- a drop that predates it has already been
		/// byte-identity-tested against the dump corpus and is not re-litigated here.
		bool m_alpha_known_via_union = false;

		/// Alpha bits known inside rectangles of the texture, where a gapless write established
		/// them without covering m_valid. Read by the exact FBMSK-drop rule only when m_alpha_known
		/// does not answer. See GSAlphaKnownRects.h.
		GSAlphaKnownRects::Set m_alpha_rects;

		// Valid alpha means "we have rendered to the alpha channel of this target".
		// A false value means that the alpha in local memory is still valid/up-to-date.
		bool m_valid_alpha_low = false;
		bool m_valid_alpha_high = false;
		bool m_valid_rgb = false;
		bool m_rt_alpha_scale = false;
		bool m_downscaled = false;
		bool m_from_deferred_scratch = false;
		/// Plain scratch copies drawn into the target with no other draw between them (GSRendererHW::TryDeferScratchCopy).
		u8 m_scratch_copy_streak = 0;
		/// After so many, a copy that covers the target or has another buffer width retires it.
		static constexpr u8 COPIES_TO_RETIRE = 2;
		/// After so many, any copy does. They have to come in one frame (IncAge): a picture that has a corner updated once a
		/// frame is no scratch slot. The target is read back when it goes, so the run is long enough to be worth that wait.
		/// One with rows of several buffer widths (m_drawn_width) goes without a readback.
		static constexpr u8 SMALL_COPIES_TO_RETIRE = 16;
		u64 m_last_draw = 0;

		bool m_is_frame = false;
		bool m_used = false;
		float OffsetHack_modxy = 0.0f;
		GSTargetDirty m_dirty;
		/// The pages of block space this target was last entered under in the target page index (see
		/// GSTextureCache::ReindexTarget), inclusive, in unwrapped block numbering.
		u16 m_index_lo = 0, m_index_hi = 0;
		bool m_indexed = false;
		GSVector4i m_valid{};
		/// EndBlockOfValid()'s last answer and the layout and valid area it was worked out for.
		GSVector4i m_end_of_valid_rect{};
		u32 m_end_of_valid_layout = 0;
		u32 m_end_of_valid = 0;
		bool m_end_of_valid_known = false;
		GSVector4i m_drawn_since_read{};
		int m_read_frame = -1; ///< the last frame in which a read brought pixels of it into local memory
		GSVector4i m_read_rect{}; ///< around all that the reads of that frame brought in
		/// The buffer width m_drawn_since_read was drawn with, 0 when there were several. Rows drawn with another width than the
		/// target has now belong to other pages than a readback writes them to.
		u32 m_drawn_width = 0;
		int readbacks_since_draw = 0;
		/// The rectangle of the first read since the target was last drawn (GSTextureCache::StashRead).
		GSVector4i m_first_read_rect = GSVector4i::zero();

	public:
		Target(GIFRegTEX0 TEX0, int type, const GSVector2i& unscaled_size, float scale, GSTexture* texture);
		~Target();

		static Target* Create(GIFRegTEX0 TEX0, int w, int h, float scale, int type, bool clear);

		bool OverlapsValid(u32 bp, u32 bw, u32 psm, const GSVector4i& rect) const;

		__fi bool HasValidAlpha() const { return (m_valid_alpha_low || m_valid_alpha_high); }
		bool HasValidBitsForFormat(u32 psm, bool req_color, bool req_alpha, bool width_match);

		void ResizeDrawn(const GSVector4i& rect);
		void UpdateDrawn(const GSVector4i& rect, bool can_resize = true);
		void ResizeValidity(const GSVector4i& rect);
		void UpdateValidity(const GSVector4i& rect, bool can_resize = true);
		/// GSLocalMemory::GetEndBlockAddress of this target's base block, width, format and valid area.
		u32 EndBlockOfValid();

		void ScaleRTAlpha();
		bool UnscaleRTAlpha();

		/// Devbuild tripwire for m_alpha_known drifting away from m_alpha_min/max. Cheap, and a
		/// no-op outside devbuilds.
		void AssertAlphaKnownAgreesWithRange(const char* site) const;

		/// Replaces what is known about the target's alpha: the whole-target pair becomes `k` and
		/// every rectangle is forgotten. For anything that writes the texture other than a draw.
		void ResetAlphaKnown(GSAlphaKnownBits::Known k)
		{
			m_alpha_known = k;
			m_alpha_known_via_union = false;
			m_alpha_rects.Clear();
		}

		/// What m_alpha_rects describe: this texture allocation under this base, width and format.
		GSAlphaKnownRects::Key AlphaRectsKey() const
		{
			return {m_texture ? m_texture->GetLease() : 0, m_TEX0.U32[0] & 0x3ffffffu};
		}

		bool Update(bool cannot_scale = false);

		/// Updates the target, if the dirty area intersects with the specified rectangle.
		bool UpdateIfDirtyIntersects(const GSVector4i& rc);

		/// Updates the valid alpha flag, based on PSM and fbmsk.
		void UpdateValidChannels(u32 psm, u32 fbmsk);

		/// Resizes target texture, DOES NOT RESCALE.
		bool ResizeTexture(int new_unscaled_width, int new_unscaled_height, bool recycle_old = true, bool require_new_rect = false, GSVector4i new_rect = GSVector4i::zero(), bool keep_old = false);

	private:
		void UpdateTextureDebugName();
	};

	class Source : public Surface
	{
		struct
		{
			GSVector4i* rect;
			u32 count;
		} m_write = {};

		void PreloadLevel(int level);

		void Write(const GSVector4i& r, int layer, const GSOffset& off);
		void Flush(u32 count, int layer, const GSOffset& off);

	public:
		HashCacheEntry* m_from_hash_cache = nullptr;
		std::shared_ptr<Palette> m_palette_obj;
		std::unique_ptr<u32[]> m_valid; // each u32 bits map to the 32 blocks of that page
		GSTexture* m_palette = nullptr;
		GSVector4i m_valid_rect = {};
		GSVector2i m_lod = {};
		SourceRegion m_region = {};
		u8 m_valid_hashes = 0;
		u8 m_complete_layers = 0;
		/// Moves each time a write drops some of the source's valid blocks and its complete layers
		/// (SourceMap::ClearBlocks).
		u32 m_blocks_dropped = 0;
		bool m_target = false;
		bool m_target_direct = false;
		bool m_repeating = false;
		bool m_valid_alpha_minmax = false;
		std::pair<u8, u8> m_alpha_minmax = {0u, 255u};
		std::vector<GSVector2i>* m_p2t = nullptr;
		// Keep a trace of the target origin. There is no guarantee that pointer will
		// still be valid on future. However it ought to be good when the source is created
		// so it can be used to access un-converted data for the current draw call.
		Target* m_from_target = nullptr;
		GIFRegTEX0 m_from_target_TEX0 = {}; // TEX0 of the target texture, if any, else equal to texture TEX0
		GIFRegTEX0 m_layer_TEX0[7] = {}; // Detect already loaded value
		HashType m_layer_hash[7] = {};
		// Keep a GSTextureCache::SourceMap::m_map iterator to allow fast erase
		// Deliberately not initialized to save cycles.
		std::array<u16, GS_MAX_PAGES> m_erase_it;
		GSOffset::PageLooper m_pages;

	public:
		Source(const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA);
		virtual ~Source();

		__fi bool CanPreload() const { return CanPreloadTextureSize(m_TEX0.TW, m_TEX0.TH); }
		__fi bool IsFromTarget() const { return m_target; }

		__fi const SourceRegion& GetRegion() const { return m_region; }
		__fi GSVector2i GetRegionSize() const { return m_region.GetSize(m_unscaled_size.x, m_unscaled_size.y); }
		__fi GSVector4i GetRegionRect() const { return m_region.GetRect(m_unscaled_size.x, m_unscaled_size.y); }
		__fi const std::pair<u8, u8> GetAlphaMinMax() const { return m_alpha_minmax; }

		void SetPages();

		void Update(const GSVector4i& rect, int layer = 0);
		void UpdateLayer(const GIFRegTEX0& TEX0, const GSVector4i& rect, int layer = 0);

		bool ClutMatch(const PaletteKey& palette_key);
	};

	class PaletteMap
	{
	private:
		static const u16 MAX_CACHED_PALETES = 4096; // Max size of each map.

		// Array of 2 maps, the first for 64B palettes and the second for 1024B palettes.
		// Each map stores the key PaletteKey (clut copy, pal value) pointing to the relevant shared pointer to Palette object.
		// There is one PaletteKey per Palette, and the hashing and comparison of PaletteKey is done with custom operators PaletteKeyHash and PaletteKeyEqual.
		std::array<std::unordered_map<PaletteKey, std::shared_ptr<Palette>, PaletteKeyHash, PaletteKeyEqual>, 2> m_maps;

		// Last palette returned for the GS's own CLUT and its read serial, so an unchanged CLUT skips the hash.
		std::shared_ptr<Palette> m_memo;
		u32 m_memo_serial = 0;
		u16 m_memo_pal = 0;

	public:
		PaletteMap();

		// Retrieves a shared pointer to a valid Palette from m_maps or creates a new one adding it to the data structure
		std::shared_ptr<Palette> LookupPalette(u16 pal, bool need_gs_texture);
		std::shared_ptr<Palette> LookupPalette(const u32* clut, u16 pal, bool need_gs_texture);

		void Clear(); // Clears m_maps, thus deletes Palette objects
	};

	/// The targets of one type, most recently used first. Every change to which targets are in the list or to their
	/// order moves the target generation: a remembered InvalidateVideoMemType stands for the first target at an
	/// address.
	class TargetList
	{
	public:
		FastListIterator<Target*> begin() const { return m_list.begin(); }
		FastListIterator<Target*> end() const { return m_list.end(); }
		FastListReverseIterator<Target*> rbegin() const { return m_list.rbegin(); }
		FastListReverseIterator<Target*> rend() const { return m_list.rend(); }
		u16 size() const { return m_list.size(); }
		bool empty() const { return m_list.empty(); }

		void push_front(Target* t);
		FastListIterator<Target*> erase(FastListIterator<Target*> i);
		void clear();
		/// The generation moves only when another target was ahead of this one.
		void MoveFront(u16 index);

	private:
		FastList<Target*> m_list;
	};

	class SourceMap
	{
	public:
		std::unordered_set<Source*> m_surfaces;
		/// One bit per page: set while page's list holds a source. Kept by Add, RemoveAt and RemoveAll, the only
		/// writers of the lists.
		std::array<u64, GS_MAX_PAGES / 64> m_page_used = {};
		/// Moves when a source joins or leaves page's list (Add, RemoveAt). RemoveAll moves the cache's generation
		/// instead.
		std::array<u32, GS_MAX_PAGES> m_page_version = {};

		/// The sources on `page`, most recently found first.
		const FastList<Source*>& List(u32 page) const { return m_map[page]; }
		/// A lookup found the source at `index` of page's list: it goes to the front. No version moves (a remembered
		/// lookup walks the sources ahead of its own).
		void MoveFront(u32 page, u16 index) { m_map[page].MoveFront(index); }

		/// True if any page `pos % GS_MAX_PAGES`, first <= pos < first + count, holds a source.
		bool AnyPageUsed(u32 first, u32 count) const;

		void Add(Source* s, const GIFRegTEX0& TEX0);
		void SwapTexture(GSTexture* old_tex, GSTexture* new_tex);
		void RemoveAll();
		void RemoveAt(Source* s);
		/// A write over `page` of `s`, which stays: its valid blocks there and every complete layer are dropped, and
		/// its m_blocks_dropped moves.
		static void ClearBlocks(Source* s, u32 page);

	private:
		std::array<FastList<Source*>, GS_MAX_PAGES> m_map;
	};

	struct TargetHeightElem
	{
		union
		{
			u32 bits;

			struct
			{
				u32 bp : 14;
				u32 fbw : 6;
				u32 psm : 6;
				u32 pad : 6;
			};
		};

		s32 width;
		s32 height;
		u32 age;
	};

	struct SurfaceOffsetKeyElem
	{
		u32 psm;
		u32 bp;
		u32 bw;
		GSVector4i rect;
	};

	struct SurfaceOffsetKey
	{
		std::array<SurfaceOffsetKeyElem, 2> elems; // A and B elems.
	};

	struct SurfaceOffset
	{
		bool is_valid;
		GSVector4i b2a_offset; // B to A offset in B coords.
	};

	struct SurfaceOffsetKeyHash
	{
		std::size_t operator()(const SurfaceOffsetKey& key) const;
	};

	struct SurfaceOffsetKeyEqual
	{
		bool operator()(const SurfaceOffsetKey& lhs, const SurfaceOffsetKey& rhs) const;
	};

protected:
	PaletteMap m_palette_map;
	SourceMap m_src;
	u64 m_source_memory_usage = 0; ///< The textures the sources own, copies of a target's included, and the palettes.
	HashCacheMap m_hash_cache;
	u64 m_hash_cache_memory_usage = 0;
	u64 m_hash_cache_replacement_memory_usage = 0;

	/// The last hash of each texture and the write sequence of local memory it was taken at, so that
	/// HashCacheKey::Create can reuse it while no page the texture reads has been written since. Direct
	/// mapped in a fixed array, so a lookup is a few compares and no allocation. Lives and dies with the
	/// cache, as the local memory whose write sequence it stores does with the renderer.
	static constexpr u32 HASH_MEMO_ENTRIES = 32;
	static constexpr u32 HASH_MEMO_MAX_LEVELS = 8; // the base level and the six mipmaps below it
	/// Smallest base level that is memoised, in blocks of 256 bytes: 128 KiB of local memory read per hash.
	static constexpr int HASH_MEMO_MIN_BLOCKS = 512;
	struct HashMemoEntry
	{
		u64 seq; ///< GSLocalMemory::WriteSeq() before the hash was computed.
		HashType hash;
		u64 texa; ///< The TEXA bits the hash reads.
		u64 region; ///< SourceRegion::bits of the base level.
		u64 tex0[HASH_MEMO_MAX_LEVELS]; ///< Per level, the TEX0 bits the hash reads.
		u32 levels; ///< Number of levels hashed. 0 in an empty entry.
		bool raw_blocks; ///< The hash was allowed to read raw blocks (HashCacheKey::Create), which is a different hash.
	};
	struct HashMemo
	{
		HashMemoEntry entries[HASH_MEMO_ENTRIES] = {};
		HashMemoStats stats;
	};
	HashMemo m_hash_memo;

	static inline bool s_hash_memo_verify = false;
	struct HashMemoSweep;
	std::unique_ptr<HashMemoSweep> m_hash_memo_sweep;

	/// The block hash cache of this texture cache, made at the first lookup that needs it.
	std::unique_ptr<BlockHashCache> m_block_hash_cache;
	BlockHashCache& SyncBlockHashCache(GSLocalMemory& mem);
	static inline bool s_block_hash_verify = false;

	TargetList m_dst[2];
	FastList<TargetHeightElem> m_target_heights;
	u64 m_target_memory_usage = 0; ///< The textures the targets own.

	/// True from a renderer reset until a display lookup first finds a target to present. While
	/// it holds, nothing the hardware renderer has drawn has reached the screen yet, so a display
	/// that finds no target and no upload to build one from has to come from local memory.
	/// Deliberately a display-path fact rather than a draw counter -- this costs nothing per draw.
	/// Raised by NoteColdStart(), cleared by LookupDisplayTarget.
	bool m_no_display_hit_since_purge = false;

	int m_expected_src_bp = -1;
	int m_remembered_src_bp = -1;
	int m_expected_dst_bp = -1;
	int m_remembered_dst_bp = -1;

	constexpr static size_t S_SURFACE_OFFSET_CACHE_MAX_SIZE = std::numeric_limits<u16>::max();
	std::unordered_map<SurfaceOffsetKey, SurfaceOffset, SurfaceOffsetKeyHash, SurfaceOffsetKeyEqual> m_surface_offset_cache;

	Source* m_temporary_source = nullptr; // invalidated after the draw
	std::array<GSDepthWindow, GS_MAX_PAGES> m_depth_windows{};
	GSTexture* m_temporary_z = nullptr; // invalidated after the draw
	TempZAddress m_temporary_z_info;

	std::unique_ptr<GSDownloadTexture> m_color_download_texture;
	std::unique_ptr<GSDownloadTexture> m_uint16_download_texture;
	std::unique_ptr<GSDownloadTexture> m_uint32_download_texture;

	/// A target read in two halves: IssueRead records the copy into a download texture, CompleteRead
	/// waits for it and writes the pixels into local memory. Read() does both at once, except inside a
	/// ReadBatchScope, where every read is issued first and the batch completes when the scope ends:
	/// the first completion submits and waits, and the rest find their copies already done, so the
	/// reads one request makes cost one GPU round trip.
	struct ReadOp
	{
		Target* t = nullptr;
		GIFRegTEX0 TEX0 = {};
		GSVector4i r = {};
		GSVector4i drc = {};
		u32 write_mask = 0;
		bool cpu_convert_rgb5a1 = false;
		bool direct = false;
		bool stash = false; // completes into m_read_stash instead of local memory
		std::unique_ptr<GSDownloadTexture>* dltex = nullptr; // a shared texture, when the read does not own one
		std::unique_ptr<GSDownloadTexture> owned; // from m_read_pool, for a batched read
	};
	enum class ReadIssue
	{
		None, // nothing to complete: no read, an asynchronous one, or one served from the stash
		Pending,
	};
	ReadIssue IssueRead(Target* t, const GSVector4i& r, bool pooled, ReadOp& op);
	void CompleteRead(ReadOp& op);
	static void WriteReadPixels(GSLocalMemory& mem, const GIFRegTEX0& TEX0, const GSVector4i& r, const GSVector4i& drc, u32 write_mask,
		bool cpu_convert_rgb5a1, u8* bits, u32 pitch);
	void FlushReadBatch();
	std::vector<ReadOp> m_read_batch;
	std::vector<std::unique_ptr<GSDownloadTexture>> m_read_pool;
	u32 m_read_batch_depth = 0;

	struct ReadBatchScope
	{
		GSTextureCache& tc;
		explicit ReadBatchScope(GSTextureCache& tc_)
			: tc(tc_)
		{
			tc.m_read_batch_depth++;
		}
		~ReadBatchScope()
		{
			if (--tc.m_read_batch_depth == 0)
				tc.FlushReadBatch();
		}
	};

	/// A read made ahead, in the same round trip as the read before it, of what the next read of the
	/// same target will ask for: the whole drawn area, which InvalidateLocalMem reads at the second
	/// read since the target was drawn (SOCOM II and The Punisher probe a few pixels a frame, and the
	/// second probe reads the screen). Its pixels are kept here and handed to that read without
	/// another round trip. They are the very bytes that read would download -- the same copy of the
	/// same rectangle of an unchanged texture -- so it is used only while nothing that could change the
	/// target has happened: no draw, no transfer, no new frame, no invalidation.
	struct ReadStash
	{
		bool valid = false;
		bool used = false;
		const Target* t = nullptr;
		const GSTexture* texture = nullptr;
		GIFRegTEX0 TEX0 = {};
		GSVector4i r = {};
		GSVector4i first_read = {};
		u32 write_mask = 0;
		float scale = 0.0f;
		bool rta = false;
		bool cpu_convert_rgb5a1 = false;
		u64 draw = 0;
		u64 transfer = 0;
		u64 frame = 0;
		u32 pitch = 0;
		std::vector<u8> bytes;
	};
	ReadStash m_read_stash;

	/// First reads that a second read of the same target has followed before the next draw, by the
	/// target's address, width and format: a game that clears its frame buffer each frame gets a new
	/// target object each frame, and the pattern belongs to the buffer, not the object.
	struct BurstFirstRead
	{
		u32 bp = 0;
		u32 bw = 0;
		u32 psm = 0;
		GSVector4i r = GSVector4i::zero();
	};
	std::array<BurstFirstRead, 8> m_burst_first_reads = {};
	u32 m_burst_next = 0;
	bool IsBurstFirstRead(const Target* t, const GSVector4i& r) const;
	void SetBurstFirstRead(const Target* t, const GSVector4i& r, bool burst);

	ReadStashStats m_read_stash_stats;
	void StashRead(Target* t);
	bool ServeReadFromStash(Target* t, const GSVector4i& r, u32 write_mask);

	static inline u64 s_generation = 1;
	static inline u64 s_target_generation = 1;

	/// One remembered colour lookup (LookupSourceForDraw). `gen` 0 is empty.
	struct SourceMemo
	{
		u64 gen = 0;
		u64 tex0, texa, clamp;
		GSVector4i r;
		GSVector2i lod;
		u16 flags; ///< MEMO_LOD, MEMO_ANY_RECT (GSTextureCache.cpp)
		u16 page;
		u32 clut_serial;
		Source* src;
		const void* palette_obj;
		GSTexture* palette;
		u32 page_version;
		u32 blocks_dropped; ///< the source's m_blocks_dropped
	};
	std::array<SourceMemo, 512> m_source_memo = {}; ///< 256 sets of two ways
	std::array<u8, 256> m_source_memo_used = {}; ///< the way of each set used last
	/// Whether the lookup of `e` may be taken as remembered; moves the source to the front of its list if so.
	bool SourceMemoHolds(SourceMemo& e, const GIFRegTEX0& TEX0, const GSVector4i& r, u32 pal, u32 serial);

	void InvalidateVideoMemFull(const GSOffset& off, const GSVector4i& r, bool target);
	/// Both generations, the page lists' versions and the number of sources, as one value (check mode).
	u64 SourceListsState() const;
	/// The read stash's validity and every target in list order with its block range, format, valid channels and
	/// number of dirty rectangles, as one value (check mode).
	u64 TargetListsState() const;

	/// An InvalidateVideoMemType call that changed nothing: the target it found (or none) and the fields it read.
	struct TypeMemo
	{
		u64 gen = 0;
		u32 type, bp, psm, fbmsk;
		const Target* t;
		u32 t_psm;
		u8 t_valid;
	};
	std::array<TypeMemo, 4> m_type_memo = {};
	void InvalidateVideoMemTypeFull(int type, u32 bp, u32 write_psm, u32 write_fbmsk, bool dirty_only, TypeMemo* record);

	/// Held pages (MaterialiseHeldPages), and the union of their pages.
	std::vector<HeldWords> m_held;
	std::array<u64, GS_MAX_PAGES / 64> m_held_pages = {};
	u32 m_held_block_lo = ~0u; ///< the held blocks' range, unwrapped (RebuildHeldPages)
	u32 m_held_block_hi = 0;
	HeldStats m_held_stats;
	void HoldPages(Target* t, GSTexture* words, u32 bp, u32 bw, const GSVector4i& rect);
	/// Writes hold `i`'s words into local memory, then drops it.
	void MaterialiseHold(size_t i);
	/// Drops hold `i` without writing it.
	void DropHold(size_t i);
	void RebuildHeldPages();
	bool AnyHeldPage(u32 bp, u32 bw, u32 psm, const GSVector4i& r) const;

	/// The download of a target's pixels for a late read.
	struct LateDownload
	{
		std::unique_ptr<GSDownloadTexture> texture;
		GIFRegTEX0 TEX0;
		GSVector4i r;
		GSVector4i drc;
		u32 write_mask;
		bool cpu_convert_rgb5a1;
	};
	/// A read of the game's (see GSLateReads) whose pixels are still on their way from the GPU. Its bytes are what local
	/// memory held at the read, without them.
	struct LateRead
	{
		GSLateReads::Read read;
		u64 frame = 0;
		std::vector<LateDownload> downloads;
	};

	static constexpr size_t MAX_LATE_READS = 64;
	/// Backends without a real non-blocking completion test (Metal/DX/Null keep the base
	/// Poll()) would never finish one. Wait for it after this many frames, on the GS thread at VSync.
	static constexpr u64 MAX_LATE_READ_FRAMES = 4;
	std::deque<LateRead> m_late_reads;
	bool m_late_read_open = false; ///< the target reads issued now belong to the last of m_late_reads
	bool m_target_read = false; ///< what was read since BeginLateRead() has pixels of a target
	std::unique_ptr<GSLocalMemory> m_late_read_mem; ///< where a finished late read is put together
	std::vector<std::unique_ptr<GSDownloadTexture>> m_late_download_pool;

	Source* CreateSource(const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA, const GIFRegCLAMP& CLAMP, Target* t, int x_offset, int y_offset, const GSVector2i* lod, const GSVector4i* src_range, GSTexture* gpu_clut, SourceRegion region, bool force_temporary = false);

	// FastList iterators remain valid until their own entry is erased.
	struct Preload
	{
		struct Trim
		{
			Target* target;
			GSVector4i valid;
			bool valid_only;
		};
		struct Suffix
		{
			Target* target;
			GSDevice::RecycledTexture texture;
			u32 base;
			int rows;
		};
		std::vector<Suffix> suffixes;
		std::vector<Trim> trims;
		std::vector<FastListIterator<Target*>> retire;
		GSVector2i source_offset = {};
		int consumed_transfer = -1;
		bool was_clear = false;
	};
	void CommitPreload(Target* dst, Source* src, Preload& preload);
	bool CombineAlignedInsideTargets(Target* target, Source* src, const Preload* pending);
	bool PreloadTarget(GIFRegTEX0 TEX0, const GSVector2i& size, const GSVector2i& valid_size, bool is_frame,
		bool preload, bool preserve_target, const GSVector4i draw_rect, Target* dst, GSTextureCache::Source* src, Preload& pending);

	/// Expands a target when the block pointer for a display framebuffer is within another target, but the read offset
	/// plus the height is larger than the current size of the target.
	void ScaleTargetForDisplay(Target* t, const GIFRegTEX0& dispfb, int real_w, int real_h);

	/// Resizes the download texture if needed.
	bool PrepareDownloadTexture(u32 width, u32 height, GSTexture::Format format, std::unique_ptr<GSDownloadTexture>* tex);

	std::optional<HashCacheKey> GetKeyOverOtherLevels(const GIFRegTEXA& TEXA, const u32* clut, const GSVector2i& lod, SourceRegion region);
	HashCacheEntry* LookupHashCache(const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA, bool& paltex, const u32* clut, const GSVector2i* lod, SourceRegion region);
	HashCacheMap::iterator RemoveFromHashCache(HashCacheMap::iterator it);
	void AgeHashCache();

	static void PreloadTexture(const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA, SourceRegion region, GSLocalMemory& mem, bool paltex, GSTexture* tex, u32 level, std::pair<u8, u8>* alpha_minmax);
	static HashType HashTexture(const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA, SourceRegion region);

	// TODO: virtual void Write(Source* s, const GSVector4i& r) = 0;
	// TODO: virtual void Write(Target* t, const GSVector4i& r) = 0;

	Source* CreateMergedSource(GIFRegTEX0 TEX0, GIFRegTEXA TEXA, SourceRegion region, float scale);

	// Used in target lookup functions to determine new sizes of targets.
	struct RescaleHelper
	{
		RescaleHelper(const GSVector2i& size, float scale);
		void CalcRescale(const Target* tgt);
		void SetNewSize(const GSVector2i& new_size, float scale);

		const GSVector2i m_size;
		float m_scale;
		GSVector2i m_new_size{};
		GSVector2i m_new_scaled_size{};
		GSVector4 m_dRect{};
		bool m_clear = true;
	};
public:
	/// Converts one native coordinate to the device grid. Native pixel n owns device pixels
	/// [ceil(n * scale), ceil((n + 1) * scale)), which is where the rasteriser puts it, so the
	/// conversion ceils. This is the one place that rule lives; everything in the cache scales
	/// through it rather than open-coding a multiply that truncates. Also the device size of a
	/// texture whose native size is `native`, since that is a span starting at 0.
	static int ScaleNativeToDevice(int native, float scale);

	/// The device size of a target with this unscaled size.
	static GSVector2i ScaleRenderTargetSize(const GSVector2i& sz, float scale);

	/// A target's unscaled size rounded up so that its device size is exactly scale times it
	/// (GSTargetSizePolicy.h). Unchanged at 1x and above.
	static GSVector2i AlignTargetSize(const GSVector2i& size, float scale)
	{
		return GSVector2i(GSAlignTargetSize(size.x, scale), GSAlignTargetSize(size.y, scale));
	}

	/// The device length of the native span [start, start + length): the difference of its two
	/// edges' device positions. Not ScaleNativeToDevice(length), which is the length of a span
	/// starting at native 0; at a fractional scale the two differ by up to a device pixel.
	static int ScaleNativeSpanToDevice(int start, int length, float scale);

	/// The device rectangles a native w x h move from (sx, sy) to (dx, dy) copies between. Each
	/// starts at its native corner's first owned device pixel. Both have the same size, since a
	/// copy cannot stretch, and that size is the smaller of the two owned spans per axis: at a
	/// fractional scale the source and destination spans can differ by one device pixel, and
	/// taking the larger would read a pixel the source does not own or write one the destination
	/// does not own.
	struct DeviceMove
	{
		GSVector4i src;
		GSVector4i dst;
	};
	static DeviceMove ScaleMoveToDevice(int sx, int sy, int dx, int dy, int w, int h, float scale);

	GSTextureCache();
	~GSTextureCache();

	__fi u64 GetHashCacheMemoryUsage() const { return m_hash_cache_memory_usage; }
	__fi u64 GetHashCacheReplacementMemoryUsage() const { return m_hash_cache_replacement_memory_usage; }
	void TrimUnusedReplacements();
	__fi u64 GetTotalHashCacheMemoryUsage() const { return (m_hash_cache_memory_usage + m_hash_cache_replacement_memory_usage); }
	__fi size_t GetHashCacheEntryCount() const { return m_hash_cache.size(); }
	__fi u64 GetSourceMemoryUsage() const { return m_source_memory_usage; }
	__fi u64 GetTargetMemoryUsage() const { return m_target_memory_usage; }
	__fi const HashMemoStats& GetHashMemoStats() const { return m_hash_memo.stats; }

	/// Verify mode for the hash memo and the write stamps (pcsx2-gsrunner -verify-hash-memo), off by default.
	/// While it is on, every memo hit also hashes the texture afresh and compares, and VerifyWriteStamps()
	/// finds stores into local memory that nothing marked. Neither changes what the renderer does.
	static void SetHashMemoVerify(bool enable);
	static bool IsHashMemoVerify() { return s_hash_memo_verify; }
	static HashMemoVerifyReport GetHashMemoVerifyReport();
	/// Hashes every page of `mem` and reports each page whose bytes changed since the previous call while
	/// its stamp did not, which is a store that was not marked, and each page that does not hold the word
	/// GSLocalMemory::KnownFill() says it does. Call at a frame boundary, on the thread that writes `mem`,
	/// with no writer in flight.
	void VerifyWriteStamps(const GSLocalMemory& mem);

	/// Verify mode for the block hash cache (pcsx2-gsrunner -verify-block-hash), off by default. While on,
	/// every block of a level keyed through the cache is also hashed afresh and compared with the cached
	/// hash, and the key is also made without the cache and must be the same. The memo of texture hashes is
	/// not consulted, so every lookup is checked. Neither changes what the renderer does.
	static void SetBlockHashVerify(bool enable);
	static bool IsBlockHashVerify() { return s_block_hash_verify; }
	static BlockHashVerifyReport GetBlockHashVerifyReport();
	static BlockHashStats GetBlockHashStats();

	/// How much AgeHashCache keeps. Entries unused for 30 frames go regardless; past these limits the oldest
	/// unreferenced entries go first. An entry's memory is its texture's, a replacement or an upscale counted
	/// the same as a texture of the guest's own texels.
	struct HashCacheLimits
	{
		/// Entries are never dropped for memory while there are no more than this many.
		u32 floor_entries = 800;
		/// The most entries kept, whatever they hold. 0 = no limit.
		u32 max_entries = 1600;
		/// The most bytes of textures kept above `floor_entries` entries. 0 = no limit.
		u64 max_bytes = 128ull << 20;
	};
	static void SetHashCacheLimits(const HashCacheLimits& limits);
	static HashCacheLimits GetHashCacheLimits();

	/// The most the hash cache has held at the end of a frame (just before AgeHashCache drops anything), over
	/// every cache of the process, and the same moment's total of the memory the renderer accounts for.
	struct HashCacheStats
	{
		u64 peak_entries = 0;
		u64 peak_bytes = 0; ///< The textures of the entries: GetTotalHashCacheMemoryUsage().
		u64 peak_total_bytes = 0; ///< Targets, sources, hash cache and the device's texture pool.
		u64 frames = 0; ///< Frames sampled.
		u64 sum_bytes = 0; ///< Sum of the per-frame bytes, for the mean.
	};
	static HashCacheStats GetHashCacheStats();

	/// The block hash of `block` of `mem`: of its 256 bytes, hashed now if its hash-dirty bit is set. The cache
	/// is bound to the memory by GSLocalMemory::Id(); a different memory than the last one invalidates it.
	u64 BlockHash(GSLocalMemory& mem, u32 block);
	/// Whether each of `count` blocks hashes to the value beside it, through BlockHash. Stops at the first
	/// that does not; the burst memo checks a recorded draw's keys with it.
	bool BlockHashesMatch(GSLocalMemory& mem, const u32* blocks, const u64* hashes, u32 count);
	/// The hashes of `count` blocks, through BlockHash, into `out`.
	void BlockHashes(GSLocalMemory& mem, const u32* blocks, u64* out, u32 count);
	/// A writer that has just filled `count` whole pages from `first_page` with `word` (and marked them) gives
	/// their blocks the identity of a block of that word, so no lookup reads them to find it. Call after the marks.
	void NoteBlocksFilled(GSLocalMemory& mem, u32 first_page, u32 count, u32 word);

	void Read(Target* t, const GSVector4i& r);
	void Read(Source* t, const GSVector4i& r);
	/// Around the InvalidateLocalMem() of a read for GSLateReads. If the EE does not wait for it, the target reads in
	/// between are only sent off. False: too many are under way.
	bool BeginLateRead(bool wait);
	void EndLateRead(GSLateReads::Read&& read);
	/// Hands the late reads that the GPU has finished to GSLateReads. At a VSync.
	void PublishLateReads();
	/// Drops every late read, under way or finished (mode change, target flush, reset).
	void DiscardLateReads();
	void RemoveAll(bool sources, bool targets, bool hash_cache);
	/// Drops what RemoveAll() keeps from the device: the held words, unwritten, and the shared readback
	/// buffers. For a device that is about to be destroyed.
	void ReleaseKeptDeviceObjects();

	/// Says the renderer has just been reset: the targets are gone and local memory may have been
	/// replaced under them (savestate or GS-dump load), so until a display finds a target to
	/// present, local memory holds the only copy of the picture. A mid-game purge -- a settings
	/// change, a device loss -- does not get this: local memory is untouched there and under the
	/// hardware renderer it is usually stale, so preloading a frame target from it would show a
	/// stale frame instead of nothing.
	void NoteColdStart() { m_no_display_hit_since_purge = true; }
	void ReadbackAll();
	const ReadStashStats& GetReadStashStats() const { return m_read_stash_stats; }
	/// Marks `rect` (format `psm`, width `bw`) of the target dirty in the channels of `rgba`. Returns whether
	/// anything became dirty that was not.
	static bool MarkTargetDirty(Target* target, const GSVector4i& rect, u32 psm, u32 bw, RGBAMask rgba, bool req_linear = false);
	void ResizeTarget(Target* t, GSVector4i rect, u32 tbp, u32 psm, u32 tbw);
	static bool FullRectDirty(Target* target, u32 rgba_mask);
	static bool FullRectDirty(Target* target);
	/// FullRectDirty for dirt of more than one rectangle: the target's own channels are dirty in every pixel of
	/// its valid rectangle, so no pixel of it is newer than local memory.
	static bool DirtCoversTarget(Target* target);
	/// The end of a mark that changed the target's dirt: drops the drawn area once the dirt covers it.
	static void NoteDirtyAdded(Target* target);

	/// The target page index: for each page of unwrapped block space (0 to 2 * GS_MAX_PAGES), how many targets'
	/// block ranges ([TBP0, UnwrappedEndBlock()]) touch it. Every target is in it from its constructor to its
	/// destructor, whether or not it is in a target list, so it can only over-state which targets a write may
	/// reach; Surface's setters keep each target's entry at its current range.
	static void ReindexTarget(Target* t);
	static void UnindexTarget(Target* t);
	/// Whether some target's block range may meet blocks [bp, end_bp] (end_bp unwrapped). False means no
	/// target in either list is in reach of the write, so InvalidateVideoMem's target half has nothing to do.
	static bool TargetsMayReach(u32 bp, u32 end_bp);
	bool CanTranslate(u32 bp, u32 bw, u32 spsm, GSVector4i r, u32 dbp, u32 dpsm, u32 dbw);
	GSVector4i TranslateAlignedRectByPage(u32 tbp, u32 tebp, u32 tbw, u32 tpsm, GSVector4i t_r, u32 sbp, u32 spsm, u32 sbw, GSVector4i src_r, bool is_invalidation = false);
	GSVector4i TranslateAlignedRectByPage(Target* t, u32 sbp, u32 spsm, u32 sbw, GSVector4i src_r, bool is_invalidation = false);
	GSTexture* LookupPaletteSource(u32 CBP, u32 CPSM, u32 CBW, GSVector2i& offset, float* scale, const GSVector2i& size);
	std::shared_ptr<Palette> LookupPaletteObject(const u32* clut, u16 pal, bool need_gs_texture);

	Source* LookupSource(const bool is_color, const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA, const GIFRegCLAMP& CLAMP, const GSVector4i& r, const GSVector2i* lod, const bool possible_shuffle, const bool linear, const GIFRegFRAME& frame, bool req_color = true, bool req_alpha = true);
	Source* LookupDepthSource(const bool is_depth, const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA, const GIFRegCLAMP& CLAMP, const GSVector4i& r, const bool possible_shuffle, const bool linear, const GIFRegFRAME& frame, bool req_color = true, bool req_alpha = true, bool palette = false, bool* failed = nullptr);

	/// The cache's generations. An answer remembered at one value holds while the value stands.
	///  - The source generation moves when the cache changes something that a source lookup which finds its source
	///    in a page list reads, other than the list itself: a source given another texture or format, every source
	///    dropped, held pages, local moves, scratch copies made or materialised, the GPU palette's target drawn and
	///    the burst memo's waiting invalidations. A source leaving a page list moves that page's version instead
	///    (SourceMap::m_page_version), and a source's valid blocks dropped its own m_blocks_dropped. A source joining
	///    a page list moves nothing: it goes in at the front, ahead of a remembered source, and a remembered lookup
	///    walks the sources ahead of its own and is not taken if FindSourceInMap could take one of them first.
	///  - The target generation moves when a target joins or leaves its list or moves to the front of it, is given a
	///    new block range or resized, and when the temporary Z goes: what an InvalidateVideoMemType that changes
	///    nothing reads, but the found target's PSM and valid channels. A target updated from its dirt moves nothing:
	///    the update changes none of those.
	/// The writes behind them go through helpers that move the counter: TargetList, Surface::RangeChanged,
	/// Target::ResizeTexture, InvalidateTemporaryZ; SourceMap::RemoveAt, RemoveAll and ClearBlocks;
	/// SetSourceTexture and ReplaceSourceTexture; HoldPages, DropHold and MaterialiseHold; Move; and the renderer's
	/// scratch copy list, GPU palette and burst memo. gs_texture_memo_tripwire_tests.cpp fails on a direct write
	/// anywhere else.
	static u64 Generation() { return s_generation; }
	static void BumpGeneration() { s_generation++; }
	static u64 TargetGeneration() { return s_target_generation; }
	static void BumpTargetGeneration() { s_target_generation++; }

	/// LookupSource for a colour texture of a draw, remembered. A draw that asks what an earlier draw asked gets the
	/// same source back without the lookup when neither the source generation nor the version of the page list it
	/// was found in has moved since, and the lookup would find that source first in that list and change nothing on
	/// it but its age and its place in the list.
	Source* LookupSourceForDraw(const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA, const GIFRegCLAMP& CLAMP, const GSVector4i& r,
		const GSVector2i* lod, bool possible_shuffle, bool linear, const GIFRegFRAME& frame, bool req_color, bool req_alpha);

	/// What the remembered lookups and invalidations did. Check mode (only the tests set it) runs the full
	/// lookup or invalidation wherever the remembered answer would have been taken, and counts every effect it had
	/// that the remembered answer would have left out.
	struct MemoStats
	{
		u64 lookups, hits;
		u64 miss_rect, miss_page;
		u64 ivm_skips, ivmt_skips;
		u64 checked, pointer_diffs, moved_gen, moved_source, moved_targets, moved_held;
		u64 ivm_checked, ivm_moved, ivmt_checked, ivmt_moved;
	};
	static inline bool s_memo_check = false;
	static inline MemoStats s_memo_stats{};

	Target* FindTargetOverlap(Target* target, int type, int psm);
	bool CombineAlignedInsideTargets(Target* target, GSTextureCache::Source* src = nullptr);

private:
	/// The blocks of local memory one write touched: one bit per block, by block address, in pages of 32. A
	/// block the write covers in all its pixels is in `full`; one it covers in part is in `part`. `pages` lists
	/// the pages with a bit, so the set is emptied page by page.
	struct WrittenBlocks
	{
		std::array<u32, GS_MAX_PAGES> full{};
		std::array<u32, GS_MAX_PAGES> part{};
		std::vector<u16> pages;
	};
	WrittenBlocks m_written;

	/// Finds the blocks the write of `rect` in `off` touches.
	void BuildWrittenBlocks(const GSOffset& off, const GSVector4i& rect);
	/// Marks dirty, in the channels of `rgba`, the blocks of `t` inside `region` (target coordinates) whose
	/// memory the last BuildWrittenBlocks found. Returns whether any bit was new.
	bool MarkWrittenBlocks(Target* t, const GSVector4i& region, RGBAMask rgba);
	bool TryRebaseTargetForOverwrite(Target* target, const GIFRegTEX0& incoming, const GSVector4i& draw_rect,
		const Source* source, const Target* depth, u32 width_page_offset, bool is_shuffle);
	void CommitTargetRebase(Target* target, GSTexture* texture, const GSTargetRebase::Plan& plan);

	Target* ProcessTargetAfterLookup(RescaleHelper& rescaler, Target* dst, GIFRegTEX0 TEX0, const GSVector2i& size, int type,
		bool used, u32 fbmask, bool is_frame, bool preload, bool preserve_rgb = true, bool preserve_alpha = true,
		const GSVector4i draw_rc = GSVector4i::zero(), bool is_shuffle = false, bool possible_clear = false,
		bool preserve_scale = false, GSTextureCache::Source* src = nullptr, GSTextureCache::Target* ds = nullptr, int offset = -1);

public:
	Target* CreateTarget(GIFRegTEX0 TEX0, const GSVector2i& size, const GSVector2i& valid_size, float scale, int type, bool used = true,
		u32 fbmask = 0, bool is_frame = false, bool preload = GSConfig.PreloadFrameWithGSData, bool preserve_target = true,
		const GSVector4i draw_rc = GSVector4i::zero(), GSTextureCache::Source* src = nullptr);

	Target* LookupDisplayTarget(GIFRegTEX0 TEX0, const GSVector2i& size, float scale, bool is_feedback);

	/// `held` is the target of the other type the draw already holds: its depth target for a colour lookup, its
	/// colour target for a depth lookup. The lookup may convert from it but never deletes it.
	/// A null result with *failed set is an error, not a cache miss.
	Target* LookupDrawTarget(GIFRegTEX0 TEX0, const GSVector2i& size, float scale, int type, bool used = true, u32 fbmask = 0,
		bool preload = GSConfig.PreloadFrameWithGSData, bool preserve_rgb = true, bool preserve_alpha = true,
		const GSVector4i draw_rc = GSVector4i::zero(), bool is_shuffle = false, bool possible_clear = false, bool preserve_scale = false, GSTextureCache::Source* src = nullptr, GSTextureCache::Target* held = nullptr, int offset = -1, bool* failed = nullptr);
	/// The target LookupDrawTarget's walk would return from the front of its list with nothing done to the
	/// cache but three writes to that target, or null. See the definition for the conditions.
	Target* FrontDrawTarget(const GIFRegTEX0& TEX0, float scale, int type, bool preserve_target, const GSVector4i& draw_rect) const;
	/// The targets of one list (RenderTarget or DepthStencil), front first. For tests.
	const TargetList& GetDst(int type) const { return m_dst[type]; }
	/// The sources, for tests.
	const std::unordered_set<Source*>& GetSources() const { return m_src.m_surfaces; }
	/// The walk behind LookupDrawTarget.
		Target* LookupDrawTargetWalk(GIFRegTEX0 TEX0, const GSVector2i& size, float scale, int type, bool used, u32 fbmask,
		bool preload, bool preserve_rgb, bool preserve_alpha,
		const GSVector4i draw_rc, bool is_shuffle, bool possible_clear, bool preserve_scale, GSTextureCache::Source* src, GSTextureCache::Target* held, int offset, bool* failed = nullptr);
	/// True if no page the post-draw source walks of InvalidateVideoMem visit holds a source.
	bool NoSourceUnderWrite(const GSOffset& off, const GSVector4i& rect, u32 start_bp, u32 end_bp) const;


	/// Looks up a target in the cache, and only returns it if the BP/BW match exactly.
	Target* GetExactTarget(u32 BP, u32 BW, int type, u32 end_bp);
	Target* GetTargetWithSharedBits(u32 BP, u32 PSM) const;
	Target* FindOverlappingTarget(GSTextureCache::Target* target) const;
	Target* FindOverlappingTarget(u32 BP, u32 end_bp, const Target* ignore = nullptr) const;
	Target* FindOverlappingTarget(u32 BP, u32 BW, u32 PSM, GSVector4i rc) const;

	GSVector2i GetTargetSize(u32 bp, u32 fbw, u32 psm, s32 min_width, s32 min_height, bool can_expand = true);
	bool HasTargetInHeightCache(u32 bp, u32 fbw, u32 psm, u32 max_age = std::numeric_limits<u32>::max(), bool move_front = true);
	/// The height cache's entry for a buffer as (width, height, age, 1), or zero if there is none. For the row check.
	GSVector4i PeekTargetHeight(u32 bp, u32 fbw, u32 psm) const;
	bool Has32BitTarget(u32 bp);

	void InvalidateContainedTargets(u32 start_bp, u32 end_bp, u32 write_psm = PSMCT32, u32 write_bw = 1, u32 fb_mask = 0x00000000, bool ignore_exact = false);
	void InvalidateVideoMemType(int type, u32 bp, u32 write_psm = PSMCT32, u32 write_fbmsk = 0, bool dirty_only = false);
	/// Removes `t` as InvalidateVideoMemType removes the target it finds: with the sources made from it, and with
	/// the dst-matched mark taken off the target of the other type at its block and of its bit depth. Does nothing
	/// when `t` is not in its list.
	void InvalidateTarget(Target* t);
	void InvalidateVideoMemSubTarget(GSTextureCache::Target* rt);
	void RemoveTarget(Target* t);
	void InvalidateVideoMem(const GSOffset& off, const GSVector4i& r, bool target = true);
	bool InvalidateLocalMem(const GSOffset& off, const GSVector4i& r, bool full_flush = false);

	/// Removes any sources which point to the specified target, except `keep`, the source a draw holds: when made from
	/// `t` it stops pointing at `t` and keeps the texture it reads, taking `t`'s when it shares it, so that the draw can
	/// still read it after `t` is deleted.
	void InvalidateSourcesFromTarget(Target* t, Source* keep = nullptr);

	/// Whether `src` reads `t`'s texture in place: the texture is the target's, and the source shares it.
	static bool SourceSharesTargetTexture(const Source* src, const Target* t)
	{
		return src && src->m_texture && src->m_texture == t->m_texture;
	}
	/// When `src` shares `t`'s texture, it takes the texture for its own (no longer direct or shared), and the caller
	/// must not recycle it with `t`. A source with a texture of its own keeps it. Returns whether the texture was taken.
	static bool SourceTakesTargetTexture(Source* src, const Target* t);
	/// Makes the texture `src` shares, which a target owned, the source's own (no longer direct or shared), and moves
	/// its bytes from the targets' count to the sources'.
	static void GiveTextureToSource(Source* src);

	/// True when s is the draw-scoped temporary source that InvalidateTemporarySource() will delete.
	bool IsTemporarySource(const Source* s) const { return s && s == m_temporary_source; }

	/// Removes any sources which point to the same address as a new target.
	void ReplaceSourceTexture(Source* s, GSTexture* new_texture, float new_scale, const GSVector2i& new_unscaled_size,
		HashCacheEntry* hc_entry, bool new_texture_is_shared);

	/// Gives a source another texture of its own, its size and the format it is read in.
	static void SetSourceTexture(Source* s, GSTexture* texture, const GSVector2i& unscaled_size, u32 psm);

	/// Converts single color value to depth using the specified shader expression.
	static float ConvertColorToDepth(u32 c, u32 src_bpp, u32 dst_bpp);

	/// Converts single depth value to colour using the specified shader expression.
	static u32 ConvertDepthToColor(float d, u32 dst_bpp);

	/// Copies RGB channels from depth target to a color target.
	bool CopyRGBFromDepthToColor(Target* dst, Target* depth_src);

	bool Move(u32 SBP, u32 SBW, u32 SPSM, int sx, int sy, u32 DBP, u32 DBW, u32 DPSM, int dx, int dy, int w, int h);
	/// A whole-page PSMZ24 move from a colour target into a depth target (GSDepthFormatMove.h), made on the
	/// GPU. False, with nothing changed, when it is not a move this can make exactly.
	bool MoveColourPagesIntoDepthTarget(u32 SBP, u32 SBW, int sx, int sy, u32 DBP, u32 DBW, int dx, int dy, int w, int h);

	/// Held pages. After MoveColourPagesIntoDepthTarget, local memory under the destination is out of date and
	/// the depth target holds, beside its own texture, the exact words the CPU move would have left there
	/// (HeldWords). Whatever reads local memory over those pages, or writes part of them, calls
	/// one of these first; they write the words into local memory (a synchronous download) and drop the hold.
	/// Everything else about the target -- its texture, its drawn-since-read area -- is what the CPU move
	/// would have left, so the rest of the readback bookkeeping needs nothing new.
	bool HasHeldPages() const { return !m_held.empty(); }
	/// The words `t` holds, if it holds any.
	const HeldWords* HeldBy(const Target* t) const;
	/// A target going away: words it holds stay held, without it.
	void ReleaseHeld(Target* t);
	/// Local memory is being replaced (a hardware reset, a savestate load): the holds are void.
	void DropAllHeld();
	/// Any held page among those `r` covers in the layout (bp, bw, psm).
	void MaterialiseHeldPages(u32 bp, u32 bw, u32 psm, const GSVector4i& r);
	/// Any held page among the blocks listed.
	void MaterialiseHeldBlocks(const u32* blocks, u32 count);
	/// The pages a whole texture reads, every mip level up to `lod` (null: the base level only).
	void MaterialiseHeldTexture(const GIFRegTEX0& TEX0, const GSVector2i* lod);
	void MaterialiseAllHeld();
	/// Before local memory under (off, r) is written: a hold the write replaces in full is dropped without
	/// a download, since nothing would read the words; one it touches in part is materialised first.
	/// `all_low_24` says the write sets the low 24 bits of every word it touches (no masked bits).
	void BeforeLocalMemoryWrite(const GSOffset& off, const GSVector4i& r, bool all_low_24);
	const HeldStats& GetHeldStats() const { return m_held_stats; }

	bool ShuffleMove(u32 BP, u32 BW, u32 PSM, int sx, int sy, int dx, int dy, int w, int h);
	bool PageMove(u32 SBP, u32 DBP, u32 BW, u32 PSM, int sx, int sy, int dx, int dy, int w, int h);
	void CopyPages(Target* src, u32 sbw, u32 src_offset, Target* dst, u32 dbw, u32 dst_offset, u32 num_pages,
		ShaderConvert shader = ShaderConvert::COPY);
	/// Draws the channels a colour target does not hold into it from local memory, which has them, and marks them valid.
	/// A move on the GPU reads whole pixels, and can write a channel in a part of the target only.
	bool LoadMissingChannels(Target* t);
	/// What a move on the GPU into rect of dst changes besides its pixels: that area is valid and newer than local memory,
	/// and the textures made from it are stale. rect is in the target's pixels.
	void NoteMovedInto(Target* dst, const GSVector4i& rect);

	void IncAge();

	static const char* to_string(int type)
	{
		return (type == DepthStencil) ? "Depth" : "Color";
	}

	void AttachPaletteToSource(Source* s, u16 pal, bool need_gs_texture, bool update_alpha_minmax);
	void AttachPaletteToSource(Source* s, GSTexture* gpu_clut);
	SurfaceOffset ComputeSurfaceOffset(const uint32_t bp, const uint32_t bw, const uint32_t psm, const GSVector4i& r, const Target* t);
	SurfaceOffset ComputeSurfaceOffset(const SurfaceOffsetKey& sok);

	/// Invalidates a temporary source, a partial copy only created from the current RT/DS for the current draw.
	void InvalidateTemporarySource();
	void SetTemporaryZ(GSTexture* temp_z);
	GSTexture* GetTemporaryZ();
	TempZAddress GetTemporaryZInfo();
	void SetTemporaryZInfo(u32 address, int offset, int rt_offset, const GSVector2i& size, const TempZLayout& layout, const GSVector4i& area);
	void SetTemporaryZInfo(TempZAddress address_info);
	/// Invalidates a temporary Z, a partial copy only created from the current DS for the current draw when Z is not offset but RT is.
	void InvalidateTemporaryZ();
	/// Gives the temporary depth buffer the size of the depth target. What it holds stays in its place.
	void ResizeTemporaryZ(const Target* ds);
	/// Copies `rect` of the depth target back from the temporary depth buffer, as far as the buffer stands in for it.
	void CopyBackTemporaryZ(Target* ds, const TempZLayout& layout, const GSVector4i& rect);

	/// Injects a texture into the hash cache, by using GSTexture::Swap(), transitively applying to all sources. Ownership of tex is transferred.
	/// generated says it is an upscale made by the texture upscaler rather than a pack texture.
	void InjectHashCacheTexture(const HashCacheKey& key, GSTexture* tex, const std::pair<u8, u8>& alpha_minmax, bool generated,
		u8 first_level = 0);

	/// The unscaled texture for a source whose hash cache texture is a generated upscale, for a draw
	/// that reads texels as colours (GSTexelAddressedDraw.h). It is uploaded from guest memory on
	/// the first call and kept with the hash cache entry. Returns null for any other source, and
	/// when the upload fails. Not valid across a change to the guest's texture or palette: call it
	/// from the draw that looked the source up.
	GSTexture* GetNativeTexture(const Source* s);
};

extern std::unique_ptr<GSTextureCache> g_texture_cache;
