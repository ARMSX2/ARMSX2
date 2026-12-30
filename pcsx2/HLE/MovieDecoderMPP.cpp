// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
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
	constexpr u32 MPP_FRAME_FMT_LAYOUT = 0xffffff; // the format and its compression; 0 is plain NV12

	// MPP's own limits for MPEG-2
	constexpr int MAX_WIDTH = 1920;
	constexpr int MAX_HEIGHT = 1088;

#define MPP_FUNCTIONS(X) \
	X(create, int, (MppCtx*, MppApi**)) \
	X(init, int, (MppCtx, int type, int coding)) \
	X(destroy, int, (MppCtx)) \
	X(check_support_format, int, (int type, int coding)) \
	X(packet_init, int, (MppPacket*, void* data, size_t size)) \
	X(packet_deinit, int, (MppPacket*)) \
	X(packet_set_dts, void, (MppPacket, s64)) \
	X(packet_set_eos, int, (MppPacket)) \
	X(frame_deinit, int, (MppFrame*)) \
	X(frame_get_height, u32, (MppFrame)) \
	X(frame_get_hor_stride, u32, (MppFrame)) \
	X(frame_get_ver_stride, u32, (MppFrame)) \
	X(frame_get_info_change, u32, (MppFrame)) \
	X(frame_get_dts, s64, (MppFrame)) \
	X(frame_get_fmt, u32, (MppFrame)) \
	X(frame_get_buffer, MppBuffer, (MppFrame)) \
	X(buffer_get_ptr_with_caller, void*, (MppBuffer, const char*)) \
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
				m_api->reset(m_ctx);
				mpp.destroy(m_ctx);
			}
			if (m_group)
				mpp.buffer_group_put(m_group);
		}

		bool Init()
		{
			if (mpp.create(&m_ctx, &m_api) != MPP_OK)
			{
				m_ctx = nullptr;
				return false;
			}
			u32 off = 0;
			m_api->control(m_ctx, MPP_DEC_SET_PARSER_SPLIT_MODE, &off); // Send() gets whole pictures
			m_api->control(m_ctx, MPP_DEC_SET_ENABLE_DEINTERLACE, &off);
			if (mpp.init(m_ctx, MPP_CTX_DEC, MPP_VIDEO_CodingMPEG2) != MPP_OK)
				return false;
			s64 timeout = 0; // decode_get_frame does not wait
			m_api->control(m_ctx, MPP_SET_OUTPUT_TIMEOUT, &timeout);
			return true;
		}

		const char* GetName() const override { return "Rockchip MPP"; }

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
			return result == MPP_OK ? Result::Ok : result == MPP_ERR_BUFFER_FULL ? Result::Again : Result::Error;
		}

		void SendEnd() override
		{
			MppPacket packet = nullptr;
			if (mpp.packet_init(&packet, nullptr, 0) != MPP_OK)
				return;
			mpp.packet_set_eos(packet);
			m_api->decode_put_packet(m_ctx, packet);
			mpp.packet_deinit(&packet);
		}

		bool Get(Picture* picture) override
		{
			MppFrame frame = nullptr;
			while (m_api->decode_get_frame(m_ctx, &frame) == MPP_OK && frame)
			{
				if (mpp.frame_get_info_change(frame))
				{
					FormatChanged(frame);
					mpp.frame_deinit(&frame);
					frame = nullptr;
					continue;
				}

				const MppBuffer buffer = mpp.frame_get_buffer(frame);
				const u8* const data = (buffer && !m_unsupported) ? static_cast<const u8*>(mpp.buffer_get_ptr_with_caller(buffer, __func__)) : nullptr;
				if (!data) // the end's frame has none
				{
					mpp.frame_deinit(&frame);
					frame = nullptr;
					continue;
				}

				mpp.buffer_sync_begin_f(buffer, 1, __func__);
				const u32 stride = mpp.frame_get_hor_stride(frame);
				*picture = {data, data + static_cast<size_t>(stride) * mpp.frame_get_ver_stride(frame), static_cast<int>(stride),
					static_cast<int>(mpp.frame_get_height(frame)), mpp.frame_get_dts(frame), frame};
				return true;
			}
			return false;
		}

		void Release(Picture* picture) override
		{
			mpp.frame_deinit(&picture->handle);
			picture->handle = nullptr;
		}

		void Flush() override { m_api->reset(m_ctx); }

	private:
		// MPP waits for this answer before it decodes the first picture.
		void FormatChanged(MppFrame frame)
		{
			const u32 format = mpp.frame_get_fmt(frame) & MPP_FRAME_FMT_LAYOUT;
			if (format != 0)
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
				if (m_group)
					m_api->control(m_ctx, MPP_DEC_SET_EXT_BUF_GROUP, m_group);
			}
			m_api->control(m_ctx, MPP_DEC_SET_INFO_CHANGE_READY, nullptr);
		}

		MppCtx m_ctx = nullptr;
		MppApi* m_api = nullptr;
		MppBufferGroup m_group = nullptr;
		bool m_unsupported = false;
	};
} // namespace

std::unique_ptr<MovieDecoder> MovieDecoder::Open(int width, int height)
{
	if (width > MAX_WIDTH || height > MAX_HEIGHT || !HasDevice() || !mpp.Load() ||
		mpp.check_support_format(MPP_CTX_DEC, MPP_VIDEO_CodingMPEG2) != MPP_OK)
	{
		return nullptr;
	}

	std::unique_ptr<MovieDecoderMPP> decoder = std::make_unique<MovieDecoderMPP>();
	if (!decoder->Init())
	{
		Console.Error("MovieHLE: MPP could not be started");
		return nullptr;
	}
	return decoder;
}

#else

std::unique_ptr<MovieDecoder> MovieDecoder::Open(int, int)
{
	return nullptr;
}

#endif
