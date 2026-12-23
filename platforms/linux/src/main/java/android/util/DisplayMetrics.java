// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.util;

public class DisplayMetrics {
	public static final int DENSITY_DEFAULT = 160, DENSITY_XHIGH = 320, DENSITY_XXHIGH = 480;
	public int widthPixels, heightPixels, densityDpi = 160;
	public float density = 1f, scaledDensity = 1f, xdpi = 160f, ydpi = 160f;
	public void setTo(DisplayMetrics o) {
		widthPixels = o.widthPixels; heightPixels = o.heightPixels; densityDpi = o.densityDpi;
		density = o.density; scaledDensity = o.scaledDensity; xdpi = o.xdpi; ydpi = o.ydpi;
	}
}
