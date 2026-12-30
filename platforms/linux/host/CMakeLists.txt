# SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
# SPDX-License-Identifier: GPL-3.0+

# The image resolves its native methods in the executable. Include all objects
# even if no C++ code calls the methods directly.
set(android_bridge "${CMAKE_SOURCE_DIR}/platforms/android/app/src/main/cpp/native-lib.cpp")
add_library(LinuxKotlinUI OBJECT
	KotlinBridge.cpp
	KotlinBridge.h
	KotlinInput.cpp
	KotlinUI.cpp
	KotlinUI.h
	"${android_bridge}"
	"${CMAKE_SOURCE_DIR}/platforms/android/app/src/main/cpp/game_panels.cpp"
)
set_source_files_properties("${android_bridge}" PROPERTIES COMPILE_OPTIONS "-Wno-unused-variable")
target_include_directories(LinuxKotlinUI
	PUBLIC
		"${CMAKE_CURRENT_SOURCE_DIR}"
		"${KOTLIN_UI_JNI_INCLUDE_DIR}"
		"${KOTLIN_UI_JNI_INCLUDE_DIR}/linux"
	PRIVATE
		"${CMAKE_BINARY_DIR}/common/include"
		"${CMAKE_SOURCE_DIR}/pcsx2"
)
target_link_libraries(LinuxKotlinUI PRIVATE PCSX2_FLAGS GamePanels PCSX2 SDL3::SDL3)
target_link_options(LinuxKotlinUI INTERFACE
	"LINKER:--export-dynamic-symbol=Java_*"
	"LINKER:--export-dynamic-symbol=JNI_OnLoad_*"
)
