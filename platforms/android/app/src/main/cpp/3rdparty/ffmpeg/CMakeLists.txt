# FFmpeg for PS2 Mode's CD Player and DVD player (libps2media.so) and nothing else. The core links
# none of it: see build-ffmpeg.sh for what it plays and how it is built.
#
# Built at configure time from FFmpeg's pinned release, once for every variant (it targets the
# lowest API level any of them runs on and picks CPU features at run time), into the repository's
# ignored .cache folder, keyed on the build script: changing how it is built builds it again,
# instead of linking what the old recipe made.
#
# OPTIONAL, like librashader: where it cannot be built (no network for the first download, no
# make or bash, an ABI the script does not build) ARMSX2_HAVE_FFMPEG stays off, libps2media.so is
# left out, and the players list only what Android's own player plays. Builds that must not carry
# it pass -DARMSX2_DISABLE_FFMPEG=ON.

set(FFMPEG_VERSION 8.1.1)

if(ARMSX2_DISABLE_FFMPEG)
	message(STATUS "ffmpeg: explicitly disabled (ARMSX2_DISABLE_FFMPEG)")
	set(ARMSX2_HAVE_FFMPEG OFF PARENT_SCOPE)
	return()
endif()

if(NOT ANDROID_ABI STREQUAL "arm64-v8a")
	message(STATUS "ffmpeg: build-ffmpeg.sh builds arm64-v8a only, not '${ANDROID_ABI}' -> "
	               "PS2 Mode's extra media formats DISABLED")
	set(ARMSX2_HAVE_FFMPEG OFF PARENT_SCOPE)
	return()
endif()

find_program(FFMPEG_BASH bash)
find_program(FFMPEG_MAKE make)
if(NOT FFMPEG_BASH OR NOT FFMPEG_MAKE)
	message(STATUS "ffmpeg: bash or make not found -> PS2 Mode's extra media formats DISABLED")
	set(ARMSX2_HAVE_FFMPEG OFF PARENT_SCOPE)
	return()
endif()

set(_ff_script "${CMAKE_CURRENT_SOURCE_DIR}/build-ffmpeg.sh")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_ff_script}")
file(SHA1 "${_ff_script}" _ff_hash)
string(SUBSTRING "${_ff_hash}" 0 10 _ff_hash)
set(_ff_cache "${ARMSX2_ROOT}/.cache/ffmpeg-android")
set(FFMPEG_PATH "${_ff_cache}/${FFMPEG_VERSION}-${ANDROID_ABI}-${_ff_hash}")

if(NOT EXISTS "${FFMPEG_PATH}/lib/libavcodec.a")
	file(MAKE_DIRECTORY "${_ff_cache}")
	# Variants configured side by side build it once: the second waits for the first, then finds it.
	file(LOCK "${_ff_cache}/build.lock" GUARD FILE TIMEOUT 3600 RESULT_VARIABLE _ff_lock)
	if(NOT EXISTS "${FFMPEG_PATH}/lib/libavcodec.a")
		message(STATUS "ffmpeg: building ${FFMPEG_VERSION} for ${ANDROID_ABI} (once, a few minutes)")
		execute_process(
			COMMAND "${FFMPEG_BASH}" "${_ff_script}" "${ANDROID_NDK}" "${FFMPEG_PATH}"
			RESULT_VARIABLE _ff_result
		)
	endif()
	file(LOCK "${_ff_cache}/build.lock" RELEASE)
endif()

if(NOT EXISTS "${FFMPEG_PATH}/lib/libavcodec.a")
	message(WARNING "ffmpeg: build-ffmpeg.sh failed (${_ff_result}) -> PS2 Mode's extra media formats DISABLED")
	set(ARMSX2_HAVE_FFMPEG OFF PARENT_SCOPE)
	return()
endif()

foreach(_ff_lib avformat avcodec swscale swresample avutil)
	add_library(ffmpeg::${_ff_lib} STATIC IMPORTED GLOBAL)
	set_target_properties(ffmpeg::${_ff_lib} PROPERTIES
		IMPORTED_LOCATION "${FFMPEG_PATH}/lib/lib${_ff_lib}.a"
		INTERFACE_INCLUDE_DIRECTORIES "${FFMPEG_PATH}/include")
endforeach()

# In the order the static libraries need each other.
add_library(ps2_ffmpeg INTERFACE)
target_link_libraries(ps2_ffmpeg INTERFACE
	ffmpeg::avformat ffmpeg::avcodec ffmpeg::swscale ffmpeg::swresample ffmpeg::avutil m)

set(ARMSX2_HAVE_FFMPEG ON PARENT_SCOPE)
message(STATUS "ffmpeg: ${FFMPEG_PATH}")
