// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.os;

public final class SystemClock {
	private SystemClock() { }
	public static long uptimeMillis() { return System.nanoTime() / 1_000_000; }
	public static long elapsedRealtime() { return uptimeMillis(); }
	public static long elapsedRealtimeNanos() { return System.nanoTime(); }
	public static long currentThreadTimeMillis() { return uptimeMillis(); }
	public static void sleep(long ms) { try { Thread.sleep(ms); } catch (InterruptedException e) { Thread.currentThread().interrupt(); } }
}
