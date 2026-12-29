// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#ifdef ARMSX2_WAYLAND_SECOND_SCREEN

#include "SecondScreen/SecondScreenOutput.h"

#include <QtCore/QObject>
#include <QtCore/QSocketNotifier>
#include <QtGui/QImage>

#include <array>
#include <cstdint>
#include <memory>
#include <string>

struct wl_display;
struct wl_registry;
struct wl_compositor;
struct wl_shm;
struct wl_output;
struct wl_seat;
struct wl_touch;
struct wl_surface;
struct wl_buffer;
struct xdg_wm_base;
struct xdg_surface;
struct xdg_toplevel;

namespace SecondScreen
{
	class ArmadaWaylandOutput final : public QObject, public Output
	{
		Q_OBJECT

	public:
		ArmadaWaylandOutput();
		~ArmadaWaylandOutput() override;

		static std::string DetectSocketName();

		const char* Name() const override { return "Armada Wayland"; }
		bool Open(TapCallback on_tap, ResizeCallback on_resize, CloseCallback on_close) override;
		void Close() override;
		void SetVisible(bool visible) override;
		bool IsVisible() const override { return m_visible && m_configured; }
		QSize Size() const override { return m_size; }
		bool Present(const QImage& image) override;

		// Wayland listener callbacks (public for static C thunks).
		void OnRegistryGlobal(uint32_t name, const char* interface, uint32_t version);
		void OnOutputGeometry(int32_t transform);
		void OnOutputMode(uint32_t flags, int32_t width, int32_t height);
		void OnOutputDone();
		void OnSeatCapabilities(uint32_t caps);
		void OnXdgSurfaceConfigure(uint32_t serial);
		void OnXdgToplevelConfigure(int32_t width, int32_t height);
		void OnXdgToplevelClose();
		void OnTouchDown(int32_t id, uint32_t time_ms, double x, double y);
		void OnTouchMotion(int32_t id, double x, double y);
		void OnTouchUp(int32_t id, uint32_t time_ms);
		void OnTouchCancel();
		void OnBufferRelease(wl_buffer* buffer);

	private:
		struct ShmSlot
		{
			wl_buffer* buffer = nullptr;
			void* data = nullptr;
			size_t byte_size = 0;
			int width = 0;
			int height = 0;
			bool busy = false;
		};

		bool EnsureSlot(ShmSlot& slot, int width, int height);
		void DestroySlot(ShmSlot& slot);
		void DestroySurface();
		void DispatchEvents();
		bool CommitImage(const QImage& image);

		std::string m_socket_name;
		TapCallback m_on_tap;
		ResizeCallback m_on_resize;
		CloseCallback m_on_close;

		wl_display* m_display = nullptr;
		wl_registry* m_registry = nullptr;
		wl_compositor* m_compositor = nullptr;
		uint32_t m_compositor_version = 0;
		wl_shm* m_shm = nullptr;
		wl_output* m_output = nullptr;
		wl_seat* m_seat = nullptr;
		wl_touch* m_touch = nullptr;
		xdg_wm_base* m_xdg_wm_base = nullptr;

		wl_surface* m_surface = nullptr;
		xdg_surface* m_xdg_surface = nullptr;
		xdg_toplevel* m_xdg_toplevel = nullptr;

		std::unique_ptr<QSocketNotifier> m_notifier;
		std::array<ShmSlot, 2> m_slots{};
		QImage m_pending_image;

		bool m_visible = false;
		bool m_configured = false;
		QSize m_size{1240, 1080};
		QSize m_pending_size;
		int32_t m_output_width = 0;
		int32_t m_output_height = 0;
		int32_t m_output_transform = 0;

		bool m_touch_active = false;
		int32_t m_touch_id = -1;
		uint32_t m_touch_down_ms = 0;
		double m_touch_down_x = 0.0;
		double m_touch_down_y = 0.0;
		double m_touch_last_x = 0.0;
		double m_touch_last_y = 0.0;
		bool m_touch_still = false;
	};
} // namespace SecondScreen

#endif // ARMSX2_WAYLAND_SECOND_SCREEN
