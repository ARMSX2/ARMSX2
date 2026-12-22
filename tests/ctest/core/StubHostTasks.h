// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the code under test handed the host: the tasks it posted with Host::RunOnCPUThread, the errors it
// reported with Host::ReportErrorAsync and the shutdowns it asked for with Host::RequestVMShutdown. StubHost.cpp
// keeps them for a test to look at.

#pragma once

#include <functional>
#include <string>
#include <vector>

namespace StubHost
{
	struct CpuThreadTask
	{
		std::function<void()> function;
		bool block;
	};

	// The tasks posted since the last call, oldest first.
	std::vector<CpuThreadTask> TakeCpuThreadTasks();

	extern thread_local bool allow_surfaceless_window;

	struct ErrorReport
	{
		std::string title;
		std::string message;
	};

	// The errors reported since the last call, oldest first.
	std::vector<ErrorReport> TakeErrorReports();

	// How many times a shutdown was asked for since the last call.
	int TakeShutdownRequests();
} // namespace StubHost
