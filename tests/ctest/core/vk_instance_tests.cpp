// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GS/GS.h"
#include "GS/Renderers/Vulkan/GSDeviceVK.h"
#include "StubHostTasks.h"
#include "common/Error.h"

#include <gtest/gtest.h>

namespace
{
	std::vector<u32> layer_counts;
	int lookups;

	class VkInstanceFailure : public ::testing::Test
	{
		const bool old_debug = GSConfig.UseDebugDevice;
		const bool old_labels = GSConfig.DebugLabels;
		bool loaded = false;

		void SetUp() override
		{
			// Own the loader for this test. Replace its entry points before any driver call.
			ASSERT_FALSE(Vulkan::IsVulkanLibraryLoaded());
			Error error;
			loaded = Vulkan::LoadVulkanLibrary(&error);
			if (!loaded)
				GTEST_SKIP() << error.GetDescription();

			StubHost::TakeErrorReports();
			StubHost::allow_surfaceless_window = true;
			layer_counts.clear();
			lookups = 0;
			vkEnumerateInstanceExtensionProperties = [](const char*, u32* count, VkExtensionProperties* props) {
				*count = 1;
				if (props)
					*props = {VK_EXT_DEBUG_UTILS_EXTENSION_NAME, 1};
				return VK_SUCCESS;
			};
			vkCreateInstance = [](const VkInstanceCreateInfo* info, const VkAllocationCallbacks*, VkInstance*) {
				layer_counts.push_back(info->enabledLayerCount);
				return VK_ERROR_INITIALIZATION_FAILED;
			};
			vkGetInstanceProcAddr = [](VkInstance, const char*) -> PFN_vkVoidFunction {
				++lookups;
				return nullptr;
			};
		}

		void TearDown() override
		{
			if (!loaded)
				return;
			GSConfig.UseDebugDevice = old_debug;
			GSConfig.DebugLabels = old_labels;
			StubHost::allow_surfaceless_window = false;
			Vulkan::UnloadVulkanLibrary();
		}

	protected:
		void CheckFailure(bool validation, bool labels, const std::vector<u32>& expected)
		{
			GSConfig.UseDebugDevice = validation;
			GSConfig.DebugLabels = labels;
			auto device = std::make_unique<GSDeviceVK>();
			EXPECT_FALSE(device->Create(GSVSyncMode::Disabled, false));
			EXPECT_EQ(layer_counts, expected);
			EXPECT_EQ(lookups, 0);
			const auto errors = StubHost::TakeErrorReports();
			ASSERT_EQ(errors.size(), 1u);
			EXPECT_NE(errors[0].message.find("Failed to create Vulkan instance"), std::string::npos);
		}
	};

	TEST_F(VkInstanceFailure, NoDebug)
	{
		CheckFailure(false, false, {0});
	}

	TEST_F(VkInstanceFailure, ValidationRetry)
	{
		CheckFailure(true, false, {1, 0});
	}

	TEST_F(VkInstanceFailure, LabelsOnlyRetry)
	{
		CheckFailure(false, true, {0, 0});
	}
} // namespace
