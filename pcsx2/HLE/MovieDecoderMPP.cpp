// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Rockchip SoCs on the vendor's Linux kernels, through Rockchip's Media Process Platform (librockchip_mpp,
// https://github.com/rockchip-linux/mpp). The library is opened when a movie starts, there is no dependency on it.

#include "HLE/MovieDecoder.h"

#if defined(__linux__) && !defined(__ANDROID__)

#include "common/Console.h"
#include "common/DynamicLibrary.h"
#include "common/Error.h"

#include <cerrno>
#include <iterator>
#include <unistd.h>
#include <utility>

namespace
{
	// The part of MPP's interface that is used here, from rk_mpi.h, rk_mpi_cmd.h, mpp_buffer.h and mpp_frame.h.
	using MppCtx = void*;
	using MppPacket = void*;
	using MppFrame = void*;
	using MppBuffer = void*;
	using MppBufferGroup = void*;

	struct MppApi
	{
		u32 size, version;
		void* decode;
		int (*decode_put_packet)(MppCtx, MppPacket);
		int (*decode_get_frame)(MppCtx, MppFrame*);
		void* unused[9];
		int (*reset)(MppCtx);
		int (*control)(MppCtx, int command, void* parameter);
	};
	static_assert(offsetof(MppApi, reset) == 0x68);

	constexpr int MPP_OK = 0;
	constexpr int MPP_ERR_BUFFER_FULL = -1012;
	constexpr int MPP_CTX_DEC = 0;
	constexpr int MPP_VIDEO_CodingMPEG2 = 2;
	constexpr int MPP_SET_OUTPUT_TIMEOUT = 0x200007;
	constexpr int MPP_DEC_SET_EXT_BUF_GROUP = 0x310002;
	constexpr int MPP_DEC_SET_INFO_CHANGE_READY = 0x310003;
	constexpr int MPP_DEC_SET_PARSER_SPLIT_MODE = 0x310005;
	constexpr int MPP_DEC_SET_ENABLE_DEINTERLACE = 0x31000d;
	constexpr int MPP_BUFFER_INTERNAL = 0;
	constexpr int MPP_BUFFER_TYPE_ION = 1;
	constexpr int MPP_BUFFER_TYPE_DRM = 3;
	constexpr int MPP_BUFFER_FLAGS_CACHABLE = 0x20000;
	constexpr int MPP_SET_INPUT_TIMEOUT = 0x200006;

	// MPP's own limits for MPEG-2
	constexpr int MAX_WIDTH = 1920;
	constexpr int MAX_HEIGHT = 1088;

#define MPP_FUNCTIONS(X) \
	X(create, int, (MppCtx*, MppApi**)) \
	X(init, int, (MppCtx, int type, int coding)) \
	X(destroy, int, (MppCtx)) \
	X(check_soc_cap, u32, (int type, int coding)) \
	X(check_support_format, int, (int type, int coding)) \
	X(packet_init, int, (MppPacket*, void* data, size_t size)) \
	X(packet_deinit, int, (MppPacket*)) \
	X(packet_set_dts, void, (MppPacket, s64)) \
	X(packet_set_eos, int, (MppPacket)) \
	X(frame_deinit, int, (MppFrame*)) \
	X(frame_get_width, u32, (MppFrame)) \
	X(frame_get_errinfo, u32, (MppFrame)) \
	X(frame_get_discard, u32, (MppFrame)) \
	X(frame_get_height, u32, (MppFrame)) \
	X(frame_get_hor_stride, u32, (MppFrame)) \
	X(frame_get_ver_stride, u32, (MppFrame)) \
	X(frame_get_info_change, u32, (MppFrame)) \
	X(frame_get_dts, s64, (MppFrame)) \
	X(frame_get_fmt, u32, (MppFrame)) \
	X(frame_get_buffer, MppBuffer, (MppFrame)) \
	X(buffer_get_ptr_with_caller, void*, (MppBuffer, const char*)) \
	X(buffer_sync_end_f, int, (MppBuffer, int read_only, const char*)) \
	X(buffer_get_size_with_caller, size_t, (MppBuffer, const char*)) \
	X(buffer_sync_begin_f, int, (MppBuffer, int read_only, const char*)) \
	X(buffer_group_get, int, (MppBufferGroup*, int type, int mode, const char*, const char*)) \
	X(buffer_group_put, int, (MppBufferGroup))

	struct Library
	{
		DynamicLibrary library;
		bool tried = false;
#define X(name, result, arguments) result(*name) arguments = nullptr;
		MPP_FUNCTIONS(X)
#undef X

		bool Load()
		{
			if (std::exchange(tried, true))
				return library.IsOpen();

			Error error;
			if (!library.Open("librockchip_mpp.so.1", &error) && !library.Open("librockchip_mpp.so", nullptr))
			{
				Console.WriteLn("MovieHLE: %s", error.GetDescription().c_str());
				return false;
			}
#define X(name, result, arguments) \
	if (!library.GetSymbol("mpp_" #name, &name)) \
	{ \
		Console.Error("MovieHLE: librockchip_mpp has no mpp_" #name); \
		library.Close(); \
		return false; \
	}
			MPP_FUNCTIONS(X)
#undef X
			return true;
		}
	};
	Library mpp;

	// MPP only finds out when it decodes, and says little then.
	bool HasDevice()
	{
		static constexpr const char* nodes[] = {"/dev/mpp_service", "/dev/vpu_service", "/dev/vpu-service"};
		const char* denied = nullptr;
		for (const char* node : nodes)
		{
			if (access(node, R_OK | W_OK) == 0)
				return true;
			if (errno == EACCES)
				denied = node;
		}
		if (denied)
			Console.Warning("MovieHLE: this user may not use the video decoder (%s)", denied);
		return false;
	}

	class MovieDecoderMPP final : public MovieDecoder
	{
	public:
		~MovieDecoderMPP() override
		{
			if (m_ctx)
			{
				if (m_initialized)
					m_api->reset(m_ctx);
				mpp.destroy(m_ctx);
			}
			if (m_group)
				mpp.buffer_group_put(m_group);
		}

		bool Init(int width, int height)
		{
			m_width = width;
			m_height = height;
			if (mpp.create(&m_ctx, &m_api) != MPP_OK)
			{
				m_ctx = nullptr;
				return false;
			}
			u32 off = 0;
			if (!m_api || m_api->size < sizeof(MppApi) || !m_api->control || !m_api->reset ||
				!m_api->decode_put_packet || !m_api->decode_get_frame ||
				m_api->control(m_ctx, MPP_DEC_SET_PARSER_SPLIT_MODE, &off) != MPP_OK ||
				m_api->control(m_ctx, MPP_DEC_SET_ENABLE_DEINTERLACE, &off) != MPP_OK ||
				mpp.init(m_ctx, MPP_CTX_DEC, MPP_VIDEO_CodingMPEG2) != MPP_OK)
				return false;
			m_initialized = true;
			s64 timeout = 0;
			return m_api->control(m_ctx, MPP_SET_INPUT_TIMEOUT, &timeout) == MPP_OK &&
			       m_api->control(m_ctx, MPP_SET_OUTPUT_TIMEOUT, &timeout) == MPP_OK;
		}

		Result Send(const u8* data, size_t size, s64 id) override
		{
			if (m_unsupported)
				return Result::Unsupported;

			MppPacket packet = nullptr;
			if (mpp.packet_init(&packet, const_cast<u8*>(data), size) != MPP_OK)
				return Result::Error;
			// MPP replaces the pts of MPEG-2 pictures by its own estimate, but passes the dts on.
			mpp.packet_set_dts(packet, id);
			const int result = m_api->decode_put_packet(m_ctx, packet);
			mpp.packet_deinit(&packet);
			return result == MPP_OK ? Result::Ok : result == MPP_ERR_BUFFER_FULL ? Result::Again :
			                                                                       Result::Error;
		}

		bool SendEnd() override
		{
			MppPacket packet = nullptr;
			if (mpp.packet_init(&packet, nullptr, 0) != MPP_OK)
				return false;
			const bool sent = mpp.packet_set_eos(packet) == MPP_OK && m_api->decode_put_packet(m_ctx, packet) == MPP_OK;
			mpp.packet_deinit(&packet);
			return sent;
		}

		Result Get(Picture* picture) override
		{
			MppFrame frame = nullptr;
			if (m_api->decode_get_frame(m_ctx, &frame) != MPP_OK)
				return Result::Error;
			if (!frame)
				return Result::Again;
			if (mpp.frame_get_info_change(frame))
			{
				FormatChanged(frame);
				mpp.frame_deinit(&frame);
				return m_unsupported ? Result::Unsupported : Result::Again;
			}

			const MppBuffer buffer = mpp.frame_get_buffer(frame);
			const u32 stride = mpp.frame_get_hor_stride(frame);
			const u32 rows = mpp.frame_get_ver_stride(frame);
			if (!buffer || mpp.frame_get_discard(frame) || mpp.frame_get_errinfo(frame) ||
				mpp.frame_get_width(frame) != m_width || mpp.frame_get_height(frame) != m_height ||
				!ValidLayout(m_width, m_height, mpp.frame_get_fmt(frame), stride, rows,
					mpp.buffer_get_size_with_caller(buffer, __func__)))
			{
				mpp.frame_deinit(&frame);
				return Result::Unsupported;
			}
			const u8* data = static_cast<const u8*>(mpp.buffer_get_ptr_with_caller(buffer, __func__));
			if (!data || mpp.buffer_sync_begin_f(buffer, 1, __func__) != MPP_OK)
			{
				mpp.frame_deinit(&frame);
				return Result::Error;
			}
			*picture = {data, data + static_cast<size_t>(stride) * rows, static_cast<int>(stride),
				static_cast<int>(m_height), mpp.frame_get_dts(frame), frame};
			return Result::Ok;
		}

		bool Release(Picture* picture) override
		{
			const int result = mpp.buffer_sync_end_f(mpp.frame_get_buffer(picture->handle), 1, __func__);
			mpp.frame_deinit(&picture->handle);
			picture->handle = nullptr;
			return result == MPP_OK;
		}

	private:
		// MPP waits for this answer before it decodes the first picture.
		void FormatChanged(MppFrame frame)
		{
			const u32 format = mpp.frame_get_fmt(frame);
			if (format != 0 || mpp.frame_get_width(frame) != m_width || mpp.frame_get_height(frame) != m_height)
			{
				Console.Warning("MovieHLE: MPP gives pictures in format 0x%x", format);
				m_unsupported = true;
			}

			// Cached memory if there is any: the pictures are read by the CPU.
			if (!m_group)
			{
				for (const int type : {MPP_BUFFER_TYPE_DRM | MPP_BUFFER_FLAGS_CACHABLE, MPP_BUFFER_TYPE_DRM, MPP_BUFFER_TYPE_ION})
				{
					if (mpp.buffer_group_get(&m_group, type, MPP_BUFFER_INTERNAL, "MovieHLE", __func__) == MPP_OK)
						break;
					m_group = nullptr;
				}
				if (m_group && m_api->control(m_ctx, MPP_DEC_SET_EXT_BUF_GROUP, m_group) != MPP_OK)
					m_unsupported = true;
			}
			if (m_api->control(m_ctx, MPP_DEC_SET_INFO_CHANGE_READY, nullptr) != MPP_OK)
				m_unsupported = true;
		}

		MppCtx m_ctx = nullptr;
		MppApi* m_api = nullptr;
		MppBufferGroup m_group = nullptr;
		u32 m_width = 0, m_height = 0;
		bool m_initialized = false;
		bool m_unsupported = false;
	};
} // namespace

bool MovieDecoder::Available()
{
	// check_support_format tests the library build. The SoC must also have an MPEG-2 block.
	static const bool supported = HasDevice() && mpp.Load() &&
	                              mpp.check_support_format(MPP_CTX_DEC, MPP_VIDEO_CodingMPEG2) == MPP_OK &&
	                              mpp.check_soc_cap(MPP_CTX_DEC, MPP_VIDEO_CodingMPEG2);
	return supported || HasV4L2();
}

std::unique_ptr<MovieDecoder> MovieDecoder::Open(int width, int height)
{
	if (width <= 0 || height <= 0 || width > MAX_WIDTH || height > MAX_HEIGHT || !Available())
		return nullptr;

	if (HasV4L2())
		return OpenV4L2(width, height);

	std::unique_ptr<MovieDecoderMPP> decoder = std::make_unique<MovieDecoderMPP>();
	if (!decoder->Init(width, height))
	{
		Console.Error("MovieHLE: MPP could not be started");
		return nullptr;
	}
	return decoder;
}

#else

bool MovieDecoder::Available()
{
	return false;
}

std::unique_ptr<MovieDecoder> MovieDecoder::Open(int, int)
{
	return nullptr;
}

#endif
