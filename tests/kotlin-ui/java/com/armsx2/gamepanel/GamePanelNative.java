// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel;

/** Same JNI call as the Android gauges, without loading the rest of the app. */
public final class GamePanelNative {
	public native void read(int[] frame);
	public native int load(int game, int generation, int scene, int wanted, PictureReceiver receiver);
}
