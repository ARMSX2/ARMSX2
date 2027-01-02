// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.unit.dp
import com.armsx2.ui.common.PadModal
import com.armsx2.ui.saves.formatSlotStamp
import com.armsx2.ui.saves.readStateThumbnail
import com.armsx2.ui.settings.controllerFocusable
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

/** Back cancels a library selection or returns to the external launcher. */
@Composable
internal fun ResumePrompt(file: File, failed: Boolean = false, libraryAnswer: ((Boolean?) -> Unit)? = null) {
    val preview by produceState<android.graphics.Bitmap?>(null, file) {
        value = withContext(Dispatchers.IO) { readStateThumbnail(file) }
    }
    val stamp = remember(file) { formatSlotStamp(file.lastModified()) }
    var answered by remember(file, failed) { mutableStateOf(false) }
    fun answer(action: String) {
        if (answered) return
        if (action == "delete" && !file.delete()) {
            Toasts.show("Could not delete the resume state.", 4000)
            return
        }
        answered = true
        if (libraryAnswer != null) libraryAnswer(if (action == "cancel") null else action == "load")
        else if (action == "cancel") HostBridge.exitApp()
        else {
            LinuxUi.hideUntilGame = true
            HostBridge.answerResume(action == "load")
        }
    }
    if (answered) return
    PadModal("resume", onDismiss = { answer("cancel") }, initialFocusId = if (failed) "resume.boot" else "resume.load") {
        Surface(Modifier.padding(20.dp).widthIn(max = 640.dp), shape = RoundedCornerShape(20.dp)) {
            Row(Modifier.padding(20.dp), horizontalArrangement = Arrangement.spacedBy(20.dp),
                verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Text(if (failed) "Could not resume" else "Resume game?", style = MaterialTheme.typography.headlineSmall)
                    if (failed) Text("The game could not start from this save. The file is unchanged.")
                    Text(file.name.removeSuffix(".resume.p2s"), style = MaterialTheme.typography.labelLarge)
                    stamp?.let { Text(it, style = MaterialTheme.typography.bodyMedium) }
                    preview?.let { Image(it.asImageBitmap(), "Resume state", Modifier.fillMaxWidth()) }
                }
                Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    for ((id, label) in listOf("load" to "Load state", "boot" to "Start normally",
                            "delete" to "Delete state and start", "cancel" to "Cancel")) {
                        if (failed && (id == "load" || id == "delete")) continue
                        val press = { answer(id) }
                        Surface(onClick = press, modifier = Modifier.fillMaxWidth().controllerFocusable("resume.$id", onConfirm = press),
                            shape = RoundedCornerShape(14.dp), color = when (id) {
                                "load" -> MaterialTheme.colorScheme.primary
                                "delete" -> MaterialTheme.colorScheme.errorContainer
                                else -> MaterialTheme.colorScheme.secondaryContainer
                            }) {
                            Text(label, Modifier.padding(14.dp), style = MaterialTheme.typography.labelLarge)
                        }
                    }
                }
            }
        }
    }
}
