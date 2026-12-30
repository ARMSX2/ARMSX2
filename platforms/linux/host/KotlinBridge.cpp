// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The native functions of the Android app's NativeApp class that differ in this program: here the program's CPU
// thread runs the game, not a thread of the app's, and the core numbers its save slots from 1. native-lib.cpp has
// the others, and its versions of these are for Android only.

#include "KotlinBridge.h"

#include "pcsx2/Config.h"
#include "pcsx2/Host.h"
#include "pcsx2/MTGS.h"
#include "pcsx2/VMManager.h"

#include "common/ARCADE.h"
#include "common/Console.h"
#include "common/Error.h"
#include "common/FileSystem.h"

#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

// native-lib.cpp
std::string GetJavaString(JNIEnv* env, jstring jstr);
extern "C" JNIEXPORT jbyteArray JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_getSaveStateImage(JNIEnv*, jclass, jstring);

namespace
{
	/// Guards everything here.
	std::mutex s_mutex;
	std::condition_variable s_vm_ended_cv;
	bool s_vm_ended = true;

	void WaitForVMEnd()
	{
		std::unique_lock lock(s_mutex);
		s_vm_ended_cv.wait(lock, []() { return s_vm_ended; });
	}

	/// The files of the next arcade game, as the app found them.
	std::string s_arcade_elf;
	std::string s_arcade_media;
	std::string s_arcade_sram;

	/// Why the last boot failed, and its VMBootResult. Empty and 0 if it did not.
	std::string s_boot_error;
	int s_boot_result = 0;
	Error::Type s_boot_file_error = Error::Type::None;

	/// What other threads reported while VMManager::Initialize ran, which is where the GS thread says why the
	/// device did not open. The CPU thread's own failures are in Initialize's Error, and what it reports besides
	/// are warnings that do not stop the boot.
	bool s_collect_reports = false;
	std::thread::id s_boot_thread;
	std::string s_reports;

	/// The app numbers slots from 0, the core and its hotkeys and file names from 1.
	s32 CoreSlot(jint app_slot)
	{
		return app_slot >= 0 ? app_slot + 1 : app_slot;
	}

	std::string SlotPath(jint app_slot)
	{
		return VMManager::GetSaveStateFileName(
			VMManager::GetDiscSerial().c_str(), VMManager::GetDiscCRC(), CoreSlot(app_slot));
	}

	/// CPU thread.
	bool Boot(const VMBootParameters& params)
	{
		Error error;
		VMBootResult result = VMBootResult::StartupFailure;
		if (!VMManager::Internal::IsOnCPUThread())
		{
			// The CPU thread has ended, and work for it runs in its caller.
			Error::SetStringView(&error, "The program is closing.");
		}
		else if (VMManager::GetState() != VMState::Shutdown)
		{
			Error::SetStringView(&error, "Another game is still running.");
		}
		else
		{
			{
				std::lock_guard lock(s_mutex);
				s_collect_reports = true;
				s_boot_thread = std::this_thread::get_id();
				s_reports.clear();
			}
			KotlinBridge::SetBooting(true);
			result = VMManager::Initialize(params, &error);
		}

		{
			std::lock_guard lock(s_mutex);
			s_collect_reports = false;
			if (result == VMBootResult::StartupSuccess)
			{
				s_vm_ended = false;
			}
			else
			{
				s_boot_error = s_reports.empty() ? error.GetDescription() : std::move(s_reports);
				s_boot_file_error = error.GetType();
				s_boot_result = static_cast<int>(result);
				Console.ErrorFmt("The game did not start (result {}): {}", s_boot_result, s_boot_error);
			}
		}

		if (result == VMBootResult::StartupSuccess)
			VMManager::SetState(VMState::Running);
		KotlinBridge::SetBooting(false);
		return result == VMBootResult::StartupSuccess;
	}
} // namespace

Error::Type KotlinBridge::LastBootFileError()
{
	std::lock_guard lock(s_mutex);
	return s_boot_file_error;
}

void KotlinBridge::OnCommandLineBoot()
{
	// Command-line boots bypass Boot(), but the same shutdown call must wait for them.
	std::lock_guard lock(s_mutex);
	s_vm_ended = false;
}

void KotlinBridge::OnVMEnded()
{
	{
		std::lock_guard lock(s_mutex);
		s_vm_ended = true;
	}
	s_vm_ended_cv.notify_all();
}

void KotlinBridge::OnErrorReported(std::string_view title, std::string_view message)
{
	std::lock_guard lock(s_mutex);
	if (!s_collect_reports || message.empty() || std::this_thread::get_id() == s_boot_thread)
		return;

	if (!s_reports.empty())
		s_reports += '\n';
	// These titles say nothing the message does not.
	if (!title.empty() && title != "Error" && title != "GS")
	{
		s_reports.append(title);
		s_reports += ' ';
	}
	s_reports.append(message);
}

extern "C" {

// The program looks the callbacks up itself (KotlinBridge::Bind), and has set up the folders and the settings.
JNIEXPORT void JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_initialize(JNIEnv*, jclass, jstring, jstring, jstring, jint) {}

JNIEXPORT jstring JNICALL Java_com_armsx2_linux_HostBridge_resumePath(JNIEnv* env, jclass, jstring disc)
{
	const std::string path = GetJavaString(env, disc);
	std::string state;
	Host::RunOnCPUThread([&]() {
		if (VMManager::GetState() == VMState::Shutdown && !path.empty())
			state = VMManager::GetSaveStateFileName(path.c_str(), -1);
	}, true);
	return env->NewStringUTF(!state.empty() && FileSystem::FileExists(state.c_str()) ? state.c_str() : "");
}

JNIEXPORT void JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_setArcadeLaunchFiles(
	JNIEnv* env, jclass, jstring elf, jstring media, jstring sram)
{
	std::lock_guard lock(s_mutex);
	s_arcade_elf = GetJavaString(env, elf);
	s_arcade_media = GetJavaString(env, media);
	s_arcade_sram = GetJavaString(env, sram);
}

JNIEXPORT jstring JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_getLastBootError(JNIEnv* env, jclass)
{
	std::lock_guard lock(s_mutex);
	return env->NewStringUTF(s_boot_error.c_str());
}

JNIEXPORT jint JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_getLastBootResult(JNIEnv*, jclass)
{
	std::lock_guard lock(s_mutex);
	return s_boot_result;
}

// Returns when the game has ended, or false when it did not start (getLastBootError() says why).
static jboolean RunVMThread(JNIEnv* env, jstring path, std::optional<bool> fast_boot)
{
	VMBootParameters params;
	params.filename = GetJavaString(env, path);
	params.fast_boot = fast_boot;
	{
		std::lock_guard lock(s_mutex);
		params.arcade_elf = std::exchange(s_arcade_elf, {});
		params.arcade_media = std::exchange(s_arcade_media, {});
		params.arcade_sram = std::exchange(s_arcade_sram, {});
		s_boot_error.clear();
		s_boot_result = 0;
		s_boot_file_error = Error::Type::None;
	}

	bool booted = false;
	Host::RunOnCPUThread([&params, &booted]() { booted = Boot(params); }, true);
	if (!booted)
		return JNI_FALSE;

	WaitForVMEnd();
	return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_runVMThread(JNIEnv* env, jclass, jstring path)
{
	return RunVMThread(env, path, std::nullopt);
}

JNIEXPORT jboolean JNICALL Java_com_armsx2_linux_HostBridge_runWithBootMode(JNIEnv* env, jclass, jstring path, jboolean fast_boot)
{
	return RunVMThread(env, path, fast_boot == JNI_TRUE);
}

JNIEXPORT void JNICALL Java_com_armsx2_linux_HostBridge_waitForVMEnd(JNIEnv*, jclass)
{
	WaitForVMEnd();
}

JNIEXPORT void JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_shutdownVM(JNIEnv*, jclass, jboolean allow_resume)
{
	Host::RunOnCPUThread([allow_resume]() {
		KotlinBridge::RequestGameShutdown(allow_resume == JNI_TRUE && EmuConfig.SaveStateOnShutdown);
	});

	// The host waits for memory card writes and flushes the resume state before returning to the library.
	WaitForVMEnd();
}

JNIEXPORT jboolean JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_saveStateToSlot(JNIEnv*, jclass, jint slot)
{
	std::string error = "No game is running.";
	std::string path;
	Host::RunOnCPUThread([slot, &error, &path]() {
		// States are named by the disc's CRC, or by the serial alone for an arcade game, which has no disc.
		if (!VMManager::HasValidVM() || (VMManager::GetDiscCRC() == 0 && !Arcade::IsActive()))
			return;

		error.clear();
		path = SlotPath(slot);
		VMManager::SaveStateToSlot(CoreSlot(slot), false, [&error](const std::string& reason) { error = reason; });
	}, true);

	if (error.empty() && FileSystem::FileExists(path.c_str()))
		return JNI_TRUE;
	Console.ErrorFmt("Saving to slot {} failed: {}", CoreSlot(slot), error);
	return JNI_FALSE;
}

JNIEXPORT jboolean JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_loadStateFromSlot(JNIEnv*, jclass, jint slot)
{
	KotlinBridge::SetStateLoadError({});
	bool loaded = false;
	Host::RunOnCPUThread([slot, &loaded]() {
		if (!VMManager::HasValidVM() || !VMManager::HasSaveStateInSlot(VMManager::GetDiscSerial().c_str(),
				VMManager::GetDiscCRC(), CoreSlot(slot)))
		{
			return;
		}

		Error error;
		loaded = VMManager::LoadStateFromSlot(CoreSlot(slot), false, &error);
		if (loaded)
			MTGS::PresentCurrentFrame(); // the game may be paused, and draws nothing then
		else
			KotlinBridge::SetStateLoadError(error.GetDescription());
	}, true);
	return loaded;
}

JNIEXPORT jstring JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_getGamePathSlot(JNIEnv* env, jclass, jint slot)
{
	const std::string path = SlotPath(slot);
	return path.empty() ? nullptr : env->NewStringUTF(path.c_str());
}

JNIEXPORT jbyteArray JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_getImageSlot(JNIEnv* env, jclass clazz, jint slot)
{
	return Java_kr_co_iefriends_pcsx2_NativeApp_getSaveStateImage(env, clazz, env->NewStringUTF(SlotPath(slot).c_str()));
}

// All of the performance overlay on or off. The settings keep what the player chose.
JNIEXPORT void JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_osdShowAll(JNIEnv*, jclass, jboolean enabled)
{
	Host::RunOnCPUThread([show = (enabled == JNI_TRUE)]() {
		Pcsx2Config::GSOptions& gs = EmuConfig.GS;
		gs.OsdShowFPS = show;
		gs.OsdShowSpeed = show;
		gs.OsdShowResolution = show;
		gs.OsdShowCPU = show;
		gs.OsdShowGPU = show;
		gs.OsdShowGSStats = show;
		gs.OsdShowFrameTimes = show;
		gs.OsdShowHardwareInfo = show;
		gs.OsdShowVersion = show;
		gs.OsdShowSettings = show;
		gs.OsdShowInputs = show;
		if (MTGS::IsOpen())
			MTGS::ApplySettings();
	});
}

// The core picks the renderer for "Auto" by itself here.
JNIEXPORT void JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_setAutoRendererGpuStrings(JNIEnv*, jclass, jstring, jstring, jstring) {}

// Port 2 has what the player bound to it.
JNIEXPORT void JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_enablePad2(JNIEnv*, jclass) {}

// The window is the program's.
JNIEXPORT void JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_onNativeSurfaceChanged(JNIEnv*, jclass, jobject, jint, jint) {}
JNIEXPORT void JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_onNativeSurfaceDestroyed(JNIEnv*, jclass) {}

// Microphones (Oboe).
JNIEXPORT void JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_setMicDevices(JNIEnv*, jclass, jstring) {}
JNIEXPORT jboolean JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_micTestStart(JNIEnv*, jclass, jstring) { return JNI_FALSE; }
JNIEXPORT jfloat JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_micTestLevel(JNIEnv*, jclass) { return -1.0f; }
JNIEXPORT void JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_micTestStop(JNIEnv*, jclass) {}

// Remote play (remote_play.cpp, remote_play_upnp.cpp).
JNIEXPORT jboolean JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_remotePlayStart(JNIEnv*, jclass, jint, jint) { return JNI_FALSE; }
JNIEXPORT void JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_remotePlayStop(JNIEnv*, jclass) {}
JNIEXPORT jint JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_remotePlayPollVideo(JNIEnv*, jclass, jobject, jintArray, jint) { return -1; }
JNIEXPORT jint JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_remotePlayPollAudio(JNIEnv*, jclass, jobject, jint, jint) { return -1; }
JNIEXPORT jboolean JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_remotePlayCounters(JNIEnv*, jclass, jintArray) { return JNI_FALSE; }
JNIEXPORT jlong JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_remotePlayImportFrame(JNIEnv*, jclass, jint, jint) { return 0; }
JNIEXPORT void JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_remotePlayDestroyImage(JNIEnv*, jclass, jlong) {}
JNIEXPORT void JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_remotePlayReleaseFrame(JNIEnv*, jclass, jint, jint) {}
JNIEXPORT void JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_remotePlaySetHardware(JNIEnv*, jclass, jboolean) {}
JNIEXPORT jboolean JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_remotePlayPaused(JNIEnv*, jclass) { return JNI_FALSE; }
JNIEXPORT jstring JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_remotePlayUpnpPrepare(JNIEnv*, jclass) { return nullptr; }
JNIEXPORT jstring JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_remotePlayUpnpMap(JNIEnv*, jclass, jint, jint, jint) { return nullptr; }
JNIEXPORT void JNICALL Java_kr_co_iefriends_pcsx2_NativeApp_remotePlayUpnpUnmap(JNIEnv*, jclass, jint) {}

} // extern "C"
