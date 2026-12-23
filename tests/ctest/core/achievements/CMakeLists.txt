# The RetroAchievements client (3rdparty/rcheevos) against a fake server that answers when the test says so.
add_pcsx2_test(achievements_tests
	late_unlock_answer_tests.cpp
	late_leaderboard_answer_tests.cpp
	leaderboard_entries_tests.cpp
)

target_include_directories(achievements_tests PRIVATE
	${CMAKE_SOURCE_DIR}
	${CMAKE_SOURCE_DIR}/pcsx2
)

target_link_libraries(achievements_tests PRIVATE rcheevos)
