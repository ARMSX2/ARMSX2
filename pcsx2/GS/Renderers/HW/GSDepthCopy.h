// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/GSVector.h"

namespace GSDepthCopy
{
	// The shuffle quad has whole native edges. Prove every fragment can read
	// pixel + offset without wrapping or clamping, including the far edge.
	inline bool GetOffset(const GSVector4& dst, const GSVector4& uv, const GSVector4i& region,
		const GSVector2i& size, float scale, GSVector4& offset)
	{
		const GSVector4 delta = uv - dst;
		if (!(delta == delta.xyxy()).alltrue() || uv.x >= uv.z || uv.y >= uv.w)
			return false;

		const GSVector4 origin(region.xyxy());
		const GSVector4 src = uv + origin;
		if (src.x < 0 || src.y < 0 || !(src == src.floor()).alltrue() || !region.rcontains(GSVector4i(src)))
			return false;

		// Scale the exclusive end. Scaling the last native texel instead
		// drops its remaining device pixels (e.g. column 1023 at 2x).
		const GSVector4 end = (src * scale).ceil();
		if (end.z > size.x || end.w > size.y)
			return false;

		const GSVector4 base = origin * scale;
		const GSVector4 shift = delta * scale + base;
		if (!(base == base.floor()).alltrue() || !(shift == shift.floor()).alltrue())
			return false;

		offset = shift;
		return true;
	}
}
