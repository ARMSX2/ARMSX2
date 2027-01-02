// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.text.format;

import android.content.Context;

public final class Formatter {
	public static String formatFileSize(Context c, long bytes) {
		String[] units = {"B", "kB", "MB", "GB", "TB"};
		double x = bytes;
		int i = 0;
		while (x >= 1000 && i < units.length - 1) { x /= 1000; i++; }
		return i == 0 ? bytes + " B" : String.format(x < 10 ? "%.2f %s" : x < 100 ? "%.1f %s" : "%.0f %s", x, units[i]);
	}
	public static String formatShortFileSize(Context c, long bytes) { return formatFileSize(c, bytes); }
}
