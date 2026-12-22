// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/HTTPDownloader.h"

#include <atomic>
#include <memory>
#include <string>

/// A downloader whose transport is one blocking call, made on a thread of its own for each request.
///
/// The thread works on a Transfer, which it shares with the request. The poll takes the answer from it once the call has
/// returned.
///
/// The call can go on long after the request has timed out or been cancelled, and nothing here waits for it: the poll runs
/// on the emulator's CPU thread. Such a request is closed at once and only gives up its share of the Transfer. The thread
/// ends when its call returns, nobody reads the answer, and whichever of the two lets go last frees the Transfer. The
/// thread uses nothing else of the request or the downloader, so it can outlive both.
class HTTPDownloaderThreaded : public HTTPDownloader
{
public:
	/// One request as its thread sees it.
	struct Transfer
	{
		// Set before the thread starts.
		HTTPDownloader::Request::Type type = HTTPDownloader::Request::Type::Get;
		std::string url;
		std::string post_data;
		std::string user_agent;
		float timeout = 0.0f;

		// The answer. The thread fills it in, and the poll reads it once done is set.
		s32 status_code = HTTP_STATUS_ERROR;
		std::string content_type;
		HTTPDownloader::Request::Data data;

		// Set after the transfer function has returned.
		std::atomic_bool done{false};
	};

	/// Makes the blocking call and fills in the answer. Runs on the request's thread. It is a plain function because the
	/// downloader may be gone before it returns.
	using TransferFunction = void (*)(Transfer* transfer);

	HTTPDownloaderThreaded(TransferFunction function, std::string user_agent);
	~HTTPDownloaderThreaded() override;

protected:
	struct Request : HTTPDownloader::Request
	{
		std::shared_ptr<Transfer> transfer;
	};

	HTTPDownloader::Request* InternalCreateRequest() override;
	void InternalPollRequests() override;
	bool StartRequest(HTTPDownloader::Request* request) override;
	void CloseRequest(HTTPDownloader::Request* request) override;

private:
	TransferFunction m_function;
	std::string m_user_agent;
};
