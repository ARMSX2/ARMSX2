// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/Renderers/Vulkan/GSDeviceVK.h"
#include "GS/Renderers/Vulkan/VKBuilders.h"
#include "GS/Renderers/Vulkan/VKStreamBuffer.h"
#include "GS/Renderers/Common/GSStreamRingGrowth.h"

#include "common/Assertions.h"
#include "common/BitUtils.h"
#include "common/Console.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <utility>

struct VKStreamBuffer::Storage
{
	VmaAllocator allocator = VK_NULL_HANDLE;
	VmaAllocation allocation = VK_NULL_HANDLE;
	VkBuffer buffer = VK_NULL_HANDLE;
	u8* host_pointer = nullptr;
	u32 size = 0;
	bool non_coherent = false;

	~Storage()
	{
		if (buffer)
			vmaDestroyBuffer(allocator, buffer, allocation);
	}
};

VKStreamBuffer::VKStreamBuffer() = default;

GSStreamRingRegistry<VKStreamBuffer>& VKStreamBuffer::Registry()
{
	static GSStreamRingRegistry<VKStreamBuffer> rings;
	return rings;
}

void VKStreamBuffer::FlushAllPendingWrites()
{
	Registry().ForEach([](VKStreamBuffer& ring) { ring.FlushPendingWrites(); });
}

VKStreamBuffer::~VKStreamBuffer()
{
	if (IsValid())
		Destroy(true);
}

bool VKStreamBuffer::Create(VkBufferUsageFlags usage, u32 size, const char* name, u32 max_size)
{
	GSDeviceVK* const dev = GSDeviceVK::GetInstance();
	Storage storage;
	if (!Allocate(storage, dev->GetAllocator(), usage, size, name, IsValid(),
			dev->GetStreamRingMemory().extra_required_flags,
			dev->GetDeviceProperties().deviceType != VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU))
		return false;

	Install(storage, usage, name, max_size);
	return true;
}

bool VKStreamBuffer::Allocate(Storage& storage, VmaAllocator allocator, VkBufferUsageFlags usage, u32 size,
	const char* name, bool dedicated, VkMemoryPropertyFlags required, bool touch)
{
	storage.size = size;
	const VkBufferCreateInfo bci = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, static_cast<VkDeviceSize>(size),
		usage, VK_SHARING_MODE_EXCLUSIVE, 0, nullptr};

	VmaAllocationCreateInfo aci = {};
	aci.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT;
	aci.usage = VMA_MEMORY_USAGE_CPU_TO_GPU;
	aci.preferredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

	// A buffer that replaces a live one (Grow) may itself be outgrown and freed. As a sub-allocation
	// that memory would stay resident inside its VMA block; a dedicated allocation hands it back to
	// the driver. The first buffer is allocated exactly as before rings could grow, so a title that
	// never grows its rings sees no change at all.
	if (dedicated)
		aci.flags |= VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;

	// Which memory the rings get was decided once, at device creation, from the driver database and
	// this device's memory-type table (GSStreamRingMemoryPolicy.h). The write-combined road is the
	// default and adds nothing, so an unnamed device gets literally the selection it had before the
	// decision existed rather than a reconstruction of it; on the two cached roads it adds the bits
	// the policy already proved some type carries.
	aci.requiredFlags |= required;

	VmaAllocationInfo ai = {};
	VkBuffer new_buffer = VK_NULL_HANDLE;
	VmaAllocation new_allocation = VK_NULL_HANDLE;
	VkResult res = vmaCreateBuffer(allocator, &bci, &aci, &new_buffer, &new_allocation, &ai);
	if (res != VK_SUCCESS && aci.requiredFlags != 0)
	{
		// The policy read the device's memory types, not this buffer's. A driver may narrow which
		// types a given buffer can live in, and if that leaves the cached road with nothing, the
		// ring still has to be allocated -- a device that cannot create its vertex buffer does not
		// start. Retry on the road every device took before this decision existed, and say so:
		// a device quietly off the road its banner names is the one failure this rung cannot
		// afford.
		Console.Error("GS/Vulkan: stream ring %s could not be allocated from the chosen memory; "
					  "falling back to the write-combined road for this ring.",
			name);
		aci.requiredFlags = 0;
		res = vmaCreateBuffer(allocator, &bci, &aci, &new_buffer, &new_allocation, &ai);
	}
	if (res != VK_SUCCESS)
	{
		LOG_VULKAN_ERROR(res, "vkCreateBuffer failed: ");
		return false;
	}

	// A ring on a memory type without HOST_COHERENT needs a real cache clean before the GPU
	// reads it; CommitMemory's deferred flush is what pays for that.
	VkMemoryPropertyFlags mem_flags = 0;
	vmaGetMemoryTypeProperties(allocator, ai.memoryType, &mem_flags);
	storage.allocator = allocator;
	storage.buffer = new_buffer;
	storage.allocation = new_allocation;
	storage.host_pointer = static_cast<u8*>(ai.pMappedData);
	storage.non_coherent = (mem_flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) == 0;

	// Touch every page of the mapping once, here, at creation, so the first-touch fault cost is
	// paid at startup instead of smeared across the ring's first lap. These are persistent
	// mappings, created once and written a little at a time every frame for the life of the
	// device -- on a device where every VkDeviceMemory allocation is a shmem GEM object faulted
	// on first touch (Turnip/msm), a 16 MiB ring at roughly 1 MiB of writes a frame takes about
	// 16 frames to be touched end to end, and each of those pages faults on its first write
	// whenever that lap gets to it. One store per page over the whole mapped range up front pays
	// that once, before anything is being timed.
	//
	// Not on a discrete GPU. There the host-visible ring lives behind the PCIe BAR rather than in
	// system memory, so there is no page to fault in and the memset is 72 MiB of write-combined
	// stores across the bus buying nothing -- paid again on every device recreation (renderer
	// switch, fullscreen toggle). Integrated and mobile parts, which is where the fault cost was
	// measured, keep it.
	if (touch)
	{
		std::memset(ai.pMappedData, 0, ai.size);
		if (storage.non_coherent)
		{
			// Same cache clean CommitMemory would issue for this range, so the pre-touch doesn't
			// leave dirty lines the GPU could read stale.
			vmaFlushAllocation(allocator, new_allocation, 0, ai.size);
		}
	}

	return true;
}

void VKStreamBuffer::Install(Storage& storage, VkBufferUsageFlags usage, const char* name, u32 max_size)
{
	// The old mapping must be flushed with its own allocator before changing handles.
	if (IsValid())
		Destroy(true);

	m_usage = usage;
	m_name = name;
	m_size = storage.size;
	m_max_size = std::max(storage.size, max_size);
	m_current_space = m_size;
	m_allocator = storage.allocator;
	m_allocation = storage.allocation;
	m_buffer = std::exchange(storage.buffer, VK_NULL_HANDLE);
	m_host_pointer = storage.host_pointer;
	m_non_coherent = storage.non_coherent;
	Registry().Add(this);
}

void VKStreamBuffer::Destroy(bool defer)
{
	m_growth.Finish();
	// A deferred destruction hands the buffer to the GPU's retirement queue, so anything committed
	// and not yet submitted still has to be cleaned. Empty on every ordinary shutdown -- the
	// device drains its command buffers first -- and the buffer is still alive here either way.
	FlushPendingWrites();

	if (m_buffer != VK_NULL_HANDLE)
	{
		if (defer)
			GSDeviceVK::GetInstance()->DeferBufferDestruction(m_buffer, m_allocation, m_allocator);
		else
			vmaDestroyBuffer(m_allocator, m_buffer, m_allocation);
	}

	m_size = 0;
	m_max_size = 0;
	m_current_offset = 0;
	m_current_gpu_position = 0;
	m_tracked_fences.clear();
	m_buffer = VK_NULL_HANDLE;
	m_allocator = VK_NULL_HANDLE;
	m_allocation = VK_NULL_HANDLE;
	m_host_pointer = nullptr;
	m_non_coherent = false;
	m_pending_flush.Reset();
	Registry().Remove(this);
}

bool VKStreamBuffer::ReserveMemory(u32 num_bytes, u32 alignment)
{
	const u32 required_bytes = num_bytes + alignment;
	if (m_growth.Busy())
		PollGrowth(required_bytes > m_size);

	// Check for sane allocations. A ring with headroom grows to hold a request larger than itself.
	if (required_bytes > m_size)
	{
		const u32 grown_size = GSStreamRingGrowth::SizeInsteadOfWait(m_size, m_max_size, required_bytes);
		if (grown_size != 0 && Grow(grown_size))
			return true;

		Console.Error("Attempting to allocate %u bytes from a %u byte stream buffer", static_cast<u32>(num_bytes),
			static_cast<u32>(m_size));
		pxFailRel("Stream buffer overflow");
		return false;
	}

	UpdateGPUPosition();

	// Is the GPU behind or up to date with our current offset?
	if (m_current_offset >= m_current_gpu_position)
	{
		const u32 remaining_bytes = m_size - m_current_offset;
		if (required_bytes <= remaining_bytes)
		{
			// Place at the current position, after the GPU position.
			m_current_offset = Common::AlignUp(m_current_offset, alignment);
			m_current_space = m_size - m_current_offset;
			return true;
		}

		// Check for space at the start of the buffer
		// We use < here because we don't want to have the case of m_current_offset ==
		// m_current_gpu_position. That would mean the code above would assume the
		// GPU has caught up to us, which it hasn't.
		if (required_bytes < m_current_gpu_position)
		{
			// Reset offset to zero, since we're allocating behind the gpu now
			m_current_offset = 0;
			m_current_space = m_current_gpu_position - 1;
			return true;
		}
	}

	// Is the GPU ahead of our current offset?
	if (m_current_offset < m_current_gpu_position)
	{
		// We have from m_current_offset..m_current_gpu_position space to use.
		const u32 remaining_bytes = m_current_gpu_position - m_current_offset;
		if (required_bytes < remaining_bytes)
		{
			// Place at the current position, since this is still behind the GPU.
			m_current_offset = Common::AlignUp(m_current_offset, alignment);
			m_current_space = m_current_gpu_position - m_current_offset - 1;
			return true;
		}
	}

	// Out of free space. Every way on from here waits for the GPU, unless the ring grows. The
	// completed counter is only as fresh as the last poll, so before deciding to grow, find out
	// whether the GPU has already freed the space.
	if (m_max_size > m_size)
	{
		const u64 completed = GSDeviceVK::GetInstance()->GetCompletedFenceCounter();
		GSDeviceVK::GetInstance()->ScanForCommandBufferCompletion();
		if (GSDeviceVK::GetInstance()->GetCompletedFenceCounter() != completed)
			return ReserveMemory(num_bytes, alignment);
	}

	const u32 grown_size = GSStreamRingGrowth::SizeInsteadOfWait(m_size, m_max_size, required_bytes);
	if (grown_size != 0 && !m_growth.Busy())
	{
		// Keep using submitted space in this ring until the new mapping is ready. If
		// the current command buffer owns the space, the caller submits and retries.
		if (!BeginGrowth(grown_size) && Grow(grown_size))
			return true;
	}

	// Can we find a submitted fence to wait on that will give us enough memory?
	ClearSpace space;
	if (FindClearSpace(required_bytes, &space) &&
		m_tracked_fences[space.fence_index].first != GSDeviceVK::GetInstance()->GetCurrentFenceCounter())
	{
		WaitForClearSpace(space);
		const u32 align_diff = Common::AlignUp(m_current_offset, alignment) - m_current_offset;
		m_current_offset += align_diff;
		m_current_space -= align_diff;
		return true;
	}

	// We tried everything we could, and still couldn't get anything. This means that too much space
	// in the buffer is being used by the command buffer currently being recorded. Therefore, the
	// only option is to execute it, and wait until it's done.
	return false;
}

void VKStreamBuffer::CommitMemory(u32 final_num_bytes)
{
	pxAssert((m_current_offset + final_num_bytes) <= m_size);
	pxAssert(final_num_bytes <= m_current_space);

	// A non-coherent ring's writes have to be cleaned out of the CPU's caches before the GPU reads
	// them, and the GPU cannot read any of this until the queue submission that consumes it. So
	// the region is recorded rather than cleaned: FlushPendingWrites cleans the lot once, at the
	// submit. Cache maintenance is priced per byte and the call is priced per call, and this pays
	// the call price once per ring per submit instead of once per commit for the same bytes.
	//
	// A coherent ring records nothing and calls nothing. vmaFlushAllocation returned immediately
	// on a coherent type anyway, so that is the same behaviour with the call taken out.
	if (m_non_coherent && !m_pending_flush.Add(m_current_offset, final_num_bytes))
	{
		// Only reachable if the ring wrapped twice with the first wrap still unflushed, which
		// needs a fence to have completed, which needs a submit, which would have flushed. Handled
		// rather than asserted: falling back to a flush here is exactly the old behaviour.
		FlushPendingWrites();
		m_pending_flush.Add(m_current_offset, final_num_bytes);
	}

	m_current_offset += final_num_bytes;
	m_current_space -= final_num_bytes;
	UpdateCurrentFencePosition();
}

void VKStreamBuffer::FlushPendingWrites()
{
	if (m_pending_flush.IsEmpty())
		return;

	for (u32 i = 0; i < m_pending_flush.count; i++)
	{
		const GSStreamRingFlushRanges::Range& range = m_pending_flush.ranges[i];
		// VMA rounds the range out to nonCoherentAtomSize before issuing the clean. Safe here: a
		// clean writes back and never invalidates, and nothing but the CPU ever writes a ring.
		vmaFlushAllocation(m_allocator, m_allocation, range.begin, range.size());
	}

	m_pending_flush.Reset();
}

void VKStreamBuffer::UpdateCurrentFencePosition()
{
	// Has the offset changed since the last fence?
	const u64 counter = GSDeviceVK::GetInstance()->GetCurrentFenceCounter();
	if (!m_tracked_fences.empty() && m_tracked_fences.back().first == counter)
	{
		// Still haven't executed a command buffer, so just update the offset.
		m_tracked_fences.back().second = m_current_offset;
		return;
	}

	// New buffer, so update the GPU position while we're at it.
	m_tracked_fences.emplace_back(counter, m_current_offset);
}

void VKStreamBuffer::UpdateGPUPosition()
{
	auto start = m_tracked_fences.begin();
	auto end = start;

	const u64 completed_counter = GSDeviceVK::GetInstance()->GetCompletedFenceCounter();
	while (end != m_tracked_fences.end() && completed_counter >= end->first)
	{
		m_current_gpu_position = end->second;
		++end;
	}

	if (start != end)
	{
		m_tracked_fences.erase(start, end);
		if (m_current_offset == m_current_gpu_position)
		{
			// GPU is all caught up now.
			m_current_offset = 0;
			m_current_gpu_position = 0;
			m_current_space = m_size;
		}
	}
}

bool VKStreamBuffer::FindClearSpace(u32 num_bytes, ClearSpace* out) const
{
	u32 new_offset = 0;
	u32 new_space = 0;
	u32 new_gpu_position = 0;

	auto iter = std::find_if(m_tracked_fences.begin(), m_tracked_fences.end(), [&, this](const auto& iter) {
		// Would this fence bring us in line with the GPU?
		// This is the "last resort" case, where a command buffer execution has been forced
		// after no additional data has been written to it, so we can assume that after the
		// fence has been signaled the entire buffer is now consumed.
		u32 gpu_position = iter.second;
		if (m_current_offset == gpu_position)
		{
			new_offset = 0;
			new_space = m_size;
			new_gpu_position = 0;
			return true;
		}

		// Assuming that we wait for this fence, are we allocating in front of the GPU?
		if (m_current_offset > gpu_position)
		{
			// This would suggest the GPU has now followed us and wrapped around, so we have from
			// m_current_position..m_size free, as well as and 0..gpu_position.
			const u32 remaining_space_after_offset = m_size - m_current_offset;
			if (remaining_space_after_offset >= num_bytes)
			{
				// Switch to allocating in front of the GPU, using the remainder of the buffer.
				new_offset = m_current_offset;
				new_space = m_size - m_current_offset;
				new_gpu_position = gpu_position;
				return true;
			}

			// We can wrap around to the start, behind the GPU, if there is enough space.
			// We use > here because otherwise we'd end up lining up with the GPU, and then the
			// allocator would assume that the GPU has consumed what we just wrote.
			if (gpu_position > num_bytes)
			{
				new_offset = 0;
				new_space = gpu_position - 1;
				new_gpu_position = gpu_position;
				return true;
			}
		}
		else
		{
			// We're currently allocating behind the GPU. This would give us between the current
			// offset and the GPU position worth of space to work with. Again, > because we can't
			// align the GPU position with the buffer offset.
			u32 available_space_inbetween = gpu_position - m_current_offset;
			if (available_space_inbetween > num_bytes)
			{
				// Leave the offset as-is, but update the GPU position.
				new_offset = m_current_offset;
				new_space = available_space_inbetween - 1;
				new_gpu_position = gpu_position;
				return true;
			}
		}
		return false;
	});

	if (iter == m_tracked_fences.end())
		return false;

	out->fence_index = static_cast<size_t>(iter - m_tracked_fences.begin());
	out->offset = new_offset;
	out->space = new_space;
	out->gpu_position = new_gpu_position;
	return true;
}

void VKStreamBuffer::WaitForClearSpace(const ClearSpace& space)
{
	const auto iter = m_tracked_fences.begin() + space.fence_index;

	// Wait until this fence is signaled. This will fire the callback, updating the GPU position.
	GSDeviceVK::GetInstance()->WaitForFenceCounter(iter->first);
	m_tracked_fences.erase(
		m_tracked_fences.begin(), m_current_offset == iter->second ? m_tracked_fences.end() : iter + 1);
	m_current_offset = space.offset;
	m_current_space = space.space;
	m_current_gpu_position = space.gpu_position;
}

bool VKStreamBuffer::BeginGrowth(u32 size)
{
	GSDeviceVK* const dev = GSDeviceVK::GetInstance();
	if (this != &dev->GetTextureUploadBuffer())
		return false;

	const VmaAllocator allocator = dev->GetUploadGrowthAllocator();
	if (!allocator)
		return false;

	const VkMemoryPropertyFlags required = dev->GetStreamRingMemory().extra_required_flags;
	const bool touch = dev->GetDeviceProperties().deviceType != VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
	return m_growth.Start([allocator, usage = m_usage, size, name = m_name, required, touch](Storage& storage) {
		Threading::SetNameOfCurrentThread("GS upload");
		Allocate(storage, allocator, usage, size, name, true, required, touch);
	});
}

void VKStreamBuffer::PollGrowth(bool must_finish)
{
	auto storage = must_finish ? m_growth.Finish() : m_growth.TakeReady();
	if (!storage)
		return;
	if (!storage->buffer)
	{
		GrowthFailed(storage->size);
		return;
	}

	const u32 old_size = m_size;
	Install(*storage, m_usage, m_name, m_max_size);
	GrowthComplete(old_size);
}

void VKStreamBuffer::GrowthFailed(u32 size)
{
	Console.Error("GS/Vulkan: stream ring %s could not grow from %u to %u bytes; waiting on the GPU instead.",
		m_name, m_size, size);
	m_max_size = m_size;
}

bool VKStreamBuffer::Grow(u32 new_size)
{
	const u32 old_size = m_size;

	// Create keeps the old buffer alive on failure, and a ring that cannot grow once is not asked
	// again: from then on it waits, as it would have without growth.
	if (!Create(m_usage, new_size, m_name, m_max_size))
	{
		GrowthFailed(new_size);
		return false;
	}

	GrowthComplete(old_size);
	return true;
}

void VKStreamBuffer::GrowthComplete(u32 old_size)
{
	Console.WriteLn("GS/Vulkan: stream ring %s grew from %u to %u KiB.", m_name, old_size >> 10, m_size >> 10);

	GSDeviceVK::GetInstance()->OnStreamRingReplaced(*this);
}
