// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.os;

import java.io.File;

public class Environment {
	public static final String MEDIA_MOUNTED = "mounted";
	public static String DIRECTORY_DOWNLOADS = "Downloads", DIRECTORY_DOCUMENTS = "Documents", DIRECTORY_PICTURES = "Pictures", DIRECTORY_MUSIC = "Music";
	private static File home() { return new File(System.getProperty("user.home", "/")); }
	public static File getExternalStorageDirectory() { return home(); }
	public static File getExternalStoragePublicDirectory(String type) { return new File(home(), type); }
	public static File getLegacyExternalStorageDirectory() { return home(); }
	public static boolean isExternalStorageEmulated() { return true; }
	public static File getDataDirectory() { return home(); }
	public static File getRootDirectory() { return new File("/"); }
	public static String getExternalStorageState() { return MEDIA_MOUNTED; }
	public static String getExternalStorageState(File f) { return MEDIA_MOUNTED; }
	public static boolean isExternalStorageManager() { return true; }
	public static boolean isExternalStorageRemovable(File f) { return false; }
}
