// SPDX-License-Identifier: GPL-3.0-or-later
// Included from LsfgNpu.cpp. One linear RGBA image at a time crosses Vulkan's
// host boundary. Two distinct inputs stay live until the DSP consumes the pair.
namespace Tier2
{
	struct Surface
	{
		AHardwareBuffer* handle{};
		lsfg_npu_t2_buf buffer{-1, 0, 0, -1, nullptr};
	};
	static Surface input[2], output;
	static vk::Image scratch;
	static VkExtent2D extent{};
	static uint8_t* mapped{};
	static unsigned slowFrames{};

	static int Share(AHardwareBuffer* handle, size_t needed)
	{
		// Use the NDK's handle transfer, not private native_handle_t definitions.
		// The Odin's linear RGBA allocation has the pixel plane in the first fd.
		int sv[2], result = -1;
		if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv))
			return -1;
		if (AHardwareBuffer_sendHandleToUnixSocket(handle, sv[0]) == 0)
		{
			char data[4096];
			iovec io{data, sizeof(data)};
			alignas(cmsghdr) char ctl[CMSG_SPACE(sizeof(int) * 64)]{};
			msghdr m{};
			m.msg_iov = &io;
			m.msg_iovlen = 1;
			m.msg_control = ctl;
			m.msg_controllen = sizeof(ctl);
			if (recvmsg(sv[1], &m, MSG_DONTWAIT | MSG_CMSG_CLOEXEC) > 0)
			{
				for (auto* c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c))
				{
					if (c->cmsg_type != SCM_RIGHTS || c->cmsg_level != SOL_SOCKET)
						continue;
					auto* fds = reinterpret_cast<int*>(CMSG_DATA(c));
					for (size_t j = 0; j < (c->cmsg_len - CMSG_LEN(0)) / sizeof(int); ++j)
					{
						const int fd = fds[j];
						const off_t size = lseek(fd, 0, SEEK_END);
						if (size > 0)
							lseek(fd, 0, SEEK_SET);
						if (j == 0 && size >= static_cast<off_t>(needed) && result < 0 && !(m.msg_flags & MSG_CTRUNC))
							result = fd;
						else
							close(fd);
					}
				}
			}
		}
		close(sv[0]);
		close(sv[1]);
		return result;
	}

	static bool Make(Surface& s)
	{
		AHardwareBuffer_Desc d{};
		d.width = extent.width;
		d.height = extent.height;
		d.layers = 1;
		d.format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
		d.usage = AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN | AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN |
		          AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT;
		if (AHardwareBuffer_allocate(&d, &s.handle))
			return false;
		AHardwareBuffer_describe(s.handle, &d);
		if (d.stride < extent.width || d.stride > extent.width + 1024 || d.height != extent.height ||
			d.format != AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM)
			return false;
		const uint32_t row = d.stride * 4, bytes = row * d.height;
		s.buffer = {Share(s.handle, bytes), row, bytes, 0, s.handle};
		return s.buffer.fd >= 0;
	}

	static int Take(void*, uint32_t w, uint32_t h, int want, lsfg_npu_t2_buf* out)
	{
		if (want != 1 || w != extent.width || h != extent.height)
			return 0;
		*out = output.buffer;
		return 1;
	}

	static void Destroy()
	{
		for (Surface* s : {&input[0], &input[1], &output})
		{
			if (s->buffer.fd >= 0)
				close(s->buffer.fd);
			if (s->handle)
				AHardwareBuffer_release(s->handle);
			*s = Surface{};
		}
		scratch = vk::Image{};
		mapped = nullptr;
		extent = {};
	}

	static bool Supported(VkFormat format)
	{
		VkFormatProperties props{};
		vkGetPhysicalDeviceFormatProperties(GSDeviceVK::GetInstance()->GetPhysicalDevice(), format, &props);
		constexpr VkFormatFeatureFlags flags = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT |
		                                       VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
		return (props.optimalTilingFeatures & flags) == flags;
	}

	static bool Allocate(LsfgImage& frame, int mode)
	{
		const auto src = frame.Extent();
		const auto format = frame.Format();
		if (format != VK_FORMAT_R8G8B8A8_UNORM && format != VK_FORMAT_B8G8R8A8_UNORM)
			return false;
		if (!Supported(format) || !Supported(VK_FORMAT_R8G8B8A8_UNORM))
			return false;
		const auto size = OutputSize(mode, src.width, src.height);
		if (!size.width)
			return false;
		const bool portrait = src.width < src.height;
		extent = {size.width, size.height};
		if (!Make(input[0]) || !Make(input[1]) || !Make(output))
			return false;
		const uint32_t w = portrait ? 270 : 480, h = portrait ? 480 : 270;
		for (unsigned l = 0; l < 7; l++)
		{
			transfer.w[l] = w >> l;
			transfer.h[l] = h >> l;
		}
		transfer.ow = (w + 3) / 4;
		transfer.oh = (h + 3) / 4;

		VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
		ci.imageType = VK_IMAGE_TYPE_2D;
		ci.format = VK_FORMAT_R8G8B8A8_UNORM;
		ci.extent = {extent.width, extent.height, 1};
		ci.mipLevels = ci.arrayLayers = 1;
		ci.samples = VK_SAMPLE_COUNT_1_BIT;
		ci.tiling = VK_IMAGE_TILING_OPTIMAL;
		ci.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
		allocator = GSDeviceVK::GetInstance()->GetAllocator();
		scratch = MemoryAllocator(allocator).CreateImage(ci);
		if (!scratch)
			return false;
		VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
		bi.size = extent.width * extent.height * 4;
		bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
		VmaAllocationCreateInfo aci{};
		aci.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
		aci.preferredFlags = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
		aci.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT;
		VmaAllocationInfo info{};
		if (vmaCreateBuffer(allocator, &bi, &aci, &buffer, &allocation, &info) != VK_SUCCESS)
			return false;
		mapped = static_cast<uint8_t*>(info.pMappedData);
		return mapped != nullptr;
	}

	static void Start()
	{
		lsfg_npu_t2_cb cb{};
		cb.acquire_out = Take;
		lsfg_npu_pipe_t2_set_cb(pipeHandle, &cb);
		lsfg_npu_pipe_t2_set_rot(pipeHandle, 0);
		lsfg_npu_pipe_set_bacteria(pipeHandle, 0);
		slowFrames = 0;
	}

	static void Transition(VkCommandBuffer cmd, VkImage image, VkImageLayout oldLayout, VkImageLayout layout,
		VkAccessFlags src, VkAccessFlags dst)
	{
		VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
		b.srcAccessMask = src;
		b.dstAccessMask = dst;
		b.oldLayout = oldLayout;
		b.newLayout = layout;
		b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		b.image = image;
		b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
		vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
			0, 0, nullptr, 0, nullptr, 1, &b);
	}

	static VkBufferImageCopy Region()
	{
		VkBufferImageCopy r{};
		r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
		r.imageExtent = {extent.width, extent.height, 1};
		return r;
	}

	static void Blit(VkCommandBuffer cmd, VkImage from, VkExtent2D a, VkImage to, VkExtent2D b)
	{
		VkImageBlit r{};
		r.srcSubresource = r.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
		r.srcOffsets[1] = {int32_t(a.width), int32_t(a.height), 1};
		r.dstOffsets[1] = {int32_t(b.width), int32_t(b.height), 1};
		vkCmdBlitImage(cmd, from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r, VK_FILTER_LINEAR);
	}

	static void Download(VkCommandBuffer cmd, LsfgImage& src)
	{
		constexpr auto rd = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, wr = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
		Transition(cmd, src.Handle(), src.Layout(), rd, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
		Transition(cmd, *scratch, VK_IMAGE_LAYOUT_UNDEFINED, wr, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
		Blit(cmd, src.Handle(), src.Extent(), *scratch, extent);
		Transition(cmd, src.Handle(), rd, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT);
		Transition(cmd, *scratch, wr, rd, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
		auto r = Region();
		vkCmdCopyImageToBuffer(cmd, *scratch, rd, buffer, 1, &r);
	}

	static void Upload(VkCommandBuffer cmd, VkImage target, VkExtent2D size)
	{
		constexpr auto rd = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, wr = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
		Transition(cmd, *scratch, VK_IMAGE_LAYOUT_UNDEFINED, wr, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
		auto r = Region();
		vkCmdCopyBufferToImage(cmd, buffer, *scratch, wr, 1, &r);
		Transition(cmd, *scratch, wr, rd, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
		Transition(cmd, target, VK_IMAGE_LAYOUT_UNDEFINED, wr, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
		Blit(cmd, *scratch, extent, target, size);
		Transition(cmd, target, wr, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
	}

	static bool Copy(Surface& s, bool toDsp)
	{
		void* ptr = nullptr;
		const uint64_t access = toDsp ? AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN : AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN;
		if (AHardwareBuffer_lock(s.handle, access, -1, nullptr, &ptr))
			return false;
		const size_t row = extent.width * 4;
		auto* bytes = static_cast<uint8_t*>(ptr);
		if (bytes)
		{
			if (s.buffer.stride == row)
				std::memcpy(toDsp ? bytes : mapped, toDsp ? mapped : bytes, row * extent.height);
			else
				for (unsigned y = 0; y < extent.height; y++)
				{
					auto* p = bytes + y * s.buffer.stride;
					auto* q = mapped + y * row;
					std::memcpy(toDsp ? p : q, toDsp ? q : p, row);
				}
		}
		return AHardwareBuffer_unlock(s.handle, nullptr) == 0 && bytes;
	}
} // namespace Tier2
