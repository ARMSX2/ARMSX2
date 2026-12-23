// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.view;

import java.util.*;
import java.util.concurrent.ConcurrentHashMap;

/** A controller, keyboard or touch screen the host has announced (HostBridge.onDevice). */
public final class InputDevice {
	public static final int SOURCE_CLASS_MASK = 0xff, SOURCE_CLASS_BUTTON = 1, SOURCE_CLASS_POINTER = 2, SOURCE_CLASS_TRACKBALL = 4, SOURCE_CLASS_POSITION = 8, SOURCE_CLASS_JOYSTICK = 16;
	public static final int SOURCE_UNKNOWN = 0, SOURCE_KEYBOARD = 0x101, SOURCE_DPAD = 0x201, SOURCE_GAMEPAD = 0x401, SOURCE_TOUCHSCREEN = 0x1002, SOURCE_MOUSE = 0x2002,
		SOURCE_STYLUS = 0x4002, SOURCE_TOUCHPAD = 0x100008, SOURCE_JOYSTICK = 0x1000010, SOURCE_MOUSE_RELATIVE = 0x20004, SOURCE_TRACKBALL = 0x10004, SOURCE_ANY = 0xffffff00;
	public static final int KEYBOARD_TYPE_NONE = 0, KEYBOARD_TYPE_NON_ALPHABETIC = 1, KEYBOARD_TYPE_ALPHABETIC = 2;

	private static final Map<Integer, InputDevice> ALL = new ConcurrentHashMap<>();
	private final int id, sources, vendor, product;
	private final String name;

	private InputDevice(int id, String name, int vendor, int product, int sources) { this.id = id; this.name = name; this.vendor = vendor; this.product = product; this.sources = sources; }

	/** A controller came. Devices are game pads: the host sends keyboard and touch without announcing them. */
	public static void connect(int id, String name, int vendor, int product) { ALL.put(id, new InputDevice(id, name, vendor, product, SOURCE_GAMEPAD | SOURCE_JOYSTICK | SOURCE_DPAD)); }
	public static void disconnect(int id) { ALL.remove(id); }

	public static InputDevice getDevice(int id) { return ALL.get(id); }
	public static int[] getDeviceIds() { return ALL.keySet().stream().mapToInt(i -> i).sorted().toArray(); }

	public int getId() { return id; }
	public String getName() { return name; }
	public String getDescriptor() { return String.format("%04x:%04x:%s", vendor, product, name); }
	public int getVendorId() { return vendor; }
	public int getProductId() { return product; }
	public int getControllerNumber() { return id; }
	public int getSources() { return sources; }
	public boolean supportsSource(int s) { return (sources & s) == s; }
	public int getKeyboardType() { return KEYBOARD_TYPE_NON_ALPHABETIC; }
	public boolean isVirtual() { return false; }
	public boolean isExternal() { return true; }
	public boolean isEnabled() { return true; }
	/** The core drives the motors itself on Linux. */
	public android.os.Vibrator getVibrator() { return null; }
	public android.os.VibratorManager getVibratorManager() { return null; }
	public android.hardware.SensorManager getSensorManager() { return null; }
	public android.hardware.lights.LightsManager getLightsManager() { return null; }
	public android.hardware.BatteryState getBatteryState() { return null; }
	public boolean[] hasKeys(int... keys) { boolean[] r = new boolean[keys.length]; Arrays.fill(r, true); return r; }

	private static final int[] AXES = {MotionEvent.AXIS_X, MotionEvent.AXIS_Y, MotionEvent.AXIS_Z, MotionEvent.AXIS_RZ, MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_HAT_X, MotionEvent.AXIS_HAT_Y};
	public List<MotionRange> getMotionRanges() { return Arrays.stream(AXES).mapToObj(MotionRange::new).toList(); }
	public MotionRange getMotionRange(int axis) { return Arrays.stream(AXES).anyMatch(a -> a == axis) ? new MotionRange(axis) : null; }
	public MotionRange getMotionRange(int axis, int source) { return source == SOURCE_JOYSTICK ? getMotionRange(axis) : null; }

	public static final class MotionRange {
		private final int axis;
		private MotionRange(int a) { axis = a; }
		public int getAxis() { return axis; }
		public int getSource() { return SOURCE_JOYSTICK; }
		public boolean isFromSource(int s) { return (SOURCE_JOYSTICK & s) == s; }
		public float getMin() { return axis == MotionEvent.AXIS_LTRIGGER || axis == MotionEvent.AXIS_RTRIGGER ? 0f : -1f; }
		public float getMax() { return 1f; }
		public float getRange() { return getMax() - getMin(); }
		public float getFlat() { return 0f; }
		public float getFuzz() { return 0f; }
		public float getResolution() { return 0f; }
	}
}
