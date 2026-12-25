# FFmpeg for PS2 Mode's CD Player and DVD player and nothing else: see build-ffmpeg.sh for what it
# plays and how it is built.
#
# Built at configure time from FFmpeg's pinned release, once for each SDK, into the repository's
# ignored .cache folder, keyed on the build script, as Android's is.
#
# OPTIONAL, like librashader: where it cannot be built (no network for the first download)
# ARMSX2_HAVE_FFMPEG stays off and the players list only what iOS plays. Builds that must not carry
# it pass -DARMSX2_DISABLE_FFMPEG=ON; one without PS2 Mode never does.

set(ARMSX2_HAVE_FFMPEG OFF PARENT_SCOPE)
if(ARMSX2_DISABLE_FFMPEG OR NOT ARMSX2_PS2_MODE OR ARMSX2_MAC_CATALYST)
	message(STATUS "ffmpeg: not in this build")
	return()
endif()

set(_ff_script "${CMAKE_CURRENT_SOURCE_DIR}/build-ffmpeg.sh")
file(SHA1 "${_ff_script}" _ff_hash)
string(SUBSTRING "${_ff_hash}" 0 10 _ff_hash)
set(_ff_cache "${ARMSX2_ROOT}/.cache/ffmpeg-ios")
# Its licence is the last file put there, so a build stopped halfway is not taken for a whole one.
set(FFMPEG_PATH "${_ff_cache}/${ARMSX2_OSX_SDK}-${CMAKE_OSX_DEPLOYMENT_TARGET}-${_ff_hash}")

if(NOT EXISTS "${FFMPEG_PATH}/COPYING.LGPLv2.1")
	file(MAKE_DIRECTORY "${_ff_cache}")
	# Builds configured side by side build it once: the second waits for the first, then finds it.
	file(LOCK "${_ff_cache}/build.lock" GUARD FILE TIMEOUT 3600 RESULT_VARIABLE _ff_lock)
	if(NOT EXISTS "${FFMPEG_PATH}/COPYING.LGPLv2.1")
		message(STATUS "ffmpeg: building for ${ARMSX2_OSX_SDK} (once, a few minutes)")
		execute_process(COMMAND "${_ff_script}" ${ARMSX2_OSX_SDK} ${CMAKE_OSX_DEPLOYMENT_TARGET} "${FFMPEG_PATH}"
			OUTPUT_FILE "${FFMPEG_PATH}.log" ERROR_FILE "${FFMPEG_PATH}.log" RESULT_VARIABLE _ff_result)
	endif()
	file(LOCK "${_ff_cache}/build.lock" RELEASE)
endif()
if(NOT EXISTS "${FFMPEG_PATH}/COPYING.LGPLv2.1")
	message(WARNING "ffmpeg: build-ffmpeg.sh failed (${_ff_result}), see ${FFMPEG_PATH}.log -> PS2 Mode's extra media formats DISABLED")
	return()
endif()

add_library(ps2_ffmpeg INTERFACE)
target_include_directories(ps2_ffmpeg INTERFACE "${FFMPEG_PATH}/include")
# In the order the static libraries need each other.
foreach(_ff_lib avformat avcodec swscale swresample avutil)
	target_link_libraries(ps2_ffmpeg INTERFACE "${FFMPEG_PATH}/lib/lib${_ff_lib}.a")
endforeach()
set(ARMSX2_HAVE_FFMPEG ON PARENT_SCOPE)
# The app shows it under Licenses.
set(ARMSX2_FFMPEG_LICENSE "${CMAKE_CURRENT_BINARY_DIR}/LGPL.txt" PARENT_SCOPE)
configure_file("${FFMPEG_PATH}/COPYING.LGPLv2.1" "${CMAKE_CURRENT_BINARY_DIR}/LGPL.txt" COPYONLY)
message(STATUS "ffmpeg: ${FFMPEG_PATH}")
