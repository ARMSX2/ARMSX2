// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "rc_client.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace
{
	struct LateUnlockAnswer : testing::Test
	{
		static inline uint8_t s_memory;
		static inline rc_client_server_callback_t s_unlock_callback;
		static inline void* s_unlock_callback_data;
		static inline std::vector<uint32_t> s_events;

		rc_client_t* client = nullptr;

		static uint32_t ReadMemory(uint32_t, uint8_t* buffer, uint32_t num_bytes, rc_client_t*)
		{
			std::memset(buffer, s_memory, num_bytes);
			return num_bytes;
		}

		static void Answer(rc_client_server_callback_t callback, void* callback_data, const std::string& body)
		{
			const rc_api_server_response_t response = {body.c_str(), body.size(), 200};
			callback(&response, callback_data);
		}

		static void ServerCall(const rc_api_request_t* request, rc_client_server_callback_t callback, void* callback_data, rc_client_t*)
		{
			const std::string post = request->post_data;
			if (post.find("r=login2") != std::string::npos)
			{
				Answer(callback, callback_data, R"({"Success":true,"User":"User","Token":"Token","Score":100,"SoftcoreScore":0})");
			}
			else if (post.find("r=achievementsets") != std::string::npos)
			{
				Answer(callback, callback_data,
					R"({"Success":true,"GameId":1,"Title":"Game","ConsoleId":21,"ImageIconUrl":"","RichPresenceGameId":1,)"
					R"("RichPresencePatch":"","Sets":[{"AchievementSetId":2,"GameId":1,"Title":null,"Type":"core","ImageIconUrl":"",)"
					R"("Achievements":[{"ID":3,"Title":"Last","Description":"","Flags":3,"Points":5,"MemAddr":"0xH0001=1",)"
					R"("Author":"User","BadgeName":"1","Created":1,"Modified":1}],"Leaderboards":[]}]})");
			}
			else if (post.find("r=startsession") != std::string::npos)
			{
				Answer(callback, callback_data, R"({"Success":true,"Unlocks":[],"HardcoreUnlocks":[],"ServerNow":1})");
			}
			else if (post.find("r=awardachievement") != std::string::npos)
			{
				s_unlock_callback = callback;
				s_unlock_callback_data = callback_data;
			}
			else
			{
				ADD_FAILURE() << "Unexpected request: " << post;
			}
		}

		static void AnswerLastUnlock()
		{
			Answer(s_unlock_callback, s_unlock_callback_data,
				R"({"Success":true,"Score":777,"SoftcoreScore":0,"AchievementID":3,"AchievementsRemaining":0})");
		}

		static bool SawEvent(uint32_t type)
		{
			return std::find(s_events.begin(), s_events.end(), type) != s_events.end();
		}

		// Ends with the last achievement unlocked and the server still to answer.
		void SetUp() override
		{
			s_memory = 0;
			s_unlock_callback = nullptr;
			s_events.clear();

			client = rc_client_create(ReadMemory, ServerCall);
			rc_client_set_event_handler(client, [](const rc_client_event_t* event, rc_client_t*) { s_events.push_back(event->type); });
			const auto ignore = [](int result, const char*, rc_client_t*, void*) { EXPECT_EQ(result, RC_OK); };
			rc_client_begin_login_with_token(client, "User", "Token", ignore, nullptr);
			rc_client_begin_load_game(client, "0123456789abcdef0123456789abcdef", ignore, nullptr);
			ASSERT_TRUE(rc_client_is_game_loaded(client));

			rc_client_do_frame(client);
			s_memory = 1;
			rc_client_do_frame(client);
			ASSERT_TRUE(SawEvent(RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED));
			ASSERT_NE(s_unlock_callback, nullptr);
		}

		void TearDown() override { rc_client_destroy(client); }
	};
} // namespace

TEST_F(LateUnlockAnswer, AfterTheGameClosedKeepsTheScore)
{
	rc_client_unload_game(client);
	AnswerLastUnlock();

	EXPECT_EQ(rc_client_get_user_info(client)->score, 777u);
	rc_client_idle(client);
	EXPECT_FALSE(SawEvent(RC_CLIENT_EVENT_GAME_COMPLETED));
}

TEST_F(LateUnlockAnswer, WhilePausedBeforeTheGameCloses)
{
	// No frame runs between the answer and the close, so the completion is still waiting to be shown.
	AnswerLastUnlock();
	rc_client_unload_game(client);

	EXPECT_EQ(rc_client_get_user_info(client)->score, 777u);
	EXPECT_FALSE(SawEvent(RC_CLIENT_EVENT_GAME_COMPLETED));
}

TEST_F(LateUnlockAnswer, WhileTheGameRunsStillCompletesTheGame)
{
	AnswerLastUnlock();

	rc_client_do_frame(client);
	EXPECT_TRUE(SawEvent(RC_CLIENT_EVENT_GAME_COMPLETED));
}
