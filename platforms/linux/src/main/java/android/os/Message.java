// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.os;

public final class Message {
	public int what, arg1, arg2;
	public Object obj;
	public Messenger replyTo;
	Handler target;
	Runnable callback;
	long when, seq;
	private Bundle data;

	public static Message obtain() { return new Message(); }
	public static Message obtain(Handler h) { Message m = new Message(); m.target = h; return m; }
	public static Message obtain(Handler h, int what) { Message m = obtain(h); m.what = what; return m; }
	public static Message obtain(Handler h, Runnable r) { Message m = obtain(h); m.callback = r; return m; }
	public void sendToTarget() { target.sendMessage(this); }
	public Handler getTarget() { return target; }
	public Bundle getData() { if (data == null) data = new Bundle(); return data; }
	public void setData(Bundle b) { data = b; }
	public void recycle() { }
}
