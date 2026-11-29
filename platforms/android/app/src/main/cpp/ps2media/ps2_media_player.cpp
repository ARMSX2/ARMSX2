// PS2 Mode's DVD player, for what Android's own player cannot play: AVI (DivX, Xvid), WMV, MPEG-1
// and MPEG-2 program streams (VOB), films with AC3, DTS or TrueHD sound and the like. FFmpeg decodes;
// the picture goes to the screen's surface (or a shader stage's input) and the sound to AAudio, and
// the picture keeps to the sound's clock. Ported from ARMSX3's XMB Mode (android/src/xmb-player.cpp).
//
// Three threads: one reads and decodes, one shows each picture at its time, and AAudio's own pulls
// the sound. The app (Ps2FFmpeg.kt) drives it with a command and polls it the same way.

#include <aaudio/AAudio.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <jni.h>
#include <strings.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include "ps2_media_io.h"

namespace {

using Clock = std::chrono::steady_clock;

// Pictures decoded ahead of the one showing, and how many while the sound runs low: then the
// decoder reads on to sound stored behind the pictures in the file.
constexpr std::size_t kMaxFrames = 4;
constexpr std::size_t kMaxFramesLowSound = 24;
// Pictures bigger than this are scaled down to it: software decoding is for the formats the
// device cannot play itself, which come no bigger than DVDs and 1080p.
constexpr int kMaxWidth = 1920;
constexpr int kMaxHeight = 1088;

enum Command : int {
  kPlay = 1,
  kPause = 2,
  kSeek = 3,
  kPosition = 4,
  kDuration = 5,
  kState = 6,
  kWidth = 7,
  kHeight = 8,
  kVolume = 9,
};
enum State : int { kPlaying = 0, kPaused = 1, kEnded = 2, kFailed = 3 };

// Interleaved 16-bit stereo, one writer (the decoder) and one reader (AAudio's callback), counted
// in frames that only ever increase.
struct Ring {
  std::vector<std::int16_t> data;
  std::atomic<std::uint64_t> head{0};
  std::atomic<std::uint64_t> tail{0};

  std::uint64_t frames() const { return data.size() / 2; }
  std::uint64_t used() const { return head.load(std::memory_order_acquire) - tail.load(std::memory_order_acquire); }

  std::uint64_t write(const std::int16_t* src, std::uint64_t n) {
    const std::uint64_t h = head.load(std::memory_order_relaxed);
    n = std::min(n, frames() - (h - tail.load(std::memory_order_acquire)));
    for (std::uint64_t i = 0; i < n; ++i) {
      const std::uint64_t at = ((h + i) % frames()) * 2;
      data[at] = src[i * 2];
      data[at + 1] = src[i * 2 + 1];
    }
    head.store(h + n, std::memory_order_release);
    return n;
  }

  std::uint64_t read(std::int16_t* dst, std::uint64_t n) {
    const std::uint64_t t = tail.load(std::memory_order_relaxed);
    n = std::min(n, head.load(std::memory_order_acquire) - t);
    for (std::uint64_t i = 0; i < n; ++i) {
      const std::uint64_t at = ((t + i) % frames()) * 2;
      dst[i * 2] = data[at];
      dst[i * 2 + 1] = data[at + 1];
    }
    tail.store(t + n, std::memory_order_release);
    return n;
  }
};

struct Picture {
  AVFrame* frame;
  std::int64_t pts;  // ms
};

struct Player {
  AVFormatContext* fmt = nullptr;
  AVCodecContext* video = nullptr;
  AVCodecContext* audio = nullptr;
  int video_index = -1;
  int audio_index = -1;
  SwsContext* sws = nullptr;
  SwrContext* swr = nullptr;
  ANativeWindow* window = nullptr;
  AAudioStream* stream = nullptr;
  int rate = 48000;
  int out_w = 0, out_h = 0;          // the picture's size in the surface
  int display_w = 16, display_h = 9;  // its shape on screen (pixel aspect applied)
  std::int64_t duration = 0;          // ms
  std::int64_t start = 0;             // ms: the file's first time, which shows as 0

  std::thread decoder;
  std::thread presenter;
  std::mutex m;
  std::condition_variable cv;
  std::deque<Picture> pictures;
  Ring ring;

  std::atomic<bool> quit{false};
  std::atomic<bool> paused{false};
  std::atomic<bool> eof{false};
  std::atomic<bool> failed{false};  // the file stopped being readable partway (its drive taken out)
  std::atomic<std::int64_t> seek_to{-1};
  std::atomic<std::int64_t> shown{0};  // the last picture's time, ms
  std::atomic<int> gain{100};          // DVD Volume, percent

  // The sound stream: started and paused by the app, and opened again by the decoder when the
  // device it played on goes (headphones out, a Bluetooth headset in). One of them at a time.
  std::mutex audio_m;
  std::atomic<bool> audio_lost{false};
  std::atomic<bool> sound{false};        // a stream is playing the ring
  std::atomic<std::int64_t> latency{0};  // ms of sound queued in AAudio past the ring

  // The sound's clock: frame `base_frame` of the ring is at `base_pts` ms. Set by the first sound
  // after a start or a seek, and again by the first after the ring ran dry.
  std::mutex base_m;
  bool base_set = false;
  std::uint64_t base_frame = 0;
  std::int64_t base_pts = 0;

  // The wall clock: `wall_pts` ms at `wall_at`, or held at `wall_pts` while paused.
  std::mutex wall_m;
  Clock::time_point wall_at = Clock::now();
  std::int64_t wall_pts = 0;

  // The time, ms: the sound's while sound is coming out, else the wall clock's, which follows the
  // sound and goes on from it. So the picture moves before the sound starts, through a gap in it
  // and past its end, rather than waiting on a clock that has stopped.
  std::int64_t clock() {
    {
      std::unique_lock lock(base_m);
      if (base_set && ring.used() > 0) {
        const auto consumed = static_cast<std::int64_t>(ring.tail.load() - base_frame);
        const std::int64_t t = base_pts + std::max<std::int64_t>(consumed, 0) * 1000 / rate - latency.load();
        lock.unlock();
        set_wall(t);
        return t;
      }
    }
    std::lock_guard lock(wall_m);
    if (paused.load()) return wall_pts;
    return wall_pts + std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - wall_at).count();
  }

  void set_wall(std::int64_t pts) {
    std::lock_guard lock(wall_m);
    wall_pts = pts;
    wall_at = Clock::now();
  }

  // How many pictures the decoder may hold ahead: more while under half a second of sound waits.
  std::size_t room() const {
    return sound.load() && ring.used() < static_cast<std::uint64_t>(rate) / 2 ? kMaxFramesLowSound : kMaxFrames;
  }
};

std::int64_t to_ms(std::int64_t ts, AVRational tb) {
  if (ts == AV_NOPTS_VALUE) return AV_NOPTS_VALUE;
  return av_rescale_q(ts, tb, AVRational{1, 1000});
}

// A frame's time in ms from the file's start, or AV_NOPTS_VALUE.
std::int64_t frame_ms(const Player* p, const AVFrame* f, int index) {
  const std::int64_t t = to_ms(f->best_effort_timestamp, p->fmt->streams[index]->time_base);
  return t == AV_NOPTS_VALUE ? t : t - p->start;
}

aaudio_data_callback_result_t on_audio(AAudioStream*, void* user, void* data, int32_t frames) {
  auto* p = static_cast<Player*>(user);
  auto* out = static_cast<std::int16_t*>(data);
  const std::uint64_t got = p->paused.load() || p->quit.load() ? 0 : p->ring.read(out, static_cast<std::uint64_t>(frames));
  const int gain = p->gain.load();
  if (gain < 100) {
    for (std::uint64_t i = 0; i < got * 2; ++i) out[i] = static_cast<std::int16_t>(out[i] * gain / 100);
  }
  if (got < static_cast<std::uint64_t>(frames)) {
    std::memset(out + got * 2, 0, (static_cast<std::uint64_t>(frames) - got) * 2 * sizeof(std::int16_t));
  }
  return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

// The device the sound played on went (headphones out, a Bluetooth headset in or out) and the stream
// with it. AAudio's thread may not open it again: the decoder does (revive_audio).
void on_audio_error(AAudioStream*, void* user, aaudio_result_t) {
  auto* p = static_cast<Player*>(user);
  p->audio_lost.store(true);
  p->cv.notify_all();
}

// With audio_m held, or before the threads start.
void close_audio(Player* p) {
  if (p->stream == nullptr) return;
  AAudioStream_requestStop(p->stream);
  AAudioStream_close(p->stream);
  p->stream = nullptr;
}

// A stream asked for `rate`: the rate AAudio gave it, 0 for none. With audio_m held, or before the
// threads start.
int open_audio(Player* p, int rate) {
  AAudioStreamBuilder* b = nullptr;
  if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) return 0;
  AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
  AAudioStreamBuilder_setChannelCount(b, 2);
  AAudioStreamBuilder_setSampleRate(b, rate);
  // Android 9 and later; the legacy build runs on 8, where a stream has no usage to give.
  if (__builtin_available(android 28, *)) {
    AAudioStreamBuilder_setUsage(b, AAUDIO_USAGE_MEDIA);
    AAudioStreamBuilder_setContentType(b, AAUDIO_CONTENT_TYPE_MOVIE);
  }
  AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_POWER_SAVING);
  AAudioStreamBuilder_setDataCallback(b, on_audio, p);
  AAudioStreamBuilder_setErrorCallback(b, on_audio_error, p);
  const bool ok = AAudioStreamBuilder_openStream(b, &p->stream) == AAUDIO_OK;
  AAudioStreamBuilder_delete(b);
  if (!ok) {
    p->stream = nullptr;
    return 0;
  }
  const int got = AAudioStream_getSampleRate(p->stream);
  p->latency.store(static_cast<std::int64_t>(AAudioStream_getBufferSizeInFrames(p->stream)) * 1000 / std::max(got, 1));
  return got;
}

// A lost stream opened again on whatever plays now, by the decoder (never AAudio's own thread). One
// that will not open at the same rate is given up: the picture goes on alone, on the wall clock.
void revive_audio(Player* p) {
  if (!p->audio_lost.exchange(false)) return;
  std::lock_guard lock(p->audio_m);
  if (p->stream == nullptr || p->quit.load()) return;
  close_audio(p);
  if (open_audio(p, p->rate) == p->rate) {
    if (!p->paused.load()) AAudioStream_requestStart(p->stream);
    return;
  }
  close_audio(p);
  p->sound.store(false);
  p->ring.tail.store(p->ring.head.load());
}

// The picture onto the surface, scaled and converted to RGBA.
void show(Player* p, AVFrame* f) {
  if (p->window == nullptr) return;
  p->sws = sws_getCachedContext(p->sws, f->width, f->height, static_cast<AVPixelFormat>(f->format), p->out_w, p->out_h,
                                AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
  if (p->sws == nullptr) return;
  ANativeWindow_Buffer buf;
  if (ANativeWindow_lock(p->window, &buf, nullptr) != 0) return;
  std::uint8_t* dst[4] = {static_cast<std::uint8_t*>(buf.bits), nullptr, nullptr, nullptr};
  int stride[4] = {buf.stride * 4, 0, 0, 0};
  sws_scale(p->sws, f->data, f->linesize, 0, f->height, dst, stride);
  ANativeWindow_unlockAndPost(p->window);
}

void clear_pictures(Player* p) {
  for (auto& pic : p->pictures) av_frame_free(&pic.frame);
  p->pictures.clear();
}

void present(Player* p) {
  while (!p->quit.load()) {
    AVFrame* frame = nullptr;
    std::int64_t pts = 0;
    {
      std::unique_lock lock(p->m);
      p->cv.wait_for(lock, std::chrono::milliseconds(20), [&] { return p->quit.load() || (!p->pictures.empty() && !p->paused.load()); });
      if (p->quit.load()) break;
      if (p->pictures.empty() || p->paused.load()) continue;
      pts = p->pictures.front().pts;
      const std::int64_t now = p->clock();
      if (pts > now + 4) {
        // Early: wait for its time, a little at a time, so a seek or a pause is not missed.
        lock.unlock();
        std::this_thread::sleep_for(std::chrono::milliseconds(std::min<std::int64_t>(pts - now, 15)));
        continue;
      }
      // Late by more than a few pictures while more are waiting: skip it to catch up.
      if (pts < now - 120 && p->pictures.size() > 1) {
        av_frame_free(&p->pictures.front().frame);
        p->pictures.pop_front();
        p->cv.notify_all();
        continue;
      }
      frame = p->pictures.front().frame;
      p->pictures.pop_front();
    }
    p->cv.notify_all();
    show(p, frame);
    av_frame_free(&frame);
    p->shown.store(pts);
  }
}

// Sound for the ring, at the stream's rate, 16-bit stereo; frames before `skip` ms dropped.
void push_audio(Player* p, AVFrame* f, std::int64_t skip) {
  if (!p->sound.load()) return;
  const std::int64_t pts = frame_ms(p, f, p->audio_index);
  const int room = swr_get_out_samples(p->swr, f->nb_samples);
  if (room <= 0) return;
  std::vector<std::int16_t> pcm(static_cast<std::size_t>(room) * 2);
  std::uint8_t* out[1] = {reinterpret_cast<std::uint8_t*>(pcm.data())};
  const int got = swr_convert(p->swr, out, room, const_cast<const std::uint8_t**>(f->extended_data), f->nb_samples);
  if (got <= 0) return;
  std::uint64_t first = 0;
  std::uint64_t count = static_cast<std::uint64_t>(got);
  if (pts != AV_NOPTS_VALUE && pts < skip) {
    const std::uint64_t cut = static_cast<std::uint64_t>((skip - pts) * p->rate / 1000);
    if (cut >= count) return;
    first = cut;
    count -= cut;
  }
  {
    // The first sound after a start or a seek sets the clock, and so does the first after the ring
    // ran dry, at its own time: a gap in the sound, or sound stored late in the file, does not
    // leave the clock behind.
    std::lock_guard lock(p->base_m);
    if (!p->base_set || (p->ring.used() == 0 && pts != AV_NOPTS_VALUE)) {
      p->base_frame = p->ring.head.load();
      p->base_pts = pts == AV_NOPTS_VALUE ? skip : pts + static_cast<std::int64_t>(first * 1000 / static_cast<std::uint64_t>(p->rate));
      p->base_set = true;
    }
  }
  const std::int16_t* src = pcm.data() + first * 2;
  while (count > 0 && !p->quit.load() && p->seek_to.load() < 0 && p->sound.load()) {
    const std::uint64_t wrote = p->ring.write(src, count);
    src += wrote * 2;
    count -= wrote;
    if (count > 0) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      // A full ring waits on a stream that may have gone.
      revive_audio(p);
    }
  }
}

void push_picture(Player* p, AVFrame* f, std::int64_t skip) {
  std::int64_t pts = frame_ms(p, f, p->video_index);
  if (pts == AV_NOPTS_VALUE) pts = p->shown.load();
  if (pts < skip) return;
  AVFrame* keep = av_frame_clone(f);
  if (keep == nullptr) return;
  std::unique_lock lock(p->m);
  while (!p->quit.load() && p->seek_to.load() < 0 && p->pictures.size() >= p->room()) {
    if (p->audio_lost.load()) {
      // The clock may be waiting on a stream that has gone: opened again here too.
      lock.unlock();
      revive_audio(p);
      lock.lock();
      continue;
    }
    // Woken by a picture shown, a seek or the end, and looked at again now and then: room()
    // changes with the sound's level, which says nothing when it does.
    p->cv.wait_for(lock, std::chrono::milliseconds(20));
  }
  if (p->quit.load() || p->seek_to.load() >= 0) {
    av_frame_free(&keep);
    return;
  }
  p->pictures.push_back({keep, pts});
  p->cv.notify_all();
}

void receive(Player* p, AVCodecContext* ctx, AVFrame* f, std::int64_t skip) {
  while (avcodec_receive_frame(ctx, f) == 0) {
    if (ctx == p->video) push_picture(p, f, skip);
    else push_audio(p, f, skip);
    av_frame_unref(f);
  }
}

void decode(Player* p) {
  AVPacket* pkt = av_packet_alloc();
  AVFrame* f = av_frame_alloc();
  std::int64_t skip = 0;
  while (!p->quit.load()) {
    revive_audio(p);
    const std::int64_t target = p->seek_to.exchange(-1);
    if (target >= 0) {
      // Silence and empty everything, go to the key frame before, and decode on to the time.
      {
        std::lock_guard lock(p->audio_m);
        if (p->stream != nullptr) {
          AAudioStream_requestPause(p->stream);
          aaudio_stream_state_t next = AAUDIO_STREAM_STATE_UNINITIALIZED;
          AAudioStream_waitForStateChange(p->stream, AAUDIO_STREAM_STATE_PAUSING, &next, 200'000'000);
          AAudioStream_requestFlush(p->stream);
        }
      }
      {
        std::lock_guard lock(p->m);
        clear_pictures(p);
      }
      p->ring.tail.store(p->ring.head.load());
      {
        std::lock_guard lock(p->base_m);
        p->base_set = false;
      }
      av_seek_frame(p->fmt, -1, av_rescale(target + p->start, AV_TIME_BASE, 1000), AVSEEK_FLAG_BACKWARD);
      if (p->video) avcodec_flush_buffers(p->video);
      if (p->audio) avcodec_flush_buffers(p->audio);
      skip = target;
      p->shown.store(target);
      p->set_wall(target);
      p->eof.store(false);
      p->failed.store(false);
      {
        std::lock_guard lock(p->audio_m);
        if (p->stream != nullptr && !p->paused.load()) AAudioStream_requestStart(p->stream);
      }
      p->cv.notify_all();
    }
    if (p->eof.load()) {
      std::unique_lock lock(p->m);
      p->cv.wait_for(lock, std::chrono::milliseconds(50), [&] { return p->quit.load() || p->seek_to.load() >= 0; });
      continue;
    }
    const int read = av_read_frame(p->fmt, pkt);
    if (read == AVERROR(EAGAIN)) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
      continue;
    }
    if (read < 0 && p->fmt->pb != nullptr && p->fmt->pb->error < 0) {
      // Not the end: the file stopped being readable (its drive taken out, its provider gone). The
      // app hears it as failed and keeps the film's place.
      p->failed.store(true);
      p->eof.store(true);
      continue;
    }
    if (read < 0) {
      // The end: what the decoders still hold comes out, then nothing more.
      for (AVCodecContext* ctx : {p->video, p->audio}) {
        if (ctx == nullptr) continue;
        avcodec_send_packet(ctx, nullptr);
        receive(p, ctx, f, skip);
      }
      p->eof.store(true);
      continue;
    }
    AVCodecContext* ctx = pkt->stream_index == p->video_index ? p->video : pkt->stream_index == p->audio_index ? p->audio : nullptr;
    if (ctx != nullptr) {
      if (avcodec_send_packet(ctx, pkt) == AVERROR(EAGAIN)) {
        receive(p, ctx, f, skip);
        avcodec_send_packet(ctx, pkt);
      }
      receive(p, ctx, f, skip);
    }
    av_packet_unref(pkt);
  }
  av_frame_free(&f);
  av_packet_free(&pkt);
}

AVCodecContext* open_codec(AVStream* s, bool threads) {
  const AVCodec* codec = avcodec_find_decoder(s->codecpar->codec_id);
  if (codec == nullptr) return nullptr;
  AVCodecContext* ctx = avcodec_alloc_context3(codec);
  if (ctx == nullptr) return nullptr;
  if (threads) {
    ctx->thread_count = 0;
    ctx->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
  }
  if (avcodec_parameters_to_context(ctx, s->codecpar) < 0 || avcodec_open2(ctx, codec, nullptr) < 0) {
    avcodec_free_context(&ctx);
    return nullptr;
  }
  return ctx;
}

// The sound in the first of `languages` (ISO 639 codes, comma separated: Setup's Audio Language)
// the film has and can be decoded, else FFmpeg's own pick.
int pick_audio(AVFormatContext* fmt, int video, const std::string& languages) {
  const int best = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, video, nullptr, 0);
  std::size_t at = 0;
  while (at < languages.size()) {
    const std::size_t comma = languages.find(',', at);
    const std::string code = languages.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
    for (unsigned i = 0; !code.empty() && i < fmt->nb_streams; ++i) {
      const AVStream* s = fmt->streams[i];
      if (s->codecpar->codec_type != AVMEDIA_TYPE_AUDIO || avcodec_find_decoder(s->codecpar->codec_id) == nullptr) continue;
      const AVDictionaryEntry* tag = av_dict_get(s->metadata, "language", nullptr, 0);
      if (tag != nullptr && ::strcasecmp(tag->value, code.c_str()) == 0) return static_cast<int>(i);
    }
    if (comma == std::string::npos) break;
    at = comma + 1;
  }
  return best;
}

void destroy(Player* p) {
  p->quit.store(true);
  p->cv.notify_all();
  {
    // Quiet at once: the decoder can take a moment to stop (a read from a slow drive).
    std::lock_guard lock(p->audio_m);
    if (p->stream != nullptr) AAudioStream_requestStop(p->stream);
  }
  if (p->presenter.joinable()) p->presenter.join();
  if (p->decoder.joinable()) p->decoder.join();
  {
    std::lock_guard lock(p->audio_m);
    close_audio(p);
  }
  clear_pictures(p);
  sws_freeContext(p->sws);
  swr_free(&p->swr);
  avcodec_free_context(&p->video);
  avcodec_free_context(&p->audio);
  ps2_media_io::close_input(&p->fmt);
  if (p->window != nullptr) ANativeWindow_release(p->window);
  delete p;
}

// Open path (a file, or /proc/self/fd/N for a document) to play on window from start_ms, its sound
// in the first of languages it has. The window is the player's from here (it releases it). 0 when
// nothing in it can be played.
std::int64_t open_player(const std::string& file, ANativeWindow* window, std::int64_t start_ms, const std::string& languages) {
  auto* p = new Player();
  p->window = window;
  if (ps2_media_io::open_input(&p->fmt, file) < 0 || avformat_find_stream_info(p->fmt, nullptr) < 0) {
    destroy(p);
    return 0;
  }
  p->video_index = av_find_best_stream(p->fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
  p->audio_index = pick_audio(p->fmt, p->video_index, languages);
  if (p->video_index >= 0) p->video = open_codec(p->fmt->streams[p->video_index], true);
  if (p->audio_index >= 0) p->audio = open_codec(p->fmt->streams[p->audio_index], false);
  if (p->video == nullptr) {
    destroy(p);
    return 0;
  }
  const int w = p->video->width, h = p->video->height;
  if (w <= 0 || h <= 0) {
    destroy(p);
    return 0;
  }
  // The surface's size: the picture's own, scaled down to fit the largest size kept.
  const double scale = std::min({1.0, static_cast<double>(kMaxWidth) / w, static_cast<double>(kMaxHeight) / h});
  p->out_w = std::max(2, static_cast<int>(w * scale) & ~1);
  p->out_h = std::max(2, static_cast<int>(h * scale) & ~1);
  const AVRational sar = av_guess_sample_aspect_ratio(p->fmt, p->fmt->streams[p->video_index], nullptr);
  p->display_w = sar.num > 0 && sar.den > 0 ? static_cast<int>(static_cast<std::int64_t>(w) * sar.num / sar.den) : w;
  p->display_h = h;
  if (p->window != nullptr) ANativeWindow_setBuffersGeometry(p->window, p->out_w, p->out_h, WINDOW_FORMAT_RGBA_8888);

  if (p->fmt->start_time != AV_NOPTS_VALUE && p->fmt->start_time > 0) p->start = p->fmt->start_time / (AV_TIME_BASE / 1000);
  if (p->fmt->duration > 0) p->duration = p->fmt->duration / (AV_TIME_BASE / 1000);
  else if (p->fmt->streams[p->video_index]->duration > 0) p->duration = to_ms(p->fmt->streams[p->video_index]->duration, p->fmt->streams[p->video_index]->time_base);

  if (p->audio != nullptr) {
    // The sound at its own rate where AAudio takes it, else at the rate AAudio gives.
    const int source = p->audio->sample_rate;
    p->rate = source >= 8000 && source <= 48000 ? source : 48000;
    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
    const int given = open_audio(p, p->rate);
    if (given > 0) p->rate = given;
    const bool ok = given > 0 &&
                    swr_alloc_set_opts2(&p->swr, &stereo, AV_SAMPLE_FMT_S16, p->rate, &p->audio->ch_layout, p->audio->sample_fmt, source, 0, nullptr) >= 0 &&
                    swr_init(p->swr) >= 0;
    if (!ok) {
      // Picture without sound is better than nothing: the wall clock keeps the time.
      close_audio(p);
      swr_free(&p->swr);
      avcodec_free_context(&p->audio);
      p->audio_index = -1;
    }
  }
  if (p->stream != nullptr) {
    p->ring.data.assign(static_cast<std::size_t>(p->rate) * 2, 0);  // a second of sound
    p->sound.store(true);
    AAudioStream_requestStart(p->stream);
  }
  // One line a film, for what played it: the picture's and the sound's formats, and the sound's rate.
  __android_log_print(ANDROID_LOG_INFO, "Ps2FFmpeg", "video %s %dx%d (shown %dx%d), sound %s%s%d Hz", avcodec_get_name(p->video->codec_id), w, h,
                      p->display_w, p->display_h, p->audio != nullptr ? avcodec_get_name(p->audio->codec_id) : "none",
                      p->stream != nullptr ? " at " : ", ", p->stream != nullptr ? p->rate : 0);
  if (start_ms > 0) p->seek_to.store(start_ms);
  p->set_wall(std::max<std::int64_t>(start_ms, 0));
  p->decoder = std::thread(decode, p);
  p->presenter = std::thread(present, p);
  return reinterpret_cast<std::int64_t>(p);
}

std::int64_t run_command(std::int64_t handle, std::int32_t command, std::int64_t arg) {
  auto* p = reinterpret_cast<Player*>(handle);
  if (p == nullptr) return -1;
  switch (command) {
    case kPlay:
      if (p->paused.load()) {
        // The time held while paused, going on from now.
        p->set_wall(p->clock());
        p->paused.store(false);
        {
          std::lock_guard lock(p->audio_m);
          if (p->stream != nullptr) AAudioStream_requestStart(p->stream);
        }
        p->cv.notify_all();
      }
      return 0;
    case kPause:
      if (!p->paused.load()) {
        p->set_wall(p->clock());
        p->paused.store(true);
        std::lock_guard lock(p->audio_m);
        if (p->stream != nullptr) AAudioStream_requestPause(p->stream);
      }
      return 0;
    case kSeek:
      p->seek_to.store(std::clamp<std::int64_t>(arg, 0, std::max<std::int64_t>(p->duration - 500, 0)));
      p->cv.notify_all();
      return 0;
    case kPosition:
      return std::clamp<std::int64_t>(p->clock(), 0, p->duration > 0 ? p->duration : INT64_MAX);
    case kDuration:
      return p->duration;
    case kState: {
      if (p->failed.load()) return kFailed;
      std::lock_guard lock(p->m);
      if (p->eof.load() && p->pictures.empty() && p->ring.used() == 0 && p->seek_to.load() < 0) return kEnded;
      return p->paused.load() ? kPaused : kPlaying;
    }
    case kWidth:
      return p->display_w;
    case kHeight:
      return p->display_h;
    case kVolume:
      p->gain.store(static_cast<int>(std::clamp<std::int64_t>(arg, 0, 100)));
      return 0;
    default:
      return -1;
  }
}

}  // namespace

extern "C" {

JNIEXPORT jlong JNICALL Java_com_armsx2_ui_ps2_Ps2FFmpeg_nativeOpen(JNIEnv* env, jclass, jstring path, jobject surface,
                                                                  jlong start_ms, jstring languages) {
  if (path == nullptr || surface == nullptr) return 0;
  ANativeWindow* window = ANativeWindow_fromSurface(env, surface);
  if (window == nullptr) return 0;
  const char* p = env->GetStringUTFChars(path, nullptr);
  const std::string file = p != nullptr ? p : "";
  if (p != nullptr) env->ReleaseStringUTFChars(path, p);
  std::string langs;
  if (languages != nullptr) {
    const char* l = env->GetStringUTFChars(languages, nullptr);
    if (l != nullptr) {
      langs = l;
      env->ReleaseStringUTFChars(languages, l);
    }
  }
  return static_cast<jlong>(open_player(file, window, static_cast<std::int64_t>(start_ms), langs));
}

JNIEXPORT jlong JNICALL Java_com_armsx2_ui_ps2_Ps2FFmpeg_nativeCommand(JNIEnv*, jclass, jlong handle, jint what, jlong arg) {
  return static_cast<jlong>(run_command(static_cast<std::int64_t>(handle), static_cast<std::int32_t>(what), static_cast<std::int64_t>(arg)));
}

JNIEXPORT void JNICALL Java_com_armsx2_ui_ps2_Ps2FFmpeg_nativeClose(JNIEnv*, jclass, jlong handle) {
  if (handle != 0) destroy(reinterpret_cast<Player*>(handle));
}

}  // extern "C"
