// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.graphics.drawable;

import android.graphics.Bitmap;

public class BitmapDrawable extends Drawable {
	private final Bitmap bitmap;
	public BitmapDrawable(android.content.res.Resources r, Bitmap b) { bitmap = b; }
	public final Bitmap getBitmap() { return bitmap; }
	@Override public int getIntrinsicWidth() { return bitmap.getWidth(); }
	@Override public int getIntrinsicHeight() { return bitmap.getHeight(); }
}
