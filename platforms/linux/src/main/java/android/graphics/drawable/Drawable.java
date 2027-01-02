// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.graphics.drawable;

public abstract class Drawable {
	public interface Callback {
		void invalidateDrawable(Drawable d);
		void scheduleDrawable(Drawable d, Runnable what, long when);
		void unscheduleDrawable(Drawable d, Runnable what);
	}

	private final android.graphics.Rect bounds = new android.graphics.Rect();
	public static Drawable createFromStream(java.io.InputStream in, String name) {
		android.graphics.Bitmap b = android.graphics.BitmapFactory.decodeStream(in);
		return b == null ? null : new BitmapDrawable(null, b);
	}
	public final android.graphics.Rect getBounds() { return bounds; }
	public void invalidateSelf() { }
	public void scheduleSelf(Runnable what, long when) { }
	public void unscheduleSelf(Runnable what) { }
	public void setColorFilter(android.graphics.ColorFilter f) { }
	public int getOpacity() { return -3; }
	public int getIntrinsicWidth() { return -1; }
	public int getIntrinsicHeight() { return -1; }
	public void setBounds(int l, int t, int r, int b) { bounds.set(l, t, r, b); }
	public void setAlpha(int a) { }
	public void setTint(int c) { }
	public void draw(android.graphics.Canvas c) { }
}
