package com.armsx2.input

import android.app.Activity
import android.content.Context
import android.content.ContextWrapper
import android.os.Build
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
import android.view.Window
import androidx.annotation.RequiresApi
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.window.DialogWindowProvider

/**
 * [SonyPadLayout]'s correction for the windows MainActivityRuntime never sees. A dialog, a bottom
 * sheet or a dropdown menu is an Android window of its own: while one is up its keys go straight to
 * it, past the activity, where the app's own window is corrected. Uncorrected, a scrambled pad
 * would confirm a dialog with Circle and cancel it with Cross, the other way round from everywhere
 * else.
 */
object SonyPadWindows {
    /** A dialog's window callback with the correction in front of it. */
    private class Corrected(private val base: Window.Callback) : Window.Callback by base {
        override fun dispatchKeyEvent(event: KeyEvent): Boolean {
            val fixed = SonyPadLayout.fixKey(event)
            if (fixed === event) return base.dispatchKeyEvent(event)
            return SonyPadLayout.dispatchFixed(fixed) { base.dispatchKeyEvent(it) }
        }

        override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean {
            val fixed = SonyPadLayout.fixMotion(event)
            if (fixed === event) return base.dispatchGenericMotionEvent(event)
            try {
                return base.dispatchGenericMotionEvent(fixed)
            } finally {
                fixed.recycle()
            }
        }
    }

    /**
     * A popup (a dropdown menu) has no window callback to stand in front of. Its root view hears
     * the keys the menu left unhandled instead, which for these pads are the face and shoulder
     * buttons, and sends them on corrected. The release of a key taken here comes back here too.
     * A class of its own so that Android 8, which lacks the listener type, never loads it.
     */
    @RequiresApi(Build.VERSION_CODES.P)
    private object PopupKeys {
        private val listener = View.OnUnhandledKeyEventListener { root, event ->
            val fixed = SonyPadLayout.fixKey(event)
            fixed !== event && SonyPadLayout.dispatchFixed(fixed) { root.dispatchKeyEvent(it) }
        }

        fun listenOn(root: View): () -> Unit {
            root.addOnUnhandledKeyEventListener(listener)
            return { root.removeOnUnhandledKeyEventListener(listener) }
        }
    }

    /** Corrects [window], a dialog's. Call it once the dialog is created; it goes with its window. */
    fun correct(window: Window?) {
        val base = window?.callback ?: return
        if (base !is Corrected) window.callback = Corrected(base)
    }

    /** Corrects the window [view] is in, unless that is the activity's own. Returns how to undo it. */
    fun install(view: View): () -> Unit {
        val window = (view.parent as? DialogWindowProvider)?.window
        if (window != null) {
            correct(window)
            return {}
        }
        // Android 8 has no way in for a popup: there one is left as it is.
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.P) return {}
        val root = view.rootView
        if (root === view.context.activity()?.window?.decorView) return {}
        return PopupKeys.listenOn(root)
    }

    private tailrec fun Context.activity(): Activity? = when (this) {
        is Activity -> this
        is ContextWrapper -> baseContext.activity()
        else -> null
    }
}

/**
 * Corrects a scrambled PlayStation pad ([SonyPadLayout]) in the dialog, bottom sheet or dropdown
 * menu this is composed in, which is a window of its own ([SonyPadWindows]). Call it once anywhere
 * in that content; it draws nothing, and does nothing for any other pad.
 */
@Composable
fun SonyPadKeysHere() {
    val view = LocalView.current
    DisposableEffect(view) {
        val undo = SonyPadWindows.install(view)
        onDispose { undo() }
    }
}
