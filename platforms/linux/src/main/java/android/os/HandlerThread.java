// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.os;

import java.util.concurrent.CountDownLatch;

public class HandlerThread extends Thread {
	private final CountDownLatch ready = new CountDownLatch(1);
	private volatile Looper looper;

	public HandlerThread(String name) { this(name, 0); }
	public HandlerThread(String name, int priority) { super(name); setDaemon(true); }

	@Override public void run() {
		Looper.prepare();
		looper = Looper.myLooper();
		ready.countDown();
		Looper.loop();
	}

	public Looper getLooper() {
		if (!isAlive()) return null;
		try { ready.await(); } catch (InterruptedException e) { return null; }
		return looper;
	}

	public boolean quit() { Looper l = getLooper(); if (l != null) l.quit(); return l != null; }
	public boolean quitSafely() { Looper l = getLooper(); if (l != null) l.quitSafely(); return l != null; }
}
