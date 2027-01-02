// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.widget;

import android.content.Context;
import android.view.View;

/** A short message at the bottom of the screen, drawn by the UI itself (LinuxToasts). */
public class Toast {
	public static final int LENGTH_SHORT = 0, LENGTH_LONG = 1;
	/** Set by the UI: shows a message for so many milliseconds; a null text takes it away. */
	public interface Sink { void show(CharSequence text, long ms); }
	public static volatile Sink sink = (t, ms) -> { };

	private CharSequence text = "";
	private int duration;
	public Toast(Context c) { }
	public static Toast makeText(Context c, CharSequence text, int duration) { Toast t = new Toast(c); t.text = text; t.duration = duration; return t; }
	public static Toast makeText(Context c, int id, int duration) { return makeText(c, c.getResources().getText(id), duration); }
	public void show() { sink.show(text, duration == LENGTH_LONG ? 3500 : 2000); }
	public void cancel() { sink.show(null, 0); }
	public void setText(CharSequence t) { text = t; }
	public void setDuration(int d) { duration = d; }
	public void setGravity(int g, int x, int y) { }
	public void setView(View v) { }
}
