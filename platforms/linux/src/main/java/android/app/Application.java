// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.app;

import android.content.Context;
import android.content.ContextWrapper;

public class Application extends ContextWrapper {
	public Application() { super(null); }
	public Application(Context base) { super(base); }
	public void onCreate() { }
	@Override public Context getApplicationContext() { return this; }
}
