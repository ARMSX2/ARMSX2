// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <cstdint>

extern "C"
{
	typedef struct graal_isolate_t graal_isolate_t;
	typedef struct graal_isolatethread_t graal_isolatethread_t;

	typedef int (*graal_create_isolate_fn)(void* params, graal_isolate_t** isolate, graal_isolatethread_t** thread);
	typedef int (*graal_attach_thread_fn)(graal_isolate_t* isolate, graal_isolatethread_t** thread);
	typedef int (*graal_detach_thread_fn)(graal_isolatethread_t* thread);
	typedef int (*graal_tear_down_isolate_fn)(graal_isolatethread_t* thread);

	typedef float (*armsx2_gp_measure_text_fn)(void* user, const char* utf8, int len, float size, const char* family, int style);

	typedef int (*armsx2_gp_abi_version_fn)(graal_isolatethread_t* thread);
	typedef int (*armsx2_gp_schema_info_fn)(graal_isolatethread_t* thread, int32_t* out_counts);
	typedef int (*armsx2_gp_default_miles_fn)(graal_isolatethread_t* thread, const char* country);
	typedef void* (*armsx2_gp_create_fn)(graal_isolatethread_t* thread, armsx2_gp_measure_text_fn measure_fn, void* measure_user);
	typedef void (*armsx2_gp_destroy_fn)(graal_isolatethread_t* thread, void* handle);
	typedef void (*armsx2_gp_set_i18n_fn)(graal_isolatethread_t* thread, void* handle, const char* key, const char* value);
	typedef void (*armsx2_gp_set_miles_fn)(graal_isolatethread_t* thread, void* handle, int miles);
	typedef int (*armsx2_gp_get_miles_fn)(graal_isolatethread_t* thread, void* handle);
	typedef int (*armsx2_gp_update_fn)(graal_isolatethread_t* thread, void* handle, const int32_t* frame_values, int frame_len,
		int64_t now_ms, int vm_active, int paused, int on_screen, int32_t* out_drawn_items, int32_t* out_bar_colors,
		int32_t* out_load_req, int32_t* out_revision);
	typedef void* (*armsx2_gp_begin_load_fn)(graal_isolatethread_t* thread, void* handle, int game_id, int generation, int scene,
		int missing_parts);
	typedef void (*armsx2_gp_cancel_load_fn)(graal_isolatethread_t* thread, void* handle, void* load_handle, int asked_missing,
		int64_t now_ms);
	typedef void (*armsx2_gp_accept_texture_fn)(graal_isolatethread_t* thread, void* handle, void* load_handle, const char* name,
		int width, int height, int tile, const uint32_t* pixels, int pixel_count);
	typedef void (*armsx2_gp_finish_load_fn)(graal_isolatethread_t* thread, void* handle, void* load_handle, int asked_missing,
		int asked_changed, int left_parts, int64_t now_ms);
	typedef const uint8_t* (*armsx2_gp_render_fn)(graal_isolatethread_t* thread, void* handle, int view_width, int view_height,
		int bar_height, int* out_len);
	typedef int (*armsx2_gp_tap_fn)(graal_isolatethread_t* thread, void* handle, float view_x, float view_y, int held);
}

namespace SecondScreen
{
	inline constexpr int GAMEPANELS_ABI_VERSION = 2;
	inline constexpr uint32_t DRAW_STREAM_MAGIC = 0x44325047u; // "GP2D"
	inline constexpr uint32_t DRAW_STREAM_VERSION = 1u;

	inline constexpr int FLAG_HAS_GAUGES = 1 << 0;
	inline constexpr int FLAG_SHOW_GAUGES = 1 << 1;
	inline constexpr int FLAG_REVISION_CHANGED = 1 << 2;
	inline constexpr int FLAG_WANTS_LOAD = 1 << 3;

	enum DrawOp : uint8_t
	{
		OP_CLEAR_BITMAPS = 1,
		OP_UPLOAD_BITMAP = 2,
		OP_SAVE = 3,
		OP_RESTORE = 4,
		OP_TRANSLATE = 5,
		OP_SCALE = 6,
		OP_SCALE_PIVOT = 7,
		OP_ROTATE = 8,
		OP_ROTATE_PIVOT = 9,
		OP_CLIP_RECT = 10,
		OP_CLIP_PATH = 11,
		OP_DRAW_COLOR = 12,
		OP_DRAW_PAINT = 13,
		OP_DRAW_RECT = 14,
		OP_DRAW_ROUND_RECT = 15,
		OP_DRAW_CIRCLE = 16,
		OP_DRAW_LINE = 17,
		OP_DRAW_PATH = 18,
		OP_DRAW_TEXT = 19,
		OP_DRAW_BITMAP = 20,
	};

	enum ShaderKind : uint8_t
	{
		SHADER_NONE = 0,
		SHADER_LINEAR = 1,
		SHADER_RADIAL = 2,
		SHADER_BITMAP = 3,
	};

	enum TileMode : uint8_t
	{
		TILE_CLAMP = 0,
		TILE_REPEAT = 1,
		TILE_MIRROR = 2,
	};

	enum PathCmd : uint8_t
	{
		PATH_MOVE = 0,
		PATH_LINE = 1,
		PATH_QUAD = 2,
		PATH_CUBIC = 3,
		PATH_CIRCLE = 4,
		PATH_CLOSE = 5,
	};
} // namespace SecondScreen
