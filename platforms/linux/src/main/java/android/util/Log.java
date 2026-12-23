// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.util;

import java.io.*;

/** Android's log, on the error output of the program. Verbose and debug lines without an error attached are dropped. */
public final class Log {
	public static final int VERBOSE = 2, DEBUG = 3, INFO = 4, WARN = 5, ERROR = 6, ASSERT = 7;
	private static int put(String level, String tag, String msg, Throwable t) {
		System.err.println(level + "/" + tag + ": " + (msg == null ? "" : msg) + (t == null ? "" : "\n" + getStackTraceString(t)));
		return 0;
	}
	public static int v(String tag, String m) { return 0; }
	public static int v(String tag, String m, Throwable t) { return 0; }
	public static int d(String tag, String m) { return 0; }
	public static int d(String tag, String m, Throwable t) { return put("D", tag, m, t); }
	public static int i(String tag, String m) { return put("I", tag, m, null); }
	public static int i(String tag, String m, Throwable t) { return put("I", tag, m, t); }
	public static int w(String tag, String m) { return put("W", tag, m, null); }
	public static int w(String tag, String m, Throwable t) { return put("W", tag, m, t); }
	public static int w(String tag, Throwable t) { return put("W", tag, null, t); }
	public static int e(String tag, String m) { return put("E", tag, m, null); }
	public static int e(String tag, String m, Throwable t) { return put("E", tag, m, t); }
	public static int wtf(String tag, String m) { return put("F", tag, m, null); }
	public static int println(int p, String tag, String m) { return put("P", tag, m, null); }
	public static boolean isLoggable(String tag, int level) { return level >= INFO; }
	public static String getStackTraceString(Throwable t) {
		if (t == null) return "";
		StringWriter w = new StringWriter();
		t.printStackTrace(new PrintWriter(w));
		return w.toString();
	}
}
