// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Which optional extensions GSDeviceVK ends up with on the drivers it runs on, and which features it asks the
// driver for. An extension in the driver's list does not promise its feature, and vkCreateDevice fails outright on
// a feature the driver does not have, so a device that asks unseen does not open at all. The driver tables are
// what the renderer's log shows on the real ones.

#include "FakeVulkanDriver.h"

#include <map>

namespace
{
	using FakeVulkan::Gpu;
	using Names = std::set<std::string>;

	Gpu Turnip()
	{
		return {
			.name = "Turnip Adreno (TM) 650",
			.vendor_id = GpuVendorID::Qualcomm,
			.driver_id = VK_DRIVER_ID_MESA_TURNIP,
			.driver_info = "Mesa 27.0.0-devel (git-axfl3-001)",
			.extensions = {"VK_KHR_swapchain", "VK_KHR_swapchain_maintenance1", "VK_EXT_swapchain_maintenance1",
				"VK_KHR_push_descriptor", "VK_EXT_provoking_vertex", "VK_EXT_memory_budget",
				"VK_EXT_rasterization_order_attachment_access", "VK_ARM_rasterization_order_attachment_access",
				"VK_EXT_attachment_feedback_loop_layout", "VK_EXT_attachment_feedback_loop_dynamic_state",
				"VK_EXT_line_rasterization", "VK_KHR_driver_properties", "VK_EXT_image_compression_control",
				"VK_EXT_descriptor_indexing", "VK_KHR_vulkan_memory_model", "VK_EXT_robustness2",
				"VK_KHR_shader_float16_int8", "VK_EXT_host_query_reset"},
			.features = {"provokingVertexLast", "bresenhamLines", "rasterizationOrderColorAttachmentAccess",
				"rasterizationOrderDepthAttachmentAccess", "attachmentFeedbackLoopLayout",
				"attachmentFeedbackLoopDynamicState", "swapchainMaintenance1", "vulkanMemoryModel", "nullDescriptor",
				"shaderFloat16", "imageCompressionControl", "shaderSampledImageArrayNonUniformIndexing",
				"runtimeDescriptorArray", "descriptorBindingPartiallyBound", "hostQueryReset"},
		};
	}

	Gpu Malisx2()
	{
		return {
			.name = "Mali-G615 MC6",
			.vendor_id = GpuVendorID::ARM,
			.driver_id = VK_DRIVER_ID_ARM_PROPRIETARY,
			.driver_info = "v1.r44p1-malisx2.0.5.0.sf2e81294bfa3",
			.extensions = {"VK_KHR_swapchain", "VK_KHR_push_descriptor", "VK_EXT_provoking_vertex", "VK_EXT_memory_budget",
				"VK_EXT_rasterization_order_attachment_access", "VK_ARM_rasterization_order_attachment_access",
				"VK_EXT_line_rasterization", "VK_KHR_driver_properties", "VK_EXT_device_fault",
				"VK_EXT_descriptor_indexing", "VK_KHR_shader_float16_int8"},
			.features = {"provokingVertexLast", "bresenhamLines", "rasterizationOrderColorAttachmentAccess",
				"rasterizationOrderDepthAttachmentAccess", "deviceFault", "shaderSampledImageArrayNonUniformIndexing",
				"runtimeDescriptorArray", "descriptorBindingPartiallyBound"},
		};
	}

	Gpu Honeykrisp()
	{
		return {
			.name = "Apple M2 Max (G14C B1)",
			.vendor_id = 0x10005,
			.driver_id = VK_DRIVER_ID_MESA_HONEYKRISP,
			.driver_info = "Mesa 26.3.2",
			.extensions = {"VK_KHR_swapchain", "VK_KHR_swapchain_maintenance1", "VK_EXT_swapchain_maintenance1",
				"VK_KHR_push_descriptor", "VK_EXT_provoking_vertex", "VK_KHR_calibrated_timestamps",
				"VK_EXT_calibrated_timestamps", "VK_EXT_attachment_feedback_loop_layout", "VK_EXT_line_rasterization",
				"VK_KHR_driver_properties", "VK_EXT_descriptor_indexing", "VK_KHR_vulkan_memory_model",
				"VK_EXT_robustness2", "VK_KHR_shader_float16_int8"},
			.features = {"provokingVertexLast", "bresenhamLines", "attachmentFeedbackLoopLayout", "swapchainMaintenance1",
				"vulkanMemoryModel", "nullDescriptor", "shaderFloat16", "shaderSampledImageArrayNonUniformIndexing",
				"runtimeDescriptorArray", "descriptorBindingPartiallyBound"},
		};
	}

	/// The optional extensions the device settled on.
	Names Settled()
	{
		const GSDeviceVK::OptionalExtensions& oe = GSDeviceVK::GetInstance()->GetOptionalExtensions();
		Names names;
#define ADD(name) \
	if (oe.name) \
	names.insert(#name)
		ADD(vk_ext_provoking_vertex);
		ADD(vk_ext_memory_budget);
		ADD(vk_calibrated_timestamps);
		ADD(vk_calibrated_timestamps_is_khr);
		ADD(vk_ext_rasterization_order_attachment_access);
		ADD(vk_ext_roaa_depth);
		ADD(vk_ext_full_screen_exclusive);
		ADD(vk_ext_line_rasterization);
		ADD(vk_swapchain_maintenance1);
		ADD(vk_khr_push_descriptor);
		ADD(vk_khr_driver_properties);
		ADD(vk_ext_attachment_feedback_loop_layout);
		ADD(vk_ext_attachment_feedback_loop_dynamic_state);
		ADD(vk_ext_fragment_shader_interlock);
		ADD(vk_khr_vulkan_memory_model);
		ADD(vk_ext_robustness2_null_descriptor);
		ADD(vk_khr_shader_float16_int8);
		ADD(vk_ext_device_fault);
		ADD(vk_ext_image_compression_control);
		ADD(vk_ext_descriptor_indexing);
		ADD(vk_ext_host_query_reset);
#undef ADD
		return names;
	}

	class VkDeviceFeatures : public FakeVulkan::DeviceTest
	{
	};
} // namespace

TEST_F(VkDeviceFeatures, Turnip)
{
	Open(Turnip(), "");
	ASSERT_EQ(FakeVulkan::state.create_device_result, VK_SUCCESS);
	EXPECT_EQ(Settled(), (Names{"vk_khr_push_descriptor", "vk_ext_provoking_vertex", "vk_ext_memory_budget",
							 "vk_ext_rasterization_order_attachment_access", "vk_ext_roaa_depth",
							 "vk_ext_attachment_feedback_loop_layout", "vk_ext_attachment_feedback_loop_dynamic_state",
							 "vk_ext_line_rasterization", "vk_khr_driver_properties", "vk_ext_image_compression_control",
							 "vk_ext_descriptor_indexing", "vk_khr_vulkan_memory_model", "vk_ext_robustness2_null_descriptor",
							 "vk_khr_shader_float16_int8", "vk_ext_host_query_reset"}));
	// Everything it has but the swap chain extension's, which a device with no window does not ask for.
	Names features = Turnip().features;
	features.erase("swapchainMaintenance1");
	EXPECT_EQ(FakeVulkan::state.enabled_features, features);
}

TEST_F(VkDeviceFeatures, Malisx2)
{
	Open(Malisx2(), "");
	ASSERT_EQ(FakeVulkan::state.create_device_result, VK_SUCCESS);
	// It lists VK_KHR_shader_float16_int8 without shaderFloat16.
	EXPECT_EQ(Settled(),
		(Names{"vk_khr_push_descriptor", "vk_ext_provoking_vertex", "vk_ext_memory_budget",
			"vk_ext_rasterization_order_attachment_access", "vk_ext_roaa_depth", "vk_ext_line_rasterization",
			"vk_khr_driver_properties", "vk_ext_device_fault", "vk_ext_descriptor_indexing"}));
	EXPECT_EQ(FakeVulkan::state.enabled_features, Malisx2().features);
}

TEST_F(VkDeviceFeatures, Honeykrisp)
{
	Open(Honeykrisp(), "");
	ASSERT_EQ(FakeVulkan::state.create_device_result, VK_SUCCESS);
	EXPECT_EQ(Settled(),
		(Names{"vk_khr_push_descriptor", "vk_ext_provoking_vertex", "vk_calibrated_timestamps",
			"vk_calibrated_timestamps_is_khr", "vk_ext_attachment_feedback_loop_layout", "vk_ext_line_rasterization",
			"vk_khr_driver_properties", "vk_ext_descriptor_indexing", "vk_khr_vulkan_memory_model",
			"vk_ext_robustness2_null_descriptor", "vk_khr_shader_float16_int8"}));
	Names features = Honeykrisp().features;
	features.erase("swapchainMaintenance1");
	EXPECT_EQ(FakeVulkan::state.enabled_features, features);
}

TEST_F(VkDeviceFeatures, ADriverWithNoneOfTheOptionalExtensions)
{
	Open({.name = "Plain", .extensions = {"VK_KHR_swapchain"}}, "");
	ASSERT_EQ(FakeVulkan::state.create_device_result, VK_SUCCESS);
	EXPECT_EQ(Settled(), Names{});
	EXPECT_EQ(FakeVulkan::state.enabled_features, Names{});
}

// Each extension in turn listed with its feature false. The device opens, does without that one, and keeps the rest.
TEST_F(VkDeviceFeatures, AnExtensionListedWithoutItsFeatureIsLeftOut)
{
	const std::map<std::string, Names> lost = {
		{"provokingVertexLast", {"vk_ext_provoking_vertex"}},
		{"bresenhamLines", {"vk_ext_line_rasterization"}},
		{"rasterizationOrderColorAttachmentAccess", {"vk_ext_rasterization_order_attachment_access", "vk_ext_roaa_depth"}},
		{"rasterizationOrderDepthAttachmentAccess", {"vk_ext_roaa_depth"}},
		{"attachmentFeedbackLoopLayout",
			{"vk_ext_attachment_feedback_loop_layout", "vk_ext_attachment_feedback_loop_dynamic_state"}},
		{"attachmentFeedbackLoopDynamicState", {"vk_ext_attachment_feedback_loop_dynamic_state"}},
		{"vulkanMemoryModel", {"vk_khr_vulkan_memory_model"}},
		{"nullDescriptor", {"vk_ext_robustness2_null_descriptor"}},
		{"shaderFloat16", {"vk_khr_shader_float16_int8"}},
		{"imageCompressionControl", {"vk_ext_image_compression_control"}},
		{"shaderSampledImageArrayNonUniformIndexing", {"vk_ext_descriptor_indexing"}},
		{"runtimeDescriptorArray", {"vk_ext_descriptor_indexing"}},
		{"descriptorBindingPartiallyBound", {"vk_ext_descriptor_indexing"}},
		{"hostQueryReset", {"vk_ext_host_query_reset"}},
	};

	Open(Turnip(), "");
	const Names all = Settled();
	TearDown();

	for (const auto& [feature, extensions] : lost)
	{
		SCOPED_TRACE(feature);
		Gpu gpu = Turnip();
		gpu.features.erase(feature);
		Open(gpu, "");
		EXPECT_EQ(FakeVulkan::state.create_device_result, VK_SUCCESS);
		Names expected = all;
		for (const std::string& name : extensions)
			expected.erase(name);
		EXPECT_EQ(Settled(), expected);
		TearDown();
	}
}

// Qualcomm's driver lists VK_EXT_swapchain_maintenance1 and does not write its feature struct.
TEST_F(VkDeviceFeatures, AFeatureStructTheDriverDoesNotWriteIsUnsupported)
{
	Gpu gpu = Turnip();
	gpu.unknown_structs = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT,
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ATTACHMENT_FEEDBACK_LOOP_DYNAMIC_STATE_FEATURES_EXT};
	Open(gpu, "");
	ASSERT_EQ(FakeVulkan::state.create_device_result, VK_SUCCESS);
	EXPECT_FALSE(Settled().contains("vk_ext_provoking_vertex"));
	EXPECT_FALSE(Settled().contains("vk_ext_attachment_feedback_loop_dynamic_state"));
}

TEST_F(VkDeviceFeatures, HostQueryResetWithoutItsFunctionIsLeftOut)
{
	Gpu gpu = Turnip();
	gpu.missing_functions = {"vkResetQueryPoolEXT"};
	Open(gpu, "");
	ASSERT_EQ(FakeVulkan::state.create_device_result, VK_SUCCESS);
	EXPECT_FALSE(Settled().contains("vk_ext_host_query_reset"));
}

// The rules read the extension as the device settled it, so malisx2 has GPU time on this part from the version that
// offers the reset.
TEST_F(VkDeviceFeatures, HostQueryResetReachesTheDeviceRules)
{
	Gpu gpu = Malisx2();
	Open(gpu, "");
	EXPECT_TRUE(GSDeviceVK::GetInstance()->GetDeviceRules().broken_timestamp_queries);
	TearDown();

	gpu.extensions.insert("VK_EXT_host_query_reset");
	gpu.features.insert("hostQueryReset");
	Open(gpu, "");
	EXPECT_FALSE(GSDeviceVK::GetInstance()->GetDeviceRules().broken_timestamp_queries);
}
