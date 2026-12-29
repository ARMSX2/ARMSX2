// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.view;

/** One movement of a controller's sticks, or of a pointer. Holds a single sample: the host sends each change as it comes. */
public final class MotionEvent extends InputEvent {
	public static final int ACTION_MASK = 0xff, ACTION_DOWN = 0, ACTION_UP = 1, ACTION_MOVE = 2, ACTION_CANCEL = 3, ACTION_OUTSIDE = 4, ACTION_POINTER_DOWN = 5, ACTION_POINTER_UP = 6,
		ACTION_HOVER_MOVE = 7, ACTION_SCROLL = 8, ACTION_HOVER_ENTER = 9, ACTION_HOVER_EXIT = 10, ACTION_BUTTON_PRESS = 11, ACTION_BUTTON_RELEASE = 12,
		ACTION_POINTER_INDEX_MASK = 0xff00, ACTION_POINTER_INDEX_SHIFT = 8, INVALID_POINTER_ID = -1;
	public static final int AXIS_X = 0, AXIS_Y = 1, AXIS_PRESSURE = 2, AXIS_SIZE = 3, AXIS_VSCROLL = 9, AXIS_HSCROLL = 10, AXIS_Z = 11, AXIS_RX = 12, AXIS_RY = 13, AXIS_RZ = 14,
		AXIS_HAT_X = 15, AXIS_HAT_Y = 16, AXIS_LTRIGGER = 17, AXIS_RTRIGGER = 18, AXIS_THROTTLE = 19, AXIS_RUDDER = 20, AXIS_WHEEL = 21, AXIS_GAS = 22, AXIS_BRAKE = 23,
		AXIS_DISTANCE = 24, AXIS_TILT = 25, AXIS_SCROLL = 26, AXIS_RELATIVE_X = 27, AXIS_RELATIVE_Y = 28, AXIS_GENERIC_1 = 32, AXIS_GENERIC_2 = 33, AXIS_GENERIC_3 = 34,
		AXIS_GENERIC_4 = 35, AXIS_GENERIC_5 = 36, AXIS_GENERIC_6 = 37, AXIS_GENERIC_7 = 38, AXIS_GENERIC_8 = 39, AXIS_GENERIC_9 = 40, AXIS_GENERIC_10 = 41, AXIS_GENERIC_11 = 42,
		AXIS_GENERIC_12 = 43, AXIS_GENERIC_13 = 44, AXIS_GENERIC_14 = 45, AXIS_GENERIC_15 = 46, AXIS_GENERIC_16 = 47;
	public static final int BUTTON_PRIMARY = 1, BUTTON_SECONDARY = 2, BUTTON_TERTIARY = 4, TOOL_TYPE_UNKNOWN = 0, TOOL_TYPE_FINGER = 1, TOOL_TYPE_STYLUS = 2, TOOL_TYPE_MOUSE = 3;

	private final float[] axes = new float[64];
	private final int device, source, action;
	private final long time;

	private MotionEvent(int device, int source, int action, long time) { this.device = device; this.source = source; this.action = action; this.time = time; }

	/** A joystick sample: [values] pairs an axis with where it stands. */
	public static MotionEvent joystick(int device, long time, float... values) {
		MotionEvent e = new MotionEvent(device, InputDevice.SOURCE_JOYSTICK, ACTION_MOVE, time);
		for (int i = 0; i < values.length; i += 2) e.axes[(int) values[i]] = values[i + 1];
		return e;
	}
	public static MotionEvent obtain(MotionEvent o) { MotionEvent e = new MotionEvent(o.device, o.source, o.action, o.time); System.arraycopy(o.axes, 0, e.axes, 0, 64); return e; }
	public static MotionEvent obtainNoHistory(MotionEvent o) { return obtain(o); }
	public static MotionEvent obtain(long down, long time, int action, float x, float y, int meta) {
		MotionEvent e = new MotionEvent(0, InputDevice.SOURCE_TOUCHSCREEN, action, time);
		e.axes[AXIS_X] = x;
		e.axes[AXIS_Y] = y;
		return e;
	}
	public static MotionEvent obtain(long down, long time, int action, int count, PointerProperties[] p, PointerCoords[] c, int meta, int buttons, float xp, float yp, int device, int edge, int source, int flags) {
		MotionEvent e = new MotionEvent(device, source, action, time);
		if (c.length > 0) System.arraycopy(c[0].axes, 0, e.axes, 0, 64);
		return e;
	}

	public static MotionEvent obtain(long down, long time, int action, int count, PointerProperties[] p, PointerCoords[] c, int meta, int buttons, float xp, float yp, int device, int edge, int source, int display, int flags, int classification) {
		return obtain(down, time, action, count, p, c, meta, buttons, xp, yp, device, edge, source, flags);
	}

	@Override public int getDeviceId() { return device; }
	@Override public int getSource() { return source; }
	@Override public void setSource(int s) { }
	@Override public long getEventTime() { return time; }
	@Override public long getEventTimeNanos() { return time * 1_000_000; }
	public long getDownTime() { return time; }
	public int getAction() { return action; }
	public int getActionMasked() { return action & ACTION_MASK; }
	public int getActionIndex() { return action >> ACTION_POINTER_INDEX_SHIFT; }
	public int getActionButton() { return 0; }
	public int getButtonState() { return 0; }
	public int getMetaState() { return 0; }
	public int getFlags() { return 0; }
	public int getEdgeFlags() { return 0; }
	public int getPointerCount() { return 1; }
	public int getPointerId(int i) { return i; }
	public int findPointerIndex(int id) { return id; }
	public int getToolType(int i) { return TOOL_TYPE_UNKNOWN; }
	public int getHistorySize() { return 0; }
	public long getHistoricalEventTime(int i) { return time; }
	public float getHistoricalAxisValue(int axis, int i) { return axes[axis]; }
	public float getHistoricalX(int i) { return axes[AXIS_X]; }
	public float getHistoricalY(int i) { return axes[AXIS_Y]; }
	public void getHistoricalPointerCoords(int p, int i, PointerCoords out) { getPointerCoords(p, out); }
	public void getPointerCoords(int p, PointerCoords out) { System.arraycopy(axes, 0, out.axes, 0, 64); }
	public void getPointerProperties(int p, PointerProperties out) { out.id = p; }
	public float getAxisValue(int axis) { return axes[axis]; }
	public float getAxisValue(int axis, int p) { return axes[axis]; }
	public float getX() { return axes[AXIS_X]; }
	public float getY() { return axes[AXIS_Y]; }
	public float getX(int p) { return axes[AXIS_X]; }
	public float getY(int p) { return axes[AXIS_Y]; }
	public int getClassification() { return 0; }
	public float getRawX(int p) { return getX(p); }
	public float getRawY(int p) { return getY(p); }
	public float getRawX() { return axes[AXIS_X]; }
	public float getRawY() { return axes[AXIS_Y]; }
	public float getPressure() { return 1f; }
	public float getXPrecision() { return 1f; }
	public float getYPrecision() { return 1f; }
	public void addBatch(long time, PointerCoords[] c, int meta) { }
	public void offsetLocation(float x, float y) { axes[AXIS_X] += x; axes[AXIS_Y] += y; }
	public void setLocation(float x, float y) { axes[AXIS_X] = x; axes[AXIS_Y] = y; }
	public void transform(android.graphics.Matrix m) { }
	public void recycle() { }
	public static String axisToString(int axis) {
		for (var f : MotionEvent.class.getFields()) try { if (f.getName().startsWith("AXIS_") && f.getInt(null) == axis) return f.getName(); } catch (IllegalAccessException e) { }
		return Integer.toString(axis);
	}
	@Override public int describeContents() { return 0; }
	@Override public void writeToParcel(android.os.Parcel p, int flags) { }

	public static final class PointerCoords {
		final float[] axes = new float[64];
		public float x, y, pressure, size;
		public PointerCoords() { }
		public PointerCoords(PointerCoords o) { System.arraycopy(o.axes, 0, axes, 0, 64); x = o.x; y = o.y; }
		public float getAxisValue(int axis) { return axes[axis]; }
		public void setAxisValue(int axis, float v) { axes[axis] = v; if (axis == AXIS_X) x = v; if (axis == AXIS_Y) y = v; }
	}
	public static final class PointerProperties {
		public int id, toolType;
		public PointerProperties() { }
		public PointerProperties(PointerProperties o) { id = o.id; toolType = o.toolType; }
	}
}
