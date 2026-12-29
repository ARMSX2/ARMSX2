// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "SecondScreen/GamePanelsRuntime.h"
#include "SecondScreen/PanelCanvasRenderer.h"
#include "SecondScreen/SecondScreenOutput.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QTimer>
#include <QtGui/QImage>

#include <atomic>
#include <memory>
#include <thread>

namespace SecondScreen
{
	class Manager final : public QObject
	{
		Q_OBJECT

	public:
		~Manager() override;

		static void Start();
		static void Shutdown();
		static void ToggleVisible();

	private:
		Manager();

		void Initialize();
		void Teardown();
		void Tick();
		bool RenderAndPresent();
		void StartPictureLoad(const RuntimeUpdate& update);
		void WaitPictureLoad();
		void HandleTap(float x, float y, bool held);
		void HandleResize(QSize size);
		void HandleClose();
		void RefreshBatteryIfNeeded(int64_t now_ms);

		std::unique_ptr<Output> m_output;
		GamePanelsRuntime m_runtime;
		PanelCanvasRenderer m_renderer;

		QTimer m_timer;
		QElapsedTimer m_clock;
		QImage m_framebuffer;

		bool m_vm_active = false;
		bool m_vm_paused = false;
		bool m_user_hidden = false;
		bool m_force_redraw = true;
		int m_presented_revision = -1;
		int32_t m_presented_generation = -1;
		QString m_game_title;
		QString m_last_clock;
		int m_battery_percent = -1;
		bool m_battery_charging = false;
		int64_t m_last_battery_ms = -100000;
		RuntimeUpdate m_last_update;

		std::atomic<bool> m_loading{false};
		std::thread m_load_thread;
	};
} // namespace SecondScreen
