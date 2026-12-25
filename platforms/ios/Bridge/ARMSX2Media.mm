// ARMSX2Media.mm — a song decoded to a WAV, its tags, and a film's picture for the list
// SPDX-License-Identifier: GPL-3.0+
// The Android app's ps2_media_decode.cpp, on iOS.

#import "ARMSX2Media.h"

// PS2 Mode's only.
#ifdef ARMSX2_PS2_MODE
#ifdef ARMSX2_HAS_FFMPEG
#import "ARMSX2FFmpeg.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace
{
// An open file, one stream of it and that stream's decoder, all let go together.
struct Reader
{
    AVFormatContext* format = nullptr;
    AVCodecContext* codec = nullptr;
    AVStream* stream = nullptr;
    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();

    ~Reader()
    {
        avcodec_free_context(&codec);
        av_frame_free(&frame);
        av_packet_free(&packet);
        avformat_close_input(&format);
    }

    bool Open(NSString* path)
    {
        return packet && frame && avformat_open_input(&format, path.fileSystemRepresentation, nullptr, nullptr) >= 0;
    }

    bool OpenStream(AVMediaType type)
    {
        if (!FindStreams(format))
            return false;
        const int index = av_find_best_stream(format, type, -1, -1, nullptr, 0);
        if (index < 0)
            return false;
        stream = format->streams[index];
        const AVCodec* decoder = avcodec_find_decoder(stream->codecpar->codec_id);
        codec = decoder ? avcodec_alloc_context3(decoder) : nullptr;
        if (!codec || avcodec_parameters_to_context(codec, stream->codecpar) < 0)
            return false;
        codec->max_pixels = MAX_PIXELS;
        return avcodec_open2(codec, decoder, nullptr) >= 0;
    }
};

// Written as it decodes, so a long song never sits in memory; the sizes go into the header at the end.
bool DecodeSong(Reader& reader, FILE* file)
{
    const uint32_t rate = static_cast<uint32_t>(std::max(reader.codec->sample_rate, 0));
    if (rate == 0)
        return false;
    StereoSound sound;
    sound.rate = static_cast<int>(rate);

    struct __attribute__((packed)) Header
    {
        char riff[4] = {'R', 'I', 'F', 'F'};
        uint32_t size = 0;
        char wave[8] = {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '};
        uint32_t formatSize = 16;
        uint16_t pcm = 1, channels = 2;
        uint32_t rate = 0, bytesPerSecond = 0;
        uint16_t frameSize = 4, bits = 16;
        char data[4] = {'d', 'a', 't', 'a'};
        uint32_t dataSize = 0;
    } header;
    static_assert(sizeof(Header) == 44);
    header.rate = rate;
    header.bytesPerSecond = rate * 4;

    bool isWritten = std::fwrite(&header, sizeof(header), 1, file) == 1;
    uint64_t bytes = 0;
    std::vector<int16_t> pcm;
    const auto drain = [&] {
        while (avcodec_receive_frame(reader.codec, reader.frame) == 0)
        {
            const size_t count = static_cast<size_t>(sound.Convert(reader.frame, pcm)) * 4;
            // A WAV holds under 4 GB: over six hours of CD sound, far past any song.
            if (count > 0 && isWritten && bytes + count < UINT32_MAX - 64)
            {
                isWritten = std::fwrite(pcm.data(), 1, count, file) == count;
                bytes += count;
            }
            av_frame_unref(reader.frame);
        }
    };
    while (isWritten && av_read_frame(reader.format, reader.packet) >= 0)
    {
        if (reader.packet->stream_index == reader.stream->index)
        {
            if (avcodec_send_packet(reader.codec, reader.packet) == AVERROR(EAGAIN))
            {
                drain();
                avcodec_send_packet(reader.codec, reader.packet);
            }
            drain();
        }
        av_packet_unref(reader.packet);
    }
    avcodec_send_packet(reader.codec, nullptr);
    drain();

    header.dataSize = static_cast<uint32_t>(bytes);
    header.size = static_cast<uint32_t>(bytes + 36);
    return isWritten && bytes > 0 && std::fseek(file, 0, SEEK_SET) == 0 && std::fwrite(&header, sizeof(header), 1, file) == 1;
}

NSString* Tag(const AVDictionary* tags, const char* key)
{
    const AVDictionaryEntry* entry = av_dict_get(tags, key, nullptr, 0);
    return (entry ? [NSString stringWithUTF8String:entry->value] : nil) ?: @"";
}
} // namespace
#endif

@implementation ARMSX2Media

+ (BOOL)isAvailable
{
#ifdef ARMSX2_HAS_FFMPEG
    return YES;
#else
    return NO;
#endif
}

+ (BOOL)decodeSong:(NSString *)path to:(NSString *)output
{
#ifdef ARMSX2_HAS_FFMPEG
    Reader reader;
    if (!reader.Open(path) || !reader.OpenStream(AVMEDIA_TYPE_AUDIO))
        return NO;
    FILE* file = std::fopen(output.fileSystemRepresentation, "wb");
    if (!file)
        return NO;
    const bool isDecoded = DecodeSong(reader, file);
    if (std::fclose(file) == 0 && isDecoded)
        return YES;
    std::remove(output.fileSystemRepresentation);
#endif
    return NO;
}

+ (nullable NSArray<NSString *> *)tagsOf:(NSString *)path
{
#ifdef ARMSX2_HAS_FFMPEG
    Reader reader;
    if (!reader.Open(path))
        return nil;
    NSString* title = Tag(reader.format->metadata, "title");
    NSString* track = Tag(reader.format->metadata, "track");
    // Some containers keep their tags on the sound stream rather than the file.
    for (unsigned i = 0; i < reader.format->nb_streams; ++i)
    {
        const AVStream* stream = reader.format->streams[i];
        if (stream->codecpar->codec_type != AVMEDIA_TYPE_AUDIO)
            continue;
        if (title.length == 0)
            title = Tag(stream->metadata, "title");
        if (track.length == 0)
            track = Tag(stream->metadata, "track");
    }
    return @[title, track];
#else
    return nil;
#endif
}

+ (NSInteger)soundsIn:(NSString *)path
{
    NSInteger count = 0;
#ifdef ARMSX2_HAS_FFMPEG
    Reader reader;
    if (!reader.Open(path) || !FindStreams(reader.format))
        return 0;
    for (unsigned i = 0; i < reader.format->nb_streams; ++i)
        count += reader.format->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO;
#endif
    return count;
}

+ (nullable UIImage *)pictureFrom:(NSString *)path width:(NSInteger)width
{
#ifdef ARMSX2_HAS_FFMPEG
    Reader reader;
    if (!reader.Open(path) || !reader.OpenStream(AVMEDIA_TYPE_VIDEO))
        return nil;
    if (reader.format->duration > 0)
    {
        const int64_t at = std::min<int64_t>(reader.format->duration / 10, 60LL * AV_TIME_BASE);
        const int64_t start = reader.format->start_time != AV_NOPTS_VALUE ? reader.format->start_time : 0;
        if (av_seek_frame(reader.format, -1, start + at, AVSEEK_FLAG_BACKWARD) >= 0)
            avcodec_flush_buffers(reader.codec);
    }
    bool isDecoded = false;
    // A few seconds of the film at most: a file whose pictures will not decode gives up.
    for (int packets = 0; !isDecoded && packets < 2000 && av_read_frame(reader.format, reader.packet) >= 0; ++packets)
    {
        if (reader.packet->stream_index == reader.stream->index && avcodec_send_packet(reader.codec, reader.packet) >= 0)
            isDecoded = avcodec_receive_frame(reader.codec, reader.frame) == 0;
        av_packet_unref(reader.packet);
    }
    if (!isDecoded)
    {
        avcodec_send_packet(reader.codec, nullptr);
        isDecoded = avcodec_receive_frame(reader.codec, reader.frame) == 0;
    }
    const AVFrame* frame = reader.frame;
    if (!isDecoded || frame->width <= 0 || frame->height <= 0)
        return nil;
    const AVRational pixel = av_guess_sample_aspect_ratio(reader.format, reader.stream, reader.frame);
    const double shape = (pixel.num > 0 && pixel.den > 0 ? av_q2d(pixel) : 1.0) * frame->width / frame->height;
    const int wide = static_cast<int>(width), high = std::clamp(static_cast<int>(wide / shape), 2, wide * 10);
    SwsContext* sws = sws_getContext(frame->width, frame->height, static_cast<AVPixelFormat>(frame->format), wide, high, AV_PIX_FMT_BGRA,
        SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (!sws)
        return nil;
    NSMutableData* pixels = [NSMutableData dataWithLength:static_cast<NSUInteger>(wide) * high * 4];
    uint8_t* out[4] = {static_cast<uint8_t*>(pixels.mutableBytes)};
    const int stride[4] = {wide * 4};
    const int rows = sws_scale(sws, frame->data, frame->linesize, 0, frame->height, out, stride);
    sws_freeContext(sws);
    if (rows <= 0)
        return nil;
    CGDataProviderRef provider = CGDataProviderCreateWithCFData((__bridge CFDataRef)pixels);
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGImageRef image = CGImageCreate(wide, high, 8, 32, wide * 4, space, static_cast<uint32_t>(kCGImageAlphaNoneSkipFirst) | kCGBitmapByteOrder32Little,
        provider, nullptr, false, kCGRenderingIntentDefault);
    UIImage* picture = image ? [UIImage imageWithCGImage:image] : nil;
    CGImageRelease(image);
    CGColorSpaceRelease(space);
    CGDataProviderRelease(provider);
    return picture;
#else
    return nil;
#endif
}

@end
#endif
