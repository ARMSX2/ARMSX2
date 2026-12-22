add_pcsx2_test(common_test
	byteswap_tests.cpp
	filesystem_tests.cpp
	host_sys_tests.cpp
	http_downloader_tests.cpp
	memory_settings_interface_tests.cpp
	path_tests.cpp
	pmu_counters_tests.cpp
	semaphore_tests.cpp
	small_string_tests.cpp
	spin_time_tests.cpp
	string_util_tests.cpp
	texture_decode_tests.cpp
)

if(ARCH_X86)
	target_sources(common_test PRIVATE
		x86emitter/codegen_tests.cpp
		x86emitter/codegen_tests.h
		x86emitter/codegen_tests_main.cpp
	)
endif()

target_link_libraries(common_test PRIVATE
	common
)
