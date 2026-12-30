// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The emulator's RetroAchievements client (pcsx2/Achievements.cpp) with a server in this process, reached over HTTP as
// the real one is. The test can put a kind of request on hold: the server then answers it when the test lets it go. It can
// also have the server fail it.

#include <gtest/gtest.h>

#ifdef __linux__

#include "Achievements.h"
#include "Config.h"
#include "GS/GS.h"
#include "GS/Renderers/Common/GSTexture.h"
#include "GameList.h"
#include "Host.h"
#include "INISettingsInterface.h"
#include "ImGui/FullscreenUI.h"
#include "ImGui/FullscreenUI_Internal.h"
#include "ImGui/ImGuiFullscreen.h"
#include "ImGui/ImGuiManager.h"
#include "MemoryTypes.h"
#include "Patch.h"
#include "SaveState.h"
#include "StubHostTasks.h"
#include "VMManager.h"

#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/MemorySettingsInterface.h"
#include "common/Path.h"
#include "common/ScopedGuard.h"
#include "common/StringUtil.h"
#include "common/Timer.h"

#include "imgui.h"
#include "imgui_internal.h"

#include "fmt/format.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

using namespace std::chrono_literals;

namespace
{
	// Requests are named after what they ask for: "password" and "token" for the two kinds of login, "lbinfo4" for the
	// entries of leaderboard 4, the server's own name for another call, and the path for an image. It has no images.
	class Server
	{
	public:
		Server()
		{
			m_listener = socket(AF_INET, SOCK_STREAM, 0);
			sockaddr_in address = {};
			address.sin_family = AF_INET;
			address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
			socklen_t length = sizeof(address);
			EXPECT_EQ(bind(m_listener, reinterpret_cast<sockaddr*>(&address), length), 0);
			EXPECT_EQ(getsockname(m_listener, reinterpret_cast<sockaddr*>(&address), &length), 0);
			EXPECT_EQ(listen(m_listener, 64), 0);
			m_url = fmt::format("http://127.0.0.1:{}", ntohs(address.sin_port));
			m_accept_thread = std::thread([this] { Accept(); });
		}

		~Server()
		{
			{
				std::lock_guard lock(m_mutex);
				m_closing = true;
				m_changed.notify_all();
			}
			shutdown(m_listener, SHUT_RDWR);
			// A listening socket that is shut down does not wake accept() on every system, a connection does.
			const int wake = socket(AF_INET, SOCK_STREAM, 0);
			sockaddr_in address = {};
			socklen_t length = sizeof(address);
			getsockname(m_listener, reinterpret_cast<sockaddr*>(&address), &length);
			connect(wake, reinterpret_cast<sockaddr*>(&address), length);
			close(wake);
			m_accept_thread.join();
			for (std::thread& thread : m_connection_threads)
				thread.join();
			close(m_listener);
		}

		const std::string& Url() const { return m_url; }

		void Hold(const std::string& name)
		{
			std::lock_guard lock(m_mutex);
			m_held.insert(name);
		}

		void LetGo(const std::string& name)
		{
			std::lock_guard lock(m_mutex);
			m_held.erase(name);
			m_changed.notify_all();
		}

		void LetEverythingGo()
		{
			std::lock_guard lock(m_mutex);
			m_held.clear();
			m_changed.notify_all();
		}

		void ForgetUnlocks()
		{
			std::lock_guard lock(m_mutex);
			m_unlocks.clear();
		}

		// Answers with "service unavailable" from now on, or no longer.
		void Fail(const std::string& name, bool fail = true)
		{
			std::lock_guard lock(m_mutex);
			if (fail)
				m_failing.insert(name);
			else
				m_failing.erase(name);
		}

		// The game also has a bonus set. Its one achievement unlocks in the third frame, and so does the score of its one
		// leaderboard, which counts in hardcore mode only.
		void AddBonusSet()
		{
			std::lock_guard lock(m_mutex);
			m_bonus_set = true;
		}

		// From now on the achievement of the bonus set unlocks when `condition` is true instead.
		void SetBonusCondition(std::string condition)
		{
			std::lock_guard lock(m_mutex);
			m_bonus_condition = std::move(condition);
		}

		int Count(const std::string& name)
		{
			std::lock_guard lock(m_mutex);
			return m_received[name];
		}

		bool WaitFor(const std::string& name, int count)
		{
			std::unique_lock lock(m_mutex);
			return m_changed.wait_for(lock, 10s, [&] { return m_received[name] >= count; });
		}

		// The one token it takes. A login with the password gives it out.
		static constexpr const char* TOKEN = "NewToken";

	private:
		static std::string Parameter(const std::string& body, const std::string& name)
		{
			const std::string text = "&" + body + "&";
			const size_t pos = text.find("&" + name + "=");
			if (pos == std::string::npos)
				return {};
			const size_t start = pos + name.size() + 2;
			return text.substr(start, text.find('&', start) - start);
		}

		static std::string Name(const std::string& path, const std::string& body)
		{
			const std::string call = Parameter(body, "r");
			if (call == "login2")
				return Parameter(body, "p").empty() ? "token" : "password";
			if (call == "lbinfo")
				return call + Parameter(body, "i");
			return call.empty() ? path : call;
		}

		std::string Answer(const std::string& name, const std::string& body, bool bonus_set, const std::string& bonus_condition,
			const std::string& unlocks) const
		{
			if ((name == "password" && Parameter(body, "p") == "Password") || (name == "token" && Parameter(body, "t") == TOKEN))
			{
				return fmt::format(R"({{"Success":true,"User":"User","AvatarUrl":"{}/user.png","Token":"{}","Score":100,"SoftcoreScore":5}})",
					m_url, TOKEN);
			}
			if (name == "token")
				return R"({"Success":false,"Status":401,"Code":"expired_token","Error":"The access token has expired."})";
			if (name == "password")
				return R"({"Success":false,"Status":401,"Code":"invalid_credentials","Error":"Invalid user/password combination."})";
			if (name == "achievementsets")
			{
				const auto leaderboard = [](int id) {
					return fmt::format(R"({{"ID":{},"Title":"Lap {}","Description":"","Mem":"STA:1=0::CAN:1=0::SUB:1=0::VAL:v1","Format":"VALUE"}})",
						id, id);
				};
				const std::string bonus = fmt::format(R"(,{{"AchievementSetId":6,"GameId":9,"Title":"Bonus","Type":"bonus","ImageIconUrl":"{}/set.png",)"
													  R"("Achievements":[{{"ID":8,"Title":"Last","Description":"","Flags":3,"Points":5,"MemAddr":"{}",)"
													  R"("Author":"User","BadgeName":"8","Created":1,"Modified":1}}],)"
													  R"("Leaderboards":[{{"ID":9,"Title":"Dash","Description":"","Mem":"STA:1=1.2.::CAN:1=0::SUB:1=1.3.::VAL:v1","Format":"VALUE"}}]}})",
					m_url, bonus_condition);
				return fmt::format(R"({{"Success":true,"GameId":1,"Title":"Game","ConsoleId":21,"ImageIconUrl":"","RichPresenceGameId":1,)"
								   R"("RichPresencePatch":"","Sets":[{{"AchievementSetId":2,"GameId":1,"Title":null,"Type":"core","ImageIconUrl":"",)"
								   R"("Achievements":[{{"ID":3,"Title":"First","Description":"","Flags":3,"Points":5,"MemAddr":"1=0",)"
								   R"("Author":"User","BadgeName":"7","Created":1,"Modified":1,"BadgeURL":"{}/7.png","BadgeLockedURL":"{}/7_lock.png"}}],)"
								   R"("Leaderboards":[{},{}]}}{}]}})",
					m_url, m_url, leaderboard(4), leaderboard(5), bonus_set ? bonus : "");
			}
			if (name == "awardachievement")
				return fmt::format(R"({{"Success":true,"Score":105,"SoftcoreScore":10,"AchievementID":{},"AchievementsRemaining":0}})", Parameter(body, "a"));
			if (name == "startsession")
				return fmt::format(R"({{"Success":true,"Unlocks":[{}],"HardcoreUnlocks":[],"ServerNow":1}})", unlocks);
			if (name.starts_with("lbinfo"))
			{
				// One entry, by a player named after the leaderboard.
				const std::string id = Parameter(body, "i");
				return fmt::format(R"({{"Success":true,"LeaderboardData":{{"LBID":{0},"GameID":1,"LowerIsBetter":0,"LBTitle":"Lap {0}",)"
								   R"("LBDesc":"","LBFormat":"VALUE","LBMem":"","LBAuthor":"User","LBCreated":"2020-01-01 00:00:00",)"
								   R"("LBUpdated":"2020-01-01 00:00:00","TotalEntries":1,)"
								   R"("Entries":[{{"User":"Player{0}","Rank":1,"Index":1,"Score":1,"DateSubmitted":1}}]}}}})",
					id);
			}
			return {};
		}

		void Accept()
		{
			for (;;)
			{
				const int connection = accept(m_listener, nullptr, nullptr);
				std::lock_guard lock(m_mutex);
				if (m_closing || connection < 0)
				{
					if (connection >= 0)
						close(connection);
					return;
				}
				m_connection_threads.emplace_back([this, connection] {
					Serve(connection);
					close(connection);
				});
			}
		}

		void Serve(int connection)
		{
			std::string request;
			size_t header_end, length = 0;
			char buffer[4096];
			while ((header_end = request.find("\r\n\r\n")) == std::string::npos || request.size() < header_end + 4 + length)
			{
				const ssize_t received = recv(connection, buffer, sizeof(buffer), 0);
				if (received <= 0)
					return;
				request.append(buffer, static_cast<size_t>(received));
				if (const size_t pos = request.find("Content-Length: "); pos != std::string::npos)
					length = static_cast<size_t>(std::atoi(request.c_str() + pos + 16));
			}

			const size_t path_start = request.find(' ') + 1;
			const std::string path = request.substr(path_start, request.find(' ', path_start) - path_start);
			const std::string body = request.substr(header_end + 4);
			const std::string name = Name(path, body);
			bool fail, bonus_set;
			std::string bonus_condition, unlocks;
			{
				std::unique_lock lock(m_mutex);
				m_received[name]++;
				m_changed.notify_all();
				m_changed.wait(lock, [&] { return m_closing || !m_held.contains(name); });
				fail = m_failing.contains(name);
				bonus_set = m_bonus_set;
				bonus_condition = m_bonus_condition;
				if (name == "awardachievement" && !fail)
					m_unlocks = fmt::format(R"({{"ID":{},"When":1}})", Parameter(body, "a"));
				unlocks = m_unlocks;
			}

			const std::string answer = fail ? std::string() : Answer(name, body, bonus_set, bonus_condition, unlocks);
			const std::string response = fmt::format("HTTP/1.1 {}\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}",
				fail ? "503 Service Unavailable" : (answer.empty() ? "404 Not Found" : "200 OK"), answer.size(), answer);
			send(connection, response.data(), response.size(), MSG_NOSIGNAL);
		}

		int m_listener;
		std::string m_url;
		std::mutex m_mutex;
		std::condition_variable m_changed;
		std::set<std::string> m_held;
		std::set<std::string> m_failing;
		bool m_bonus_set = false;
		std::string m_bonus_condition = "1=1.3."; // true in the third frame
		std::string m_unlocks; // the last achievement the player has unlocked
		std::map<std::string, int> m_received;
		bool m_closing = false;
		std::vector<std::thread> m_connection_threads;
		std::thread m_accept_thread;
	};

	// The secrets settings layer, which the process can set only once.
	SettingsInterface& Secrets()
	{
		static MemorySettingsInterface s_secrets;
		if (!Host::Internal::GetSecretsSettingsLayer())
			Host::Internal::SetSecretsSettingsLayer(&s_secrets);
		return *Host::Internal::GetSecretsSettingsLayer();
	}

	class AchievementsClient : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			m_dir = Path::Combine(testing::TempDir(),
				std::string("achievements_client_") + testing::UnitTest::GetInstance()->current_test_info()->name());
			std::error_code ec;
			std::filesystem::remove_all(m_dir, ec);
			ASSERT_TRUE(FileSystem::CreateDirectoryPath(m_dir.c_str(), true));
			m_old_cache = std::exchange(EmuFolders::Cache, m_dir);
			m_old_config = EmuConfig.Achievements;
			EmuConfig.Achievements.Enabled = true;
			EmuConfig.Achievements.HardcoreMode = false;
			EmuConfig.Achievements.Notifications = false;
			EmuConfig.Achievements.SoundEffects = false;

			Clear(StubHost::BaseSettings());
			Clear(Secrets());
			StubHost::BaseSettings().SetStringValue("Achievements", "Host", m_server.Url().c_str());
			VMManager::Internal::SetStateForTests(VMState::Paused);
			s_messages.clear();
			ImGuiManager::SetOSDMessageHook([](std::string_view, std::string_view text, float) { s_messages.append(text).append("\n"); });
			StubHost::TakeLoginRequests();
		}

		void TearDown() override
		{
			m_server.LetEverythingGo();
			Achievements::Shutdown(false);
			Achievements::WaitForSubmissions(10.0f);
			ImGuiManager::SetOSDMessageHook(nullptr);
			VMManager::Internal::SetStateForTests(VMState::Shutdown);
			StubHost::TakeCpuThreadTasks();
			Clear(StubHost::BaseSettings());
			Clear(Secrets());
			EmuConfig.Achievements = m_old_config;
			EmuFolders::Cache = m_old_cache;
			std::error_code ec;
			std::filesystem::remove_all(m_dir, ec);
		}

		static void Clear(SettingsInterface& settings)
		{
			for (const char* key : {"Username", "Token", "LoginTimestamp", "Host", "LastScore", "LastScoreSoftcore"})
				settings.DeleteValue("Achievements", key);
		}

		static void SaveLogin(const char* token)
		{
			StubHost::BaseSettings().SetStringValue("Achievements", "Username", "User");
			Secrets().SetStringValue("Achievements", "Token", token);
		}

		// A game is running.
		static void StartGame()
		{
			ASSERT_TRUE(Achievements::Initialize());
			Achievements::SetGameHashForTests("0123456789abcdef0123456789abcdef");
		}

		static void StartGameLoggedIn()
		{
			SaveLogin(Server::TOKEN);
			ASSERT_NO_FATAL_FAILURE(StartGame());
			ASSERT_TRUE(PollUntil(&Achievements::HasActiveGame));
		}

		// Polls as the emulator does once a frame.
		static bool PollUntil(const std::function<bool()>& condition)
		{
			Common::Timer timer;
			while (!condition())
			{
				if (timer.GetTimeSeconds() > 10.0)
					return false;
				Achievements::IdleUpdate();
				std::this_thread::sleep_for(1ms);
			}
			return true;
		}

		static void PollFor(std::chrono::milliseconds time)
		{
			const auto end = std::chrono::steady_clock::now() + time;
			PollUntil([end] { return std::chrono::steady_clock::now() >= end; });
		}

		static std::future<std::string> LogIn()
		{
			return std::async(std::launch::async, [] {
				Error error;
				return Achievements::Login("User", "Password", &error) ? std::string("logged in") : error.GetDescription();
			});
		}

		static std::string LoggedInAs()
		{
			const auto lock = Achievements::GetLock();
			const char* name = Achievements::GetLoggedInUserName();
			return name ? name : "";
		}

		// Whether `function` returns while the server holds its answers back. If not, the server lets them go, so that it
		// ends.
		bool Returns(const std::function<void()>& function)
		{
			std::future<void> call = std::async(std::launch::async, function);
			const bool returned = call.wait_for(5s) == std::future_status::ready;
			if (!returned)
				m_server.LetEverythingGo();
			call.get();
			return returned;
		}

		// What the player was told on the screen. The thread that polls says it.
		static const std::string& Messages() { return s_messages; }

		Server m_server;
		std::string m_dir;

	private:
		static inline std::string s_messages;
		std::string m_old_cache;
		Pcsx2Config::AchievementsOptions m_old_config;
	};
} // namespace

// ------------------------------------------------------------------ logging in

TEST_F(AchievementsClient, TheGameGoesOnWhileThePlayerLogsIn)
{
	ASSERT_NO_FATAL_FAILURE(StartGame());
	m_server.Hold("password");
	std::future<std::string> login = LogIn();
	ASSERT_TRUE(m_server.WaitFor("password", 1));

	std::future<void> frame = std::async(std::launch::async, &Achievements::IdleUpdate);
	EXPECT_EQ(frame.wait_for(5s), std::future_status::ready) << "the frame waited for the server";

	m_server.LetGo("password");
	EXPECT_EQ(login.get(), "logged in");
	EXPECT_TRUE(PollUntil(&Achievements::HasActiveGame)) << "the game's achievements were not loaded after the login";
	EXPECT_EQ(LoggedInAs(), "User");
	EXPECT_EQ(StubHost::BaseSettings().GetStringValue("Achievements", "Username"), "User");
	EXPECT_EQ(Secrets().GetStringValue("Achievements", "Token"), Server::TOKEN);
}

TEST_F(AchievementsClient, APlayerCanLogInWithNoGame)
{
	EXPECT_EQ(LogIn().get(), "logged in");
	EXPECT_EQ(Secrets().GetStringValue("Achievements", "Token"), Server::TOKEN);
	EXPECT_FALSE(Achievements::IsActive());
}

// The token of the last session has expired. The player types the password while the server has yet to say so.
TEST_F(AchievementsClient, ALoginWhileTheSavedOneIsOnItsWayIsNotLost)
{
	SaveLogin("OldToken");
	m_server.Hold("token");
	ASSERT_NO_FATAL_FAILURE(StartGame());
	ASSERT_TRUE(PollUntil([this] { return m_server.Count("token") == 1; }));

	EXPECT_EQ(LogIn().get(), "logged in");
	m_server.LetGo("token");
	EXPECT_TRUE(PollUntil(&Achievements::HasActiveGame));
	EXPECT_EQ(LoggedInAs(), "User");
}

TEST_F(AchievementsClient, ALogoutEndsALoginThatWaits)
{
	SaveLogin("OldToken");
	m_server.Hold("token");
	ASSERT_NO_FATAL_FAILURE(StartGame());
	ASSERT_TRUE(PollUntil([this] { return m_server.Count("token") == 1; }));
	EXPECT_EQ(LogIn().get(), "logged in");

	Achievements::Logout();
	m_server.LetGo("token");
	PollFor(300ms);
	EXPECT_EQ(LoggedInAs(), "");
	EXPECT_EQ(m_server.Count("token"), 1);
}

// The server has yet to answer the login with the saved token. Its answer comes after the logout.
TEST_F(AchievementsClient, ALogoutBeforeTheAnswerIsNotAFailedLogin)
{
	SaveLogin(Server::TOKEN);
	m_server.Hold("token");
	ASSERT_NO_FATAL_FAILURE(StartGame());
	ASSERT_TRUE(PollUntil([this] { return m_server.Count("token") == 1; }));

	Achievements::Logout();
	m_server.LetGo("token");
	PollFor(300ms);
	EXPECT_EQ(LoggedInAs(), "");
	EXPECT_EQ(Messages(), "");
	EXPECT_EQ(StubHost::TakeLoginRequests(), 0) << "the player was told that the saved login is no longer valid";
}

TEST_F(AchievementsClient, APlayerCanLogInAgainBeforeTheAnswerToTheLoginBeforeTheLogout)
{
	SaveLogin("OldToken");
	m_server.Hold("token");
	ASSERT_NO_FATAL_FAILURE(StartGame());
	ASSERT_TRUE(PollUntil([this] { return m_server.Count("token") == 1; }));

	Achievements::Logout();
	EXPECT_EQ(LogIn().get(), "logged in");
	m_server.LetGo("token");
	EXPECT_TRUE(PollUntil([] { return LoggedInAs() == "User"; }));
	EXPECT_EQ(Messages(), "");
	EXPECT_EQ(StubHost::TakeLoginRequests(), 0);
}

TEST_F(AchievementsClient, LibraryShowsScoresWithoutARunningClientUntilLogout)
{
	ASSERT_EQ(LogIn().get(), "logged in");
	EXPECT_NE(Achievements::GetAchievementsAsJSON().find(R"("score":100,"softcoreScore":5)"), std::string::npos);
	Achievements::Logout();
	EXPECT_FALSE(Secrets().ContainsValue("Achievements", "LastScore"));
	EXPECT_FALSE(Secrets().ContainsValue("Achievements", "LastScoreSoftcore"));
}

TEST_F(AchievementsClient, SavedLoginRefreshesLibraryScores)
{
	Secrets().SetIntValue("Achievements", "LastScore", 7);
	Secrets().SetIntValue("Achievements", "LastScoreSoftcore", 3);
	ASSERT_NO_FATAL_FAILURE(StartGameLoggedIn());
	Achievements::Shutdown(false);
	EXPECT_NE(Achievements::GetAchievementsAsJSON().find(R"("score":100,"softcoreScore":5)"), std::string::npos);
}

TEST_F(AchievementsClient, LateReplyLeavesAnotherAccountsScoresAlone)
{
	SaveLogin(Server::TOKEN);
	m_server.Hold("token");
	ASSERT_NO_FATAL_FAILURE(StartGame());
	ASSERT_TRUE(PollUntil([this] { return m_server.Count("token") == 1; }));
	SaveLogin("Replacement");
	Secrets().SetIntValue("Achievements", "LastScore", 17);
	m_server.LetGo("token");
	ASSERT_TRUE(PollUntil(&Achievements::HasActiveGame));
	EXPECT_EQ(Secrets().GetIntValue("Achievements", "LastScore", -1), 17);
}

// Android keeps the name with the token too, and puts it back at the next start.
TEST_F(AchievementsClient, ALogoutForgetsTheNameKeptWithTheToken)
{
	SaveLogin(Server::TOKEN);
	Secrets().SetStringValue("Achievements", "Username", "User");
	Achievements::Logout();
	EXPECT_FALSE(Secrets().ContainsValue("Achievements", "Token"));
	EXPECT_FALSE(Secrets().ContainsValue("Achievements", "Username"));
}

TEST_F(AchievementsClient, ASavedLoginThatHasExpiredAsksForANewOne)
{
	SaveLogin("OldToken");
	ASSERT_NO_FATAL_FAILURE(StartGame());
	int requests = 0;
	EXPECT_TRUE(PollUntil([&requests] { return (requests += StubHost::TakeLoginRequests()) != 0; }));
	EXPECT_EQ(requests, 1);
	EXPECT_EQ(Messages(), "Achievements error: Login failed: The access token has expired.\n");
}

TEST_F(AchievementsClient, AGameThatDoesNotLoadIsReported)
{
	SaveLogin(Server::TOKEN);
	m_server.Fail("achievementsets");
	ASSERT_NO_FATAL_FAILURE(StartGame());
	EXPECT_TRUE(PollUntil([] { return Messages().starts_with("Achievements error: Loading game failed: "); })) << Messages();
}

// A frontend that does not poll while no game runs calls this after a login.
TEST_F(AchievementsClient, AFlushFinishesTheLoginOfTheRunningClient)
{
	VMManager::Internal::SetStateForTests(VMState::Shutdown);
	ASSERT_TRUE(Achievements::Initialize());
	EXPECT_EQ(LogIn().get(), "logged in");
	EXPECT_TRUE(Achievements::FlushPendingRequests(10.0f));
	EXPECT_EQ(LoggedInAs(), "User");
}

// ------------------------------------------------------------------ the menu's snapshot

TEST_F(AchievementsClient, TheMenuDoesNotWaitForTheServer)
{
	ASSERT_NO_FATAL_FAILURE(StartGameLoggedIn());
	const std::string item = R"("title":"First")";
	EXPECT_NE(Achievements::GetAchievementsAsJSON().find(item), std::string::npos);

	std::unique_lock busy = Achievements::GetLock();
	std::future<std::string> menu = std::async(std::launch::async, &Achievements::GetAchievementsAsJSON);
	EXPECT_EQ(menu.wait_for(5s), std::future_status::ready) << "the menu waited for the client";
	busy.unlock();
	const std::string json = menu.get();
	EXPECT_EQ(json.find(item), std::string::npos);
	EXPECT_NE(json.find(R"("active":false,"loggedIn":true)"), std::string::npos) << json;
}

// The client is busy for a moment in every frame.
TEST_F(AchievementsClient, AFrameInProgressDoesNotEmptyTheMenu)
{
	ASSERT_NO_FATAL_FAILURE(StartGameLoggedIn());

	// More than one try, for a machine that does not run this thread for a while.
	bool shown = false;
	for (int i = 0; i < 10 && !shown; i++)
	{
		std::unique_lock busy = Achievements::GetLock();
		std::future<std::string> menu = std::async(std::launch::async, &Achievements::GetAchievementsAsJSON);
		std::this_thread::sleep_for(5ms);
		busy.unlock();
		shown = menu.get().find(R"("title":"First")") != std::string::npos;
	}
	EXPECT_TRUE(shown);
}

// ------------------------------------------------------------------ states

namespace
{
	// A state that was saved one frame before the achievement of the bonus set unlocks.
	class AchievementsState : public AchievementsClient
	{
	protected:
		void SetUp() override
		{
			ASSERT_NO_FATAL_FAILURE(AchievementsClient::SetUp());
			m_server.AddBonusSet();
			EmuConfig.Achievements.BonusSets = true;
			ASSERT_NO_FATAL_FAILURE(StartGameLoggedIn());
			Frames(2);
			m_state = Save();
			ASSERT_FALSE(m_state.empty());
			ASSERT_FALSE(IsUnlocked());
		}

		static void Frames(int count)
		{
			for (int i = 0; i < count; i++)
				Achievements::RunAchievementsForTests();
		}

		static std::vector<u8> Save()
		{
			std::vector<u8> buffer;
			memSavingState writer(buffer);
			Achievements::SaveState(writer);
			return buffer;
		}

		static bool IsUnlocked()
		{
			std::vector<Achievements::AchievementInfo> list;
			Achievements::GetCurrentAchievementList(&list);
			return std::any_of(list.begin(), list.end(), [](const auto& i) { return i.id == 8 && i.unlocked != 0; });
		}

		// Runs the game again, up to a request that the server does not answer.
		void StartAgain(const std::string& held)
		{
			Achievements::Shutdown(false);
			const int count = m_server.Count(held);
			m_server.Hold(held);
			ASSERT_NO_FATAL_FAILURE(StartGame());
			ASSERT_TRUE(PollUntil([&] { return m_server.Count(held) > count; }));
		}

		// Runs the game again without a login. The player then logs in, and the server does not answer the token.
		void LogInAgain()
		{
			Achievements::Shutdown(false);
			StubHost::BaseSettings().DeleteValue("Achievements", "Username");
			ASSERT_NO_FATAL_FAILURE(StartGame());
			const int count = m_server.Count("token");
			m_server.Hold("token");
			ASSERT_EQ(LogIn().get(), "logged in");
			ASSERT_TRUE(PollUntil([&] { return m_server.Count("token") > count; }));
		}

		std::vector<u8> m_state;
	};
} // namespace

TEST_F(AchievementsState, LoadsWhileTheServerDoesNotAnswer)
{
	int unlocks = 0;
	for (const char* held : {"token", "achievementsets", "startsession"})
	{
		SCOPED_TRACE(held);
		unlocks++;
		ASSERT_NO_FATAL_FAILURE(StartAgain(held));
		EXPECT_TRUE(Returns([this] { Achievements::LoadState(m_state); })) << "the state waited for the server";

		// Its progress is there when the set arrives.
		m_server.LetGo(held);
		ASSERT_TRUE(PollUntil(&Achievements::HasActiveGame));
		EXPECT_FALSE(IsUnlocked());
		Frames(1);
		EXPECT_TRUE(IsUnlocked()) << "the progress of the state was lost";
		ASSERT_TRUE(PollUntil([&] { return m_server.Count("awardachievement") == unlocks; }));
		m_server.ForgetUnlocks();
	}
}

TEST_F(AchievementsState, LoadsWhileABadgeIsOnItsWay)
{
	Achievements::Shutdown(false);
	const int count = m_server.Count("/7_lock.png");
	m_server.Hold("/7_lock.png");
	ASSERT_NO_FATAL_FAILURE(StartGameLoggedIn());
	EXPECT_FALSE(IsUnlocked()); // asks for the badges
	ASSERT_TRUE(PollUntil([&] { return m_server.Count("/7_lock.png") > count; }));

	EXPECT_TRUE(Returns([this] { Achievements::LoadState(m_state); })) << "the state waited for a badge";
	Frames(1);
	EXPECT_TRUE(IsUnlocked());
}

// The game goes on while the set is on its way.
TEST_F(AchievementsState, WhatHappensBeforeTheSetArrivesCounts)
{
	Achievements::Shutdown(false);
	const std::unique_ptr<void, decltype(&std::free)> memory(std::calloc(1, sizeof(EEVM_MemoryAllocMess)), &std::free);
	EEVM_MemoryAllocMess* const old_memory = std::exchange(eeMem, static_cast<EEVM_MemoryAllocMess*>(memory.get()));
	const ScopedGuard restore = [old_memory]() { eeMem = old_memory; };
	m_server.SetBonusCondition("d0xH000010=0_0xH000010=1"); // the byte at 0x10 goes from 0 to 1
	ASSERT_NO_FATAL_FAILURE(StartGameLoggedIn());
	Frames(2);
	m_state = Save();

	ASSERT_NO_FATAL_FAILURE(StartAgain("achievementsets"));
	EXPECT_TRUE(Returns([this] { Achievements::LoadState(m_state); }));
	eeMem->Main[0x10] = 1;
	m_server.LetGo("achievementsets");
	ASSERT_TRUE(PollUntil(&Achievements::HasActiveGame));
	Frames(1);
	EXPECT_TRUE(IsUnlocked());
}

// The player logs in while the game runs, and loads a state before the server has answered.
TEST_F(AchievementsState, KeepsItsProgressForALogin)
{
	ASSERT_NO_FATAL_FAILURE(LogInAgain());
	EXPECT_TRUE(Returns([this] { Achievements::LoadState(m_state); })) << "the state waited for the server";
	m_server.LetGo("token");
	ASSERT_TRUE(PollUntil(&Achievements::HasActiveGame));
	Frames(1);
	EXPECT_TRUE(IsUnlocked()) << "the progress of the state was lost";
}

TEST_F(AchievementsState, ALoginThatFailsEndsItsProgress)
{
	ASSERT_NO_FATAL_FAILURE(LogInAgain());
	EXPECT_TRUE(Returns([this] { Achievements::LoadState(m_state); }));
	m_server.Fail("token");
	m_server.LetGo("token");
	ASSERT_TRUE(PollUntil([] { return StubHost::TakeLoginRequests() != 0; }));

	m_server.Fail("token", false);
	ASSERT_EQ(LogIn().get(), "logged in");
	ASSERT_TRUE(PollUntil(&Achievements::HasActiveGame));
	Frames(1);
	EXPECT_FALSE(IsUnlocked()) << "a later login got the progress of the state";
}

TEST_F(AchievementsState, ASetThatDoesNotLoadEndsItsProgress)
{
	ASSERT_NO_FATAL_FAILURE(StartAgain("achievementsets"));
	EXPECT_TRUE(Returns([this] { Achievements::LoadState(m_state); }));
	m_server.Fail("achievementsets");
	m_server.LetGo("achievementsets");
	ASSERT_TRUE(PollUntil([] { return Messages().starts_with("Achievements error: Loading game failed: "); })) << Messages();

	// A login loads the set again.
	m_server.Fail("achievementsets", false);
	ASSERT_EQ(LogIn().get(), "logged in");
	ASSERT_TRUE(PollUntil(&Achievements::HasActiveGame));
	Frames(1);
	EXPECT_FALSE(IsUnlocked()) << "a set that was loaded later got the progress of the state";
}

// The player has unlocked the achievement since the state was saved.
TEST_F(AchievementsState, DoesNotUnlockAgainWhatThePlayerHas)
{
	Frames(1);
	ASSERT_TRUE(IsUnlocked());
	ASSERT_TRUE(PollUntil([this] { return m_server.Count("awardachievement") == 1; }));

	ASSERT_NO_FATAL_FAILURE(StartAgain("startsession"));
	EXPECT_TRUE(Returns([this] { Achievements::LoadState(m_state); }));
	m_server.LetGo("startsession");
	ASSERT_TRUE(PollUntil(&Achievements::HasActiveGame));
	EXPECT_TRUE(IsUnlocked());
	Frames(5);
	PollFor(100ms);
	EXPECT_EQ(m_server.Count("awardachievement"), 1);
}

TEST_F(AchievementsState, SavedAgainBeforeTheSetArrivesKeepsItsProgress)
{
	ASSERT_NO_FATAL_FAILURE(StartAgain("achievementsets"));
	EXPECT_TRUE(Returns([this] { Achievements::LoadState(m_state); }));
	EXPECT_EQ(Save(), m_state);
}

TEST_F(AchievementsState, AResetBeforeTheSetArrivesEndsItsProgress)
{
	ASSERT_NO_FATAL_FAILURE(StartAgain("achievementsets"));
	EXPECT_TRUE(Returns([this] { Achievements::LoadState(m_state); }));
	Achievements::ResetClient();
	m_server.LetGo("achievementsets");
	ASSERT_TRUE(PollUntil(&Achievements::HasActiveGame));
	Frames(1);
	EXPECT_FALSE(IsUnlocked()) << "the game started again with the progress of the state";
}

TEST_F(AchievementsState, ClosingTheGameBeforeTheSetArrivesEndsItsProgress)
{
	ASSERT_NO_FATAL_FAILURE(StartAgain("achievementsets"));
	EXPECT_TRUE(Returns([this] { Achievements::LoadState(m_state); }));
	ASSERT_NO_FATAL_FAILURE(StartAgain("achievementsets"));
	m_server.LetGo("achievementsets");
	ASSERT_TRUE(PollUntil(&Achievements::HasActiveGame));
	Frames(1);
	EXPECT_FALSE(IsUnlocked()) << "the game started again with the progress of the state";
}

// A login loads the set again.
TEST_F(AchievementsState, ItsProgressIsRestoredOnce)
{
	ASSERT_NO_FATAL_FAILURE(StartAgain("achievementsets"));
	EXPECT_TRUE(Returns([this] { Achievements::LoadState(m_state); }));
	m_server.LetGo("achievementsets");
	ASSERT_TRUE(PollUntil(&Achievements::HasActiveGame));

	const int count = m_server.Count("startsession");
	ASSERT_EQ(LogIn().get(), "logged in");
	ASSERT_TRUE(PollUntil([&] { return m_server.Count("startsession") > count && Achievements::HasActiveGame(); }));
	Frames(1);
	EXPECT_FALSE(IsUnlocked()) << "the set got the progress of the state a second time";
}

// A state without progress is loaded after one with it.
TEST_F(AchievementsState, TheLastOneLoadedCounts)
{
	ASSERT_NO_FATAL_FAILURE(StartAgain("achievementsets"));
	EXPECT_TRUE(Returns([this] {
		Achievements::LoadState(m_state);
		Achievements::LoadState({});
	}));
	m_server.LetGo("achievementsets");
	ASSERT_TRUE(PollUntil(&Achievements::HasActiveGame));
	Frames(1);
	EXPECT_FALSE(IsUnlocked());
}

TEST_F(AchievementsState, ALogoutBeforeTheSetArrivesEndsItsProgress)
{
	ASSERT_NO_FATAL_FAILURE(StartAgain("achievementsets"));
	EXPECT_TRUE(Returns([this] { Achievements::LoadState(m_state); }));
	Achievements::Logout();
	m_server.LetGo("achievementsets");
	EXPECT_TRUE(Achievements::FlushPendingRequests(10.0f)) << "the client still loads the set";
	EXPECT_FALSE(Achievements::HasActiveGame());

	ASSERT_EQ(LogIn().get(), "logged in");
	ASSERT_TRUE(PollUntil(&Achievements::HasActiveGame));
	Frames(1);
	EXPECT_FALSE(IsUnlocked()) << "the next login got the progress of the state";
}

// ------------------------------------------------------------------ shutting down

TEST_F(AchievementsClient, AShutdownDoesNotWaitForTheServer)
{
	for (const char* held : {"token", "achievementsets", "startsession", "/7_lock.png"})
	{
		SCOPED_TRACE(held);
		m_server.Hold(held);
		SaveLogin(Server::TOKEN);
		ASSERT_NO_FATAL_FAILURE(StartGame());
		std::vector<Achievements::AchievementInfo> list;
		ASSERT_TRUE(PollUntil([&] {
			Achievements::GetCurrentAchievementList(&list); // asks for the badge
			return m_server.Count(held) != 0;
		}));
		EXPECT_TRUE(Returns([] { Achievements::Shutdown(false); }));
		EXPECT_FALSE(Achievements::IsActive());
		EXPECT_EQ(Messages(), "");
		EXPECT_EQ(StubHost::TakeLoginRequests(), 0);
		m_server.LetEverythingGo();
	}
}

TEST_F(AchievementsState, AnUnlockOnItsWayOutlivesAShutdown)
{
	m_server.Hold("awardachievement");
	Frames(1);
	ASSERT_TRUE(PollUntil([this] { return m_server.Count("awardachievement") == 1; }));
	EXPECT_TRUE(Returns([] { Achievements::Shutdown(false); })) << "the shutdown waited for the server";

	// The server could not take it, and gets it again.
	m_server.Fail("awardachievement");
	m_server.LetGo("awardachievement");
	EXPECT_TRUE(m_server.WaitFor("awardachievement", 2)) << "the unlock was lost";
}

// The program ends. It gives the server some time to answer, and no more.
TEST_F(AchievementsState, TheEndOfTheProgramWaitsALittleForAnUnlock)
{
	m_server.Hold("awardachievement");
	Frames(1);
	ASSERT_TRUE(PollUntil([this] { return m_server.Count("awardachievement") == 1; }));
	EXPECT_TRUE(Returns([] { Achievements::Shutdown(false); }));

	Common::Timer timer;
	EXPECT_TRUE(Returns([] { Achievements::WaitForSubmissions(0.5f); })) << "it waited until the server answered";
	EXPECT_GE(timer.GetTimeSeconds(), 0.5) << "the unlock was not given its time";
	EXPECT_EQ(m_server.Count("awardachievement"), 1);
}

// An app that lives on after a game waits with a flush before it ends or sleeps.
TEST_F(AchievementsState, AFlushWaitsForAnUnlockThatOutlivesAShutdown)
{
	m_server.Hold("awardachievement");
	Frames(1);
	ASSERT_TRUE(PollUntil([this] { return m_server.Count("awardachievement") == 1; }));
	EXPECT_TRUE(Returns([] { Achievements::Shutdown(false); }));
	EXPECT_FALSE(Achievements::FlushPendingRequests(0.2f)) << "no game is open, and the unlock was forgotten";

	ASSERT_NO_FATAL_FAILURE(StartGameLoggedIn());
	EXPECT_FALSE(Achievements::FlushPendingRequests(0.2f)) << "the next game is open, and the unlock was forgotten";

	// The server could not take it, and gets it again. No flush has dropped it.
	m_server.Fail("awardachievement");
	m_server.LetGo("awardachievement");
	EXPECT_TRUE(m_server.WaitFor("awardachievement", 2)) << "the unlock was lost";
	EXPECT_TRUE(Achievements::FlushPendingRequests(10.0f)) << "nothing is left, and it waited";
}

TEST_F(AchievementsState, AScoreOnItsWayOutlivesAShutdown)
{
	// Hardcore mode stays off with a server at 127.0.0.1. This is the same one under another name.
	Achievements::Shutdown(false);
	StubHost::BaseSettings().SetStringValue(
		"Achievements", "Host", StringUtil::ReplaceAll(m_server.Url(), "127.0.0.1", "0.0.0.0").c_str());
	EmuConfig.Achievements.HardcoreMode = true;
	ASSERT_NO_FATAL_FAILURE(StartGame());
	ASSERT_TRUE(Achievements::ResetHardcoreMode(true));
	ASSERT_TRUE(PollUntil(&Achievements::HasActiveGame));

	m_server.Hold("submitlbentry");
	Frames(3);
	ASSERT_TRUE(PollUntil([this] { return m_server.Count("submitlbentry") == 1; }));
	EXPECT_TRUE(Returns([] { Achievements::Shutdown(false); })) << "the shutdown waited for the server";
	m_server.Fail("submitlbentry");
	m_server.LetGo("submitlbentry");
	EXPECT_TRUE(m_server.WaitFor("submitlbentry", 2)) << "the score was lost";
}

// ------------------------------------------------------------------ badges

TEST_F(AchievementsClient, ABadgeTheServerDoesNotHaveIsAskedForOnceAGame)
{
	ASSERT_NO_FATAL_FAILURE(StartGameLoggedIn());

	std::vector<Achievements::AchievementInfo> list;
	const auto asked = [this] { return m_server.Count("/7_lock.png"); };
	ASSERT_TRUE(Achievements::GetCurrentAchievementList(&list));
	ASSERT_EQ(list.size(), 1u);
	EXPECT_EQ(Path::GetFileName(list[0].badge_path), "achievement_7_lock.png");
	ASSERT_TRUE(PollUntil([&] { return asked() == 1; }));
	for (int i = 0; i < 5; i++)
	{
		PollFor(20ms);
		ASSERT_TRUE(Achievements::GetCurrentAchievementList(&list));
	}
	EXPECT_EQ(asked(), 1);

	// The next game asks again.
	EXPECT_EQ(LogIn().get(), "logged in");
	ASSERT_TRUE(PollUntil([this] { return m_server.Count("startsession") == 2; }));
	ASSERT_TRUE(PollUntil(&Achievements::HasActiveGame));
	ASSERT_TRUE(Achievements::GetCurrentAchievementList(&list));
	EXPECT_TRUE(PollUntil([&] { return asked() == 2; }));
}

TEST_F(AchievementsClient, ABadgeIsNotAskedForWhileItIsOnItsWay)
{
	ASSERT_NO_FATAL_FAILURE(StartGameLoggedIn());

	std::vector<Achievements::AchievementInfo> list;
	const auto asked = [this] { return m_server.Count("/7_lock.png"); };
	m_server.Hold("/7_lock.png");
	m_server.Fail("/7_lock.png");
	for (int i = 0; i < 5; i++)
	{
		ASSERT_TRUE(Achievements::GetCurrentAchievementList(&list));
		PollFor(20ms);
	}
	EXPECT_EQ(asked(), 1);

	// That one fails, and the next look at the list asks again.
	m_server.LetGo("/7_lock.png");
	EXPECT_TRUE(PollUntil([&] { return Achievements::GetCurrentAchievementList(&list) && asked() >= 2; }));
}

// ------------------------------------------------------------------ Big Picture

namespace
{
	// What Big Picture draws, in a real ImGui context with no renderer.
	class AchievementsPage : public AchievementsClient
	{
	protected:
		void SetUp() override
		{
			ASSERT_NO_FATAL_FAILURE(AchievementsClient::SetUp());
			m_context = ImGui::CreateContext();
			ImGuiIO& io = ImGui::GetIO();
			io.IniFilename = nullptr;
			io.DisplaySize = ImVec2(1280.0f, 720.0f);
			io.DeltaTime = 1.0f / 60.0f;
			io.BackendFlags |= ImGuiBackendFlags_HasGamepad | ImGuiBackendFlags_RendererHasTextures;
			ImFont* font = io.Fonts->AddFontDefault();
			ImGuiFullscreen::g_standard_font = {font, 14.0f};
			ImGuiFullscreen::g_medium_font = {font, 14.0f};
			ImGuiFullscreen::g_large_font = {font, 22.0f};
			ImGuiFullscreen::SetTheme("Dark");
			ImGuiFullscreen::UpdateLayoutScale();
		}

		void TearDown() override
		{
			Achievements::ClearUIState();
			m_server.LetEverythingGo(); // a password still on its way is waited for
			FullscreenUI::Shutdown(true);
			ImGuiFullscreen::ClearToast();
			ImGui::DestroyContext(m_context);
			ImGuiFullscreen::g_standard_font = {};
			ImGuiFullscreen::g_medium_font = {};
			ImGuiFullscreen::g_large_font = {};
			AchievementsClient::TearDown();
		}

		static void Frame(void (*draw)())
		{
			ImGui::NewFrame();
			ImGuiFullscreen::BeginLayout();
			draw();
			ImGuiFullscreen::EndLayout();
			ImGui::EndFrame();
			ImGuiFullscreen::ResetCloseMenuIfNeeded();
			for (ImTextureData* texture : ImGui::GetPlatformIO().Textures)
			{
				if (texture->Status == ImTextureStatus_WantCreate || texture->Status == ImTextureStatus_WantUpdates)
				{
					texture->SetTexID(static_cast<ImTextureID>(1));
					texture->SetStatus(ImTextureStatus_OK);
				}
			}
		}

	private:
		ImGuiContext* m_context = nullptr;
	};

	class AchievementsList : public AchievementsPage
	{
	protected:
		static void Frame()
		{
			AchievementsPage::Frame(&Achievements::DrawAchievementsWindow);
			std::this_thread::sleep_for(2ms);
		}
	};

	class LoginWindow : public AchievementsPage
	{
	protected:
		void SetUp() override
		{
			ASSERT_NO_FATAL_FAILURE(AchievementsPage::SetUp());
			FullscreenUI::s_achievements_login_open = true;
			StringUtil::Strlcpy(FullscreenUI::s_achievements_login_username, "User", sizeof(FullscreenUI::s_achievements_login_username));
			StringUtil::Strlcpy(FullscreenUI::s_achievements_login_password, "Password", sizeof(FullscreenUI::s_achievements_login_password));
		}

		void TearDown() override
		{
			AchievementsPage::TearDown();
			FullscreenUI::s_achievements_login_open = false;
			FullscreenUI::s_achievements_login_logging_in = false;
			FullscreenUI::s_achievements_login_show_dismiss = false;
			FullscreenUI::s_achievements_login_username[0] = 0;
			FullscreenUI::s_achievements_login_password[0] = 0;
		}

		static void PressLogin()
		{
			for (int i = 0; i < 2; i++)
				Frame(&FullscreenUI::DrawAchievementsLoginWindow);
			const auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
			ASSERT_FALSE(popups.empty());
			ImGui::ActivateItemByID(popups.back().Window->GetID("Login"));
			for (int i = 0; i < 2; i++)
				Frame(&FullscreenUI::DrawAchievementsLoginWindow);
		}

		// Runs what is posted for the CPU thread until the window no longer says that it is logging in.
		static void WaitForTheAnswer()
		{
			Common::Timer timer;
			while (FullscreenUI::s_achievements_login_logging_in && timer.GetTimeSeconds() < 10.0)
			{
				for (const StubHost::CpuThreadTask& task : StubHost::TakeCpuThreadTasks())
					task.function();
				std::this_thread::sleep_for(1ms);
			}
			ASSERT_FALSE(FullscreenUI::s_achievements_login_logging_in);
		}
	};
} // namespace

TEST_F(AchievementsList, TheNoticeForAMasteredSetAsksAgainForABadgeThatFailed)
{
	m_server.AddBonusSet();
	m_server.Fail("/set.png");
	EmuConfig.Achievements.BonusSets = true;
	EmuConfig.Achievements.Notifications = true;
	ASSERT_NO_FATAL_FAILURE(StartGameLoggedIn());

	// The page lists the sets, each with its badge. It asks for one each time it is opened.
	const auto asked = [this] { return m_server.Count("/set.png"); };
	for (int opened = 1; opened <= 2; opened++)
	{
		ASSERT_TRUE(Achievements::PrepareAchievementsWindow());
		for (int i = 0; i < 5000 && asked() < opened; i++)
			Frame();
		for (int i = 0; i < 50; i++)
			Frame();
		EXPECT_EQ(asked(), opened) << "once for all the frames";
	}

	ASSERT_TRUE(PollUntil([this] {
		Achievements::RunAchievementsForTests();
		return m_server.Count("awardachievement") == 1;
	}));
	EXPECT_TRUE(PollUntil([&] {
		Achievements::RunAchievementsForTests();
		return asked() == 3;
	}));
}

TEST_F(LoginWindow, WaitsForTheServerWhileTheCpuThreadGoesOn)
{
	m_server.Hold("password");
	ASSERT_NO_FATAL_FAILURE(PressLogin());
	EXPECT_TRUE(FullscreenUI::s_achievements_login_logging_in);
	EXPECT_TRUE(StubHost::TakeCpuThreadTasks().empty()) << "the CPU thread was given something to do before the answer";
	ASSERT_TRUE(m_server.WaitFor("password", 1));

	m_server.LetGo("password");
	ASSERT_NO_FATAL_FAILURE(WaitForTheAnswer());
	EXPECT_TRUE(FullscreenUI::s_achievements_login_show_dismiss);
	EXPECT_STREQ(FullscreenUI::s_achievements_login_password, "");
	EXPECT_EQ(Secrets().GetStringValue("Achievements", "Token"), Server::TOKEN);
}

TEST_F(LoginWindow, CanBeTriedAgainAfterAWrongPassword)
{
	StringUtil::Strlcpy(FullscreenUI::s_achievements_login_password, "Wrong", sizeof(FullscreenUI::s_achievements_login_password));
	ASSERT_NO_FATAL_FAILURE(PressLogin());
	ASSERT_NO_FATAL_FAILURE(WaitForTheAnswer());
	EXPECT_FALSE(FullscreenUI::s_achievements_login_show_dismiss);
	EXPECT_FALSE(Secrets().ContainsValue("Achievements", "Token"));

	StringUtil::Strlcpy(FullscreenUI::s_achievements_login_password, "Password", sizeof(FullscreenUI::s_achievements_login_password));
	ASSERT_NO_FATAL_FAILURE(PressLogin());
	ASSERT_NO_FATAL_FAILURE(WaitForTheAnswer());
	EXPECT_TRUE(FullscreenUI::s_achievements_login_show_dismiss);
}

namespace
{
	class LeaderboardPage : public AchievementsPage
	{
	protected:
		void SetUp() override
		{
			ASSERT_NO_FATAL_FAILURE(AchievementsPage::SetUp());

			// The players' pictures are there, so none is asked for.
			const std::string images = Path::Combine(m_dir, "achievement_images");
			ASSERT_TRUE(FileSystem::CreateDirectoryPath(images.c_str(), true));
			for (const char* name : {"user_Player4.png", "user_Player5.png"})
				ASSERT_TRUE(FileSystem::WriteBinaryFile(Path::Combine(images, name).c_str(), "", 0));

			ASSERT_NO_FATAL_FAILURE(StartGameLoggedIn());
			ASSERT_TRUE(Achievements::PrepareLeaderboardsWindow());
		}

		static void Frame() { AchievementsPage::Frame(&Achievements::DrawLeaderboardsWindow); }

		static void Frames(int count)
		{
			for (int i = 0; i < count; i++)
			{
				Frame();
				std::this_thread::sleep_for(2ms);
			}
		}

		static bool FramesUntil(const std::function<bool()>& condition)
		{
			Common::Timer timer;
			while (!condition() && timer.GetTimeSeconds() < 10.0)
				Frames(1);
			return condition();
		}

		static ImGuiWindow* Window(const char* name)
		{
			for (ImGuiWindow* window : ImGui::GetCurrentContext()->Windows)
			{
				if (std::string_view(window->Name).find(name) != std::string_view::npos)
					return window;
			}
			return nullptr;
		}

		static void PressKey(ImGuiKey key)
		{
			ImGui::GetIO().AddKeyEvent(key, true);
			Frame();
			ImGui::GetIO().AddKeyEvent(key, false);
			Frame();
			Frame();
		}

		static void Open(int leaderboard)
		{
			Frame();
			ASSERT_NE(Window("leaderboards_content"), nullptr);
			ImGui::ActivateItemByID(Window("leaderboards_content")->GetID(std::to_string(leaderboard).c_str()));
			Frame();
			Frame();
		}

		static void Back() { PressKey(ImGuiKey_Escape); }
		static void SwitchTab() { PressKey(ImGuiKey_RightArrow); }

		// Whether a player's row is on the open leaderboard's page, as the mouse finds it.
		static bool Shows(const std::string& player)
		{
			ImGuiIO& io = ImGui::GetIO();
			bool found = false;
			for (float y = 0.0f; y < io.DisplaySize.y && !found; y += 8.0f)
			{
				io.AddMousePosEvent(io.DisplaySize.x * 0.5f, y);
				Frame();
				ImGuiWindow* const window = ImGui::FindWindowByName("leaderboard");
				found = window && ImGui::GetCurrentContext()->HoveredId == window->GetID(player.c_str());
			}
			io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
			Frame();
			return found;
		}

		// rcheevos has four slots for requests that can be taken back. A player who opens a leaderboard and leaves it
		// again before the server answers uses them up.
		void UseUpTheSlots()
		{
			m_server.Hold("lbinfo4");
			for (int i = 0; i < 4; i++)
			{
				ASSERT_NO_FATAL_FAILURE(Open(4));
				Back();
			}
			ASSERT_TRUE(FramesUntil([this] { return m_server.Count("lbinfo4") == 4; }));
		}
	};
} // namespace

TEST_F(LeaderboardPage, ShowsTheEntries)
{
	ASSERT_NO_FATAL_FAILURE(Open(4));
	EXPECT_TRUE(FramesUntil([] { return Shows("Player4"); }));
	SwitchTab();
	EXPECT_TRUE(FramesUntil([] { return Shows("Player4"); }));
	EXPECT_EQ(m_server.Count("lbinfo4"), 2) << "once for the entries nearby and once for the best";
}

TEST_F(LeaderboardPage, AsksOnceForWhatIsOnItsWay)
{
	ASSERT_NO_FATAL_FAILURE(UseUpTheSlots());
	m_server.Hold("lbinfo5");
	ASSERT_NO_FATAL_FAILURE(Open(5));
	SwitchTab();
	ASSERT_TRUE(FramesUntil([this] { return m_server.Count("lbinfo5") >= 1; }));
	Frames(50);
	EXPECT_EQ(m_server.Count("lbinfo5"), 1);

	m_server.LetGo("lbinfo5");
	EXPECT_TRUE(FramesUntil([] { return Shows("Player5"); }));
	EXPECT_EQ(m_server.Count("lbinfo5"), 2) << "once for the entries nearby and once for the best";
}

TEST_F(LeaderboardPage, ALateAnswerIsNotShownOnAnotherLeaderboard)
{
	ASSERT_NO_FATAL_FAILURE(UseUpTheSlots());
	ASSERT_NO_FATAL_FAILURE(Open(4));
	Back();
	m_server.Hold("lbinfo5");
	ASSERT_NO_FATAL_FAILURE(Open(5));
	ASSERT_TRUE(FramesUntil([this] { return m_server.Count("lbinfo4") == 5 && m_server.Count("lbinfo5") == 1; }));

	m_server.LetGo("lbinfo4");
	Frames(50);
	EXPECT_FALSE(Shows("Player4"));

	m_server.LetGo("lbinfo5");
	EXPECT_TRUE(FramesUntil([] { return Shows("Player5"); }));
}

// As above, for the list of the best entries.
TEST_F(LeaderboardPage, ALateListOfTheBestIsNotShownOnAnotherLeaderboard)
{
	ASSERT_NO_FATAL_FAILURE(Open(4));
	ASSERT_TRUE(FramesUntil([] { return Shows("Player4"); }));
	m_server.Hold("lbinfo4");
	SwitchTab();
	ASSERT_TRUE(FramesUntil([this] { return m_server.Count("lbinfo4") == 2; }));
	Back();
	m_server.Hold("lbinfo5");
	ASSERT_NO_FATAL_FAILURE(Open(5));
	SwitchTab();
	ASSERT_TRUE(FramesUntil([this] { return m_server.Count("lbinfo5") == 1; }));

	m_server.LetGo("lbinfo4");
	Frames(50);
	EXPECT_FALSE(Shows("Player4"));

	m_server.LetGo("lbinfo5");
	EXPECT_TRUE(FramesUntil([] { return Shows("Player5"); }));
}

// The player leaves a leaderboard before the server answers and logs out. The answer still arrives.
TEST_F(LeaderboardPage, ALateAnswerAfterALogoutIsDropped)
{
	m_server.Hold("lbinfo4");
	ASSERT_NO_FATAL_FAILURE(Open(4));
	ASSERT_TRUE(FramesUntil([this] { return m_server.Count("lbinfo4") == 1; }));
	Back();
	Achievements::Logout();

	m_server.LetGo("lbinfo4");
	PollFor(300ms);
	EXPECT_EQ(LoggedInAs(), "");
	EXPECT_FALSE(Achievements::HasActiveGame());
}

#endif // __linux__
