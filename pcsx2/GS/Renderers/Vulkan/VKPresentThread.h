// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/Renderers/Vulkan/VKLoader.h"

#include "common/Pcsx2Defs.h"

#include <mutex>

class VKSwapChain;

/// Presents frame generation's frames from a thread of its own. On Turnip / KGSL, vkQueuePresentKHR waits on the CPU
/// for the GPU work its semaphores wait on, so presenting on the GS thread held the emulator 12-17 ms per present: the
/// game slowed and few generated frames reached the screen. Frame generation hands each real frame's presents over (its
/// generated frames, then the real one, in that order); the thread waits for the submission's fence and presents them,
/// while the GS thread records, submits and goes on.
///
/// On Adreno the graphics and present queue are one VkQueue, which Vulkan wants used by one thread at a time: every
/// submit and present on the GS device takes QueueMutex(), and whatever presents on its own, acquires a swap chain image
/// (acquire and present on one swap chain must not overlap), idles the device or retires the swap chain calls Flush()
/// first. Frame generation's own acquires come after WaitPending(0) at the start of its frame.
namespace VKPresentThread
{
	inline constexpr u32 MAX_PRESENTS = 4;

	struct Job
	{
		VKSwapChain* swap_chain = nullptr;
		VkQueue queue = VK_NULL_HANDLE;
		VkFence fence = VK_NULL_HANDLE; ///< the submission that made the images, waited before presenting
		u32 count = 0; ///< the last one is the real frame
		u32 images[MAX_PRESENTS] = {};
		VkSemaphore waits[MAX_PRESENTS] = {}; ///< one per present, signalled by that submission
	};

	std::mutex& QueueMutex();

	/// Starts the thread if it is not running. GS thread.
	void Start(VkDevice device);
	/// Puts out every job handed over, then stops the thread. GS thread.
	void Stop();
	bool IsRunning();

	/// Hands one real frame's presents over. GS thread.
	void Push(const Job& job);
	/// Waits until at most [pending] jobs are still to be presented. GS thread.
	void WaitPending(u32 pending);
	/// Waits until every job has been presented; returns at once with the thread stopped.
	void Flush();

	/// Generated frames presented since the last call (VK_SUCCESS or VK_SUBOPTIMAL_KHR), for the display rate.
	u32 TakePresentedGenerated();
} // namespace VKPresentThread
