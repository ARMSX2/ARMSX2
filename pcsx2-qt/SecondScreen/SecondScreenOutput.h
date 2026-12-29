// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <QtCore/QSize>
#include <QtGui/QImage>

#include <functional>

namespace SecondScreen
{
	class Output
	{
	public:
		using TapCallback = std::function<void(float x, float y, bool held)>;
		using ResizeCallback = std::function<void(QSize size)>;
		using CloseCallback = std::function<void()>;

		virtual ~Output() = default;

		virtual const char* Name() const = 0;
		virtual bool Open(TapCallback on_tap, ResizeCallback on_resize, CloseCallback on_close) = 0;
		virtual void Close() = 0;
		virtual void SetVisible(bool visible) = 0;
		virtual bool IsVisible() const = 0;
		virtual QSize Size() const = 0;
		virtual bool Present(const QImage& image) = 0;
	};
} // namespace SecondScreen
