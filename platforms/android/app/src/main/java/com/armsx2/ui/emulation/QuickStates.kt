// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.emulation

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.ui.draw.clip
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import com.armsx2.ui.common.PadModal
import androidx.compose.foundation.layout.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.unit.dp
import com.armsx2.i18n.str
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.InGameScreen
import com.armsx2.ui.WindowImpl
import com.armsx2.ui.common.ConfirmOverlay
import com.armsx2.ui.saves.formatSlotStamp
import com.armsx2.ui.saves.AutoOptions
import com.armsx2.ui.settings.controllerFocusable
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kr.co.iefriends.pcsx2.NativeApp
import java.io.File

@Composable
internal fun QuickStates(state: EmulationMenuUiState, viewModel: EmulationMenuViewModel) {
    val slot = MainActivityRuntime.currentSaveSlot.intValue
    val rotate = MainActivityRuntime.rotateQuickStates.value
    val choice = MainActivityRuntime.quickSlotChoice()
    var selecting by remember { mutableStateOf(false) }
    val revision = MainActivityRuntime.quickStateRevision.intValue
    val preview by produceState<QuickPreview?>(null, slot, rotate, revision) {
        value = null
        value = withContext(Dispatchers.IO) {
            val gameSlotPath = NativeApp.getGamePathSlot(slot) ?: return@withContext null
            val file = if (rotate) MainActivityRuntime.latestQuickState()
                else File(gameSlotPath).takeIf { it.isFile }
            val bitmap = file?.let { com.armsx2.ui.saves.readStateThumbnail(it) }
            QuickPreview(slot, rotate, revision, gameSlotPath, file, file?.lastModified() ?: 0L, file?.length() ?: 0L, bitmap)
        }
    }
    var confirm by remember { mutableStateOf<QuickConfirmation?>(null) }
    val currentPreview = preview?.takeIf { it.slot == slot && it.rotate == rotate && it.revision == revision }
    val occupied = currentPreview?.file != null
    val slotLabel = str("savestate.quick.numberedChoice")
    val rotateLabel = str("savestate.quick.rotateChoice")
    fun label(index: Int) = if (index == 10) rotateLabel else slotLabel.format(index + 1)
    fun perform(target: QuickPreview, saving: Boolean) {
        MainActivityRuntime.instance?.quickStateFromMenu(
            target.slot, target.rotate, saving, target.gameSlotPath,
            target.file?.absolutePath, target.stamp, target.size,
            onLoaded = if (saving) null else viewModel::resume,
        )
    }
    Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            Box(
                Modifier.size(96.dp, 60.dp).clip(RoundedCornerShape(8.dp))
                    .background(MaterialTheme.colorScheme.surfaceVariant),
                contentAlignment = Alignment.Center,
            ) {
                val bitmap = currentPreview?.bitmap
                if (bitmap != null) {
                    Image(bitmap.asImageBitmap(), str("savestate.quick.preview"), Modifier.fillMaxSize(),
                        contentScale = ContentScale.Fit)
                } else if (currentPreview != null && !occupied) {
                    Text(str("savestate.slot.empty"), style = MaterialTheme.typography.labelSmall)
                }
            }
            Column(Modifier.weight(1f)) {
                Text(str("savestate.quick.selector"), style = MaterialTheme.typography.labelMedium)
                Text(formatSlotStamp(currentPreview?.stamp ?: 0L) ?: str("savestate.slot.empty"),
                    style = MaterialTheme.typography.bodySmall)
            }
            QuickButton("pause.quick.previous", "‹", true, compact = true, accessibilityLabel = str("savestate.quick.previous")) {
                MainActivityRuntime.cycleQuickSlot(-1)
            }
            QuickButton("pause.quick.selector", label(choice), true, compact = true) { selecting = true }
            QuickButton("pause.quick.next", "›", true, compact = true, accessibilityLabel = str("savestate.quick.next")) {
                MainActivityRuntime.cycleQuickSlot(1)
            }
        }
        Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            QuickButton("pause.quick.save", str("savestate.quick.save"), !state.hardcore && currentPreview != null,
                Modifier.weight(1f), filled = true) {
                currentPreview?.let { target ->
                    if (!target.rotate && target.file != null) confirm = QuickConfirmation(target, true)
                    else perform(target, true)
                }
            }
            QuickButton("pause.quick.load", str("savestate.quick.load"), !state.hardcore && occupied,
                Modifier.weight(1f), filled = true) {
                currentPreview?.let { confirm = QuickConfirmation(it, false) }
            }
        }
        Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            QuickButton("pause.states.save", str("savestate.title.save") + "…", !state.hardcore, Modifier.weight(1f)) {
                WindowImpl.openInGameScreen(InGameScreen.SaveState)
            }
            QuickButton("pause.states.load", str("savestate.title.load") + "…", !state.hardcore, Modifier.weight(1f)) {
                WindowImpl.openInGameScreen(InGameScreen.LoadState)
            }
        }
        if (state.hardcore) Text(str("savestate.error.hardcore"))
        AutoOptions(Modifier.fillMaxWidth(), advanced = false)
    }
    if (selecting) {
        PadModal(
            key = "pause.quick.choose",
            onDismiss = { selecting = false },
            initialFocusId = "pause.quick.choice.$choice",
        ) {
            Surface(shape = RoundedCornerShape(16.dp)) {
                Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    Text(str("savestate.quick.selector"), style = MaterialTheme.typography.titleMedium)
                    (0..10).chunked(4).forEach { row ->
                        Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                            row.forEach { index ->
                                QuickButton("pause.quick.choice.$index", label(index), true, compact = true) {
                                    MainActivityRuntime.selectQuickSlot(index)
                                    selecting = false
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    confirm?.let { request ->
        val saving = request.saving
        val target = request.target
        ConfirmOverlay(
            title = str(if (saving) "savestate.quick.save" else "savestate.quick.load") +
                " · " + label(if (target.rotate) 10 else target.slot),
            message = str(if (saving) "savestate.confirm.overwrite" else "savestate.confirm.load"),
            destructive = true,
            idPrefix = "pause.quick.confirm",
            onDismiss = { confirm = null },
            onConfirm = {
                confirm = null
                perform(target, saving)
            },
        )
    }
}

private data class QuickConfirmation(val target: QuickPreview, val saving: Boolean)

private data class QuickPreview(
    val slot: Int,
    val rotate: Boolean,
    val revision: Int,
    val gameSlotPath: String,
    val file: File?,
    val stamp: Long,
    val size: Long,
    val bitmap: android.graphics.Bitmap?,
)

@Composable
private fun QuickButton(
    id: String,
    label: String,
    enabled: Boolean,
    modifier: Modifier = Modifier,
    compact: Boolean = false,
    filled: Boolean = false,
    accessibilityLabel: String = label,
    action: () -> Unit,
) {
    val focus = modifier.semantics { contentDescription = accessibilityLabel }.controllerFocusable(if (enabled) id else null,
        onConfirm = { if (enabled) action() }, ps2Label = accessibilityLabel)
    val padding = if (compact) PaddingValues(horizontal = 6.dp, vertical = 4.dp)
        else PaddingValues(horizontal = 8.dp, vertical = 4.dp)
    if (compact) {
        Surface(
            onClick = action,
            enabled = enabled,
            modifier = focus.widthIn(min = 36.dp).heightIn(min = 40.dp),
            shape = RoundedCornerShape(8.dp),
            color = MaterialTheme.colorScheme.surfaceVariant,
        ) {
            Box(Modifier.padding(padding), contentAlignment = Alignment.Center) {
                Text(label, style = MaterialTheme.typography.labelMedium)
            }
        }
    } else if (filled) {
        Button(onClick = action, enabled = enabled, modifier = focus, contentPadding = padding) {
            Text(label)
        }
    } else {
        OutlinedButton(onClick = action, enabled = enabled, modifier = focus, contentPadding = padding) {
            Text(label)
        }
    }
}
