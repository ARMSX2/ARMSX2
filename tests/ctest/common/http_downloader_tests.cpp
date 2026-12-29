// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A downloader that gives each request a thread for its blocking call. The transport here is a server in this process.

#include "common/HTTPDownloaderThreaded.h"
#include "common/ProgressCallback.h"
#include "common/Threading.h"
#include "common/Timer.h"

#include <gtest/gtest.h>

#include <chrono>
#include <condition_variable>
#include <memory>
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
			s_unstick = false;
		}

		void TearDown() override
		{
			LetStuckCallsReturn();
		}

		// The transport. It answers with what it was sent. A call to "stuck" returns only when the test lets it. It gives
		// up by itself after three seconds, so that a downloader that waits for it fails the test and does not hang it.
		static void Serve(Downloader::Transfer* transfer)
		{
			std::unique_lock lock(s_mutex);
			s_calls_running++;
			s_received.push_back(transfer->post_data);
			s_changed.notify_all();
			if (transfer->url == "stuck")
				s_changed.wait_for(lock, std::chrono::seconds(3), [] { return s_unstick; });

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

		static void LetStuckCallsReturn()
		{
			std::unique_lock lock(s_mutex);
			s_unstick = true;
			s_changed.notify_all();
			s_changed.wait(lock, [] { return s_calls_running == 0; });
		}

		static int CallsRunning()
		{
			std::unique_lock lock(s_mutex);
			return s_calls_running;
		}

		static std::vector<std::string> Received()
		{
			std::unique_lock lock(s_mutex);
			return s_received;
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
		static inline bool s_unstick = false;
	};

	class CancelledProgress final : public BaseProgressCallback
	{
	public:
		CancelledProgress() { m_cancelled = true; }

		void SetTitle(const char*) override {}
		void DisplayError(const char*) override {}
		void DisplayWarning(const char*) override {}
		void DisplayInformation(const char*) override {}
		void DisplayDebugMessage(const char*) override {}
		void ModalError(const char*) override {}
		bool ModalConfirmation(const char*) override { return false; }
		void ModalInformation(const char*) override {}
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

// The emulator polls from its CPU thread, so a poll that waits for a stuck call stops the game.
TEST_F(HTTPDownloaderThreadedTest, ATimeoutDoesNotWaitForTheCall)
{
	Downloader http(&Serve, "agent");
	http.SetTimeout(0.05f);
	http.CreatePostRequest("stuck", "unlock", Record());
	ASSERT_NO_FATAL_FAILURE(WaitForCalls(1));
	ASSERT_NO_FATAL_FAILURE(PollForAnswers(http, 1));

	EXPECT_EQ(CallsRunning(), 1) << "the poll waited for the call to return";
	EXPECT_EQ(answers[0], (Answer{HTTPDownloader::HTTP_STATUS_TIMEOUT, "", ""}));
	EXPECT_FALSE(http.HasAnyRequests());
}

TEST_F(HTTPDownloaderThreadedTest, ACancelDoesNotWaitForTheCall)
{
	Downloader http(&Serve, "agent");
	CancelledProgress progress;
	http.CreateRequest("stuck", Record(), &progress);
	ASSERT_NO_FATAL_FAILURE(WaitForCalls(1));
	ASSERT_NO_FATAL_FAILURE(PollForAnswers(http, 1));

	EXPECT_EQ(CallsRunning(), 1) << "the poll waited for the call to return";
	EXPECT_EQ(answers[0], (Answer{HTTPDownloader::HTTP_STATUS_CANCELLED, "", ""}));
	EXPECT_FALSE(http.HasAnyRequests());
}

// Achievements are shut down: the unlock that is on its way goes on, the picture does not.
TEST_F(HTTPDownloaderThreadedTest, SomeRequestsCanBeCancelledAndTheOthersGoOn)
{
	Downloader http(&Serve, "agent");
	std::vector<Answer> cancelled;
	const auto record_cancelled = [&](s32 status_code, const std::string& content_type, Data data) {
		cancelled.push_back({status_code, content_type, std::string(data.begin(), data.end())});
	};
	http.SetMaxActiveRequests(2);
	http.CreateRequest("stuck", record_cancelled);
	http.CreatePostRequest("stuck", "unlock", Record());
	http.CreateRequest("not sent yet", record_cancelled);
	ASSERT_NO_FATAL_FAILURE(WaitForCalls(2));

	http.CancelRequests([](const HTTPDownloader::Request& request) { return request.post_data != "unlock"; });
	EXPECT_EQ(CallsRunning(), 2) << "it waited for a call to return";
	const Answer none = {HTTPDownloader::HTTP_STATUS_CANCELLED, "", ""};
	EXPECT_EQ(cancelled, (std::vector<Answer>{none, none}));
	EXPECT_TRUE(http.HasAnyRequests());

	LetStuckCallsReturn();
	ASSERT_NO_FATAL_FAILURE(PollForAnswers(http, 1));
	EXPECT_EQ(answers[0], (Answer{200, "text/plain", "POST stuck agent unlock"}));
	EXPECT_FALSE(http.HasAnyRequests());
}

// A callback that sends its request again when it is cancelled does not keep the downloader alive.
TEST_F(HTTPDownloaderThreadedTest, ARequestMadeWhileAllAreCancelledIsCancelledToo)
{
	Downloader http(&Serve, "agent");
	http.CreatePostRequest("stuck", "unlock", [&](s32 status_code, const std::string& content_type, Data data) {
		Record()(status_code, content_type, std::move(data));
		http.CreatePostRequest("stuck", "unlock again", Record());
	});
	ASSERT_NO_FATAL_FAILURE(WaitForCalls(1));
	http.CancelRequests();

	const Answer none = {HTTPDownloader::HTTP_STATUS_CANCELLED, "", ""};
	EXPECT_EQ(answers, (std::vector<Answer>{none, none}));
	EXPECT_FALSE(http.HasAnyRequests());
	ASSERT_NO_FATAL_FAILURE(WaitForCalls(2)); // so that the second call does not begin in the next test
}

// An achievement unlock that times out is sent again from the callback. The second one must go out while the first call is
// still stuck, and its answer is the only one that counts: the first call's comes too late for anybody to be told.
TEST_F(HTTPDownloaderThreadedTest, ATimedOutPostCanBeSentAgainWhileTheFirstCallIsStuck)
{
	Downloader http(&Serve, "agent");
	http.SetTimeout(0.05f);
	http.CreatePostRequest("stuck", "unlock", [&](s32 status_code, const std::string& content_type, Data data) {
		Record()(status_code, content_type, std::move(data));
		http.SetTimeout(10.0f);
		http.CreatePostRequest("host", "unlock", Record());
	});
	ASSERT_NO_FATAL_FAILURE(WaitForCalls(1));
	ASSERT_NO_FATAL_FAILURE(PollForAnswers(http, 2));

	EXPECT_EQ(CallsRunning(), 1) << "the poll waited for the first call to return";
	EXPECT_EQ(answers[0], (Answer{HTTPDownloader::HTTP_STATUS_TIMEOUT, "", ""}));
	EXPECT_EQ(answers[1], (Answer{200, "text/plain", "POST host agent unlock"}));
	EXPECT_EQ(Received(), (std::vector<std::string>{"unlock", "unlock"}));

	LetStuckCallsReturn();
	http.PollRequests();
	EXPECT_EQ(answers.size(), 2u);
}

// Achievements can be shut down, and the downloader with them, while a call is stuck. The call then fills in an answer that
// is still there to be written to.
TEST_F(HTTPDownloaderThreadedTest, AStuckCallCanOutliveTheDownloader)
{
	auto http = std::make_unique<Downloader>(&Serve, "agent");
	http->SetTimeout(0.05f);
	http->CreatePostRequest("stuck", "unlock", Record());
	ASSERT_NO_FATAL_FAILURE(WaitForCalls(1));
	http->WaitForAllRequests();
	http.reset();

	EXPECT_EQ(CallsRunning(), 1) << "the shutdown waited for the call to return";
	LetStuckCallsReturn();
	ASSERT_EQ(answers.size(), 1u);
	EXPECT_EQ(answers[0].status_code, HTTPDownloader::HTTP_STATUS_TIMEOUT);
}
