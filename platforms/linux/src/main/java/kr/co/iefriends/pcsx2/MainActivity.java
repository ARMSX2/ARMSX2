// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package kr.co.iefriends.pcsx2;

import android.content.Context;
import java.io.*;
import java.nio.file.*;

/** The part of the Android app's first screen that later code still calls. */
public final class MainActivity {
	public static void copyFile(Context c, String asset, String to) {
		Path target = Path.of(to);
		if (Files.exists(target)) return;
		try (InputStream in = c.getAssets().open(asset)) {
			Files.createDirectories(target.getParent());
			Files.copy(in, target);
		} catch (IOException e) {
			android.util.Log.e("ARMSX2", "cannot copy " + asset, e);
		}
	}
}
