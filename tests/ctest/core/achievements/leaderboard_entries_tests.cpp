// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The full list of a leaderboard is downloaded a block at a time while its "Loading..." row is on screen
// (Achievements::DrawLeaderboardsWindow). Here a list with that row always on screen is downloaded with the real
// client from a fake server, and the requests are counted.

#include "LeaderboardEntries.h"

#include "rc_client.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

namespace
{
	struct LeaderboardList : testing::Test
	{
		static constexpr uint32_t BLOCK = 20; // entries the page asks for at a time
		static constexpr int FRAMES = 30;

		// The server.
		static inline uint32_t s_entries; // that it has
		static inline uint32_t s_total; // that it says it has
		static inline uint32_t s_most_per_answer;
		static inline std::vector<uint32_t> s_offsets; // of each request

		rc_client_t* client = nullptr;
		std::vector<rc_client_leaderboard_entry_list_t*> blocks;

		static uint32_t Parameter(const std::string& post, const std::string& name)
		{
			const size_t pos = ("&" + post).find("&" + name + "=");
			return (pos == std::string::npos) ? 0 : static_cast<uint32_t>(std::atoi(post.c_str() + pos + name.size() + 1));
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
				return;
			}

			ASSERT_NE(post.find("r=lbinfo"), std::string::npos) << post;
			const uint32_t offset = Parameter(post, "o");
			const uint32_t end = std::min(s_entries, offset + std::min(Parameter(post, "c"), s_most_per_answer));
			s_offsets.push_back(offset);

			std::string body = R"({"Success":true,"LeaderboardData":{"LBID":4,"GameID":1,"LowerIsBetter":0,"LBTitle":"Lap","LBDesc":"",)"
							   R"("LBFormat":"VALUE","LBMem":"","LBAuthor":"User","LBCreated":"2020-01-01 00:00:00",)"
							   R"("LBUpdated":"2020-01-01 00:00:00","TotalEntries":)" +
							   std::to_string(s_total) + R"(,"Entries":[)";
			for (uint32_t i = offset; i < end; i++)
			{
				const std::string number = std::to_string(i + 1);
				body += (i == offset) ? "" : ",";
				body += R"({"User":"User)" + number + R"(","Rank":)" + number + R"(,"Index":)" + number + R"(,"Score":1,"DateSubmitted":1})";
			}
			body += "]}}";
			Answer(callback, callback_data, body);
		}

		static void ServerHas(uint32_t entries)
		{
			s_entries = entries;
			s_total = entries;
		}

		void SetUp() override
		{
			ServerHas(0);
			s_most_per_answer = BLOCK;
			s_offsets.clear();
			client = rc_client_create([](uint32_t, uint8_t*, uint32_t, rc_client_t*) -> uint32_t { return 0; }, ServerCall);
			rc_client_begin_login_with_token(
				client, "User", "Token", [](int result, const char*, rc_client_t*, void*) { ASSERT_EQ(result, RC_OK); }, nullptr);
		}

		void TearDown() override
		{
			Close();
			rc_client_destroy(client);
		}

		void Frame()
		{
			const uint32_t next = Achievements::NextLeaderboardEntry(blocks);
			if (next == 0)
				return;
			rc_client_begin_fetch_leaderboard_entries(
				client, 4, next, BLOCK,
				[](int result, const char* error, rc_client_leaderboard_entry_list_t* list, rc_client_t*, void* userdata) {
					ASSERT_EQ(result, RC_OK) << error;
					static_cast<LeaderboardList*>(userdata)->blocks.push_back(list);
				},
				this);
		}

		void ShowForAWhile()
		{
			for (int i = 0; i < FRAMES; i++)
				Frame();
		}

		void Close()
		{
			for (rc_client_leaderboard_entry_list_t* block : blocks)
				rc_client_destroy_leaderboard_entry_list(block);
			blocks.clear();
		}

		// The ranks shown, from the top down.
		std::vector<uint32_t> Ranks() const
		{
			std::vector<uint32_t> ranks;
			for (const rc_client_leaderboard_entry_list_t* block : blocks)
			{
				for (uint32_t i = 0; i < block->num_entries; i++)
					ranks.push_back(block->entries[i].rank);
			}
			return ranks;
		}

		static std::vector<uint32_t> OneTo(uint32_t last)
		{
			std::vector<uint32_t> ranks;
			for (uint32_t i = 1; i <= last; i++)
				ranks.push_back(i);
			return ranks;
		}
	};

	using Offsets = std::vector<uint32_t>;
} // namespace

TEST_F(LeaderboardList, OneThatFitsInABlockIsAskedForOnce)
{
	for (const uint32_t entries : {1u, 5u, BLOCK})
	{
		ServerHas(entries);
		ShowForAWhile();
		EXPECT_EQ(s_offsets, Offsets{0}) << entries;
		EXPECT_EQ(Ranks(), OneTo(entries));
		Close();
		s_offsets.clear();
	}
}

TEST_F(LeaderboardList, ALongerOneIsAskedForToItsEnd)
{
	ServerHas(2 * BLOCK + 1);
	ShowForAWhile();
	EXPECT_EQ(s_offsets, (Offsets{0, BLOCK, 2 * BLOCK}));
	EXPECT_EQ(Ranks(), OneTo(2 * BLOCK + 1));
}

TEST_F(LeaderboardList, FewerEntriesThanAskedForAreNotItsEnd)
{
	ServerHas(25);
	s_most_per_answer = 10;
	ShowForAWhile();
	EXPECT_EQ(s_offsets, (Offsets{0, 10, 20}));
	EXPECT_EQ(Ranks(), OneTo(25));
}

TEST_F(LeaderboardList, AnEmptyOneIsAskedForOnce)
{
	ShowForAWhile();
	EXPECT_EQ(s_offsets, Offsets{0});
}

// The server counts an entry that it does not send.
TEST_F(LeaderboardList, AnAnswerWithoutEntriesEndsItWhateverTheCount)
{
	ServerHas(BLOCK + 4);
	s_total = BLOCK + 5;
	ShowForAWhile();
	EXPECT_EQ(s_offsets, (Offsets{0, BLOCK, BLOCK + 4}));
	EXPECT_EQ(Ranks(), OneTo(BLOCK + 4));
}

TEST_F(LeaderboardList, EntriesAddedWhileItIsReadAreShown)
{
	ServerHas(BLOCK + 1);
	Frame();
	ServerHas(2 * BLOCK + 1);
	ShowForAWhile();
	EXPECT_EQ(Ranks(), OneTo(2 * BLOCK + 1));
}

TEST_F(LeaderboardList, OpenedAgainItIsAskedForAgain)
{
	ServerHas(5);
	ShowForAWhile();
	Close();
	ServerHas(6);
	ShowForAWhile();
	EXPECT_EQ(s_offsets, (Offsets{0, 0}));
	EXPECT_EQ(Ranks(), OneTo(6));
}
