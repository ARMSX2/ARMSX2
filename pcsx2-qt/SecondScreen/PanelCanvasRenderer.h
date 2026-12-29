// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <QtCore/QHash>
#include <QtCore/QRectF>
#include <QtCore/QString>
#include <QtGui/QColor>
#include <QtGui/QImage>

#include <cstdint>

namespace SecondScreen
{
	struct BarInfo
	{
		uint32_t ground_argb = 0xff11151cu;
		uint32_t text_argb = 0xffe6eaf0u;
		uint32_t accent_argb = 0xff7fb2ffu;
		QString clock_text;
		QString status_text;
		int battery_percent = -1;
		bool battery_charging = false;
		QString toggle_text;
	};

	class PanelCanvasRenderer
	{
	public:
		PanelCanvasRenderer() = default;

		void ClearBitmaps();
		bool Render(QImage& target, const uint8_t* stream, int stream_len, int bar_height, const BarInfo& bar);

		QRectF ToggleButtonRect() const { return m_toggle_rect; }

		static float MeasureText(const char* utf8, int len, float size, const char* family, int style);

	private:
		QHash<int32_t, QImage> m_bitmaps;
		QRectF m_toggle_rect;
	};
} // namespace SecondScreen
