// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "PrecompiledHeader.h"

#include "SecondScreen/GamePanelsRuntime.h"

#include "common/Console.h"
#include "common/FileSystem.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>

#include <cstdlib>
#include <vector>

#if defined(__linux__) || defined(__APPLE__)
#include <dlfcn.h>
#endif

namespace SecondScreen
{
	namespace
	{
#if defined(__APPLE__)
		constexpr const char* LIB_NAME = "libarmsx2_gamepanels.dylib";
#else
		constexpr const char* LIB_NAME = "libarmsx2_gamepanels.so";
#endif
	} // namespace

	GamePanelsRuntime::~GamePanelsRuntime()
	{
		Shutdown();
	}

	std::string GamePanelsRuntime::FindLibraryPath()
	{
		if (const char* env = std::getenv("ARMSX2_GAMEPANELS_LIB"); env && env[0] != '\0')
		{
			if (FileSystem::FileExists(env))
				return env;
		}

		const QString app_dir = QCoreApplication::applicationDirPath();
		const std::vector<QString> candidates = {
			QDir(app_dir).filePath(QString::fromUtf8(LIB_NAME)),
			QDir(app_dir).filePath(QStringLiteral("../lib/") + QString::fromUtf8(LIB_NAME)),
			QDir(app_dir).filePath(QStringLiteral("../lib64/") + QString::fromUtf8(LIB_NAME)),
			QDir(app_dir).filePath(QStringLiteral("resources/") + QString::fromUtf8(LIB_NAME)),
		};

		for (const QString& candidate : candidates)
		{
			const QFileInfo fi(candidate);
			if (fi.exists() && fi.isFile())
				return fi.canonicalFilePath().toStdString();
		}
		return {};
	}

	bool GamePanelsRuntime::Initialize(armsx2_gp_measure_text_fn measure_fn, void* measure_user)
	{
#if defined(__linux__) || defined(__APPLE__)
		if (m_handle)
			return true;

		const std::string path = FindLibraryPath();
		if (path.empty())
		{
			Console.WriteLn("Second screen: %s not found; game panels unavailable", LIB_NAME);
			return false;
		}

		m_dl = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
		if (!m_dl)
		{
			Console.Warning("Second screen: failed to load %s: %s", path.c_str(), dlerror());
			return false;
		}

		const auto load_sym = [this](auto& out, const char* name) -> bool {
			out = reinterpret_cast<std::remove_reference_t<decltype(out)>>(dlsym(m_dl, name));
			if (!out)
			{
				Console.Warning("Second screen: missing symbol %s", name);
				return false;
			}
			return true;
		};

		if (!load_sym(m_create_isolate, "graal_create_isolate") ||
			!load_sym(m_attach_thread, "graal_attach_thread") ||
			!load_sym(m_detach_thread, "graal_detach_thread") ||
			!load_sym(m_tear_down_isolate, "graal_tear_down_isolate") ||
			!load_sym(m_abi_version, "armsx2_gp_abi_version") ||
			!load_sym(m_schema_info, "armsx2_gp_schema_info") ||
			!load_sym(m_default_miles, "armsx2_gp_default_miles") ||
			!load_sym(m_create, "armsx2_gp_create") ||
			!load_sym(m_destroy, "armsx2_gp_destroy") ||
			!load_sym(m_set_i18n, "armsx2_gp_set_i18n") ||
			!load_sym(m_set_miles, "armsx2_gp_set_miles") ||
			!load_sym(m_get_miles, "armsx2_gp_get_miles") ||
			!load_sym(m_update, "armsx2_gp_update") ||
			!load_sym(m_begin_load, "armsx2_gp_begin_load") ||
			!load_sym(m_cancel_load, "armsx2_gp_cancel_load") ||
			!load_sym(m_accept_texture, "armsx2_gp_accept_texture") ||
			!load_sym(m_finish_load, "armsx2_gp_finish_load") ||
			!load_sym(m_render, "armsx2_gp_render") ||
			!load_sym(m_tap, "armsx2_gp_tap"))
		{
			Shutdown();
			return false;
		}

		if (m_create_isolate(nullptr, &m_isolate, &m_main_thread) != 0 || !m_main_thread)
		{
			Console.Warning("Second screen: graal_create_isolate failed");
			Shutdown();
			return false;
		}

		const int abi = m_abi_version(m_main_thread);
		if (abi != GAMEPANELS_ABI_VERSION)
		{
			Console.Warning("Second screen: incompatible gamepanels ABI %d (expected %d)", abi, GAMEPANELS_ABI_VERSION);
			Shutdown();
			return false;
		}

		int32_t counts[4] = {};
		const int expected_games = static_cast<int>(GamePanels::Game::Ultraman) + 1;
		const int expected_fields = static_cast<int>(GamePanels::Field::Points) + 1;
		const int expected_items = static_cast<int>(GamePanels::Item::Other) + 1;
		const int expected_frame = static_cast<int>(GamePanels::FRAME_SIZE);
		if (m_schema_info(m_main_thread, counts) != 4 ||
			counts[0] != expected_games || counts[1] != expected_fields ||
			counts[2] != expected_items || counts[3] != expected_frame)
		{
			Console.Warning("Second screen: schema mismatch in %s (got %d/%d/%d/%d, expected %d/%d/%d/%d)",
				path.c_str(), counts[0], counts[1], counts[2], counts[3],
				expected_games, expected_fields, expected_items, expected_frame);
			Shutdown();
			return false;
		}

		m_handle = m_create(m_main_thread, measure_fn, measure_user);
		if (!m_handle)
		{
			Shutdown();
			return false;
		}

		Console.WriteLn("Second screen: loaded game panels runtime from %s", path.c_str());
		return true;
#else
		(void)measure_fn;
		(void)measure_user;
		return false;
#endif
	}

	void GamePanelsRuntime::Shutdown()
	{
#if defined(__linux__) || defined(__APPLE__)
		if (m_handle && m_main_thread && m_destroy)
			m_destroy(m_main_thread, m_handle);
		m_handle = nullptr;

		if (m_main_thread && m_tear_down_isolate)
			m_tear_down_isolate(m_main_thread);
		m_main_thread = nullptr;
		m_isolate = nullptr;

		if (m_dl)
			dlclose(m_dl);
		m_dl = nullptr;
#endif
	}

	bool GamePanelsRuntime::DefaultUsesMiles(const char* country) const
	{
		return m_main_thread && m_default_miles && country && m_default_miles(m_main_thread, country) != 0;
	}

	void GamePanelsRuntime::SetI18n(const char* key, const char* value)
	{
		if (m_handle)
			m_set_i18n(m_main_thread, m_handle, key, value);
	}

	void GamePanelsRuntime::SetMiles(bool miles)
	{
		if (m_handle)
			m_set_miles(m_main_thread, m_handle, miles ? 1 : 0);
	}

	bool GamePanelsRuntime::GetMiles() const
	{
		return m_handle && m_get_miles(m_main_thread, m_handle) != 0;
	}

	RuntimeUpdate GamePanelsRuntime::Update(const GamePanels::Frame& frame, int64_t now_ms, bool vm_active, bool paused, bool on_screen)
	{
		RuntimeUpdate out;
		if (!m_handle)
			return out;

		int32_t drawn = 0;
		int32_t bar[3] = {};
		int32_t load[5] = {};
		int32_t revision = 0;
		out.flags = m_update(m_main_thread, m_handle, frame.data(), static_cast<int>(frame.size()),
			now_ms, vm_active ? 1 : 0, paused ? 1 : 0, on_screen ? 1 : 0, &drawn, bar, load, &revision);
		out.revision = revision;
		out.drawn_items = static_cast<uint32_t>(drawn);
		out.bar_ground = static_cast<uint32_t>(bar[0]);
		out.bar_text = static_cast<uint32_t>(bar[1]);
		out.bar_accent = static_cast<uint32_t>(bar[2]);
		out.load_game = load[0];
		out.load_generation = load[1];
		out.load_scene = load[2];
		out.load_missing = load[3];
		out.load_changed = load[4];
		return out;
	}

	graal_isolatethread_t* GamePanelsRuntime::AttachWorkerThread()
	{
		if (!m_isolate || !m_attach_thread)
			return nullptr;
		graal_isolatethread_t* thread = nullptr;
		if (m_attach_thread(m_isolate, &thread) != 0)
			return nullptr;
		return thread;
	}

	void GamePanelsRuntime::DetachWorkerThread(graal_isolatethread_t* thread)
	{
		if (thread && m_detach_thread)
			m_detach_thread(thread);
	}

	void* GamePanelsRuntime::BeginLoad(int game_id, int generation, int scene, int missing_parts)
	{
		if (!m_handle)
			return nullptr;
		return m_begin_load(m_main_thread, m_handle, game_id, generation, scene, missing_parts);
	}

	void GamePanelsRuntime::CancelLoad(void* load_handle, int asked_missing, int64_t now_ms)
	{
		if (m_handle && m_main_thread && load_handle && m_cancel_load)
			m_cancel_load(m_main_thread, m_handle, load_handle, asked_missing, now_ms);
	}

	void GamePanelsRuntime::AcceptTexture(graal_isolatethread_t* worker_thread, void* load_handle, const char* name, int width,
		int height, int tile, const uint32_t* pixels, int pixel_count)
	{
		if (m_handle && worker_thread && load_handle)
			m_accept_texture(worker_thread, m_handle, load_handle, name, width, height, tile, pixels, pixel_count);
	}

	void GamePanelsRuntime::FinishLoad(graal_isolatethread_t* worker_thread, void* load_handle, int asked_missing, int asked_changed,
		int left_parts, int64_t now_ms)
	{
		if (m_handle && worker_thread && load_handle)
			m_finish_load(worker_thread, m_handle, load_handle, asked_missing, asked_changed, left_parts, now_ms);
	}

	const uint8_t* GamePanelsRuntime::Render(int view_width, int view_height, int bar_height, int* out_len)
	{
		if (!m_handle)
		{
			if (out_len)
				*out_len = 0;
			return nullptr;
		}
		return m_render(m_main_thread, m_handle, view_width, view_height, bar_height, out_len);
	}

	bool GamePanelsRuntime::Tap(float view_x, float view_y, bool held)
	{
		return m_handle && m_tap(m_main_thread, m_handle, view_x, view_y, held ? 1 : 0) != 0;
	}
} // namespace SecondScreen
