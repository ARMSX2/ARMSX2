// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.text.format;

import android.content.Context;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

public class DateFormat {
	public static boolean is24HourFormat(Context c) {
		return !(java.text.DateFormat.getTimeInstance(java.text.DateFormat.SHORT) instanceof SimpleDateFormat f) || !f.toPattern().contains("a");
	}
	public static java.text.DateFormat getTimeFormat(Context c) { return java.text.DateFormat.getTimeInstance(java.text.DateFormat.SHORT); }
	public static java.text.DateFormat getDateFormat(Context c) { return java.text.DateFormat.getDateInstance(java.text.DateFormat.SHORT); }
	public static java.text.DateFormat getMediumDateFormat(Context c) { return java.text.DateFormat.getDateInstance(java.text.DateFormat.MEDIUM); }
	public static CharSequence format(CharSequence f, long t) { return format(f, new Date(t)); }
	public static CharSequence format(CharSequence f, Date t) { return new SimpleDateFormat(f.toString()).format(t); }
	public static char[] getDateFormatOrder(Context c) {
		String p = getDateFormat(c) instanceof SimpleDateFormat f ? f.toPattern() : "dMy";
		int d = p.indexOf('d'), m = p.indexOf('M'), y = p.indexOf('y');
		return y < d && y < m ? new char[] {'y', 'M', 'd'} : m < d ? new char[] {'M', 'd', 'y'} : new char[] {'d', 'M', 'y'};
	}
	/** The fields asked for, in day, month, year order. */
	public static String getBestDateTimePattern(Locale l, String skeleton) { return skeleton.contains("y") ? "d MMM yyyy" : "d MMM"; }
}
