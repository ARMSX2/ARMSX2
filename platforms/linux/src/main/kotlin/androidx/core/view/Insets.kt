// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package androidx.core.view

import android.view.View
import android.view.Window

/** There are no system bars, cut-outs or system keyboard, so nothing here takes any room. */
object WindowCompat {
    @JvmStatic fun setDecorFitsSystemWindows(w: Window, fits: Boolean) {}
    @JvmStatic fun getInsetsController(w: Window, v: View) = WindowInsetsControllerCompat(w, v)
}

class WindowInsetsControllerCompat(w: Window, v: View) {
    var isAppearanceLightStatusBars = false
    var isAppearanceLightNavigationBars = false
    var systemBarsBehavior = 0
    fun hide(types: Int) {}
    fun show(types: Int) {}
    companion object {
        const val BEHAVIOR_DEFAULT = 1
        const val BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE = 2
    }
}

class WindowInsetsCompat {
    fun isVisible(types: Int) = false
    fun getInsets(types: Int): android.graphics.Insets = android.graphics.Insets.NONE
    object Type {
        @JvmStatic fun statusBars() = 1
        @JvmStatic fun navigationBars() = 2
        @JvmStatic fun systemBars() = 7
        @JvmStatic fun ime() = 8
        @JvmStatic fun displayCutout() = 128
    }
}

object ViewCompat {
    @JvmStatic fun requestApplyInsets(v: View) {}
    @JvmStatic fun getRootWindowInsets(v: View): WindowInsetsCompat? = null
    @JvmStatic fun setOnApplyWindowInsetsListener(v: View, l: ((View, WindowInsetsCompat) -> WindowInsetsCompat)?) {}
}
