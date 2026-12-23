// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.os;

import java.util.Locale;

public final class LocaleList {
	private final Locale[] list;
	public LocaleList(Locale... l) { list = l; }
	public static LocaleList getDefault() { return new LocaleList(Locale.getDefault()); }
	public Locale get(int i) { return i < list.length ? list[i] : null; }
	public int size() { return list.length; }
	public boolean isEmpty() { return list.length == 0; }
	public String toLanguageTags() { return list.length == 0 ? "" : list[0].toLanguageTag(); }
}
