// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.mutableStateOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp

/** Android's short messages: at the bottom of the UI while it is on screen, else on the core's own display. */
object Toasts {
    internal val text = mutableStateOf<String?>(null)
    private val main = android.os.Handler(android.os.Looper.getMainLooper())
    private val clear = Runnable { text.value = null }

    fun show(message: CharSequence?, ms: Long) = activityThread {
        main.removeCallbacks(clear)
        if (message != null && !LinuxUi.wanted()) {
            text.value = null
            HostBridge.osdMessage(message.toString(), ms / 1000f)
        } else {
            text.value = message?.toString()
            if (message != null) main.postDelayed(clear, ms)
        }
    }

    private fun activityThread(f: () -> Unit) { if (main.looper.isCurrentThread) f() else main.post(f) }

    @Composable
    fun BoxScope.Message() {
        val t = text.value ?: return
        Box(
            Modifier.align(Alignment.BottomCenter).padding(bottom = 40.dp).widthIn(max = 560.dp)
                .background(MaterialTheme.colorScheme.inverseSurface, RoundedCornerShape(24.dp)).padding(horizontal = 20.dp, vertical = 12.dp),
        ) { Text(t, color = MaterialTheme.colorScheme.inverseOnSurface) }
    }
}
