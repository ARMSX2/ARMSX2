// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux;

import java.util.ArrayList;

/**
 * The one class the SDL program and the UI know each other by. The program calls the plain methods and implements the
 * native ones. Calls that change the UI are queued to the UI thread, which is the thread inside run; those that come
 * before it is ready wait for it.
 */
public final class HostBridge {
	private HostBridge() { }

	private static final ArrayList<Runnable> early = new ArrayList<>();
	private static android.os.Handler ui;

	static {
		// The program holds the native functions itself, under the name its Android library has.
		try { System.loadLibrary("emucore"); } catch (UnsatisfiedLinkError e) { System.err.println("HostBridge: " + e.getMessage()); }
	}

	static synchronized void post(Runnable r) {
		if (ui != null) ui.post(r); else early.add(r);
	}

	// ---- Called by the program ----

	public static void run(String dataRoot, String resources, String uiDir, int w, int h, float refresh, boolean library, String resumeState) {
		android.os.Looper.prepareMainLooper();
		LinuxUi.INSTANCE.start(dataRoot, uiDir, w, h, refresh, library, resumeState);
		synchronized (HostBridge.class) {
			ui = new android.os.Handler(android.os.Looper.getMainLooper());
			early.forEach(ui::post);
			early.clear();
		}
		android.os.Looper.loop();
		LinuxUi.INSTANCE.stop();
	}

	public static boolean gpuInit(long instance, long physicalDevice, long device, long queue, int family, long getInstanceProcAddr, long getDeviceProcAddr, int apiVersion) {
		return Picture.INSTANCE.gpuInit(instance, physicalDevice, device, queue, family, getInstanceProcAddr, getDeviceProcAddr, apiVersion);
	}
	public static int gpuDraw(long vkImage, int vkFormat, int vkUsage, int w, int h) { return Picture.INSTANCE.gpuDraw(vkImage, vkFormat, vkUsage, w, h); }
	public static void gpuShutdown(boolean deviceLost) { Picture.INSTANCE.gpuShutdown(deviceLost); }
	public static boolean softwareDraw(java.nio.ByteBuffer rgba, int w, int h, int stride) { return Picture.INSTANCE.softwareDraw(rgba, w, h, stride); }

	public static void onPresented(long nanoTime) { post(LinuxUi.INSTANCE::presented); }
	public static int[] panel(boolean connected, float x, float y, boolean held) {
		return PanelOutput.INSTANCE.exchange(connected, x, y, held);
	}
	public static void onResize(int w, int h, float refresh) { post(() -> LinuxUi.INSTANCE.resize(w, h, refresh)); }
	public static void onKey(int deviceId, int source, int keyCode, int scanCode, boolean down, int repeat) {
		post(() -> LinuxInput.INSTANCE.key(deviceId, source, keyCode, scanCode, down, repeat));
	}
	public static void onAxes(int deviceId, float x, float y, float z, float rz, float lTrigger, float rTrigger, float hatX, float hatY) {
		post(() -> LinuxInput.INSTANCE.axes(deviceId, x, y, z, rz, lTrigger, rTrigger, hatX, hatY));
	}
	public static void onPointer(int action, int id, float x, float y, boolean touch, int buttons, float scrollY) {
		post(() -> LinuxInput.INSTANCE.pointer(action, id, x, y, touch, buttons, scrollY));
	}
	public static void onText(String text) { post(() -> LinuxInput.INSTANCE.text(text)); }
	public static void onDevice(int deviceId, String name, int vendor, int product, boolean nintendo, boolean connected) {
		post(() -> LinuxInput.INSTANCE.device(deviceId, name, vendor, product, nintendo, connected));
	}
	public static void openPauseMenu() { post(LinuxUi.INSTANCE::openPauseMenu); }
	public static void resumeFailed() { post(LinuxUi.INSTANCE::resumeFailed); }
	public static void saveStateAndExit() { post(LinuxUi.INSTANCE::saveStateAndExit); }
	public static void adoptGame(String path, String serial, String title, boolean externalLauncher) { post(() -> LinuxUi.INSTANCE.adoptGame(path, serial, title, externalLauncher)); }
	public static void requestExit() { post(() -> android.os.Looper.myLooper().quit()); }

	// ---- Implemented by the program ----

	public static native void setVisible(boolean visible, boolean opaque);
	public static native void invalidate();
	public static native void setBaseSetting(String section, String key, String type, String value);
	public static native void commitBaseSettings();
	public static native String[] getBaseSettings();
	public static native boolean regionalCircleConfirm();
	public static native String[] getInputOptions();
	public static native String keyboardName(int scan);
	public static native String[] getMappingDevices();
	public static native String[] getVibrationMotors();
	public static native boolean testRumble(String large, String small);
	public static native boolean mapController(int port, String device);
	// Triples of serial, total seconds, last played (Unix seconds).
	public static native String[] getPlayHistory();
	public static native String[] getInputProfiles();
	public static native boolean saveInputProfile(String name, boolean overwrite);
	public static native boolean loadInputProfile(String name);
	public static native void osdMessage(String text, float seconds);
	public static native boolean hasDesktop();
	public static native void returnToDesktop();
	public static native void exitApp();
	public static native void waitForVMEnd();
	public static native void answerResume(boolean load);
	public static native String resumePath(String disc);
}
