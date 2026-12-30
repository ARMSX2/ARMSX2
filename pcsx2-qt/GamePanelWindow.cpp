// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanelWindow.h"
#include "KotlinUI.h"
#include "QtHost.h"
#include "pcsx2/Host.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QTimer>
#include <QtGui/QGuiApplication>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QRasterWindow>
#include <QtGui/QScreen>

namespace
{
	class Dashboard final : public QRasterWindow
	{
	public:
		explicit Dashboard(QWindow* game)
			: m_game(game)
		{
			setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
			setTitle(QStringLiteral("ARMSX2"));
			m_timer.setInterval(50);
			connect(&m_timer, &QTimer::timeout, this, &Dashboard::tick);
			connect(game, &QWindow::screenChanged, this, &Dashboard::discover);
			connect(qGuiApp, &QGuiApplication::screenAdded, this, &Dashboard::discover);
			connect(qGuiApp, &QGuiApplication::screenRemoved, this, &Dashboard::discover);
			discover();
		}

		~Dashboard() override { detach(); }

	private:
		void detach()
		{
			hide();
			if (m_connected)
			{
				m_panel.Presented(false);
				m_panel.Update(false);
			}
			m_connected = false;
		}

		void discover()
		{
			detach();
			m_checked = false;
			// With more than two displays the intended one is ambiguous.
			if (QGuiApplication::screens().size() == 2)
				m_timer.start();
			else
				m_timer.stop();
		}

		void tick()
		{
			const auto screens = QGuiApplication::screens();
			if (!m_checked && !KotlinUI::IsStarted() && g_emu_thread && g_emu_thread->isRunningFullscreenUI() && QtHost::IsVMValid())
			{
				m_checked = true;
				Host::RunOnCPUThread([]() {
					if (g_emu_thread->isRunningFullscreenUI())
						KotlinUI::StartForPanel();
				});
			}
			if (!m_game->isVisible() || !g_emu_thread || !g_emu_thread->isRunningFullscreenUI() ||
				!KotlinUI::IsStarted() || screens.size() != 2 || !screens.contains(m_game->screen()))
			{
				detach();
				return;
			}
			QScreen* other = screens[0] == m_game->screen() ? screens[1] : screens[0];
			m_connected = true;
			const bool fresh = m_panel.Update(true);
			if (!m_panel.Current())
			{
				hide();
				return;
			}
			if (!isVisible())
			{
				setScreen(other);
				setGeometry(other->geometry());
				showFullScreen();
			}
			if (screen() != other)
				hide();
			else if (fresh)
				update();
		}

		QRect bounds() const
		{
			const QSize size = QSize(m_panel.WIDTH, m_panel.HEIGHT).scaled(this->size(), Qt::KeepAspectRatio);
			return QRect((width() - size.width()) / 2, (height() - size.height()) / 2, size.width(), size.height());
		}

		bool event(QEvent* event) override
		{
			// QRasterWindow flushes its backing store after paintEvent returns.
			const auto type = event->type();
			const bool result = QRasterWindow::event(event);
			if (m_painted)
			{
				m_painted = false;
				m_panel.Presented(isExposed() && isVisible() && screen() != m_game->screen());
			}
			else if (type == QEvent::Hide || (type == QEvent::Expose && !isExposed()))
				m_panel.Presented(false);
			return result;
		}

		void paintEvent(QPaintEvent*) override
		{
			QPainter painter(this);
			painter.fillRect(QRect(QPoint(), size()), Qt::black);
			if (!painter.isActive() || !m_panel.Current() || screen() == m_game->screen())
			{
				m_panel.Presented(false);
				return;
			}
			const QImage image(reinterpret_cast<const uchar*>(m_panel.pixels.data()), m_panel.WIDTH, m_panel.HEIGHT, QImage::Format_ARGB32);
			if (image.isNull())
			{
				m_panel.Presented(false);
				return;
			}
			painter.setRenderHint(QPainter::SmoothPixmapTransform);
			painter.drawImage(bounds(), image);
			m_painted = painter.end();
			if (!m_painted)
				m_panel.Presented(false);
		}

		void mousePressEvent(QMouseEvent*) override { m_press.start(); }

		void mouseReleaseEvent(QMouseEvent* event) override
		{
			const QRect area = bounds();
			if (!m_panel.Current() || !area.contains(event->pos()) || !m_press.isValid())
				return;
			const QPointF p = event->position() - area.topLeft();
			if (m_panel.Update(true, p.x() * m_panel.WIDTH / area.width(), p.y() * m_panel.HEIGHT / area.height(), m_press.elapsed() >= 500))
				update();
			m_press.invalidate();
		}

		QWindow* const m_game;
		KotlinUI::Panel m_panel;
		QTimer m_timer;
		QElapsedTimer m_press;
		bool m_connected = false;
		bool m_checked = false;
		bool m_painted = false;
	};
}

void GamePanelWindow::Watch(QWindow* game)
{
	auto* dashboard = new Dashboard(game);
	QObject::connect(game, &QObject::destroyed, [dashboard] { delete dashboard; });
}
