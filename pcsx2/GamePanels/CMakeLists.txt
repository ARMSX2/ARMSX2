# SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
# SPDX-License-Identifier: GPL-3.0+

# The second-screen panels: what is common to them here, and one folder for each game in panels/ at the top of the
# repository. A folder's Panel.def names its games and their discs (PANEL and DISC lines), and the list of them that the
# C++ code includes is made from all of these files. Nothing here needs a change for a new game.

set(panels_dir "${ARMSX2_REPO_ROOT}/panels")

file(GLOB frame_defs CONFIGURE_DEPENDS "${panels_dir}/*/Frame.def" "${CMAKE_CURRENT_SOURCE_DIR}/*.def")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${frame_defs} "${CMAKE_CURRENT_SOURCE_DIR}/Fields.inc")
set(OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/include")
include(GenerateFrames.cmake)

file(GLOB panel_defs CONFIGURE_DEPENDS "${panels_dir}/*/Panel.def")
list(SORT panel_defs)
set(panel_list "// Made from panels/*/Panel.def.\n")
foreach(def IN LISTS panel_defs)
	string(APPEND panel_list "#include \"${def}\"\n")
endforeach()
# Written only when it changes.
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/include/GamePanels/PanelList.h" CONTENT "${panel_list}" @ONLY)

file(GLOB common_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/*.h")
file(GLOB reader_sources CONFIGURE_DEPENDS "${panels_dir}/*/*.cpp" "${panels_dir}/*/*.h")

# Only the programs that show panels or test them link this.
add_library(GamePanels STATIC EXCLUDE_FROM_ALL ${common_sources} ${reader_sources})
target_include_directories(GamePanels PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/include" "${ARMSX2_REPO_ROOT}")
target_link_libraries(GamePanels PRIVATE PCSX2_FLAGS)
# What the readers use of the core. The programs that link GamePanels link PCSX2 themselves; this puts it after.
target_link_libraries(GamePanels INTERFACE PCSX2 common)
if(LTO_PCSX2_CORE)
	set_target_properties(GamePanels PROPERTIES INTERPROCEDURAL_OPTIMIZATION true)
endif()
fixup_file_properties(GamePanels)
