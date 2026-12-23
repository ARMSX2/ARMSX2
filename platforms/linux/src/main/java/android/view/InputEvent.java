// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.view;

import android.os.Parcelable;

public abstract class InputEvent implements Parcelable {
	public abstract int getDeviceId();
	public abstract int getSource();
	public abstract void setSource(int s);
	public abstract long getEventTime();
	public abstract long getEventTimeNanos();
	public final InputDevice getDevice() { return InputDevice.getDevice(getDeviceId()); }
	public boolean isFromSource(int s) { return (getSource() & s) == s; }
	public void recycle() { }
	protected void prepareForReuse() { }
	@Override public int describeContents() { return 0; }
}
