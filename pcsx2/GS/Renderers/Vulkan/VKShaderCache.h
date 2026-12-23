// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/GSCacheFile.h"
#include "GS/Renderers/Vulkan/VKLoader.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class VKShaderCache
{
public:
	~VKShaderCache();

	static void Create();
	static void Destroy();

	/// Returns a handle to the pipeline cache. Set set_dirty to true if you are planning on writing to it externally.
	/// Callable from pipeline compile workers: the VkPipelineCache is created internally synchronized.
	VkPipelineCache GetPipelineCache(bool set_dirty = true);

	/// Asks the background writer to save the pipeline cache now instead of at its next pass (an app
	/// about to be killed in the background). Returns at once.
	void RequestFlush();

	/// Replaces the pipeline cache with an empty one, so a cleared cache is not written back. GS thread
	/// only, with no pipeline compile running on another thread.
	void ResetPipelineCache();

	/// Opens the SPIR-V pack of the game the GS runs now (an empty serial: none), reading it whole.
	/// GS thread, with no pipeline compile running on another thread.
	void SetGame(const std::string& serial, u32 crc);

	/// Opens `<stem>.pack` in the game's cache directory, written by this cache's writer until
	/// ReleasePack. Null when the cache is off.
	std::shared_ptr<GSCacheFile::Pack> OpenGamePack(const std::string& serial, u32 crc, std::string_view prefix,
		const std::string& stem, GSCacheFile::Kind kind, const GSCacheFile::Stamp& stamp);
	void ReleasePack(std::shared_ptr<GSCacheFile::Pack> pack);

	/// The shader getters may run on several threads at once: the packs lock themselves, and GLSL
	/// compilation runs outside any lock.
	VkShaderModule GetVertexShader(std::string_view shader_code);
	VkShaderModule GetFragmentShader(std::string_view shader_code);
	VkShaderModule GetComputeShader(std::string_view shader_code);

	/// Loads the GLSL compiler and runs it once on a trivial shader of each stage, so the first real
	/// compile does not pay for its setup. Any thread; for the compile queue when the device opens.
	/// Returns false if the compiler could not be loaded.
	static bool WarmShaderCompiler();

	/// What the driver's pipeline blob depends on: the driver, never the app's build.
	static GSCacheFile::Stamp MakePipelineCacheStamp(
		const VkPhysicalDeviceProperties& props, const VkPhysicalDeviceDriverPropertiesKHR& drv, bool debug);
	/// A blob read back larger than this starts over: it holds every pipeline any build ever made.
	static constexpr size_t MAX_PIPELINE_CACHE_BYTES = 128u * 1024 * 1024;

private:
	// SPIR-V compiled code type
	using SPIRVCodeType = u32;
	using SPIRVCodeVector = std::vector<SPIRVCodeType>;

	VKShaderCache();

	static std::optional<VKShaderCache::SPIRVCodeVector> CompileShaderToSPV(
		u32 stage, std::string_view source, bool debug);
	static GSCacheFile::Stamp GetSPIRVStamp(bool debug);
	static GSCacheFile::Stamp GetPipelineCacheStamp(bool debug);

	void Open();

	bool CreateNewPipelineCache();
	bool ReadExistingPipelineCache();
	void ClosePipelineCache();
	/// The writer's part: serialises the pipeline cache and writes it, when it changed. Unless `asked`,
	/// a call returns without writing, for a later call to do it, in the first 15 seconds after a write,
	/// and in the first 60 while new pipelines keep coming. The first write is not held back. Writer
	/// thread.
	void WritePipelineCache(GSCacheFile::Clock::time_point deadline, bool asked);

	std::optional<SPIRVCodeVector> GetShaderSPV(u32 type, std::string_view shader_code);
	VkShaderModule GetShaderModule(u32 type, std::string_view shader_code);

	/// Writes the packs and the pipeline cache in the background. Not running when the cache is off.
	GSCacheFile::PackWriter m_writer;

	/// SPIR-V by GLSL source: the device's own shaders with every game's, and the running game's.
	GSCacheFile::Stamp m_spirv_stamp;
	std::string m_spirv_stem;
	std::mutex m_spirv_mutex;
	std::shared_ptr<GSCacheFile::Pack> m_device_spirv;
	std::shared_ptr<GSCacheFile::Pack> m_game_spirv;

	std::string m_pipeline_cache_filename;
	GSCacheFile::Stamp m_pipeline_cache_stamp;
	/// Hash of the pipeline cache data last read or written, so an unchanged cache is not rewritten.
	u64 m_pipeline_cache_file_hash = 0;

	/// The device, for the writer thread: GSDeviceVK::GetInstance() is not safe to call from it.
	VkDevice m_device = VK_NULL_HANDLE;
	/// Held by the writer while it serialises the cache, and by whatever replaces or destroys it.
	std::mutex m_pipeline_cache_mutex;
	VkPipelineCache m_pipeline_cache = VK_NULL_HANDLE;
	std::atomic<bool> m_pipeline_cache_dirty{false};
	/// steady_clock ticks of the newest pipeline added; the writer waits for a burst to settle.
	std::atomic<s64> m_pipeline_cache_changed{0};
	/// When the cache was last serialised. Writer thread.
	std::chrono::steady_clock::time_point m_last_pipeline_cache_flush{};
};

extern std::unique_ptr<VKShaderCache> g_vulkan_shader_cache;
