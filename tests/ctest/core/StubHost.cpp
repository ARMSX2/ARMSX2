// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "pcsx2/Achievements.h"
#include "pcsx2/GS.h"
#include "pcsx2/GameList.h"
#include "pcsx2/Host.h"
#include "pcsx2/ImGui/FullscreenUI.h"
#include "pcsx2/ImGui/ImGuiFullscreen.h"
#include "pcsx2/ImGui/ImGuiManager.h"
#include "pcsx2/Input/InputManager.h"
#include "pcsx2/IopThread/OwnerAsserts.h"
#include "StubHostTasks.h"
#include "pcsx2/VMManager.h"
#include "common/MemorySettingsInterface.h"
#include "common/ProgressCallback.h"

#include <atomic>
#include <map>
#include <mutex>
#include <utility>
#include <vector>

static std::atomic_int s_base_setting_commits{0};

int StubHost::TakeBaseSettingCommits()
{
	return s_base_setting_commits.exchange(0);
}

void Host::CommitBaseSettingChanges()
{
	s_base_setting_commits++;
}

void Host::LoadSettings(SettingsInterface& si, std::unique_lock<std::mutex>& lock)
{
}

void Host::CheckForSettingsChanges(const Pcsx2Config& old_config)
{
}

bool StubHost::resets_settings = false;

bool Host::RequestResetSettings(bool folders, bool core, bool controllers, bool hotkeys, bool ui)
{
	if (!StubHost::resets_settings)
		return false;

	SettingsInterface& base = StubHost::BaseSettings();
	auto lock = Host::GetSettingsLock();
	VMManager::SetDefaultSettings(base, folders, core, controllers, hotkeys, ui);
	return true;
}

void Host::SetDefaultUISettings(SettingsInterface& si)
{
}

std::unique_ptr<ProgressCallback> Host::CreateHostProgressCallback()
{
	return ProgressCallback::CreateNullProgressCallback();
}

void Host::ReportInfoAsync(const std::string_view title, const std::string_view message)
{
}

static std::mutex s_error_reports_mutex;
static std::vector<StubHost::ErrorReport> s_error_reports;

std::vector<StubHost::ErrorReport> StubHost::TakeErrorReports()
{
	std::lock_guard lock(s_error_reports_mutex);
	return std::exchange(s_error_reports, {});
}

void Host::ReportErrorAsync(const std::string_view title, const std::string_view message)
{
	std::lock_guard lock(s_error_reports_mutex);
	s_error_reports.push_back({std::string(title), std::string(message)});
}

void Host::OpenURL(const std::string_view url)
{
}

bool Host::InBatchMode()
{
	return false;
}

bool Host::InNoGUIMode()
{
	return false;
}

bool Host::CopyTextToClipboard(const std::string_view text)
{
	return false;
}

std::string Host::GetTextFromClipboard()
{
	return std::string();
}

void Host::BeginTextInput()
{
}

void Host::EndTextInput()
{
}

std::optional<WindowInfo> Host::GetTopLevelWindowInfo()
{
	return std::nullopt;
}

void Host::OnInputDeviceConnected(const std::string_view identifier, const std::string_view device_name)
{
}

void Host::OnInputDeviceDisconnected(const InputBindingKey key, const std::string_view identifier)
{
}

void Host::SetMouseMode(bool relative_mode, bool hide_cursor)
{
}

void Host::SetMouseLock(bool state)
{
}

thread_local std::optional<WindowInfo> StubHost::render_window;

std::optional<WindowInfo> Host::AcquireRenderWindow(bool recreate_window)
{
	return StubHost::render_window;
}

void Host::ReleaseRenderWindow()
{
}

void Host::BeginPresentFrame()
{
}

void Host::RequestResizeHostDisplay(s32 width, s32 height)
{
}

void Host::OnVMStarting()
{
}

void Host::OnVMStarted()
{
}

void Host::OnVMDestroyed()
{
}

void Host::OnVMPaused()
{
}

void Host::OnVMResumed()
{
}

void Host::OnGameChanged(const std::string& title, const std::string& elf_override, const std::string& disc_path,
		const std::string& disc_serial, u32 disc_crc, u32 current_crc)
{
}

void Host::OnPerformanceMetricsUpdated()
{
}

void Host::OnSaveStateLoading(const std::string_view filename)
{
}

void Host::OnSaveStateLoaded(const std::string_view filename, bool was_successful)
{
}

void Host::OnSaveStateSaving(const std::string_view filename)
{
}

void Host::OnSaveStateSaved(const std::string_view filename)
{
}

// A task posted for the CPU thread is kept for a test to look at and run. Nothing else in the test binary
// runs a CPU thread, so a task nobody takes is simply never run.
static std::mutex s_cpu_thread_tasks_mutex;
static std::vector<StubHost::CpuThreadTask> s_cpu_thread_tasks;
static std::atomic<bool> s_run_cpu_thread_tasks_at_once{false};

void StubHost::SetRunCpuThreadTasksAtOnce(bool at_once)
{
	s_run_cpu_thread_tasks_at_once = at_once;
}

std::vector<StubHost::CpuThreadTask> StubHost::TakeCpuThreadTasks()
{
	std::lock_guard lock(s_cpu_thread_tasks_mutex);
	return std::exchange(s_cpu_thread_tasks, {});
}

void Host::RunOnCPUThread(std::function<void()> function, bool block /* = false */)
{
	BLOCKING_HOST_CALL_ASSERT(block);
	if (s_run_cpu_thread_tasks_at_once)
	{
		function();
		return;
	}

	std::lock_guard lock(s_cpu_thread_tasks_mutex);
	s_cpu_thread_tasks.push_back({std::move(function), block});
}

void Host::RunOnGSThread(std::function<void()> function)
{
}

void Host::RefreshGameListAsync(bool invalidate_cache)
{
}

void Host::CancelGameListRefresh()
{
}

bool Host::IsFullscreen()
{
	return false;
}

void Host::SetFullscreen(bool enabled)
{
}

void Host::RequestExitApplication(bool allow_confirm)
{
}

void Host::RequestExitBigPicture()
{
}

static std::atomic_int s_shutdown_requests{0};

int StubHost::TakeShutdownRequests()
{
	return s_shutdown_requests.exchange(0);
}

void Host::RequestVMShutdown(bool allow_confirm, bool allow_save_state, bool default_save_state)
{
	s_shutdown_requests++;
}

void Host::PumpMessagesOnCPUThread()
{
}

SettingsInterface& StubHost::BaseSettings()
{
	static MemorySettingsInterface s_base;
	if (!Host::Internal::GetBaseSettingsLayer())
		Host::Internal::SetBaseSettingsLayer(&s_base);
	return *Host::Internal::GetBaseSettingsLayer();
}

static std::mutex s_translations_mutex;
static std::map<std::pair<std::string, std::string>, std::string> s_translations;

void StubHost::SetTranslation(const std::string_view context, const std::string_view msg, const std::string_view translation)
{
	{
		std::lock_guard lock(s_translations_mutex);
		s_translations.insert_or_assign({std::string(context), std::string(msg)}, std::string(translation));
	}
	Host::ClearTranslationCache();
}

static std::function<void()> s_translation_hook;

void StubHost::ClearTranslations()
{
	{
		std::lock_guard lock(s_translations_mutex);
		s_translations.clear();
		s_translation_hook = {};
	}
	Host::ClearTranslationCache();
}

void StubHost::SetTranslationHook(std::function<void()> hook)
{
	{
		std::lock_guard lock(s_translations_mutex);
		s_translation_hook = std::move(hook);
	}
	Host::ClearTranslationCache();
}

s32 Host::Internal::GetTranslatedStringImpl(
	const std::string_view context, const std::string_view msg, char* tbuf, size_t tbuf_space)
{
	std::unique_lock lock(s_translations_mutex);
	if (s_translation_hook)
	{
		const std::function<void()> hook = s_translation_hook;
		lock.unlock();
		hook();
		lock.lock();
	}
	const auto it = s_translations.find({std::string(context), std::string(msg)});
	const std::string_view text = (it != s_translations.end()) ? std::string_view(it->second) : msg;
	if (text.size() > tbuf_space)
		return -1;
	else if (text.empty())
		return 0;

	std::memcpy(tbuf, text.data(), text.size());
	return static_cast<s32>(text.size());
}

std::string Host::TranslatePluralToString(const char* context, const char* msg, const char* disambiguation, int count)
{
	return Host::Internal::FormatPluralString(msg, count);
}

static std::atomic_int s_login_requests{0};

int StubHost::TakeLoginRequests()
{
	return s_login_requests.exchange(0);
}

void Host::OnAchievementsLoginRequested(Achievements::LoginRequestReason reason)
{
	s_login_requests++;
}

void Host::OnAchievementsLoginSuccess(const char* username, u32 points, u32 sc_points, u32 unread_messages)
{
}

bool Host::HasNativeAchievementNotifications() { return false; }
void Host::OnAchievementNotification(const char*, float, const char*, const char*, const char*) {}
void Host::OnAchievementIndicatorsChanged() {}

void Host::OnAchievementsRefreshed()
{
}

void Host::OnAchievementsHardcoreModeChanged(bool enabled)
{
}

bool Host::LocaleCircleConfirm()
{
	return false;
}

bool Host::ShouldPreferHostFileSelector()
{
	return false;
}

void Host::OpenHostFileSelectorAsync(std::string_view title, bool select_directory, FileSelectorCallback callback,
	FileSelectorFilters filters, std::string_view initial_directory)
{
	callback(std::string());
}

int Host::LocaleSensitiveCompare(std::string_view lhs, std::string_view rhs)
{
	int res = std::strncmp(lhs.data(), rhs.data(), std::min(lhs.size(), rhs.size()));
	if (res != 0)
		return res;
	return lhs.size() > rhs.size() ? 1 : lhs.size() < rhs.size() ? -1 : 0;
}

bool StubHost::has_keyboard = false;

std::optional<u32> InputManager::ConvertHostKeyboardStringToCode(const std::string_view str)
{
	return StubHost::has_keyboard ? std::optional<u32>(1) : std::nullopt;
}

std::optional<std::string> InputManager::ConvertHostKeyboardCodeToString(u32 code)
{
	return std::nullopt;
}

const char* InputManager::ConvertHostKeyboardCodeToIcon(u32 code)
{
	return nullptr;
}

BEGIN_HOTKEY_LIST(g_host_hotkeys)
END_HOTKEY_LIST()
