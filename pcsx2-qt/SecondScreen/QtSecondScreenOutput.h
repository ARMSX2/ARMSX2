// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "SecondScreen/SecondScreenOutput.h"

#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtGui/QScreen>

#include <memory>

namespace SecondScreen
{
	class QtSecondScreenOutput final : public QObject, public Output
	{
		Q_OBJECT

	public:
		QtSecondScreenOutput();
		~QtSecondScreenOutput() override;

		static bool IsAvailable();

		const char* Name() const override { return "Qt Secondary Screen"; }
		bool Open(TapCallback on_tap, ResizeCallback on_resize, CloseCallback on_close) override;
		void Close() override;
		void SetVisible(bool visible) override;
		bool IsVisible() const override;
		QSize Size() const override;
		bool Present(const QImage& image) override;

	private:
		class PanelWidget;

		QScreen* SelectSecondaryScreen() const;
		void HandleScreenRemoved(QScreen* screen);

		std::unique_ptr<PanelWidget> m_widget;
		QPointer<QScreen> m_screen;
		CloseCallback m_on_close;
		bool m_preview_mode = false;
	};
} // namespace SecondScreen
