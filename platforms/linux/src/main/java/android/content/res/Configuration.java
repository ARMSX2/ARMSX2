// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.content.res;

import android.os.LocaleList;
import java.util.Locale;

public final class Configuration {
	public static final int ORIENTATION_UNDEFINED = 0, ORIENTATION_PORTRAIT = 1, ORIENTATION_LANDSCAPE = 2;
	public static final int UI_MODE_NIGHT_MASK = 0x30, UI_MODE_NIGHT_NO = 0x10, UI_MODE_NIGHT_YES = 0x20, UI_MODE_TYPE_MASK = 0xf, UI_MODE_TYPE_NORMAL = 1, UI_MODE_TYPE_TELEVISION = 4;
	public static final int KEYBOARD_NOKEYS = 1, KEYBOARD_QWERTY = 2;
	public int orientation = ORIENTATION_LANDSCAPE, screenWidthDp, screenHeightDp, smallestScreenWidthDp, densityDpi = 160, uiMode = UI_MODE_TYPE_NORMAL | UI_MODE_NIGHT_YES;
	public int keyboard = KEYBOARD_NOKEYS;
	public float fontScale = 1f;
	private Locale locale = Locale.getDefault();

	public Configuration() { }
	public Configuration(Configuration c) {
		orientation = c.orientation; screenWidthDp = c.screenWidthDp; screenHeightDp = c.screenHeightDp; smallestScreenWidthDp = c.smallestScreenWidthDp;
		densityDpi = c.densityDpi; uiMode = c.uiMode; keyboard = c.keyboard; fontScale = c.fontScale; locale = c.locale;
	}
	public LocaleList getLocales() { return new LocaleList(locale); }
	public void setLocale(Locale l) { locale = l; }
	public int getLayoutDirection() { return 0; }
}
