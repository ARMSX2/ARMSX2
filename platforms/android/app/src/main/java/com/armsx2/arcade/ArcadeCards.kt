// SPDX-License-Identifier: GPL-3.0+
package com.armsx2.arcade

import android.graphics.BitmapFactory
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.armsx2.i18n.I18n
import com.armsx2.ui.common.ChoiceOverlay
import com.armsx2.ui.common.ConfirmButton
import com.armsx2.ui.common.ConfirmOverlay
import com.armsx2.ui.common.PadModal
import com.armsx2.ui.ps2.Ps2Node
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import kr.co.iefriends.pcsx2.NativeApp
import java.io.File

/**
 * An arcade cabinet's card readers (the core's ACCardReader, from PCSX2x6): THE IDOLM@STER's and the
 * other magnetic card games' reader-printer, and Super Dragon Ball Z's and Tekken 5's IC card readers.
 * Each card is a file in the game's card folder, <name>.card.png: its data and its printed face.
 *
 * A magnetic card comes out of the game's own dispenser and is saved when the game ejects it; an IC
 * card is made here, blank, and the game issues it the first time it reads it.
 */
object ArcadeCards {
    /** The cards panel is up (the normal pause menu's; PS2 Mode lists the same as its own folder). */
    val open = mutableStateOf(false)

    data class Reader(val card: String, val canInsert: Boolean, val canEject: Boolean)

    data class Info(
        val ic: Boolean,
        val readers: List<Reader>,
        /** New cards take a region (Tekken 5): 0 Japan, 1 Export 1, 2 Export 2. */
        val regions: Boolean,
        /** Cards can be made here (IC); a magnetic card only comes out of the game's dispenser. */
        val canCreate: Boolean,
        val dir: String,
        val prints: Int,
    )

    /** The running game's reader, or null when it has none (or the emulator is not up). */
    fun info(): Info? {
        val raw = runCatching { NativeApp.arcadeCardInfo() }.getOrNull().orEmpty()
        if (raw.isEmpty()) return null
        val f = raw.split('\u001F')
        if (f.size < 13) return null
        val count = f[1].toIntOrNull()?.coerceIn(1, 2) ?: 1
        val readers = (0 until count).map { i ->
            Reader(card = f[5 + i * 3], canInsert = f[6 + i * 3] == "1", canEject = f[7 + i * 3] == "1")
        }
        return Info(
            ic = f[0] == "ic",
            readers = readers,
            regions = f[2] == "1",
            canCreate = f[3] == "1",
            dir = f[4],
            prints = f[11].toIntOrNull() ?: 0,
        )
    }

    fun list(): List<String> =
        runCatching { NativeApp.arcadeCardList() }.getOrNull().orEmpty().split('\u001F').filter { it.isNotEmpty() }

    fun insert(slot: Int, name: String): Boolean = runCatching { NativeApp.arcadeCardInsert(slot, name) }.getOrDefault(false)

    fun eject(slot: Int): Boolean = runCatching { NativeApp.arcadeCardEject(slot) }.getOrDefault(false)

    fun delete(name: String): Boolean = runCatching { NativeApp.arcadeCardDelete(name) }.getOrDefault(false)

    /** A new blank card, named "card N" after the first free number; its file name, or null. */
    fun create(region: Int): String? {
        val taken = list().map { it.substringBefore('.').lowercase() }.toSet()
        val n = generateSequence(1) { it + 1 }.first { "card$it" !in taken }
        return runCatching { NativeApp.arcadeCardCreate("card$n", region) }.getOrNull()?.takeIf { it.isNotEmpty() }
    }

    /** What a card's name reads as: the file name without its extension. */
    fun label(name: String): String = name.removeSuffix(".card.png").removeSuffix(".bin")

    /** The card's printed face, for a card file that holds one (not an old .bin card). */
    fun face(dir: String, name: String): android.graphics.Bitmap? {
        if (!name.endsWith(".png")) return null
        return runCatching {
            BitmapFactory.decodeFile(File(dir, name).path, BitmapFactory.Options().apply { inSampleSize = 2 })
        }.getOrNull()
    }

    private fun regionNames() = listOf(I18n.get("arcade.cards.region.jp"), I18n.get("arcade.cards.region.exp1"), I18n.get("arcade.cards.region.exp2"))

    /** The cards panel of the normal pause menu, while [open]. */
    @Composable
    fun Panel() {
        if (!open.value) return
        // Shut with the pause menu it sits on, so it is not up again the next time the menu opens.
        androidx.compose.runtime.DisposableEffect(Unit) { onDispose { open.value = false } }
        var info by remember { mutableStateOf(info()) }
        var cards by remember { mutableStateOf(list()) }
        var selected by remember { mutableStateOf<String?>(null) }
        var face by remember { mutableStateOf<android.graphics.Bitmap?>(null) }
        var message by remember { mutableStateOf<String?>(null) }
        var askRegion by remember { mutableStateOf(false) }
        var askDelete by remember { mutableStateOf<String?>(null) }
        var refresh by remember { mutableIntStateOf(0) }
        // The game moves cards too (a dispensed card, an eject): follow it while the panel is up.
        LaunchedEffect(Unit) {
            while (true) {
                val now = withContext(Dispatchers.IO) { info() to list() }
                info = now.first
                cards = now.second
                if (selected != null && selected !in cards) selected = null
                delay(700)
            }
        }
        val current = info
        if (current == null) {
            open.value = false
            return
        }
        if (selected == null) selected = cards.firstOrNull()
        LaunchedEffect(selected, current.prints, refresh) {
            val name = selected
            face = if (name == null) null else withContext(Dispatchers.IO) { face(current.dir, name) }
        }
        val close = { open.value = false }
        val layer = "arcade-cards"
        val scroll = rememberScrollState()
        PadModal(key = layer, onDismiss = close, initialFocusId = "$layer.close", scrollState = scroll) {
            Surface(
                modifier = Modifier.padding(24.dp).widthIn(max = 560.dp),
                shape = RoundedCornerShape(20.dp),
                color = MaterialTheme.colorScheme.surface,
                border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.5f)),
                tonalElevation = 6.dp,
            ) {
                Column(Modifier.padding(20.dp).heightIn(max = 560.dp).verticalScroll(scroll)) {
                    Text(I18n.get("arcade.cards"), style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.SemiBold)
                    Spacer(Modifier.height(12.dp))
                    current.readers.forEachIndexed { slot, reader ->
                        val name = if (current.readers.size > 1) I18n.get("arcade.cards.reader").replace("%s", "${slot + 1}")
                        else I18n.get("arcade.cards.reader.one")
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            Column(Modifier.weight(1f)) {
                                Text(name, style = MaterialTheme.typography.labelLarge)
                                Text(
                                    if (reader.card.isEmpty()) I18n.get("arcade.cards.noCard") else label(reader.card),
                                    style = MaterialTheme.typography.bodyMedium,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    maxLines = 1, overflow = TextOverflow.Ellipsis,
                                )
                            }
                            if (reader.card.isEmpty()) {
                                val pick = selected
                                ConfirmButton(
                                    label = I18n.get("arcade.cards.insert"), id = "$layer.insert$slot",
                                    onClick = {
                                        message = when {
                                            pick == null -> I18n.get(if (current.canCreate) "arcade.cards.none.ic" else "arcade.cards.none.magnetic")
                                            !reader.canInsert || !insert(slot, pick) -> I18n.get("arcade.cards.insertFailed")
                                            else -> null
                                        }
                                        info = info()
                                    },
                                    container = MaterialTheme.colorScheme.primaryContainer,
                                    content = MaterialTheme.colorScheme.onPrimaryContainer,
                                )
                            } else {
                                ConfirmButton(
                                    label = I18n.get("arcade.cards.remove"), id = "$layer.remove$slot",
                                    onClick = {
                                        message = if (!reader.canEject || !eject(slot)) I18n.get("arcade.cards.held") else null
                                        info = info()
                                        refresh++
                                    },
                                    container = MaterialTheme.colorScheme.surfaceVariant,
                                    content = MaterialTheme.colorScheme.onSurfaceVariant,
                                )
                            }
                        }
                        Spacer(Modifier.height(10.dp))
                    }
                    Spacer(Modifier.height(6.dp))
                    Text(I18n.get("arcade.cards.yours"), style = MaterialTheme.typography.labelLarge)
                    Spacer(Modifier.height(8.dp))
                    if (cards.isEmpty()) {
                        Text(
                            I18n.get(if (current.canCreate) "arcade.cards.none.ic" else "arcade.cards.none.magnetic"),
                            style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    } else {
                        Row {
                            FlowRow(
                                Modifier.weight(1f),
                                horizontalArrangement = Arrangement.spacedBy(8.dp),
                                verticalArrangement = Arrangement.spacedBy(8.dp),
                            ) {
                                cards.forEachIndexed { i, card ->
                                    val on = card == selected
                                    ConfirmButton(
                                        label = label(card), id = "$layer.card$i",
                                        onClick = { selected = card },
                                        container = if (on) MaterialTheme.colorScheme.secondaryContainer else MaterialTheme.colorScheme.surfaceVariant,
                                        content = if (on) MaterialTheme.colorScheme.onSecondaryContainer else MaterialTheme.colorScheme.onSurfaceVariant,
                                    )
                                }
                            }
                            face?.let { bmp ->
                                Spacer(Modifier.width(12.dp))
                                Image(
                                    bmp.asImageBitmap(), contentDescription = selected?.let(::label),
                                    modifier = Modifier.width(110.dp), contentScale = ContentScale.FillWidth,
                                )
                            }
                        }
                    }
                    message?.let {
                        Spacer(Modifier.height(10.dp))
                        Text(it, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.tertiary)
                    }
                    Spacer(Modifier.height(16.dp))
                    FlowRow(
                        Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.spacedBy(10.dp, Alignment.End),
                        verticalArrangement = Arrangement.spacedBy(8.dp),
                    ) {
                        val sel = selected
                        if (sel != null && current.readers.none { it.card == sel }) {
                            ConfirmButton(
                                label = I18n.get("action.delete"), id = "$layer.delete",
                                onClick = { askDelete = sel },
                                container = MaterialTheme.colorScheme.surfaceVariant,
                                content = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                        }
                        if (current.canCreate) {
                            ConfirmButton(
                                label = I18n.get("arcade.cards.new"), id = "$layer.new",
                                onClick = {
                                    if (current.regions) askRegion = true
                                    else {
                                        val made = create(0)
                                        message = if (made == null) I18n.get("arcade.cards.createFailed") else null
                                        cards = list()
                                        if (made != null) selected = made
                                    }
                                },
                                container = MaterialTheme.colorScheme.surfaceVariant,
                                content = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                        }
                        ConfirmButton(
                            label = I18n.get("action.close"), id = "$layer.close", onClick = close,
                            container = MaterialTheme.colorScheme.primaryContainer,
                            content = MaterialTheme.colorScheme.onPrimaryContainer,
                        )
                    }
                }
            }
        }
        if (askRegion) {
            ChoiceOverlay(
                title = I18n.get("arcade.cards.region.title"),
                message = I18n.get("arcade.cards.region.message"),
                choices = regionNames().mapIndexed { r, n ->
                    n to {
                        askRegion = false
                        val made = create(r)
                        message = if (made == null) I18n.get("arcade.cards.createFailed") else null
                        cards = list()
                        if (made != null) selected = made
                    }
                },
                onDismiss = { askRegion = false },
                idPrefix = "arcade-cards-region",
                focus = 0,
                primary = -1,
            )
        }
        askDelete?.let { name ->
            ConfirmOverlay(
                title = label(name),
                message = I18n.get("arcade.cards.delete.ask"),
                confirmLabel = I18n.get("action.delete"),
                destructive = true,
                idPrefix = "arcade-cards-delete",
                onConfirm = {
                    askDelete = null
                    if (!delete(name)) message = I18n.get("arcade.cards.held")
                    cards = list()
                    if (selected == name) selected = cards.firstOrNull()
                },
                onDismiss = { askDelete = null },
            )
        }
    }

    /**
     * The same in PS2 Mode's pause menu, as a list of its own: a row per reader (insert a card from
     * the folder, or take the one in it out), New card, and the cards to delete. Null when the
     * running game has no card reader.
     */
    /** [done] closes the list with that key if it is the one open: after an insert, a new card or a
     *  delete, the player is back on the reader list, which shows the change. */
    fun ps2Node(ask: (String, String, () -> Unit) -> Unit, notify: (String) -> Unit, done: (String) -> Unit): Ps2Node? {
        if (info() == null) return null
        return Ps2Node.Folder("ingame.arcadeCards", I18n.get("arcade.cards"), live = true) {
            val now = info() ?: return@Folder emptyList()
            val cards = list()
            buildList {
                now.readers.forEachIndexed { slot, reader ->
                    val readerName = if (now.readers.size > 1) I18n.get("arcade.cards.reader").replace("%s", "${slot + 1}")
                    else I18n.get("arcade.cards.reader.one")
                    if (reader.card.isEmpty()) {
                        add(Ps2Node.Folder("ingame.arcadeCards.insert$slot", I18n.get("arcade.cards.insert") + ": " + readerName,
                            sub = I18n.get("arcade.cards.noCard")) {
                            if (cards.isEmpty()) listOf(Ps2Node.Action("ingame.arcadeCards.none", I18n.get(
                                if (now.canCreate) "arcade.cards.none.ic" else "arcade.cards.none.magnetic")) {})
                            else cards.mapIndexed { i, card ->
                                Ps2Node.Action("ingame.arcadeCards.insert$slot.$i", label(card)) {
                                    if (!reader.canInsert || !insert(slot, card)) notify(I18n.get("arcade.cards.insertFailed"))
                                    else done("ingame.arcadeCards.insert$slot")
                                }
                            }
                        })
                    } else {
                        add(Ps2Node.Action("ingame.arcadeCards.remove$slot", I18n.get("arcade.cards.remove") + ": " + readerName,
                            sub = label(reader.card)) {
                            if (!reader.canEject || !eject(slot)) notify(I18n.get("arcade.cards.held"))
                        })
                    }
                }
                if (now.canCreate) {
                    if (now.regions) {
                        add(Ps2Node.Folder("ingame.arcadeCards.new", I18n.get("arcade.cards.new"), sub = I18n.get("arcade.cards.region.title")) {
                            regionNames().mapIndexed { r, n ->
                                Ps2Node.Action("ingame.arcadeCards.new$r", n, description = I18n.get("arcade.cards.region.message")) {
                                    if (create(r) == null) notify(I18n.get("arcade.cards.createFailed"))
                                    else done("ingame.arcadeCards.new")
                                }
                            }
                        })
                    } else {
                        add(Ps2Node.Action("ingame.arcadeCards.new", I18n.get("arcade.cards.new")) {
                            if (create(0) == null) notify(I18n.get("arcade.cards.createFailed"))
                        })
                    }
                }
                val loose = cards.filter { c -> now.readers.none { it.card == c } }
                if (loose.isNotEmpty()) {
                    add(Ps2Node.Folder("ingame.arcadeCards.delete", I18n.get("action.delete")) {
                        loose.mapIndexed { i, card ->
                            Ps2Node.Action("ingame.arcadeCards.delete.$i", label(card)) {
                                ask(label(card), I18n.get("arcade.cards.delete.ask")) {
                                    if (!delete(card)) notify(I18n.get("arcade.cards.held"))
                                    else done("ingame.arcadeCards.delete")
                                }
                            }
                        }
                    })
                }
            }
        }
    }
}
