// SPDX-License-Identifier: GPL-3.0-or-later
// Android LSFG 3.1 x2, Tiers 1 and 2. No privileged operations. One worker for the life
// of emucore, one DSP connection per chain, one matched pair per completed RPC.
#ifdef ARMSX2_HAS_HEXAGON
#include "GS/Renderers/Vulkan/GSDeviceVK.h"
#include "LsfgNpuPlan.h"
#include "Config.h"
#include "LsfgChain.h"
#include "LsfgNpu.h"
extern "C" {
#include "lsfg_npu_local.h"
#include "lsfg_npu_pipe.h"
}
#include <android/log.h>
#include <android/hardware_buffer.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cstring>
#include <algorithm>
#include <jni.h>
#include <atomic>
#include <chrono>
#include <mutex>
#include <sys/stat.h>

namespace LsfgNpu
{
	using namespace Vulkan;
	using Clock = std::chrono::steady_clock;
	enum State
	{
		Failed = -3,
		BadDll = -2,
		Unavailable = -1,
		Unknown,
		Ready,
		Starting,
		Active
	};
	static std::atomic<int> state{Unknown};
	static std::atomic<int> requested{}, activeMode{};
	static std::atomic<bool> reset{};
	static int mode{};
	int RequestedMode() { return requested.load(); }
	static std::atomic<unsigned> micros{};
	static std::mutex configLock;
	static std::string directory, params, library;
	static lsfg_npu_local_config config{};
	static lsfg_npu_pipe* pipeHandle{};
	static lsfg_npu_xfer transfer{};
	static VkBuffer buffer{};
	static VmaAllocator allocator{};
	static VmaAllocation allocation{};
	static VkDeviceSize inputs[7], outputs[3];
	static bool opening{};
	static uint64_t seq{};
	static Clock::time_point deadline;

#include "LsfgNpuTier2.inl"

	static void Log(void*, const char* text)
	{
		__android_log_print(ANDROID_LOG_INFO, "LsfgNPU", "%s", text);
	}

	static std::string Utf(JNIEnv* env, jstring value)
	{
		if (!value)
			return {};
		const char* chars = env->GetStringUTFChars(value, nullptr);
		if (!chars)
			return {};
		std::string result(chars);
		env->ReleaseStringUTFChars(value, chars);
		return result;
	}

	// Called from Dispatchers.IO. An active session already owns the DSP's VTCM.
	extern "C" JNIEXPORT jint JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_lsfgNpuCheck(
		JNIEnv* env, jclass, jstring root, jstring dll)
	{
		std::lock_guard lock(configLock);
		const auto path = Utf(env, dll);
		if (opening)
			return path == library ? state.load() : BadDll;
		directory = Utf(env, root);
		params = directory + "/params";
		library = path;
		lsfg_npu_local_config_init(&config);
		config.dsp_dir = directory.c_str();
		config.params_dir = params.c_str();
		config.dll_path = library.c_str();
		config.log = Log;
		config.allow_sleep = 1;
		lsfg_npu_local_status probe{};
		if (lsfg_npu_local_probe(&config, &probe) != LSFG_NPU_LOCAL_OK)
		{
			Log(nullptr, probe.reason);
			requested = 0;
			return state = Unavailable;
		}
		char reason[512]{};
		if (!lsfg_npu_local_check_dll(&config, reason, sizeof(reason)))
		{
			Log(nullptr, reason);
			requested = 0;
			return state = BadDll;
		}
		Log(nullptr, "LSFG: cDSP and model ready");
		return state = Ready;
	}

	extern "C" JNIEXPORT jboolean JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_lsfgNpuSelect(
		JNIEnv*, jclass, jint tier)
	{
		if (tier != 0 && (tier < 1 || tier > 4 || state.load() < Ready))
			return JNI_FALSE;
		if (requested.exchange(tier) != tier)
			reset = true;
		return JNI_TRUE;
	}

	extern "C" JNIEXPORT jint JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_lsfgNpuStatus(JNIEnv*, jclass)
	{
		return state.load();
	}

	void Discontinuity() { reset = true; }

	std::string Overlay()
	{
		if (!requested)
			return {};
		if (state == Failed)
			return " GPU (NPU fallback)";
		if (GSConfig.LsfgMultiplier != 2 || GSConfig.LsfgModel != 0)
			return " GPU";
		const auto choice = requested.load();
		const std::string label = choice == 1 ? " NPU T1 " : choice == 2 ? " NPU T2 720p " :
		                                                 choice == 3     ? " NPU T2 900p " :
		                                                                   " NPU T2 1080p ";
		if (state != Active || activeMode != choice)
			return label + "...";
		const auto tenths = (micros.load() + 50) / 100;
		return label + std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " ms";
	}

	static bool delayed{};
	bool DelayedReal() { return delayed; }
	static bool pending{};
	static uint64_t pendingCount{};
	static void Close()
	{
		// The worker still owns both AHB inputs and the output until join.
		if (pending)
		{
			lsfg_npu_t2_answer unused{};
			lsfg_npu_pipe_t2_join(pipeHandle, &unused);
			pending = false;
		}
		if (opening && pipeHandle)
			lsfg_npu_pipe_close(pipeHandle);
		if (pipeHandle)
			lsfg_npu_pipe_t2_set_cb(pipeHandle, nullptr);
		activeMode = 0;
		opening = false;
		seq = 0;
		if (state >= Starting)
			state = Ready;
	}

	void Release()
	{
		// Owner has already waited for the device. Close drains any outstanding worker before AHB teardown.
		if (opening)
		{
			std::lock_guard lock(configLock);
			Close();
		}
		if (buffer)
			vmaDestroyBuffer(allocator, buffer, allocation);
		buffer = VK_NULL_HANDLE;
		allocation = VK_NULL_HANDLE;
		transfer = {};
		Tier2::Destroy();
		mode = 0;
	}

	static bool Fail(const char* why)
	{
		Log(nullptr, why);
		Close();
		state = Failed;
		return false;
	}

	static LsfgImage& Plane(LsfgChain& chain, unsigned i)
	{
		if (i == 0)
			return chain.GammaOutput(LSFG_MIP_LEVELS - 1);
		if (i == 1)
			return chain.DeltaOutput1(LSFG_DELTA_INSTANCES - 1);
		return chain.DeltaOutput2(LSFG_DELTA_INSTANCES - 1);
	}

	static bool Allocate(LsfgChain& chain)
	{
		static_assert(LSFG_MIP_LEVELS == 7);
		VkDeviceSize size = 0;
		auto reserve = [&size](VkDeviceSize bytes) {
			auto result = size;
			size += (bytes + 255) & ~VkDeviceSize(255);
			return result;
		};
		auto& x = transfer;
		for (unsigned i = 0; i < 7; ++i)
		{
			auto& m = chain.FlowLevel(i);
			x.w[i] = m.Extent().width;
			x.h[i] = m.Extent().height;
			if (m.Format() != VK_FORMAT_R8_UNORM || !x.w[i] || !x.h[i] ||
				x.w[i] > 1920 || x.h[i] > 1920)
				return false;
			inputs[i] = reserve(x.w[i] * x.h[i]);
		}
		x.ow = (x.w[0] + 3) / 4;
		x.oh = (x.h[0] + 3) / 4;
		for (unsigned i = 0; i < 3; ++i)
		{
			auto& m = Plane(chain, i);
			if (m.Format() != VK_FORMAT_R16G16B16A16_SFLOAT ||
				m.Extent().width != x.ow || m.Extent().height != x.oh)
				return false;
			outputs[i] = reserve(x.ow * x.oh * 8);
		}
		VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
		ci.size = size;
		ci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
		VmaAllocationCreateInfo aci{};
		aci.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
		aci.preferredFlags = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
		aci.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT;
		VmaAllocationInfo info{};
		allocator = GSDeviceVK::GetInstance()->GetAllocator();
		if (vmaCreateBuffer(allocator, &ci, &aci, &buffer, &allocation, &info) != VK_SUCCESS)
			return false;
		auto* bytes = static_cast<uint8_t*>(info.pMappedData);
		if (!bytes)
		{
			vmaDestroyBuffer(allocator, buffer, allocation);
			buffer = VK_NULL_HANDLE;
			return false;
		}
		for (unsigned i = 0; i < 7; ++i)
			x.mip[i] = bytes + inputs[i];
		for (unsigned i = 0; i < 3; ++i)
			x.mot[0][i] = reinterpret_cast<uint16_t*>(bytes + outputs[i]);
		return true;
	}

	bool Prepare(LsfgChain& chain, int selected)
	{
		if (!requested && !opening)
			return false;
		std::unique_lock lock(configLock, std::try_to_lock);
		if (!lock)
		{
			reset = true;
			return false;
		}
		if (reset.exchange(false))
			Close();
		if (selected == 0 || selected != requested || state < Ready || GSConfig.LsfgMultiplier != 2 ||
			GSConfig.LsfgModel != 0 || GSConfig.LsfgDllPath != library)
		{
			if (opening)
				Close();
			return false;
		}
		if (!opening)
		{
			mode = selected;
			if (!buffer)
			{
				if (mode >= 2)
				{
					if (!Tier2::Allocate(chain.Input(0), mode))
					{
						Tier2::Destroy();
						if (buffer)
							vmaDestroyBuffer(allocator, buffer, allocation);
						buffer = VK_NULL_HANDLE;
						allocation = VK_NULL_HANDLE;
						return Fail("Tier 2 requires linear AHB, RGBA8/BGRA8 and 16:9 panel blits");
					}
				}
				else if (!Allocate(chain))
					return Fail("Incompatible Vulkan staging layout");
			}
			if (!pipeHandle)
			{
				lsfg_npu_host host{};
				host.log = Log;
				pipeHandle = lsfg_npu_pipe_new(&host);
			}
			if (!pipeHandle || !lsfg_npu_pipe_start(pipeHandle))
				return Fail("No DSP worker");
			lsfg_npu_pipe_set_connect(pipeHandle, lsfg_npu_local_open, &config);
			if (mode >= 2)
				Tier2::Start();
			opening = true;
			state = Starting;
			deadline = Clock::now() + std::chrono::seconds(8);
		}
		// No service or mapping changes while the worker is handling a pair.
		if (pending)
			return true;
		if (!lsfg_npu_pipe_service(pipeHandle, &transfer, 1, nullptr, nullptr))
		{
			if (Clock::now() > deadline)
				return Fail("DSP startup timed out, using GPU");
			return false;
		}
		if (mode >= 2 && !lsfg_npu_pipe_t2_ok(pipeHandle))
			return Fail("Tier 2 unsupported by this DSP");
		if (!lsfg_npu_pipe_motion_ok(pipeHandle))
			return Fail("Unsupported motion layout");
		return true;
	}

	static void Barrier(VkCommandBuffer cmd, LsfgImage& image, VkAccessFlags src, VkAccessFlags dst)
	{
		VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
		b.srcAccessMask = src;
		b.dstAccessMask = dst;
		b.oldLayout = image.Layout();
		b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
		b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		b.image = image.Handle();
		b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
		vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
			0, 0, nullptr, 0, nullptr, 1, &b);
		image.SetLayout(VK_IMAGE_LAYOUT_GENERAL);
	}

	static VkBufferImageCopy Region(VkDeviceSize offset, LsfgImage& image)
	{
		VkBufferImageCopy copy{};
		copy.bufferOffset = offset;
		copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
		copy.imageExtent = {image.Extent().width, image.Extent().height, 1};
		return copy;
	}

	void Readback(VkCommandBuffer cmd, LsfgChain& chain, uint64_t count)
	{
		if (mode >= 2)
			Tier2::Download(cmd, chain.Input(count));
		else
			for (unsigned i = 0; i < 7; ++i)
			{
				auto& m = chain.FlowLevel(i);
				Barrier(cmd, m, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
				auto copy = Region(inputs[i], m);
				vkCmdCopyImageToBuffer(cmd, m.Handle(), VK_IMAGE_LAYOUT_GENERAL, buffer, 1, &copy);
			}
		VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
		b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		b.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
		vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
			0, 1, &b, 0, nullptr, 0, nullptr);
	}

	// The high-resolution path submits N while presenting the interpolated
	// (N-2,N-1) and the original N-1. The input pair in LsfgChain is full resolution.
	// Never keep an extra swapchain image acquired across calls.
	static void DelayReal(VkCommandBuffer cmd, LsfgImage& prev, VkImage real)
	{
		using namespace Tier2;
		constexpr auto rd = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, wr = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
		constexpr auto present = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
		Transition(cmd, prev.Handle(), prev.Layout(), rd, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
		Transition(cmd, real, present, wr, VK_ACCESS_MEMORY_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
		VkImageCopy r{};
		r.srcSubresource = r.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
		r.extent = {prev.Extent().width, prev.Extent().height, 1};
		vkCmdCopyImage(cmd, prev.Handle(), rd, real, wr, 1, &r);
		Transition(cmd, prev.Handle(), rd, prev.Layout(), VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_MEMORY_WRITE_BIT);
		Transition(cmd, real, wr, present, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT);
	}

	static bool Pipelined(VkCommandBuffer cmd, LsfgChain& chain, uint64_t count, VkImage real)
	{
		using namespace Tier2;
		auto stop = [](const char* reason) {
			std::lock_guard lock(configLock);
			return Fail(reason);
		};
		const auto start = Clock::now();
		const auto completed = seq;
		lsfg_npu_t2_answer a{};
		if (pending)
		{
			pending = false;
			if (!lsfg_npu_pipe_t2_join(pipeHandle, &a) || !a.ok)
				return stop("T2 async DSP call failed or timed out");
			if (count != pendingCount + 1)
				return stop("T2 async frame discontinuity");
		}
		else if (completed)
		{
			return stop("T2 async input changed");
		}
		const auto joined = Clock::now();
		const bool ready = HasHistory(completed);
		if (ready && (a.ngen != 1 || a.gen[0].handle != output.handle || !a.done.has_motion || a.done.history < 3))
			return stop("T2 async missing output");

		// The prefix fence retired the previous upload and made the new download
		// visible. Consume the new pixels before reusing mapped for the old output.
		// Only after both copies can the worker reuse its two inputs and one output.
		const unsigned i = completed & 1;
		auto& cur = input[i];
		if (!Copy(cur, true))
			return stop("T2 async input copy failed");
		if (ready && !Copy(output, false))
			return stop("T2 async output copy failed");
		const auto copied = Clock::now();
		const auto wait = std::chrono::duration_cast<std::chrono::microseconds>(joined - start).count();
		const auto copies = std::chrono::duration_cast<std::chrono::microseconds>(copied - joined).count();
		const auto worker = static_cast<unsigned>((a.ms[0] + a.ms[1]) * 1000.0);
		if (OverBudget(slowFrames, worker + copies))
			return stop("T2 async over 50 ms for five frames, using GPU");
		++seq;
		auto* prev = completed ? &input[1 - i].buffer : nullptr;
		if (!lsfg_npu_pipe_t2_post(pipeHandle, seq, seq, prev, &cur.buffer, extent.width, extent.height, 50, 250, 1))
			return stop("T2 async post failed");
		pending = true;
		pendingCount = count;
		// Repeat the first original once to prime the delay. Never present an
		// interpolation beside a real image from a different pair.
		if (completed)
		{
			DelayReal(cmd, chain.Input(count - 1), real);
			delayed = true;
		}
		if (!ready)
			return false;
		micros = worker + copies;
		activeMode = mode;
		state = Active;
		if (completed <= 4 || completed % 125 == 0)
			__android_log_print(ANDROID_LOG_INFO, "LsfgNPU",
				"Tier 2 async %ux%u frame %llu, %u worker us, %lld wait us, %lld copies us",
				extent.width, extent.height, (unsigned long long)completed, worker, (long long)wait, (long long)copies);
		return true;
	}

	static bool Synthesize()
	{
		using namespace Tier2;
		auto stop = [](const char* reason) {
			std::lock_guard lock(configLock);
			return Fail(reason);
		};
		const auto start = Clock::now();
		const unsigned i = seq & 1;
		auto& cur = input[i];
		if (!Copy(cur, true))
			return stop("T2 input copy failed");
		const auto posted = Clock::now();
		++seq;
		auto* prev = seq > 1 ? &input[1 - i].buffer : nullptr;
		if (!lsfg_npu_pipe_t2_post(pipeHandle, seq, seq, prev, &cur.buffer, extent.width, extent.height, 50, 250, 1))
			return stop("T2 post failed");
		lsfg_npu_t2_answer a{};
		if (!lsfg_npu_pipe_t2_join(pipeHandle, &a) || !a.ok)
			return stop(a.map_failed ? "T2 buffer refused" : "T2 DSP call failed or timed out");
		const auto received = Clock::now();
		if (!HasHistory(seq))
			return false;
		if (a.ngen != 1 || a.gen[0].handle != output.handle || !a.done.has_motion || a.done.history < 3)
			return stop("T2 missing output");
		if (!Copy(output, false))
			return stop("T2 output copy failed");
		const auto end = Clock::now();
		const auto us = std::chrono::duration_cast<std::chrono::microseconds>(end - start).count();
		if (OverBudget(slowFrames, us))
			return stop("T2 over 50 ms for five frames, using GPU");
		micros = static_cast<unsigned>(us);
		activeMode = mode;
		state = Active;
		if (seq <= 4 || seq % 125 == 0)
		{
			const auto call = std::chrono::duration_cast<std::chrono::microseconds>(received - posted).count();
			__android_log_print(ANDROID_LOG_INFO, "LsfgNPU",
				"Tier 2 generated %ux%u frame %llu, %lld us (%lld RPC, %lld copies)", extent.width, extent.height,
				(unsigned long long)seq, (long long)us, (long long)call, (long long)(us - call));
		}
		return true;
	}

	void PresentGenerated(VkCommandBuffer cmd, VkImage target, VkExtent2D extent)
	{
		Tier2::Upload(cmd, target, extent);
	}

	bool Motion(VkCommandBuffer cmd, LsfgChain& chain, uint64_t count, VkImage real)
	{
		delayed = false;
		// Captured game images may have a different size or post-processing.
		if (mode >= 3 && real)
			return Pipelined(cmd, chain, count, real);
		if (pending)
		{
			std::lock_guard lock(configLock);
			return Fail("T2 presentation source changed");
		}
		if (mode >= 2)
			return Synthesize();
		// The prefix fence covers all earlier uses of this mapped buffer, including
		// the previous upload. No extra swapchain image is held while waiting for RPC.
		const auto start = Clock::now();
		++seq;
		lsfg_npu_pipe_post(pipeHandle, seq, seq, &transfer, 40, 100, 0, 1);
		lsfg_npu_answer answer{};
		if (!lsfg_npu_pipe_join(pipeHandle, &answer) || !answer.ok)
		{
			std::lock_guard lock(configLock);
			return Fail("DSP call failed, switching to GPU");
		}
		auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();
		if (answer.sets != 1)
		{
			if (!HasHistory(seq))
				return false;
			std::lock_guard lock(configLock);
			return Fail("No motion after warmup, switching to GPU");
		}
		// Coherent mapped memory, host writes made available by the following submit.
		lsfg_npu_pipe_mot_release(pipeHandle, seq);
		micros = static_cast<unsigned>(us);
		activeMode = mode;
		state = Active;
		if (seq == 3 || seq % 125 == 0)
			__android_log_print(ANDROID_LOG_INFO, "LsfgNPU", "Tier 1 flow %ux%u frame %llu, %lld us",
				transfer.w[0], transfer.h[0], (unsigned long long)seq, (long long)us);
		for (unsigned i = 0; i < 3; ++i)
		{
			auto& m = Plane(chain, i);
			Barrier(cmd, m, m.Layout() == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
				VK_ACCESS_TRANSFER_WRITE_BIT);
			auto copy = Region(outputs[i], m);
			vkCmdCopyBufferToImage(cmd, buffer, m.Handle(), VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
			Barrier(cmd, m, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
		}
		return true;
	}
} // namespace LsfgNpu

#endif // ARMSX2_HAS_HEXAGON
