// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package kr.co.iefriends.pcsx2;

import com.armsx2.linux.HostBridge;

/** The few of the app's native functions that run.py uses. */
public final class NativeApp {
	static { System.loadLibrary("emucore"); }

	public static native boolean runVMThread(String path);
	public static native int getLastBootResult();
	public static native String getLastBootError();
	public static native boolean hasActiveVM();
	public static native void pause();
	public static native void resume();
	public static native void shutdownVM(boolean allowResume);
	public static native int getPresentedFrameCount();
	public static native void renderSoftware();
	public static native void renderVulkan();
	public static native void renderUpscalemultiplier(float value);
	public static native String getGamePathSlot(int slot);
	public static native boolean saveStateToSlot(int slot);
	public static native boolean loadStateFromSlot(int slot);

	public static void vmSetPaused(boolean paused) { HostBridge.note("vmSetPaused " + paused); }
	public static void onStateLoaded() { HostBridge.note("onStateLoaded"); }
	public static void onDiscProgramStarted(String serial) { HostBridge.note("onDiscProgramStarted " + serial); }
	public static void onAutoTuneCommitted(String serial, String section, String key, String value) {}
}
