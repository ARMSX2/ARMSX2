// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux;

/** A controller and window events for a program with neither, made with the SDL library it has loaded (testsdl.c). */
final class TestSDL {
	static { System.load(System.getProperty("testsdl")); }

	static native boolean attachPad();
	static native boolean detachPad();
	static native void button(int button, boolean down);
	static native void axis(int axis, int value);
	static native void key(int scancode, boolean down);
	static native void text(String text);
	static native void resize(int w, int h);
	static native void focus(boolean gained);
	static native void mouse(int type, float x, float y, float delta);

	static String command(String[] c) {
		switch (c[1]) {
			case "focus": focus(c[2].equals("1")); break;
			case "attach": return Boolean.toString(attachPad());
			case "detach": return Boolean.toString(detachPad());
			case "button": button(Integer.parseInt(c[2]), c[3].equals("1")); break;
			case "axis": axis(Integer.parseInt(c[2]), Integer.parseInt(c[3])); break;
			case "key": key(Integer.parseInt(c[2]), c[3].equals("1")); break;
			case "text": text(c[2]); break;
			case "mouse": mouse(Integer.decode(c[2]), Float.parseFloat(c[3]), Float.parseFloat(c[4]), Float.parseFloat(c[5])); break;
			case "resize": resize(Integer.parseInt(c[2]), Integer.parseInt(c[3])); break;
			default: return "error unknown sdl command";
		}
		return "ok";
	}
}
