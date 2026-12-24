// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package android.os

import java.util.Queue

/**
 * In place of Android's in the JVM tests, where that one does nothing. This one does nothing either, unless a test sets
 * [posted]: then what is posted goes there, and the test runs it.
 */
@Suppress("UNUSED_PARAMETER")
open class Handler(looper: Looper?) {
    fun post(work: Runnable): Boolean = postDelayed(work, 0)
    fun postDelayed(work: Runnable, delayMs: Long): Boolean = posted?.add(work) ?: false
    fun removeCallbacks(work: Runnable) {}
    fun removeCallbacksAndMessages(token: Any?) {}

    companion object {
        @Volatile var posted: Queue<Runnable>? = null
    }
}
