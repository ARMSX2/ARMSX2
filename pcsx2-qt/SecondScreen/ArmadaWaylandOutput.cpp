// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "PrecompiledHeader.h"

#ifdef ARMSX2_WAYLAND_SECOND_SCREEN

#include "SecondScreen/ArmadaWaylandOutput.h"

#include "common/Console.h"

#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace SecondScreen
{
	namespace
	{
		constexpr double TOUCH_SLOP_PX = 24.0;
		constexpr uint32_t LONG_PRESS_MS = 500;

		bool IsSocketPath(const std::string& path)
		{
			struct stat st{};
			return stat(path.c_str(), &st) == 0 && S_ISSOCK(st.st_mode);
		}

		const wl_registry_listener s_registry_listener = {
			.global = [](void* data, wl_registry*, uint32_t name, const char* iface, uint32_t version) {
				static_cast<ArmadaWaylandOutput*>(data)->OnRegistryGlobal(name, iface, version);
			},
			.global_remove = [](void*, wl_registry*, uint32_t) {},
		};

		const xdg_wm_base_listener s_xdg_wm_base_listener = {
			.ping = [](void*, xdg_wm_base* base, uint32_t serial) { xdg_wm_base_pong(base, serial); },
		};

		const xdg_surface_listener s_xdg_surface_listener = {
			.configure = [](void* data, xdg_surface*, uint32_t serial) {
				static_cast<ArmadaWaylandOutput*>(data)->OnXdgSurfaceConfigure(serial);
			},
		};

		const xdg_toplevel_listener s_xdg_toplevel_listener = {
			.configure = [](void* data, xdg_toplevel*, int32_t width, int32_t height, wl_array*) {
				static_cast<ArmadaWaylandOutput*>(data)->OnXdgToplevelConfigure(width, height);
			},
			.close = [](void* data, xdg_toplevel*) { static_cast<ArmadaWaylandOutput*>(data)->OnXdgToplevelClose(); },
#ifdef XDG_TOPLEVEL_CONFIGURE_BOUNDS_SINCE_VERSION
			.configure_bounds = [](void*, xdg_toplevel*, int32_t, int32_t) {},
#endif
#ifdef XDG_TOPLEVEL_WM_CAPABILITIES_SINCE_VERSION
			.wm_capabilities = [](void*, xdg_toplevel*, wl_array*) {},
#endif
		};

		const wl_touch_listener s_touch_listener = {
			.down = [](void* data, wl_touch*, uint32_t, uint32_t time, wl_surface*, int32_t id, wl_fixed_t x, wl_fixed_t y) {
				static_cast<ArmadaWaylandOutput*>(data)->OnTouchDown(id, time, wl_fixed_to_double(x), wl_fixed_to_double(y));
			},
			.up = [](void* data, wl_touch*, uint32_t, uint32_t time, int32_t id) {
				static_cast<ArmadaWaylandOutput*>(data)->OnTouchUp(id, time);
			},
			.motion = [](void* data, wl_touch*, uint32_t, int32_t id, wl_fixed_t x, wl_fixed_t y) {
				static_cast<ArmadaWaylandOutput*>(data)->OnTouchMotion(id, wl_fixed_to_double(x), wl_fixed_to_double(y));
			},
			.frame = [](void*, wl_touch*) {},
			.cancel = [](void* data, wl_touch*) { static_cast<ArmadaWaylandOutput*>(data)->OnTouchCancel(); },
#ifdef WL_TOUCH_SHAPE_SINCE_VERSION
			.shape = [](void*, wl_touch*, int32_t, wl_fixed_t, wl_fixed_t) {},
#endif
#ifdef WL_TOUCH_ORIENTATION_SINCE_VERSION
			.orientation = [](void*, wl_touch*, int32_t, wl_fixed_t) {},
#endif
		};

		const wl_seat_listener s_seat_listener = {
			.capabilities = [](void* data, wl_seat*, uint32_t caps) {
				static_cast<ArmadaWaylandOutput*>(data)->OnSeatCapabilities(caps);
			},
			.name = [](void*, wl_seat*, const char*) {},
		};

		const wl_buffer_listener s_buffer_listener = {
			.release = [](void* data, wl_buffer* buffer) { static_cast<ArmadaWaylandOutput*>(data)->OnBufferRelease(buffer); },
		};

		const wl_output_listener s_output_listener = {
			.geometry = [](void* data, wl_output*, int32_t, int32_t, int32_t, int32_t, int32_t, const char*, const char*, int32_t transform) {
				static_cast<ArmadaWaylandOutput*>(data)->OnOutputGeometry(transform);
			},
			.mode = [](void* data, wl_output*, uint32_t flags, int32_t width, int32_t height, int32_t) {
				static_cast<ArmadaWaylandOutput*>(data)->OnOutputMode(flags, width, height);
			},
			.done = [](void* data, wl_output*) { static_cast<ArmadaWaylandOutput*>(data)->OnOutputDone(); },
			.scale = [](void*, wl_output*, int32_t) {},
#ifdef WL_OUTPUT_NAME_SINCE_VERSION
			.name = [](void*, wl_output*, const char*) {},
#endif
#ifdef WL_OUTPUT_DESCRIPTION_SINCE_VERSION
			.description = [](void*, wl_output*, const char*) {},
#endif
		};
	} // namespace

	ArmadaWaylandOutput::ArmadaWaylandOutput() = default;

	ArmadaWaylandOutput::~ArmadaWaylandOutput()
	{
		Close();
	}

	std::string ArmadaWaylandOutput::DetectSocketName()
	{
		const char* runtime_dir = std::getenv("XDG_RUNTIME_DIR");
		const auto check_name = [runtime_dir](const char* name) -> std::string {
			if (!name || name[0] == '\0')
				return {};
			if (name[0] == '/')
				return IsSocketPath(name) ? std::string(name) : std::string();
			if (!runtime_dir || runtime_dir[0] == '\0')
				return {};
			const std::string full = std::string(runtime_dir) + "/" + name;
			return IsSocketPath(full) ? std::string(name) : std::string();
		};

		if (std::string s = check_name(std::getenv("ARMSX2_SECOND_SCREEN_WAYLAND")); !s.empty())
			return s;
		if (std::string s = check_name(std::getenv("ARMADA_EXT_WAYLAND_DISPLAY")); !s.empty())
			return s;

		const char* primary = std::getenv("WAYLAND_DISPLAY");
		// On Armada OS with bottom-screen Plasma/ArmadaLive active, kwin_wayland owns
		// gamescope-secondary via XWayland, so Wayland toplevels must connect to
		// armada-plasma-bottom to stack above Plasma; fall back to gamescope-secondary
		// when bottom Plasma is disabled.
		for (const char* candidate : {"armada-plasma-bottom", "gamescope-secondary"})
		{
			if (primary && std::strcmp(primary, candidate) == 0)
				continue;
			if (std::string s = check_name(candidate); !s.empty())
				return s;
		}
		return {};
	}

	bool ArmadaWaylandOutput::Open(TapCallback on_tap, ResizeCallback on_resize, CloseCallback on_close)
	{
		if (m_display)
			return true;

		m_socket_name = DetectSocketName();
		if (m_socket_name.empty())
			return false;

		m_on_tap = std::move(on_tap);
		m_on_resize = std::move(on_resize);
		m_on_close = std::move(on_close);

		m_display = wl_display_connect(m_socket_name.c_str());
		if (!m_display)
		{
			Console.Warning("Second screen: failed to connect to Wayland display '%s'", m_socket_name.c_str());
			return false;
		}

		m_registry = wl_display_get_registry(m_display);
		wl_registry_add_listener(m_registry, &s_registry_listener, this);
		wl_display_roundtrip(m_display);
		wl_display_roundtrip(m_display);

		if (!m_compositor || !m_shm || !m_xdg_wm_base)
		{
			Console.Warning("Second screen: Wayland display '%s' missing compositor/shm/xdg_wm_base", m_socket_name.c_str());
			Close();
			return false;
		}

		const int fd = wl_display_get_fd(m_display);
		m_notifier = std::make_unique<QSocketNotifier>(fd, QSocketNotifier::Read, this);
		connect(m_notifier.get(), &QSocketNotifier::activated, this, [this]() { DispatchEvents(); });

		Console.WriteLn("Second screen: connected to Armada Wayland display '%s'", m_socket_name.c_str());
		return true;
	}

	void ArmadaWaylandOutput::Close()
	{
		m_notifier.reset();
		DestroySurface();
		for (ShmSlot& slot : m_slots)
			DestroySlot(slot);

		if (m_touch)
		{
			wl_touch_destroy(m_touch);
			m_touch = nullptr;
		}
		if (m_seat)
		{
			wl_seat_destroy(m_seat);
			m_seat = nullptr;
		}
		if (m_output)
		{
			wl_output_destroy(m_output);
			m_output = nullptr;
		}
		if (m_xdg_wm_base)
		{
			xdg_wm_base_destroy(m_xdg_wm_base);
			m_xdg_wm_base = nullptr;
		}
		if (m_shm)
		{
			wl_shm_destroy(m_shm);
			m_shm = nullptr;
		}
		if (m_compositor)
		{
			wl_compositor_destroy(m_compositor);
			m_compositor = nullptr;
		}
		m_compositor_version = 0;
		if (m_registry)
		{
			wl_registry_destroy(m_registry);
			m_registry = nullptr;
		}
		if (m_display)
		{
			wl_display_flush(m_display);
			wl_display_disconnect(m_display);
			m_display = nullptr;
		}
		m_visible = false;
		m_configured = false;
		m_pending_size = QSize();
		m_pending_image = QImage();
		m_output_width = 0;
		m_output_height = 0;
		m_output_transform = 0;
	}

	void ArmadaWaylandOutput::DestroySurface()
	{
		if (m_xdg_toplevel)
		{
			xdg_toplevel_destroy(m_xdg_toplevel);
			m_xdg_toplevel = nullptr;
		}
		if (m_xdg_surface)
		{
			xdg_surface_destroy(m_xdg_surface);
			m_xdg_surface = nullptr;
		}
		if (m_surface)
		{
			wl_surface_destroy(m_surface);
			m_surface = nullptr;
		}
		m_configured = false;
		m_pending_size = QSize();
		m_pending_image = QImage();
		m_touch_active = false;
		if (m_display)
			wl_display_flush(m_display);
	}

	void ArmadaWaylandOutput::SetVisible(bool visible)
	{
		if (!m_display || m_visible == visible)
			return;

		m_visible = visible;
		if (!visible)
		{
			// Drop the toplevel so Armada's bottom-screen compositor shows ArmadaLive / Plasma again.
			DestroySurface();
			return;
		}

		m_surface = wl_compositor_create_surface(m_compositor);
		m_xdg_surface = xdg_wm_base_get_xdg_surface(m_xdg_wm_base, m_surface);
		xdg_surface_add_listener(m_xdg_surface, &s_xdg_surface_listener, this);
		m_xdg_toplevel = xdg_surface_get_toplevel(m_xdg_surface);
		xdg_toplevel_add_listener(m_xdg_toplevel, &s_xdg_toplevel_listener, this);
		xdg_toplevel_set_app_id(m_xdg_toplevel, "net.armsx2.ARMSX2.secondscreen");
		xdg_toplevel_set_title(m_xdg_toplevel, "ARMSX2 Second Screen");
		xdg_toplevel_set_fullscreen(m_xdg_toplevel, nullptr);
		wl_surface_commit(m_surface);
		wl_display_roundtrip(m_display);
	}

	bool ArmadaWaylandOutput::EnsureSlot(ShmSlot& slot, int width, int height)
	{
		if (!m_shm || width <= 0 || height <= 0)
			return false;
		if (slot.buffer && slot.width == width && slot.height == height)
			return true;

		DestroySlot(slot);

		const size_t stride = static_cast<size_t>(width) * 4;
		const size_t byte_size = stride * static_cast<size_t>(height);
		const int fd = memfd_create("armsx2-secondscreen", MFD_CLOEXEC);
		if (fd < 0)
			return false;
		if (ftruncate(fd, static_cast<off_t>(byte_size)) != 0)
		{
			close(fd);
			return false;
		}
		void* data = mmap(nullptr, byte_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
		if (data == MAP_FAILED)
		{
			close(fd);
			return false;
		}

		wl_shm_pool* pool = wl_shm_create_pool(m_shm, fd, static_cast<int32_t>(byte_size));
		wl_buffer* buffer = wl_shm_pool_create_buffer(pool, 0, width, height, static_cast<int32_t>(stride), WL_SHM_FORMAT_ARGB8888);
		wl_shm_pool_destroy(pool);
		close(fd);

		if (!buffer)
		{
			munmap(data, byte_size);
			return false;
		}

		wl_buffer_add_listener(buffer, &s_buffer_listener, this);
		slot.buffer = buffer;
		slot.data = data;
		slot.byte_size = byte_size;
		slot.width = width;
		slot.height = height;
		slot.busy = false;
		return true;
	}

	void ArmadaWaylandOutput::DestroySlot(ShmSlot& slot)
	{
		if (slot.buffer)
		{
			wl_buffer_destroy(slot.buffer);
			slot.buffer = nullptr;
		}
		if (slot.data)
		{
			munmap(slot.data, slot.byte_size);
			slot.data = nullptr;
		}
		slot.byte_size = 0;
		slot.width = 0;
		slot.height = 0;
		slot.busy = false;
	}

	bool ArmadaWaylandOutput::CommitImage(const QImage& image)
	{
		if (!m_display || !m_surface || !m_visible || !m_configured || image.isNull())
			return false;

		ShmSlot* chosen = nullptr;
		for (ShmSlot& slot : m_slots)
		{
			if (!slot.busy)
			{
				chosen = &slot;
				break;
			}
		}
		if (!chosen)
			return false;

		const QImage premul = (image.format() == QImage::Format_ARGB32_Premultiplied)
			? image
			: image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
		if (premul.isNull())
			return false;

		const int w = premul.width();
		const int h = premul.height();
		if (!EnsureSlot(*chosen, w, h))
			return false;

		const size_t row_bytes = static_cast<size_t>(w) * 4;
		uint8_t* dst = static_cast<uint8_t*>(chosen->data);
		for (int y = 0; y < h; y++)
			std::memcpy(dst + static_cast<size_t>(y) * row_bytes, premul.constScanLine(y), row_bytes);

		chosen->busy = true;
		wl_surface_attach(m_surface, chosen->buffer, 0, 0);
		if (m_compositor_version >= 4)
			wl_surface_damage_buffer(m_surface, 0, 0, w, h);
		else
			wl_surface_damage(m_surface, 0, 0, w, h);
		wl_surface_commit(m_surface);
		wl_display_flush(m_display);
		return true;
	}

	bool ArmadaWaylandOutput::Present(const QImage& image)
	{
		if (!m_display || !m_surface || !m_visible || !m_configured || image.isNull())
			return false;

		if (CommitImage(image))
		{
			m_pending_image = QImage();
			return true;
		}

		// Both buffers are currently held by the compositor; defer latest frame until wl_buffer.release.
		m_pending_image = image.copy();
		return true;
	}

	void ArmadaWaylandOutput::DispatchEvents()
	{
		if (!m_display)
			return;

		while (wl_display_prepare_read(m_display) != 0)
		{
			if (wl_display_dispatch_pending(m_display) < 0)
			{
				Console.Warning("Second screen: Wayland connection lost (%d)", wl_display_get_error(m_display));
				Close();
				if (m_on_close)
					m_on_close();
				return;
			}
			if (!m_display)
				return;
		}

		if (wl_display_flush(m_display) < 0 && errno != EAGAIN)
		{
			wl_display_cancel_read(m_display);
			Console.Warning("Second screen: Wayland flush failed (%d)", errno);
			Close();
			if (m_on_close)
				m_on_close();
			return;
		}

		if (wl_display_read_events(m_display) < 0 || wl_display_dispatch_pending(m_display) < 0)
		{
			if (m_display && wl_display_get_error(m_display) != 0)
			{
				Console.Warning("Second screen: Wayland connection lost (%d)", wl_display_get_error(m_display));
				Close();
				if (m_on_close)
					m_on_close();
			}
		}
	}

	void ArmadaWaylandOutput::OnRegistryGlobal(uint32_t name, const char* interface, uint32_t version)
	{
		if (std::strcmp(interface, wl_compositor_interface.name) == 0)
		{
			m_compositor_version = std::min(version, 4u);
			m_compositor = static_cast<wl_compositor*>(wl_registry_bind(m_registry, name, &wl_compositor_interface, m_compositor_version));
		}
		else if (std::strcmp(interface, wl_shm_interface.name) == 0)
			m_shm = static_cast<wl_shm*>(wl_registry_bind(m_registry, name, &wl_shm_interface, 1));
		else if (std::strcmp(interface, xdg_wm_base_interface.name) == 0)
		{
			m_xdg_wm_base = static_cast<xdg_wm_base*>(wl_registry_bind(m_registry, name, &xdg_wm_base_interface, std::min(version, 2u)));
			xdg_wm_base_add_listener(m_xdg_wm_base, &s_xdg_wm_base_listener, this);
		}
		else if (std::strcmp(interface, wl_seat_interface.name) == 0 && !m_seat)
		{
			m_seat = static_cast<wl_seat*>(wl_registry_bind(m_registry, name, &wl_seat_interface, std::min(version, 5u)));
			wl_seat_add_listener(m_seat, &s_seat_listener, this);
		}
		else if (std::strcmp(interface, wl_output_interface.name) == 0 && !m_output)
		{
			m_output = static_cast<wl_output*>(wl_registry_bind(m_registry, name, &wl_output_interface, std::min(version, 2u)));
			wl_output_add_listener(m_output, &s_output_listener, this);
		}
	}

	void ArmadaWaylandOutput::OnOutputGeometry(int32_t transform)
	{
		m_output_transform = transform;
	}

	void ArmadaWaylandOutput::OnOutputMode(uint32_t flags, int32_t width, int32_t height)
	{
		if ((flags & WL_OUTPUT_MODE_CURRENT) != 0 && width > 0 && height > 0)
		{
			m_output_width = width;
			m_output_height = height;
		}
	}

	void ArmadaWaylandOutput::OnOutputDone()
	{
		if (m_output_width <= 0 || m_output_height <= 0)
			return;
		const bool rotated = (m_output_transform == WL_OUTPUT_TRANSFORM_90 || m_output_transform == WL_OUTPUT_TRANSFORM_270 ||
		                      m_output_transform == WL_OUTPUT_TRANSFORM_FLIPPED_90 || m_output_transform == WL_OUTPUT_TRANSFORM_FLIPPED_270);
		const QSize next = rotated ? QSize(m_output_height, m_output_width) : QSize(m_output_width, m_output_height);
		if (!m_pending_size.isValid() && next != m_size)
		{
			m_size = next;
			if (m_configured && m_on_resize)
				m_on_resize(m_size);
		}
	}

	void ArmadaWaylandOutput::OnSeatCapabilities(uint32_t caps)
	{
		const bool has_touch = (caps & WL_SEAT_CAPABILITY_TOUCH) != 0;
		if (has_touch && !m_touch)
		{
			m_touch = wl_seat_get_touch(m_seat);
			wl_touch_add_listener(m_touch, &s_touch_listener, this);
		}
		else if (!has_touch && m_touch)
		{
			wl_touch_destroy(m_touch);
			m_touch = nullptr;
		}
	}

	void ArmadaWaylandOutput::OnXdgToplevelConfigure(int32_t width, int32_t height)
	{
		if (width > 0 && height > 0)
			m_pending_size = QSize(width, height);
	}

	void ArmadaWaylandOutput::OnXdgSurfaceConfigure(uint32_t serial)
	{
		if (m_xdg_surface)
			xdg_surface_ack_configure(m_xdg_surface, serial);

		const bool size_changed = m_pending_size.isValid() && m_pending_size != m_size;
		if (m_pending_size.isValid())
			m_size = m_pending_size;
		const bool first_configure = !m_configured;
		m_configured = true;

		if ((first_configure || size_changed) && m_on_resize)
			m_on_resize(m_size);
	}

	void ArmadaWaylandOutput::OnXdgToplevelClose()
	{
		m_visible = false;
		DestroySurface();
		if (m_on_close)
			m_on_close();
	}

	void ArmadaWaylandOutput::OnTouchDown(int32_t id, uint32_t time_ms, double x, double y)
	{
		if (m_touch_active)
			return;
		m_touch_active = true;
		m_touch_id = id;
		m_touch_down_ms = time_ms;
		m_touch_down_x = x;
		m_touch_down_y = y;
		m_touch_last_x = x;
		m_touch_last_y = y;
		m_touch_still = true;
	}

	void ArmadaWaylandOutput::OnTouchMotion(int32_t id, double x, double y)
	{
		if (!m_touch_active || id != m_touch_id)
			return;
		m_touch_last_x = x;
		m_touch_last_y = y;
		if (std::hypot(x - m_touch_down_x, y - m_touch_down_y) > TOUCH_SLOP_PX)
			m_touch_still = false;
	}

	void ArmadaWaylandOutput::OnTouchUp(int32_t id, uint32_t time_ms)
	{
		if (!m_touch_active || id != m_touch_id)
			return;
		m_touch_active = false;
		if (m_touch_still && m_on_tap)
		{
			const bool held = (time_ms >= m_touch_down_ms) && (time_ms - m_touch_down_ms >= LONG_PRESS_MS);
			m_on_tap(static_cast<float>(m_touch_last_x), static_cast<float>(m_touch_last_y), held);
		}
	}

	void ArmadaWaylandOutput::OnTouchCancel()
	{
		m_touch_active = false;
		m_touch_still = false;
	}

	void ArmadaWaylandOutput::OnBufferRelease(wl_buffer* buffer)
	{
		for (ShmSlot& slot : m_slots)
		{
			if (slot.buffer == buffer)
				slot.busy = false;
		}
		if (!m_pending_image.isNull() && m_visible && m_configured)
		{
			QImage next = std::move(m_pending_image);
			m_pending_image = QImage();
			if (!CommitImage(next))
				m_pending_image = std::move(next);
		}
	}
} // namespace SecondScreen

#include "moc_ArmadaWaylandOutput.cpp"

#endif // ARMSX2_WAYLAND_SECOND_SCREEN
