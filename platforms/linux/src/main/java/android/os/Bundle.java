// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.os;

import java.util.*;

public final class Bundle implements Parcelable, Cloneable {
	public static final Bundle EMPTY = new Bundle();
	private final Map<String, Object> m = new HashMap<>();

	public Bundle() { }
	public Bundle(Bundle b) { m.putAll(b.m); }

	public Set<String> keySet() { return m.keySet(); }
	public boolean containsKey(String k) { return m.containsKey(k); }
	public boolean isEmpty() { return m.isEmpty(); }
	public int size() { return m.size(); }
	public void remove(String k) { m.remove(k); }
	public void putAll(Bundle b) { m.putAll(b.m); }
	public Object get(String k) { return m.get(k); }
	public void put(String k, Object v) { m.put(k, v); }

	@SuppressWarnings("unchecked") private <T> T get(String k, T d) { Object v = m.get(k); return v == null || d != null && v.getClass() != d.getClass() ? d : (T) v; }
	public String getString(String k) { return m.get(k) instanceof String s ? s : null; }
	public String getString(String k, String d) { String s = getString(k); return s == null ? d : s; }
	public boolean getBoolean(String k) { return get(k, false); }
	public boolean getBoolean(String k, boolean d) { return get(k, d); }
	public int getInt(String k) { return get(k, 0); }
	public int getInt(String k, int d) { return get(k, d); }
	public long getLong(String k) { return get(k, 0L); }
	public long getLong(String k, long d) { return get(k, d); }
	public float getFloat(String k) { return get(k, 0f); }
	public float getFloat(String k, float d) { return get(k, d); }
	public byte[] getByteArray(String k) { return (byte[]) m.get(k); }
	public String[] getStringArray(String k) { return (String[]) m.get(k); }
	@SuppressWarnings("unchecked") public ArrayList<String> getStringArrayList(String k) { return (ArrayList<String>) m.get(k); }
	public Bundle getBundle(String k) { return (Bundle) m.get(k); }
	@SuppressWarnings("unchecked") public <T extends Parcelable> T getParcelable(String k) { return (T) m.get(k); }
	public void putString(String k, String v) { m.put(k, v); }
	public void putBoolean(String k, boolean v) { m.put(k, v); }
	public void putInt(String k, int v) { m.put(k, v); }
	public void putLong(String k, long v) { m.put(k, v); }
	public void putFloat(String k, float v) { m.put(k, v); }
	public void putByteArray(String k, byte[] v) { m.put(k, v); }
	public void putStringArray(String k, String[] v) { m.put(k, v); }
	public void putStringArrayList(String k, ArrayList<String> v) { m.put(k, v); }
	public void putBundle(String k, Bundle v) { m.put(k, v); }
	public void putParcelable(String k, Parcelable v) { m.put(k, v); }
	@Override public Object clone() { return new Bundle(this); }
	@Override public int describeContents() { return 0; }
	@Override public void writeToParcel(Parcel p, int flags) { }
	@Override public String toString() { return "Bundle" + m; }
}
