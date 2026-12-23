// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.textures

import android.graphics.Bitmap
import android.graphics.drawable.BitmapDrawable
import coil3.toBitmap

/** Coil 2 gave a loaded picture as Android's drawable. */
internal val coil3.request.SuccessResult.drawable get() = BitmapDrawable(null, Bitmap(image.toBitmap()))
