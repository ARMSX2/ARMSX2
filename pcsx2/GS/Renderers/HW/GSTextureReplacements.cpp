// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "common/AlignedMalloc.h"
#include "common/Console.h"
#include "common/HashCombine.h"
#include "common/FileSystem.h"
#include "common/HostSys.h"
#include "common/Path.h"
#include "common/StringUtil.h"
#include "common/ScopedGuard.h"
#include "common/TextureDecompress.h"
#include "common/Threading.h"

#include "Config.h"
#include "GS/GS.h"
#include "Host.h"
#include "Placement/PlacementApplier.h"
#include "IconsFontAwesome.h"
#include "GS/GSExtra.h"
#include "GS/GSLocalMemory.h"
#include "GS/Renderers/Common/GSRenderer.h"
#include "GS/Renderers/HW/GSTextureReplacements.h"
#include "GS/Renderers/HW/GSTextureUpscaleSupport.h"
#include "GS/Renderers/HW/GSTextureUpscaler.h"
#include "VMManager.h"

#include <atomic>
#include <cinttypes>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <functional>
#include <list>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <tuple>
#include <thread>
#include <vector>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#include <os/proc.h>
#endif
#endif

// this is a #define instead of a variable to avoid warnings from non-literal format strings
#define TEXTURE_FILENAME_FORMAT_STRING "%" PRIx64 "-%08x"
#define TEXTURE_FILENAME_CLUT_FORMAT_STRING "%" PRIx64 "-%" PRIx64 "-%08x"
#define TEXTURE_FILENAME_REGION_FORMAT_STRING "%" PRIx64 "-r%ux%u-%08x"
#define TEXTURE_FILENAME_REGION_CLUT_FORMAT_STRING "%" PRIx64 "-%" PRIx64 "-r%ux%u-%08x"
#define TEXTURE_FILENAME_OLD_REGION_FORMAT_STRING "%" PRIx64 "-r%" PRIx64 "-%08x"
#define TEXTURE_FILENAME_OLD_REGION_CLUT_FORMAT_STRING "%" PRIx64 "-%" PRIx64 "-r%" PRIx64 "-%08x"
#define TEXTURE_REPLACEMENT_SUBDIRECTORY_NAME "replacements"
#define TEXTURE_DUMP_SUBDIRECTORY_NAME "dumps"

namespace
{
	struct TextureName // 32 bytes
	{
		u64 TEX0Hash;
		u64 CLUTHash;
		u32 region_width;
		u32 region_height;

		union
		{
			struct
			{
				u32 TEX0_PSM : 6;
				u32 TEX0_TW : 4;
				u32 TEX0_TH : 4;
				u32 unused0 : 1; // was TCC
				u32 TEXA_TA0 : 8;
				u32 TEXA_AEM : 1;
				u32 TEXA_TA1 : 8;
			};
			u32 bits;
		};
		u32 miplevel;

		__fi u32 Width() const { return (region_width ? region_width : (1u << TEX0_TW)); }
		__fi u32 Height() const { return (region_height ? region_height : (1u << TEX0_TH)); }
		__fi bool HasPalette() const { return (GSLocalMemory::m_psm[TEX0_PSM].pal > 0); }
		__fi bool HasRegion() const { return (region_width != 0 || region_height != 0); }

		__fi bool operator==(const TextureName& rhs) const { return BitEqual(*this, rhs); }
		__fi bool operator!=(const TextureName& rhs) const { return !BitEqual(*this, rhs); }
		__fi bool operator<(const TextureName& rhs) const { return (std::memcmp(this, &rhs, sizeof(*this)) < 0); }

		__fi void RemoveUnusedBits()
		{
			// Remove bits which were previously present, but no longer used.
			unused0 = 0;
		}
	};
	static_assert(sizeof(TextureName) == 32, "ReplacementTextureName is expected size");
} // namespace

namespace std
{
	template <>
	struct hash<TextureName>
	{
		std::size_t operator()(const TextureName& val) const
		{
			std::size_t h = 0;
			HashCombine(h, val.TEX0Hash, val.CLUTHash,
				static_cast<u64>(val.region_width) | (static_cast<u64>(val.region_height) << 32),
				static_cast<u64>(val.bits) | (static_cast<u64>(val.miplevel) << 32));
			return h;
		}
	};
} // namespace std

namespace
{
	struct AlignedBufferDeleter
	{
		void operator()(u8* ptr) const { _aligned_free(ptr); }
	};
	using AlignedBuffer = std::unique_ptr<u8, AlignedBufferDeleter>;

	/// One guest level of a texture, read out of GS memory as RGBA8 for the upscaler.
	struct UpscaleSourceLevel
	{
		AlignedBuffer buffer;
		const u8* pixels; // the level's top left texel, inside buffer
		u32 width;
		u32 height;
		u32 pitch;
		size_t bytes;
	};

	/// Everything a worker needs for one texture. It owns its pixels and shares the filters, so it
	/// never touches GS memory or the settings.
	struct UpscaleJob
	{
		TextureName name;
		u32 generation;
		std::shared_ptr<const GSTextureUpscaler::FilterSet> filters;
		std::vector<UpscaleSourceLevel> levels;
		u32 scale; // 2, or 4 for a texture upscaled by two passes of the 2x filter
		u32 cpu_mip_levels; // total levels of a CPU built chain, or 0 for none
	};
} // namespace

namespace GSTextureReplacements
{
	static TextureName CreateTextureName(const GSTextureCache::HashCacheKey& hash, u32 miplevel);
	static GSTextureCache::HashCacheKey HashCacheKeyFromTextureName(const TextureName& tn);
	static std::optional<TextureName> ParseReplacementName(const std::string& filename);
	static std::string GetGameTextureDirectory();
	static std::string GetDumpFilename(const TextureName& name, u32 level);
	template <GSTexture::Format format>
	std::pair<u8, u8> GetBCAlphaMinMax(ReplacementTexture& rtex);
	static void SetReplacementTextureAlphaMinMax(ReplacementTexture& rtex);
	struct WorkReservation;
	static std::optional<ReplacementTexture> LoadReplacementTexture(const std::string& filename,
		bool only_base_image, WorkReservation& work);
	static void QueueAsyncReplacementTextureLoad(const TextureName& name, const std::string& filename, bool mipmap);
	static void ReloadReplacementMap();
	static void PrecacheReplacementTextures();
	static void ClearReplacementTextures();

	static size_t ReplacementTextureBytes(const ReplacementTexture& tex);
	static size_t GetReplacementCacheBudget();
	static const TextureName& GetFileOwner(const TextureName& name);
	static void ResetReplacementCacheLocked();
	static void ResetUpscaleJobsLocked();
	static void DropGeneratedReplacementsLocked();
	static void SetUpscaleMode();
	static void StartUpscaleWorkers();
	static void StopUpscaleWorkers();
	static void UpscaleWorkerEntryPoint();
	static void RunUpscaleJob(UpscaleJob& job);
	static bool ReadUpscaleSourceLevel(const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA,
		const GSTextureCache::SourceRegion& region, GSLocalMemory& mem, UpscaleSourceLevel* level);
	static void BuildUpscaledTexture(const UpscaleJob& job, ReplacementTexture* rtex);
	static void LogUpscaleStats(const char* when);
	static void ResetUpscaleStats();

	static void WorkerThreadEntryPoint();
	static void CancelPendingLoadsAndDumps();
	static void NotifyStartupCompleteForCurrentGame();

	static std::string s_current_serial;

	/// Textures that have been dumped, to save stat() calls.
	static std::unordered_set<TextureName> s_dumped_textures;
	static std::mutex s_dumped_textures_mutex;

	/// Lookup map of texture names to replacements, if they exist.
	static std::unordered_map<TextureName, std::string> s_replacement_texture_filenames;

	/// Names that use the file of another name, and the level they start at in it, see ShareReplacementTexture().
	/// Written under the cache lock.
	static std::unordered_map<TextureName, std::pair<TextureName, u8>> s_replacement_texture_owners;

	/// Lookup map of texture names without CLUT hash, to know when we need to disable paltex.
	static std::unordered_set<TextureName> s_replacement_textures_without_clut_hash;

	// A decoded file can serve multiple names. While any upload is outstanding its pixels are
	// pinned. Only idle entries participate in eviction, even when the file exceeds the budget.
	struct CachedTexture
	{
		ReplacementTexture pixels;
		size_t uploads = 0;
		std::list<TextureName>::iterator position;
	};
	struct ReuseList
	{
		std::list<TextureName> names;
		size_t bytes = 0;
	};
	struct Upload
	{
		TextureName name;
		TextureName owner;
		u8 first_level;
	};

	static std::mutex s_replacement_texture_cache_mutex;
	static std::unordered_map<TextureName, CachedTexture> s_replacement_texture_cache;
	static ReuseList s_pack, s_generated;
	static size_t s_replacement_texture_cache_budget = 0;
	static constexpr size_t MiB = 1024 * 1024;
	static size_t s_upload_bytes = 0;
	static std::deque<Upload> s_async_loaded_textures;
	static std::unordered_set<TextureName> s_pending_async_load_textures;
	static u64 s_load_generation = 0;
	static u64 s_precache_generation = 0;
	struct DeferredLoad
	{
		TextureName name;
		bool mipmap;
	};
	static std::deque<DeferredLoad> s_deferred_loads;
	static std::atomic<size_t> s_work_bytes{0};

	/// Loader/dumper thread.
	static std::thread s_worker_thread;
	static std::mutex s_worker_thread_mutex;
	static std::condition_variable s_worker_thread_cv;
	static std::deque<std::pair<std::function<void()>, bool>> s_worker_thread_queue;
	static bool s_worker_thread_running = false;

	/// Set while the worker runs a job it has taken off the queue.
	static bool s_worker_thread_busy = false;

	// Texture upscaling state. Lock order: s_replacement_texture_cache_mutex, then s_worker_thread_mutex or
	// s_upscale_mutex (those two are never held together). Workers hold s_upscale_mutex only to
	// take a job and never while taking the cache mutex.

	/// Bumped, with the cache mutex held, whenever generated results or queued jobs stop being
	/// valid. A job remembers the value it was queued under and keeps its result only if it still
	/// matches when the cache mutex is taken to store it.
	static std::atomic<u32> s_upscale_generation{0};

	/// The loaded filters and whether they are usable. Written with the cache mutex held; the
	/// atomic is the cheap check made on every texture lookup.
	static std::shared_ptr<const GSTextureUpscaler::FilterSet> s_upscale_filters;
	static std::atomic<bool> s_upscale_ready{false};

	/// The 4x mode is on, so textures up to GSTextureUpscaleSupport::MAX_4X_SOURCE_SIZE are
	/// upscaled by 4 instead of 2. Set with the filters.
	static std::atomic<bool> s_upscale_four_x{false};

	/// Names of textures with an upscale job queued or running (cache mutex). Kept apart from
	/// s_pending_async_load_textures so a mode change can drop these without touching pack loads.
	static std::unordered_set<TextureName> s_pending_upscale_textures;

	// A few hundred queued jobs of ordinary textures is a few tens of MB, but a queue full of
	// 1024x1024 ones would not be, so the queue is capped on bytes as well as on count.
	static constexpr size_t UPSCALE_QUEUE_MAX_JOBS = 256;
	static constexpr size_t UPSCALE_QUEUE_MAX_BYTES = static_cast<size_t>(128) * 1024 * 1024;

	static std::mutex s_upscale_mutex;
	static std::condition_variable s_upscale_cv;
	static GSTextureUpscaleSupport::BoundedLifoQueue<UpscaleJob> s_upscale_queue(UPSCALE_QUEUE_MAX_JOBS, UPSCALE_QUEUE_MAX_BYTES);
	static std::vector<std::thread> s_upscale_threads;
	static bool s_upscale_stop = false;

	static std::atomic<u64> s_upscale_stat_queued{0};
	static std::atomic<u64> s_upscale_stat_queued_4x{0};
	static std::atomic<u64> s_upscale_stat_upscaled{0};
	static std::atomic<u64> s_upscale_stat_injected{0};
	static std::atomic<u64> s_upscale_stat_cache_hits{0};
	static std::atomic<u64> s_upscale_stat_dropped{0};
	static std::atomic<u64> s_upscale_stat_failed{0};
	static std::atomic<u64> s_upscale_stat_skipped_size{0};
	static std::atomic<u64> s_upscale_stat_guest_mip_jobs{0};
	static std::atomic<u64> s_upscale_stat_cpu_mip_jobs{0};
	static std::atomic<u64> s_upscale_stat_cpu_ns{0};
	static std::atomic<u64> s_upscale_stat_native_draws{0};
}; // namespace GSTextureReplacements

size_t GSTextureReplacements::ReplacementTextureBytes(const ReplacementTexture& tex)
{
	size_t bytes = tex.data.capacity();
	for (const ReplacementTexture::MipData& mip : tex.mips)
		bytes += mip.data.capacity();
	return bytes;
}

size_t GSTextureReplacements::GetReplacementCacheBudget()
{
	if (s_replacement_texture_cache_budget != 0)
		return s_replacement_texture_cache_budget;

	// Keep the physical ceiling for desktop packs. Android streams demand beyond a smaller
	// working set, leaving space for the emulator, other apps and graphics allocations.
	constexpr size_t RESERVE = static_cast<size_t>(2560) * 1024 * 1024; // 2.5 GB for everything else
	constexpr size_t MIN_BUDGET = static_cast<size_t>(192) * 1024 * 1024;
	const u64 physical = GetPhysicalMemory();

	size_t budget = MIN_BUDGET;
	if (physical > RESERVE)
		budget = static_cast<size_t>(physical) - RESERVE;
#if defined(__ANDROID__)
	budget = std::min(budget, 512 * MiB);
#elif defined(__APPLE__) && TARGET_OS_IPHONE
	// iOS kills an app long before physical RAM runs out, and every replacement on screen is held
	// twice in shared memory, here and as a GPU texture, so take half of what the app may still use.
	const size_t available = os_proc_available_memory();
	if (available != 0)
		budget = available / 2;
#endif
	if (budget < MIN_BUDGET)
		budget = MIN_BUDGET;

	s_replacement_texture_cache_budget = budget;
	Console.WriteLnFmt("Texture replacements: cache budget {} MB (physical RAM {} MB).",
		budget / 1048576, physical / 1048576);
	return budget;
}

namespace GSTextureReplacements
{
	static ReuseList& ReuseFor(const CachedTexture& entry)
	{
		return entry.pixels.generated ? s_generated : s_pack;
	}

	static void TouchLocked(CachedTexture& entry)
	{
		if (!entry.uploads)
		{
			auto& names = ReuseFor(entry).names;
			names.splice(names.end(), names, entry.position);
		}
	}

	static void TrimLocked(ReuseList& reuse, size_t target, std::vector<ReplacementTexture>* retired = nullptr)
	{
		while (reuse.bytes > target && !reuse.names.empty())
		{
			auto it = s_replacement_texture_cache.find(reuse.names.front());
			reuse.bytes -= ReplacementTextureBytes(it->second.pixels);
			if (retired)
				retired->push_back(std::move(it->second.pixels));
			s_replacement_texture_cache.erase(it);
			reuse.names.pop_front();
		}
	}

	// Called once for a newly decoded idle texture, or when the last upload releases it.
	static void RetainLocked(const TextureName& owner, CachedTexture& entry)
	{
		ReuseList& reuse = ReuseFor(entry);
		const size_t budget = GetReplacementCacheBudget();
		const size_t spare = budget > s_pack.bytes ? budget - s_pack.bytes : 0;
		const size_t limit = entry.pixels.generated ? std::min(128 * MiB, spare) : budget;
		const size_t bytes = ReplacementTextureBytes(entry.pixels);
		if (bytes > limit)
		{
			s_replacement_texture_cache.erase(owner);
			return;
		}
		TrimLocked(reuse, limit - bytes);
		if (!entry.pixels.generated)
			TrimLocked(s_generated, budget - bytes - reuse.bytes);
		reuse.bytes += bytes;
		reuse.names.push_back(owner);
		entry.position = std::prev(reuse.names.end());
	}

	static u8 FirstLevelLocked(const TextureName& name)
	{
		const auto alias = s_replacement_texture_owners.find(name);
		return alias == s_replacement_texture_owners.end() ? 0 : alias->second.second;
	}

	static void QueueUploadLocked(const TextureName& name, const TextureName& owner, u8 first_level,
		ReplacementTexture* decoded)
	{
		auto [it, fresh] = s_replacement_texture_cache.try_emplace(owner);
		CachedTexture& entry = it->second;
		if (fresh)
		{
			pxAssert(decoded);
			entry.pixels = std::move(*decoded);
		}
		if (entry.uploads++ == 0)
		{
			const size_t bytes = ReplacementTextureBytes(entry.pixels);
			if (!fresh)
			{
				ReuseList& reuse = ReuseFor(entry);
				reuse.names.erase(entry.position);
				reuse.bytes -= bytes;
			}
			s_upload_bytes += bytes;
		}
		s_async_loaded_textures.push_back({name, owner, first_level});
	}

#ifdef __ANDROID__
	using Clock = std::chrono::steady_clock;
	static Clock::time_point s_sampled;
	static GrowthBudget s_growth;
	static bool s_trim_gpu = false;

	static void RefreshMemoryLocked(std::unique_lock<std::mutex>& lock)
	{
		const auto now = Clock::now();
		if (now - s_sampled < std::chrono::milliseconds(250) && s_growth.granted - s_growth.sampled < 64 * MiB)
			return;
		const size_t working = s_work_bytes.load(std::memory_order_relaxed);
		const size_t before = s_growth.granted;
		lock.unlock();
		const size_t available = GetAvailablePhysicalMemory();
		lock.lock();
		if (now <= s_sampled)
			return;

		s_sampled = now;
		const bool pressure = s_growth.pressure;
		s_growth.Refresh(available, working, before);
		if (!pressure && s_growth.pressure && available)
		{
			++s_precache_generation;
			s_trim_gpu = true;
			std::vector<ReplacementTexture> retired;
			TrimLocked(s_generated, 0, &retired);
			TrimLocked(s_pack, 0, &retired);
			lock.unlock();
			retired.clear();
			lock.lock();
		}
	}
#endif

	static bool CanUploadLocked(const ReplacementTexture& tex)
	{
#ifdef __ANDROID__
		// Allow for a new image and a dedicated staging copy. Pool reuse may need less.
		// Don't refund on Recycle: the driver may still own both until the fence passes.
		return s_growth.Spend(2 * ReplacementTextureBytes(tex), false);
#else
		return true;
#endif
	}

	struct WorkReservation
	{
		size_t bytes = 0;
		bool speculative = false;
		bool deferred = false;

		WorkReservation() = default;
		WorkReservation(const WorkReservation&) = delete;
		WorkReservation& operator=(const WorkReservation&) = delete;

		~WorkReservation()
		{
			if (bytes)
				s_work_bytes.fetch_sub(bytes, std::memory_order_relaxed);
		}

		bool Reserve(size_t cost)
		{
			std::unique_lock lock(s_replacement_texture_cache_mutex);
#ifdef __ANDROID__
			RefreshMemoryLocked(lock);
			if (speculative && cost > 256 * MiB - std::min(s_pack.bytes, 256 * MiB))
			{
				deferred = true;
				return false;
			}
#endif
			// One oversize file is allowed in an empty queue. A demand load which cannot fit
			// waits for a later frame without blocking either the worker or the renderer.
			const size_t limit = 128 * MiB;
			const size_t pending = s_upload_bytes + s_work_bytes.load(std::memory_order_relaxed);
			deferred = pending && (pending >= limit || cost > limit - pending);
#ifdef __ANDROID__
			// Leave room for upload of a single large image before committing to its decode.
			if (!deferred)
				deferred = (!speculative && cost > s_growth.credit / 3) || !s_growth.Spend(cost, speculative);
#endif
			if (deferred)
				return false;
			bytes = cost;
			s_work_bytes.fetch_add(bytes, std::memory_order_relaxed);
			return true;
		}
	};
}

void GSTextureReplacements::ResetReplacementCacheLocked()
{
	s_replacement_texture_cache.clear();
	s_pack = {};
	s_generated = {};
	s_upload_bytes = 0;
	s_async_loaded_textures.clear();
	s_pending_async_load_textures.clear();
	s_deferred_loads.clear();
	++s_load_generation;
	++s_precache_generation;
}

TextureName GSTextureReplacements::CreateTextureName(const GSTextureCache::HashCacheKey& hash, u32 miplevel)
{
	TextureName name;
	name.bits = 0;
	name.TEX0_PSM = hash.TEX0.PSM;
	name.TEX0_TW = hash.TEX0.TW;
	name.TEX0_TH = hash.TEX0.TH;
	name.TEXA_TA0 = hash.TEXA.TA0;
	name.TEXA_AEM = hash.TEXA.AEM;
	name.TEXA_TA1 = hash.TEXA.TA1;
	name.TEX0Hash = hash.TEX0Hash;
	name.CLUTHash = name.HasPalette() ? hash.CLUTHash : 0;
	name.miplevel = miplevel;
	name.region_width = hash.region_width;
	name.region_height = hash.region_height;
	return name;
}

GSTextureCache::HashCacheKey GSTextureReplacements::HashCacheKeyFromTextureName(const TextureName& tn)
{
	const GSLocalMemory::psm_t& psm_s = GSLocalMemory::m_psm[tn.TEX0_PSM];
	GSTextureCache::HashCacheKey key = {};
	key.TEX0.PSM = tn.TEX0_PSM;
	key.TEX0.TW = tn.TEX0_TW;
	key.TEX0.TH = tn.TEX0_TH;
	if (psm_s.pal == 0 && psm_s.fmt > 0)
	{
		key.TEXA.TA0 = tn.TEXA_TA0;
		key.TEXA.AEM = tn.TEXA_AEM;
		key.TEXA.TA1 = tn.TEXA_TA1;
	}
	key.TEX0Hash = tn.TEX0Hash;
	key.CLUTHash = tn.HasPalette() ? tn.CLUTHash : 0;
	key.region_width = tn.region_width;
	key.region_height = tn.region_height;
	return key;
}

std::optional<TextureName> GSTextureReplacements::ParseReplacementName(const std::string& filename)
{
	TextureName ret;
	ret.miplevel = 0;

	GSTextureCache::SourceRegion full_region;

	char extension_dot;
	if (std::sscanf(filename.c_str(), TEXTURE_FILENAME_REGION_CLUT_FORMAT_STRING "%c", &ret.TEX0Hash, &ret.CLUTHash,
			&ret.region_width, &ret.region_height, &ret.bits, &extension_dot) == 6 &&
		extension_dot == '.')
	{
		ret.RemoveUnusedBits();
		return ret;
	}

	if (std::sscanf(filename.c_str(), TEXTURE_FILENAME_REGION_FORMAT_STRING "%c", &ret.TEX0Hash,
			&ret.region_width, &ret.region_height, &ret.bits, &extension_dot) == 5 &&
		extension_dot == '.')
	{
		ret.RemoveUnusedBits();
		ret.CLUTHash = 0;
		return ret;
	}

	// Allow loading of dumped textures from older versions that included the full region bits.
	if (std::sscanf(filename.c_str(), TEXTURE_FILENAME_OLD_REGION_CLUT_FORMAT_STRING "%c", &ret.TEX0Hash, &ret.CLUTHash,
			&full_region.bits, &ret.bits, &extension_dot) == 5 &&
		extension_dot == '.')
	{
		ret.RemoveUnusedBits();
		ret.region_width = static_cast<u32>(full_region.GetWidth());
		ret.region_height = static_cast<u32>(full_region.GetHeight());
		return ret;
	}

	if (std::sscanf(filename.c_str(), TEXTURE_FILENAME_OLD_REGION_FORMAT_STRING "%c", &ret.TEX0Hash, &full_region.bits,
			&ret.bits, &extension_dot) == 4 &&
		extension_dot == '.')
	{
		ret.RemoveUnusedBits();
		ret.CLUTHash = 0;
		ret.region_width = static_cast<u32>(full_region.GetWidth());
		ret.region_height = static_cast<u32>(full_region.GetHeight());
		return ret;
	}

	ret.region_width = 0;
	ret.region_height = 0;

	if (std::sscanf(filename.c_str(), TEXTURE_FILENAME_CLUT_FORMAT_STRING "%c", &ret.TEX0Hash, &ret.CLUTHash, &ret.bits,
			&extension_dot) == 4 &&
		extension_dot == '.')
	{
		ret.RemoveUnusedBits();
		return ret;
	}

	if (std::sscanf(filename.c_str(), TEXTURE_FILENAME_FORMAT_STRING "%c", &ret.TEX0Hash, &ret.bits, &extension_dot) ==
			3 &&
		extension_dot == '.')
	{
		ret.RemoveUnusedBits();
		ret.CLUTHash = 0;
		return ret;
	}

	return std::nullopt;
}

std::string GSTextureReplacements::GetGameTextureDirectory()
{
	return Path::Combine(EmuFolders::Textures, s_current_serial);
}

std::string GSTextureReplacements::GetDumpFilename(const TextureName& name, u32 level)
{
	std::string ret;
	if (s_current_serial.empty())
		return ret;

	const std::string game_dir(GetGameTextureDirectory());
	const std::string game_subdir(Path::Combine(game_dir, TEXTURE_DUMP_SUBDIRECTORY_NAME));

	if (!FileSystem::DirectoryExists(game_subdir.c_str()))
	{
		// create both dumps and replacements
		if (!FileSystem::CreateDirectoryPath(game_dir.c_str(), false) ||
			!FileSystem::EnsureDirectoryExists(game_subdir.c_str(), false) ||
			!FileSystem::EnsureDirectoryExists(Path::Combine(game_dir, TEXTURE_REPLACEMENT_SUBDIRECTORY_NAME).c_str(), false))
		{
			// if it fails to create, we're not going to be able to use it anyway
			return ret;
		}
	}

	std::string filename;
	if (name.HasRegion())
	{
		if (name.HasPalette())
		{
			filename = (level > 0)
				? StringUtil::StdStringFromFormat(TEXTURE_FILENAME_REGION_CLUT_FORMAT_STRING "-mip%u.png",
					name.TEX0Hash, name.CLUTHash, name.region_width, name.region_height, name.bits, level)
				: StringUtil::StdStringFromFormat(TEXTURE_FILENAME_REGION_CLUT_FORMAT_STRING ".png",
					name.TEX0Hash, name.CLUTHash, name.region_width, name.region_height, name.bits);
		}
		else
		{
			filename = (level > 0)
				? StringUtil::StdStringFromFormat(TEXTURE_FILENAME_REGION_FORMAT_STRING "-mip%u.png",
					name.TEX0Hash, name.region_width, name.region_height, name.bits, level)
				: StringUtil::StdStringFromFormat(TEXTURE_FILENAME_REGION_FORMAT_STRING ".png",
					name.TEX0Hash, name.region_width, name.region_height, name.bits);
		}
	}
	else
	{
		if (name.HasPalette())
		{
			filename = (level > 0)
				? StringUtil::StdStringFromFormat(TEXTURE_FILENAME_CLUT_FORMAT_STRING "-mip%u.png",
				                                  name.TEX0Hash, name.CLUTHash, name.bits, level)
				: StringUtil::StdStringFromFormat(TEXTURE_FILENAME_CLUT_FORMAT_STRING ".png",
				                                  name.TEX0Hash, name.CLUTHash, name.bits);
		}
		else
		{
			filename = (level > 0)
				? StringUtil::StdStringFromFormat(TEXTURE_FILENAME_FORMAT_STRING "-mip%u.png",
				                                  name.TEX0Hash, name.bits, level)
				: StringUtil::StdStringFromFormat(TEXTURE_FILENAME_FORMAT_STRING ".png",
				                                  name.TEX0Hash, name.bits);
		}
	}

	ret = Path::Combine(game_subdir, filename);

	return ret;
}

void GSTextureReplacements::Initialize()
{
	s_current_serial = VMManager::GetDiscSerial();

	if (GSConfig.DumpReplaceableTextures || GSConfig.LoadTextureReplacements)
		StartWorkerThread();

	ReloadReplacementMap();

	if (GSConfig.TextureUpscale != GSTextureUpscaleMode::Off)
		SetUpscaleMode();
}

void GSTextureReplacements::GameChanged()
{
	std::string new_serial = VMManager::GetDiscSerial();
	if (s_current_serial == new_serial)
		return;

	s_current_serial = std::move(new_serial);
	ReloadReplacementMap();
	ClearDumpedTextureList();
}

/// If the given file exists in the given directory, but with a different case than the original file, write its path to `*output` and return true.
static bool GetWrongCasePath(std::string* output, const char* dir, std::string_view file, FileSystem::FindResultsArray* reuseme)
{
	if (FileSystem::FindFiles(dir, "*", FILESYSTEM_FIND_FOLDERS | FILESYSTEM_FIND_HIDDEN_FILES, reuseme))
	{
		for (const FILESYSTEM_FIND_DATA& fd : *reuseme)
		{
			std::string_view name = Path::GetFileName(fd.FileName);
			if (name.size() != file.size())
				continue;
			if (0 == strncmp(name.data(), file.data(), name.size()))
				continue;
			if (0 == StringUtil::Strncasecmp(name.data(), file.data(), name.size()))
			{
				*output = fd.FileName;
				return true;
			}
		}
	}
	return false;
}

void GSTextureReplacements::ReloadReplacementMap()
{
	// The back thread's texture cache looks replacements up in these maps while it draws.
	GSDrainBackQueue();

	SyncWorkerThread();
	ScopedGuard startup_complete_guard([]() { NotifyStartupCompleteForCurrentGame(); });

	// clear out the caches
	{
		s_replacement_texture_filenames.clear();
		s_replacement_textures_without_clut_hash.clear();

		std::unique_lock<std::mutex> lock(s_replacement_texture_cache_mutex);
		s_replacement_texture_owners.clear();
		ResetReplacementCacheLocked();
		ResetUpscaleJobsLocked();
	}

	// can't replace bios textures.
	if (s_current_serial.empty() || !GSConfig.LoadTextureReplacements)
	{
		// Say why, rather than returning silently — "off" and "no serial yet" are the two
		// most common reasons a pack appears to do nothing (see the summary log below).
		if (!s_current_serial.empty() && !GSConfig.LoadTextureReplacements)
			Console.WriteLnFmt("Texture replacements: disabled (LoadTextureReplacements off) for {}", s_current_serial);
		return;
	}

	const std::string texture_dir = GetGameTextureDirectory();
	const std::string replacement_dir(Path::Combine(texture_dir, TEXTURE_REPLACEMENT_SUBDIRECTORY_NAME));

	FileSystem::FindResultsArray files;

	// For some reason texture pack authors think it's a good idea to rename the replacements directory to something with the wrong case...
	std::string wrong_case_path;
	const std::string* right_case_path = nullptr;
	if (GetWrongCasePath(&wrong_case_path, EmuFolders::Textures.c_str(), s_current_serial, &files))
		right_case_path = &texture_dir;
	else if (GetWrongCasePath(&wrong_case_path, texture_dir.c_str(), TEXTURE_REPLACEMENT_SUBDIRECTORY_NAME, &files))
		right_case_path = &replacement_dir;
	if (right_case_path)
	{
		Host::AddKeyedOSDMessage("TextureReplacementDirCaseMismatch",
			fmt::format(TRANSLATE_FS("TextureReplacement", "Texture replacement directory {} will not work on case sensitive filesystems.\n"
			                                               "Rename it to {} to remove this warning."),
			            wrong_case_path, *right_case_path),
			Host::OSD_WARNING_DURATION);
	}

	if (!FileSystem::FindFiles(replacement_dir.c_str(), "*", FILESYSTEM_FIND_FILES | FILESYSTEM_FIND_HIDDEN_FILES | FILESYSTEM_FIND_RECURSIVE, &files))
		return;

	std::string filename;
	for (FILESYSTEM_FIND_DATA& fd : files)
	{
		// file format we can handle?
		filename = Path::GetFileName(fd.FileName);
		if (!GetLoader(filename))
			continue;

		// parse the name if it's valid
		std::optional<TextureName> name = ParseReplacementName(filename);
		if (!name.has_value())
			continue;

		DbgCon.WriteLn("Found %ux%u replacement '%.*s'", name->Width(), name->Height(), static_cast<int>(filename.size()), filename.data());
		s_replacement_texture_filenames.emplace(name.value(), std::move(fd.FileName));

		// zero out the CLUT hash, because we need this for checking if there's any replacements with this hash when using paltex
		name->CLUTHash = 0;
		s_replacement_textures_without_clut_hash.insert(name.value());
	}

	// "indexed", not "loaded": this count only proves filename discovery + name parsing.
	// It says nothing about whether any texture was looked up, decoded, or uploaded — those
	// are separate stages that fail independently and silently. Every quiet path out of this
	// function looks identical from outside (feature off, wrong serial, empty folder,
	// unparseable names), so print the count AND the exact directory scanned: a zero here
	// with a path that doesn't match the user's pack folder is the whole diagnosis.
	Console.WriteLnFmt("Texture replacements: {} indexed for '{}' (scanned {})",
		s_replacement_texture_filenames.size(), s_current_serial, replacement_dir);

	if (!s_replacement_texture_filenames.empty())
	{
		if (GSConfig.PrecacheTextureReplacements)
			PrecacheReplacementTextures();

		// log a warning when paltex is on and preloading is off, since we'll be disabling paltex
		if (GSConfig.GPUPaletteConversion && GSConfig.TexturePreloading != TexturePreloadingLevel::Full)
		{
			Console.Warning("Replacement textures were found, and GPU palette conversion is enabled without full preloading.");
			Console.Warning("Palette textures will be disabled. Please enable full preloading or disable GPU palette conversion.");
		}
	}
}

void GSTextureReplacements::ReloadPack()
{
	if (!g_gs_renderer || !GSIsHardwareRenderer())
		return;

	ReloadReplacementMap();
	g_gs_renderer->PurgeTextureCache(true, false, true);
}

void GSTextureReplacements::NotifyStartupCompleteForCurrentGame()
{
	const std::string serial = s_current_serial;
	if (serial.empty() || serial != VMManager::GetDiscSerial())
		return;

	// Without precaching there is no finite startup decode phase: replacement images are
	// intentionally loaded on demand. In that configuration, indexing the active game's
	// replacement map is the complete startup boundary.
	if (!GSConfig.LoadTextureReplacements || !GSConfig.PrecacheTextureReplacements ||
		s_replacement_texture_filenames.empty())
	{
		VMManager::NotifyTextureReplacementStartupComplete();
		return;
	}

	// PrecacheNext queues its continuation before this barrier, including when a pack must stream.
	// The serial check prevents a stale barrier from completing readiness after a disc
	// change or a replacement-map reload for another game.
	QueueWorkerThreadItem([serial]() {
		if (serial == VMManager::GetDiscSerial())
			VMManager::NotifyTextureReplacementStartupComplete();
	}, false);
}

void GSTextureReplacements::UpdateConfig(Pcsx2Config::GSOptions& old_config)
{
	// get rid of worker thread if it's no longer needed
	if (s_worker_thread_running && !GSConfig.DumpReplaceableTextures && !GSConfig.LoadTextureReplacements)
		StopWorkerThread();
	if (!s_worker_thread_running && (GSConfig.DumpReplaceableTextures || GSConfig.LoadTextureReplacements))
		StartWorkerThread();

	if ((!GSConfig.DumpReplaceableTextures && old_config.DumpReplaceableTextures) ||
		(!GSConfig.LoadTextureReplacements && old_config.LoadTextureReplacements))
	{
		CancelPendingLoadsAndDumps();
	}

	if (GSConfig.LoadTextureReplacements && !old_config.LoadTextureReplacements)
		ReloadReplacementMap();
	else if (!GSConfig.LoadTextureReplacements && old_config.LoadTextureReplacements)
		ClearReplacementTextures();

	if (!GSConfig.DumpReplaceableTextures && old_config.DumpReplaceableTextures)
		ClearDumpedTextureList();

	if (GSConfig.LoadTextureReplacements && old_config.LoadTextureReplacements &&
		GSConfig.PrecacheTextureReplacements != old_config.PrecacheTextureReplacements)
	{
		if (GSConfig.PrecacheTextureReplacements)
			PrecacheReplacementTextures();
		else
		{
			std::unique_lock lock(s_replacement_texture_cache_mutex);
			++s_precache_generation;
		}
	}

	if (GSConfig.TextureUpscale != old_config.TextureUpscale)
	{
		SetUpscaleMode();
	}
	else if (s_upscale_ready.load(std::memory_order_relaxed) &&
			 (GSConfig.HWMipmap != old_config.HWMipmap || GSConfig.TriFilter != old_config.TriFilter))
	{
		// Whether a texture carries guest mips, or gets a generated chain, follows these two, so
		// results built under the old values no longer match what the renderer asks for.
		std::unique_lock<std::mutex> lock(s_replacement_texture_cache_mutex);
		ResetUpscaleJobsLocked();
		DropGeneratedReplacementsLocked();
	}
}

void GSTextureReplacements::Shutdown()
{
	StopWorkerThread();

	// The workers use the cache, the pending set and the filters, so they have to be gone before
	// ClearReplacementTextures drops those. A result in the cache goes with it.
	StopUpscaleWorkers();
	LogUpscaleStats("shutdown");
	ResetUpscaleStats();
	{
		std::unique_lock<std::mutex> lock(s_replacement_texture_cache_mutex);
		s_upscale_ready.store(false, std::memory_order_relaxed);
		s_upscale_four_x.store(false, std::memory_order_relaxed);
		s_upscale_filters.reset();
	}

	std::string().swap(s_current_serial);
	ClearReplacementTextures();
	ClearDumpedTextureList();
}

u32 GSTextureReplacements::CalcMipmapLevelsForReplacement(u32 width, u32 height)
{
	return static_cast<u32>(std::log2(std::max(width, height))) + 1u;
}

bool GSTextureReplacements::HasAnyReplacementTextures()
{
	return !s_replacement_texture_filenames.empty();
}

bool GSTextureReplacements::HasReplacementTextureWithOtherPalette(const GSTextureCache::HashCacheKey& hash)
{
	const TextureName name(CreateTextureName(hash.WithRemovedCLUTHash(), 0));
	return s_replacement_textures_without_clut_hash.find(name) != s_replacement_textures_without_clut_hash.end();
}

const TextureName& GSTextureReplacements::GetFileOwner(const TextureName& name)
{
	const auto it = s_replacement_texture_owners.find(name);
	return (it != s_replacement_texture_owners.end()) ? it->second.first : name;
}

bool GSTextureReplacements::ShareReplacementTexture(const GSTextureCache::HashCacheKey& hash,
	const GSTextureCache::HashCacheKey& other, u8 first_level)
{
	const TextureName name(CreateTextureName(hash, 0));
	const TextureName owner(GetFileOwner(CreateTextureName(other, 0)));
	if (s_replacement_texture_filenames.contains(name))
		return false;
	if (!s_replacement_texture_filenames.contains(owner))
		return s_replacement_texture_owners.contains(name);

	// Levels that change every frame give a new name each time.
	std::unique_lock<std::mutex> lock(s_replacement_texture_cache_mutex);
	if (s_replacement_texture_owners.size() >= 65536 && s_pending_async_load_textures.empty())
		s_replacement_texture_owners.clear();
	s_replacement_texture_owners.insert_or_assign(name, std::make_pair(owner, first_level));
	return true;
}

GSTexture* GSTextureReplacements::LookupReplacementTexture(const GSTextureCache::HashCacheKey& hash, bool mipmap,
	bool* pending, std::pair<u8, u8>* alpha_minmax)
{
	const TextureName name(CreateTextureName(hash, 0));
	const TextureName& owner = GetFileOwner(name);
	*pending = false;

	// replacement for this name exists?
	auto fnit = s_replacement_texture_filenames.find(owner);
	if (fnit == s_replacement_texture_filenames.end())
		return nullptr;

	// try the full cache first, to avoid reloading from disk
	{
		std::unique_lock<std::mutex> lock(s_replacement_texture_cache_mutex);
		auto it = s_replacement_texture_cache.find(owner);
		if (it != s_replacement_texture_cache.end())
		{
			if (s_pending_async_load_textures.contains(name) || !CanUploadLocked(it->second.pixels))
			{
				if (s_pending_async_load_textures.insert(name).second)
					QueueUploadLocked(name, owner, FirstLevelLocked(name), nullptr);
				*pending = true;
				return nullptr;
			}
			TouchLocked(it->second);
			*alpha_minmax = it->second.pixels.alpha_minmax;
			return CreateReplacementTexture(it->second.pixels);
		}
	}

	// load asynchronously?
	if (GSConfig.LoadTextureReplacementsAsync)
	{
		// replacement will be injected into the TC later on
		std::unique_lock<std::mutex> lock(s_replacement_texture_cache_mutex);
		QueueAsyncReplacementTextureLoad(name, fnit->second, mipmap);

		*pending = true;
		return nullptr;
	}
	else
	{
		// synchronous load
		WorkReservation work;
		auto replacement = LoadReplacementTexture(fnit->second, !mipmap, work);
		if (!replacement)
		{
			if (work.deferred)
			{
				std::unique_lock lock(s_replacement_texture_cache_mutex);
				QueueAsyncReplacementTextureLoad(name, fnit->second, mipmap);
				*pending = true;
			}
			return nullptr;
		}

		std::unique_lock<std::mutex> lock(s_replacement_texture_cache_mutex);
		if (!CanUploadLocked(*replacement))
		{
			if (s_pending_async_load_textures.insert(name).second)
				QueueUploadLocked(name, owner, FirstLevelLocked(name), &*replacement);
			*pending = true;
			return nullptr;
		}
		*alpha_minmax = replacement->alpha_minmax;
		GSTexture* texture = CreateReplacementTexture(*replacement);
		auto [it, fresh] = s_replacement_texture_cache.try_emplace(owner);
		if (fresh)
		{
			it->second.pixels = std::move(*replacement);
			RetainLocked(owner, it->second);
		}
		return texture;
	}
}

template <GSTexture::Format format>
std::pair<u8, u8> GSTextureReplacements::GetBCAlphaMinMax(ReplacementTexture& rtex)
{
	constexpr u32 BC_BLOCK_SIZE = 4;
	constexpr u32 BC_BLOCK_BYTES = (format == GSTexture::Format::BC1) ? 8 : 16;

	const u32 blocks_wide = (rtex.width + (BC_BLOCK_SIZE - 1)) / BC_BLOCK_SIZE;
	const u32 blocks_high = (rtex.height + (BC_BLOCK_SIZE - 1)) / BC_BLOCK_SIZE;

	GSVector4i minc = GSVector4i::xffffffff();
	GSVector4i maxc = GSVector4i::zero();

	for (u32 y = 0; y < blocks_high; y++)
	{
		const u8* block_in = rtex.data.data() + y * rtex.pitch;
		alignas(16) u8 block_pixels_out[BC_BLOCK_SIZE * BC_BLOCK_SIZE * sizeof(u32)];

		for (u32 x = 0; x < blocks_wide; x++, block_in += BC_BLOCK_BYTES)
		{
			switch (format)
			{
				case GSTexture::Format::BC1:
					DecompressBlockBC1(0, 0, sizeof(u32) * BC_BLOCK_SIZE, block_in, block_pixels_out);
					break;
				case GSTexture::Format::BC2:
					DecompressBlockBC2(0, 0, sizeof(u32) * BC_BLOCK_SIZE, block_in, block_pixels_out);
					break;
				case GSTexture::Format::BC3:
					DecompressBlockBC3(0, 0, sizeof(u32) * BC_BLOCK_SIZE, block_in, block_pixels_out);
					break;

				case GSTexture::Format::BC7:
					bc7decomp::unpack_bc7(block_in, reinterpret_cast<bc7decomp::color_rgba*>(block_pixels_out));
					break;
			}

			const u8* out_ptr = block_pixels_out;
			for (u32 i = 0; i < ((BC_BLOCK_SIZE * BC_BLOCK_SIZE * sizeof(u32)) / sizeof(GSVector4i)); i++)
			{
				const GSVector4i v = GSVector4i::load<true>(out_ptr);
				out_ptr += sizeof(GSVector4i);
				minc = minc.min_u32(v);
				maxc = maxc.max_u32(v);
			}
		}
	}

	return std::make_pair<u8, u8>(static_cast<u8>(minc.minv_u32() >> 24), static_cast<u8>(maxc.maxv_u32() >> 24));
}

void GSTextureReplacements::SetReplacementTextureAlphaMinMax(ReplacementTexture& rtex)
{
	switch (rtex.format)
	{
		case GSTexture::Format::BC1:
			rtex.alpha_minmax = GetBCAlphaMinMax<GSTexture::Format::BC1>(rtex);
			break;

		case GSTexture::Format::BC2:
			rtex.alpha_minmax = GetBCAlphaMinMax<GSTexture::Format::BC2>(rtex);
			break;

		case GSTexture::Format::BC3:
			rtex.alpha_minmax = GetBCAlphaMinMax<GSTexture::Format::BC3>(rtex);
			break;

		case GSTexture::Format::BC7:
			rtex.alpha_minmax = GetBCAlphaMinMax<GSTexture::Format::BC7>(rtex);
			break;

		default:
			if (GSTexture::IsASTCFormat(rtex.format))
			{
				// Determining the exact range requires decoding every block, which we do not
				// do at load time. {0, 255} is the conservative choice: it may disable an
				// alpha optimization, but it cannot classify a transparent texture as opaque.
				// The compressed payload must never be scanned as RGBA8.
				rtex.alpha_minmax = {0u, 255u};
			}
			else
			{
				pxAssert(rtex.format == GSTexture::Format::Color);
				rtex.alpha_minmax = GSGetRGBA8AlphaMinMax(rtex.data.data(), rtex.width, rtex.height, rtex.pitch);
			}
			break;
	}
}

std::optional<GSTextureReplacements::ReplacementTexture> GSTextureReplacements::LoadReplacementTexture(
	const std::string& filename, bool only_base_image, WorkReservation& work)
{
	ReplacementTextureLoader loader = GetLoader(filename);
	if (!loader)
		return std::nullopt;

	ReplacementTexture rtex;
	rtex.reserve = [&work](size_t bytes) { return work.Reserve(bytes); };
	if (!loader(filename, &rtex, only_base_image))
	{
		if (!work.deferred)
			Console.Warning("Failed to load replacement texture %s", filename.c_str());
		return std::nullopt;
	}
	rtex.reserve = {};
	SetReplacementTextureAlphaMinMax(rtex);
	return rtex;
}

void GSTextureReplacements::QueueAsyncReplacementTextureLoad(const TextureName& name,
	const std::string& filename, bool mipmap)
{
	if (!s_pending_async_load_textures.insert(name).second)
		return;

	const u8 first_level = FirstLevelLocked(name);
	QueueWorkerThreadItem([name, owner = GetFileOwner(name), filename, mipmap, first_level, generation = s_load_generation]() {
		WorkReservation work;
		std::unique_lock lock(s_replacement_texture_cache_mutex);
		if (generation != s_load_generation)
			return;
		std::optional<ReplacementTexture> decoded;
		if (!s_replacement_texture_cache.contains(owner))
		{
			lock.unlock();
			decoded = LoadReplacementTexture(filename, !mipmap, work);
			lock.lock();
			if (generation != s_load_generation)
				return;
			if (!decoded && !s_replacement_texture_cache.contains(owner))
			{
				if (work.deferred)
					s_deferred_loads.push_back({name, mipmap});
				else
					s_pending_async_load_textures.erase(name);
				return;
			}
		}
		QueueUploadLocked(name, owner, first_level, decoded ? &*decoded : nullptr);
	}, true);
}

namespace GSTextureReplacements
{
	// The map stays fixed until ReloadReplacementMap drains the worker. Queue one continuation
	// behind current requests and ahead of the low-priority startup completion barrier.
	using FileIterator = decltype(s_replacement_texture_filenames)::const_iterator;
	static void PrecacheNext(FileIterator it, bool mipmap, u64 generation)
	{
		WorkReservation work;
		work.speculative = true;
		std::unique_lock lock(s_replacement_texture_cache_mutex);
		if (generation != s_precache_generation)
			return;
		const size_t limit = GetReplacementCacheBudget();
#ifdef __ANDROID__
		const size_t window = std::min(limit, 256 * MiB);
#else
		const size_t window = limit;
#endif
		if (s_pack.bytes >= window)
			return;
		while (it != s_replacement_texture_filenames.end() && s_replacement_texture_cache.contains(it->first))
			++it;
		if (it == s_replacement_texture_filenames.end())
			return;
		const auto [name, filename] = *it++;
		lock.unlock();
		auto decoded = LoadReplacementTexture(filename, !mipmap, work);
		lock.lock();
		if (generation != s_precache_generation || work.deferred)
			return;
		if (decoded)
		{
			if (s_pack.bytes + ReplacementTextureBytes(*decoded) > window)
				return;
			auto [entry, fresh] = s_replacement_texture_cache.try_emplace(name);
			if (fresh)
			{
				entry->second.pixels = std::move(*decoded);
				RetainLocked(name, entry->second);
			}
		}
		if (it != s_replacement_texture_filenames.end())
			QueueWorkerThreadItem([it, mipmap, generation]() { PrecacheNext(it, mipmap, generation); }, true);
	}
}

void GSTextureReplacements::PrecacheReplacementTextures()
{
	std::unique_lock lock(s_replacement_texture_cache_mutex);
	const bool mipmap = GSConfig.HWMipmap || GSConfig.TriFilter == TriFiltering::Forced;
	QueueWorkerThreadItem([it = s_replacement_texture_filenames.cbegin(), mipmap, generation = ++s_precache_generation]() {
		PrecacheNext(it, mipmap, generation);
	}, true);
}

void GSTextureReplacements::ClearReplacementTextures()
{
	std::unique_lock<std::mutex> lock(s_replacement_texture_cache_mutex);
	s_replacement_texture_filenames.clear();
	s_replacement_textures_without_clut_hash.clear();
	s_replacement_texture_owners.clear();
	ResetReplacementCacheLocked();
	ResetUpscaleJobsLocked();
}

GSTexture* GSTextureReplacements::CreateReplacementTexture(const ReplacementTexture& rtex)
{
	GSTexture* tex = g_gs_device->CreateTexture(rtex.width, rtex.height, static_cast<int>(rtex.mips.size()) + 1, rtex.format);
	if (!tex)
		return nullptr;

	// Update() CAN fail, and its result was being discarded. On Vulkan an upload needs either room
	// in the shared streaming buffer or a dedicated staging allocation (GSTextureVK::DoUpdate), and
	// either can fail under memory pressure — at which point the texture exists but its contents are
	// UNDEFINED. Injecting it anyway reports success and hands the game garbage, which on screen is
	// indistinguishable from a replacement that never loaded: missing cursors, letters cut in half.
	//
	// It is worse for us than upstream because of the CPU BC decode above: a BC7 texture becomes
	// RGBA8 at four times the size, so the upload that has to succeed is four times larger. Drop the
	// texture instead, so the game falls back to its original and the pack degrades to "not
	// replaced" rather than "corrupt".
	const auto upload_failed = [&](u32 level) {
		static bool logged_once = false;
		if (!logged_once)
		{
			logged_once = true;
			Console.Error("Texture replacements: GPU upload failed (level %u, %dx%d %s). The "
						  "replacement is being skipped rather than drawn with undefined contents. "
						  "This usually means texture memory is exhausted — try turning Precache "
						  "Texture Replacements off, or lowering the render resolution.",
				level, rtex.width, rtex.height, GSTexture::GetFormatName(rtex.format));
		}
		g_gs_device->Recycle(tex);
	};

	// upload base level
	if (!tex->Update(GSVector4i(0, 0, rtex.width, rtex.height), rtex.data.data(), rtex.pitch))
	{
		upload_failed(0);
		return nullptr;
	}

	// and the mips if they're present in the replacement texture
	if (!rtex.mips.empty())
	{
		for (u32 i = 0; i < static_cast<u32>(rtex.mips.size()); i++)
		{
			const ReplacementTexture::MipData& mip = rtex.mips[i];
			if (!tex->Update(GSVector4i(0, 0, static_cast<int>(mip.width), static_cast<int>(mip.height)),
					mip.data.data(), mip.pitch, i + 1))
			{
				// A garbage mip is still garbage — it just only shows at distance.
				upload_failed(i + 1);
				return nullptr;
			}
		}

		// These are the levels to draw with, so there is nothing for the GPU to generate. The native
		// path clears the flag the same way after it uploads guest mips.
		tex->ClearMipmapGenerationFlag();
	}

	return tex;
}

#ifdef PCSX2_RECOMPILER_TESTS
void GSTextureReplacements::SetCacheBudgetForTests(size_t bytes)
{
	s_replacement_texture_cache_budget = bytes;
}
#endif

void GSTextureReplacements::ProcessAsyncLoadedTextures()
{
	// Per-frame GPU upload budget.
	//
	// Every pending texture used to be uploaded in ONE call ("this should be reasonably
	// quick" — true for a handful of BC-compressed textures, false otherwise). Walking into
	// a new area streams a whole batch in at once, and real HD packs are entirely
	// UNCOMPRESSED DDS (God of War 1 HD = 2.97 GB over 2235 files, Persona 3 FES = 5.0 GB),
	// where one 2048x2048 texture is 16 MB. Ten arriving together meant ~160 MB of GPU
	// upload inside a single frame, while holding the cache lock — reported as "FPS drops to
	// 50 and stutters in certain areas" with a pack that runs fine on other emulators.
	//
	// Spreading the uploads costs a frame or two of pop-in, which is imperceptible next to
	// dropping the frame outright. 16 MB bounds the worst case to roughly one uncompressed
	// 2048x2048 texture per frame — the natural granularity here.
	constexpr size_t MAX_UPLOAD_BYTES_PER_FRAME = static_cast<size_t>(16) * 1024 * 1024;

	std::unique_lock<std::mutex> lock(s_replacement_texture_cache_mutex);
#ifdef __ANDROID__
	if (IsUpscaleActive() || !s_async_loaded_textures.empty() || !s_deferred_loads.empty() || s_trim_gpu)
		RefreshMemoryLocked(lock);
	if (s_trim_gpu)
	{
		s_trim_gpu = false;
		lock.unlock();
		g_texture_cache->TrimUnusedReplacements();
		g_gs_device->PurgePool();
		lock.lock();
	}
#endif
	size_t uploaded_bytes = 0;
	for (size_t left = s_async_loaded_textures.size(); left > 0; --left)
	{
		const Upload upload = s_async_loaded_textures.front();
		CachedTexture& entry = s_replacement_texture_cache.at(upload.owner);
		const size_t bytes = ReplacementTextureBytes(entry.pixels);
		if (uploaded_bytes && uploaded_bytes + bytes > MAX_UPLOAD_BYTES_PER_FRAME)
			break;
		s_async_loaded_textures.pop_front();
		if (!CanUploadLocked(entry.pixels))
		{
			// A large image must not block smaller ones while headroom recovers.
			s_async_loaded_textures.push_back(upload);
			continue;
		}

		if (GSTexture* tex = CreateReplacementTexture(entry.pixels))
		{
			g_texture_cache->InjectHashCacheTexture(HashCacheKeyFromTextureName(upload.name), tex,
				entry.pixels.alpha_minmax, entry.pixels.generated, upload.first_level);
			if (entry.pixels.generated)
				s_upscale_stat_injected.fetch_add(1, std::memory_order_relaxed);
		}
		else if (entry.pixels.generated)
		{
			s_upscale_stat_failed.fetch_add(1, std::memory_order_relaxed);
		}
		if (!entry.pixels.generated)
			s_pending_async_load_textures.erase(upload.name);
		if (--entry.uploads == 0)
		{
			s_upload_bytes -= bytes;
			RetainLocked(upload.owner, entry);
		}
		uploaded_bytes += bytes;
	}

#ifdef __ANDROID__
	if (s_growth.credit == 0)
		return;
#endif
	// Retry a bounded number of demand loads after uploads have made room. Their original
	// draws have native pixels and may never cause another lookup.
	for (unsigned i = 0; i < 4 && !s_deferred_loads.empty() && s_upload_bytes < 128 * MiB; i++)
	{
		const auto [name, mipmap] = s_deferred_loads.front();
		s_deferred_loads.pop_front();
		s_pending_async_load_textures.erase(name);
		const auto it = s_replacement_texture_filenames.find(GetFileOwner(name));
		if (it != s_replacement_texture_filenames.end())
			QueueAsyncReplacementTextureLoad(name, it->second, mipmap);
	}
}

void GSTextureReplacements::DumpTexture(const GSTextureCache::HashCacheKey& hash, const GIFRegTEX0& TEX0,
	const GIFRegTEXA& TEXA, GSTextureCache::SourceRegion region, GSLocalMemory& mem, u32 level)
{
	// check if it's been dumped or replaced already
	const TextureName name(CreateTextureName(hash, level));
	{
		std::unique_lock<std::mutex> lock(s_dumped_textures_mutex);
		if (s_dumped_textures.find(name) != s_dumped_textures.end() || s_replacement_texture_filenames.find(name) != s_replacement_texture_filenames.end())
			return;

		s_dumped_textures.insert(name);
	}

	// already exists on disk?
	std::string filename(GetDumpFilename(name, level));
	if (filename.empty() || FileSystem::FileExists(filename.c_str()))
		return;

	const std::string_view title(Path::GetFileTitle(filename));
	DevCon.WriteLn("Dumping %ux%u texture '%.*s'.", name.Width(), name.Height(), static_cast<int>(title.size()), title.data());

	// compute width/height
	const GSLocalMemory::psm_t& psm = GSLocalMemory::m_psm[TEX0.PSM];
	const GSVector2i& bs = psm.bs;
	const int tw = region.HasX() ? region.GetWidth() : (1 << TEX0.TW);
	const int th = region.HasY() ? region.GetHeight() : (1 << TEX0.TH);
	const GSVector4i rect(region.GetRect(tw, th));
	const GSVector4i block_rect(rect.ralign<Align_Outside>(bs));
	const int read_width = block_rect.width();
	const int read_height = block_rect.height();
	const u32 pitch = static_cast<u32>(read_width) * sizeof(u32);

	// use per-texture buffer so we can compress the texture asynchronously and not block the GS thread
	// must be 32 byte aligned for ReadTexture().
	u8* buffer = static_cast<u8*>(_aligned_malloc(pitch * static_cast<u32>(read_height), 32));
	psm.rtx(mem, mem.GetOffset(TEX0.TBP0, TEX0.TBW, TEX0.PSM), block_rect, buffer, pitch, TEXA);

	// okay, now we can actually dump it
	const u32 buffer_offset = ((rect.top - block_rect.top) * pitch) + ((rect.left - block_rect.left) * sizeof(u32));
	QueueWorkerThreadItem([filename = std::move(filename), tw, th, pitch, buffer, buffer_offset]() {
		if (!SavePNGImage(filename.c_str(), tw, th, buffer + buffer_offset, pitch))
			Console.Error(fmt::format("Failed to dump texture to '{}'.", filename));
		_aligned_free(buffer);
	}, false);
}

void GSTextureReplacements::ClearDumpedTextureList()
{
	std::unique_lock<std::mutex> lock(s_dumped_textures_mutex);
	s_dumped_textures.clear();
}

u32 GSTextureReplacements::GetDumpedTextureCount()
{
	std::unique_lock<std::mutex> lock(s_dumped_textures_mutex);
	return static_cast<u32>(s_dumped_textures.size());
}

u32 GSTextureReplacements::GetLoadedTextureCount()
{
	std::unique_lock<std::mutex> lock(s_replacement_texture_cache_mutex);
	return static_cast<u32>(s_replacement_texture_cache.size());
}

void GSTextureReplacements::TrimReplacementCache()
{
	std::vector<ReplacementTexture> retired;
	std::unique_lock<std::mutex> lock(s_replacement_texture_cache_mutex);
	++s_precache_generation;
	TrimLocked(s_generated, 0, &retired);
	TrimLocked(s_pack, 0, &retired);
	s_replacement_texture_cache_budget = 0;
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Worker Thread
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void GSTextureReplacements::StartWorkerThread()
{
	std::unique_lock<std::mutex> lock(s_worker_thread_mutex);

	if (s_worker_thread.joinable())
		return;

	s_worker_thread_running = true;
	s_worker_thread = std::thread(WorkerThreadEntryPoint);
}

void GSTextureReplacements::StopWorkerThread()
{
	{
		std::unique_lock<std::mutex> lock(s_worker_thread_mutex);
		if (!s_worker_thread.joinable())
			return;

		s_worker_thread_running = false;
		s_worker_thread_cv.notify_one();
	}

	s_worker_thread.join();

	// clear out workery-things too
	CancelPendingLoadsAndDumps();
}

void GSTextureReplacements::QueueWorkerThreadItem(std::function<void()> fn, bool high_priority)
{
	pxAssert(s_worker_thread.joinable());

	std::unique_lock<std::mutex> lock(s_worker_thread_mutex);
	if (!high_priority)
	{
		// Low priority => throw on end.
		s_worker_thread_queue.emplace_back(std::move(fn), false);
	}
	else
	{
		auto iter = s_worker_thread_queue.rbegin();
		for (; iter != s_worker_thread_queue.rend(); ++iter)
		{
			// Found our first high priority item?
			if (iter->second)
			{
				// Insert after here!
				break;
			}
		}

		if (iter != s_worker_thread_queue.rend())
		{
			// Insert after the last high priority item. Remember base() points to the next element.
			s_worker_thread_queue.insert(iter.base(), std::make_pair(std::move(fn), true));
		}
		else
		{
			// All low-priority => insert at beginning.
			s_worker_thread_queue.emplace_front(std::move(fn), true);
		}
	}

	s_worker_thread_cv.notify_one();
}

void GSTextureReplacements::WorkerThreadEntryPoint()
{
	std::unique_lock<std::mutex> lock(s_worker_thread_mutex);
	while (s_worker_thread_running)
	{
		if (s_worker_thread_queue.empty())
		{
			s_worker_thread_cv.wait(lock);
			continue;
		}

		std::function<void()> fn = std::move(s_worker_thread_queue.front().first);
		s_worker_thread_queue.pop_front();
		s_worker_thread_busy = true;
		lock.unlock();
		fn();
		lock.lock();
		s_worker_thread_busy = false;
	}
}

void GSTextureReplacements::SyncWorkerThread()
{
	std::unique_lock<std::mutex> lock(s_worker_thread_mutex);
	if (!s_worker_thread.joinable())
		return;

	// not the most efficient by far, but it only gets called on config changes, so whatever
	for (;;)
	{
		if (s_worker_thread_queue.empty() && !s_worker_thread_busy)
			break;

		lock.unlock();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
		lock.lock();
	}
}

void GSTextureReplacements::CancelPendingLoadsAndDumps()
{
	// The pending and loaded lists belong to the cache mutex, and the worker can be inside a load
	// that changes them. Lock in the order the loader does: cache mutex, then worker mutex.
	std::unique_lock<std::mutex> cache_lock(s_replacement_texture_cache_mutex);
	ResetUpscaleJobsLocked();
	std::unique_lock<std::mutex> lock(s_worker_thread_mutex);
	while (!s_worker_thread_queue.empty())
		s_worker_thread_queue.pop_back();
	ResetReplacementCacheLocked();
}

bool GSTextureReplacements::IsUpscaleActive()
{
	return s_upscale_ready.load(std::memory_order_relaxed);
}

bool GSTextureReplacements::CanUpscaleTexture(int width, int height)
{
	if (!IsUpscaleActive())
		return false;

	// Palettes and gradient lookups are smaller than the filter has anything to work on, and
	// anything over 1024 is rare, costs the most, and is already high resolution.
	if (width < 8 || height < 8 || width > 1024 || height > 1024)
	{
		s_upscale_stat_skipped_size.fetch_add(1, std::memory_order_relaxed);
		return false;
	}

	return true;
}

GSTextureReplacements::UpscaleStats GSTextureReplacements::GetUpscaleStats()
{
	UpscaleStats stats;
	stats.queued = s_upscale_stat_queued.load(std::memory_order_relaxed);
	stats.queued_4x = s_upscale_stat_queued_4x.load(std::memory_order_relaxed);
	stats.upscaled = s_upscale_stat_upscaled.load(std::memory_order_relaxed);
	stats.injected = s_upscale_stat_injected.load(std::memory_order_relaxed);
	stats.cache_hits = s_upscale_stat_cache_hits.load(std::memory_order_relaxed);
	stats.dropped = s_upscale_stat_dropped.load(std::memory_order_relaxed);
	stats.failed = s_upscale_stat_failed.load(std::memory_order_relaxed);
	stats.skipped_size = s_upscale_stat_skipped_size.load(std::memory_order_relaxed);
	stats.guest_mip_jobs = s_upscale_stat_guest_mip_jobs.load(std::memory_order_relaxed);
	stats.cpu_mip_jobs = s_upscale_stat_cpu_mip_jobs.load(std::memory_order_relaxed);
	stats.cpu_ns = s_upscale_stat_cpu_ns.load(std::memory_order_relaxed);
	stats.native_draws = s_upscale_stat_native_draws.load(std::memory_order_relaxed);
	return stats;
}

void GSTextureReplacements::NoteUpscaleNativeDraw()
{
	s_upscale_stat_native_draws.fetch_add(1, std::memory_order_relaxed);
}

void GSTextureReplacements::LogUpscaleStats(const char* when)
{
	const UpscaleStats stats = GetUpscaleStats();
	if (stats.queued == 0 && stats.cache_hits == 0 && stats.skipped_size == 0)
		return;

	Console.WriteLnFmt("Texture upscaling ({}): {} queued ({} at 4x, {} with guest mips, {} with a generated chain), "
					   "{} upscaled, {} injected, {} cache hits, {} dropped, {} failed, {} skipped by size, {:.1f} ms of CPU, "
					   "{} draws read the original texels.",
		when, stats.queued, stats.queued_4x, stats.guest_mip_jobs, stats.cpu_mip_jobs, stats.upscaled, stats.injected,
		stats.cache_hits, stats.dropped, stats.failed, stats.skipped_size, static_cast<double>(stats.cpu_ns) / 1000000.0,
		stats.native_draws);
}

void GSTextureReplacements::ResetUpscaleStats()
{
	s_upscale_stat_queued.store(0, std::memory_order_relaxed);
	s_upscale_stat_queued_4x.store(0, std::memory_order_relaxed);
	s_upscale_stat_upscaled.store(0, std::memory_order_relaxed);
	s_upscale_stat_injected.store(0, std::memory_order_relaxed);
	s_upscale_stat_cache_hits.store(0, std::memory_order_relaxed);
	s_upscale_stat_dropped.store(0, std::memory_order_relaxed);
	s_upscale_stat_failed.store(0, std::memory_order_relaxed);
	s_upscale_stat_skipped_size.store(0, std::memory_order_relaxed);
	s_upscale_stat_guest_mip_jobs.store(0, std::memory_order_relaxed);
	s_upscale_stat_cpu_mip_jobs.store(0, std::memory_order_relaxed);
	s_upscale_stat_cpu_ns.store(0, std::memory_order_relaxed);
	s_upscale_stat_native_draws.store(0, std::memory_order_relaxed);
}

bool GSTextureReplacements::ReadUpscaleSourceLevel(const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA,
	const GSTextureCache::SourceRegion& region, GSLocalMemory& mem, UpscaleSourceLevel* level)
{
	// Same read as DumpTexture and PreloadTexture: the block aligned rect, then the offset of the
	// region inside it.
	const GSLocalMemory::psm_t& psm = GSLocalMemory::m_psm[TEX0.PSM];
	const GSVector2i& bs = psm.bs;
	const int tw = region.HasX() ? region.GetWidth() : (1 << TEX0.TW);
	const int th = region.HasY() ? region.GetHeight() : (1 << TEX0.TH);
	if (tw <= 0 || th <= 0)
		return false;

	const GSVector4i rect(region.GetRect(tw, th));
	const GSVector4i block_rect(rect.ralign<Align_Outside>(bs));
	const u32 pitch = static_cast<u32>(block_rect.width()) * sizeof(u32);

	// ReadTexture() wants 32 byte alignment.
	level->bytes = static_cast<size_t>(pitch) * static_cast<u32>(block_rect.height());
#ifdef __ANDROID__
	{
		std::unique_lock lock(s_replacement_texture_cache_mutex);
		if (!s_growth.Spend(level->bytes, false))
			return false;
	}
#endif
	u8* buffer = static_cast<u8*>(_aligned_malloc(level->bytes, 32));
	if (!buffer)
		return false;

	level->buffer.reset(buffer);
	psm.rtx(mem, mem.GetOffset(TEX0.TBP0, TEX0.TBW, TEX0.PSM), block_rect, buffer, pitch, TEXA);

	level->pixels = buffer + (static_cast<u32>(rect.top - block_rect.top) * pitch) +
	                (static_cast<u32>(rect.left - block_rect.left) * sizeof(u32));
	level->width = static_cast<u32>(tw);
	level->height = static_cast<u32>(th);
	level->pitch = pitch;
	return true;
}

GSTexture* GSTextureReplacements::LookupUpscaledTexture(const UpscaleRequest& request, GSLocalMemory& mem,
	bool* pending, std::pair<u8, u8>* alpha_minmax)
{
	*pending = false;
	if (!IsUpscaleActive())
		return nullptr;

	const TextureName name(CreateTextureName(request.key, 0));

	{
		std::unique_lock<std::mutex> lock(s_replacement_texture_cache_mutex);

		// An earlier result, still in the cache after the hash cache dropped the texture: upload it
		// now, as for a cached pack texture.
		const auto it = s_replacement_texture_cache.find(name);
		if (it != s_replacement_texture_cache.end())
		{
			if (it->second.uploads || !CanUploadLocked(it->second.pixels))
			{
				if (!it->second.uploads)
					QueueUploadLocked(name, name, 0, nullptr);
				*pending = true;
				return nullptr;
			}
			TouchLocked(it->second);
			*alpha_minmax = it->second.pixels.alpha_minmax;
			s_upscale_stat_cache_hits.fetch_add(1, std::memory_order_relaxed);
			return CreateReplacementTexture(it->second.pixels);
		}

		// A job is already on its way; the caller keeps the native texture until it lands.
		if (s_pending_upscale_textures.find(name) != s_pending_upscale_textures.end())
		{
			*pending = true;
			return nullptr;
		}
	}

	// Read the guest levels here, on the thread that owns GS memory. Only the base level and, when
	// the native texture would carry them, the guest mips; and only as many of those as fit the
	// upscaled texture's own mip sizes.
	const int base_w = request.region.HasX() ? request.region.GetWidth() : (1 << request.level_tex0[0].TW);
	const int base_h = request.region.HasY() ? request.region.GetHeight() : (1 << request.level_tex0[0].TH);
	if (base_w <= 0 || base_h <= 0)
		return nullptr;

	// The scale is a property of the texture: with the 4x mode on, textures up to 512 pixels get 4x
	// and bigger ones 2x. Every level of the job, and the CPU built chain, use it.
	const u32 scale = GSTextureUpscaleSupport::UpscaleScaleForSize(
		s_upscale_four_x.load(std::memory_order_relaxed), static_cast<u32>(base_w), static_cast<u32>(base_h));

	const u32 guest_levels = GSTextureUpscaleSupport::UpscaledMipLevelCount(static_cast<u32>(base_w),
		static_cast<u32>(base_h), std::min<u32>(request.guest_levels, std::size(request.level_tex0)), scale);

	UpscaleJob job;
	job.name = name;
	job.scale = scale;
	job.cpu_mip_levels = 0;
	job.generation = 0;
	size_t cost = 0;
	job.levels.reserve(guest_levels);
	for (u32 i = 0; i < guest_levels; i++)
	{
		UpscaleSourceLevel level;
		if (!ReadUpscaleSourceLevel(request.level_tex0[i], request.TEXA,
				(i == 0) ? request.region : request.region.AdjustForMipmap(i), mem, &level))
		{
			return nullptr;
		}

		cost += level.bytes;
		job.levels.push_back(std::move(level));
	}

	// The native texture would get a driver generated chain here, sized for its own base. Ours is
	// built from the upscaled base on the worker, with the count a texture of that size gets.
	if (request.cpu_mips)
		job.cpu_mip_levels = static_cast<u32>(GSDevice::GetMipmapLevelsForSize(base_w * scale, base_h * scale));

	std::vector<UpscaleJob> dropped;
	{
		std::unique_lock<std::mutex> lock(s_replacement_texture_cache_mutex);
		if (!s_upscale_ready.load(std::memory_order_relaxed) || !s_pending_upscale_textures.insert(name).second)
			return nullptr;

		job.generation = s_upscale_generation.load(std::memory_order_relaxed);
		job.filters = s_upscale_filters;
		s_upscale_stat_queued.fetch_add(1, std::memory_order_relaxed);
		if (job.scale == 4)
			s_upscale_stat_queued_4x.fetch_add(1, std::memory_order_relaxed);
		if (job.levels.size() > 1)
			s_upscale_stat_guest_mip_jobs.fetch_add(1, std::memory_order_relaxed);
		if (job.cpu_mip_levels > 1)
			s_upscale_stat_cpu_mip_jobs.fetch_add(1, std::memory_order_relaxed);

		std::unique_lock<std::mutex> queue_lock(s_upscale_mutex);
		s_upscale_queue.Push(std::move(job), cost, &dropped);
		s_upscale_cv.notify_one();

		// A job pushed out by newer ones will never run. Take its mark off so the texture can be
		// queued again when it is next drawn.
		for (const UpscaleJob& d : dropped)
			s_pending_upscale_textures.erase(d.name);
	}

	if (!dropped.empty())
		s_upscale_stat_dropped.fetch_add(dropped.size(), std::memory_order_relaxed);

	*pending = true;
	return nullptr;
}

void GSTextureReplacements::BuildUpscaledTexture(const UpscaleJob& job, ReplacementTexture* rtex)
{
	// Each level goes up by the job's scale, as one 2x pass or two. A level (and, at 4x, the
	// intermediate image) under 8 pixels on a side has too little to filter and gets a plain
	// bilinear 2x instead.
	const auto upscale_level = [&job](const UpscaleSourceLevel& src, u8* dst, u32 dst_pitch) {
		GSTextureUpscaleSupport::UpscaleRGBA8(
			*job.filters, src.pixels, src.width, src.height, src.pitch, job.scale, dst, dst_pitch);
	};

	const UpscaleSourceLevel& base = job.levels.front();
	rtex->width = base.width * job.scale;
	rtex->height = base.height * job.scale;
	rtex->format = GSTexture::Format::Color;
	rtex->pitch = rtex->width * sizeof(u32);
	rtex->data.resize(static_cast<size_t>(rtex->pitch) * rtex->height);
	upscale_level(base, rtex->data.data(), rtex->pitch);

	for (size_t i = 1; i < job.levels.size(); i++)
	{
		const UpscaleSourceLevel& src = job.levels[i];
		ReplacementTexture::MipData mip;
		mip.width = src.width * job.scale;
		mip.height = src.height * job.scale;
		mip.pitch = mip.width * sizeof(u32);
		mip.data.resize(static_cast<size_t>(mip.pitch) * mip.height);
		upscale_level(src, mip.data.data(), mip.pitch);
		rtex->mips.push_back(std::move(mip));
	}

	if (job.cpu_mip_levels > 1)
	{
		GSTextureUpscaleSupport::BuildBoxMipChain(rtex->data.data(), rtex->width, rtex->height, rtex->pitch,
			job.cpu_mip_levels, &rtex->mips);
	}

	// The renderer trusts this range. Alpha is interpolated between source texels or taken from one
	// (KeepHardAlphaEdges2x), so it cannot leave the source's range. Take the source's, over the same levels
	// the native texture would upload, so the range also holds if a draw reads the native texture instead.
	rtex->alpha_minmax = GSGetRGBA8AlphaMinMax(base.pixels, base.width, base.height, base.pitch);
	for (size_t i = 1; i < job.levels.size(); i++)
	{
		const UpscaleSourceLevel& src = job.levels[i];
		const std::pair<u8, u8> mm = GSGetRGBA8AlphaMinMax(src.pixels, src.width, src.height, src.pitch);
		rtex->alpha_minmax.first = std::min(rtex->alpha_minmax.first, mm.first);
		rtex->alpha_minmax.second = std::max(rtex->alpha_minmax.second, mm.second);
	}

	rtex->generated = true;
}

static u64 GetThreadCpuNanoseconds()
{
	const u64 ticks_per_second = Threading::GetThreadTicksPerSecond();
	if (ticks_per_second == 0)
		return 0;

	return static_cast<u64>(static_cast<double>(Threading::GetThreadCpuTime()) * 1.0e9 / static_cast<double>(ticks_per_second));
}

void GSTextureReplacements::RunUpscaleJob(UpscaleJob& job)
{
	ReplacementTexture rtex;
	// Count the real guest levels, the optional box chain, and the intermediate 2x image.
	const auto& base = job.levels.front();
	size_t bytes = 0;
	for (const auto& level : job.levels)
		bytes += static_cast<size_t>(level.width) * level.height * job.scale * job.scale * sizeof(u32);
	for (u32 i = 1; i < job.cpu_mip_levels; i++)
		bytes += std::max(1u, base.width * job.scale >> i) * std::max(1u, base.height * job.scale >> i) * sizeof(u32);
	if (job.scale == 4)
		bytes += base.width * base.height * 4 * sizeof(u32);
	// The filter holds fewer than 600 padded float rows, independent of height.
	bytes += (base.width * job.scale + 32) * 600 * sizeof(float);
	WorkReservation work;
	if (!work.Reserve(bytes))
	{
		std::unique_lock lock(s_replacement_texture_cache_mutex);
		if (job.generation == s_upscale_generation.load(std::memory_order_relaxed))
			s_pending_upscale_textures.erase(job.name);
		s_upscale_stat_dropped.fetch_add(1, std::memory_order_relaxed);
		return;
	}

	const u64 cpu_start = GetThreadCpuNanoseconds();
	BuildUpscaledTexture(job, &rtex);
	s_upscale_stat_cpu_ns.fetch_add(GetThreadCpuNanoseconds() - cpu_start, std::memory_order_relaxed);

	// The source pixels are not needed past this point, and the cache lock is the busy one.
	job.levels.clear();

	std::unique_lock<std::mutex> lock(s_replacement_texture_cache_mutex);

	// Whoever bumped the generation also cleared the pending set, so there is no mark of ours to
	// remove, and removing one would take a newer job's mark for the same texture.
	if (job.generation != s_upscale_generation.load(std::memory_order_relaxed))
	{
		s_upscale_stat_dropped.fetch_add(1, std::memory_order_relaxed);
		return;
	}

	if (s_pending_upscale_textures.erase(job.name) == 0)
	{
		s_upscale_stat_dropped.fetch_add(1, std::memory_order_relaxed);
		return;
	}

	if (s_replacement_texture_cache.contains(job.name))
	{
		s_upscale_stat_dropped.fetch_add(1, std::memory_order_relaxed);
		return;
	}
	QueueUploadLocked(job.name, job.name, 0, &rtex);
	s_upscale_stat_upscaled.fetch_add(1, std::memory_order_relaxed);
}

void GSTextureReplacements::UpscaleWorkerEntryPoint()
{
	Threading::SetNameOfCurrentThread("GS upscale");

	// A thread inherits its creator's mask. This one is a helper, and yields to the game threads when they are short.
	Placement::PlaceCallingThreadAsHelper();
	Threading::ThreadHandle::GetForCallingThread().SetNicePriority(5);

	std::unique_lock<std::mutex> lock(s_upscale_mutex);
	for (;;)
	{
		s_upscale_cv.wait(lock, []() { return s_upscale_stop || !s_upscale_queue.Empty(); });
		if (s_upscale_stop)
			break;

		// Newest first: the texture queued last is the one being drawn now.
		std::optional<UpscaleJob> job = s_upscale_queue.PopNewest();
		lock.unlock();

		RunUpscaleJob(*job);
		job.reset();

		lock.lock();
	}
}

void GSTextureReplacements::StartUpscaleWorkers()
{
	std::unique_lock<std::mutex> lock(s_upscale_mutex);
	if (!s_upscale_threads.empty())
		return;

	// One thread on a four core (or smaller, or unknown) machine, so the game keeps its cores.
	const u32 cores = std::thread::hardware_concurrency();
	const u32 count = (cores <= 4) ? 1 : 2;

	s_upscale_stop = false;
	for (u32 i = 0; i < count; i++)
		s_upscale_threads.emplace_back(UpscaleWorkerEntryPoint);
}

void GSTextureReplacements::StopUpscaleWorkers()
{
	{
		std::unique_lock<std::mutex> cache_lock(s_replacement_texture_cache_mutex);
		ResetUpscaleJobsLocked();

		std::unique_lock<std::mutex> lock(s_upscale_mutex);
		s_upscale_stop = true;
		s_upscale_cv.notify_all();
	}

	// Joined without any lock held: a job that is mid-run needs the cache mutex to finish.
	std::vector<std::thread> threads;
	{
		std::unique_lock<std::mutex> lock(s_upscale_mutex);
		threads.swap(s_upscale_threads);
	}
	for (std::thread& thread : threads)
		thread.join();

	std::unique_lock<std::mutex> lock(s_upscale_mutex);
	s_upscale_stop = false;
}

void GSTextureReplacements::ResetUpscaleJobsLocked()
{
	// Anything still running finds a different generation when it comes to store its result.
	s_upscale_generation.fetch_add(1, std::memory_order_relaxed);
	s_pending_upscale_textures.clear();

	std::vector<UpscaleJob> removed;
	{
		std::unique_lock<std::mutex> lock(s_upscale_mutex);
		s_upscale_queue.Clear(&removed);
	}
	if (!removed.empty())
		s_upscale_stat_dropped.fetch_add(removed.size(), std::memory_order_relaxed);
}

void GSTextureReplacements::DropGeneratedReplacementsLocked()
{
	TrimLocked(s_generated, 0);
	std::erase_if(s_async_loaded_textures, [](const Upload& upload) {
		auto it = s_replacement_texture_cache.find(upload.owner);
		if (!it->second.pixels.generated)
			return false;
		if (--it->second.uploads == 0)
		{
			s_upload_bytes -= ReplacementTextureBytes(it->second.pixels);
			s_replacement_texture_cache.erase(it);
		}
		return true;
	});
}

void GSTextureReplacements::SetUpscaleMode()
{
	// Stops the workers and discards their queue, which bumps the generation, so nothing built
	// under the old mode is stored after this point.
	StopUpscaleWorkers();
	LogUpscaleStats("mode change");
	ResetUpscaleStats();

	std::shared_ptr<const GSTextureUpscaler::FilterSet> filters;
	const GSTextureUpscaleMode mode = GSConfig.TextureUpscale;
	if (mode == GSTextureUpscaleMode::Raisr2x || mode == GSTextureUpscaleMode::Raisr4x)
	{
		// One filter set serves both modes; 4x runs it twice.
		const std::string dir = Path::Combine(
			Path::Combine(Path::Combine(EmuFolders::Resources, "upscale"), "raisr"), "ps2");

		std::string error;
		filters = GSTextureUpscaler::FilterSet::Load(dir, &error);
		if (filters)
		{
			Console.WriteLnFmt("Texture upscaling: RAISR {}x with the filters in {}.",
				(mode == GSTextureUpscaleMode::Raisr4x) ? 4 : 2, dir);
		}
		else
		{
			// Logged and shown once per attempt. Nothing retries it, so a missing or damaged
			// resource does not repeat this on every texture.
			Console.Error(fmt::format("Texture upscaling: could not load the filters: {}", error));
			Host::AddIconOSDMessage("TextureUpscaleFilters", ICON_FA_TRIANGLE_EXCLAMATION,
				fmt::format(TRANSLATE_FS("TextureReplacement",
					"Texture upscaling is off because its filters could not be loaded from {}."), dir),
				Host::OSD_WARNING_DURATION);
		}
	}

	{
		std::unique_lock<std::mutex> lock(s_replacement_texture_cache_mutex);
		DropGeneratedReplacementsLocked();
#ifdef __ANDROID__
		if (filters)
			RefreshMemoryLocked(lock);
#endif
		s_upscale_filters = filters;
		s_upscale_four_x.store(mode == GSTextureUpscaleMode::Raisr4x, std::memory_order_relaxed);
		s_upscale_ready.store(filters != nullptr, std::memory_order_relaxed);
	}

	if (filters)
		StartUpscaleWorkers();
}
