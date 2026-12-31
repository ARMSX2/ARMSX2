// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "VuWebLink.h"

#include <functional>
#include <span>
#include <string>

// VU1 in a web view, for systems where only the web engine may generate code (tools/vu1web/README.md). The VU thread
// sends the page the items of its ring and gets packets, cycle counts and VU1's state back. An item stays in the ring
// until its answer is there, so the VU thread can always go on by itself.
namespace VuWeb
{
	/// Main thread. `parent` is the UIView or NSView to put the web view in: WebKit slows down a page that is in none.
	/// On macOS it can be null, for a window of its own. `folder` has page.html, worker.js and engine.wasm.
	void Start(void* parent, std::string folder);
	void Stop();
	/// Main thread, before it waits for the game. A VU thread that waits for an answer then goes on by itself, and the page
	/// is loaded again when the app comes back.
	void LetGo();

	/// For command line tools: opens the page and runs `work` on another thread once the translator is there.
	int RunWithPage(std::string folder, std::function<int()> work);

	u32 Connection(); // the number of the translator that is connected, 0 without one

	// The rest is the VU thread's.

	/// Disconnects the translator and starts a new one, a few times, or only once if it `hung`.
	void Disconnect(const char* why, bool hung);
	/// `mode` is VU_WEB_ flags. `state` and `micro` can be null while the translator that got the last ones is there.
	void Send(u32 mode, const VuWebState* state, const u8* micro, const u32* items, u32 words);
	enum class Answer
	{
		Here,
		NotYet,
		Lost, // the translator is gone
		Never,
	};
	/// Waits for the answer to the oldest message, half a millisecond if `briefly`. It is valid until the next call.
	Answer Receive(std::span<const u8>* answer, bool briefly);
} // namespace VuWeb
