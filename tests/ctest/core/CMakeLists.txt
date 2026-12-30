add_pcsx2_test(core_test
	achievements_client_tests.cpp
	cdvd_late_read_tests.cpp
	cdvd_lock_tests.cpp
	cdvd_precache_tests.cpp
	cdvd_seek_tests.cpp
	cdvd_state_disc_size_tests.cpp
	chd_writer_tests.cpp
	cue_sheet_tests.cpp
	ee_fpu_regfile_tests.cpp
	game_list_history_tests.cpp
	gif_tag_analyze_tests.cpp
	gs_finish_tests.cpp
	gs_pacing_io_tests.cpp
	soundtouch_crosscorr_tests.cpp
	gif_path_buffer_tests.cpp
	mtvu_path1_tests.cpp
	vsync_packet_tests.cpp
	gif_room_wait_tests.cpp
	ee_clamp_mode_tests.cpp
	vu_clamp_mode_tests.cpp
	vuaot_setting_tests.cpp
	ee_fpu_reloc_tests.cpp
	patch_tests.cpp
	autotune_applier_tests.cpp
	autotune_controller_tests.cpp
	autotune_sampler_tests.cpp
	autotune_settings_tests.cpp
	autotune_store_tests.cpp
	autotune_trace_tests.cpp
	iop_fingerprint_tests.cpp
	iop_thread_mode_tests.cpp
	iop_thread_gamedb_tests.cpp
	iop_thread_placement_tests.cpp
	placement_planner_tests.cpp
	placement_applier_tests.cpp
	placement_store_tests.cpp
	placement_controller_tests.cpp
	placement_turn_tests.cpp
	placement_demand_tests.cpp
	iop_thread_metrics_tests.cpp
	performance_metrics_speed_tests.cpp
	iop_thread_channels_tests.cpp
	iop_lag_control_tests.cpp
	iop_lag_rules_tests.cpp
	iop_thread_tests.cpp
	iop_thread_lockstep_tests.cpp
	iop_thread_queue_tests.cpp
	iop_thread_hold_tests.cpp
	iop_thread_owner_tests.cpp
	iop_thread_owner_release_tests.cpp
	iop_thread_host_commands_tests.cpp
	iop_thread_host_calls_tests.cpp
	iop_thread_fpcr_tests.cpp
	iop_thread_threaded_tests.cpp
	iop_thread_seccomp_tests.cpp
	achievements_hardcore_tests.cpp
	host_plural_tests.cpp
	input_device_swap_tests.cpp
	pad_input_tests.cpp
	pad_press_tests.cpp
	pad_script_tests.cpp
	rumble_relay_tests.cpp
	pine_wire_tests.cpp
	placement_host_view_tests.cpp
	placement_wait_policy_tests.cpp
	trigger_rest_deadzone_tests.cpp
	libretro_handoff_tests.cpp
	shared_word_tests.cpp
	audio_stream_tests.cpp
	IopThreadTestSupport.h
	SifRestartTestSupport.h
	StubHostTasks.h
	sif_pump_tests.cpp
	sbus_tests.cpp
	savestate_legacy_tests.cpp
	savestate_preview_tests.cpp
	settings_precedence_tests.cpp
	settings_migration_tests.cpp
	settings_storage_tests.cpp
	storage_out.h
	gsrunner_settings_tests.cpp
	sdl_session_tests.cpp
	headless_shot_tests.cpp
	onscreen_keyboard_tests.cpp
	onscreen_keyboard_ui_tests.cpp
	big_picture_settings_tests.cpp
	texture_upscale_setting_tests.cpp
	ee_cycle_rate_controller_tests.cpp
	ee_cycle_rate_eligibility_tests.cpp
	ee_cycle_rate_sampler_tests.cpp
	memcard_folder_tests.cpp
	embedded_resources_tests.cpp
	GamePanelArtTestSupport.h
	GamePanelTestSupport.h
	GodOfWarTestSupport.h
	NeedForSpeedTestSupport.h
	game_panel_art_tests.cpp
	copies_tests.cpp
	game_panels_tests.cpp
	grand_theft_auto_tests.cpp
	god_of_war_2_tests.cpp
	god_of_war_tests.cpp
	snake_eater_tests.cpp
	ace_combat_5_tests.cpp
	sons_of_liberty_tests.cpp
	armored_core_3_tests.cpp
	jak_tests.cpp
	jak_x_tests.cpp
	katamari_tests.cpp
	ultraman_tests.cpp
	fifa_tests.cpp
	warrior_within_tests.cpp
	tekken_four_tests.cpp
	hot_pursuit_tests.cpp
	just_cause_tests.cpp
	guitar_hero_tests.cpp
	kung_fu_panda_tests.cpp
	fatal_frame_tests.cpp
	smack_down_tests.cpp
	budokai_tests.cpp
	burnout_revenge_tests.cpp
	nascar_tests.cpp
	bully_tests.cpp
	dokapon_tests.cpp
	wrath_of_cortex_tests.cpp
	pa_rappa_tests.cpp
	tekken_tag_tests.cpp
	tenkaichi_tests.cpp
	sly_3_tests.cpp
	sly_cooper_tests.cpp
	ultimate_alliance_tests.cpp
	burnout_3_tests.cpp
	gran_turismo_4_tests.cpp
	colossus_tests.cpp
	ratchet_clank_3_tests.cpp
	ratchet_clank_tests.cpp
	kingdom_hearts_2_tests.cpp
	downhill_domination_tests.cpp
	drakengard_tests.cpp
	samurai_champloo_tests.cpp
	batman_begins_tests.cpp
	sonic_heroes_tests.cpp
	sonic_riders_tests.cpp
	spider_man_2002_tests.cpp
	everybodys_golf_4_tests.cpp
	ape_escape_2_tests.cpp
	manhunt_2_tests.cpp
	sopranos_tests.cpp
	sonic_unleashed_tests.cpp
	resident_evil_4_tests.cpp
	god_hand_tests.cpp
	godfather_tests.cpp
	beyond_good_and_evil_tests.cpp
	final_fantasy_x_tests.cpp
	shaolin_monks_tests.cpp
	devil_may_cry_2_tests.cpp
	devil_may_cry_3_tests.cpp
	dirge_of_cerberus_tests.cpp
	kingdom_hearts_tests.cpp
	okami_tests.cpp
	onimusha_3_tests.cpp
	onimusha_dawn_tests.cpp
	onimusha_files_tests.cpp
	out_run_2006_tests.cpp
	persona_4_tests.cpp
	digital_devil_saga_2_tests.cpp
	tales_of_the_abyss_tests.cpp
	driver_3_tests.cpp
	true_crime_tests.cpp
	fatal_frame_3_tests.cpp
	xenosaga_tests.cpp
	champions_of_norrath_tests.cpp
	dark_alliance_tests.cpp
	snowblind_tests.cpp
	modern_combat_tests.cpp
	call_of_duty_3_tests.cpp
	valkyrie_profile_2_tests.cpp
	devil_may_cry_tests.cpp
	rogue_galaxy_tests.cpp
	scarface_tests.cpp
	spider_man_2_tests.cpp
	ultimate_spider_man_tests.cpp
	half_life_tests.cpp
	lego_batman_tests.cpp
	crash_twinsanity_tests.cpp
	sin_tzu_tests.cpp
	return_of_the_king_tests.cpp
	spider_man_3_tests.cpp
	dragon_quest_8_tests.cpp
	black_tests.cpp
	need_for_speed_tests.cpp
	need_for_speed_carbon_tests.cpp
	midnight_club_3_tests.cpp
	need_for_speed_undercover_tests.cpp
	need_for_speed_underground_tests.cpp
	wipeout_fusion_tests.cpp
	flat_out_2_tests.cpp
	stuntman_tests.cpp
	magna_carta_tests.cpp
	namco_ic_card_tests.cpp
	sanwa_crp_tests.cpp
	card_file_tests.cpp
	hard_disk_tests.cpp
	HardDiskTestSupport.h
	DiscImageTestSupport.h
	usb_microphone_tests.cpp
	usb_transfer_tests.cpp
	MockMemoryInterface.h
	StubHost.cpp
)

if(ENABLE_PINE_DEBUGGER)
	target_sources(core_test PRIVATE
		pine_artifact_tests.cpp
		pine_checkpoint_tests.cpp
		pine_order_tests.cpp
		pine_point_tests.cpp
		pine_register_tests.cpp
		pine_packet_tests.cpp
		pine_image_tests.cpp
		pine_entry_tests.cpp
		pine_draw_tests.cpp
		pine_gs_tests.cpp
		pine_trace_tests.cpp
		pine_source_proof_tests.cpp
		pine_session_tests.cpp
		pine_discard_tests.cpp
		PineMachineTests.cpp
		pine_threads_tests.cpp
		pine_inspect_tests.cpp)
endif()

# The game database tests parse the real GameIndex.yaml and the mobile overlay from the source tree.
set_source_files_properties(iop_thread_gamedb_tests.cpp PROPERTIES COMPILE_DEFINITIONS
	"ARMSX2_GAMEINDEX_YAML=\"${CMAKE_SOURCE_DIR}/bin/resources/GameIndex.yaml\";ARMSX2_GAMEDB_OVERLAY_YAML=\"${CMAKE_SOURCE_DIR}/bin/resources-overlay/armsx2_overrides.yaml\"")

# The settings pcsx2-gsrunner replays with. The runner is a program, so the test compiles the file itself.
target_sources(core_test PRIVATE ${CMAKE_SOURCE_DIR}/pcsx2-gsrunner/ReplaySettings.cpp)

# The same for what the SDL frontend decides about its settings, a start and a stop.
target_sources(core_test PRIVATE ${CMAKE_SOURCE_DIR}/pcsx2-sdl/Session.cpp)

# These tests open the GS thread with the null renderer, which loads its fonts from the source tree.
set_source_files_properties(mtvu_path1_tests.cpp vsync_packet_tests.cpp sdl_session_tests.cpp PROPERTIES COMPILE_DEFINITIONS
	"ARMSX2_SOURCE_RESOURCES=\"${CMAKE_SOURCE_DIR}/bin/resources\"")

# The embedded-resources test compares the renderer's shader text with the file in the source tree.
set_source_files_properties(embedded_resources_tests.cpp PROPERTIES COMPILE_DEFINITIONS
	"ARMSX2_SOURCE_CONVERT_GLSL=\"${CMAKE_SOURCE_DIR}/bin/resources/shaders/vulkan/convert.glsl\"")

# The arcade card tests read their transcripts and sample card from the source tree. __FILE__ does not
# lead there when ccache has a base directory (as in CI): it makes the path relative to the build directory.
set_source_files_properties(sanwa_crp_tests.cpp card_file_tests.cpp PROPERTIES COMPILE_DEFINITIONS
	"CORE_TEST_DATA_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}\"")

if(ARCH_ARM64)
	# Phase 0.6: ARM64 JIT toolchain smoke test (emit + execute ARM64 code).
	target_sources(core_test PRIVATE arm64_emit_test.cpp)
	target_sources(core_test PRIVATE arm64_lane_gather_tests.cpp)
	target_sources(core_test PRIVATE arm64_block_lut_tests.cpp)
endif()

# GSLsfg.cpp only builds with the Vulkan renderer, so its tests follow it.
if(USE_VULKAN)
	target_sources(core_test PRIVATE lsfg_dll_check_tests.cpp)
	target_sources(core_test PRIVATE lsfg_device_lost_tests.cpp)
	target_sources(core_test PRIVATE lsfg_swap_chain_rebuild_tests.cpp)
	target_sources(core_test PRIVATE vk_window_system_tests.cpp vk_instance_tests.cpp)
	target_sources(core_test PRIVATE vk_device_features_tests.cpp vk_device_state_tests.cpp)
	set_source_files_properties(vk_device_features_tests.cpp vk_device_state_tests.cpp PROPERTIES COMPILE_DEFINITIONS
		"ARMSX2_SOURCE_RESOURCES=\"${CMAKE_SOURCE_DIR}/bin/resources\"")

	# Frame generation is only in the Android builds of the core. This program compiles GSLsfg.cpp itself with frame
	# generation in, and the linker takes that one instead of the core's, which works while the core is a static
	# library. The test file has a stand-in for the interpolator (FrameGen.cpp), whose shaders are in the player's own
	# Lossless.dll.
	get_target_property(core_library_type PCSX2 TYPE)
	if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND WAYLAND_API AND core_library_type STREQUAL "STATIC_LIBRARY")
		set(vulkan_dir ${CMAKE_SOURCE_DIR}/pcsx2/GS/Renderers/Vulkan)
		add_pcsx2_test(vk_frame_generation_tests
			StubHost.cpp
			vk_frame_generation_tests.cpp
			${vulkan_dir}/GSLsfg.cpp
			${vulkan_dir}/FrameGen/LsfgUtil.cpp
			${vulkan_dir}/FrameGen/LsfgVkCompat.cpp
		)
		target_compile_definitions(vk_frame_generation_tests PRIVATE
			ARMSX2_HAS_LSFG=1
			ARMSX2_SOURCE_RESOURCES="${CMAKE_SOURCE_DIR}/bin/resources"
		)
		target_include_directories(vk_frame_generation_tests PRIVATE ${vulkan_dir}/FrameGen)
		target_link_libraries(vk_frame_generation_tests PRIVATE PCSX2_FLAGS PCSX2 common)

		# The same with the interpolator itself, for the parts of it that need no real shaders. The test writes a
		# Lossless.dll with empty ones and stands in for the translator of its D3D11 shaders (3rdparty/dxbc).
		file(GLOB frame_generation_sources CONFIGURE_DEPENDS ${vulkan_dir}/FrameGen/*.cpp)
		add_pcsx2_test(vk_frame_generation_passes_tests
			StubHost.cpp
			vk_frame_generation_passes_tests.cpp
			${vulkan_dir}/GSLsfg.cpp
			${frame_generation_sources}
		)
		target_compile_definitions(vk_frame_generation_passes_tests PRIVATE
			ARMSX2_HAS_LSFG=1
			ARMSX2_SOURCE_RESOURCES="${CMAKE_SOURCE_DIR}/bin/resources"
		)
		target_include_directories(vk_frame_generation_passes_tests PRIVATE
			${vulkan_dir}/FrameGen
			${CMAKE_SOURCE_DIR}/platforms/android/app/src/main/cpp/3rdparty/dxbc/armsx2
		)
		target_link_libraries(vk_frame_generation_passes_tests PRIVATE PCSX2_FLAGS PCSX2 common)
	endif()
endif()

# The recompiler differential-test harness drives the arm64 JIT through
# arm64-only entry points (recEeExecuteBlock, recEeIsBlockLinked) and the
# arm64 microVU persist API, so it only builds on ARCH_ARM64.
if(ARCH_ARM64)
	add_subdirectory(recompilers)
endif()

# GS vertex front-end kernel oracle (arch-neutral).
add_subdirectory(gs)

# IPU colour-conversion oracle (arch-neutral: each host tests its own path).
add_subdirectory(ipu)

# Shared online-service layer (pcsx2/Catalog) and common/SHA256.
add_subdirectory(catalog)

# Namco arcade cabinet controls and library entries.
add_subdirectory(arcade)

# SPU2 mixer against a frozen copy of itself.
add_subdirectory(spu2)

# RetroAchievements answers that arrive after the game was closed.
add_subdirectory(achievements)


set(multi_isa_sources
	GS/swizzle_test_main.cpp
)

target_link_libraries(core_test PUBLIC
	PCSX2_FLAGS
	PCSX2
	common
)

if(DISABLE_ADVANCE_SIMD AND ARCH_X86)
	if(WIN32)
		set(compile_options_avx2 /arch:AVX2)
		set(compile_options_avx  /arch:AVX)
	elseif(USE_GCC)
		# GCC can't inline into multi-isa functions if we use march and mtune, but can if we use feature flags
		set(compile_options_avx2 -msse4.1 -mavx -mavx2 -mbmi -mbmi2 -mfma)
		set(compile_options_avx  -msse4.1 -mavx)
		set(compile_options_sse4 -msse4.1)
	else()
		set(compile_options_avx2 -march=haswell -mtune=haswell)
		set(compile_options_avx  -march=sandybridge -mtune=sandybridge)
		set(compile_options_sse4 -msse4.1 -mtune=nehalem)
	endif()

	# This breaks when running on Apple Silicon, because even though we skip the test itself, the
	# gtest constructor still generates AVX code, and that's a global object which gets constructed
	# at binary load time. So, for now, only compile SSE4 if running on ARM64.
	if (NOT APPLE OR "${CMAKE_HOST_SYSTEM_PROCESSOR}" STREQUAL "x86_64")
		set(isa_list "sse4" "avx" "avx2")
	else()
		set(isa_list "sse4")
	endif()

	# ODR violation time!
	# Everything would be fine if we only defined things in cpp files, but C++ tends to like inline functions (STL anyone?)
	# Each ISA will bring with it its own copies of these inline header functions, and the linker gets to choose whichever one it wants!  Not fun if the linker chooses the avx2 version and uses it with everything
	# Thankfully, most linkers don't choose at random.  When presented with a bunch of .o files, most linkers seem to choose the first implementation they see, so make sure you order these from oldest to newest
	# Note: ld64 (macOS's linker) does not act the same way when presented with .a files, unless linked with `-force_load` (cmake WHOLE_ARCHIVE).
	set(is_first_isa "1")
	foreach(isa IN LISTS isa_list)
		add_library(core_test_${isa} STATIC ${multi_isa_sources})
		target_link_libraries(core_test_${isa} PRIVATE PCSX2_FLAGS gtest)
		target_compile_definitions(core_test_${isa} PRIVATE MULTI_ISA_UNSHARED_COMPILATION=isa_${isa} MULTI_ISA_IS_FIRST=${is_first_isa} ${pcsx2_defs_${isa}})
		target_compile_options(core_test_${isa} PRIVATE ${compile_options_${isa}})
		if (${CMAKE_VERSION} VERSION_GREATER_EQUAL 3.24)
			target_link_libraries(core_test PRIVATE $<LINK_LIBRARY:WHOLE_ARCHIVE,core_test_${isa}>)
		elseif(APPLE)
			message(FATAL_ERROR "MacOS builds with DISABLE_ADVANCE_SIMD=ON require CMake 3.24")
		else()
			target_link_libraries(core_test PRIVATE core_test_${isa})
		endif()
		set(is_first_isa "0")
	endforeach()
else()
	target_sources(core_test PRIVATE ${multi_isa_sources})
endif()

if(WIN32 AND TARGET SDL3::SDL3)
	# Copy SDL3 DLL to binary directory.
	if(CMAKE_BUILD_TYPE STREQUAL "Debug")
		get_property(SDL3_DLL_PATH TARGET SDL3::SDL3 PROPERTY IMPORTED_LOCATION_DEBUG)
	else()
		get_property(SDL3_DLL_PATH TARGET SDL3::SDL3 PROPERTY IMPORTED_LOCATION_RELEASE)
	endif()
	if(SDL3_DLL_PATH)
		add_custom_command(TARGET core_test POST_BUILD
			COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:core_test>"
			COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${SDL3_DLL_PATH}" "$<TARGET_FILE_DIR:core_test>")
	endif()
endif()

# soundtouch_crosscorr_tests reaches TDStretch, a SoundTouch source header the library does not export.
target_include_directories(core_test PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/soundtouch/source/SoundTouch)
target_link_libraries(core_test PRIVATE SoundTouch::SoundTouch)
