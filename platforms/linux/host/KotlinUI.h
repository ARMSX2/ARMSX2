// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// The Android app's Kotlin UI in place of Big Picture. It runs as a native image in the `ui` directory beside
/// the program, on a thread of its own, and is drawn over the game through GSHostOverlay.
///
/// Its Java side is com.armsx2.linux.HostBridge. The native functions of the app's NativeApp class are in
/// native-lib.cpp (see KotlinBridge.h).
namespace KotlinUI
{
	/// Select the UI once, after setting AppRoot and before starting the CPU thread.
	void Detect(bool legacy_requested);

	/// Whether this launch can use the packaged UI.
	bool IsAvailable();

	/// Warm the file cache for the native image and Skia while controllers are being detected.
	void PrefetchLibrary();

	struct WindowActions
	{
		bool desktop : 1;
		bool toggle_fullscreen : 1;
		bool mouse_lock : 1;
	};

	/// CPU thread, before input is polled. Has the pause menu hotkey and the guide button open this UI.
	void InstallHooks(WindowActions actions);

	/// CPU thread, after VMManager::Internal::CPUThreadInitialize: that installs the fault handlers, and Java
	/// has to find them in place, so that it passes on the faults that are not its own.
	/// `library`: show the library. Otherwise a game runs, and the UI stays hidden until the pause menu is asked
	/// for. The GS must be open.
	void Start(bool library, std::string resume_state = {});
	/// CPU thread, once a directly launched game has a second display.
	void StartForPanel();

	/// CPU thread. The command-line disc waits for a choice before booting.
	std::optional<bool> TakeResumeAnswer();
	void ResumeFailed();
	void AdoptGame();

	/// Start() was called, and the UI has not failed since.
	bool IsStarted();

	/// Window thread. A tap is in panel coordinates. A negative x requests the next sample without a tap.
	struct Panel
	{
		static constexpr int WIDTH = 1280, HEIGHT = 800;
		u32 generation = 0;
		s32 scene = 0;
		u32 items = 0;
		std::vector<u32> pixels;
		bool Current() const;
		void Presented(bool visible) const;
		bool Update(bool connected, float x = -1, float y = -1, bool held = false);
	};

	/// Whether Java was ever started in this process. It is still running then.
	bool HasRun();

	/// CPU thread, after the GS has closed and Host::RunOnCPUThread runs its work in the caller. Ends the UI
	/// thread. Java goes on until the process ends, which then has to happen without running destructors.
	void Stop();

	/// CPU thread, wherever input is polled: repeats held buttons.
	void PollInput();

	/// The window has another size, or the display another rate. The GS thread tells the UI when it draws.
	void NoteRefreshRate(float refresh_rate);

	/// CPU thread. Opens the pause menu, starting Java first if it does not run yet.
	void OpenPauseMenu();
	void SaveStateAndExit();

	// Host:: callbacks.
	void OnDeviceConnected(std::string_view identifier, std::string_view name);
	void OnDeviceDisconnected(std::string_view identifier);
	void OnVMPaused();
	void OnVMResumed();
	void OnStateLoaded();
	void OnGameChanged(const std::string& title, const std::string& elf_override, const std::string& disc_path,
		const std::string& disc_serial, u32 disc_crc, u32 current_crc);

	// Upcalls into HostBridge for KotlinInput.cpp. Nothing happens while Java does not run.
	void SendKey(int device_id, int source, int key_code, int scan_code, bool down, int repeat);
	void SendAxes(int device_id, const float (&axes)[6]);
	void SendPointer(int action, int id, float x, float y, bool touch, int buttons, float scroll_y);
	void SendText(const char* text);
	void SendDevice(int device_id, const std::string& name, int vendor, int product, bool nintendo, bool connected);

	namespace Input
	{
		void Install();
		void Uninstall();
		// SDL owns the window only in the handheld frontend.
		void InstallWindow();
		void PollWindow();
		/// CPU thread. The overlay was shown or hidden: whoever loses the sticks gets them centred.
		void OnVisibilityChanged(bool visible);
		void Poll();
		/// Sends every controller that is connected.
		void SendDevices();
	} // namespace Input
} // namespace KotlinUI
