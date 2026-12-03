// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/Renderers/Vulkan/VKPresentThread.h"

#include "GS/Renderers/Vulkan/VKSwapChain.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <thread>

namespace VKPresentThread
{
	namespace
	{
		std::mutex s_mutex;
		std::condition_variable s_work_cv, s_done_cv;
		std::deque<Job> s_jobs;
		u32 s_pending = 0;
		bool s_stop = false;
		std::thread s_thread;
		VkDevice s_device = VK_NULL_HANDLE;
		std::atomic<u32> s_presented_generated{0};

		void Loop()
		{
			for (;;)
			{
				Job job;
				{
					std::unique_lock lock(s_mutex);
					s_work_cv.wait(lock, [] { return s_stop || !s_jobs.empty(); });
					if (s_jobs.empty())
						return;
					job = s_jobs.front();
					s_jobs.pop_front();
				}
				// The images are done first, so the presents below find nothing to wait for on the CPU.
				vkWaitForFences(s_device, 1, &job.fence, VK_TRUE, 250ull * 1000 * 1000);
				// Every image goes out, so none stays acquired and every wait semaphore is consumed. VK_SUBOPTIMAL_KHR is a
				// success code: the frame was presented.
				u32 generated = 0;
				for (u32 i = 0; i < job.count; i++)
				{
					const VkPresentInfoKHR present = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, nullptr, 1, &job.waits[i], 1,
						job.swap_chain->GetSwapChainPtr(), &job.images[i], nullptr};
					VkResult res;
					{
						std::lock_guard queue_lock(QueueMutex());
						res = vkQueuePresentKHR(job.queue, &present);
					}
					if (i + 1 < job.count && (res == VK_SUCCESS || res == VK_SUBOPTIMAL_KHR))
						generated++;
				}
				s_presented_generated.fetch_add(generated, std::memory_order_relaxed);
				{
					std::lock_guard lock(s_mutex);
					s_pending--;
				}
				s_done_cv.notify_all();
			}
		}
	} // namespace

	std::mutex& QueueMutex()
	{
		static std::mutex mutex;
		return mutex;
	}

	void Start(VkDevice device)
	{
		if (s_thread.joinable())
			return;
		s_device = device;
		s_stop = false;
		s_thread = std::thread(Loop);
	}

	void Stop()
	{
		if (!s_thread.joinable())
			return;
		{
			std::lock_guard lock(s_mutex);
			s_stop = true;
		}
		s_work_cv.notify_all();
		s_thread.join();
		s_device = VK_NULL_HANDLE;
	}

	bool IsRunning()
	{
		return s_thread.joinable();
	}

	void Push(const Job& job)
	{
		{
			std::lock_guard lock(s_mutex);
			s_jobs.push_back(job);
			s_pending++;
		}
		s_work_cv.notify_one();
	}

	void WaitPending(u32 pending)
	{
		if (!s_thread.joinable())
			return;
		std::unique_lock lock(s_mutex);
		s_done_cv.wait(lock, [pending] { return s_pending <= pending; });
	}

	void Flush()
	{
		WaitPending(0);
	}

	u32 TakePresentedGenerated()
	{
		return s_presented_generated.exchange(0, std::memory_order_relaxed);
	}
} // namespace VKPresentThread
