package com.armsx2.ui.settings

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.ClipboardManager
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.unit.dp
import com.armsx2.CustomCovers
import com.armsx2.CustomNames
import com.armsx2.GameInfo
import com.armsx2.PlayTime
import com.armsx2.config.ConfigStore
import com.armsx2.i18n.I18n
import com.armsx2.i18n.str
import com.armsx2.runtime.AutoLoadOnBoot
import com.armsx2.runtime.AutoSaveOnExit
import com.armsx2.runtime.GameSwitch
import com.armsx2.ui.common.EmptyState
import com.armsx2.ui.common.GlassPanel
import com.armsx2.ui.common.SectionTitle
import com.armsx2.ui.home.LibraryKeyboard
import kr.co.iefriends.pcsx2.NativeApp

/**
 * Per-game info tab: name, serial, region, container, compatibility, path, and — when
 * this game is the one running — its CRC. Each value has a tap-to-copy button, and the
 * per-game settings (config.game.<key>) can be exported/imported as JSON. An import is checked
 * against this build first ([GameSettingsTransfer]), as the import of every game's settings is.
 */
@Composable
fun InfoTab(game: GameInfo?) {
    if (game == null) {
        EmptyState(
            title = str("info.noGame.title"),
            message = str("info.noGame.body"),
            modifier = Modifier.fillMaxWidth().height(220.dp),
        )
        return
    }
    val context = LocalContext.current
    val clipboard = LocalClipboardManager.current
    val serial = game.serial?.takeIf { it.isNotBlank() }
    // CRC only reads true for the currently-running game; skip it otherwise so a
    // library entry doesn't show another game's CRC.
    // The running VM is the cheap source, but it only knows the game it booted — so outside a game
    // the CRC used to be blank, which is the reported "you have to launch it first". Fall back to
    // identifying the image directly. That reads the boot ELF, so it runs on IO and streams in when
    // ready rather than blocking composition; the row simply appears a moment later.
    val crc by androidx.compose.runtime.produceState<String?>(initialValue = null, game.uri) {
        value = com.armsx2.DiscIdentity.resolve(game.uri, serial)
    }

    // The key the game's settings are stored under: its serial, or for a game without one (an ELF)
    // its file name.
    val settingsKey = game.settingsKey
    // Custom cover art — for serial-less / ELF / homebrew games the online repo
    // can't match. Writes into the shared covers/custom folder, so it shows on the
    // library tile immediately (CustomCovers.version drives re-resolve).
    val coverVersion = CustomCovers.version.value
    val hasCover = remember(coverVersion, game.uri) { CustomCovers.fileFor(context, game) != null }
    val coverPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) CustomCovers.set(context, game, uri)
    }

    GlassPanel(Modifier.fillMaxWidth()) {
        Column {
            SectionTitle(game.title, str("scope.game"))
            Spacer(Modifier.height(10.dp))
            InfoRow(str("info.title"), game.title, clipboard)
            InfoRow(str("info.serial"), serial ?: "—", clipboard)
            // Always present, so the row does not appear mid-identification and shove the rows
            // below it down. This is the value that goes in the PNACH filename.
            InfoRow(str("info.crc"), crc ?: "—", clipboard)
            InfoRow(str("info.region"), regionName(game.serial), clipboard)
            InfoRow(str("info.container"), game.extension.takeIf { it.isNotBlank() } ?: "—", clipboard)
            InfoRow(str("info.platform"), game.platform.name, clipboard)
            // Play time replaces the compatibility rating here. Compatibility is blank for most
            // of the library (it only has a value where the GameDB carries one) so the row was
            // usually a dash, whereas play time is populated for anything actually played.
            //
            // The per-serial totals have been recorded all along - PlayTime.startSession /
            // endSession bracket the running VM - and only the display was lost in the interface
            // rebuild, so existing users already have hours waiting here.
            InfoRow(
                str("info.playTime"),
                PlayTime.formatPlayed(PlayTime.playedSeconds(serial)).ifEmpty { "—" },
                clipboard,
            )
            InfoRow(
                str("info.lastPlayed"),
                PlayTime.formatLastPlayed(PlayTime.lastPlayedMillis(serial)).ifEmpty { "—" },
                clipboard,
            )
            InfoRow(str("info.path"), game.uri.toString(), clipboard)
            if (settingsKey != null) {
                Spacer(Modifier.height(14.dp))
                GameSwitchRow(str("savestate.autoSaveOnExit"), AutoSaveOnExit, settingsKey)
                Spacer(Modifier.height(14.dp))
                GameSwitchRow(str("savestate.autoLoadOnBoot"), AutoLoadOnBoot, settingsKey)
                Spacer(Modifier.height(14.dp))
                GameSettingsTransferRows(gameKey = settingsKey)

            }
            // Modded discs report a garbage internal title ("UN6 A35" for a Naruto mod) that the
            // GameDB can't correct, because the serial still belongs to the base game.
            Spacer(Modifier.height(14.dp))
            Text(str("info.customName.label"), style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
            Spacer(Modifier.height(6.dp))
            // Read version so a rename repaints these buttons; the name itself lives in prefs.
            CustomNames.version.intValue
            val storedName = CustomNames.stored(game.settingsKey)
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                // Text entry hands off to LibraryKeyboard rather than a Compose AlertDialog: a modal
                // Dialog owns its own focused window and swallows gamepad keys, so a pad user could
                // open the rename box and then not be able to type in it.
                val openRename = {
                    val shown = storedName ?: game.title
                    LibraryKeyboard.open(
                        shown,
                        placeholder = com.armsx2.i18n.I18n.get("info.customName.placeholder"),
                        // Left as it was, the game's own title does not become a custom name. Blank
                        // clears the custom name and restores the game's own title.
                        onDone = { typed -> if (typed != shown) CustomNames.setName(game.settingsKey, typed) },
                    )
                }
                OutlinedButton(
                    onClick = openRename,
                    // Every control on this tab needs a controller id or a pad user can't reach
                    // it at all — the registry only knows what registers itself.
                    modifier = Modifier.controllerFocusable("info.customName", onConfirm = openRename, ps2Label = str(if (storedName != null) "info.customName.change" else "info.customName.set")),
                ) { Text(str(if (storedName != null) "info.customName.change" else "info.customName.set")) }
                if (storedName != null) {
                    val clearName = { CustomNames.setName(game.settingsKey, null) }
                    OutlinedButton(
                        onClick = clearName,
                        modifier = Modifier.controllerFocusable("info.customName.clear", onConfirm = clearName),
                    ) { Text(str("info.customName.clear")) }
                }
            }

            Spacer(Modifier.height(14.dp))
            Text(str("info.cover.label"), style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
            Spacer(Modifier.height(6.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                val pickCover = { coverPicker.launch(arrayOf("image/*")) }
                OutlinedButton(
                    onClick = pickCover,
                    modifier = Modifier.controllerFocusable("info.cover", onConfirm = pickCover, ps2Label = str("info.cover.label")),
                ) { Text(str(if (hasCover) "info.changeCover" else "info.setCover")) }
                if (hasCover) {
                    // Explicit Unit: CustomCovers.remove returns Boolean, so an inferred lambda
                    // is () -> Boolean and won't fit onClick/onConfirm.
                    val dropCover: () -> Unit = { CustomCovers.remove(context, game) }
                    OutlinedButton(
                        onClick = dropCover,
                        modifier = Modifier.controllerFocusable("info.removeCover", onConfirm = dropCover),
                    ) { Text(str("info.removeCover")) }
                }
            }
        }
    }
}

/** This game's own choice for a [switch] of all games, or that it goes by the switch. */
@Composable
private fun GameSwitchRow(label: String, switch: GameSwitch, gameKey: String) {
    var own by remember(gameKey, switch) { mutableStateOf(switch.ofGame(gameKey)) }
    val on = str("common.on")
    val off = str("common.off")
    SegmentedRow(
        label = label,
        options = listOf("${str("memcard.useGlobal")} (${if (switch.global()) on else off})", on, off),
        selectedIndex = GameSwitch.CHOICES.indexOf(own),
    ) { index ->
        own = GameSwitch.CHOICES[index]
        switch.setOfGame(gameKey, own)
    }
}

@Composable
private fun InfoRow(label: String, value: String, clipboard: ClipboardManager) {
    // PS2 Mode: a row of Version Information's kind; Cross copies the value.
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        com.armsx2.ui.ps2.Ps2Collected(c, com.armsx2.ui.ps2.Ps2Node.Action("info:$label", label, sub = value, description = value.takeIf { it.length > 32 }) {
            if (value != "—") clipboard.setText(AnnotatedString(value))
        })
        return
    }
    Row(Modifier.fillMaxWidth().padding(vertical = 7.dp), verticalAlignment = Alignment.CenterVertically) {
        Text(
            label,
            modifier = Modifier.width(118.dp),
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        Text(value, Modifier.weight(1f), style = MaterialTheme.typography.bodyMedium)
        if (value != "—") {
            Text(
                "⧉",
                modifier = Modifier
                    .padding(start = 8.dp)
                    .clickable { clipboard.setText(AnnotatedString(value)) },
                color = MaterialTheme.colorScheme.primary,
            )
        }
    }
}

/** Coarse region from the serial prefix — enough for an at-a-glance info tab. */
private fun regionName(serial: String?): String {
    val s = serial?.uppercase()?.replace("-", "") ?: return "—"
    return when {
        s.startsWith("SLUS") || s.startsWith("SCUS") || s.startsWith("PUPX") -> "NTSC-U (USA)"
        s.startsWith("SLES") || s.startsWith("SCES") || s.startsWith("SLED") -> "PAL (Europe)"
        s.startsWith("SLPS") || s.startsWith("SLPM") || s.startsWith("SCPS") || s.startsWith("PSXC") -> "NTSC-J (Japan)"
        s.startsWith("SLKA") || s.startsWith("SCKA") -> "NTSC-K (Korea)"
        else -> "—"
    }
}
