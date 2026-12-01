#!/usr/bin/env bash
# FFmpeg for PS2 Mode's CD Player and DVD player, and nothing else: it plays what Android's own
# player cannot (AVI, DivX, Xvid, WMV, VOB, films with AC3, DTS or TrueHD sound; ALAC, AIFF and WMA
# songs) and links into libps2media.so alone. The core has had no FFmpeg since video capture went
# (f06e144f57), and this does not bring it back there.
#
# Built from FFmpeg's own release (the version and SHA512 below) with only the demuxers, decoders
# and parsers those players use: static, NEON on, CPU features picked at run time, for the lowest
# API level any variant runs on, so one build serves every variant. Ported from ARMSX3's
# android/build-ffmpeg.sh (same version and flags; its own component list).
#
# Usage: build-ffmpeg.sh <ndk dir> <install prefix>
# Environment: FFMPEG_API (default 26, ARMSX2's lowest minSdk), JOBS.

set -euo pipefail

VERSION=8.1.1
SHA512=e858e92e5eb08d562302cde371af55917df6e1fe53994e18462a3c929a40ede1828c2bd53c2a7d65a2cfd791782ead3cd94efb2def904f49cb5dd8ab5cd4256f
URL="https://github.com/ffmpeg/ffmpeg/archive/n${VERSION}.tar.gz"

NDK="${1:?usage: build-ffmpeg.sh <ndk dir> <install prefix>}"
PREFIX="${2:?usage: build-ffmpeg.sh <ndk dir> <install prefix>}"
API="${FFMPEG_API:-26}"
JOBS="${JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || nproc)}"

case "$(uname -s)" in
	Darwin) HOST_TAG=darwin-x86_64 ;;
	Linux) HOST_TAG=linux-x86_64 ;;
	*) echo "build-ffmpeg.sh: unsupported host $(uname -s)" >&2; exit 1 ;;
esac
TC="$NDK/toolchains/llvm/prebuilt/$HOST_TAG"
CC="$TC/bin/aarch64-linux-android${API}-clang"
CXX="$TC/bin/aarch64-linux-android${API}-clang++"
[ -x "$CC" ] || { echo "build-ffmpeg.sh: no compiler at $CC" >&2; exit 1; }

WORK="${PREFIX}.work"
rm -rf "$WORK"
mkdir -p "$WORK"

TARBALL="$WORK/ffmpeg-n${VERSION}.tar.gz"
echo "build-ffmpeg.sh: downloading ffmpeg ${VERSION}"
curl -fL --retry 3 -o "$TARBALL" "$URL"
GOT=$(shasum -a 512 "$TARBALL" | cut -d' ' -f1)
if [ "$GOT" != "$SHA512" ]; then
	echo "build-ffmpeg.sh: SHA512 mismatch for $URL" >&2
	echo "  expected $SHA512" >&2
	echo "  got      $GOT" >&2
	exit 1
fi

mkdir -p "$WORK/src"
tar -xzf "$TARBALL" -C "$WORK/src" --strip-components=1

COMPONENTS=(
	--disable-everything --disable-network
	--enable-protocol=file
	# Containers: the films' (AVI, WMV/ASF, Matroska, MP4/MOV, program and transport streams, raw
	# MPEG video) and the songs' (AIFF, WAV, MP3, AAC, FLAC, Ogg; ALAC comes in an M4A).
	--enable-demuxer=avi --enable-demuxer=asf --enable-demuxer=matroska --enable-demuxer=mov
	--enable-demuxer=mpegps --enable-demuxer=mpegts --enable-demuxer=mpegvideo
	--enable-demuxer=aiff --enable-demuxer=wav --enable-demuxer=mp3 --enable-demuxer=aac
	--enable-demuxer=flac --enable-demuxer=ogg
	# Pictures: DivX and Xvid (MPEG-4 Part 2), DivX 3 and H.263, H.264 out of an AVI, MPEG-1 and
	# MPEG-2 (VOB, MPG), Motion JPEG, Windows Media Video 7, 8 and 9.
	--enable-decoder=mpeg4 --enable-decoder=msmpeg4v1 --enable-decoder=msmpeg4v2 --enable-decoder=msmpeg4v3
	--enable-decoder=h263 --enable-decoder=h264 --enable-decoder=mpeg1video --enable-decoder=mpeg2video
	--enable-decoder=mjpeg --enable-decoder=wmv1 --enable-decoder=wmv2 --enable-decoder=wmv3 --enable-decoder=vc1
	# Sound: what films carry that most phones have no decoder for (AC3, E-AC3, DTS, TrueHD, MPEG
	# layer II, DVD and Blu-ray LPCM), and the songs' (ALAC, WMA, AIFF's big-endian PCM and the rest).
	--enable-decoder=aac --enable-decoder=aac_latm --enable-decoder=mp2 --enable-decoder=mp3
	--enable-decoder=ac3 --enable-decoder=eac3 --enable-decoder=dca --enable-decoder=truehd --enable-decoder=mlp
	--enable-decoder=alac --enable-decoder=flac --enable-decoder=vorbis --enable-decoder=opus
	--enable-decoder=wmav1 --enable-decoder=wmav2 --enable-decoder=wmapro
	--enable-decoder=pcm_s16le --enable-decoder=pcm_s16be --enable-decoder=pcm_s24le --enable-decoder=pcm_s24be
	--enable-decoder=pcm_s32le --enable-decoder=pcm_s32be --enable-decoder=pcm_f32le --enable-decoder=pcm_f32be
	--enable-decoder=pcm_f64le --enable-decoder=pcm_f64be --enable-decoder=pcm_u8 --enable-decoder=pcm_s8
	--enable-decoder=pcm_alaw --enable-decoder=pcm_mulaw --enable-decoder=pcm_dvd --enable-decoder=pcm_bluray
	--enable-decoder=adpcm_ima_qt --enable-decoder=adpcm_ima_wav --enable-decoder=adpcm_ms
	--enable-parser=mpeg4video --enable-parser=h263 --enable-parser=h264 --enable-parser=mpegvideo
	--enable-parser=mjpeg --enable-parser=vc1 --enable-parser=aac --enable-parser=aac_latm
	--enable-parser=mpegaudio --enable-parser=ac3 --enable-parser=dca --enable-parser=mlp
	--enable-parser=flac --enable-parser=vorbis --enable-parser=opus
)

# -fvisibility=hidden: these static libraries end up inside a shared library, where a
# default-visibility symbol can be interposed, and lld refuses the PC-relative addressing FFmpeg's
# NEON code uses on its own tables (ff_tx_tab_*) for any symbol that could be.
cd "$WORK/src"
./configure \
	--prefix="$PREFIX" \
	--target-os=android --arch=aarch64 --enable-cross-compile \
	--cc="$CC" --cxx="$CXX" \
	--ar="$TC/bin/llvm-ar" --nm="$TC/bin/llvm-nm" --ranlib="$TC/bin/llvm-ranlib" --strip="$TC/bin/llvm-strip" \
	--pkg-config=false \
	--enable-static --disable-shared --enable-pic \
	--disable-programs --disable-doc --disable-debug \
	--disable-avdevice --disable-avfilter \
	--enable-runtime-cpudetect --disable-autodetect \
	--extra-cflags="-fvisibility=hidden -ffunction-sections -fdata-sections" \
	"${COMPONENTS[@]}"

make -j"$JOBS"
rm -rf "$PREFIX"
make install

# What was built, for anyone wondering later which FFmpeg an APK carries.
{
	echo "ffmpeg ${VERSION} (${URL}, sha512 ${SHA512})"
	echo "api ${API}, ndk $(basename "$NDK")"
	grep -m1 FFMPEG_CONFIGURATION config.h
} > "$PREFIX/BUILDINFO"

cd /
rm -rf "$WORK"
echo "build-ffmpeg.sh: installed ffmpeg ${VERSION} to $PREFIX"
