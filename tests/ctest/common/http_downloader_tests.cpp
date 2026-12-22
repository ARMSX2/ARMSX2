// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A downloader that gives each request a thread for its blocking call. The transport here is a server in this process.

#include "common/HTTPDownloaderThreaded.h"
#include "common/Threading.h"
#include "common/Timer.h"

#include <gtest/gtest.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <vector>

namespace
{
	class HTTPDownloaderThreadedTest : public testing::Test
	{
	protected:
		using Downloader = HTTPDownloaderThreaded;
		using Data = HTTPDownloader::Request::Data;

		struct Answer
		{
			s32 status_code;
			std::string content_type;
			std::string body;

			bool operator==(const Answer& rhs) const
			{
				return status_code == rhs.status_code && content_type == rhs.content_type && body == rhs.body;
			}
		};

		void SetUp() override
		{
			s_received.clear();
			s_calls_running = 0;
		}

		void TearDown() override
		{
			WaitForCallsToReturn();
		}

		// The transport. It answers with what it was sent.
		static void Serve(Downloader::Transfer* transfer)
		{
			std::unique_lock lock(s_mutex);
			s_calls_running++;
			s_received.push_back(transfer->post_data);
			s_changed.notify_all();
			transfer->status_code = HTTPDownloader::HTTP_STATUS_OK;
			transfer->content_type = "text/plain";
			const bool post = transfer->type == HTTPDownloader::Request::Type::Post;
			const std::string body =
				(post ? "POST " : "GET ") + transfer->url + " " + transfer->user_agent + " " + transfer->post_data;
			transfer->data.assign(body.begin(), body.end());
			s_calls_running--;
			s_changed.notify_all();
		}

		// Waits until the transport has been called `count` times.
		static void WaitForCalls(size_t count)
		{
			std::unique_lock lock(s_mutex);
			ASSERT_TRUE(s_changed.wait_for(lock, std::chrono::seconds(10), [count] { return s_received.size() >= count; }));
		}

		static void WaitForCallsToReturn()
		{
			std::unique_lock lock(s_mutex);
			s_changed.wait(lock, [] { return s_calls_running == 0; });
		}

		HTTPDownloader::Request::Callback Record()
		{
			return [this](s32 status_code, const std::string& content_type, Data data) {
				answers.push_back({status_code, content_type, std::string(data.begin(), data.end())});
			};
		}

		// Polls until `count` answers are in, as the emulator does once a frame.
		void PollForAnswers(HTTPDownloader& http, size_t count)
		{
			Common::Timer timer;
			while (answers.size() < count && timer.GetTimeSeconds() < 10.0)
			{
				http.PollRequests();
				Threading::Sleep(1);
			}
			ASSERT_EQ(answers.size(), count);
		}

		std::vector<Answer> answers;

		static inline std::mutex s_mutex;
		static inline std::condition_variable s_changed;
		static inline std::vector<std::string> s_received;
		static inline int s_calls_running = 0;
	};
} // namespace

TEST_F(HTTPDownloaderThreadedTest, TheAnswerReachesTheCallback)
{
	Downloader http(&Serve, "agent");
	http.CreatePostRequest("host/post", "body", Record());
	ASSERT_NO_FATAL_FAILURE(PollForAnswers(http, 1));
	http.CreateRequest("host/get", Record());
	ASSERT_NO_FATAL_FAILURE(PollForAnswers(http, 2));

	EXPECT_EQ(answers[0], (Answer{200, "text/plain", "POST host/post agent body"}));
	EXPECT_EQ(answers[1], (Answer{200, "text/plain", "GET host/get agent "}));
	EXPECT_FALSE(http.HasAnyRequests());
}

// The emulator can be paused for longer than the timeout between two polls. An answer that has come in meanwhile counts.
TEST_F(HTTPDownloaderThreadedTest, AnAnswerThatIsInIsNotATimeout)
{
	Downloader http(&Serve, "agent");
	http.SetTimeout(0.2f);
	http.CreatePostRequest("host", "unlock", Record());
	ASSERT_NO_FATAL_FAILURE(WaitForCalls(1));
	Threading::Sleep(400);
	http.PollRequests();

	ASSERT_EQ(answers.size(), 1u);
	EXPECT_EQ(answers[0], (Answer{200, "text/plain", "POST host agent unlock"}));
}

// Two answers can be in at once, and the callback of the first may poll again.
TEST_F(HTTPDownloaderThreadedTest, APollInsideACallbackKeepsTheOtherAnswer)
{
	Downloader http(&Serve, "agent");
	http.CreateRequest("first", [&](s32, const std::string&, Data) { http.PollRequests(); });
	http.CreateRequest("second", Record());
	ASSERT_NO_FATAL_FAILURE(WaitForCalls(2));
	Threading::Sleep(50);
	ASSERT_NO_FATAL_FAILURE(PollForAnswers(http, 1));

	EXPECT_EQ(answers[0], (Answer{200, "text/plain", "GET second agent "}));
}
