// ARMSX2Film.mm — films iOS itself does not play, for PS2 Mode's DVD player
// SPDX-License-Identifier: GPL-3.0+
// The Android app's ps2_media_player.cpp, on iOS: FFmpeg decodes, the pictures go to Metal textures and the
// sound to the system's output unit, and the picture keeps to the sound's clock. One thread reads and
// decodes, one gets each picture ready at its time, and the output unit's own pulls the sound.

#import "ARMSX2Media.h"

// PS2 Mode's only.
#ifdef ARMSX2_PS2_MODE
#ifdef ARMSX2_HAS_FFMPEG
#import "ARMSX2FFmpeg.h"
#import "ARMSX2FilmTimes.h"
#import <AVFAudio/AVFAudio.h>
#import <AudioToolbox/AudioToolbox.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <strings.h>
#include <thread>
#include <vector>

namespace
{
using Clock = std::chrono::steady_clock;

// Pictures decoded ahead of the one showing. The rest wait as they are in the file, up to MAX_WAITING bytes,
// while the sound runs low and the decoder reads on to sound stored behind them.
constexpr size_t MAX_PICTURES = 4;
constexpr size_t MAX_WAITING = 32 << 20;
// Larger pictures are scaled down to this.
constexpr int MAX_WIDTH = 1920;
constexpr int MAX_HEIGHT = 1088;
// The one shown, those the GPU may still be drawing, the next and the one being written.
constexpr size_t TEXTURES = 6;

// Interleaved 16-bit stereo, one writer (the decoder) and one reader (the output unit), counted in frames
// that only ever increase.
struct Ring
{
    std::vector<int16_t> data;
    std::atomic<uint64_t> head{0};
    std::atomic<uint64_t> tail{0};

    uint64_t Frames() const { return data.size() / 2; }
    uint64_t Used() const { return head.load(std::memory_order_acquire) - tail.load(std::memory_order_acquire); }

    uint64_t Write(const int16_t* from, uint64_t count)
    {
        const uint64_t at = head.load(std::memory_order_relaxed);
        count = std::min(count, Frames() - (at - tail.load(std::memory_order_acquire)));
        for (uint64_t i = 0; i < count; ++i)
            std::memcpy(&data[((at + i) % Frames()) * 2], from + i * 2, 4);
        head.store(at + count, std::memory_order_release);
        return count;
    }

    uint64_t Read(int16_t* to, uint64_t count)
    {
        const uint64_t at = tail.load(std::memory_order_relaxed);
        count = std::min(count, head.load(std::memory_order_acquire) - at);
        for (uint64_t i = 0; i < count; ++i)
            std::memcpy(to + i * 2, &data[((at + i) % Frames()) * 2], 4);
        tail.store(at + count, std::memory_order_release);
        return count;
    }
};

struct Picture
{
    AVFrame* frame;
    int64_t time; // ms
};

int64_t Milliseconds(int64_t time, AVRational base)
{
    return time == AV_NOPTS_VALUE ? AV_NOPTS_VALUE : av_rescale_q(time, base, AVRational{1, 1000});
}

class Film
{
public:
    ~Film();

    bool Open(const char* path, int64_t startAt, const std::string& languages, id<MTLDevice> device);
    void Play();
    void Pause();
    void Seek(int64_t to);
    void Silence();
    ARMSX2FilmState State();
    int64_t Position()
    {
        const int64_t to = m_seek_to.load(), length = Duration();
        return std::clamp<int64_t>(to >= 0 ? to : Now(), 0, length > 0 ? length : INT64_MAX);
    }
    /// 0 when unknown, as it is once a film goes on past the length its file states (two joined into one).
    int64_t Duration() { return Now() > m_duration + 1000 ? 0 : m_duration; }
    bool IsHeld() const { return m_held.load(); }
    CGSize Size() const { return m_size; }
    id<MTLTexture> NextPicture();

    std::atomic<float> volume{1.0f};

private:
    static OSStatus Pull(void* film, AudioUnitRenderActionFlags*, const AudioTimeStamp*, UInt32, UInt32 frames, AudioBufferList* out);

    bool OpenSound();
    void CloseSound();
    void StartSound(bool start);
    int64_t Now();
    void SetWall(int64_t time);
    int64_t TimeOf(const AVFrame* frame, FilmTimes::Stream stream);
    void ClearPictures();
    void Show(const AVFrame* frame);
    void Present();
    void PushSound(AVFrame* frame);
    void PushPicture(AVFrame* frame);
    void Send(AVCodecContext* codec, const AVPacket* packet, AVFrame* frame);
    void ClearWaiting();
    bool WantsMore();
    void SeekNow(int64_t to);
    void Decode();

    AVFormatContext* m_format = nullptr;
    AVCodecContext* m_video = nullptr;
    AVCodecContext* m_audio = nullptr;
    int m_video_index = -1;
    int m_audio_index = -1;
    SwsContext* m_sws = nullptr;
    StereoSound m_sound;
    std::vector<int16_t> m_pcm;
    AudioComponentInstance m_unit = nullptr;
    int m_rate = 48000;
    int m_width = 0, m_height = 0;
    CGSize m_size = CGSizeZero;
    int64_t m_duration = 0; // ms
    int64_t m_start = 0; // ms: the file's first time, which shows as 0
    std::atomic<int64_t> m_latency{0}; // ms from the output unit to the ear

    // The decoder's own: the pictures still to decode, and the times under which each stream's frames are
    // dropped after a seek, until its first at or past them.
    std::deque<AVPacket*> m_waiting;
    size_t m_waiting_bytes = 0;
    FilmTimes m_times;
    std::array<int64_t, 2> m_skip{0, 0};

    // Written by the presenter one after the other; the newest that is due waits in m_ready.
    std::array<id<MTLTexture>, TEXTURES> m_textures;
    size_t m_texture = 0;
    std::vector<uint8_t> m_pixels;
    id<MTLTexture> m_ready = nil;

    std::thread m_decoder;
    std::thread m_presenter;
    std::mutex m_mutex; // m_pictures and m_ready
    std::condition_variable m_wake;
    std::deque<Picture> m_pictures;
    Ring m_ring;

    std::atomic<bool> m_quit{false};
    std::atomic<bool> m_paused{false};
    std::atomic<bool> m_held{false}; // the system would not start the sound: a call has it
    std::atomic<bool> m_peek{false}; // one picture is due while paused, after a seek
    std::atomic<bool> m_ended{false};
    std::atomic<bool> m_failed{false}; // the file stopped being readable partway
    std::atomic<int64_t> m_seek_to{-1};
    std::atomic<int64_t> m_shown{0}; // the last picture's time, ms

    // The sound's clock: frame m_base_frame of the ring is at m_base_time ms. Set by the first sound after a
    // start or a seek, and again by the first after the ring ran dry.
    std::mutex m_base_mutex;
    bool m_base_set = false;
    uint64_t m_base_frame = 0;
    int64_t m_base_time = 0;

    // The wall clock: m_wall_time ms at m_wall_at, or held at m_wall_time while paused.
    std::mutex m_wall_mutex;
    Clock::time_point m_wall_at = Clock::now();
    int64_t m_wall_time = 0;
};

// The time, ms: the sound's while sound is coming out, else the wall clock's, which follows the sound and goes
// on from it. So the picture moves before the sound starts, through a gap in it and past its end.
int64_t Film::Now()
{
    {
        std::unique_lock lock(m_base_mutex);
        if (m_base_set && m_ring.Used() > 0)
        {
            const int64_t played = static_cast<int64_t>(m_ring.tail.load() - m_base_frame);
            const int64_t time = m_base_time + std::max<int64_t>(played, 0) * 1000 / m_rate - m_latency.load();
            lock.unlock();
            SetWall(time);
            return time;
        }
    }
    std::lock_guard lock(m_wall_mutex);
    if (m_paused.load())
        return m_wall_time;
    return m_wall_time + std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - m_wall_at).count();
}

void Film::SetWall(int64_t time)
{
    std::lock_guard lock(m_wall_mutex);
    m_wall_time = time;
    m_wall_at = Clock::now();
}

int64_t Film::TimeOf(const AVFrame* frame, FilmTimes::Stream stream)
{
    const int index = stream == FilmTimes::Video ? m_video_index : m_audio_index;
    const int64_t time = Milliseconds(frame->best_effort_timestamp, m_format->streams[index]->time_base);
    return time == AV_NOPTS_VALUE ? time : m_times.Smooth(time - m_start, stream);
}

// MARK: The sound

OSStatus Film::Pull(void* film, AudioUnitRenderActionFlags*, const AudioTimeStamp*, UInt32, UInt32 frames, AudioBufferList* out)
{
    Film* self = static_cast<Film*>(film);
    int16_t* to = static_cast<int16_t*>(out->mBuffers[0].mData);
    const uint64_t got = self->m_paused.load() || self->m_quit.load() ? 0 : self->m_ring.Read(to, frames);
    const float volume = self->volume.load();
    for (uint64_t i = 0; i < got * 2; ++i)
        to[i] = static_cast<int16_t>(to[i] * volume);
    std::memset(to + got * 2, 0, (frames - got) * 4);
    return noErr;
}

// The output unit follows the headphones going in and out by itself, and turns any rate into the device's.
bool Film::OpenSound()
{
    AudioComponentDescription wanted = {};
    wanted.componentType = kAudioUnitType_Output;
    wanted.componentSubType = kAudioUnitSubType_RemoteIO;
    wanted.componentManufacturer = kAudioUnitManufacturer_Apple;
    AudioStreamBasicDescription format = {};
    format.mSampleRate = m_rate;
    format.mFormatID = kAudioFormatLinearPCM;
    format.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked;
    format.mBytesPerPacket = format.mBytesPerFrame = 4;
    format.mFramesPerPacket = 1;
    format.mChannelsPerFrame = 2;
    format.mBitsPerChannel = 16;
    const AURenderCallbackStruct pull = {Pull, this};
    AudioComponent component = AudioComponentFindNext(nullptr, &wanted);
    if (component && AudioComponentInstanceNew(component, &m_unit) == noErr
        && AudioUnitSetProperty(m_unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &format, sizeof(format)) == noErr
        && AudioUnitSetProperty(m_unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &pull, sizeof(pull)) == noErr
        && AudioUnitInitialize(m_unit) == noErr)
        return true;
    CloseSound();
    return false;
}

void Film::CloseSound()
{
    if (!m_unit)
        return;
    AudioOutputUnitStop(m_unit);
    AudioUnitUninitialize(m_unit);
    AudioComponentInstanceDispose(m_unit);
    m_unit = nullptr;
}

void Film::StartSound(bool start)
{
    if (!m_unit)
        return;
    if (!start)
        return static_cast<void>(AudioOutputUnitStop(m_unit));
    // Bluetooth headphones are a lot later than the phone's own speaker.
    AVAudioSession* session = AVAudioSession.sharedInstance;
    m_latency.store(static_cast<int64_t>((session.outputLatency + session.IOBufferDuration) * 1000));
    // After a call the session has to be made active again, which fails while the call goes on.
    if (AudioOutputUnitStart(m_unit) == noErr || ([session setActive:YES error:nil] && AudioOutputUnitStart(m_unit) == noErr))
        return;
    SetWall(Now());
    m_paused.store(true);
    m_held.store(true);
}

// MARK: The pictures

void Film::ClearPictures()
{
    for (Picture& picture : m_pictures)
        av_frame_free(&picture.frame);
    m_pictures.clear();
}

void Film::Show(const AVFrame* frame)
{
    // The full-range formats have plain ones' layout. Under their own names the scaler is made anew for every picture.
    AVPixelFormat format = static_cast<AVPixelFormat>(frame->format);
    bool isFull = frame->color_range == AVCOL_RANGE_JPEG;
    for (const auto [full, plain] : {std::pair{AV_PIX_FMT_YUVJ420P, AV_PIX_FMT_YUV420P}, {AV_PIX_FMT_YUVJ422P, AV_PIX_FMT_YUV422P},
             {AV_PIX_FMT_YUVJ444P, AV_PIX_FMT_YUV444P}, {AV_PIX_FMT_YUVJ440P, AV_PIX_FMT_YUV440P}, {AV_PIX_FMT_YUVJ411P, AV_PIX_FMT_YUV411P}})
    {
        if (format != full)
            continue;
        format = plain;
        isFull = true;
        break;
    }
    m_sws = sws_getCachedContext(m_sws, frame->width, frame->height, format, m_width, m_height, AV_PIX_FMT_BGRA, SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (!m_sws)
        return;
    // A film that doesn't name its colours has a DVD's, or from 720 rows on HD's.
    const int colours = frame->colorspace != AVCOL_SPC_UNSPECIFIED ? frame->colorspace : frame->height >= 720 ? SWS_CS_ITU709 : SWS_CS_ITU601;
    sws_setColorspaceDetails(m_sws, sws_getCoefficients(colours), isFull, sws_getCoefficients(SWS_CS_DEFAULT), 1, 0, 1 << 16, 1 << 16);
    uint8_t* out[4] = {m_pixels.data()};
    const int stride[4] = {m_width * 4};
    if (sws_scale(m_sws, frame->data, frame->linesize, 0, frame->height, out, stride) <= 0)
        return;
    m_texture = (m_texture + 1) % TEXTURES;
    [m_textures[m_texture] replaceRegion:MTLRegionMake2D(0, 0, m_width, m_height) mipmapLevel:0 withBytes:m_pixels.data() bytesPerRow:stride[0]];
    std::lock_guard lock(m_mutex);
    m_ready = m_textures[m_texture];
}

id<MTLTexture> Film::NextPicture()
{
    std::lock_guard lock(m_mutex);
    id<MTLTexture> next = m_ready;
    m_ready = nil;
    return next;
}

void Film::Present()
{
    while (!m_quit.load())
    {
        Picture picture = {};
        {
            std::unique_lock lock(m_mutex);
            m_wake.wait_for(lock, std::chrono::milliseconds(20), [&] { return m_quit.load() || (!m_pictures.empty() && (!m_paused.load() || m_peek.load())); });
            if (m_quit.load())
                break;
            if (m_pictures.empty() || (m_paused.load() && !m_peek.load()))
                continue;
            picture = m_pictures.front();
            const bool isPeek = m_peek.exchange(false);
            const int64_t now = Now();
            if (picture.time > now + 4 && !isPeek)
            {
                // Early: wait for its time, a little at a time, so a seek or a pause is not missed.
                lock.unlock();
                std::this_thread::sleep_for(std::chrono::milliseconds(std::min<int64_t>(picture.time - now, 15)));
                continue;
            }
            m_pictures.pop_front();
            // Late by more than a few pictures while more are waiting: skip it to catch up.
            if (picture.time < now - 120 && !m_pictures.empty())
                av_frame_free(&picture.frame);
        }
        m_wake.notify_all();
        if (!picture.frame)
            continue;
        @autoreleasepool
        {
            Show(picture.frame);
        }
        av_frame_free(&picture.frame);
        m_shown.store(picture.time);
    }
}

// MARK: The decoder

// Sound for the ring, at the unit's rate, 16-bit stereo.
void Film::PushSound(AVFrame* frame)
{
    const int64_t time = TimeOf(frame, FilmTimes::Sound);
    const int64_t skip = m_skip[FilmTimes::Sound];
    const int got = m_sound.Convert(frame, m_pcm);
    if (got <= 0)
        return;
    uint64_t first = 0, count = static_cast<uint64_t>(got);
    if (time != AV_NOPTS_VALUE && time < skip)
    {
        first = static_cast<uint64_t>((skip - time) * m_rate / 1000);
        if (first >= count)
            return;
        count -= first;
    }
    if (time != AV_NOPTS_VALUE)
        m_skip[FilmTimes::Sound] = INT64_MIN;
    {
        // A gap in the sound, or sound stored late in the file, does not leave the clock behind.
        std::lock_guard lock(m_base_mutex);
        if (!m_base_set || (m_ring.Used() == 0 && time != AV_NOPTS_VALUE))
        {
            m_base_frame = m_ring.head.load();
            m_base_time = time == AV_NOPTS_VALUE ? std::max<int64_t>(skip, 0) : time + static_cast<int64_t>(first * 1000 / static_cast<uint64_t>(m_rate));
            m_base_set = true;
        }
    }
    const int16_t* from = m_pcm.data() + first * 2;
    while (count > 0 && !m_quit.load() && m_seek_to.load() < 0)
    {
        const uint64_t written = m_ring.Write(from, count);
        from += written * 2;
        count -= written;
        if (count > 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

void Film::PushPicture(AVFrame* frame)
{
    int64_t time = TimeOf(frame, FilmTimes::Video);
    if (time == AV_NOPTS_VALUE)
        time = m_shown.load();
    else if (time < m_skip[FilmTimes::Video])
        return;
    else
        m_skip[FilmTimes::Video] = INT64_MIN;
    AVFrame* kept = av_frame_clone(frame);
    if (!kept)
        return;
    std::unique_lock lock(m_mutex);
    // One packet can hold more than one picture, and the last ones come out together.
    while (!m_quit.load() && m_seek_to.load() < 0 && m_pictures.size() >= MAX_PICTURES)
        m_wake.wait_for(lock, std::chrono::milliseconds(20));
    if (m_quit.load() || m_seek_to.load() >= 0)
        return av_frame_free(&kept);
    m_pictures.push_back({kept, time});
    m_wake.notify_all();
}

// Decodes `packet`, or what the decoder still holds for a null one.
void Film::Send(AVCodecContext* codec, const AVPacket* packet, AVFrame* frame)
{
    const auto receive = [&] {
        while (avcodec_receive_frame(codec, frame) == 0)
        {
            codec == m_video ? PushPicture(frame) : PushSound(frame);
            av_frame_unref(frame);
        }
    };
    if (avcodec_send_packet(codec, packet) == AVERROR(EAGAIN))
    {
        receive();
        avcodec_send_packet(codec, packet);
    }
    receive();
}

void Film::ClearWaiting()
{
    for (AVPacket* packet : m_waiting)
        av_packet_free(&packet);
    m_waiting.clear();
    m_waiting_bytes = 0;
}

// Whether to read on in the file: for the next picture, or for sound while under half a second of it waits.
bool Film::WantsMore()
{
    if (m_waiting.empty())
    {
        std::lock_guard lock(m_mutex);
        if (m_pictures.size() < MAX_PICTURES)
            return true;
    }
    return m_audio && m_ring.Used() < static_cast<uint64_t>(m_rate) / 2 && m_waiting_bytes < MAX_WAITING;
}

// Empties everything and goes to the key frame before `to`; the decoder goes on to the time itself.
void Film::SeekNow(int64_t to)
{
    // Past the stated length the file's clock has started again and finds nothing: by its share of the bytes then.
    const int64_t now = Now(), read = m_format->pb ? avio_tell(m_format->pb) : 0;
    const bool byClock = !m_times.canJump || m_duration <= 0 || to <= m_duration || now <= 0 || read <= 0;
    StartSound(false);
    {
        std::lock_guard lock(m_mutex);
        ClearPictures();
        m_ready = nil;
    }
    ClearWaiting();
    m_times.Seek(to, byClock);
    m_skip = {to, to};
    m_ring.tail.store(m_ring.head.load());
    {
        std::lock_guard lock(m_base_mutex);
        m_base_set = false;
    }
    if (byClock)
        av_seek_frame(m_format, -1, av_rescale(to + m_start, AV_TIME_BASE, 1000), AVSEEK_FLAG_BACKWARD);
    else
        av_seek_frame(m_format, -1, av_rescale(read, to, now), AVSEEK_FLAG_BYTE);
    avcodec_flush_buffers(m_video);
    if (m_audio)
        avcodec_flush_buffers(m_audio);
    m_shown.store(to);
    SetWall(to);
    m_ended.store(false);
    m_failed.store(false);
    m_peek.store(m_paused.load());
    if (!m_paused.load())
        StartSound(true);
    m_wake.notify_all();
}

void Film::Decode()
{
    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    bool isRead = false; // to the end of the file
    while (packet && frame && !m_quit.load())
    {
        int64_t to = m_seek_to.load();
        if (to >= 0)
        {
            SeekNow(to);
            isRead = false;
            // Unless another place was asked for meanwhile.
            if (!m_seek_to.compare_exchange_strong(to, -1))
                continue;
        }
        if (m_ended.load())
        {
            std::unique_lock lock(m_mutex);
            m_wake.wait_for(lock, std::chrono::milliseconds(50), [&] { return m_quit.load() || m_seek_to.load() >= 0; });
            continue;
        }
        bool hasRoom;
        {
            std::lock_guard lock(m_mutex);
            hasRoom = m_pictures.size() < MAX_PICTURES;
        }
        if (hasRoom && !m_waiting.empty())
        {
            AVPacket* next = m_waiting.front();
            m_waiting.pop_front();
            m_waiting_bytes -= next->size;
            Send(m_video, next, frame);
            av_packet_free(&next);
            continue;
        }
        if (isRead && m_waiting.empty())
        {
            Send(m_video, nullptr, frame);
            // Another place may have been asked for while the last pictures waited their turn.
            m_ended.store(m_seek_to.load() < 0);
            continue;
        }
        if (isRead || !WantsMore())
        {
            // Looked at again now and then: the sound running low wakes nobody.
            std::unique_lock lock(m_mutex);
            m_wake.wait_for(lock, std::chrono::milliseconds(10));
            continue;
        }
        const int read = av_read_frame(m_format, packet);
        if (read == AVERROR(EAGAIN))
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        if (read < 0)
        {
            // Not the end when the file stopped being readable (its drive taken out): the film's place is kept then.
            if (m_format->pb && m_format->pb->error < 0)
            {
                m_failed.store(true);
                m_ended.store(true);
                continue;
            }
            if (m_audio)
                Send(m_audio, nullptr, frame);
            isRead = true;
            continue;
        }
        if (packet->stream_index == m_video_index)
        {
            if (AVPacket* kept = av_packet_clone(packet))
            {
                m_waiting.push_back(kept);
                m_waiting_bytes += kept->size;
            }
        }
        else if (packet->stream_index == m_audio_index)
        {
            Send(m_audio, packet, frame);
        }
        av_packet_unref(packet);
    }
    av_frame_free(&frame);
    av_packet_free(&packet);
}

// MARK: Opening and closing

AVCodecContext* OpenCodec(const AVStream* stream, bool threads)
{
    const AVCodec* decoder = avcodec_find_decoder(stream->codecpar->codec_id);
    AVCodecContext* codec = decoder ? avcodec_alloc_context3(decoder) : nullptr;
    if (!codec)
        return nullptr;
    if (threads)
    {
        codec->thread_count = 0;
        codec->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
    }
    codec->max_pixels = MAX_PIXELS;
    if (avcodec_parameters_to_context(codec, stream->codecpar) < 0 || avcodec_open2(codec, decoder, nullptr) < 0)
        avcodec_free_context(&codec);
    return codec;
}

// The sound in the first of `languages` the film has and can be decoded, else FFmpeg's own pick.
int PickSound(AVFormatContext* format, int video, const std::string& languages)
{
    for (size_t at = 0; at < languages.size();)
    {
        const size_t comma = std::min(languages.find(',', at), languages.size());
        const std::string code = languages.substr(at, comma - at);
        for (unsigned i = 0; i < format->nb_streams; ++i)
        {
            const AVStream* stream = format->streams[i];
            const AVDictionaryEntry* language = av_dict_get(stream->metadata, "language", nullptr, 0);
            if (stream->codecpar->codec_type == AVMEDIA_TYPE_AUDIO && language && strcasecmp(language->value, code.c_str()) == 0
                && avcodec_find_decoder(stream->codecpar->codec_id))
                return static_cast<int>(i);
        }
        at = comma + 1;
    }
    return av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, video, nullptr, 0);
}

bool Film::Open(const char* path, int64_t startAt, const std::string& languages, id<MTLDevice> device)
{
    if (avformat_open_input(&m_format, path, nullptr, nullptr) < 0 || !FindStreams(m_format))
        return false;
    m_video_index = av_find_best_stream(m_format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (m_video_index < 0)
        return false;
    AVStream* stream = m_format->streams[m_video_index];
    m_video = OpenCodec(stream, true);
    if (!m_video || m_video->width <= 0 || m_video->height <= 0)
        return false;
    const double scale = std::min({1.0, static_cast<double>(MAX_WIDTH) / m_video->width, static_cast<double>(MAX_HEIGHT) / m_video->height});
    m_width = std::max(2, static_cast<int>(m_video->width * scale) & ~1);
    m_height = std::max(2, static_cast<int>(m_video->height * scale) & ~1);
    const AVRational pixel = av_guess_sample_aspect_ratio(m_format, stream, nullptr);
    m_size = CGSizeMake(m_video->width * (pixel.num > 0 && pixel.den > 0 ? av_q2d(pixel) : 1.0), m_video->height);
    m_pixels.resize(static_cast<size_t>(m_width) * m_height * 4);
    MTLTextureDescriptor* wanted = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:m_width height:m_height mipmapped:NO];
    for (size_t i = 0; i < TEXTURES; ++i)
    {
        m_textures[i] = [device newTextureWithDescriptor:wanted];
        if (!m_textures[i])
            return false;
    }

    if (m_format->start_time != AV_NOPTS_VALUE && m_format->start_time > 0)
        m_start = m_format->start_time / (AV_TIME_BASE / 1000);
    if (m_format->duration > 0)
        m_duration = m_format->duration / (AV_TIME_BASE / 1000);
    else if (stream->duration > 0)
        m_duration = Milliseconds(stream->duration, stream->time_base);

    m_audio_index = PickSound(m_format, m_video_index, languages);
    if (m_audio_index >= 0)
        m_audio = OpenCodec(m_format->streams[m_audio_index], false);
    if (m_audio)
    {
        const int rate = m_audio->sample_rate;
        m_rate = m_sound.rate = rate >= 8000 && rate <= 48000 ? rate : 48000;
        // Four seconds: the pictures are not decoded while the ring is full.
        m_ring.data.assign(static_cast<size_t>(m_rate) * 2 * 4, 0);
        if (!OpenSound())
        {
            // The picture without the sound, on the wall clock.
            avcodec_free_context(&m_audio);
        }
    }
    if (!m_audio)
        m_audio_index = -1;

    NSLog(@"[PS2Mode] film: %s %dx%d (shown %.0fx%.0f), sound %s at %d Hz", avcodec_get_name(m_video->codec_id), m_video->width, m_video->height,
        m_size.width, m_size.height, m_audio ? avcodec_get_name(m_audio->codec_id) : "none", m_rate);
    m_times.canJump = m_format->iformat->flags & AVFMT_TS_DISCONT;
    if (startAt > 0)
        m_seek_to.store(startAt);
    SetWall(startAt);
    StartSound(true);
    m_decoder = std::thread(&Film::Decode, this);
    m_presenter = std::thread(&Film::Present, this);
    return true;
}

Film::~Film()
{
    m_quit.store(true);
    m_wake.notify_all();
    if (m_presenter.joinable())
        m_presenter.join();
    if (m_decoder.joinable())
        m_decoder.join();
    CloseSound();
    ClearPictures();
    ClearWaiting();
    sws_freeContext(m_sws);
    avcodec_free_context(&m_video);
    avcodec_free_context(&m_audio);
    avformat_close_input(&m_format);
}

// MARK: What the player is told

void Film::Play()
{
    m_held.store(false);
    if (!m_paused.load())
        return;
    // The time held while paused, going on from now.
    SetWall(Now());
    m_paused.store(false);
    StartSound(true);
    m_wake.notify_all();
}

void Film::Pause()
{
    m_held.store(false);
    if (m_paused.load())
        return;
    SetWall(Now());
    m_paused.store(true);
    StartSound(false);
}

void Film::Silence()
{
    m_quit.store(true);
    m_wake.notify_all();
}

void Film::Seek(int64_t to)
{
    const int64_t length = Duration();
    m_seek_to.store(std::clamp<int64_t>(to, 0, length > 0 ? std::max<int64_t>(length - 500, 0) : INT64_MAX));
    m_wake.notify_all();
}

ARMSX2FilmState Film::State()
{
    if (m_failed.load())
        return ARMSX2FilmStateFailed;
    std::lock_guard lock(m_mutex);
    if (m_ended.load() && m_pictures.empty() && m_ring.Used() == 0 && m_seek_to.load() < 0)
        return ARMSX2FilmStateEnded;
    return m_paused.load() ? ARMSX2FilmStatePaused : ARMSX2FilmStatePlaying;
}
} // namespace

@implementation ARMSX2Film
{
    Film* _film;
}

- (nullable instancetype)initWithPath:(NSString *)path start:(double)start languages:(NSString *)languages device:(id<MTLDevice>)device
{
    if (!(self = [super init]))
        return nil;
    _film = new Film();
    return _film->Open(path.fileSystemRepresentation, static_cast<int64_t>(start * 1000), languages.UTF8String, device) ? self : nil;
}

- (void)dealloc
{
    delete _film;
}

- (void)close
{
    _film->Silence();
    Film* film = _film;
    _film = nullptr;
    // The decoder can take a moment to stop: a read from a slow drive.
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{ delete film; });
}

- (void)play { _film->Play(); }
- (void)pause { _film->Pause(); }
- (void)seekTo:(double)seconds { _film->Seek(static_cast<int64_t>(seconds * 1000)); }
- (nullable id<MTLTexture>)nextPicture { return _film->NextPicture(); }
- (ARMSX2FilmState)state { return _film->State(); }
- (BOOL)isHeld { return _film->IsHeld(); }
- (double)position { return _film->Position() / 1000.0; }
- (double)duration { return _film->Duration() / 1000.0; }
- (CGSize)size { return _film->Size(); }
- (float)volume { return _film->volume.load(); }
- (void)setVolume:(float)volume { _film->volume.store(volume); }

@end

#else

@implementation ARMSX2Film

- (nullable instancetype)initWithPath:(NSString *)path start:(double)start languages:(NSString *)languages device:(id<MTLDevice>)device { return nil; }
- (void)play {}
- (void)pause {}
- (void)seekTo:(double)seconds {}
- (void)close {}
- (nullable id<MTLTexture>)nextPicture { return nil; }
- (ARMSX2FilmState)state { return ARMSX2FilmStateFailed; }
- (BOOL)isHeld { return NO; }
- (double)position { return 0; }
- (double)duration { return 0; }
- (CGSize)size { return CGSizeZero; }
- (float)volume { return 0; }
- (void)setVolume:(float)volume {}

@end
#endif
#endif
