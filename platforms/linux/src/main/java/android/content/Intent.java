// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.content;

import android.net.Uri;
import android.os.Bundle;
import android.os.Parcelable;
import java.util.*;

public class Intent implements Cloneable {
	public static final String ACTION_MAIN = "android.intent.action.MAIN", ACTION_VIEW = "android.intent.action.VIEW", ACTION_SEND = "android.intent.action.SEND",
		ACTION_SEND_MULTIPLE = "android.intent.action.SEND_MULTIPLE", ACTION_CHOOSER = "android.intent.action.CHOOSER", ACTION_GET_CONTENT = "android.intent.action.GET_CONTENT",
		ACTION_OPEN_DOCUMENT = "android.intent.action.OPEN_DOCUMENT", ACTION_OPEN_DOCUMENT_TREE = "android.intent.action.OPEN_DOCUMENT_TREE",
		ACTION_CREATE_DOCUMENT = "android.intent.action.CREATE_DOCUMENT", ACTION_BATTERY_CHANGED = "android.intent.action.BATTERY_CHANGED",
		ACTION_CREATE_SHORTCUT = "android.intent.action.CREATE_SHORTCUT", ACTION_INSTALL_PACKAGE = "android.intent.action.INSTALL_PACKAGE",
		ACTION_POWER_CONNECTED = "android.intent.action.ACTION_POWER_CONNECTED", ACTION_POWER_DISCONNECTED = "android.intent.action.ACTION_POWER_DISCONNECTED",
		ACTION_SCREEN_ON = "android.intent.action.SCREEN_ON", ACTION_SCREEN_OFF = "android.intent.action.SCREEN_OFF",
		CATEGORY_OPENABLE = "android.intent.category.OPENABLE", CATEGORY_LAUNCHER = "android.intent.category.LAUNCHER", CATEGORY_HOME = "android.intent.category.HOME",
		CATEGORY_BROWSABLE = "android.intent.category.BROWSABLE", CATEGORY_DEFAULT = "android.intent.category.DEFAULT",
		EXTRA_TEXT = "android.intent.extra.TEXT", EXTRA_SUBJECT = "android.intent.extra.SUBJECT", EXTRA_STREAM = "android.intent.extra.STREAM", EXTRA_TITLE = "android.intent.extra.TITLE",
		EXTRA_MIME_TYPES = "android.intent.extra.MIME_TYPES", EXTRA_ALLOW_MULTIPLE = "android.intent.extra.ALLOW_MULTIPLE", EXTRA_LOCAL_ONLY = "android.intent.extra.LOCAL_ONLY",
		EXTRA_INTENT = "android.intent.extra.INTENT";
	public static final int FLAG_GRANT_READ_URI_PERMISSION = 1, FLAG_GRANT_WRITE_URI_PERMISSION = 2, FLAG_GRANT_PERSISTABLE_URI_PERMISSION = 64, FLAG_GRANT_PREFIX_URI_PERMISSION = 128,
		FLAG_ACTIVITY_NEW_TASK = 0x10000000, FLAG_ACTIVITY_CLEAR_TASK = 0x8000, FLAG_ACTIVITY_CLEAR_TOP = 0x04000000, FLAG_ACTIVITY_SINGLE_TOP = 0x20000000,
		FLAG_ACTIVITY_NO_ANIMATION = 0x10000, FLAG_ACTIVITY_REORDER_TO_FRONT = 0x20000, FLAG_ACTIVITY_MULTIPLE_TASK = 0x08000000, FLAG_ACTIVITY_NO_HISTORY = 0x40000000,
		FLAG_ACTIVITY_EXCLUDE_FROM_RECENTS = 0x00800000, FLAG_RECEIVER_FOREGROUND = 0x10000000;

	private String action, type, pkg;
	private Uri data;
	private int flags;
	private final Set<String> categories = new LinkedHashSet<>();
	private final Bundle extras = new Bundle();
	private ClipData clip;

	public Intent() { }
	public Intent(String a) { action = a; }
	public Intent(String a, Uri d) { action = a; data = d; }
	public Intent(Context c, Class<?> target) { }
	public Intent(Intent i) { action = i.action; type = i.type; data = i.data; flags = i.flags; categories.addAll(i.categories); extras.putAll(i.extras); clip = i.clip; }

	public static Intent createChooser(Intent i, CharSequence title) { return i; }
	public String getAction() { return action; }
	public Intent setAction(String a) { action = a; return this; }
	public Uri getData() { return data; }
	public String getDataString() { return data == null ? null : data.toString(); }
	public Intent setData(Uri d) { data = d; type = null; return this; }
	public String getType() { return type; }
	public Intent setType(String t) { type = t; data = null; return this; }
	public Intent setDataAndType(Uri d, String t) { data = d; type = t; return this; }
	public String getPackage() { return pkg; }
	public Intent setPackage(String p) { pkg = p; return this; }
	public String getScheme() { return data == null ? null : data.getScheme(); }
	public Intent setComponent(ComponentName c) { return this; }
	public Intent setClassName(String p, String c) { return this; }
	public ComponentName getComponent() { return null; }
	public int getFlags() { return flags; }
	public Intent setFlags(int f) { flags = f; return this; }
	public Intent addFlags(int f) { flags |= f; return this; }
	public Set<String> getCategories() { return categories.isEmpty() ? null : categories; }
	public boolean hasCategory(String c) { return categories.contains(c); }
	public Intent addCategory(String c) { categories.add(c); return this; }
	public ClipData getClipData() { return clip; }
	public void setClipData(ClipData c) { clip = c; }
	public Bundle getExtras() { return extras.isEmpty() ? null : extras; }
	public Intent putExtras(Bundle b) { extras.putAll(b); return this; }
	public boolean hasExtra(String k) { return extras.containsKey(k); }
	public void removeExtra(String k) { extras.remove(k); }
	public String getStringExtra(String k) { return extras.getString(k); }
	public String[] getStringArrayExtra(String k) { return extras.getStringArray(k); }
	public boolean getBooleanExtra(String k, boolean d) { return extras.getBoolean(k, d); }
	public int getIntExtra(String k, int d) { return extras.getInt(k, d); }
	public long getLongExtra(String k, long d) { return extras.getLong(k, d); }
	public float getFloatExtra(String k, float d) { return extras.getFloat(k, d); }
	public Bundle getBundleExtra(String k) { return extras.getBundle(k); }
	public <T extends Parcelable> T getParcelableExtra(String k) { return extras.getParcelable(k); }
	@SuppressWarnings("unchecked") public <T> T getParcelableExtra(String k, Class<T> c) { return (T) extras.get(k); }
	@SuppressWarnings("unchecked") public <T extends Parcelable> ArrayList<T> getParcelableArrayListExtra(String k) { return (ArrayList<T>) extras.get(k); }
	private Intent put(String k, Object v) { extras.put(k, v); return this; }
	public Intent putExtra(String k, String v) { return put(k, v); }
	public Intent putExtra(String k, CharSequence v) { return put(k, v); }
	public Intent putExtra(String k, String[] v) { return put(k, v); }
	public Intent putExtra(String k, boolean v) { return put(k, v); }
	public Intent putExtra(String k, int v) { return put(k, v); }
	public Intent putExtra(String k, long v) { return put(k, v); }
	public Intent putExtra(String k, float v) { return put(k, v); }
	public Intent putExtra(String k, Bundle v) { return put(k, v); }
	public Intent putExtra(String k, Parcelable v) { return put(k, v); }
	public Intent putParcelableArrayListExtra(String k, ArrayList<? extends Parcelable> v) { return put(k, v); }
	// Named by the classes copied from Android, in code for passing objects between programs, which never happens here.
	public static final Parcelable.Creator<Intent> CREATOR = null;
	public static boolean isAccessUriMode(int f) { return (f & (FLAG_GRANT_READ_URI_PERMISSION | FLAG_GRANT_WRITE_URI_PERMISSION)) != 0; }
	public static void maybeMarkAsMissingCreatorToken(Object o) { }
	public Intent cloneForCreatorToken() { return new Intent(this); }
	public void dumpDebug(android.util.proto.ProtoOutputStream o, long id, boolean a, boolean b, boolean c, boolean d) { }
	public void fixUris(int user) { }
	public void prepareToEnterProcess(boolean from, AttributionSource s) { }
	public void prepareToLeaveProcess(boolean from, boolean b) { }
	public void toShortString(StringBuilder s, boolean a, boolean b, boolean c, boolean d) { s.append(this); }
	public String toUri(int f) { return String.valueOf(data); }
	@Override public Object clone() { return new Intent(this); }
	@Override public String toString() { return "Intent { " + action + " " + data + " " + extras + " }"; }
}
