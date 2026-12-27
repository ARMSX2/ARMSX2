// SPDX-License-Identifier: GPL-3.0+

#define PRECISE_DEPTH 1

float round_local_depth(uint z, uint offset)
{
	// A rounded local value can land on the far side of a stock
	// midpoint. Move one local step back into the original interval.
	float value = float(offset);
	uint rounded = uint(value);
	if (float(z - offset + rounded) != float(z))
		value = uintBitsToFloat(floatBitsToUint(value) + (rounded < offset ? 1u : 0xffffffffu));

	return value;
}

// Keep the ordinary low range linear. Above it, distribute six float
// exponents over each 2^28 GS units, with the first two covering
// the 2^24 integers centred on each multiple of 2^28.
float encode_depth(uint z)
{
	if (z < 0x10000000u)
		return float(z) * exp2(-123.0f);

	uint relative = z - 0x0f800000u;
	uint group = relative >> 28;
	uint offset = relative & 0x0fffffffu;
	uint scale = 9u + 6u * group;
	if (offset < 0x00800000u)
		return float(offset + 0x00800000u) * uintBitsToFloat((scale - 1u) << 23);

	return round_local_depth(z, offset) * uintBitsToFloat(scale << 23);
}

uint normalized_depth_to_uint(float d)
{
	return d >= 1.0f ? 0xffffffffu : uint(max(d, 0.0f) * exp2(32.0f));
}

uint decode_depth(float d)
{
	if (d <= 0.0f)
		return 0u;
	if (d >= exp2(-5.0f))
		return 0xffffffffu;
	if (d < exp2(-95.0f))
		return uint(d * exp2(123.0f));

	uint bits = floatBitsToUint(d);
	uint exponent = (bits >> 23) - 31u;
	uint group = exponent / 6u;
	uint origin = 0x0f800000u + (group << 28);
	if (exponent % 6u == 0u)
		return origin + (bits & 0x007fffffu);

	return origin + uint(d * uintBitsToFloat((245u - 6u * group) << 23));
}

// Use the rasterizer's interpolated value for ordinary low-range GS floors.
float floor_depth(float d)
{
	return floor(d * exp2(123.0f)) * exp2(-123.0f);
}

// Keep the high part constant across the draw when its range permits.
vec2 split_depth(uint z)
{
#if defined(VS_DEPTH_UNSIGNED) && VS_DEPTH_UNSIGNED
	return vec2(float(z >> 24), float(z & 0x00ffffffu));
#else
	uint hi = (z >> 24) + ((z >> 23) & 1u);
	return vec2(float(hi), float(int(z & 0x00ffffffu) - int((z >> 23) & 1u) * 16777216));
#endif
}

// Around a group center the signed remainder is exact. The lower
// half has half the slope, and the two halves meet at offset 2^23.
float centered_depth(vec2 z)
{
	uint group = uint(roundEven(z.x)) >> 4;
	float offset = floor(z.y);
	float local = 8388608.0f + (offset < 0.0f ? offset * 0.5f : offset);
	return local * uintBitsToFloat((3u + 6u * group) << 23);
}

// A group starts halfway through a single high byte. Its first 2^23
// integers map directly to mantissa bits. The preceding group still
// needs the same midpoint correction used for vertices and clears.
float unsigned_depth(vec2 z)
{
	uint hi = uint(roundEven(z.x));
	uint low = uint(clamp(z.y, 0.0f, 16777215.0f));
	uint exponent = 6u * (hi >> 4);
	if (low >= 0x00800000u)
		return uintBitsToFloat(((30u + exponent) << 23) + low);

	float local = round_local_depth((hi << 24) | low, 0x0f800000u + low);
	return local * uintBitsToFloat((3u + exponent) << 23);
}

// Recombine only after interpolation. Clamp before integer conversion.
float pixel_depth(vec2 z)
{
	float hi = clamp(roundEven(z.x), 0.0f, 256.0f);
	float lo = floor((z.x - hi) * 16777216.0f + z.y);
	if (hi == 0.0f && lo <= 0.0f)
		return 0.0f;
	if (lo >= (256.0f - hi) * 16777216.0f)
		return encode_depth(0xffffffffu);

	// When hi is 256, unsigned addition wraps the negative remainder.
	return encode_depth((uint(hi) << 24) + uint(int(lo)));
}
