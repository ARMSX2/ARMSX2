package com.armsx2.ui.ps2

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.lifecycle.viewmodel.compose.viewModel
import com.armsx2.i18n.I18n
import com.armsx2.i18n.str
import com.armsx2.ui.saves.SaveEntry
import com.armsx2.ui.saves.SaveGameGroup
import com.armsx2.ui.saves.SaveKind
import com.armsx2.ui.saves.SaveManagerViewModel
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kr.co.iefriends.pcsx2.NativeApp

/**
 * Load / Manage Saves as PS2 Mode shows it: every game that has save states in the Browser's room,
 * each by its memory card icon; Cross opens a game's states as its detail, the chosen state's
 * picture large at the left. Cross on a state loads it (booting its game first when another, or
 * none, is running); Triangle deletes it. The game's backups, an import and a new backup follow the
 * states. It is the Load / Manage Saves screen's own view model, so it does what that screen does.
 *
 * Returns what opens it: on every game's saves, or straight into one game's ([serial]).
 */
@Composable
internal fun ps2SaveStatesOpener(controller: Ps2Controller): (String?) -> Unit {
    val vm: SaveManagerViewModel = viewModel()
    val picker = rememberPs2Picker()
    val state = vm.state.value
    LaunchedEffect(state.notice, state.failure) {
        val text = state.failure ?: state.notice ?: return@LaunchedEffect
        controller.tell(text, error = state.failure != null)
        vm.dismissMessage()
    }
    val title = str("savestate.title.loadManage")
    val emptyTitle = str("savestate.empty.title")
    val autosave = str("savestate.autosave.title")
    val autosaveOlder = str("savestate.autosave.older")
    val slotWord = str("memcard.slot1").substringBefore(' ')
    val backupWord = str("savestate.backup")
    val backupsWord = str("savestate.backups")
    val previousWord = str("savestate.previous")
    val importWord = str("savestate.import")
    val deleteWord = str("action.delete")
    val deleteTitle = str("savestate.delete.title")
    val deleteBody = str("savestate.delete.bodyNamed")
    val notInLibrary = str("savestate.notInLibrary")
    val scope = androidx.compose.runtime.rememberCoroutineScope()

    fun entryTitle(entry: SaveEntry): String {
        val base = when (entry.id.kind) {
            SaveKind.Autosave -> {
                val n = entry.id.autosaveIndex ?: 1
                if (n <= 1) autosave else autosaveOlder.format(n)
            }
            SaveKind.Slot -> "$slotWord ${(entry.id.slot ?: 0) + 1}"
        }
        return when {
            entry.isPrevious -> "$previousWord · $base"
            entry.isBackup -> "$backupWord · $base"
            else -> base
        }
    }

    fun entryNode(group: SaveGameGroup, entry: SaveEntry): Ps2Node.Action {
        val name = entryTitle(entry)
        return Ps2Node.Action(
            "state:${entry.file.absolutePath}", name,
            sub = com.armsx2.ui.saves.formatSlotStamp(entry.modified),
            art = Ps2Art.Image("state:${entry.file.absolutePath}:${entry.modified}") { statePicture(entry.file.absolutePath) },
            options = listOf(Ps2Option(deleteWord) {
                controller.ask(deleteTitle + "\n" + deleteBody.format(name, group.title), yes = deleteWord) { vm.delete(entry) }
            }),
        ) {
            if (group.game == null) controller.tell(notInLibrary)
            else vm.load(group, entry) { com.armsx2.ui.WindowImpl.showLibrary.value = false }
        }
    }

    fun groupNode(serial: String): Ps2Node.Folder? {
        val group = vm.state.value.groups.firstOrNull { it.serial == serial } ?: return null
        return Ps2Node.Folder(
            "states:$serial", group.title, sub = serial, layout = Ps2Layout.DETAIL,
            art = group.game?.let { Ps2Art.Game(it) }, live = true,
        ) {
            val g = vm.state.value.groups.firstOrNull { it.serial == serial } ?: return@Folder emptyList()
            buildList {
                g.set.autosaves.forEach { add(entryNode(g, it)) }
                g.set.slots.forEach { add(entryNode(g, it)) }
                if (g.set.backups.isNotEmpty()) {
                    add(
                        Ps2Node.Folder("states.backups:$serial", "$backupsWord (${g.set.backups.size})", layout = Ps2Layout.DETAIL, art = g.game?.let { Ps2Art.Game(it) }, live = true) {
                            val now = vm.state.value.groups.firstOrNull { it.serial == serial }
                            now?.set?.backups.orEmpty().map { entryNode(now!!, it) }
                        },
                    )
                }
                add(Ps2Node.Action("states.import:$serial", importWord) { picker.file(importWord) { uri -> vm.importState(g, uri) } })
                if (g.set.slots.isNotEmpty()) add(Ps2Node.Action("states.backup:$serial", backupWord) { vm.backup(g) })
            }
        }
    }

    return { focus ->
        vm.refresh()
        scope.launch {
            // The first read of the save folders, before anything can be shown of them.
            if (vm.state.value.loading) {
                kotlinx.coroutines.withTimeoutOrNull(5000) {
                    androidx.compose.runtime.snapshotFlow { vm.state.value.loading }.first { !it }
                }
            }
            val focused = focus?.uppercase()?.let { groupNode(it) }
            when {
                focused != null -> controller.open(focused)
                vm.state.value.groups.isEmpty() -> controller.tell(emptyTitle, error = false)
                else -> controller.open(
                    Ps2Node.Folder("states.list", title, layout = Ps2Layout.GRID, live = true) {
                        vm.state.value.groups.mapNotNull { groupNode(it.serial) }
                    },
                )
            }
        }
    }
}

/** A save state's picture, at the size PS2 Mode shows it; null when it has none. */
internal fun statePicture(path: String): Bitmap? {
    val bytes = runCatching { NativeApp.getSaveStateImage(path) }.getOrNull() ?: return null
    if (bytes.isEmpty()) return null
    val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
    BitmapFactory.decodeByteArray(bytes, 0, bytes.size, bounds)
    var sample = 1
    while (bounds.outWidth / sample > 640 || bounds.outHeight / sample > 480) sample *= 2
    return BitmapFactory.decodeByteArray(bytes, 0, bytes.size, BitmapFactory.Options().apply { inSampleSize = sample })
}
