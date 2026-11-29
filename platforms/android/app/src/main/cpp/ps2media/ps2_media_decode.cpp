// PS2 Mode's media in formats Android cannot read itself, through FFmpeg: a song decoded whole to a
// WAV the CD Player plays (ALAC, AIFF, WMA), and a picture from a film for its cell in the DVD
// player's list (AVI, WMV, VOB). Video playback is ps2_media_player.cpp's. The song decoder is
// ported from ARMSX3's XMB Mode (android/src/xmb-media.cpp).

#include <android/log.h>
#include <jni.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include "ps2_media_io.h"

namespace {

constexpr const char* kTag = "Ps2FFmpeg";

// A whole song for the CD Player, in a format Android cannot play itself (ALAC, AIFF, WMA and the
// like), as a 16-bit stereo WAV at out at its own sample rate. Written as it decodes, so a long one
// never sits in memory; the sizes go into the header at the end.
bool decode_song(const std::string& in, const std::string& out) {
  AVFormatContext* fmt = nullptr;
  const int opened = ps2_media_io::open_input(&fmt, in);
  if (opened < 0) {
    char why[128];
    av_strerror(opened, why, sizeof(why));
    __android_log_print(ANDROID_LOG_WARN, kTag, "song: cannot open %s: %s", in.c_str(), why);
    return false;
  }
  AVCodecContext* ctx = nullptr;
  SwrContext* swr = nullptr;
  AVPacket* pkt = av_packet_alloc();
  AVFrame* frame = av_frame_alloc();
  FILE* f = nullptr;
  std::uint64_t bytes = 0;
  bool ok = false;

  do {
    if (!pkt || !frame || avformat_find_stream_info(fmt, nullptr) < 0) break;
    const int index = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (index < 0) break;
    const AVCodec* codec = avcodec_find_decoder(fmt->streams[index]->codecpar->codec_id);
    if (!codec) {
      __android_log_print(ANDROID_LOG_WARN, kTag, "song: no decoder for %s", avcodec_get_name(fmt->streams[index]->codecpar->codec_id));
      break;
    }
    ctx = avcodec_alloc_context3(codec);
    if (!ctx || avcodec_parameters_to_context(ctx, fmt->streams[index]->codecpar) < 0 ||
        avcodec_open2(ctx, codec, nullptr) < 0) {
      break;
    }
    const int rate = ctx->sample_rate;
    if (rate <= 0 || ctx->ch_layout.nb_channels <= 0) break;
    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
    if (swr_alloc_set_opts2(&swr, &stereo, AV_SAMPLE_FMT_S16, rate, &ctx->ch_layout, ctx->sample_fmt, rate, 0, nullptr) < 0 ||
        swr_init(swr) < 0) {
      break;
    }
    f = std::fopen(out.c_str(), "wb");
    if (!f) break;
    // The header, its two sizes filled in once the song is out.
    const unsigned char header[44] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 2, 0,
                                      static_cast<unsigned char>(rate), static_cast<unsigned char>(rate >> 8),
                                      static_cast<unsigned char>(rate >> 16), static_cast<unsigned char>(rate >> 24),
                                      static_cast<unsigned char>(rate * 4), static_cast<unsigned char>((rate * 4) >> 8),
                                      static_cast<unsigned char>((rate * 4) >> 16), static_cast<unsigned char>((rate * 4) >> 24),
                                      4, 0, 16, 0, 'd', 'a', 't', 'a', 0, 0, 0, 0};
    if (std::fwrite(header, 1, sizeof(header), f) != sizeof(header)) break;
    std::vector<std::int16_t> pcm;
    bool write_failed = false;
    // A WAV holds under 4 GB: over six hours of CD sound, far past any song.
    constexpr std::uint64_t kMaxBytes = 0xFFFFFFFFull - 64;
    auto drain = [&]() {
      while (avcodec_receive_frame(ctx, frame) == 0) {
        const int room = swr_get_out_samples(swr, frame->nb_samples);
        if (room > 0 && !write_failed) {
          pcm.resize(static_cast<std::size_t>(room) * 2);
          std::uint8_t* dst[1] = {reinterpret_cast<std::uint8_t*>(pcm.data())};
          const int got = swr_convert(swr, dst, room, const_cast<const std::uint8_t**>(frame->extended_data), frame->nb_samples);
          const std::size_t n = static_cast<std::size_t>(std::max(got, 0)) * 2 * sizeof(std::int16_t);
          if (n > 0 && bytes + n < kMaxBytes) {
            write_failed = std::fwrite(pcm.data(), 1, n, f) != n;
            bytes += n;
          }
        }
        av_frame_unref(frame);
      }
    };
    while (!write_failed && av_read_frame(fmt, pkt) >= 0) {
      if (pkt->stream_index == index) {
        if (avcodec_send_packet(ctx, pkt) == AVERROR(EAGAIN)) {
          drain();
          avcodec_send_packet(ctx, pkt);
        }
        drain();
      }
      av_packet_unref(pkt);
    }
    avcodec_send_packet(ctx, nullptr);
    drain();
    if (write_failed || bytes == 0) break;
    auto put32 = [&](long at, std::uint32_t v) {
      const unsigned char b[4] = {static_cast<unsigned char>(v), static_cast<unsigned char>(v >> 8),
                                  static_cast<unsigned char>(v >> 16), static_cast<unsigned char>(v >> 24)};
      return std::fseek(f, at, SEEK_SET) == 0 && std::fwrite(b, 1, 4, f) == 4;
    };
    ok = put32(4, static_cast<std::uint32_t>(36 + bytes)) && put32(40, static_cast<std::uint32_t>(bytes));
  } while (false);

  if (f && std::fclose(f) != 0) ok = false;
  if (!ok && f) std::remove(out.c_str());
  swr_free(&swr);
  avcodec_free_context(&ctx);
  av_frame_free(&frame);
  av_packet_free(&pkt);
  ps2_media_io::close_input(&fmt);
  return ok;
}

// A picture from the film at path for its cell: the first one decoded a tenth of the way in (at
// most a minute), `width` wide in its shape on screen, as ARGB pixels. Empty when none decodes.
std::vector<std::int32_t> thumbnail(const std::string& path, int width, int& out_w, int& out_h) {
  std::vector<std::int32_t> pixels;
  AVFormatContext* fmt = nullptr;
  if (ps2_media_io::open_input(&fmt, path) < 0) return pixels;
  AVCodecContext* ctx = nullptr;
  AVPacket* pkt = av_packet_alloc();
  AVFrame* frame = av_frame_alloc();
  SwsContext* sws = nullptr;
  do {
    if (!pkt || !frame || avformat_find_stream_info(fmt, nullptr) < 0) break;
    const int index = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (index < 0) break;
    AVStream* stream = fmt->streams[index];
    const AVCodec* codec = avcodec_find_decoder(stream->codecpar->codec_id);
    if (!codec) break;
    ctx = avcodec_alloc_context3(codec);
    if (!ctx || avcodec_parameters_to_context(ctx, stream->codecpar) < 0 || avcodec_open2(ctx, codec, nullptr) < 0) break;
    if (fmt->duration > 0) {
      const std::int64_t at = std::min<std::int64_t>(fmt->duration / 10, 60LL * AV_TIME_BASE);
      const std::int64_t start = fmt->start_time != AV_NOPTS_VALUE ? fmt->start_time : 0;
      if (av_seek_frame(fmt, -1, start + at, AVSEEK_FLAG_BACKWARD) >= 0) avcodec_flush_buffers(ctx);
    }
    bool got = false;
    // A few seconds of the film at most: a file whose pictures will not decode gives up.
    for (int packets = 0; !got && packets < 2000 && av_read_frame(fmt, pkt) >= 0; ++packets) {
      if (pkt->stream_index == index && avcodec_send_packet(ctx, pkt) >= 0) got = avcodec_receive_frame(ctx, frame) == 0;
      av_packet_unref(pkt);
    }
    if (!got) {
      avcodec_send_packet(ctx, nullptr);
      got = avcodec_receive_frame(ctx, frame) == 0;
    }
    if (!got || frame->width <= 0 || frame->height <= 0) break;
    const AVRational sar = av_guess_sample_aspect_ratio(fmt, stream, frame);
    const double shape = static_cast<double>(frame->width) * (sar.num > 0 && sar.den > 0 ? static_cast<double>(sar.num) / sar.den : 1.0) / frame->height;
    out_w = std::max(2, width);
    out_h = std::max(2, static_cast<int>(out_w / std::max(shape, 0.1)));
    sws = sws_getContext(frame->width, frame->height, static_cast<AVPixelFormat>(frame->format), out_w, out_h, AV_PIX_FMT_BGRA,
                         SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (!sws) break;
    // BGRA bytes are ARGB ints on a little-endian CPU: Android's Bitmap takes them as they are.
    pixels.assign(static_cast<std::size_t>(out_w) * out_h, 0);
    std::uint8_t* dst[4] = {reinterpret_cast<std::uint8_t*>(pixels.data()), nullptr, nullptr, nullptr};
    int stride[4] = {out_w * 4, 0, 0, 0};
    if (sws_scale(sws, frame->data, frame->linesize, 0, frame->height, dst, stride) <= 0) pixels.clear();
  } while (false);
  sws_freeContext(sws);
  avcodec_free_context(&ctx);
  av_frame_free(&frame);
  av_packet_free(&pkt);
  ps2_media_io::close_input(&fmt);
  return pixels;
}

// How many sound streams FFmpeg finds in the film at path, -1 when it cannot read it. Android's own
// reader leaves out a sound stream it has no decoder for (DTS in a Matroska file), and the film then
// plays without a sound: the DVD player asks this as well before giving a film to Android's player.
int audio_streams(const std::string& path) {
  AVFormatContext* fmt = nullptr;
  if (ps2_media_io::open_input(&fmt, path) < 0) return -1;
  int n = -1;
  if (avformat_find_stream_info(fmt, nullptr) >= 0) {
    n = 0;
    for (unsigned i = 0; i < fmt->nb_streams; ++i) {
      if (fmt->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) ++n;
    }
  }
  ps2_media_io::close_input(&fmt);
  return n;
}

// A song's own title and track number ("" where its tags have none), for the songs only FFmpeg reads
// (WMA, AIFF), as "title\0track" in UTF-8: the CD Player lists them by these as Android's own reader
// gives them for the rest.
std::string tags(const std::string& path) {
  AVFormatContext* fmt = nullptr;
  if (ps2_media_io::open_input(&fmt, path) < 0) return {};
  auto tag = [&](const AVDictionary* d, const char* key) {
    const AVDictionaryEntry* e = av_dict_get(d, key, nullptr, 0);
    return e != nullptr ? std::string(e->value) : std::string();
  };
  std::string title = tag(fmt->metadata, "title");
  std::string track = tag(fmt->metadata, "track");
  // Some containers keep their tags on the sound stream rather than the file.
  for (unsigned i = 0; i < fmt->nb_streams && (title.empty() || track.empty()); ++i) {
    if (fmt->streams[i]->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) continue;
    if (title.empty()) title = tag(fmt->streams[i]->metadata, "title");
    if (track.empty()) track = tag(fmt->streams[i]->metadata, "track");
  }
  ps2_media_io::close_input(&fmt);
  return title + std::string(1, '\0') + track;
}

std::string text(JNIEnv* env, jstring s) {
  if (s == nullptr) return {};
  const char* c = env->GetStringUTFChars(s, nullptr);
  std::string out = c != nullptr ? c : "";
  if (c != nullptr) env->ReleaseStringUTFChars(s, c);
  return out;
}

}  // namespace

extern "C" {

JNIEXPORT jboolean JNICALL Java_com_armsx2_ui_ps2_Ps2FFmpeg_nativeDecodeSong(JNIEnv* env, jclass, jstring in, jstring out) {
  return decode_song(text(env, in), text(env, out)) ? JNI_TRUE : JNI_FALSE;
}

// Bytes rather than a String: tags may hold characters JNI's modified UTF-8 cannot carry.
JNIEXPORT jbyteArray JNICALL Java_com_armsx2_ui_ps2_Ps2FFmpeg_nativeTags(JNIEnv* env, jclass, jstring path) {
  const std::string t = tags(text(env, path));
  if (t.empty()) return nullptr;
  jbyteArray out = env->NewByteArray(static_cast<jsize>(t.size()));
  if (out != nullptr) env->SetByteArrayRegion(out, 0, static_cast<jsize>(t.size()), reinterpret_cast<const jbyte*>(t.data()));
  return out;
}

JNIEXPORT jint JNICALL Java_com_armsx2_ui_ps2_Ps2FFmpeg_nativeAudioStreams(JNIEnv* env, jclass, jstring path) {
  return static_cast<jint>(audio_streams(text(env, path)));
}

// The picture as [width, height, pixels...], or null.
JNIEXPORT jintArray JNICALL Java_com_armsx2_ui_ps2_Ps2FFmpeg_nativeThumbnail(JNIEnv* env, jclass, jstring path, jint width) {
  int w = 0, h = 0;
  const std::vector<std::int32_t> pixels = thumbnail(text(env, path), width, w, h);
  if (pixels.empty()) return nullptr;
  jintArray out = env->NewIntArray(static_cast<jsize>(pixels.size() + 2));
  if (out == nullptr) return nullptr;
  const jint size[2] = {w, h};
  env->SetIntArrayRegion(out, 0, 2, size);
  env->SetIntArrayRegion(out, 2, static_cast<jsize>(pixels.size()), reinterpret_cast<const jint*>(pixels.data()));
  return out;
}

}  // extern "C"
