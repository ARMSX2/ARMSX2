// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "PrecompiledHeader.h"

#include "SecondScreen/QtSecondScreenOutput.h"

#include <QtCore/QElapsedTimer>
#include <QtGui/QCloseEvent>
#include <QtGui/QGuiApplication>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QResizeEvent>
#include <QtGui/QScreen>
#include <QtGui/QWindow>
#include <QtWidgets/QWidget>

#include <cmath>
#include <cstdlib>

namespace SecondScreen
{
	namespace
	{
		bool IsPreviewRequested()
		{
			const char* env = std::getenv("ARMSX2_SECOND_SCREEN_PREVIEW");
			return env && env[0] != '\0' && env[0] != '0';
		}

		QScreen* FindGameWindowScreen(const QWindow* ignore_window)
		{
			for (QWindow* win : QGuiApplication::topLevelWindows())
			{
				if (!win || win == ignore_window || !win->isVisible())
					continue;
				if (QScreen* s = win->screen())
					return s;
			}
			return QGuiApplication::primaryScreen();
		}

		QScreen* FindSecondaryScreenExcluding(QScreen* host_screen)
		{
			const QList<QScreen*> screens = QGuiApplication::screens();
			if (screens.size() < 2)
				return nullptr;
			for (QScreen* screen : screens)
			{
				if (screen && screen != host_screen)
					return screen;
			}
			return nullptr;
		}
	} // namespace

	class QtSecondScreenOutput::PanelWidget final : public QWidget
	{
	public:
		PanelWidget(TapCallback on_tap, ResizeCallback on_resize, CloseCallback on_close)
			: QWidget(nullptr)
			, m_on_tap(std::move(on_tap))
			, m_on_resize(std::move(on_resize))
			, m_on_close(std::move(on_close))
		{
			setWindowTitle(QStringLiteral("ARMSX2 Second Screen"));
			setAttribute(Qt::WA_OpaquePaintEvent, true);
		}

		void SetFrame(const QImage& img)
		{
			m_image = img;
			update();
		}

	protected:
		void paintEvent(QPaintEvent*) override
		{
			QPainter painter(this);
			if (!m_image.isNull())
				painter.drawImage(rect(), m_image);
			else
				painter.fillRect(rect(), QColor(0x11, 0x15, 0x1c));
		}

		void resizeEvent(QResizeEvent* ev) override
		{
			QWidget::resizeEvent(ev);
			if (m_on_resize)
				m_on_resize(ev->size());
		}

		void closeEvent(QCloseEvent* ev) override
		{
			ev->ignore();
			hide();
			if (m_on_close)
				m_on_close();
		}

		void mousePressEvent(QMouseEvent* ev) override
		{
			if (ev->button() != Qt::LeftButton)
				return;
			m_down = true;
			m_still = true;
			m_down_pos = ev->position();
			m_press_timer.restart();
		}

		void mouseMoveEvent(QMouseEvent* ev) override
		{
			if (!m_down)
				return;
			const QPointF delta = ev->position() - m_down_pos;
			if (std::hypot(delta.x(), delta.y()) > 16.0)
				m_still = false;
		}

		void mouseReleaseEvent(QMouseEvent* ev) override
		{
			if (!m_down || ev->button() != Qt::LeftButton)
				return;
			m_down = false;
			if (m_still && m_on_tap)
				m_on_tap(static_cast<float>(ev->position().x()), static_cast<float>(ev->position().y()), m_press_timer.elapsed() >= 500);
		}

	private:
		TapCallback m_on_tap;
		ResizeCallback m_on_resize;
		CloseCallback m_on_close;
		QImage m_image;
		bool m_down = false;
		bool m_still = false;
		QPointF m_down_pos;
		QElapsedTimer m_press_timer;
	};

	QtSecondScreenOutput::QtSecondScreenOutput() = default;

	QtSecondScreenOutput::~QtSecondScreenOutput()
	{
		Close();
	}

	bool QtSecondScreenOutput::IsAvailable()
	{
		return IsPreviewRequested() || QGuiApplication::screens().size() >= 2;
	}

	QScreen* QtSecondScreenOutput::SelectSecondaryScreen() const
	{
		const QWindow* self = m_widget ? m_widget->windowHandle() : nullptr;
		return FindSecondaryScreenExcluding(FindGameWindowScreen(self));
	}

	bool QtSecondScreenOutput::Open(TapCallback on_tap, ResizeCallback on_resize, CloseCallback on_close)
	{
		if (m_widget)
			return true;

		m_preview_mode = IsPreviewRequested();
		m_on_close = std::move(on_close);
		m_screen = m_preview_mode ? nullptr : SelectSecondaryScreen();
		if (!m_preview_mode && !m_screen)
			return false;

		m_widget = std::make_unique<PanelWidget>(std::move(on_tap), std::move(on_resize), [this]() {
			if (m_on_close)
				m_on_close();
		});
		if (m_preview_mode)
		{
			m_widget->resize(620, 540);
		}
		else
		{
			m_widget->setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
			m_widget->setGeometry(m_screen->geometry());
			connect(qGuiApp, &QGuiApplication::screenRemoved, this, &QtSecondScreenOutput::HandleScreenRemoved);
		}
		return true;
	}

	void QtSecondScreenOutput::HandleScreenRemoved(QScreen* screen)
	{
		if (m_preview_mode || !screen || screen != m_screen)
			return;
		// Never allow Qt to migrate the fullscreen panel onto the monitor running gameplay.
		m_screen = nullptr;
		if (m_widget)
			m_widget->hide();
		if (m_on_close)
			m_on_close();
	}

	void QtSecondScreenOutput::Close()
	{
		disconnect(qGuiApp, &QGuiApplication::screenRemoved, this, &QtSecondScreenOutput::HandleScreenRemoved);
		m_screen = nullptr;
		if (m_widget)
		{
			m_widget->hide();
			m_widget.reset();
		}
	}

	void QtSecondScreenOutput::SetVisible(bool visible)
	{
		if (!m_widget)
			return;
		if (visible)
		{
			if (m_preview_mode)
			{
				m_widget->show();
				return;
			}
			QScreen* target = SelectSecondaryScreen();
			if (!target)
			{
				m_widget->hide();
				return;
			}
			m_screen = target;
			m_widget->setGeometry(target->geometry());
			m_widget->winId();
			if (QWindow* wh = m_widget->windowHandle())
				wh->setScreen(target);
			m_widget->showFullScreen();
		}
		else
		{
			m_widget->hide();
		}
	}

	bool QtSecondScreenOutput::IsVisible() const
	{
		if (!m_widget || !m_widget->isVisible())
			return false;
		if (!m_preview_mode && !m_screen)
			return false;
		return true;
	}

	QSize QtSecondScreenOutput::Size() const
	{
		return m_widget ? m_widget->size() : QSize(1240, 1080);
	}

	bool QtSecondScreenOutput::Present(const QImage& image)
	{
		if (!IsVisible() || image.isNull())
			return false;
		m_widget->SetFrame(image);
		return true;
	}
} // namespace SecondScreen

#include "moc_QtSecondScreenOutput.cpp"
