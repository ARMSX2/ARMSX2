#!/usr/bin/env bash
# FFmpeg for PS2 Mode's CD Player and DVD player, and nothing else: it plays what iOS itself does
# not (MKV, WebM, AVI, DivX, Xvid, WMV, VOB, films with DTS or TrueHD sound; WMA and Ogg songs).
# The core links none of it, and a build without PS2 Mode carries none of it.
#
# The same release as Android's build (platforms/android/app/src/main/cpp/3rdparty/ffmpeg), with
# only the demuxers, decoders and parsers the players use: Android's, and the pictures of MKV and
# WebM films, which Android's own player decodes. LGPL 2.1 or later: --enable-gpl and
# --enable-nonfree stay off.
#
# Usage: build-ffmpeg.sh <iphoneos|iphonesimulator> <lowest iOS> <install prefix>
# The source is kept beside the prefix, so the second SDK does not download it again.

set -euo pipefail

VERSION=8.1.1
SHA512=e858e92e5eb08d562302cde371af55917df6e1fe53994e18462a3c929a40ede1828c2bd53c2a7d65a2cfd791782ead3cd94efb2def904f49cb5dd8ab5cd4256f
URL="https://github.com/ffmpeg/ffmpeg/archive/n${VERSION}.tar.gz"

SDK="${1:?usage: build-ffmpeg.sh <sdk> <lowest iOS> <install prefix>}"
LOWEST="${2:?usage: build-ffmpeg.sh <sdk> <lowest iOS> <install prefix>}"
PREFIX="${3:?usage: build-ffmpeg.sh <sdk> <lowest iOS> <install prefix>}"

case "$SDK" in
	iphoneos) TARGET="arm64-apple-ios${LOWEST}" ;;
	iphonesimulator) TARGET="arm64-apple-ios${LOWEST}-simulator" ;;
	*) echo "build-ffmpeg.sh: no FFmpeg for the SDK '$SDK'" >&2; exit 1 ;;
esac
# Run through xcrun, which finds the SDK too: Xcode's own path may have a space, which configure would split.
tool() { echo "xcrun --sdk $SDK $1"; }

TARBALL="$(dirname "$PREFIX")/ffmpeg-n${VERSION}.tar.gz"
matches() { [ -f "$TARBALL" ] && [ "$(shasum -a 512 "$TARBALL" | cut -d' ' -f1)" = "$SHA512" ]; }
if ! matches; then
	echo "build-ffmpeg.sh: downloading ffmpeg ${VERSION}"
	curl -fL --retry 3 -o "$TARBALL" "$URL"
	matches || { echo "build-ffmpeg.sh: SHA512 mismatch for $URL" >&2; rm -f "$TARBALL"; exit 1; }
fi

WORK="${PREFIX}.work"
rm -rf "$WORK"
mkdir -p "$WORK"
tar -xzf "$TARBALL" -C "$WORK" --strip-components=1

enable() { local kind="$1" name; shift; for name in "$@"; do COMPONENTS+=("--enable-$kind=$name"); done; }
COMPONENTS=(--disable-everything --disable-network)
enable protocol file
enable demuxer avi asf matroska mov mpegps mpegts mpegvideo aiff wav mp3 aac flac ogg
enable decoder mpeg4 msmpeg4v1 msmpeg4v2 msmpeg4v3 h263 h264 mpeg1video mpeg2video mjpeg wmv1 wmv2 wmv3 vc1 hevc vp8 vp9
enable decoder aac aac_latm mp2 mp3 ac3 eac3 dca truehd mlp alac flac vorbis opus wmav1 wmav2 wmapro
enable decoder pcm_s16le pcm_s16be pcm_s24le pcm_s24be pcm_s32le pcm_s32be pcm_f32le pcm_f32be pcm_f64le pcm_f64be
enable decoder pcm_u8 pcm_s8 pcm_alaw pcm_mulaw pcm_dvd pcm_bluray adpcm_ima_qt adpcm_ima_wav adpcm_ms
enable parser mpeg4video h263 h264 mpegvideo mjpeg vc1 hevc vp8 vp9
enable parser aac aac_latm mpegaudio ac3 dca mlp flac vorbis opus

cd "$WORK"
FLAGS="-target $TARGET"
./configure \
	--prefix="$PREFIX" \
	--target-os=darwin --arch=arm64 --enable-cross-compile \
	--cc="$(tool clang)" --cxx="$(tool clang++)" --ar="$(tool ar)" --nm="$(tool nm)" --ranlib="$(tool ranlib)" --strip="$(tool strip)" \
	--pkg-config=false \
	--extra-cflags="$FLAGS -fvisibility=hidden" --extra-ldflags="$FLAGS" \
	--enable-static --disable-shared --enable-pic \
	--disable-programs --disable-doc --disable-debug \
	--disable-avdevice --disable-avfilter --disable-autodetect \
	"${COMPONENTS[@]}"

make -j"${JOBS:-$(sysctl -n hw.ncpu)}"
rm -rf "$PREFIX"
make install
cp COPYING.LGPLv2.1 "$PREFIX/"

cd /
rm -rf "$WORK"
echo "build-ffmpeg.sh: installed ffmpeg ${VERSION} for $TARGET to $PREFIX"
