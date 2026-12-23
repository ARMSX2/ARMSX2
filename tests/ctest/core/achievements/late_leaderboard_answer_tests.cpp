// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The entries of a leaderboard that arrive after the player has logged out.

#include "rc_client.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace
{
	struct LateLeaderboardAnswer : testing::Test
	{
		static inline rc_client_server_callback_t s_entries_callback;
		static inline void* s_entries_callback_data;

		struct Received
		{
			int result;
			std::vector<std::string> players;
			int32_t user_index;
		};

		rc_client_t* client = nullptr;
		std::vector<Received> received;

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
				return;
			}

			ASSERT_NE(post.find("r=lbinfo"), std::string::npos) << post;
			s_entries_callback = callback;
			s_entries_callback_data = callback_data;
		}

		static void AnswerWithTheEntries()
		{
			Answer(s_entries_callback, s_entries_callback_data,
				R"({"Success":true,"LeaderboardData":{"LBID":4,"GameID":1,"LowerIsBetter":0,"LBTitle":"Lap","LBDesc":"",)"
				R"("LBFormat":"VALUE","LBMem":"","LBAuthor":"User","LBCreated":"2020-01-01 00:00:00",)"
				R"("LBUpdated":"2020-01-01 00:00:00","TotalEntries":2,"Entries":[)"
				R"({"User":"Other","Rank":1,"Index":1,"Score":2,"DateSubmitted":1},)"
				R"({"User":"User","Rank":2,"Index":2,"Score":1,"DateSubmitted":1}]}})");
		}

		// Ends with the entries asked for and the server still to answer.
		void SetUp() override
		{
			client = rc_client_create([](uint32_t, uint8_t*, uint32_t, rc_client_t*) -> uint32_t { return 0; }, ServerCall);
			rc_client_begin_login_with_token(
				client, "User", "Token", [](int result, const char*, rc_client_t*, void*) { ASSERT_EQ(result, RC_OK); }, nullptr);
			rc_client_begin_fetch_leaderboard_entries_around_user(
				client, 4, 10,
				[](int result, const char*, rc_client_leaderboard_entry_list_t* list, rc_client_t*, void* userdata) {
					Received answer = {result, {}, -2};
					if (list)
					{
						for (uint32_t i = 0; i < list->num_entries; i++)
							answer.players.emplace_back(list->entries[i].user);
						answer.user_index = list->user_index;
						rc_client_destroy_leaderboard_entry_list(list);
					}
					static_cast<LateLeaderboardAnswer*>(userdata)->received.push_back(answer);
				},
				this);
		}

		void TearDown() override { rc_client_destroy(client); }
	};
} // namespace

TEST_F(LateLeaderboardAnswer, AfterALogoutHasNoEntryOfThePlayer)
{
	rc_client_logout(client);
	AnswerWithTheEntries();

	ASSERT_EQ(received.size(), 1u);
	EXPECT_EQ(received[0].result, RC_OK);
	EXPECT_EQ(received[0].players, (std::vector<std::string>{"Other", "User"}));
	EXPECT_EQ(received[0].user_index, -1);
}

TEST_F(LateLeaderboardAnswer, WhileLoggedInMarksTheEntryOfThePlayer)
{
	AnswerWithTheEntries();

	ASSERT_EQ(received.size(), 1u);
	EXPECT_EQ(received[0].user_index, 1);
}
