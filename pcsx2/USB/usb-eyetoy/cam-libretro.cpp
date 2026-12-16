// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The libretro build's VideoDevice: frames from the frontend's camera
// interface instead of DirectShow / V4L2 / AVFoundation. See cam-libretro.h.

#include "common/Console.h"

#include "cam-jpeg.h"
#include "cam-libretro.h"
#include "jo_mpeg.h"
#include "videodev.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

namespace usb_eyetoy
{
	namespace libretro_camera
	{
		// The latest frame the frontend handed over, and a count that moves with
		// every new one so a device takes each frame once.
		static std::mutex s_lock;
		static std::vector<uint32_t> s_frame;
		static unsigned s_width = 0;
		static unsigned s_height = 0;
		static uint64_t s_sequence = 0;

		static std::atomic<int> s_open{0};
		static std::atomic<uint64_t> s_pushed{0};
		static std::atomic<uint64_t> s_taken{0};

		void PushFrame(const uint32_t* buffer, unsigned width, unsigned height, size_t pitch)
		{
			if (!buffer || width == 0 || height == 0 || pitch < width * sizeof(uint32_t))
				return;
			std::lock_guard lock(s_lock);
			s_frame.resize(static_cast<size_t>(width) * height);
			const uint8_t* src = reinterpret_cast<const uint8_t*>(buffer);
			for (unsigned y = 0; y < height; y++)
				std::memcpy(&s_frame[static_cast<size_t>(y) * width], src + y * pitch, width * sizeof(uint32_t));
			s_width = width;
			s_height = height;
			s_sequence++;
			s_pushed.fetch_add(1, std::memory_order_relaxed);
		}

		bool Wanted()
		{
			return s_open.load(std::memory_order_acquire) > 0;
		}

		uint64_t FramesPushed()
		{
			return s_pushed.load(std::memory_order_relaxed);
		}

		uint64_t FramesTaken()
		{
			return s_taken.load(std::memory_order_relaxed);
		}

		void Reset()
		{
			std::lock_guard lock(s_lock);
			std::vector<uint32_t>().swap(s_frame);
			s_width = 0;
			s_height = 0;
			s_sequence++;
		}

		// Copies the latest frame out if it is newer than `seen`.
		static bool TakeFrame(uint64_t* seen, std::vector<uint32_t>* out, unsigned* width, unsigned* height)
		{
			std::lock_guard lock(s_lock);
			if (s_frame.empty() || s_sequence == *seen)
				return false;
			*seen = s_sequence;
			*out = s_frame;
			*width = s_width;
			*height = s_height;
			return true;
		}

		class LibretroVideoDevice final : public VideoDevice
		{
		public:
			~LibretroVideoDevice() override { Close(); }

			int Open(int width, int height, FrameFormat format, int mirror) override
			{
				if (width <= 0 || height <= 0 || width > 640 || height > 480)
				{
					Console.ErrorFmt("(EyeToy) libretro camera: refused a {}x{} picture", width, height);
					return -1;
				}
				m_width = width;
				m_height = height;
				m_format = format;
				m_mirror.store(mirror != 0, std::memory_order_relaxed);
				m_seen = 0;
				// The first picture the game asks for is a black one, as a webcam's
				// backends hand over a test frame before the first real one: a game
				// that sees no frame at all while it starts says there is no camera.
				m_first = true;
				if (!m_opened)
				{
					m_opened = true;
					s_open.fetch_add(1, std::memory_order_acq_rel);
				}
				Console.WarningFmt("(EyeToy) libretro camera open: {}x{}, {}, mirror {}", width, height,
					format == format_mpeg ? "MPEG" : format == format_jpeg ? "JPEG" : "YUV400", mirror ? "on" : "off");
				return 0;
			}

			int Close() override
			{
				if (m_opened)
				{
					m_opened = false;
					s_open.fetch_sub(1, std::memory_order_acq_rel);
					Console.WarningFmt("(EyeToy) libretro camera closed: {} frames taken of {} pushed",
						FramesTaken(), FramesPushed());
				}
				return 0;
			}

			// One compressed picture into `buf`, or 0 when there is no new one (the
			// device NAKs and the game asks again).
			int GetImage(uint8_t* buf, size_t len) override
			{
				if (!m_opened)
					return 0;
				unsigned src_w = 0, src_h = 0;
				if (!TakeFrame(&m_seen, &m_source, &src_w, &src_h))
				{
					if (!m_first)
						return 0;
					m_source.assign(static_cast<size_t>(m_width) * m_height, 0u);
					src_w = static_cast<unsigned>(m_width);
					src_h = static_cast<unsigned>(m_height);
				}
				m_first = false;
				Scale(src_w, src_h);
				const size_t size = Compress();
				if (size == 0)
					return 0;
				const size_t out = std::min(size, len);
				std::memcpy(buf, m_compressed.data(), out);
				s_taken.fetch_add(1, std::memory_order_relaxed);
				return static_cast<int>(out);
			}

			void SetMirroring(bool state) override
			{
				m_mirror.store(state, std::memory_order_relaxed);
			}

			int Reset() override
			{
				return 0;
			}

		private:
			// m_source (src_w x src_h, XRGB8888) to m_rgb (the game's size, RGB24),
			// nearest sample, flipped left to right when the game set the sensor's
			// mirror bit. The frontend's picture is the camera's own view, as a
			// webcam's is; the OV7648 mirrors it on the sensor, whatever the
			// compression after it, so the flip is done here for every format.
			void Scale(unsigned src_w, unsigned src_h)
			{
				const bool mirror = m_mirror.load(std::memory_order_relaxed);
				m_rgb.resize(static_cast<size_t>(m_width) * m_height * 3);
				for (int y = 0; y < m_height; y++)
				{
					const unsigned sy = static_cast<unsigned>((static_cast<uint64_t>(y) * src_h) / m_height);
					const uint32_t* row = &m_source[static_cast<size_t>(sy) * src_w];
					uint8_t* dst = &m_rgb[static_cast<size_t>(y) * m_width * 3];
					for (int x = 0; x < m_width; x++)
					{
						const int dx = mirror ? (m_width - 1 - x) : x;
						const unsigned sx = static_cast<unsigned>((static_cast<uint64_t>(x) * src_w) / m_width);
						const uint32_t p = row[sx];
						dst[dx * 3 + 0] = static_cast<uint8_t>(p >> 16);
						dst[dx * 3 + 1] = static_cast<uint8_t>(p >> 8);
						dst[dx * 3 + 2] = static_cast<uint8_t>(p);
					}
				}
			}

			size_t Compress()
			{
				const size_t bound = static_cast<size_t>(m_width) * m_height * 3;
				if (m_format == format_mpeg)
				{
					m_compressed.resize(bound);
					const unsigned long n = jo_write_mpeg(m_compressed.data(), m_rgb.data(), m_width, m_height, JO_RGB24, JO_NONE, JO_NONE);
					m_compressed.resize(n);
				}
				else if (m_format == format_jpeg)
				{
					// CompressCamJPEG writes into the room the vector already has.
					m_compressed.resize(bound);
					if (!CompressCamJPEG(&m_compressed, m_rgb.data(), m_width, m_height, 80))
						m_compressed.clear();
				}
				else
				{
					// The Capture Eye's (OV511+) grey picture: 80x64, one sample in four
					// each way, in 8x8 blocks of a 10x8 grid, never 0 (the device's
					// backends write 1 for black and past the bottom edge).
					m_compressed.resize(80 * 64);
					size_t at = 0;
					for (int my = 0; my < 8; my++)
						for (int mx = 0; mx < 10; mx++)
							for (int y = 0; y < 8; y++)
								for (int x = 0; x < 8; x++)
								{
									const int sx = 4 * (8 * mx + x);
									const int sy = 4 * (8 * my + y);
									if (sy >= m_height || sx >= m_width)
									{
										m_compressed[at++] = 0x01;
										continue;
									}
									const uint8_t* p = &m_rgb[(static_cast<size_t>(sy) * m_width + sx) * 3];
									const float luma = 0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2];
									m_compressed[at++] = static_cast<uint8_t>(std::clamp(luma, 1.0f, 255.0f));
								}
				}
				return m_compressed.size();
			}

			int m_width = 0;
			int m_height = 0;
			FrameFormat m_format = format_mpeg;
			std::atomic<bool> m_mirror{false};
			bool m_opened = false;
			bool m_first = false;
			uint64_t m_seen = 0;
			std::vector<uint32_t> m_source;
			std::vector<uint8_t> m_rgb;
			std::vector<uint8_t> m_compressed;
		};
	} // namespace libretro_camera

	std::unique_ptr<VideoDevice> VideoDevice::CreateInstance()
	{
		return std::make_unique<libretro_camera::LibretroVideoDevice>();
	}

	// The frontend's camera is the only one: nothing for a player to choose.
	std::vector<std::pair<std::string, std::string>> VideoDevice::GetDeviceList()
	{
		return {{"libretro", "Frontend camera"}};
	}
} // namespace usb_eyetoy
