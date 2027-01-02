// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Error.h"
#include "common/Pcsx2Types.h"

#include <jni.h>

#include <string>
#include <string_view>

/// Between the Linux frontend and the native functions of the Android app's NativeApp class. Most of those are in
/// native-lib.cpp, which on Android is also the app's Host:: implementation. Here Main.cpp is that, and
/// KotlinBridge.cpp has the native functions that work differently in this program.
namespace KotlinBridge
{
	// In native-lib.cpp. The callbacks come on the CPU thread and have to be made whether or not Java runs: they
	// also keep the state the native functions work from.

	/// Looks up NativeApp's callbacks. `native_app` is a global reference. A callback that is missing leaves a
	/// Java exception. Once, on the UI thread, as soon as Java runs.
	void Bind(JNIEnv* env, jclass native_app);

	void OnVMStarting();
	void OnVMStarted();
	void OnStateLoaded(JNIEnv* env);
	Error::Type LastBootFileError();
	void OnVMPaused();
	void OnVMResumed();
	void OnVMDestroyed();
	void OnGameChanged(const std::string& title, const std::string& elf_override, const std::string& disc_path,
		const std::string& disc_serial, u32 disc_crc, u32 current_crc);

	/// CPU thread. A pause asked for between SetBooting(true) and SetBooting(false) is made at the latter.
	void SetBooting(bool booting);

	/// What getLastStateLoadError() returns.
	void SetStateLoadError(std::string reason);

	/// Implemented by the frontend. The player already confirmed in Compose.
	/// Finish any memory card write before stopping the VM.
	void RequestGameShutdown(bool save_state);

	/// Whether the UI's exit-to-launcher preference applies to command-line games.
	bool UsesExternalLauncher();

	// In KotlinBridge.cpp.

	/// CPU thread. A game started outside the UI now participates in its shutdown wait.
	void OnCommandLineBoot();

	/// CPU thread. VMManager::Shutdown has returned, so another game can start.
	void OnVMEnded();

	/// Any thread. Collected during a boot, to tell the player why it failed.
	void OnErrorReported(std::string_view title, std::string_view message);
} // namespace KotlinBridge
