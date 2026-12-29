package com.armsx2.ui.ps2

import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.lifecycle.viewmodel.compose.viewModel
import com.armsx2.GameInfo
import com.armsx2.MemoryCardBackup
import com.armsx2.i18n.I18n
import com.armsx2.i18n.str
import com.armsx2.ui.memorycards.MemoryCardItem
import com.armsx2.ui.memorycards.MemoryCardViewModel
import com.armsx2.ui.memorycards.cardInSlot
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.awaitCancellation
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * The memory card manager as PS2 Mode shows it: every card file in the Browser's room, each by
 * the card's own mark, the chosen one's name at the top right. Cross opens a card's detail (the
 * card large at the left, what can be done with it at the right): put it in Slot 1 or 2 (for the
 * game it was opened for, or for every game), its backups, export, delete. Triangle offers a new
 * card and the imports. It is the Memory Cards screen's own view model, so it does exactly what
 * that screen does.
 *
 * Returns what opens it, for a game ([GameInfo]) or for all (null).
 */
@Composable
internal fun ps2MemoryCardsOpener(controller: Ps2Controller): (GameInfo?) -> Unit {
    val vm: MemoryCardViewModel = viewModel()
    val picker = rememberPs2Picker()
    val scope = rememberCoroutineScope()
    var game by remember { mutableStateOf<GameInfo?>(null) }
    // Bumped after a backup or a restore, so an open backups list reads the folder again.
    var backups by remember { mutableIntStateOf(0) }
    // The view model's word on what it just did, in the console's dialog.
    val state = vm.state.value
    LaunchedEffect(state.message, state.error) {
        val text = state.error ?: state.message ?: return@LaunchedEffect
        controller.tell(text, error = state.error != null)
        vm.dismissMessage()
    }
    val importWord = str("action.import")
    val importing = vm.importing.value
    LaunchedEffect(importing) {
        if (!importing) return@LaunchedEffect
        val p = controller.startProgress(importWord)
        try {
            awaitCancellation()
        } finally {
            controller.finish(p)
        }
    }
    val title = str("memcard.title")
    val slot1 = str("memcard.slot1")
    val slot2 = str("memcard.slot2")
    val useGlobal = str("memcard.useGlobal")
    val thisGame = str("memcard.thisGame")
    val newCard = str("memcard.newCard.title")
    val nameLabel = str("memcard.cardName.label").substringBefore(" (")
    val typeLabel = str("memcard.type.label")
    val typeFile = str("memcard.type.file")
    val typeFolder = str("memcard.type.folder")
    val sizeLabel = str("memcard.size.label")
    val sizeHint = str("memcard.size.hint")
    val sizes = listOf(str("memcard.size.8mb"), str("memcard.size.16mb"), str("memcard.size.32mb"), str("memcard.size.64mb"))
    val importFile = str("memcard.importFile")
    val importFolder = str("memcard.importFolder")
    val refresh = str("games.card.refresh")
    val exportWord = str("action.export")
    val deleteWord = str("action.delete")
    val deleteAsk = str("memcard.delete.confirm")
    val deleteBody = str("memcard.delete.body")
    val backupsWord = str("memcard.backups")
    val backupsTitle = str("memcard.backups.title")
    val backupsEmpty = str("memcard.backups.empty")
    val backupNow = str("memcard.backups.now")
    val autoBackups = str("memcard.backups.auto")
    val autoHelp = str("memcard.backups.auto.help")
    val restoreWord = str("memcard.backups.restore")
    val restoreAsk = str("memcard.backups.restore.confirm")
    val restoreBody = str("memcard.backups.restore.body")
    val good = str("memcard.backups.good")
    val suspect = str("memcard.backups.suspect")
    val (on, off) = ps2OnOff()
    val cancel = str("action.cancel")
    val clashTitle = str("memcard.import.clash.title")
    val clashBody = str("memcard.import.clash.body")
    val clashInGame = str("memcard.import.clash.inGame")
    val replaceWord = str("memcard.import.replace")
    val keepBoth = str("memcard.import.keepBoth")
    val notNow = str("memcard.import.notNow")
    val doneTitle = str("memcard.import.done")
    val replacedTitle = str("memcard.import.replaced")
    val backedUp = str("memcard.import.backedUp")
    val useSlot = str("memcard.import.useSlot")
    val inSlot = str("memcard.import.inSlot")
    val ok = str("action.ok")

    // An import named as a card already here: replace that one (backed up first) or keep both.
    state.clash?.let { clash ->
        val name = clash.existing.name
        Ps2Choose(
            "memcard-import-clash",
            clashTitle.format(name),
            (if (clash.canReplace) clashBody else clashInGame).format(name),
            listOfNotNull(
                if (clash.canReplace) replaceWord to {
                    scope.launch {
                        val p = controller.startProgress(replaceWord)
                        withContext(Dispatchers.IO) { vm.replace(clash) }
                        controller.finish(p)
                    }
                    Unit
                } else null,
                keepBoth to { vm.keepBoth(clash) },
                cancel to { vm.dismissClash() },
            ),
            focus = if (clash.canReplace) 2 else 1,
            onDismiss = { vm.dismissClash() },
        )
    }
    // The card an import just added: games only read the slots, so offer them unless it is in one.
    state.imported?.let { card ->
        val name = card.file.name
        val own = game?.takeIf { !it.serial.isNullOrBlank() }
        val head = (if (card.replaced) replacedTitle else doneTitle).format(name)
        val backed = if (card.replaced) backedUp.format(backupsWord) else null
        if (vm.inUse(name, own)) {
            Ps2Notify("memcard-imported", head, listOfNotNull(backed, inSlot).joinToString("\n"), ok) { vm.dismissImported() }
        } else {
            Ps2Choose(
                "memcard-imported", head, listOfNotNull(backed, useSlot.format(slot1, slot2)).joinToString("\n"),
                listOf(
                    slot1 to { vm.useImported(card, 1, own) },
                    slot2 to { vm.useImported(card, 2, own) },
                    notNow to { vm.dismissImported() },
                ),
                focus = 0,
                onDismiss = { vm.dismissImported() },
            )
        }
    }

    fun create() {
        controller.type(nameLabel, "") { typed ->
            val name = typed.trim()
            if (name.isEmpty()) return@type
            controller.dialog = Ps2Controller.Dialog(
                "$newCard\n$typeLabel",
                listOf(
                    Ps2Option(typeFile) {
                        controller.dialog = Ps2Controller.Dialog(
                            "$sizeLabel\n$sizeHint",
                            sizes.mapIndexed { i, s -> Ps2Option(s) { vm.create(name, 1, i + 1) } },
                        )
                    },
                    Ps2Option(typeFolder) { vm.create(name, 2, 1) },
                ),
            )
        }
    }

    val tools = listOf(
        Ps2Option(newCard) { create() },
        Ps2Option(importFile) { picker.file(importFile) { vm.import(it) } },
        Ps2Option(importFolder) { picker.folder(importFolder) { vm.importFolder(it) } },
        Ps2Option(refresh) { vm.refresh() },
    )

    fun backupsNode(item: MemoryCardItem): Ps2Node.Folder = Ps2Node.Folder(
        "card.backups:${item.file.name}", backupsTitle.format(item.file.name), layout = Ps2Layout.ROWS, live = true,
    ) {
        @Suppress("UNUSED_EXPRESSION") backups
        val snaps = vm.backups(item.file)
        buildList {
            add(Ps2Node.Action("card.backups.now", backupNow) {
                scope.launch {
                    val p = controller.startProgress(backupNow)
                    withContext(Dispatchers.IO) { vm.backupNow(item.file) }
                    controller.finish(p)
                    backups++
                }
            })
            add(
                Ps2Node.Setting(
                    "card.backups.auto", autoBackups,
                    Ps2Editor.Toggle({ MemoryCardBackup.isEnabled() }) { MemoryCardBackup.setEnabled(it) },
                    { if (MemoryCardBackup.isEnabled()) on else off },
                    description = autoHelp,
                ),
            )
            if (snaps.isEmpty()) add(Ps2Node.Line("card.backups.none", backupsEmpty, Ps2LineStyle.DIM))
            for (snap in snaps) {
                add(
                    Ps2Node.Action(
                        "card.backup:${snap.file.name}", snap.takenAtText,
                        sub = listOfNotNull(if (snap.healthy) good else suspect, Ps2Picker.sizeText(snap.sizeBytes), snap.game).joinToString("  "),
                    ) {
                        controller.ask(restoreAsk + "\n" + restoreBody.format(item.file.name, snap.takenAtText), yes = restoreWord) {
                            scope.launch {
                                val p = controller.startProgress(restoreWord)
                                withContext(Dispatchers.IO) { vm.restoreBackup(snap) }
                                controller.finish(p)
                                backups++
                            }
                        }
                    },
                )
            }
        }
    }

    /** The slots [item] is in: for the game this list is for, its own card where it has one, else the global. */
    fun slotsOf(item: MemoryCardItem): List<Int> {
        val g = game?.takeIf { !it.serial.isNullOrBlank() }
        return (1..2).filter { n ->
            val own = g?.let { cardInSlot(it, n) }.orEmpty()
            if (own.isNotBlank()) own.equals(item.file.name, true) else if (n == 1) item.slot1 else item.slot2
        }
    }

    fun cardNode(item: MemoryCardItem): Ps2Node.Folder {
        val name = item.file.name
        return Ps2Node.Folder(
            "card.file:$name", name, sub = Ps2Picker.sizeText(item.size), layout = Ps2Layout.DETAIL,
            art = Ps2Art.Card(0, item.file, slotsOf(item)), live = true,
        ) {
            val g = game?.takeIf { it.settingsKey != null }
            // The card as the view model has it now (its slots change as they are set).
            val now = vm.state.value.cards.firstOrNull { it.file.name == name } ?: item
            buildList {
                fun slot(n: Int, label: String) {
                    val active = if (g != null) cardInSlot(g, n).equals(name, true) else if (n == 1) now.slot1 else now.slot2
                    val sub = when {
                        active && g != null -> "${I18n.get("bios.thisGame.active").removePrefix("✓ ")}: $label"
                        active -> I18n.get("backend.driver.active")
                        else -> null
                    }
                    add(Ps2Node.Action("card.slot$n", if (g != null) "$label  ($thisGame)" else label, sub = sub) {
                        if (g != null) vm.assignToGame(g, n, now) else vm.assign(n, now)
                    })
                    if (g != null && active) add(Ps2Node.Action("card.global$n", "$label  ($useGlobal)") { vm.clearGameCard(g, n) })
                }
                slot(1, slot1)
                slot(2, slot2)
                add(backupsNode(now))
                if (!now.file.isDirectory) {
                    add(Ps2Node.Action("card.export", exportWord) {
                        if (vm.canCopy(now.file)) picker.saveAs(exportWord, name) { uri -> vm.export(now.file, uri) }
                    })
                }
                if (g == null) {
                    add(Ps2Node.Action("card.delete", deleteWord) {
                        if (runCatching { vm.deletionBlockReason(now) }.getOrElse { I18n.get("library.cardInvalidPath") } != null) {
                            vm.delete(now) // Reports the refusal through the normal card message flow.
                        } else controller.ask(deleteAsk + "\n" + deleteBody.format(name), yes = deleteWord) {
                            vm.delete(now)
                            controller.back()
                        }
                    })
                }
            }
        }
    }

    return { g ->
        game = g
        vm.refresh()
        controller.open(
            Ps2Node.Folder(
                "memcards.list", title, sub = g?.displayTitle(com.armsx2.EnglishTitles.enabled.value),
                layout = Ps2Layout.GRID, live = true, tools = tools, onClose = { game = null },
            ) { vm.state.value.cards.map { cardNode(it) } },
        )
    }
}
