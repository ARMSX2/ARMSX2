// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "PrecompiledHeader.h"

#include "SecondScreen/SecondScreenManager.h"

#include "GamePanels/GamePanelHost.h"
#include "Host.h"
#include "QtHost.h"
#ifdef ARMSX2_WAYLAND_SECOND_SCREEN
#include "SecondScreen/ArmadaWaylandOutput.h"
#endif
#include "SecondScreen/QtSecondScreenOutput.h"

#include "common/Console.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QLocale>
#include <QtCore/QMetaObject>
#include <QtCore/QTime>

#include <algorithm>
#include <cstdlib>
#include <memory>

namespace SecondScreen
{
	namespace
	{
		std::unique_ptr<Manager> s_manager;

		float MeasureTextThunk(void*, const char* utf8, int len, float size, const char* family, int style)
		{
			return PanelCanvasRenderer::MeasureText(utf8, len, size, family, style);
		}

		QString SystemCountryCode()
		{
			const QString locale_name = QLocale::system().name();
			const QString country = locale_name.section(QLatin1Char('_'), 1, 1);
			return country.isEmpty() ? QStringLiteral("US") : country;
		}

		struct BatteryReading
		{
			int percent = -1;
			bool charging = false;
		};

		BatteryReading ReadLinuxBattery()
		{
			BatteryReading out;
#ifdef __linux__
			const QDir dir(QStringLiteral("/sys/class/power_supply"));
			const QStringList entries = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
			for (const QString& entry : entries)
			{
				QFile type_file(dir.filePath(entry + QStringLiteral("/type")));
				if (!type_file.open(QIODevice::ReadOnly))
					continue;
				if (QString::fromUtf8(type_file.readAll()).trimmed() != QStringLiteral("Battery"))
					continue;

				QFile cap_file(dir.filePath(entry + QStringLiteral("/capacity")));
				if (!cap_file.open(QIODevice::ReadOnly))
					continue;
				bool ok = false;
				const int pct = QString::fromUtf8(cap_file.readAll()).trimmed().toInt(&ok);
				if (!ok)
					continue;

				out.percent = std::clamp(pct, 0, 100);
				QFile status_file(dir.filePath(entry + QStringLiteral("/status")));
				if (status_file.open(QIODevice::ReadOnly))
					out.charging = (QString::fromUtf8(status_file.readAll()).trimmed() == QStringLiteral("Charging"));
				return out;
			}
#endif
			return out;
		}
	} // namespace

	void Manager::Start()
	{
		if (s_manager)
			return;
		s_manager = std::unique_ptr<Manager>(new Manager());
		s_manager->Initialize();
	}

	void Manager::Shutdown()
	{
		s_manager.reset();
	}

	void Manager::ToggleVisible()
	{
		if (!s_manager || !s_manager->m_output)
			return;
		s_manager->m_user_hidden = !s_manager->m_user_hidden;
		if (s_manager->m_user_hidden)
		{
			GamePanels::Host::SetActive(false);
			s_manager->m_presented_revision = -1;
			s_manager->m_output->SetVisible(false);
		}
		else
		{
			GamePanels::Host::SetActive(true);
			s_manager->m_force_redraw = true;
			s_manager->m_presented_revision = -1;
			s_manager->Tick();
		}
	}

	Manager::Manager() = default;

	Manager::~Manager()
	{
		Teardown();
	}

	void Manager::Initialize()
	{
		if (!Host::GetBaseBoolSettingValue("UI", "SecondScreenEnabled", true))
			return;

		// Only load the native game-panels library if a usable second display opens.
		auto on_tap = [this](float x, float y, bool held) { HandleTap(x, y, held); };
		auto on_resize = [this](QSize size) { HandleResize(size); };
		auto on_close = [this]() { HandleClose(); };

		std::unique_ptr<Output> output;
#ifdef ARMSX2_WAYLAND_SECOND_SCREEN
		if (!ArmadaWaylandOutput::DetectSocketName().empty())
		{
			auto wl = std::make_unique<ArmadaWaylandOutput>();
			if (wl->Open(on_tap, on_resize, on_close))
				output = std::move(wl);
		}
#endif
		if (!output && QtSecondScreenOutput::IsAvailable())
		{
			auto qt = std::make_unique<QtSecondScreenOutput>();
			if (qt->Open(on_tap, on_resize, on_close))
				output = std::move(qt);
		}

		if (!output)
			return;

		if (!m_runtime.Initialize(&MeasureTextThunk, nullptr))
		{
			output->Close();
			return;
		}

		m_output = std::move(output);

		const QByteArray country = SystemCountryCode().toUtf8();
		const bool default_miles = m_runtime.DefaultUsesMiles(country.constData());
		const bool miles = Host::GetBaseBoolSettingValue("UI", "SecondScreenMiles", default_miles);
		m_runtime.SetMiles(miles);

		m_runtime.SetI18n("secondScreen.gauges.tapZoom", tr("TAP TO ZOOM").toUtf8().constData());
		m_runtime.SetI18n("secondScreen.gauges.tapHide", tr("TAP TO HIDE").toUtf8().constData());
		m_runtime.SetI18n("secondScreen.gauges.tapShow", tr("TAP TO SHOW").toUtf8().constData());
		m_runtime.SetI18n("secondScreen.gauges.tapUnits", tr("TAP FOR UNITS").toUtf8().constData());
		m_runtime.SetI18n("secondScreen.gauges.dashboardHidden", tr("GAME'S DASHBOARD HIDDEN").toUtf8().constData());
		m_runtime.SetI18n("secondScreen.gauges.dashboardShown", tr("GAME'S DASHBOARD SHOWN").toUtf8().constData());
		m_runtime.SetI18n("secondScreen.gauges.mapLoading", tr("LOADING MAP").toUtf8().constData());
		m_runtime.SetI18n("secondScreen.gauges.mapUnavailable", tr("MAP UNAVAILABLE").toUtf8().constData());

		m_clock.start();
		GamePanels::Host::SetActive(true);

		m_timer.setInterval(50);
		connect(&m_timer, &QTimer::timeout, this, [this]() { Tick(); });

		connect(g_emu_thread, &EmuThread::onVMStarted, this, [this]() {
			m_vm_active = true;
			m_vm_paused = false;
			m_user_hidden = false;
			m_force_redraw = true;
			m_presented_revision = -1;
			m_presented_generation = -1;
			GamePanels::Host::SetActive(true);
			m_timer.start();
		});
		connect(g_emu_thread, &EmuThread::onVMStopped, this, [this]() {
			m_vm_active = false;
			m_vm_paused = false;
			m_timer.stop();
			GamePanels::Host::SetDrawnItems(0);
			GamePanels::Host::CancelLoads();
			WaitPictureLoad();
			m_renderer.ClearBitmaps();
			m_presented_revision = -1;
			m_presented_generation = -1;
			GamePanels::Frame empty{};
			m_runtime.Update(empty, m_clock.elapsed(), false, false, false);
			if (m_output)
				m_output->SetVisible(false);
		});
		connect(g_emu_thread, &EmuThread::onVMPaused, this, [this]() {
			m_vm_paused = true;
			m_force_redraw = true;
		});
		connect(g_emu_thread, &EmuThread::onVMResumed, this, [this]() {
			m_vm_paused = false;
			m_force_redraw = true;
		});
		connect(g_emu_thread, &EmuThread::onGameChanged, this,
			[this](const QString& title, const QString&, const QString&, const QString&, quint32, quint32) {
				m_game_title = title;
				m_user_hidden = false;
				m_force_redraw = true;
				m_presented_revision = -1;
				m_presented_generation = -1;
				GamePanels::Host::SetDrawnItems(0);
				GamePanels::Host::SetActive(true);
			});

		Console.WriteLn("Second screen: initialized (%s)", m_output->Name());
	}

	void Manager::Teardown()
	{
		m_timer.stop();
		GamePanels::Host::SetActive(false);
		WaitPictureLoad();
		m_renderer.ClearBitmaps();
		if (m_output)
		{
			m_output->SetVisible(false);
			m_output->Close();
			m_output.reset();
		}
		m_runtime.Shutdown();
	}

	void Manager::WaitPictureLoad()
	{
		if (m_load_thread.joinable())
			m_load_thread.join();
		m_loading.store(false, std::memory_order_relaxed);
	}

	void Manager::RefreshBatteryIfNeeded(int64_t now_ms)
	{
		if (now_ms - m_last_battery_ms < 10000)
			return;
		m_last_battery_ms = now_ms;
		const BatteryReading next = ReadLinuxBattery();
		if (next.percent != m_battery_percent || next.charging != m_battery_charging)
		{
			m_battery_percent = next.percent;
			m_battery_charging = next.charging;
			m_force_redraw = true;
		}
	}

	void Manager::Tick()
	{
		if (!m_output || !m_runtime.IsReady() || m_user_hidden)
			return;

		const int64_t now_ms = m_clock.elapsed();
		GamePanels::Frame frame{};
		if (m_vm_active)
			GamePanels::Host::Read(frame);

		const int32_t frame_generation = frame[GamePanels::Generation];
		if (frame_generation != m_presented_generation)
			GamePanels::Host::SetDrawnItems(0);

		const RuntimeUpdate upd = m_runtime.Update(frame, now_ms, m_vm_active, m_vm_paused, m_vm_active && !m_user_hidden);
		m_last_update = upd;

		const bool show_gauges = (upd.flags & FLAG_SHOW_GAUGES) != 0 && !m_user_hidden;
		if (!show_gauges)
		{
			GamePanels::Host::SetDrawnItems(0);
			m_presented_revision = -1;
			if (m_output->IsVisible())
				m_output->SetVisible(false);
			return;
		}

		if (!m_output->IsVisible())
		{
			m_output->SetVisible(true);
			m_force_redraw = true;
			m_presented_revision = -1;
		}

		if ((upd.flags & FLAG_WANTS_LOAD) != 0 && !m_loading.load(std::memory_order_acquire))
			StartPictureLoad(upd);

		if (!m_output->IsVisible())
		{
			GamePanels::Host::SetDrawnItems(0);
			return;
		}

		RefreshBatteryIfNeeded(now_ms);
		const QString clock_now = QTime::currentTime().toString(QStringLiteral("HH:mm"));
		if (clock_now != m_last_clock)
		{
			m_last_clock = clock_now;
			m_force_redraw = true;
		}

		const bool needs_draw = (upd.revision != m_presented_revision) || (frame_generation != m_presented_generation) || m_force_redraw;
		if (needs_draw)
		{
			if (RenderAndPresent())
			{
				m_presented_revision = upd.revision;
				m_presented_generation = frame_generation;
				m_force_redraw = false;
				GamePanels::Host::SetDrawnItems(upd.drawn_items);
			}
			else
			{
				GamePanels::Host::SetDrawnItems(0);
			}
		}
		else
		{
			GamePanels::Host::SetDrawnItems(upd.drawn_items);
		}
	}

	void Manager::StartPictureLoad(const RuntimeUpdate& update)
	{
		WaitPictureLoad();
		void* load_handle = m_runtime.BeginLoad(update.load_game, update.load_generation, update.load_scene, update.load_missing);
		if (!load_handle)
			return;

		m_loading.store(true, std::memory_order_release);
		const int game_id = update.load_game;
		const int gen = update.load_generation;
		const int scene = update.load_scene;
		const int missing = update.load_missing;
		const int changed = update.load_changed;
		const int wanted = missing | changed;

		m_load_thread = std::thread([this, load_handle, game_id, gen, scene, missing, changed, wanted]() {
			graal_isolatethread_t* worker = m_runtime.AttachWorkerThread();
			if (worker)
			{
				const GamePanels::Publish pub = [this, worker, load_handle](
													const char* name, int w, int h, int tile, const std::vector<u32>& pixels) {
					m_runtime.AcceptTexture(worker, load_handle, name, w, h, tile, pixels.data(), static_cast<int>(pixels.size()));
					return true;
				};
				const int left = static_cast<int>(GamePanels::Host::LoadPictures(
					static_cast<GamePanels::Game>(game_id), static_cast<u32>(gen), static_cast<s32>(scene),
					static_cast<GamePanels::Parts>(wanted), pub));
				m_runtime.FinishLoad(worker, load_handle, missing, changed, left, m_clock.elapsed());
				m_runtime.DetachWorkerThread(worker);
			}
			else
			{
				const int64_t now_ms = m_clock.elapsed();
				QMetaObject::invokeMethod(
					this,
					[this, load_handle, missing, now_ms]() { m_runtime.CancelLoad(load_handle, missing, now_ms); },
					Qt::QueuedConnection);
			}
			m_loading.store(false, std::memory_order_release);
		});
	}

	bool Manager::RenderAndPresent()
	{
		if (!m_output || !m_output->IsVisible() || !m_runtime.IsReady())
			return false;

		const QSize sz = m_output->Size();
		if (sz.width() <= 0 || sz.height() <= 0)
			return false;

		if (m_framebuffer.size() != sz)
			m_framebuffer = QImage(sz, QImage::Format_ARGB32_Premultiplied);
		if (m_framebuffer.isNull())
			return false;

		const int bar_height = std::clamp(sz.height() / 22, 36, 56);
		int stream_len = 0;
		const uint8_t* stream = m_runtime.Render(sz.width(), sz.height(), bar_height, &stream_len);
		if (!stream || stream_len <= 0)
			return false;

		BarInfo bar;
		bar.ground_argb = m_last_update.bar_ground;
		bar.text_argb = m_last_update.bar_text;
		bar.accent_argb = m_last_update.bar_accent;
		bar.clock_text = m_last_clock.isEmpty() ? QTime::currentTime().toString(QStringLiteral("HH:mm")) : m_last_clock;
		bar.status_text = m_vm_paused ? tr("PAUSED") : m_game_title;
		bar.battery_percent = m_battery_percent;
		bar.battery_charging = m_battery_charging;
		bar.toggle_text = tr("HIDE");

		if (!m_renderer.Render(m_framebuffer, stream, stream_len, bar_height, bar))
			return false;

		return m_output->Present(m_framebuffer);
	}

	void Manager::HandleTap(float x, float y, bool held)
	{
		if (!m_output || !m_runtime.IsReady())
			return;

		if (m_renderer.ToggleButtonRect().contains(QPointF(x, y)))
		{
			HandleClose();
			return;
		}

		const bool miles_before = m_runtime.GetMiles();
		if (m_runtime.Tap(x, y, held))
		{
			const bool miles_after = m_runtime.GetMiles();
			if (miles_after != miles_before)
			{
				Host::SetBaseBoolSettingValue("UI", "SecondScreenMiles", miles_after);
				Host::CommitBaseSettingChanges();
			}
			m_force_redraw = true;
			Tick();
		}
	}

	void Manager::HandleResize(QSize)
	{
		m_force_redraw = true;
		if (RenderAndPresent())
			m_force_redraw = false;
	}

	void Manager::HandleClose()
	{
		m_user_hidden = true;
		m_presented_revision = -1;
		GamePanels::Host::SetActive(false);
		if (m_output)
			m_output->SetVisible(false);
	}
} // namespace SecondScreen

#include "moc_SecondScreenManager.cpp"
