# ARMSX2 Android native build.
#
# This is a THIN entry point: it builds the single shared PCSX2 core that lives
# at the repository root (../../../../../../{common,pcsx2,3rdparty}) and layers
# the Android JNI shared library (emucore) plus Android-only dependencies
# (adrenotools) on top. The core is NO LONGER vendored under this directory.
#
# NOTE: This wiring is structurally correct but has NOT been compiled against a
# real Android NDK yet. Expect to iterate on include paths / 3rdparty sourcing
# (root 3rdparty vs the Android-vendored 3rdparty in this folder) via CI.

cmake_minimum_required(VERSION 3.16...3.25)

cmake_policy(SET CMP0069 NEW)
set(CMAKE_POLICY_DEFAULT_CMP0069 NEW)

project(ARMSX2Android C CXX)

# Absolute path to the repository root (the single source of truth for the core).
get_filename_component(ARMSX2_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../.." ABSOLUTE)

# Use the Android-aware cmake modules vendored beside this entry point (copies of
# the known-good v7-clean modules: Pcsx2Utils has the ANDROID branch, BuildParameters
# cross-compiles to aarch64 + consumes the page-size arg, SearchForStuff sources the
# vendored 3rdparty instead of desktop find_package). The root cmake/ modules are
# desktop-only and FATAL on Android. Fold these back into root as a later unify pass.
set(CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# Android is a non-desktop frontend: no Qt UI.
set(ENABLE_QT_UI OFF CACHE BOOL "" FORCE)

# This build has libadrenotools (added below), so the custom Vulkan driver
# splice in VKLoader.cpp is compiled in. Other Android builds - the libretro
# core the buildbot makes - do not.
set(ARMSX2_USE_ADRENOTOOLS ON CACHE BOOL "" FORCE)

# Same for the Oboe audio backend: SearchForStuff below adds the vendored
# 3rdparty/oboe, and this is the only build that has it.
set(ARMSX2_USE_OBOE ON CACHE BOOL "" FORCE)

# This build vendors shaderc (3rdparty/shaderc) and links the `shaderc` target;
# pcsx2/CMakeLists.txt leaves Shaderc::shaderc_shared alone when it sees this.
#
# Belt-and-braces, not load-bearing: this build's SearchForStuff only calls
# find_package(Shaderc) in its "upstream desktop, not used by ARMSX2" branch, so
# Shaderc::shaderc_shared is never created here and the TARGET test over there
# already excludes us. It earns its keep the day this build's shaderc sourcing
# changes - which is the day the two copies could otherwise both be linked, and
# a duplicate-symbol pile is a poor way to find that out.
set(ARMSX2_USE_BUNDLED_SHADERC ON CACHE BOOL "" FORCE)

# The core's common/ and pcsx2/ CMakeLists guard on this sentinel (it is normally
# set by the desktop top-level CMakeLists.txt, which the Android build bypasses).
set(TOP_CMAKE_WAS_SOURCED TRUE)

# The core's common/ and pcsx2/ CMakeLists guard on this sentinel (it is normally
# set by the desktop top-level CMakeLists.txt, which the Android build bypasses).
set(TOP_CMAKE_WAS_SOURCED TRUE)

include(Pcsx2Utils)
check_no_parenthesis_in_path()
detect_operating_system()
detect_compiler()

include(BuildParameters)
include(SearchForStuff)

get_git_version_info()
write_svnrev_h()

# Build the shared core from the repository root. Each add_subdirectory needs an
# explicit binary dir because the source dirs live outside this tree.
# NOTE: the individual 3rdparty libs are pulled in by SearchForStuff (above),
# relative to this cpp dir's vendored 3rdparty/. Root 3rdparty/ has no aggregate
# CMakeLists, so add_subdirectory'ing it would FATAL; do not re-add it here.
add_subdirectory("${ARMSX2_ROOT}/common"   "${CMAKE_BINARY_DIR}/common")
# Header-only libretro API definitions (INTERFACE target `libretro-headers`,
# not vendored under this dir's 3rdparty/): pcsx2's Vulkan GS source list
# includes VKLibretro.cpp unconditionally (runtime-gated outside the libretro
# frontend), and it needs libretro_vulkan.h. Must exist before pcsx2 below —
# CMake silently treats an unknown target name in target_link_libraries as a
# raw linker flag, so a missing definition surfaces only as a compile error.
add_subdirectory("${ARMSX2_ROOT}/3rdparty/libretro" "${CMAKE_BINARY_DIR}/3rdparty/libretro")
add_subdirectory("${ARMSX2_ROOT}/pcsx2"    "${CMAKE_BINARY_DIR}/pcsx2")

# Android-only 3rdparty: libadrenotools (custom Vulkan ICD loading for Adreno).
# Provides the static `adrenotools` lib linked into emucore plus runtime hook
# .so's shipped in the apk's lib/<abi>/.

# ---------------------------------------------------------------------------
# Flurry -> libflurry.so
#
# Calum Robinson's Flurry screensaver (2002), offered as a live library background. Its own
# target rather than folded into the core for two reasons: it is BSD-3-clause next to GPL code
# and that boundary should be visible, and it is plain C from 2002 that wants none of the C++20
# the emulator is built with.
#
# gl_compat.c answers the GL 1.x calls the sources make — client-side vertex arrays, a
# fixed-function ortho and GL_QUADS — with a GLES2 shader, so the renderer itself stays
# unmodified. See its header for what is and is not emulated.
#
# Ported from ARMSX3, where it already ships. Unconditional: it is ~100 KB of C with no
# dependency beyond GLES2, and the feature is off by default at the UI level.
# ---------------------------------------------------------------------------
add_library(flurry SHARED
    flurry/flurry_jni.c
    flurry/gl_compat.c
    flurry/flurry.c
    flurry/flurry-smoke.c
    flurry/flurry-spark.c
    flurry/flurry-star.c
    flurry/flurry-texture.c
)

target_include_directories(flurry PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/flurry)
set_target_properties(flurry PROPERTIES C_STANDARD 99)

# -ffast-math: a particle simulation judged by eye, running thousands of sqrt per frame.
# Upstream shipped hand-written frsqrte paths for exactly this reason.
target_compile_options(flurry PRIVATE -O2 -ffast-math -Wall -Wno-unused-parameter)
target_link_libraries(flurry log GLESv2 m)


# ---------------------------------------------------------------------------
# Really Slick Screensavers -> libsavers.so
#
# Terry Welsh's savers (GPL-2.0-or-later), compiled against a GLES2 shim rather than rewritten.
# The saver sources are BYTE-IDENTICAL to upstream: they are built with RS_XSCREENSAVER, which
# selects their platform-neutral path, and everything that path expects is answered by
# compat/. That keeps them re-pullable and keeps them recognisably his code.
#
# Separate from the flurry target because these are C++ and Flurry is C99, and because Flurry's
# shim is a different, smaller one. If a saver ever needs Flurry's, the two can merge.

add_library(savers SHARED
    savers/savers_jni.cpp
    savers/savers_platform.cpp
    savers/gl1.c

    # Each saver is compiled through a *_unit.cpp that wraps it in a namespace: they all
    # declare the same globals (draw, idleProc, cleanUp, readyToDraw) because each was built
    # as its own executable, and two in one .so collide at link time.
    savers/flux/flux_unit.cpp
    savers/flux/flux_port.cpp
    savers/plasma/plasma_unit.cpp
    savers/plasma/plasma_port.cpp
    savers/solarwinds/solarwinds_unit.cpp
    savers/solarwinds/solarwinds_port.cpp

    # Hyperspace. extensions.cpp is deliberately NOT built: it is the WIN32/GLX loader for the
    # ARB shader path, and the port takes the non-shader path instead. The entry points it
    # would have resolved are declared in compat/arb_shaders.h and defined in savers_platform.
    savers/hyperspace/unit_causticTextures.cpp
    savers/hyperspace/unit_flare.cpp
    savers/hyperspace/unit_goo.cpp
    savers/hyperspace/unit_hyperspace.cpp
    savers/hyperspace/unit_splinePath.cpp
    savers/hyperspace/unit_starBurst.cpp
    savers/hyperspace/unit_stretchedParticle.cpp
    savers/hyperspace/unit_tunnel.cpp
    savers/hyperspace/unit_wavyNormalCubeMaps.cpp
    savers/hyperspace/hyperspace_port.cpp

    savers/lattice/lattice_unit.cpp
    savers/lattice/lattice_port.cpp

    # Skyrocket. soundEngine.cpp is NOT built and its ~7MB of samples are not shipped: upstream
    # drives OpenAL, the port runs with dSound = 0, and soundEngine.h is a stub.
    savers/skyrocket/unit_flare.cpp
    savers/skyrocket/unit_particle.cpp
    savers/skyrocket/unit_shockwave.cpp
    savers/skyrocket/unit_skyrocket.cpp
    savers/skyrocket/unit_smoke.cpp
    savers/skyrocket/unit_world.cpp
    savers/skyrocket/skyrocket_port.cpp

    savers/rslibs/rsMath/rsVec.cpp
    savers/rslibs/rsMath/rsVec4.cpp
    savers/rslibs/rsMath/rsMatrix.cpp
    savers/rslibs/rsMath/rsQuat.cpp
    savers/rslibs/Rgbhsl/Rgbhsl.cpp

    # Implicit surfaces: Hyperspace's "goo" is a marching-cubes isosurface.
    savers/rslibs/Implicit/impSurface.cpp
    savers/rslibs/Implicit/impCubeVolume.cpp
    savers/rslibs/Implicit/impCubeTables.cpp
    savers/rslibs/Implicit/impShape.cpp
    savers/rslibs/Implicit/impSphere.cpp
    savers/rslibs/Implicit/impCapsule.cpp
    savers/rslibs/Implicit/impEllipsoid.cpp
    savers/rslibs/Implicit/impHexahedron.cpp
    savers/rslibs/Implicit/impRoundedHexahedron.cpp
    savers/rslibs/Implicit/impKnot.cpp
    savers/rslibs/Implicit/impTorus.cpp

)

target_include_directories(savers PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/savers
    ${CMAKE_CURRENT_SOURCE_DIR}/savers/compat
    ${CMAKE_CURRENT_SOURCE_DIR}/savers/rslibs
    ${CMAKE_CURRENT_SOURCE_DIR}/savers/flux
    ${CMAKE_CURRENT_SOURCE_DIR}/savers/plasma
    ${CMAKE_CURRENT_SOURCE_DIR}/savers/solarwinds
    ${CMAKE_CURRENT_SOURCE_DIR}/savers/hyperspace
    ${CMAKE_CURRENT_SOURCE_DIR}/savers/lattice
    ${CMAKE_CURRENT_SOURCE_DIR}/savers/skyrocket
)

# RS_XSCREENSAVER picks the savers' platform-neutral path. Without it they compile their Win32
# shell and nothing links.
target_compile_definitions(savers PRIVATE RS_XSCREENSAVER)
set_target_properties(savers PROPERTIES C_STANDARD 99 CXX_STANDARD 17)

# -ffast-math for the same reason as Flurry: particle simulation judged entirely by eye.
# -Wno-missing-braces: Welsh's code initialises nested aggregates without inner braces
# throughout, which -Wall diagnoses once per site per TU -- ~5 MILLION lines and an 842 MB
# build log, which is how it was found. These sources are upstream and are not ours to
# restyle, so the diagnostic has nothing to tell us. Purely a diagnostic flag: no codegen
# difference.
target_compile_options(savers PRIVATE -O2 -ffast-math -Wall -Wno-unused-parameter -Wno-missing-braces)
target_link_libraries(savers log GLESv2 m)



add_subdirectory(3rdparty/adrenotools)

# miniupnpc, for remote play's online hosting: asks the host's router to open the stream's port
# (remote_play_upnp.cpp). The static library only: the Android Gradle plugin packages every shared
# library and builds every executable it finds, so the samples, tests and shared build stay off.
set(UPNPC_BUILD_STATIC ON)
set(UPNPC_BUILD_SHARED OFF)
set(UPNPC_BUILD_TESTS OFF)
set(UPNPC_BUILD_SAMPLE OFF)
set(UPNPC_NO_INSTALL ON)
add_subdirectory(3rdparty/miniupnpc EXCLUDE_FROM_ALL)

# pcsx2-gsrunner as an on-demand NDK executable for adb-shell replay runs on Android
# devices. EXCLUDE_FROM_ALL keeps every APK build unchanged; build it explicitly with
# --target pcsx2-gsrunner.
add_subdirectory("${ARMSX2_ROOT}/pcsx2-gsrunner" "${CMAKE_BINARY_DIR}/pcsx2-gsrunner" EXCLUDE_FROM_ALL)

# armsx2-driverdiag, the driver report as an adb-shell tool. Behind an option, not only
# EXCLUDE_FROM_ALL: the Android Gradle plugin builds every executable target it finds, whatever
# EXCLUDE_FROM_ALL says, so an app build must not see this target at all. It is never packaged.
# Build it with -DARMSX2_BUILD_DRIVERDIAG=ON and --target armsx2-driverdiag.
option(ARMSX2_BUILD_DRIVERDIAG "Add the armsx2-driverdiag command-line tool (never part of the app)" OFF)
if(ARMSX2_BUILD_DRIVERDIAG)
	add_subdirectory("${ARMSX2_ROOT}/pcsx2-driverdiag" "${CMAKE_BINARY_DIR}/pcsx2-driverdiag" EXCLUDE_FROM_ALL)
endif()

# pcsx2-eerunner, the headless EE runner, as an adb-shell tool for profiling identical
# runs across devices. Behind an option for the same reason as driverdiag above: the Android
# Gradle plugin builds every executable target it finds, whatever EXCLUDE_FROM_ALL says.
# It is never packaged. Build it with -DARMSX2_BUILD_EERUNNER=ON and --target pcsx2-eerunner;
# add -DUSE_PERF_JITDUMP=ON for its --perf-jitdump symbol dump.
option(ARMSX2_BUILD_EERUNNER "Add the pcsx2-eerunner command-line tool (never part of the app)" OFF)
if(ARMSX2_BUILD_EERUNNER)
	# The eerunner drives the EE recompiler through the test hooks (EERecFallback, the twin
	# counters); without them it fails to compile with undeclared identifiers.
	if(NOT ENABLE_RECOMPILER_TEST_HOOKS)
		message(FATAL_ERROR "ARMSX2_BUILD_EERUNNER requires -DENABLE_RECOMPILER_TEST_HOOKS=ON.")
	endif()
	add_subdirectory("${ARMSX2_ROOT}/pcsx2-eerunner" "${CMAKE_BINARY_DIR}/pcsx2-eerunner" EXCLUDE_FROM_ALL)
endif()

# librashader: RetroArch (.slangp) shader chains for the GS post-process path, for BOTH
# the Vulkan and OpenGL(ES) renderers. Rust-built and fetched at configure time from a
# pinned commit (see the subdir's CMakeLists for why it can't be vendored). OPTIONAL:
# with no cargo installed this leaves ARMSX2_HAVE_LIBRASHADER off and the feature simply
# compiles out, so a missing Rust toolchain can never break the build.
add_subdirectory(3rdparty/librashader)

# FFmpeg for PS2 Mode's CD Player and DVD player only (libps2media.so below; the core links none of
# it). Built from a pinned release at configure time and OPTIONAL in the same way: where it cannot
# be built, ARMSX2_HAVE_FFMPEG stays off and the players play what Android's own player plays.
add_subdirectory(3rdparty/ffmpeg)

# LSFG: Lossless Scaling frame generation, github flavour only — ARMSX2_ENABLE_LSFG defaults
# OFF and only the github flavour turns it on, so a play build compiles the feature out.
#
# ★ There is no 3rdparty/lsfg subdirectory any more. The implementation was replaced by the
# port of Eden's (eden-emu PR #4263), which runs as ordinary compute on the emulator's own
# device and needs NONE of what the old one dragged in: no lsfg-vk-android framegen library,
# no DXVK dxbc compiler, no pe-parse, no volk, and so no separate .so to dlopen. The whole
# subtree and its ~130 MB fetch are gone; the ported sources live in
# pcsx2/GS/Renderers/Vulkan/FrameGen and build straight into the core.

# Discord Social SDK (rich presence + friends). Staged by hand rather than consumed as the
# vendor .aar: that .aar's manifest declares RECORD_AUDIO and four foreground-service
# permissions for its voice features, and the manifest merger would fold all of them into
# ARMSX2. See app/build.gradle.kts for the rest of that reasoning.
#
# OPTIONAL, exactly like librashader above: a tree without the .so staged simply compiles the
# feature out rather than failing to configure, so nobody needs a 680 MB SDK download to build.
# Discord Social SDK — an OPTIONAL, PRIVATE build input.
#
# Discord's terms let us ship the SDK inside a working application, but not republish the raw
# binary on its own. So it lives outside this repository and is supplied at build time through
# DISCORD_SDK_DIR, which private release CI sets:
#
#   $DISCORD_SDK_DIR/include/discordpp.h
#   $DISCORD_SDK_DIR/include/cdiscord.h
#   $DISCORD_SDK_DIR/<abi>/libdiscord_partner_sdk.so
#   $DISCORD_SDK_DIR/discord_partner_sdk.aar     (consumed by build.gradle.kts)
#
# Unset — which is the case for every public clone — the whole feature compiles out: no helper
# library, no SDK, and the UI reports itself unavailable. That is a supported configuration, not a
# broken build, and it is deliberately NOT a product flavour: one release variant, one code path,
# and the only difference is whether a private directory was present.
if(NOT DISCORD_SDK_DIR AND DEFINED ENV{DISCORD_SDK_DIR})
	set(DISCORD_SDK_DIR "$ENV{DISCORD_SDK_DIR}")
endif()

set(DISCORD_SDK_SO "${DISCORD_SDK_DIR}/${ANDROID_ABI}/libdiscord_partner_sdk.so")
set(DISCORD_SDK_INCLUDE "${DISCORD_SDK_DIR}/include")

if(DISCORD_SDK_DIR AND EXISTS "${DISCORD_SDK_SO}" AND EXISTS "${DISCORD_SDK_INCLUDE}/discordpp.h")
	add_library(discord_partner_sdk SHARED IMPORTED)
	set_target_properties(discord_partner_sdk PROPERTIES
		IMPORTED_LOCATION "${DISCORD_SDK_SO}"
		INTERFACE_INCLUDE_DIRECTORIES "${DISCORD_SDK_INCLUDE}")
	set(ARMSX2_HAVE_DISCORD ON)
	message(STATUS "Discord Social SDK: ${DISCORD_SDK_SO}")
else()
	set(ARMSX2_HAVE_DISCORD OFF)
	message(STATUS "Discord Social SDK not supplied (DISCORD_SDK_DIR unset) — presence/friends compiled out")
endif()

add_library(emucore SHARED
	native-lib.cpp
	remote_play.cpp
	remote_play_upnp.cpp
)

# Android before 10 (API 29) has no ELF TLS. Its linker ignores R_AARCH64_TLSDESC, so the descriptor
# stays zero and the first thread_local access calls address 0 (armSetAsmPtr in VifUnpackSSE_Init,
# at every game start). A build whose minimum API is below 29 must use emulated TLS.
#
# The compiler already chooses emulated TLS for API 26, but the core reaches this link as ThinLTO
# bitcode (PCSX2_LTO), and this link line carries no -flto. Without it the clang driver does not
# forward its code generation options to lld's LTO step, which then defaults to native TLS. Give the
# LTO step the option directly. Builds for API 29 and up are unchanged.
#
# ANDROID_PLATFORM_LEVEL is the minimum API in both of the NDK's toolchain flows. Not
# CMAKE_SYSTEM_VERSION: the legacy flow, which AGP uses, sets that to a placeholder 1.
set(ARMSX2_ANDROID_MIN_API "${ANDROID_PLATFORM_LEVEL}")
if(NOT ARMSX2_ANDROID_MIN_API MATCHES "^[0-9]+$")
	message(FATAL_ERROR "Cannot tell the minimum Android API (ANDROID_PLATFORM_LEVEL='${ANDROID_PLATFORM_LEVEL}'), so cannot choose the TLS model for the core")
endif()
if(ARMSX2_ANDROID_MIN_API LESS 29)
	target_link_options(emucore PRIVATE "-Wl,-plugin-opt=-emulated-tls")
	# Fail the build rather than ship a core that cannot start on its own minimum Android version.
	if(CMAKE_READELF)
		add_custom_command(TARGET emucore POST_BUILD
			COMMAND ${CMAKE_COMMAND} -DREADELF=${CMAKE_READELF} -DLIB=$<TARGET_FILE:emucore>
				-DMIN_API=${ARMSX2_ANDROID_MIN_API} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckNoElfTls.cmake
			VERBATIM)
	endif()
endif()

# The Discord bridge is its OWN shared library, and emucore must never link it.
#
# ARMSX2 is GPL-3.0+; the Discord Social SDK is proprietary with no published licence. Linking the
# two into one binary would make the emulator a combined work with a library we cannot supply
# corresponding source for. Keeping them as separate programs that talk over IPC is what makes the
# feature shippable at all, and the linker is where that separation is actually enforced:
#
#   libarmsx2_discord.so  -> discord_partner_sdk   (loaded ONLY in the :discord process)
#   libemucore.so         -> no Discord anything
#
# discord_bridge.cpp includes no PCSX2 header, so this target needs none of PCSX2's include paths.
# If it ever fails to build for want of one, that is the signal that something GPL crept in — fix
# the include, do not add the path.
#
# Verify after any build:  llvm-readelf -d libemucore.so | grep -i discord   (must be empty)
if(ARMSX2_HAVE_DISCORD)
	add_library(armsx2_discord SHARED discord_bridge.cpp)
	target_link_libraries(armsx2_discord PRIVATE discord_partner_sdk log)
	target_compile_definitions(armsx2_discord PRIVATE ARMSX2_HAS_DISCORD=1)
	set_target_properties(armsx2_discord PROPERTIES OUTPUT_NAME "armsx2_discord")
endif()

target_link_libraries(emucore PRIVATE
	PCSX2
	PCSX2_FLAGS
	common
	imgui
	libzip::zip
	SDL3::SDL3
	shaderc
	vixl
	adrenotools
	Zstd::Zstd
	libminiupnpc-static
	android
	EGL
	GLESv2
	log
)

# ★ AFTER the emucore target exists — add_dependencies needs a target that has already been
# created, and stating this next to the flurry target itself (which is defined earlier in this
# file) fails configure outright with "Cannot add target-level dependencies to non-existent
# target".
#
# libflurry.so is loaded by System.loadLibrary from Kotlin and never linked, so nothing else in
# this build would make it. A missing .so stays invisible until someone switches the background
# on and the view throws UnsatisfiedLinkError.
add_dependencies(emucore flurry)
add_dependencies(emucore savers)

target_include_directories(emucore PRIVATE
	"${ARMSX2_ROOT}"
	"${ARMSX2_ROOT}/pcsx2"
	# IconsFontAwesome.h, for the Discord bridge's OSD notification. Core sources include it bare
	# because it is on the PCSX2 target's path; emucore has its own, so state it rather than rely
	# on that propagating.
	"${ARMSX2_ROOT}/3rdparty/include"
	"${CMAKE_CURRENT_SOURCE_DIR}"
)

# Only link librashader when the Rust toolchain actually produced it; a cargo-less build
# leaves the shader chain #ifdef'd out instead of failing to link.
#
# The define MUST go on PCSX2_FLAGS, not PCSX2. The shader chain lives in
# GS/Renderers/*/GSDevice*.cpp, and release builds pass -DLTO_PCSX2_CORE=ON, which compiles
# those sources into a *separate* PCSX2_LTO target (see pcsx2/CMakeLists.txt); PRIVATE
# properties on PCSX2 never reach them. PCSX2_FLAGS is the INTERFACE target both PCSX2 and
# PCSX2_LTO link, so it is the only place the define (and the header's include dir) reaches
# every core translation unit under either LTO setting.
#
# Getting this wrong costs a build to notice: the chain is behind #ifdef ARMSX2_HAS_LIBRASHADER,
# so a missed define compiles cleanly, links cleanly, and silently ships the feature stubbed
# out. Verify with `strings` on the built core, never the build log.
if(ARMSX2_HAVE_LIBRASHADER)
	target_link_libraries(PCSX2_FLAGS INTERFACE librashader)
	target_compile_definitions(PCSX2_FLAGS INTERFACE ARMSX2_HAS_LIBRASHADER=1)
	target_link_libraries(emucore PRIVATE librashader)
endif()

# PS2 Mode's video shaders -> libps2video.so
#
# The DVD player's picture through a RetroArch (.slangp) shader chain: the decoder writes into an
# image reader, Vulkan imports each frame's hardware buffer (YUV through a sampler conversion), and
# librashader runs the chain onto the player's surface. Its own library on the system's Vulkan, as
# it shares nothing with the core. Only with librashader: without it the library is not built, and
# the player offers no shaders.
if(ARMSX2_HAVE_LIBRASHADER)
	add_library(ps2video SHARED ps2video/ps2_video_shader.cpp)
	target_include_directories(ps2video PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/ps2video)
	target_compile_features(ps2video PRIVATE cxx_std_20)
	target_compile_options(ps2video PRIVATE -Wall)
	target_link_libraries(ps2video PRIVATE librashader android nativewindow mediandk vulkan log)
endif()

# PS2 Mode's media in what Android's own player cannot play -> libps2media.so
#
# The DVD player's films in AVI, WMV, VOB or with sound the phone has no decoder for (FFmpeg
# decodes, the picture goes onto the player's surface and the sound to AAudio), the CD Player's
# songs in ALAC, AIFF and WMA (decoded to a WAV it plays), and the video list's pictures of them.
# Its own library so the core stays without FFmpeg; only with FFmpeg: without it the library is not
# built and the players list only what Android plays. Weak symbols for the AAudio calls Android 8
# lacks (guarded with __builtin_available), as cubeb has them.
if(ARMSX2_HAVE_FFMPEG)
	add_library(ps2media SHARED ps2media/ps2_media_player.cpp ps2media/ps2_media_decode.cpp)
	target_include_directories(ps2media PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/ps2media)
	target_compile_features(ps2media PRIVATE cxx_std_20)
	target_compile_definitions(ps2media PRIVATE __ANDROID_UNAVAILABLE_SYMBOLS_ARE_WEAK__)
	target_compile_options(ps2media PRIVATE -Wall -fvisibility=hidden -Werror=unguarded-availability)
	target_link_libraries(ps2media PRIVATE ps2_ffmpeg aaudio android log)
	# Only its JNI entry points exported: FFmpeg's and libc++'s own symbols stay inside it.
	target_link_options(ps2media PRIVATE -Wl,--gc-sections -Wl,--exclude-libs,ALL)
endif()

# Same PCSX2_FLAGS reasoning as librashader directly above, and for the same reason: the
# frame-generation hook lives in GS/Renderers/Vulkan/GSDeviceVK.cpp, which release builds
# compile into the separate PCSX2_LTO target. A define placed on PCSX2 would never reach it,
# the code behind #ifdef ARMSX2_HAS_LSFG would vanish, and the build would succeed anyway —
# shipping the toggle with nothing behind it. Verify with `strings` on the core, not the log.
if(ARMSX2_ENABLE_LSFG)
	# Only the define is needed now — the sources are part of the core, so there is nothing to
	# link and nothing to add_dependencies on. Gated on ARMSX2_ENABLE_LSFG rather than the old
	# ARMSX2_HAVE_LSFG, which was set by the subdirectory that no longer exists; leaving that
	# test in place would silently drop the define and ship the toggle with nothing behind it.
	target_compile_definitions(PCSX2_FLAGS INTERFACE ARMSX2_HAS_LSFG=1)
endif()

# ZeroFG: frame generation on its own Vulkan 1.3 device (GS/Renderers/Vulkan/GSZeroFG.cpp), github
# flavour only. The engine is the standalone ZeroFG library (Apache-2.0): ZEROFG_SOURCE_DIR points
# at a local checkout (the armsx2.zerofgDir Gradle property), and without one the published tag is
# fetched. Its shaders ship compiled, so it needs no tools beyond the NDK. Define and link go on
# PCSX2_FLAGS for the reason given for librashader above.
if(ARMSX2_ENABLE_ZEROFG)
	# The Vulkan headers the core is built with (this directory's 3rdparty/vulkan, via
	# SearchForStuff), so the engine's and the core's never differ.
	get_target_property(_zerofg_vulkan_headers vulkan-headers INTERFACE_INCLUDE_DIRECTORIES)
	set(ZEROFG_VULKAN_HEADERS_DIR "${_zerofg_vulkan_headers}" CACHE PATH "" FORCE)
	set(ZEROFG_SOURCE_DIR "" CACHE PATH "Local ZeroFG checkout (empty: fetch the published tag)")
	if(ZEROFG_SOURCE_DIR)
		add_subdirectory("${ZEROFG_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/zerofg")
		set(_zerofg_root "${ZEROFG_SOURCE_DIR}")
	else()
		include(FetchContent)
		FetchContent_Declare(zerofg
			GIT_REPOSITORY https://github.com/hy300leosquizz-ctrl/ZeroFG.git
			# 1.2.2 plus its presenter adjustment (main, by commit: a tag can move): 1.2g, the host kit's displayed-present counter (the
			# overlay's "Display" rate), the Advanced VTF Filter and the presenter's latency fixes; then the vsync quantizer's phase
			# restarting on a refresh change (thermal 120 -> 60 Hz).
			GIT_TAG 9b9990acc69cff68965db41e65aecad1cdb5c6be)
		FetchContent_MakeAvailable(zerofg)
		set(_zerofg_root "${zerofg_SOURCE_DIR}")
	endif()
	target_link_libraries(PCSX2_FLAGS INTERFACE zerofg)
	target_compile_definitions(PCSX2_FLAGS INTERFACE ARMSX2_HAS_ZEROFG=1)
	target_link_libraries(emucore PRIVATE zerofg)

	# The presenter side: the standalone's portable host kit (host/portable), which builds the
	# ZeroFG Independent Presenter and handoff unchanged. Only GSZeroFG.cpp sees its headers (it tests
	# for them with __has_include), so adding it recompiles that one file rather than the core.
	# Published tags before the kit do not carry it; GSZeroFG then stops at device B.
	if(EXISTS "${_zerofg_root}/host/portable/CMakeLists.txt")
		set(ZEROFG_HOST_VULKAN_HEADERS_DIR "${_zerofg_vulkan_headers}" CACHE PATH "" FORCE)
		add_subdirectory("${_zerofg_root}/host/portable" "${CMAKE_BINARY_DIR}/zerofg_host")
		set_source_files_properties("${ARMSX2_ROOT}/pcsx2/GS/Renderers/Vulkan/GSZeroFG.cpp"
			DIRECTORY "${ARMSX2_ROOT}/pcsx2"
			PROPERTIES INCLUDE_DIRECTORIES "$<TARGET_PROPERTY:zerofg_host,INTERFACE_INCLUDE_DIRECTORIES>")
		# Link only: everything that links the core (emucore, and pcsx2-gsrunner, which the Android
		# Gradle plugin builds too) needs the kit's symbols, but none of its headers.
		target_link_libraries(PCSX2_FLAGS INTERFACE "$<LINK_ONLY:zerofg_host>")
	endif()
endif()
