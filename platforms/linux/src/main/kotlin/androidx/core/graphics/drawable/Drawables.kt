// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package androidx.core.graphics.drawable

import android.content.Context
import android.graphics.Bitmap
import android.graphics.drawable.BitmapDrawable
import android.graphics.drawable.Drawable

class IconCompat private constructor() {
    companion object {
        @JvmStatic fun createWithBitmap(b: Bitmap) = IconCompat()
        @JvmStatic fun createWithAdaptiveBitmap(b: Bitmap) = IconCompat()
        @JvmStatic fun createWithResource(c: Context, id: Int) = IconCompat()
    }
}

fun Drawable.toBitmap(width: Int = intrinsicWidth, height: Int = intrinsicHeight, config: Bitmap.Config? = null): Bitmap =
    Bitmap.createScaledBitmap((this as BitmapDrawable).bitmap, width, height, true)
