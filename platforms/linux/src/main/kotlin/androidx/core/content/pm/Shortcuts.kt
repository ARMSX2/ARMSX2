// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package androidx.core.content.pm

import android.content.Context
import android.content.Intent
import androidx.core.graphics.drawable.IconCompat

class ShortcutInfoCompat private constructor(val id: String) {
    class Builder(c: Context, private val id: String) {
        fun setShortLabel(s: CharSequence) = this
        fun setLongLabel(s: CharSequence) = this
        fun setIcon(i: IconCompat) = this
        fun setIntent(i: Intent) = this
        fun build() = ShortcutInfoCompat(id)
    }
}

/** There is no home screen to put shortcuts on. */
object ShortcutManagerCompat {
    @JvmStatic fun isRequestPinShortcutSupported(c: Context) = false
    @JvmStatic fun requestPinShortcut(c: Context, s: ShortcutInfoCompat, cb: android.content.IntentSender?) = false
    @JvmStatic fun createShortcutResultIntent(c: Context, s: ShortcutInfoCompat): Intent = Intent()
}
