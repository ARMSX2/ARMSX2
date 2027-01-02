// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <string>
#include <vulkan/vulkan_core.h>
namespace Vulkan
{
	class LsfgChain;
}
namespace LsfgNpu
{
	// All Vulkan entry points run on the LSFG submit thread.
	int RequestedMode();
	bool Prepare(Vulkan::LsfgChain& chain, int selected);
	void PresentGenerated(VkCommandBuffer cmd, VkImage target, VkExtent2D extent);
	void Readback(VkCommandBuffer cmd, Vulkan::LsfgChain& chain, uint64_t count);
	bool Motion(VkCommandBuffer cmd, Vulkan::LsfgChain& chain, uint64_t count, VkImage real);
	bool DelayedReal();
	void Release();
	std::string Overlay();
	void Discontinuity();
} // namespace LsfgNpu
