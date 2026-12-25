// ARMSX2FFmpeg.h — what the film player and the song decoder both do with FFmpeg
// SPDX-License-Identifier: GPL-3.0+
#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

// 4K, and no more: a damaged file can claim any size, and a phone has no memory for it.
constexpr int64_t MAX_PIXELS = 4096 * 2304;

inline bool FindStreams(AVFormatContext* format)
{
    std::vector<AVDictionary*> options(format->nb_streams);
    for (AVDictionary*& option : options)
        av_dict_set_int(&option, "max_pixels", MAX_PIXELS, 0);
    const bool isFound = avformat_find_stream_info(format, options.empty() ? nullptr : options.data()) >= 0;
    for (AVDictionary*& option : options)
        av_dict_free(&option);
    return isFound;
}

// Any sound as 16-bit stereo at `rate`. A recording may change its channels or its rate partway.
class StereoSound
{
public:
    int rate = 0;

    ~StereoSound()
    {
        swr_free(&m_swr);
        av_channel_layout_uninit(&m_layout);
    }

    // The frames now in `pcm`; 0 when there are none.
    int Convert(const AVFrame* frame, std::vector<int16_t>& pcm)
    {
        if (frame->nb_samples <= 0 || !Prepare(frame))
            return 0;
        const int room = swr_get_out_samples(m_swr, frame->nb_samples);
        if (room <= 0)
            return 0;
        pcm.resize(static_cast<size_t>(room) * 2);
        uint8_t* out[1] = {reinterpret_cast<uint8_t*>(pcm.data())};
        return std::max(swr_convert(m_swr, out, room, const_cast<const uint8_t**>(frame->extended_data), frame->nb_samples), 0);
    }

private:
    bool Prepare(const AVFrame* frame)
    {
        if (m_swr && frame->format == m_format && frame->sample_rate == m_from && av_channel_layout_compare(&frame->ch_layout, &m_layout) == 0)
            return true;
        swr_free(&m_swr);
        const AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
        if (frame->sample_rate <= 0 || frame->ch_layout.nb_channels <= 0 || av_channel_layout_copy(&m_layout, &frame->ch_layout) < 0
            || swr_alloc_set_opts2(&m_swr, &stereo, AV_SAMPLE_FMT_S16, rate, &m_layout, static_cast<AVSampleFormat>(frame->format),
                   frame->sample_rate, 0, nullptr) < 0
            || swr_init(m_swr) < 0)
        {
            swr_free(&m_swr);
            return false;
        }
        m_format = frame->format;
        m_from = frame->sample_rate;
        return true;
    }

    SwrContext* m_swr = nullptr;
    AVChannelLayout m_layout = {};
    int m_format = -1;
    int m_from = 0;
};
