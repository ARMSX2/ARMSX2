add_pcsx2_test(libretro_tests
	libretro_tests.cpp
)
target_link_libraries(libretro_tests PRIVATE libretro-headers ${CMAKE_DL_LIBS})
# The test loads the core as a frontend does.
target_compile_definitions(libretro_tests PRIVATE LIBRETRO_CORE="$<TARGET_FILE:pcsx2-libretro>")
add_dependencies(libretro_tests pcsx2-libretro)
