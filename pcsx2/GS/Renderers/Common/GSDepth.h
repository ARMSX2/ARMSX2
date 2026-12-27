// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/Renderers/Common/GSDevice.h"

#include <bit>
#include <cmath>

namespace GSDepth
{
	inline std::optional<std::string> ReadShader(const char* filename)
	{
		auto source = GSDevice::ReadShaderSource(filename);
		if (!g_gs_device->Features().precise_depth)
			return source;

		auto depth = GSDevice::ReadShaderSource("shaders/common/precise_depth.glsl");
		if (!source || !depth)
			return std::nullopt;

		depth->append(*source);
		return depth;
	}

	// Match the shader's encoding and its correction at stock midpoints.
	inline float EncodeClear(u32 z)
	{
		if (!g_gs_device->Features().precise_depth)
			return static_cast<float>(z) * 0x1p-32f;

		if (z < 0x10000000u)
			return static_cast<float>(z) * 0x1p-123f;

		const u32 relative = z - 0x0f800000u;
		const int group = static_cast<int>(relative >> 28);
		const u32 offset = relative & 0x0fffffffu;
		if (offset < 0x00800000u)
			return std::ldexp(static_cast<float>(offset + 0x00800000u), 6 * group - 119);

		float value = static_cast<float>(offset);
		const u32 rounded = static_cast<u32>(value);
		if (static_cast<float>(z - offset + rounded) != static_cast<float>(z))
			value = std::bit_cast<float>(std::bit_cast<u32>(value) + (rounded < offset ? 1u : 0xffffffffu));

		return std::ldexp(value, 6 * group - 118);
	}
}
