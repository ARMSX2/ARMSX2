// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel;

/** Verify the texture callback without keeping any of the game's pixels. */
public final class PictureReceiver {
	public String received = "none";

	public void accept(String name, int width, int height, int tile, int[] pixels) {
		if (pixels.length != width * height || pixels.length == 0)
			throw new AssertionError("wrong picture size");
		for (int pixel : pixels) {
			if (pixel != pixels[0]) {
				received = name + " " + width + " " + height;
				return;
			}
		}
		throw new AssertionError("empty picture");
	}
}
