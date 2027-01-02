// SPDX-FileCopyrightText: 2027 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "HLE/MovieDecoder.h"

#if defined(__linux__) && !defined(__ANDROID__)

#include <linux/media.h>
#include <linux/videodev2.h>

#ifdef V4L2_CID_STATELESS_MPEG2_SEQUENCE
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <string>

namespace
{
	constexpr auto OUTPUT = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
	constexpr auto CAPTURE = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;

	struct Device
	{
		std::string video, media;
	};

	// A mainline Rockchip kernel exposes the Hantro decoder and its request
	// controller together in sysfs. Never probe unrelated camera nodes.
	Device FindDevice()
	{
		namespace fs = std::filesystem;
		std::error_code ec;
		for (fs::directory_iterator it("/sys/class/video4linux", ec); !ec && it != fs::directory_iterator(); it.increment(ec))
		{
			const fs::path device = it->path() / "device";
			std::error_code err;
			if (fs::read_symlink(device / "driver", err).filename() != "hantro-vpu")
				continue;
			const std::string video = "/dev/" + it->path().filename().string();
			const int fd = open(video.c_str(), O_RDWR | O_CLOEXEC | O_NONBLOCK);
			if (fd < 0)
				continue;
			v4l2_fmtdesc fmt{};
			fmt.type = OUTPUT;
			bool found = false;
			for (; ioctl(fd, VIDIOC_ENUM_FMT, &fmt) == 0; fmt.index++)
				found |= fmt.pixelformat == V4L2_PIX_FMT_MPEG2_SLICE;
			close(fd);
			if (!found)
				continue;
			for (fs::directory_iterator child(device, err); !err && child != fs::directory_iterator(); child.increment(err))
			{
				const std::string name = child->path().filename().string();
				if (name.starts_with("media") && access(("/dev/" + name).c_str(), R_OK | W_OK) == 0)
					return {video, "/dev/" + name};
			}
		}
		return {};
	}

	const Device& DecoderDevice()
	{
		static const Device device = FindDevice();
		return device;
	}

	struct Buffer
	{
		void* data = MAP_FAILED;
		size_t length = 0;
		~Buffer()
		{
			if (data != MAP_FAILED)
				munmap(data, length);
		}
	};

	struct QueueEntry
	{
		v4l2_plane plane{};
		v4l2_buffer buffer{};

		QueueEntry(v4l2_buf_type type, u32 index = 0)
		{
			buffer.type = type;
			buffer.index = index;
			buffer.memory = V4L2_MEMORY_MMAP;
			buffer.length = 1;
			buffer.m.planes = &plane;
		}
	};

	// The default intra matrix in MPEG-2 bitstream order.
	constexpr u8 default_intra[64] = {
		8, 16, 16, 19, 16, 19, 22, 22, 22, 22, 22, 22, 26, 24, 26, 27,
		27, 27, 26, 26, 26, 26, 27, 27, 27, 29, 29, 29, 34, 34, 34, 29,
		29, 29, 27, 27, 29, 29, 32, 32, 34, 34, 37, 38, 37, 35, 35, 34,
		35, 38, 38, 40, 40, 40, 48, 48, 46, 46, 56, 56, 58, 69, 69, 83};

	struct Headers
	{
		v4l2_ctrl_mpeg2_sequence sequence{};
		v4l2_ctrl_mpeg2_picture picture{};
		v4l2_ctrl_mpeg2_quantisation quant{};

		bool Matrices(std::span<const u8> bytes, size_t bit)
		{
			for (u8* matrix : {quant.intra_quantiser_matrix, quant.non_intra_quantiser_matrix})
			{
				if (bit >= bytes.size() * 8)
					return false;
				const bool present = (bytes[bit / 8] >> (7 - bit % 8)) & 1;
				bit++;
				if (!present)
					continue;
				if (bit + 512 > bytes.size() * 8)
					return false;
				for (int i = 0; i < 64; i++, bit += 8)
				{
					u32 value = bytes[bit / 8] << (bit % 8);
					if (bit % 8)
						value |= bytes[bit / 8 + 1] >> (8 - bit % 8);
					matrix[i] = static_cast<u8>(value);
				}
			}
			std::memcpy(quant.chroma_intra_quantiser_matrix, quant.intra_quantiser_matrix, 64);
			std::memcpy(quant.chroma_non_intra_quantiser_matrix, quant.non_intra_quantiser_matrix, 64);
			return true;
		}

		size_t Parse(std::span<const u8> bytes)
		{
			picture = {};
			for (size_t i = 0; i + 4 <= bytes.size(); i++)
			{
				if (bytes[i] || bytes[i + 1] || bytes[i + 2] != 1)
					continue;
				const u8 code = bytes[i + 3];
				const auto p = bytes.subspan(i + 4);
				if (code > 0 && code <= 0xaf)
					return picture.picture_structure == V4L2_MPEG2_PIC_FRAME ? i : 0;
				if (code == 0xb3 && p.size() >= 8)
				{
					sequence.horizontal_size = (p[0] << 4) | (p[1] >> 4);
					sequence.vertical_size = ((p[1] & 15) << 8) | p[2];
					sequence.vbv_buffer_size = ((p[6] & 31) << 5) | (p[7] >> 3);
					std::memcpy(quant.intra_quantiser_matrix, default_intra, 64);
					std::memset(quant.non_intra_quantiser_matrix, 16, 64);
					if (!Matrices(p, 62))
						return 0;
				}
				else if (code == 0 && p.size() >= 2)
					picture.picture_coding_type = (p[1] >> 3) & 7;
				else if (code == 0xb5 && p.size() >= 5)
				{
					switch (p[0] >> 4)
					{
						case 1:
							sequence.profile_and_level_indication = ((p[0] & 15) << 4) | (p[1] >> 4);
							sequence.flags = (p[1] & 8) ? V4L2_MPEG2_SEQ_FLAG_PROGRESSIVE : 0;
							sequence.chroma_format = (p[1] >> 1) & 3;
							sequence.vbv_buffer_size |= p[4] << 10;
							break;
						case 3:
							if (!Matrices(p, 4))
								return 0;
							break;
						case 8:
							picture.f_code[0][0] = p[0] & 15;
							picture.f_code[0][1] = p[1] >> 4;
							picture.f_code[1][0] = p[1] & 15;
							picture.f_code[1][1] = p[2] >> 4;
							picture.intra_dc_precision = (p[2] >> 2) & 3;
							picture.picture_structure = p[2] & 3;
							for (int j = 0; j < 7; j++)
								picture.flags |= ((p[3] >> (7 - j)) & 1) << j;
							picture.flags |= p[4] & 0x80;
							break;
					}
				}
				i += 3;
			}
			return 0;
		}
	};

	class RequestDecoder final : public MovieDecoder
	{
	public:
		~RequestDecoder() override
		{
			if (m_video >= 0)
			{
				for (auto type : {OUTPUT, CAPTURE})
					ioctl(m_video, VIDIOC_STREAMOFF, &type);
				close(m_video);
			}
			if (m_request >= 0)
				close(m_request);
		}

		bool Init(int width, int height)
		{
			const Device& device = DecoderDevice();
			m_width = width;
			m_height = height;
			m_video = open(device.video.c_str(), O_RDWR | O_CLOEXEC | O_NONBLOCK);
			if (m_video < 0)
				return false;
			const int media = open(device.media.c_str(), O_RDWR | O_CLOEXEC);
			if (media < 0)
				return false;
			const int result = ioctl(media, MEDIA_IOC_REQUEST_ALLOC, &m_request);
			close(media);
			return result == 0 && Setup(OUTPUT, V4L2_PIX_FMT_MPEG2_SLICE, m_input) &&
			       Setup(CAPTURE, V4L2_PIX_FMT_NV12, m_frames);
		}

	private:
		bool Setup(v4l2_buf_type type, u32 format, std::span<Buffer> buffers)
		{
			v4l2_format fmt{};
			fmt.type = type;
			auto& pixels = fmt.fmt.pix_mp;
			pixels.width = m_width;
			pixels.height = m_height;
			pixels.pixelformat = format;
			pixels.field = V4L2_FIELD_NONE;
			pixels.num_planes = 1;
			if (type == OUTPUT)
				pixels.plane_fmt[0].sizeimage = 1024 * 1024;
			if (ioctl(m_video, VIDIOC_S_FMT, &fmt) || pixels.pixelformat != format || pixels.num_planes != 1 ||
				pixels.width != m_width || pixels.height != m_height)
				return false;
			if (type == CAPTURE)
				m_stride = pixels.plane_fmt[0].bytesperline;
			v4l2_requestbuffers req{};
			req.type = type;
			req.memory = V4L2_MEMORY_MMAP;
			req.count = static_cast<u32>(buffers.size());
			if (ioctl(m_video, VIDIOC_REQBUFS, &req) || req.count < buffers.size() ||
				(type == OUTPUT && !(req.capabilities & V4L2_BUF_CAP_SUPPORTS_REQUESTS)))
				return false;
			for (u32 i = 0; i < buffers.size(); i++)
			{
				QueueEntry entry(type, i);
				if (ioctl(m_video, VIDIOC_QUERYBUF, &entry.buffer))
					return false;
				auto& b = buffers[i];
				b.length = entry.plane.length;
				b.data = mmap(nullptr, b.length, PROT_READ | PROT_WRITE, MAP_SHARED, m_video, entry.plane.m.mem_offset);
				if (b.data == MAP_FAILED)
					return false;
			}
			return ioctl(m_video, VIDIOC_STREAMON, &type) == 0;
		}

		bool NeedsLookahead() const override { return false; }
		bool SendEnd() override { return true; }

		Result Send(const u8* data, size_t size, s64 id) override
		{
			const size_t start = m_headers.Parse({data, size});
			auto& picture = m_headers.picture;
			if (!start || size - start > m_input[0].length ||
				m_headers.sequence.horizontal_size != m_width || m_headers.sequence.vertical_size != m_height)
				return Result::Unsupported;
			const bool b = picture.picture_coding_type == V4L2_MPEG2_PIC_CODING_TYPE_B;
			if (b)
				picture.backward_ref_ts = m_timestamps[m_newer];
			if (picture.picture_coding_type != V4L2_MPEG2_PIC_CODING_TYPE_I)
				picture.forward_ref_ts = m_timestamps[b ? m_older : m_newer];

			v4l2_ext_control ctrl[3]{};
			ctrl[0].id = V4L2_CID_STATELESS_MPEG2_SEQUENCE;
			ctrl[0].size = sizeof(m_headers.sequence);
			ctrl[0].ptr = &m_headers.sequence;
			ctrl[1].id = V4L2_CID_STATELESS_MPEG2_PICTURE;
			ctrl[1].size = sizeof(picture);
			ctrl[1].ptr = &picture;
			ctrl[2].id = V4L2_CID_STATELESS_MPEG2_QUANTISATION;
			ctrl[2].size = sizeof(m_headers.quant);
			ctrl[2].ptr = &m_headers.quant;
			v4l2_ext_controls controls{};
			controls.which = V4L2_CTRL_WHICH_REQUEST_VAL;
			controls.request_fd = m_request;
			controls.controls = ctrl;
			controls.count = 3;
			if (ioctl(m_video, VIDIOC_S_EXT_CTRLS, &controls))
				return Result::Error;

			// Two capture slots remain owned by the prediction references. Only
			// the third can be queued as the destination of the next operation.
			m_current = 3 - m_newer - m_older;
			m_id = id;
			QueueEntry dst(CAPTURE, m_current), src(OUTPUT);
			std::memcpy(m_input[0].data, data + start, size - start);
			src.plane.bytesused = static_cast<u32>(size - start);
			src.buffer.timestamp.tv_sec = id;
			src.buffer.flags = V4L2_BUF_FLAG_REQUEST_FD;
			src.buffer.request_fd = m_request;
			if (ioctl(m_video, VIDIOC_QBUF, &dst.buffer) || ioctl(m_video, VIDIOC_QBUF, &src.buffer) ||
				ioctl(m_request, MEDIA_REQUEST_IOC_QUEUE))
				return Result::Error;
			return Result::Ok;
		}

		Result Get(Picture* picture) override
		{
			pollfd pfd{m_request, POLLPRI, 0};
			if (poll(&pfd, 1, 15) != 1 || !(pfd.revents & POLLPRI))
				return Result::Error;
			QueueEntry dst(CAPTURE), src(OUTPUT);
			if (ioctl(m_video, VIDIOC_DQBUF, &dst.buffer) || ioctl(m_video, VIDIOC_DQBUF, &src.buffer) ||
				((src.buffer.flags | dst.buffer.flags) & V4L2_BUF_FLAG_ERROR) || dst.buffer.index != m_current ||
				dst.buffer.timestamp.tv_sec != m_id || dst.plane.data_offset ||
				dst.plane.bytesused > m_frames[m_current].length ||
				!ValidLayout(m_width, m_height, 0, m_stride, m_height, dst.plane.bytesused))
				return Result::Error;
			const auto* y = static_cast<const u8*>(m_frames[m_current].data);
			*picture = {y, y + m_stride * m_height, static_cast<int>(m_stride), static_cast<int>(m_height), m_id, nullptr};
			return Result::Ok;
		}

		bool Release(Picture*) override
		{
			if (m_headers.picture.picture_coding_type != V4L2_MPEG2_PIC_CODING_TYPE_B)
			{
				m_timestamps[m_current] = static_cast<u64>(m_id) * 1000000000;
				m_older = m_newer;
				m_newer = m_current;
			}
			return ioctl(m_request, MEDIA_REQUEST_IOC_REINIT) == 0;
		}

		int m_video = -1, m_request = -1;
		u32 m_width = 0, m_height = 0, m_stride = 0;
		u32 m_older = 0, m_newer = 1, m_current = 2;
		s64 m_id = 0;
		u64 m_timestamps[3]{};
		Buffer m_input[1], m_frames[3];
		Headers m_headers;
	};
} // namespace

bool MovieDecoder::HasV4L2()
{
	return !DecoderDevice().video.empty();
}

std::unique_ptr<MovieDecoder> MovieDecoder::OpenV4L2(int width, int height)
{
	auto decoder = std::make_unique<RequestDecoder>();
	if (!decoder->Init(width, height))
		return nullptr;
	return decoder;
}

#else
bool MovieDecoder::HasV4L2()
{
	return false;
}
std::unique_ptr<MovieDecoder> MovieDecoder::OpenV4L2(int, int)
{
	return nullptr;
}
#endif
#endif
