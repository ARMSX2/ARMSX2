# SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
# SPDX-License-Identifier: GPL-3.0+

option(USE_PGO_GENERATE "Collect a Linux ARM64 profile with Clang" OFF)
option(USE_PGO_OPTIMIZE "Optimize a Linux ARM64 build with a merged Clang profile" OFF)
set(ARMSX2_PGO_PROFILE "" CACHE FILEPATH "Merged Linux ARM64 profile for USE_PGO_OPTIMIZE")

if(USE_PGO_GENERATE AND USE_PGO_OPTIMIZE)
	message(FATAL_ERROR "USE_PGO_GENERATE and USE_PGO_OPTIMIZE are mutually exclusive")
endif()

# CI selects a profile only for a qualified frontend and Clang major.
# Each entry names a file under platforms/linux/pgo.
set(qualified_profiles
	"libretro-buildbot:23=armsx2-libretro.profdata"
	"qt:17=armsx2-qt.profdata"
)
if(ARMSX2_PGO_FRONTEND AND NOT USE_PGO_GENERATE AND NOT USE_PGO_OPTIMIZE)
	string(REGEX MATCH "^[0-9]+" clang_major "${CMAKE_CXX_COMPILER_VERSION}")
	set(profile "")
	foreach(entry IN LISTS qualified_profiles)
		if(entry MATCHES "^([^:]+):([0-9]+)=(.+)$" AND
		   CMAKE_MATCH_1 STREQUAL ARMSX2_PGO_FRONTEND AND CMAKE_MATCH_2 STREQUAL clang_major)
			set(profile "${CMAKE_MATCH_3}")
			break()
		endif()
	endforeach()
	if(NOT profile)
		message(WARNING "Linux PGO: ${ARMSX2_PGO_FRONTEND} has no qualified profile for Clang ${CMAKE_CXX_COMPILER_VERSION}. Building without PGO.")
		return()
	endif()
	set(ARMSX2_PGO_PROFILE "${CMAKE_SOURCE_DIR}/platforms/linux/pgo/${profile}")
	set(USE_PGO_OPTIMIZE ON)
endif()

if(NOT USE_PGO_GENERATE AND NOT USE_PGO_OPTIMIZE)
	return()
endif()
if(USE_COVERAGE)
	message(FATAL_ERROR "Linux PGO and USE_COVERAGE require separate builds")
endif()

message(STATUS "Linux PGO: Clang ${CMAKE_CXX_COMPILER_VERSION}")
if(USE_PGO_GENERATE)
	set(ARMSX2_LINUX_PGO_FLAG -fprofile-generate)
	return()
endif()

if(NOT ARMSX2_PGO_PROFILE OR NOT EXISTS "${ARMSX2_PGO_PROFILE}" OR IS_DIRECTORY "${ARMSX2_PGO_PROFILE}")
	message(FATAL_ERROR "Linux PGO requires -DARMSX2_PGO_PROFILE=<merged .profdata> (got '${ARMSX2_PGO_PROFILE}')")
endif()
file(SIZE "${ARMSX2_PGO_PROFILE}" profile_size)
if(profile_size EQUAL 0)
	message(FATAL_ERROR "Linux PGO profile is empty: ${ARMSX2_PGO_PROFILE}")
endif()

# configure_file tracks the source profile. Putting its digest on the command
# line also invalidates object files and compiler caches on in-place updates.
file(SHA256 "${ARMSX2_PGO_PROFILE}" digest)
set(staged "${CMAKE_BINARY_DIR}/pgo/profile-${digest}.profdata")
configure_file("${ARMSX2_PGO_PROFILE}" "${staged}" COPYONLY)
file(SHA256 "${staged}" staged_digest)
if(NOT staged_digest STREQUAL digest)
	message(FATAL_ERROR "Linux PGO profile changed during configuration: ${ARMSX2_PGO_PROFILE}")
endif()
set(ARMSX2_LINUX_PGO_FLAG "-fprofile-use=${staged}")
message(STATUS "Linux PGO: ${ARMSX2_PGO_PROFILE} (SHA256 ${digest})")

# Ask the compiler that will consume the file to read it before building the
# core. The Clang version on the buildbot can change with the image.
execute_process(
	COMMAND "${CMAKE_CXX_COMPILER}" -O2 "${ARMSX2_LINUX_PGO_FLAG}" -x c++ -c /dev/null -o /dev/null
	RESULT_VARIABLE result ERROR_VARIABLE diagnostics)
if(NOT result EQUAL 0)
	message(FATAL_ERROR "Clang rejected the Linux PGO profile: ${diagnostics}")
endif()
