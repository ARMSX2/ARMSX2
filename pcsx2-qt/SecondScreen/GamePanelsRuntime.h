// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"
#include "SecondScreen/GamePanelsABI.h"

#include <cstdint>
#include <string>

namespace SecondScreen
{
	struct RuntimeUpdate
	{
		int flags = 0;
		int revision = 0;
		uint32_t drawn_items = 0;
		uint32_t bar_ground = 0xff11151cu;
		uint32_t bar_text = 0xffe6eaf0u;
		uint32_t bar_accent = 0xff7fb2ffu;
		int load_game = 0;
		int load_generation = 0;
		int load_scene = 0;
		int load_missing = 0;
		int load_changed = 0;
	};

	class GamePanelsRuntime
	{
	public:
		GamePanelsRuntime() = default;
		~GamePanelsRuntime();

		GamePanelsRuntime(const GamePanelsRuntime&) = delete;
		GamePanelsRuntime& operator=(const GamePanelsRuntime&) = delete;

		bool Initialize(armsx2_gp_measure_text_fn measure_fn, void* measure_user);
		void Shutdown();
		bool IsReady() const { return m_handle != nullptr; }

		bool DefaultUsesMiles(const char* country) const;
		void SetI18n(const char* key, const char* value);
		void SetMiles(bool miles);
		bool GetMiles() const;

		RuntimeUpdate Update(const GamePanels::Frame& frame, int64_t now_ms, bool vm_active, bool paused, bool on_screen);

		// Worker-thread picture loading helpers. Attach/detach the GraalVM isolate thread per worker run.
		graal_isolatethread_t* AttachWorkerThread();
		void DetachWorkerThread(graal_isolatethread_t* thread);
		void* BeginLoad(int game_id, int generation, int scene, int missing_parts);
		void CancelLoad(void* load_handle, int asked_missing, int64_t now_ms);
		void AcceptTexture(graal_isolatethread_t* worker_thread, void* load_handle, const char* name, int width, int height,
			int tile, const uint32_t* pixels, int pixel_count);
		void FinishLoad(graal_isolatethread_t* worker_thread, void* load_handle, int asked_missing, int asked_changed,
			int left_parts, int64_t now_ms);

		const uint8_t* Render(int view_width, int view_height, int bar_height, int* out_len);
		bool Tap(float view_x, float view_y, bool held);

	private:
		static std::string FindLibraryPath();

		void* m_dl = nullptr;
		graal_isolate_t* m_isolate = nullptr;
		graal_isolatethread_t* m_main_thread = nullptr;
		void* m_handle = nullptr;

		graal_create_isolate_fn m_create_isolate = nullptr;
		graal_attach_thread_fn m_attach_thread = nullptr;
		graal_detach_thread_fn m_detach_thread = nullptr;
		graal_tear_down_isolate_fn m_tear_down_isolate = nullptr;

		armsx2_gp_abi_version_fn m_abi_version = nullptr;
		armsx2_gp_schema_info_fn m_schema_info = nullptr;
		armsx2_gp_default_miles_fn m_default_miles = nullptr;
		armsx2_gp_create_fn m_create = nullptr;
		armsx2_gp_destroy_fn m_destroy = nullptr;
		armsx2_gp_set_i18n_fn m_set_i18n = nullptr;
		armsx2_gp_set_miles_fn m_set_miles = nullptr;
		armsx2_gp_get_miles_fn m_get_miles = nullptr;
		armsx2_gp_update_fn m_update = nullptr;
		armsx2_gp_begin_load_fn m_begin_load = nullptr;
		armsx2_gp_cancel_load_fn m_cancel_load = nullptr;
		armsx2_gp_accept_texture_fn m_accept_texture = nullptr;
		armsx2_gp_finish_load_fn m_finish_load = nullptr;
		armsx2_gp_render_fn m_render = nullptr;
		armsx2_gp_tap_fn m_tap = nullptr;
	};
} // namespace SecondScreen
