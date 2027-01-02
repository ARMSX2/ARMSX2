// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.os;

public class Process {
	public static final int THREAD_PRIORITY_BACKGROUND = 10, THREAD_PRIORITY_DISPLAY = -4, THREAD_PRIORITY_URGENT_DISPLAY = -8,
		THREAD_PRIORITY_AUDIO = -16, THREAD_PRIORITY_URGENT_AUDIO = -19, THREAD_PRIORITY_DEFAULT = 0, THREAD_PRIORITY_VIDEO = -10;
	public static int myPid() { return (int) ProcessHandle.current().pid(); }
	public static int myTid() { return (int) Thread.currentThread().threadId(); }
	public static UserHandle myUserHandle() { return null; }
	public static int myUid() { return 0; }
	public static void setThreadPriority(int p) { }
	public static void setThreadPriority(int tid, int p) { }
	public static boolean is64Bit() { return true; }
	/** The app ends itself this way after a factory reset: leave through the program that hosts the UI. */
	public static void killProcess(int pid) { if (pid == myPid()) com.armsx2.linux.HostBridge.exitApp(); }
}
