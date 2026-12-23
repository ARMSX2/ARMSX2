// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

@file:JvmName("ContentStandIns")

package androidx.core.content

import android.content.*
import android.net.Uri
import java.io.File

inline fun SharedPreferences.edit(commit: Boolean = false, action: SharedPreferences.Editor.() -> Unit) {
    val e = edit()
    action(e)
    if (commit) e.commit() else e.apply()
}

object ContextCompat {
    const val RECEIVER_EXPORTED = 2
    const val RECEIVER_NOT_EXPORTED = 4
    @JvmStatic fun getDrawable(c: Context, id: Int): android.graphics.drawable.Drawable? = null
    @JvmStatic fun checkSelfPermission(c: Context, p: String): Int = 0
    @JvmStatic fun getColor(c: Context, id: Int): Int = 0
    @JvmStatic fun getMainExecutor(c: Context): java.util.concurrent.Executor {
        val main = android.os.Handler(android.os.Looper.getMainLooper())
        return java.util.concurrent.Executor { main.post(it) }
    }
    @JvmStatic fun registerReceiver(c: Context, r: BroadcastReceiver?, f: IntentFilter, flags: Int): Intent? = null
    @JvmStatic fun startForegroundService(c: Context, i: Intent) {}
}

open class FileProvider {
    companion object { @JvmStatic fun getUriForFile(c: Context, authority: String, f: File): Uri = Uri.fromFile(f) }
}
