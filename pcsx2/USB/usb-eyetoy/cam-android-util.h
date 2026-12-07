// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

// What cam-android.cpp works out about a camera and its pictures: which camera, which stream
// size, which way up, and the picture itself. Nothing here calls Android, so it builds and is
// tested anywhere.

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace usb_eyetoy::android_api
{
	/// Which way a camera faces, numbered as ACAMERA_LENS_FACING numbers it.
	enum : int
	{
		FACING_FRONT = 0,
		FACING_BACK = 1,
		FACING_EXTERNAL = 2,
	};

	struct CameraInfo
	{
		std::string id;
		int facing;
		/// ACAMERA_SENSOR_ORIENTATION: the clockwise turn that stands the camera's picture upright
		/// with the device held in its natural orientation.
		int orientation;
	};

	/// The camera to open for `wanted`: that one while the device has it, else the first front
	/// camera, as the EyeToy sits facing the player, else the first back one, else the first.
	/// EyeToyCamera.kt shows the same pick in the settings.
	inline const CameraInfo* PickCamera(const std::vector<CameraInfo>& cameras, const std::string& wanted)
	{
		const CameraInfo* front = nullptr;
		const CameraInfo* back = nullptr;
		for (const CameraInfo& camera : cameras)
		{
			if (!wanted.empty() && camera.id == wanted)
				return &camera;
			if (!front && camera.facing == FACING_FRONT)
				front = &camera;
			if (!back && camera.facing == FACING_BACK)
				back = &camera;
		}
		if (front)
			return front;
		if (back)
			return back;
		return cameras.empty() ? nullptr : &cameras.front();
	}

	/// The clockwise turn, in degrees, that stands a camera's picture upright as the player sees
	/// the screen. `display_rotation` is the screen's turn from the device's natural orientation
	/// (Surface.ROTATION_* in degrees). A front camera looks the other way from a back one, so
	/// the screen's turn counts the other way for it. An external camera does not turn with the
	/// device, so only its own orientation counts.
	inline int UprightRotation(int facing, int sensor_orientation, int display_rotation)
	{
		const int sensor = ((sensor_orientation % 360) + 360) % 360;
		const int display = ((display_rotation % 360) + 360) % 360;
		switch (facing)
		{
			case FACING_FRONT:
				return (sensor + display) % 360;
			case FACING_BACK:
				return (sensor - display + 360) % 360;
			default:
				return sensor;
		}
	}

	/// The part of a `w` x `h` picture YuvToUprightRgb keeps for a `dst_w` x `dst_h` one: the
	/// largest centred part with the destination's shape, as {width, height}.
	inline std::pair<int, int> CropToShape(int w, int h, int dst_w, int dst_h)
	{
		if (static_cast<int64_t>(w) * dst_h > static_cast<int64_t>(h) * dst_w)
			return {static_cast<int>(static_cast<int64_t>(h) * dst_w / dst_h), h};
		return {w, static_cast<int>(static_cast<int64_t>(w) * dst_h / dst_w)};
	}

	/// The size to stream from a camera that offers `sizes`, for a `want_w` x `want_h` picture
	/// that is upright once turned a quarter (`sideways`) or not: the smallest that holds the
	/// picture without enlarging it, one that needs no cut first, else the largest the camera has.
	/// {0, 0} when it offers none.
	inline std::pair<int, int> PickStreamSize(
		const std::vector<std::pair<int, int>>& sizes, int want_w, int want_h, bool sideways)
	{
		std::pair<int, int> best{0, 0};
		std::pair<int, int> largest{0, 0};
		bool best_uncut = false;
		for (const auto& [w, h] : sizes)
		{
			if (w <= 0 || h <= 0)
				continue;
			const int64_t area = static_cast<int64_t>(w) * h;
			if (area > static_cast<int64_t>(largest.first) * largest.second)
				largest = {w, h};

			const int up_w = sideways ? h : w;
			const int up_h = sideways ? w : h;
			const auto [crop_w, crop_h] = CropToShape(up_w, up_h, want_w, want_h);
			if (crop_w < want_w || crop_h < want_h)
				continue;
			const bool uncut = crop_w == up_w && crop_h == up_h;
			const int64_t best_area = static_cast<int64_t>(best.first) * best.second;
			if (best.first == 0 || (uncut && !best_uncut) || (uncut == best_uncut && area < best_area))
			{
				best = {w, h};
				best_uncut = uncut;
			}
		}
		return best.first != 0 ? best : largest;
	}

	/// One plane of a YUV_420_888 image as the camera hands it over. The pixel stride is 1 for a
	/// planar chroma plane and 2 where the U and V samples are interleaved.
	struct YuvPlane
	{
		const uint8_t* data;
		size_t size;
		int row_stride;
		int pixel_stride;
	};

	/// Whether `plane` holds every sample of a `width` x `height` grid. A camera's chroma grid is
	/// half its picture's size each way, rounded up.
	inline bool PlaneCovers(const YuvPlane& plane, int width, int height)
	{
		if (!plane.data || width <= 0 || height <= 0 || plane.row_stride <= 0 || plane.pixel_stride <= 0)
			return false;
		const size_t last = static_cast<size_t>(height - 1) * static_cast<size_t>(plane.row_stride) +
		                    static_cast<size_t>(width - 1) * static_cast<size_t>(plane.pixel_stride);
		return last < plane.size;
	}

	/// Fills `dst` (`dst_w` x `dst_h`, RGB24) from a `src_w` x `src_h` camera image, turned
	/// `rotation` degrees clockwise (0, 90, 180 or 270) so the picture is upright, and cut to the
	/// destination's shape about its centre rather than squeezed into it. The colour is full-range
	/// BT.601, which is what Android cameras put in YUV_420_888.
	inline void YuvToUprightRgb(const YuvPlane& y, const YuvPlane& u, const YuvPlane& v, int src_w, int src_h,
		int rotation, uint8_t* dst, int dst_w, int dst_h)
	{
		const bool sideways = rotation == 90 || rotation == 270;
		const int up_w = sideways ? src_h : src_w;
		const int up_h = sideways ? src_w : src_h;
		const auto [crop_w, crop_h] = CropToShape(up_w, up_h, dst_w, dst_h);
		const int off_x = (up_w - crop_w) / 2;
		const int off_y = (up_h - crop_h) / 2;

		// The upright column under the middle of each destination column, worked out once.
		std::vector<int> columns(static_cast<size_t>(dst_w));
		for (int dx = 0; dx < dst_w; dx++)
			columns[dx] = off_x + static_cast<int>(static_cast<int64_t>(2 * dx + 1) * crop_w / (2 * dst_w));

		uint8_t* out = dst;
		for (int dy = 0; dy < dst_h; dy++)
		{
			const int uy = off_y + static_cast<int>(static_cast<int64_t>(2 * dy + 1) * crop_h / (2 * dst_h));
			for (int dx = 0; dx < dst_w; dx++)
			{
				const int ux = columns[dx];
				// From the upright picture back to the camera's own coordinates.
				int sx, sy;
				switch (rotation)
				{
					case 90:
						sx = uy;
						sy = src_h - 1 - ux;
						break;
					case 180:
						sx = src_w - 1 - ux;
						sy = src_h - 1 - uy;
						break;
					case 270:
						sx = src_w - 1 - uy;
						sy = ux;
						break;
					default:
						sx = ux;
						sy = uy;
						break;
				}
				const int luma = y.data[static_cast<size_t>(sy) * y.row_stride + static_cast<size_t>(sx) * y.pixel_stride];
				const size_t cx = static_cast<size_t>(sx / 2);
				const size_t cy = static_cast<size_t>(sy / 2);
				const int cb = u.data[cy * u.row_stride + cx * u.pixel_stride] - 128;
				const int cr = v.data[cy * v.row_stride + cx * v.pixel_stride] - 128;
				// 1.402, 0.344136, 0.714136 and 1.772, in 256ths, rounded to nearest.
				const int base = (luma << 8) + 128;
				const int r = (base + 359 * cr) >> 8;
				const int g = (base - 88 * cb - 183 * cr) >> 8;
				const int b = (base + 454 * cb) >> 8;
				out[0] = static_cast<uint8_t>(r < 0 ? 0 : (r > 255 ? 255 : r));
				out[1] = static_cast<uint8_t>(g < 0 ? 0 : (g > 255 ? 255 : g));
				out[2] = static_cast<uint8_t>(b < 0 ? 0 : (b > 255 ? 255 : b));
				out += 3;
			}
		}
	}
} // namespace usb_eyetoy::android_api
