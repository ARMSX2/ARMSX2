// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.content.pm;

import android.content.Intent;
import java.util.List;

/** Knows one package: this one. */
public class PackageManager {
	public static final int PERMISSION_GRANTED = 0, PERMISSION_DENIED = -1, GET_PERMISSIONS = 0x1000, GET_META_DATA = 0x80, MATCH_DEFAULT_ONLY = 0x10000;
	public static final String FEATURE_VULKAN_HARDWARE_VERSION = "android.hardware.vulkan.version", FEATURE_VULKAN_HARDWARE_LEVEL = "android.hardware.vulkan.level",
		FEATURE_CAMERA_ANY = "android.hardware.camera.any", FEATURE_LEANBACK = "android.software.leanback", FEATURE_TELEVISION = "android.hardware.type.television",
		FEATURE_TOUCHSCREEN = "android.hardware.touchscreen", FEATURE_PC = "android.hardware.type.pc";
	public static class NameNotFoundException extends Exception { public NameNotFoundException(String s) { super(s); } }

	private static void check(String name) throws NameNotFoundException { if (!name.startsWith("com.armsx2")) throw new NameNotFoundException(name); }
	public PackageInfo getPackageInfo(String name, int flags) throws NameNotFoundException {
		check(name);
		PackageInfo i = new PackageInfo();
		i.packageName = name;
		i.versionName = com.armsx2.BuildConfig.VERSION_NAME;
		i.applicationInfo = getApplicationInfo(name, flags);
		return i;
	}
	public ApplicationInfo getApplicationInfo(String name, int flags) throws NameNotFoundException { check(name); ApplicationInfo a = new ApplicationInfo(); a.packageName = name; return a; }
	public CharSequence getApplicationLabel(ApplicationInfo a) { return "ARMSX2"; }
	public Intent getLaunchIntentForPackage(String name) { return null; }
	public boolean hasSystemFeature(String f) { return f.equals(FEATURE_VULKAN_HARDWARE_VERSION); }
	public boolean hasSystemFeature(String f, int version) { return hasSystemFeature(f); }
	public ResolveInfo resolveActivity(Intent i, int flags) { return null; }
	public List<ResolveInfo> queryIntentActivities(Intent i, int flags) { return List.of(); }
	public boolean canRequestPackageInstalls() { return false; }
}
