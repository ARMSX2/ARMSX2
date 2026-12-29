// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the code under test handed the host: the tasks it posted with Host::RunOnCPUThread, the errors it
// reported with Host::ReportErrorAsync, the shutdowns it asked for with Host::RequestVMShutdown, the logins it asked for
// with Host::OnAchievementsLoginRequested and how often it had the base settings saved with Host::CommitBaseSettingChanges. StubHost.cpp keeps them for a test to look at. And what the host gives it: the base settings and the translations.

#pragma once

#include "common/WindowInfo.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class SettingsInterface;

namespace StubHost
{
	// The base settings layer, made on the first call. The process can set it only once, so every test shares it
	// and has to take out what it put in.
	SettingsInterface& BaseSettings();

	// From now on `msg` in `context` reads as `translation`. Without one a string reads as itself.
	void SetTranslation(std::string_view context, std::string_view msg, std::string_view translation);
	void ClearTranslations();
	// Called on the thread that asks for a translation the core has not looked up before, for a test that has to
	// stop that thread there. ClearTranslations removes it.
	void SetTranslationHook(std::function<void()> hook);

	struct CpuThreadTask
	{
		std::function<void()> function;
		bool block;
	};

	// Whether Host::RequestResetSettings resets the base settings, as Qt and the SDL frontend do, or refuses, as the phones do.
	extern bool resets_settings;

	// Whether the host knows the keys of a keyboard, as Qt does, or has none, as the SDL frontend.
	extern bool has_keyboard;

	// The tasks posted since the last call, oldest first.
	std::vector<CpuThreadTask> TakeCpuThreadTasks();

	// From now on a posted task runs at once, as on a phone when the CPU thread itself posts it.
	void SetRunCpuThreadTasksAtOnce(bool at_once);

	// The window Host::AcquireRenderWindow gives. Without one the renderer cannot open.
	extern thread_local std::optional<WindowInfo> render_window;

	struct ErrorReport
	{
		std::string title;
		std::string message;
	};

	// The errors reported since the last call, oldest first.
	std::vector<ErrorReport> TakeErrorReports();

	// How many times a shutdown was asked for since the last call.
	int TakeShutdownRequests();

	// How many times the player was asked to log in to RetroAchievements again since the last call.
	int TakeLoginRequests();

	// How many times the base settings were saved since the last call.
	int TakeBaseSettingCommits();
} // namespace StubHost
