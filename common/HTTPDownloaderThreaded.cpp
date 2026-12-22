// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "common/HTTPDownloaderThreaded.h"
#include "common/Timer.h"

#include <thread>

HTTPDownloaderThreaded::HTTPDownloaderThreaded(TransferFunction function, std::string user_agent)
	: m_function(function)
	, m_user_agent(std::move(user_agent))
{
}

HTTPDownloaderThreaded::~HTTPDownloaderThreaded() = default;

HTTPDownloader::Request* HTTPDownloaderThreaded::InternalCreateRequest()
{
	return new Request();
}

void HTTPDownloaderThreaded::InternalPollRequests()
{
	for (HTTPDownloader::Request* request : m_pending_http_requests)
	{
		// A request that is already Complete has had its answer taken and waits for its callback.
		Request* req = static_cast<Request*>(request);
		if (req->state != Request::State::Started || !req->transfer->done.load(std::memory_order_acquire))
			continue;

		req->status_code = req->transfer->status_code;
		req->content_type = std::move(req->transfer->content_type);
		req->data = std::move(req->transfer->data);
		req->content_length = static_cast<u32>(req->data.size());
		req->state.store(Request::State::Complete, std::memory_order_release);
	}
}

bool HTTPDownloaderThreaded::StartRequest(HTTPDownloader::Request* request)
{
	Request* req = static_cast<Request*>(request);
	req->transfer = std::make_shared<Transfer>();
	req->transfer->type = req->type;
	req->transfer->url = req->url;
	req->transfer->post_data = std::move(req->post_data);
	req->transfer->user_agent = m_user_agent;
	req->transfer->timeout = m_timeout;

	req->state.store(Request::State::Started, std::memory_order_release);
	req->start_time = Common::Timer::GetCurrentValue();
	std::thread([function = m_function, transfer = req->transfer]() {
		function(transfer.get());
		transfer->done.store(true, std::memory_order_release);
	}).detach();
	return true;
}

void HTTPDownloaderThreaded::CloseRequest(HTTPDownloader::Request* request)
{
	// The call may still be running. Its thread has a share of the transfer of its own.
	delete static_cast<Request*>(request);
}
