// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Loads the libretro core and drives it as a frontend does. This frontend has no graphics to offer, so the core runs with
// the null renderer, and its system directory has no BIOS, so no game starts.

#include "libretro.h"

#include <gtest/gtest.h>

#include <dlfcn.h>
#include <sys/resource.h>
#include <unistd.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace
{
	std::string s_system_directory;
	std::vector<std::string> s_messages;
	int s_shutdowns = 0;
	retro_disk_control_ext_callback s_discs = {};

	bool Environment(unsigned command, void* data)
	{
		switch (command)
		{
			case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
				*static_cast<const char**>(data) = s_system_directory.c_str();
				return true;
			case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
				return true;
			case RETRO_ENVIRONMENT_SET_MESSAGE:
				s_messages.emplace_back(static_cast<const retro_message*>(data)->msg);
				return true;
			case RETRO_ENVIRONMENT_SHUTDOWN:
				s_shutdowns++;
				return true;
			case RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE:
				s_discs = *static_cast<const retro_disk_control_ext_callback*>(data);
				return true;
			default:
				return false;
		}
	}

	class LibretroCore : public ::testing::Test
	{
	protected:
		void* m_core = nullptr;
		bool (*m_load_game)(const retro_game_info*) = nullptr;
		void (*m_unload_game)() = nullptr;
		void (*m_run)() = nullptr;

		template <typename Function>
		Function* Find(const char* name)
		{
			void* const symbol = dlsym(m_core, name);
			EXPECT_NE(symbol, nullptr) << name;
			return reinterpret_cast<Function*>(symbol);
		}

		void OpenCore()
		{
			s_messages.clear();
			s_shutdowns = 0;
			m_core = dlopen(LIBRETRO_CORE, RTLD_NOW | RTLD_LOCAL);
			ASSERT_NE(m_core, nullptr) << dlerror();
			m_load_game = Find<bool(const retro_game_info*)>("retro_load_game");
			m_unload_game = Find<void()>("retro_unload_game");
			m_run = Find<void()>("retro_run");
			Find<void(retro_environment_t)>("retro_set_environment")(Environment);
			Find<void(retro_video_refresh_t)>("retro_set_video_refresh")([](const void*, unsigned, unsigned, size_t) {});
			Find<void(retro_audio_sample_batch_t)>("retro_set_audio_sample_batch")([](const int16_t*, size_t frames) { return frames; });
			Find<void(retro_input_poll_t)>("retro_set_input_poll")([]() {});
			Find<void(retro_input_state_t)>("retro_set_input_state")([](unsigned, unsigned, unsigned, unsigned) -> int16_t { return 0; });
			Find<void()>("retro_init")();
		}

		// RetroArch closes the core after each game, and when one did not load. Other frontends keep it open.
		void CloseCore()
		{
			Find<void()>("retro_deinit")();
			dlclose(m_core);
			m_core = nullptr;
		}

		void SetUp() override
		{
			s_system_directory = ::testing::TempDir() + "libretro_test_XXXXXX";
			ASSERT_NE(mkdtemp(s_system_directory.data()), nullptr);
			OpenCore();
		}

		void TearDown() override
		{
			if (m_core)
				CloseCore();
			std::filesystem::remove_all(s_system_directory);
		}

		void RunUntilShutdown()
		{
			for (int i = 0; i < 2000 && s_shutdowns == 0; i++)
			{
				m_run();
				std::this_thread::sleep_for(std::chrono::milliseconds(5));
			}
		}
	};
} // namespace

// The frontend is asked to end the game, once, and has the reason to show.
TEST_F(LibretroCore, AGameThatCannotStartEnds)
{
	ASSERT_TRUE(m_load_game(nullptr));
	RunUntilShutdown();
	for (int i = 0; i < 5; i++)
		m_run();
	EXPECT_EQ(s_shutdowns, 1);
	ASSERT_EQ(s_messages.size(), 1u);
	EXPECT_NE(s_messages[0].find("BIOS"), std::string::npos) << s_messages[0];
	EXPECT_EQ(s_messages[0].find('\n'), std::string::npos) << s_messages[0];
	m_unload_game();
}

// Some frontends keep the core open between games. Each game starts with the settings of its own system directory.
TEST_F(LibretroCore, GamesLoadOneAfterTheOtherInOneCore)
{
	const std::string system_directory = s_system_directory;
	for (const char* const name : {"first", "second", "third"})
	{
		SCOPED_TRACE(name);
		s_system_directory = system_directory + "/" + name;
		std::filesystem::create_directory(s_system_directory);
		s_messages.clear();
		s_shutdowns = 0;
		EXPECT_TRUE(m_load_game(nullptr));
		RunUntilShutdown();
		m_unload_game();
		EXPECT_EQ(s_shutdowns, 1);
		ASSERT_EQ(s_messages.size(), 1u);
		EXPECT_NE(s_messages[0].find("BIOS"), std::string::npos) << s_messages[0];
		EXPECT_TRUE(std::filesystem::exists(s_system_directory + "/pcsx2/inis/armsx2-libretro.ini"));
	}
	s_system_directory = system_directory;
}

// The frontend does not unload a game that did not load. The next one loads all the same.
TEST_F(LibretroCore, AGameLoadsAfterAnEmptyPlaylist)
{
	const std::string playlist = s_system_directory + "/game.m3u";
	std::ofstream(playlist) << "\n";
	const retro_game_info game = {playlist.c_str(), nullptr, 0, nullptr};
	EXPECT_FALSE(m_load_game(&game));
	EXPECT_TRUE(m_load_game(nullptr));
	m_unload_game();
}

#ifdef __linux__
// Without the console's memory there is nothing to run a game with. The next try, with memory, is a new start.
TEST_F(LibretroCore, ACoreThatCannotStartLoadsNoGame)
{
	size_t pages = 0;
	std::ifstream("/proc/self/statm") >> pages;
	rlimit limit;
	ASSERT_EQ(getrlimit(RLIMIT_AS, &limit), 0);
	const rlimit small = {pages * sysconf(_SC_PAGESIZE) + 256 * 1024 * 1024, limit.rlim_max};
	ASSERT_EQ(setrlimit(RLIMIT_AS, &small), 0);
	const bool loaded = m_load_game(nullptr);
	ASSERT_EQ(setrlimit(RLIMIT_AS, &limit), 0);
	EXPECT_FALSE(loaded);
	if (loaded)
		m_unload_game();
	CloseCore();

	OpenCore();
	EXPECT_TRUE(m_load_game(nullptr));
	m_unload_game();
}
#endif

// The discs behind a removed one move down, and the one in the drive with them.
TEST_F(LibretroCore, RemovingADiscKeepsTheOneInTheDrive)
{
	const std::string playlist = s_system_directory + "/game.m3u";
	std::ofstream(playlist) << "a.iso\nb.iso\nc.iso\nd.iso\n";
	const retro_game_info game = {playlist.c_str(), nullptr, 0, nullptr};
	ASSERT_TRUE(m_load_game(&game));
	ASSERT_EQ(s_discs.get_num_images(), 4u);

	const auto disc = []() {
		char path[512] = {};
		s_discs.get_image_path(s_discs.get_image_index(), path, sizeof(path));
		return std::filesystem::path(path).filename().string();
	};
	s_discs.set_eject_state(true);
	ASSERT_TRUE(s_discs.set_image_index(2));
	ASSERT_EQ(disc(), "c.iso");
	EXPECT_TRUE(s_discs.replace_image_index(0, nullptr));
	EXPECT_EQ(disc(), "c.iso");
	EXPECT_TRUE(s_discs.replace_image_index(2, nullptr));
	EXPECT_EQ(disc(), "c.iso");
	EXPECT_TRUE(s_discs.replace_image_index(0, nullptr));
	EXPECT_EQ(disc(), "c.iso");
	// An index past the last disc is an empty drive.
	EXPECT_TRUE(s_discs.replace_image_index(0, nullptr));
	EXPECT_EQ(s_discs.get_num_images(), 0u);
	EXPECT_EQ(s_discs.get_image_index(), 0u);
	m_unload_game();
}
