// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.content.res;

import android.util.DisplayMetrics;
import java.io.*;
import java.lang.reflect.Field;
import java.util.*;

/** The app's res folder, read by resource name. Only the default variant of each resource is used. */
public class Resources {
	public static class NotFoundException extends RuntimeException { public NotFoundException(String s) { super(s); } }

	private static Resources system;
	private final File root;
	private final AssetManager assets;
	private final Configuration config = new Configuration();
	private final DisplayMetrics metrics = new DisplayMetrics();
	private final Map<Integer, String> names = new HashMap<>();

	public Resources(File res, File assetDir, Class<?> r) {
		root = res;
		assets = new AssetManager(assetDir);
		system = this;
		for (Class<?> kind : r.getClasses()) for (Field f : kind.getFields()) {
			try { names.put(f.getInt(null), kind.getSimpleName() + "/" + f.getName()); } catch (IllegalAccessException e) { }
		}
	}

	public static Resources getSystem() { return system; }
	public Configuration getConfiguration() { return config; }
	public DisplayMetrics getDisplayMetrics() { return metrics; }
	public final AssetManager getAssets() { return assets; }

	/** The file behind a resource id, or null. */
	public File file(int id) {
		String name = names.get(id);
		if (name == null) return null;
		String kind = name.substring(0, name.indexOf('/')), leaf = name.substring(kind.length() + 1) + ".";
		for (String dir : new String[] {kind + "-nodpi", kind, kind + "-anydpi", kind + "-anydpi-v26"}) {
			File[] f = new File(root, dir).listFiles((d, n) -> n.startsWith(leaf));
			if (f != null && f.length > 0) return f[0];
		}
		return null;
	}

	public InputStream openRawResource(int id) {
		try { return new FileInputStream(file(id)); } catch (Exception e) { throw new NotFoundException(String.valueOf(names.get(id))); }
	}
	public String getResourceEntryName(int id) { String n = names.get(id); return n == null ? "" : n.substring(n.indexOf('/') + 1); }
	public String getResourceName(int id) { return "com.armsx2:" + names.get(id); }
	public int getIdentifier(String name, String type, String pkg) {
		for (var e : names.entrySet()) if (e.getValue().equals(type + "/" + name)) return e.getKey();
		return 0;
	}
	public String getString(int id) { return getResourceEntryName(id); }
	public String getString(int id, Object... args) { return getString(id); }
	public CharSequence getText(int id) { return getString(id); }
	public final class Theme {
		public TypedArray obtainStyledAttributes(int[] a) { return null; }
		public TypedArray obtainStyledAttributes(int id, int[] a) { return null; }
		public TypedArray obtainStyledAttributes(android.util.AttributeSet s, int[] a, int d, int r) { return null; }
	}
	public int getColor(int id, Theme theme) { return 0; }
	public ColorStateList getColorStateList(int id, Theme theme) { return null; }
	public android.graphics.drawable.Drawable getDrawable(int id, Theme theme) { return null; }
	public int getDimensionPixelSize(int id) { return 0; }
	public boolean getBoolean(int id) { return false; }
}
