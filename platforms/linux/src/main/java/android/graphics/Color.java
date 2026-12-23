// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.graphics;

/** Colours as packed ARGB numbers. */
public class Color {
	public static final int BLACK = 0xff000000, DKGRAY = 0xff444444, GRAY = 0xff888888, LTGRAY = 0xffcccccc, WHITE = 0xffffffff, RED = 0xffff0000, GREEN = 0xff00ff00,
		BLUE = 0xff0000ff, YELLOW = 0xffffff00, CYAN = 0xff00ffff, MAGENTA = 0xffff00ff, TRANSPARENT = 0;
	/** The colour as Android's wide colours hold it: sRGB in the upper half. */
	public static long pack(int c) { return (c & 0xffffffffL) << 32; }
	public static int alpha(int c) { return c >>> 24; }
	public static int red(int c) { return c >> 16 & 255; }
	public static int green(int c) { return c >> 8 & 255; }
	public static int blue(int c) { return c & 255; }
	public static int rgb(int r, int g, int b) { return argb(255, r, g, b); }
	public static int argb(int a, int r, int g, int b) { return a << 24 | r << 16 | g << 8 | b; }
	public static int parseColor(String s) {
		if (!s.startsWith("#") || s.length() != 7 && s.length() != 9) throw new IllegalArgumentException("Unknown color");
		int v = (int) Long.parseLong(s.substring(1), 16);
		return s.length() == 7 ? v | BLACK : v;
	}
	public static void colorToHSV(int c, float[] hsv) {
		float r = red(c) / 255f, g = green(c) / 255f, b = blue(c) / 255f, max = Math.max(r, Math.max(g, b)), d = max - Math.min(r, Math.min(g, b));
		float h = d == 0 ? 0 : max == r ? (g - b) / d : max == g ? 2 + (b - r) / d : 4 + (r - g) / d;
		hsv[0] = (h < 0 ? h + 6 : h) * 60;
		hsv[1] = max == 0 ? 0 : d / max;
		hsv[2] = max;
	}
	public static void RGBToHSV(int r, int g, int b, float[] hsv) { colorToHSV(rgb(r, g, b), hsv); }
	public static int HSVToColor(float[] hsv) { return HSVToColor(255, hsv); }
	public static int HSVToColor(int a, float[] hsv) { return argb(a, part(hsv, 5), part(hsv, 3), part(hsv, 1)); }
	private static int part(float[] hsv, int n) {
		float k = (n + hsv[0] / 60f) % 6;
		return Math.round(255 * (hsv[2] - hsv[2] * hsv[1] * Math.max(0, Math.min(1, Math.min(k, 4 - k)))));
	}
}
