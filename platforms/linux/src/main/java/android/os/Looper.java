// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.os;

import java.util.PriorityQueue;
import java.util.function.Predicate;

/** A message queue tied to one thread. The main one belongs to the UI thread, which HostBridge.run turns into its loop. */
public final class Looper {
	private static final ThreadLocal<Looper> CURRENT = new ThreadLocal<>();
	private static volatile Looper main;

	private final PriorityQueue<Message> queue = new PriorityQueue<>((a, b) -> a.when != b.when ? Long.compare(a.when, b.when) : Long.compare(a.seq, b.seq));
	private final Thread thread = Thread.currentThread();
	private long nextSeq;
	private boolean quitting, quitWhenIdle;

	private Looper() { }

	public static void prepare() {
		if (CURRENT.get() != null) throw new RuntimeException("Only one Looper may be created per thread");
		CURRENT.set(new Looper());
	}

	/** Makes the calling thread the main thread. */
	public static synchronized void prepareMainLooper() {
		if (CURRENT.get() == null) prepare();
		main = CURRENT.get();
	}

	public static Looper getMainLooper() { return main; }
	public static Looper myLooper() { return CURRENT.get(); }
	public Thread getThread() { return thread; }
	public boolean isCurrentThread() { return Thread.currentThread() == thread; }

	/** Told of a message that threw. */
	public static java.util.function.Consumer<Throwable> onFailure;

	/** Runs the calling thread's messages until quit. A message that throws is logged and the loop goes on: one broken
	 *  page must not take the running game down with it. */
	public static void loop() {
		Looper me = CURRENT.get();
		for (Message m; (m = me.next()) != null; ) {
			try {
				m.target.dispatchMessage(m);
			} catch (Throwable t) {
				android.util.Log.e("Looper", "a message failed", t);
				if (onFailure != null) onFailure.accept(t);
			}
		}
	}

	private synchronized Message next() {
		while (true) {
			if (quitting) return null;
			Message head = queue.peek();
			long now = SystemClock.uptimeMillis();
			if (head != null && head.when <= now) return queue.poll();
			if (quitWhenIdle) return null;
			try {
				if (head == null) wait(); else wait(head.when - now);
			} catch (InterruptedException e) {
				return null;
			}
		}
	}

	synchronized boolean enqueue(Message m, long when) {
		if (quitting || quitWhenIdle) return false;
		m.when = when;
		m.seq = nextSeq++;
		queue.add(m);
		notifyAll();
		return true;
	}

	synchronized void remove(Predicate<Message> which) { queue.removeIf(which); }
	synchronized boolean has(Predicate<Message> which) { return queue.stream().anyMatch(which); }

	public synchronized void quit() { quitting = true; queue.clear(); notifyAll(); }
	public synchronized void quitSafely() { quitWhenIdle = true; notifyAll(); }
}
