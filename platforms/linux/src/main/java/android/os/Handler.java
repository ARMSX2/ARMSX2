// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.os;

public class Handler {
	public interface Callback { boolean handleMessage(Message m); }

	private final Looper looper;
	private final Callback callback;

	public Handler() { this(Looper.myLooper(), null); }
	public Handler(Callback c) { this(Looper.myLooper(), c); }
	public Handler(Looper l) { this(l, null); }
	public Handler(Looper l, Callback c) {
		if (l == null) throw new RuntimeException("no Looper on this thread");
		looper = l;
		callback = c;
	}

	public final Looper getLooper() { return looper; }
	public void handleMessage(Message m) { }

	public void dispatchMessage(Message m) {
		if (m.callback != null) m.callback.run();
		else if (callback == null || !callback.handleMessage(m)) handleMessage(m);
	}

	private boolean at(Message m, long when) { m.target = this; return looper.enqueue(m, when); }
	private Message of(Runnable r, Object token) { Message m = Message.obtain(); m.callback = r; m.obj = token; return m; }
	private static long in(long ms) { return SystemClock.uptimeMillis() + Math.max(0, ms); }

	public final boolean post(Runnable r) { return at(of(r, null), in(0)); }
	public final boolean postDelayed(Runnable r, long ms) { return at(of(r, null), in(ms)); }
	public final boolean postDelayed(Runnable r, Object token, long ms) { return at(of(r, token), in(ms)); }
	public final boolean postAtTime(Runnable r, long when) { return at(of(r, null), when); }
	public final boolean postAtTime(Runnable r, Object token, long when) { return at(of(r, token), when); }
	public final boolean postAtFrontOfQueue(Runnable r) { return at(of(r, null), 0); }
	public final void removeCallbacks(Runnable r) { looper.remove(m -> m.target == this && m.callback == r); }
	public final void removeCallbacksAndMessages(Object token) { looper.remove(m -> m.target == this && (token == null || m.obj == token)); }
	public final boolean hasCallbacks(Runnable r) { return looper.has(m -> m.target == this && m.callback == r); }

	public final Message obtainMessage(int what) { return obtainMessage(what, null); }
	public final Message obtainMessage(int what, Object obj) { Message m = Message.obtain(this, what); m.obj = obj; return m; }
	public final boolean sendMessage(Message m) { return at(m, in(0)); }
	public final boolean sendMessageDelayed(Message m, long ms) { return at(m, in(ms)); }
	public final boolean sendEmptyMessage(int what) { return sendMessage(obtainMessage(what)); }
	public final boolean sendEmptyMessageDelayed(int what, long ms) { return sendMessageDelayed(obtainMessage(what), ms); }
	public final void removeMessages(int what) { looper.remove(m -> m.target == this && m.callback == null && m.what == what); }
	public final boolean hasMessages(int what) { return looper.has(m -> m.target == this && m.callback == null && m.what == what); }
}
