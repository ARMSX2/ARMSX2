// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the driver report says about a Mali kernel driver, against made-up kernels that have the calls
// real ones do. malisx2 runs on command-stream kernels that answer interface 1.18 and up, and uses the
// older form of a call where the kernel does not have the newer one.

#include "GS/DriverReport/GSDriverReportJson.h"

#include "mali_kbase_fake.h"

#include <gtest/gtest.h>

#include <cerrno>
#include <string>
#include <vector>

namespace
{
	constexpr uint32_t MEM_ALLOC = 0xc0208005;
	constexpr uint32_t MEM_ALLOC_EX = 0xc040803b;
	constexpr uint32_t GROUP_CREATE = 0xc070803a;
	constexpr uint32_t GROUP_CREATE_1_18 = 0xc028803a;
	constexpr uint32_t GROUP_CREATE_1_6 = 0xc020802a;
	constexpr uint32_t HEAP_INIT = 0xc0188030;
	constexpr uint32_t HEAP_INIT_1_13 = 0xc0108030;

	mali_kbase_fake CsfKernel(uint16_t uk_minor, uint32_t mem_alloc, uint32_t group_create, uint32_t heap_init)
	{
		mali_kbase_fake k = {};
		k.uk_minor = uk_minor;
		k.mem_alloc = mem_alloc;
		k.group_create = group_create;
		k.heap_init = heap_init;
		return k;
	}

	std::string Probe(mali_kbase_fake* kernel)
	{
		std::vector<char> buf(16 * 1024);
		EXPECT_EQ(mali_kbase_probe_on_fake(kernel, buf.data(), buf.size()), 0);
		const std::string json(buf.data());
		EXPECT_TRUE(GSDriverReport::ParseJsonObjectScalars(json, nullptr)) << json;
		EXPECT_EQ(kernel->bad_arguments, 0) << json;
		EXPECT_EQ(kernel->live_objects, 0) << json;
		return json;
	}

	bool Has(const std::string& json, const std::string& text)
	{
		return json.find(text) != std::string::npos;
	}

	// The error text of a step, "ok" if it passed, or "absent".
	std::string Step(const std::string& json, const std::string& name)
	{
		const size_t at = json.find("{\"name\":\"" + name + "\",");
		if (at == std::string::npos)
			return "absent";
		const std::string step = json.substr(at, json.find('}', at) - at);
		if (Has(step, "\"ok\":true"))
			return "ok";
		const size_t error = step.find("\"error\":\"") + 9;
		return step.substr(error, step.find('"', error) - error);
	}

	void ExpectEveryDriverCallWorks(const std::string& json)
	{
		for (const char* name : {"driver_handshake", "driver_set_flags", "cs_get_glb_iface", "map_user_reg_page",
				 "mem_exec_init", "mem_jit_init", "alloc_group0", "alloc_group6", "alloc_tls_group9", "alloc_exec",
				 "alloc_csf_event", "queue_group_create", "queue_register_bind", "tiler_heap_init", "cpu_gpu_timeinfo"})
		{
			EXPECT_EQ(Step(json, name), "ok") << name;
		}
	}
} // namespace

// The RG 477V: the kernel is at 1.21 and has every newer call.
TEST(MaliKbaseProbe, ANewKernelPassesEveryCheckWithTheNewCalls)
{
	mali_kbase_fake kernel = CsfKernel(21, MEM_ALLOC_EX, GROUP_CREATE, HEAP_INIT);
	const std::string json = Probe(&kernel);
	EXPECT_TRUE(Has(json, "\"uk_version\":{\"major\":1,\"minor\":21}")) << json;
	EXPECT_TRUE(Has(json, "\"uk_driver_handshake\":{\"major\":1,\"minor\":20}")) << json;
	EXPECT_TRUE(Has(json, "\"driver_calls\":\"checked\",\"older_calls\":[]")) << json;
	ExpectEveryDriverCallWorks(json);
}

// Arm's own 1.18: a shorter queue group request, everything else as in 1.20.
TEST(MaliKbaseProbe, AnInterface118KernelIsOneTheDriverRunsOn)
{
	mali_kbase_fake kernel = CsfKernel(18, MEM_ALLOC_EX, GROUP_CREATE_1_18, HEAP_INIT);
	const std::string json = Probe(&kernel);
	EXPECT_TRUE(Has(json, "\"uk_driver_handshake\":{\"major\":1,\"minor\":18}")) << json;
	EXPECT_TRUE(Has(json, "\"older_calls\":[\"CS_QUEUE_GROUP_CREATE_1_18\"]")) << json;
	ExpectEveryDriverCallWorks(json);
}

TEST(MaliKbaseProbe, AnInterface119KernelTakesTheLongQueueGroupRequest)
{
	mali_kbase_fake kernel = CsfKernel(19, MEM_ALLOC_EX, GROUP_CREATE, HEAP_INIT);
	ExpectEveryDriverCallWorks(Probe(&kernel));
}

// MediaTek's r32p1 kernels answer 1.18 but have only the calls of 1.5.
TEST(MaliKbaseProbe, AMediaTekKernelThatOnlyClaims118IsCheckedWithTheOldCalls)
{
	mali_kbase_fake kernel = CsfKernel(18, MEM_ALLOC, GROUP_CREATE_1_6, HEAP_INIT_1_13);
	const std::string json = Probe(&kernel);
	ExpectEveryDriverCallWorks(json);
	EXPECT_TRUE(Has(json, "\"older_calls\":[\"MEM_ALLOC\",\"CS_QUEUE_GROUP_CREATE_1_6\",\"CS_TILER_HEAP_INIT_1_13\"]")) << json;
}

// Pixel phones: the kernel's memory group manager has nothing in the groups the driver prefers, and the
// driver uses group 0 there.
TEST(MaliKbaseProbe, AKernelWithNoMemoryInTheDriversGroupsIsCheckedWithGroup0)
{
	mali_kbase_fake kernel = CsfKernel(20, MEM_ALLOC_EX, GROUP_CREATE, HEAP_INIT);
	kernel.empty_groups = (1u << 6) | (1u << 9);
	const std::string json = Probe(&kernel);
	EXPECT_EQ(Step(json, "alloc_group0"), "ok");
	EXPECT_EQ(Step(json, "alloc_group6"), "MEM_ALLOC_EX: ENOMEM (12)");
	EXPECT_EQ(Step(json, "alloc_tls_group9"), "MEM_ALLOC_EX: ENOMEM (12)");
	for (const char* name : {"alloc_exec", "alloc_csf_event", "queue_register_bind", "tiler_heap_init"})
		EXPECT_EQ(Step(json, name), "ok") << name;
}

TEST(MaliKbaseProbe, AJobManagerKernelIsSaidNotToHaveBeenChecked)
{
	mali_kbase_fake kernel = {};
	kernel.job_manager = 1;
	kernel.uk_minor = 36;
	const std::string json = Probe(&kernel);
	EXPECT_TRUE(Has(json, "\"frontend\":\"jm\"")) << json;
	EXPECT_TRUE(Has(json, "\"uk_version\":{\"major\":11,\"minor\":36}")) << json;
	EXPECT_TRUE(Has(json, "\"driver_calls\":\"not checked: job-manager kernel\"")) << json;
}

TEST(MaliKbaseProbe, AKernelBelow118IsStillRefusedAndNotProbedFurther)
{
	mali_kbase_fake kernel = CsfKernel(17, MEM_ALLOC_EX, GROUP_CREATE_1_18, HEAP_INIT);
	const std::string json = Probe(&kernel);
	EXPECT_TRUE(Has(Step(json, "driver_handshake"), "kernel answered UK 1.17")) << json;
	EXPECT_EQ(Step(json, "driver_set_flags"), "absent") << json;
	EXPECT_TRUE(Has(json, "\"driver_calls\":\"not checked: driver_handshake failed\"")) << json;
}

// Every call after a refused SET_FLAGS is left out.
TEST(MaliKbaseProbe, AKernelThatRefusesTheFlagsIsSaidNotToHaveBeenChecked)
{
	mali_kbase_fake kernel = CsfKernel(20, MEM_ALLOC_EX, GROUP_CREATE, HEAP_INIT);
	kernel.set_flags_error = EACCES;
	const std::string json = Probe(&kernel);
	EXPECT_EQ(Step(json, "driver_handshake"), "ok") << json;
	EXPECT_NE(Step(json, "driver_set_flags"), "ok") << json;
	EXPECT_NE(Step(json, "tiler_heap_init"), "ok") << json;
	EXPECT_TRUE(Has(json, "\"driver_calls\":\"not checked: driver_set_flags failed\"")) << json;
}
