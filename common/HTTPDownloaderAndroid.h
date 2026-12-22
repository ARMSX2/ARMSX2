// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/HTTPDownloaderThreaded.h"

#include <jni.h>
#include <string>

// HTTPDownloader implementation backed by Java's HttpURLConnection.
// HTTPDownloaderThreaded gives each request a thread; here that thread
// attaches to the JVM and invokes kr.co.iefriends.pcsx2.HttpClient.doRequest
// synchronously. The base classes own lifecycle (Cancelled/Timeout
// transitions, callback invocation) — we just provide the actual transport.
//
// Why not curl? On Android we'd need to bundle libcurl + an OpenSSL/
// mbedTLS build into 3rdparty/ to get TLS — significant build-system
// surface. HttpURLConnection uses Android's system networking stack
// (system CA store, OS-managed proxy, TLS via the platform's OpenSSL),
// so this approach has zero third-party dependencies.
class HTTPDownloaderAndroid final : public HTTPDownloaderThreaded
{
public:
	explicit HTTPDownloaderAndroid(std::string user_agent);
	~HTTPDownloaderAndroid() override;

	// Static one-time setup of the HttpClient class + method ID. Called
	// from JNI_OnLoad / NativeApp.initialize once we have a Java env.
	// Subsequent calls are no-ops.
	static bool BindFromJNI(JNIEnv* env);

private:
	static void RunRequest(Transfer* req);
};
