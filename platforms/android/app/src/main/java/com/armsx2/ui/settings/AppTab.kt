package com.armsx2.ui.settings

import androidx.compose.foundation.BorderStroke
import android.os.Build
import com.armsx2.EmuState
import com.armsx2.ui.home.LibraryBackground
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import kotlinx.coroutines.NonCancellable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.ui.graphics.Color
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import android.widget.Toast
import com.armsx2.i18n.I18n
import com.armsx2.i18n.str
import com.armsx2.navigation.AppRoute
import com.armsx2.navigation.UiNavigator
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.theme.BootLogoPreferences
import com.armsx2.ui.theme.ThemeMode
import com.armsx2.ui.theme.ThemePreferences
import com.armsx2.ui.theme.LauncherOrientationPreferences
import com.armsx2.ui.theme.ToolbarPositionPreferences
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.ui.graphics.Brush
import com.armsx2.ui.theme.LibraryBackgroundColorPreferences
import com.armsx2.ui.theme.LibraryChromePreferences
import java.io.File

@Composable
fun AppTab() {
    val currentLanguage = I18n.languages.firstOrNull { it.code == I18n.current }
    val appContext = LocalContext.current
    val libraryMode = MainActivityRuntime.eState.value == EmuState.STOPPED

    Column(
        modifier = Modifier.fillMaxWidth(),
        verticalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        if (libraryMode) {
            // In-app GitHub-release updater. Github (sideload) flavor only: the play flavor's
            // UpdaterEntry is a no-op stub and IN_APP_UPDATER is false, so no updater code or
            // REQUEST_INSTALL_PACKAGES ships in the AAB (build-play-aab.sh also fails closed).
            if (com.armsx2.BuildConfig.IN_APP_UPDATER) {
                com.armsx2.update.UpdaterEntry()
            }
            Surface(
                onClick = { UiNavigator.navigate(AppRoute.Language) },
                modifier = Modifier.fillMaxWidth()
                    .controllerFocusable("app.language", RoundedCornerShape(20.dp), onConfirm = { UiNavigator.navigate(AppRoute.Language) }),
                shape = RoundedCornerShape(20.dp),
                color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.72f),
                border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.46f)),
            ) {
                Row(
                    modifier = Modifier.fillMaxWidth().padding(horizontal = 14.dp, vertical = 12.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Surface(
                        modifier = Modifier.size(46.dp),
                        shape = RoundedCornerShape(14.dp),
                        color = MaterialTheme.colorScheme.primaryContainer,
                    ) {
                        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.Center) {
                            Text("◎", color = MaterialTheme.colorScheme.primary, fontSize = 23.sp, fontWeight = FontWeight.Bold)
                        }
                    }
                    Spacer(Modifier.width(12.dp))
                    Column(Modifier.weight(1f)) {
                        Text(str("app.language"), style = MaterialTheme.typography.titleMedium)
                        Text(
                            if (I18n.selected == I18n.SYSTEM_CODE) str("app.language.system") else currentLanguage?.nativeName ?: "English",
                            style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                    Text("›", color = MaterialTheme.colorScheme.primary, fontSize = 26.sp)
                }
            }

            // Past problem reports: the codes, and what became of each. Sending a new one starts from
            // the library's menu, the drawer or the pause menu.
            Surface(
                onClick = { com.armsx2.ui.bugreport.BugReportFlow.showMyReports = true },
                modifier = Modifier.fillMaxWidth().controllerFocusable(
                    "app.myReports", RoundedCornerShape(20.dp),
                    onConfirm = { com.armsx2.ui.bugreport.BugReportFlow.showMyReports = true },
                    ps2Label = str("bugreport.myReports.title"),
                ),
                shape = RoundedCornerShape(20.dp),
                color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.72f),
                border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.46f)),
            ) {
                Row(
                    modifier = Modifier.fillMaxWidth().padding(horizontal = 14.dp, vertical = 12.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Column(Modifier.weight(1f)) {
                        Text(str("bugreport.myReports.title"), style = MaterialTheme.typography.titleMedium)
                        Text(
                            str("bugreport.myReports.detail"),
                            style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                    Text("›", color = MaterialTheme.colorScheme.primary, fontSize = 26.sp)
                }
            }

            // Theme picker. NOT a SegmentedRow: that's a fixed-width Box, so eleven options would
            // squeeze into unreadable slivers — this wraps instead. Driven straight off the enum so
            // adding a colour needs no index bookkeeping; the old version mapped index<->mode by hand
            // in two separate places, which is precisely how such pairs drift out of sync.
            // How the regular UI looks: PS2 Mode draws the console's own screens, so its lists leave this out.
            RegularUiOnly {
                Column(Modifier.fillMaxWidth().padding(vertical = 5.dp)) {
                    Text(str("app.theme"), style = MaterialTheme.typography.titleMedium)
                    Spacer(Modifier.height(8.dp))
                    FlowRow(
                        horizontalArrangement = Arrangement.spacedBy(7.dp),
                        verticalArrangement = Arrangement.spacedBy(7.dp),
                    ) {
                        // Material You needs Android 12. Hide it below that rather than letting it fall
                        // back silently — picking a theme and getting a different one reads as a bug.
                        ThemeMode.entries.filter {
                            !it.requiresDynamicColor || Build.VERSION.SDK_INT >= Build.VERSION_CODES.S
                        }.forEach { theme ->
                            val apply = { ThemePreferences.set(theme) }
                            ChoiceChip(str("app.theme.${theme.name.lowercase()}"), ThemePreferences.mode.value == theme, "app.theme.${theme.name}", onClick = apply)
                        }
                    }

                    // OLED black is a MODIFIER on whichever theme is chosen above, not a theme of its own,
                    // so "OLED + purple" / "OLED + yellow" are possible (the standalone OLED chip stays as
                    // the neutral blue-accent preset). A chip rather than a ToggleRow so it lives with the
                    // theme chips and keeps the controllerFocusable registration pad navigation needs.
                    Spacer(Modifier.height(10.dp))
                    run {
                        val toggleOled = { ThemePreferences.setOledBase(!ThemePreferences.oledBase.value) }
                        ChoiceChip(str("app.theme.oledBase"), ThemePreferences.oledBase.value, "app.theme.oledBase", onClick = toggleOled)
                    }

                    // RGB picker, only while Custom is the active theme. The scheme is derived from
                    // this colour's hue with saturation/brightness clamped (see customScheme), so the
                    // accent stays recognisably what was picked without any channel combination being
                    // able to produce unreadable chrome.
                    if (ThemePreferences.mode.value == ThemeMode.Custom) {
                        val argb = ThemePreferences.customColor.value
                        Spacer(Modifier.height(10.dp))
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            Surface(
                                modifier = Modifier.size(34.dp),
                                shape = RoundedCornerShape(9.dp),
                                color = Color(argb),
                                border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline),
                            ) {}
                            Spacer(Modifier.width(10.dp))
                            Text(
                                String.format("#%06X", 0xFFFFFF and argb),
                                style = MaterialTheme.typography.bodyMedium,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                        }
                        listOf(
                            Triple("app.theme.custom.r", 16, android.graphics.Color.red(argb)),
                            Triple("app.theme.custom.g", 8, android.graphics.Color.green(argb)),
                            Triple("app.theme.custom.b", 0, android.graphics.Color.blue(argb)),
                        ).forEach { (labelKey, shift, value) ->
                            IntSliderRow(
                                label = str(labelKey),
                                value = value,
                                min = 0,
                                max = 255,
                                onChange = { channel ->
                                    // Replace just this channel, keeping alpha opaque.
                                    val cleared = argb and (0xFF shl shift).inv()
                                    ThemePreferences.setCustomColor(cleared or (channel shl shift) or (0xFF shl 24))
                                },
                            )
                        }
                    }
                }

                CollapsibleSection(str("library.backgroundAppearance"), initiallyExpanded = true) {
                    LibraryBackgroundRows()
                }
                LibraryBarColourRows()
                CollapsibleSection(str("screensaver.title")) {
                    com.armsx2.ui.home.ScreensaverSettingsRows()
                    DescribedActionRow("library.screensaver.preview", str("screensaver.try"), str("screensaver.body")) {
                        UiNavigator.home()
                        com.armsx2.ui.home.LibraryScreensaver.showNow()
                    }
                }
            }

            if (!com.armsx2.BuildConfig.LINUX) ToggleRow(
                label = str("app.bootLogo"),
                value = BootLogoPreferences.enabled.value,
                description = str("app.bootLogo.desc"),
                onChange = { BootLogoPreferences.set(it) },
            )
            // Custom intro: a video the user picked from their own device, copied into app storage
            // so it survives the source moving and plays even before an SD card mounts. Only shown
            // while the boot animation is on, since it is what that toggle plays.
            if (BootLogoPreferences.enabled.value && !com.armsx2.BuildConfig.LINUX) {
                // Resolved here: str() is composable and the picker's result callback is not.
                val introSetMsg = str("app.bootIntro.set")
                val introTooLargeMsg = str("app.bootIntro.tooLarge")
                val introUnreadableMsg = str("app.bootIntro.unreadable")
                val introScope = rememberCoroutineScope()
                var introBusy by remember { mutableStateOf(false) }
                val introPicker = rememberLauncherForActivityResult(
                    ActivityResultContracts.OpenDocument()
                ) { uri ->
                    if (uri != null && !introBusy) {
                        introBusy = true
                        // Off the main thread: a video can be up to BootIntro.MaxBytes, and copying
                        // that on the UI thread would stall the app long enough to trip an ANR.
                        introScope.launch {
                            val result = withContext(Dispatchers.IO) {
                                val name = androidx.documentfile.provider.DocumentFile
                                    .fromSingleUri(appContext, uri)?.name ?: "Custom intro"
                                com.armsx2.BootIntro.setCustom(appContext, uri, name)
                            }
                            introBusy = false
                            val msg = when (result) {
                                com.armsx2.BootIntro.SetResult.OK -> introSetMsg
                                com.armsx2.BootIntro.SetResult.TOO_LARGE -> introTooLargeMsg
                                com.armsx2.BootIntro.SetResult.UNREADABLE -> introUnreadableMsg
                            }
                            com.armsx2.ui.ps2.ps2Toast(appContext, msg, long = false)
                        }
                    }
                }
                val introName = com.armsx2.BootIntro.customName.value
                Text(
                    when {
                        introBusy -> str("app.bootIntro.importing")
                        introName != null -> str("app.bootIntro.current").format(introName)
                        else -> str("app.bootIntro.default")
                    },
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(start = 4.dp, top = 2.dp),
                )
                // Wraps: three buttons do not fit across a phone held upright.
                FlowRow(
                    Modifier.fillMaxWidth().padding(top = 4.dp),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    val pick = { if (!introBusy) introPicker.launch(arrayOf("video/*")) }
                    OutlinedButton(
                        onClick = pick,
                        enabled = !introBusy,
                        modifier = Modifier.controllerFocusable("app.bootIntro.choose", onConfirm = pick),
                    ) { Text(str("app.bootIntro.choose")) }
                    // Plays whichever intro is current, the user's or the bundled one. It otherwise
                    // only shows on a cold start.
                    val preview = { if (!introBusy) com.armsx2.BootIntro.preview(appContext) }
                    OutlinedButton(
                        onClick = preview,
                        enabled = !introBusy,
                        modifier = Modifier.controllerFocusable("app.bootIntro.preview", onConfirm = preview),
                    ) { Text(str("app.bootIntro.preview")) }
                    if (introName != null) {
                        val reset = { if (!introBusy) com.armsx2.BootIntro.clearCustom(appContext) }
                        OutlinedButton(
                            onClick = reset,
                            enabled = !introBusy,
                            modifier = Modifier.controllerFocusable("app.bootIntro.reset", onConfirm = reset),
                        ) { Text(str("app.bootIntro.reset")) }
                    }
                }
            }
        }

        if (libraryMode && !com.armsx2.ui.InGameOverlay.editingGame && !com.armsx2.BuildConfig.LINUX) {
            CollapsibleSection(str("library.devicePerformance")) {
                DevicePerformanceRows()
            }
        }
        if (MainActivityRuntime.eState.value == EmuState.STOPPED) {
            CollapsibleSection(str("pause.virtualHdd")) {
                VirtualHddSection(com.armsx2.ui.InGameOverlay.settingsState)
            }
        }
        CollapsibleSection(str("savestate.settings.advanced")) {
            if (com.armsx2.BuildConfig.LINUX) {
                val overlay = com.armsx2.ui.InGameOverlay
                val settings = overlay.settingsState.value
                val system = settings.system
                fun apply(value: com.armsx2.config.SystemSettings) = overlay.saveSettings(settings.copy(system = value))
                ToggleRow(str("savestate.shutdown"), system.saveStateOnShutdown, str("savestate.shutdown.hint"), field = "saveStateOnShutdown") {
                    apply(system.copy(saveStateOnShutdown = it))
                }
                ToggleRow(str("savestate.keepBackup"), system.backupSavestate, field = "backupSavestate") {
                    apply(system.copy(backupSavestate = it))
                }
                SegmentedRow(str("savestate.compression"), listOf("None", "Deflate", "Zstandard"),
                    system.savestateCompressionType, field = "savestateCompressionType") {
                    apply(system.copy(savestateCompressionType = it))
                }
                SegmentedRow(str("savestate.level"), listOf("Low", "Medium", "High", "Very high"),
                    system.savestateCompressionRatio, field = "savestateCompressionRatio") {
                    apply(system.copy(savestateCompressionRatio = it))
                }
            }
            com.armsx2.ui.saves.AutoOptions(Modifier.fillMaxWidth(), advanced = true)
        }
        if (com.armsx2.BuildConfig.LINUX) {
            CollapsibleSection(str("screenshots.title")) {
                val overlay = com.armsx2.ui.InGameOverlay
                val settings = overlay.settingsState.value
                val system = settings.system
                fun apply(value: com.armsx2.config.SystemSettings) = overlay.saveSettings(settings.copy(system = value))
                SegmentedRow(str("screenshots.resolution"),
                    listOf(str("screenshots.display"), str("screenshots.internal"), str("screenshots.raw")),
                    system.screenshotSize, description = str("screenshots.aspect"), field = "screenshotSize") {
                    apply(system.copy(screenshotSize = it))
                }
                SegmentedRow(str("screenshots.format"), listOf("PNG", "JPEG", "WebP"),
                    system.screenshotFormat, field = "screenshotFormat") {
                    apply(system.copy(screenshotFormat = it))
                }
                IntSliderRow(str("screenshots.quality"), system.screenshotQuality, 1, 100,
                    valueFormatter = { "$it%" }, field = "screenshotQuality") {
                    apply(system.copy(screenshotQuality = it))
                }
                ToggleRow(str("screenshots.byGame"), system.organizeScreenshotsByGame, field = "organizeScreenshotsByGame") {
                    apply(system.copy(organizeScreenshotsByGame = it))
                }
            }
        }
        if (libraryMode) {
            CollapsibleSection(str("library.backupTransfer"), initiallyExpanded = true) {
                BackupRestoreRows()
            }
        }

        if (!com.armsx2.BuildConfig.LINUX) ToggleRow(
            label = str("app.blockHome"),
            value = com.armsx2.ui.ScreenPinning.enabled.value,
            description = str("app.blockHome.desc"),
            onChange = { com.armsx2.ui.ScreenPinning.set(it) },
        )

        if (libraryMode && !com.armsx2.BuildConfig.LINUX) {
            ToggleRow(
                label = str("tvmode.label"),
                value = com.armsx2.runtime.TvMode.enabled.value,
                description = str("tvmode.desc"),
                onChange = { com.armsx2.runtime.TvMode.setEnabled(it) },
            )
            ToggleRow(
                label = str("secondScreen.label"),
                value = com.armsx2.SecondScreen.enabled.value,
                description = str("secondScreen.desc"),
                onChange = { com.armsx2.SecondScreen.set(appContext, it) },
            )
        }

        if (com.armsx2.SecondScreen.enabled.value) {
            // The panel now takes its colours from whichever theme is selected, so this is only
            // about the GROUND behind the tiles: the theme's own, the library's backdrop for
            // continuity with the screen it sits beside, or black for an OLED second display.
            if (com.armsx2.SecondScreen.ignoredDisplays.value.isNotEmpty()) {
                Row(
                    Modifier.fillMaxWidth().padding(top = 4.dp),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    val clear = { com.armsx2.SecondScreen.clearIgnoredDisplays() }
                    OutlinedButton(
                        onClick = clear,
                        modifier = Modifier.controllerFocusable("secondScreen.displays.reset", onConfirm = clear),
                    ) {
                        Text(
                            str("secondScreen.displays.reset") +
                                " (" + com.armsx2.SecondScreen.ignoredDisplays.value.size + ")",
                        )
                    }
                }
            }

            ToggleRow(
                label = str("secondScreen.topBar"),
                value = com.armsx2.SecondScreen.topBar.value,
                description = str("secondScreen.topBar.desc"),
                onChange = { com.armsx2.SecondScreen.setTopBar(it) },
            )

            val panelBgPicker = rememberLauncherForActivityResult(
                ActivityResultContracts.OpenDocument()
            ) { picked -> picked?.let { com.armsx2.SecondScreen.setBackgroundImage(appContext, it) } }

            SegmentedRow(
                label = str("secondScreen.background"),
                options = listOf(
                    str("secondScreen.background.theme"),
                    str("secondScreen.background.library"),
                    str("secondScreen.background.black"),
                    str("secondScreen.background.custom"),
                ),
                selectedIndex = com.armsx2.SecondScreen.background.value,
                onChange = {
                    // Picking "Custom" with nothing chosen yet opens the picker rather than
                    // selecting a mode that would render as the theme ground and look broken.
                    if (it == com.armsx2.SecondScreen.BG_CUSTOM &&
                        com.armsx2.SecondScreen.backgroundUri.value == null
                    ) {
                        panelBgPicker.launch(arrayOf("image/*"))
                    } else {
                        com.armsx2.SecondScreen.setBackground(it)
                    }
                },
            )
            if (com.armsx2.SecondScreen.background.value == com.armsx2.SecondScreen.BG_CUSTOM) {
                Row(
                    Modifier.fillMaxWidth().padding(top = 4.dp),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    val pick = { panelBgPicker.launch(arrayOf("image/*")) }
                    OutlinedButton(
                        onClick = pick,
                        modifier = Modifier.controllerFocusable("secondScreen.background.choose", onConfirm = pick),
                    ) { Text(str("secondScreen.background.choose")) }
                }
            }

            // Only worth showing once a thermal tile is actually on the panel — otherwise it is
            // a control over something invisible.
            if (com.armsx2.SecondScreenLayout.tiles().any {
                    it == com.armsx2.SecondScreenTile.CPU_TEMP ||
                        it == com.armsx2.SecondScreenTile.GPU_TEMP ||
                        it == com.armsx2.SecondScreenTile.BATTERY_TEMP
                }
            ) {
                val seconds = listOf(1, 2, 3, 5)
                SegmentedRow(
                    label = str("secondScreen.tempInterval"),
                    options = seconds.map { "${it}s" },
                    selectedIndex = seconds.indexOf(com.armsx2.SecondScreen.tempIntervalSec.value)
                        .coerceAtLeast(0),
                    onChange = { com.armsx2.SecondScreen.setTempInterval(seconds[it]) },
                )
            }

            // Panel layout editor. Chips for what is on the panel, arrows for the order, a column
            // count for the shape of the grid. Asked for as "a grid which can be filled with boxes
            // containing the things one need" (NiceRon) — the point is that the panel is different
            // for a save-scummer and for someone watching frame pacing, so it cannot be one fixed
            // arrangement.
            //
            // Reading the generation subscribes this whole block, so a toggle re-renders the chips
            // AND the order list without either one owning the state.
            com.armsx2.SecondScreenLayout.generation.intValue
            val placed = com.armsx2.SecondScreenLayout.tiles()
            Text(
                str("secondScreen.layout"),
                style = MaterialTheme.typography.titleMedium,
                modifier = Modifier.padding(top = 12.dp),
            )
            Text(
                str("secondScreen.layout.desc"),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(bottom = 8.dp),
            )
            // PS2 Mode: what is on the panel as switches, then the order, each moved with Triangle.
            val ps2 = com.armsx2.ui.ps2.LocalPs2Collector.current
            if (ps2 != null) {
                val (on, off) = com.armsx2.ui.ps2.ps2OnOff()
                com.armsx2.ui.ps2.Ps2Collected(
                    ps2,
                    com.armsx2.ui.ps2.Ps2Node.Folder("secondScreen.layout", str("secondScreen.layout"), sub = str("secondScreen.layout.desc"), live = true) {
                        @Suppress("UNUSED_EXPRESSION") com.armsx2.SecondScreenLayout.generation.intValue
                        val now = com.armsx2.SecondScreenLayout.tiles()
                        buildList {
                            com.armsx2.SecondScreenTile.entries.forEach { tile ->
                                add(
                                    com.armsx2.ui.ps2.Ps2Node.Setting(
                                        "secondScreen.tile.${tile.id}", I18n.get(tile.labelKey),
                                        com.armsx2.ui.ps2.Ps2Editor.Toggle({ tile in com.armsx2.SecondScreenLayout.tiles() }) { want ->
                                            if ((tile in com.armsx2.SecondScreenLayout.tiles()) != want) {
                                                com.armsx2.SecondScreenLayout.toggle(tile)
                                                com.armsx2.SecondScreen.rebuild()
                                            }
                                        },
                                        { if (tile in com.armsx2.SecondScreenLayout.tiles()) on else off },
                                    ),
                                )
                            }
                            if (now.size > 1) now.forEachIndexed { index, tile ->
                                add(
                                    com.armsx2.ui.ps2.Ps2Node.Action(
                                        "secondScreen.order.${tile.id}", "${index + 1}. ${I18n.get(tile.labelKey)}",
                                        options = buildList {
                                            if (index > 0) add(com.armsx2.ui.ps2.Ps2Option("\u25B2") { com.armsx2.SecondScreenLayout.move(tile, -1); com.armsx2.SecondScreen.rebuild() })
                                            if (index < now.lastIndex) add(com.armsx2.ui.ps2.Ps2Option("\u25BC") { com.armsx2.SecondScreenLayout.move(tile, 1); com.armsx2.SecondScreen.rebuild() })
                                        },
                                    ) {},
                                )
                            }
                        }
                    },
                )
            }
            if (ps2 == null) FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                com.armsx2.SecondScreenTile.entries.forEach { tile ->
                    val toggle = {
                        com.armsx2.SecondScreenLayout.toggle(tile)
                        com.armsx2.SecondScreen.rebuild()
                    }
                    ChoiceChip(str(tile.labelKey), tile in placed, "secondScreen.tile.${tile.id}", onClick = toggle)
                }
            }
            // Order, one row per placed tile. Only shown once there is something to order.
            if (placed.size > 1 && ps2 == null) {
                placed.forEachIndexed { index, tile ->
                    Row(
                        Modifier.fillMaxWidth().padding(vertical = 2.dp),
                        verticalAlignment = androidx.compose.ui.Alignment.CenterVertically,
                    ) {
                        Text(
                            "${index + 1}. ${str(tile.labelKey)}",
                            style = MaterialTheme.typography.bodyMedium,
                            modifier = Modifier.weight(1f),
                        )
                        val up = {
                            com.armsx2.SecondScreenLayout.move(tile, -1)
                            com.armsx2.SecondScreen.rebuild()
                        }
                        val down = {
                            com.armsx2.SecondScreenLayout.move(tile, 1)
                            com.armsx2.SecondScreen.rebuild()
                        }
                        OutlinedButton(
                            onClick = up,
                            enabled = index > 0,
                            modifier = Modifier.controllerFocusable(
                                "secondScreen.up.${tile.id}",
                                RoundedCornerShape(11.dp),
                                onConfirm = up,
                            ),
                        ) { Text("▲") }
                        Spacer(Modifier.width(6.dp))
                        OutlinedButton(
                            onClick = down,
                            enabled = index < placed.lastIndex,
                            modifier = Modifier.controllerFocusable(
                                "secondScreen.down.${tile.id}",
                                RoundedCornerShape(11.dp),
                                onConfirm = down,
                            ),
                        ) { Text("▼") }
                    }
                }
            }
            IntSliderRow(
                label = str("secondScreen.layout.columns"),
                value = com.armsx2.SecondScreenLayout.columns(),
                min = 1,
                max = 6,
                onChange = {
                    com.armsx2.SecondScreenLayout.setColumns(it)
                    com.armsx2.SecondScreen.rebuild()
                },
            )
            // Columns already decide width (tiles split the row equally), so this is the other
            // axis. 0 keeps the old behaviour of being exactly as tall as the text.
            IntSliderRow(
                label = str("secondScreen.layout.tileHeight"),
                value = com.armsx2.SecondScreenLayout.tileHeight(),
                min = 0,
                max = 160,
                onChange = {
                    com.armsx2.SecondScreenLayout.setTileHeight(it)
                    com.armsx2.SecondScreen.rebuild()
                },
            )
            val resetLayout = {
                com.armsx2.SecondScreenLayout.reset()
                com.armsx2.SecondScreen.rebuild()
            }
            OutlinedButton(
                onClick = resetLayout,
                modifier = Modifier
                    .padding(top = 4.dp)
                    .controllerFocusable(
                        "secondScreen.layout.reset",
                        RoundedCornerShape(11.dp),
                        onConfirm = resetLayout,
                    ),
            ) { Text(str("secondScreen.layout.reset")) }
        }

        // Companion-app access to the recently-played list, over the RecentGamesContentProvider.
        // Off by default and deliberately so: the provider is exported without a permission (it
        // has to be, for a third-party companion to reach it), so the list — including the file
        // URIs, which carry your folder layout — is only readable once you say so.
        //
        // The switch reads "is anything being shared right now", not just the share-with-everything
        // flag, because an app can also be allowed on its own from its consent prompt. Were it
        // wired to the flag alone it would sit at off while a companion was actively reading, and
        // there would be no control left to turn that off with.
        if (libraryMode && !com.armsx2.BuildConfig.LINUX) {
            val shareKey = com.armsx2.data.library.RecentGamesContentProvider.KEY_SHARE_ENABLED
            val prefs = com.armsx2.runtime.MainActivityRuntime.prefs
            val shareRecent = remember {
                mutableStateOf(
                    prefs.getBoolean(shareKey, false) ||
                        com.armsx2.data.library.RecentGamesAccess.grantedPackages(prefs).isNotEmpty(),
                )
            }
            ToggleRow(
                label = str("app.shareRecentGames"),
                value = shareRecent.value,
                description = str("app.shareRecentGames.desc"),
            ) { on ->
                shareRecent.value = on
                // commit(), not apply(): the reader is a DIFFERENT process that can be queried
                // the moment this returns, and apply() only guarantees the in-memory value.
                runCatching {
                    prefs.edit().putBoolean(shareKey, on).commit()
                }
                if (!on) {
                    // Off has to mean off. Leaving the per-app grants behind would keep whoever
                    // already asked reading the library from a switch the user just turned off.
                    com.armsx2.data.library.RecentGamesAccess.revokeAll(prefs)
                }
                // Either direction is the user revisiting the decision, so earlier refusals stop
                // counting: a companion that was told no once can ask again.
                com.armsx2.data.library.RecentGamesAccess.clearDeclined(prefs)
            }
        }

        if (!com.armsx2.BuildConfig.LINUX) ToggleRow(
            label = str("app.batteryWarnings"),
            value = com.armsx2.BatteryWatcher.enabled.value,
            description = str("app.batteryWarnings.desc"),
            onChange = { com.armsx2.BatteryWatcher.set(it) },
        )
        if (!com.armsx2.BuildConfig.LINUX) ToggleRow(
            label = str("app.heatWarnings"),
            value = com.armsx2.BatteryWatcher.heatEnabled.value,
            description = str("app.heatWarnings.desc"),
            onChange = { com.armsx2.BatteryWatcher.setHeat(it) },
        )

        // How the regular UI looks: PS2 Mode draws the console's own screens, so its lists leave this out.
        if (libraryMode && !com.armsx2.BuildConfig.LINUX) RegularUiOnly {
            ToggleRow(
                label = str("app.libraryMusic"),
                value = com.armsx2.LibraryMusic.enabled.value,
                description = str("app.libraryMusic.desc"),
                onChange = { com.armsx2.LibraryMusic.set(appContext, it) },
            )
            if (com.armsx2.LibraryMusic.enabled.value) {
                IntSliderRow(
                    label = str("app.libraryMusic.volume"),
                    value = com.armsx2.LibraryMusic.volumePercent.value,
                    min = 0,
                    max = 100,
                    valueFormatter = { "$it%" },
                    onChange = { com.armsx2.LibraryMusic.setVolume(it) },
                )
                // Custom track: plays a file the user picked from their own device. The app never
                // ships or redistributes it — same model as importing a texture pack or skin.
                val musicPicker = rememberLauncherForActivityResult(
                    ActivityResultContracts.OpenDocument()
                ) { uri ->
                    if (uri != null) {
                        val name = androidx.documentfile.provider.DocumentFile
                            .fromSingleUri(appContext, uri)?.name ?: "Custom track"
                        com.armsx2.LibraryMusic.setCustomTrack(appContext, uri, name)
                    }
                }
                val custom = com.armsx2.LibraryMusic.customName.value
                Text(
                    if (custom != null) str("app.libraryMusic.current").format(custom)
                    else str("app.libraryMusic.default"),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(start = 4.dp, top = 2.dp),
                )
                Row(
                    Modifier.fillMaxWidth().padding(top = 4.dp),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    val pick = { musicPicker.launch(arrayOf("audio/*")) }
                    OutlinedButton(
                        onClick = pick,
                        modifier = Modifier.controllerFocusable("app.libraryMusic.choose", onConfirm = pick),
                    ) { Text(str("app.libraryMusic.choose")) }
                    if (custom != null) {
                        val reset = { com.armsx2.LibraryMusic.clearCustomTrack(appContext) }
                        OutlinedButton(
                            onClick = reset,
                            modifier = Modifier.controllerFocusable("app.libraryMusic.reset", onConfirm = reset),
                        ) { Text(str("app.libraryMusic.reset")) }
                    }
                }
            }
        }

        // In-game pause music. Separate track and separate toggle from the library's: the pause
        // menu was silent, and people sit in it browsing settings mid-game. Off by default —
        // audio starting when you open a menu is startling if you didn't ask for it.
        if (!com.armsx2.BuildConfig.LINUX) ToggleRow(
            label = str("app.pauseMusic"),
            value = com.armsx2.PauseMusic.enabled.value,
            description = str("app.pauseMusic.desc"),
            onChange = { com.armsx2.PauseMusic.set(appContext, it) },
        )
        if (com.armsx2.PauseMusic.enabled.value) {
            IntSliderRow(
                label = str("app.pauseMusic.volume"),
                value = com.armsx2.PauseMusic.volumePercent.value,
                min = 0,
                max = 100,
                valueFormatter = { "$it%" },
                onChange = { com.armsx2.PauseMusic.setVolume(it) },
            )
            val pausePicker = rememberLauncherForActivityResult(
                ActivityResultContracts.OpenDocument()
            ) { uri ->
                if (uri != null) {
                    val name = androidx.documentfile.provider.DocumentFile
                        .fromSingleUri(appContext, uri)?.name ?: "Custom track"
                    com.armsx2.PauseMusic.setCustomTrack(appContext, uri, name)
                }
            }
            val pauseCustom = com.armsx2.PauseMusic.customName.value
            Text(
                if (pauseCustom != null) str("app.pauseMusic.current").format(pauseCustom)
                else str("app.pauseMusic.default"),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(start = 4.dp, top = 2.dp),
            )
            Row(
                Modifier.fillMaxWidth().padding(top = 4.dp),
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                val pickPause = { pausePicker.launch(arrayOf("audio/*")) }
                OutlinedButton(
                    onClick = pickPause,
                    modifier = Modifier.controllerFocusable("app.pauseMusic.choose", onConfirm = pickPause),
                ) { Text(str("app.pauseMusic.choose")) }
                if (pauseCustom != null) {
                    val resetPause = { com.armsx2.PauseMusic.clearCustomTrack(appContext) }
                    OutlinedButton(
                        onClick = resetPause,
                        modifier = Modifier.controllerFocusable("app.pauseMusic.reset", onConfirm = resetPause),
                    ) { Text(str("app.pauseMusic.reset")) }
                }
            }
        }

        if (libraryMode && !com.armsx2.BuildConfig.LINUX) {
            // Menu sound effects. User-provided like the custom track above — the app ships no sounds;
            // the user imports a folder of named clips (select/back/menu/toggle_on/toggle_off/reset/
            // slider). Opt-in (off by default) since there are no bundled defaults to fall back on.
            ToggleRow(
                label = str("app.menuSfx"),
                value = com.armsx2.MenuSfx.enabled.value,
                description = str("app.menuSfx.desc"),
                onChange = { com.armsx2.MenuSfx.set(appContext, it) },
            )
            if (com.armsx2.MenuSfx.enabled.value) {
                IntSliderRow(
                    label = str("app.menuSfx.volume"),
                    value = com.armsx2.MenuSfx.volumePercent.value,
                    min = 0,
                    max = 100,
                    valueFormatter = { "$it%" },
                    onChange = { com.armsx2.MenuSfx.setVolume(it) },
                )
                val sfxPicker = rememberLauncherForActivityResult(
                    ActivityResultContracts.OpenDocumentTree()
                ) { uri ->
                    if (uri != null) {
                        val n = com.armsx2.MenuSfx.importFromTree(appContext, uri)
                        com.armsx2.ui.ps2.ps2Toast(
                            appContext,
                            if (n > 0) I18n.get("app.menuSfx.imported").format(n)
                            else I18n.get("app.menuSfx.importNone"),
                            long = true,
                        )
                    }
                }
                val pack = com.armsx2.MenuSfx.packName.value
                Text(
                    if (pack != null) str("app.menuSfx.current").format(pack) else str("app.menuSfx.none"),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(start = 4.dp, top = 2.dp),
                )
                Text(
                    str("app.menuSfx.hint"),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(start = 4.dp, top = 2.dp),
                )
                Row(
                    Modifier.fillMaxWidth().padding(top = 4.dp),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    val pick = { sfxPicker.launch(null) }
                    OutlinedButton(
                        onClick = pick,
                        modifier = Modifier.controllerFocusable("app.menuSfx.choose", onConfirm = pick),
                    ) { Text(str("app.menuSfx.choose")) }
                    if (pack != null) {
                        val clear = { com.armsx2.MenuSfx.clear(appContext) }
                        OutlinedButton(
                            onClick = clear,
                            modifier = Modifier.controllerFocusable("app.menuSfx.reset", onConfirm = clear),
                        ) { Text(str("app.menuSfx.reset")) }
                    }
                }
            }

        }

        // How the regular UI looks: PS2 Mode draws the console's own screens, so its lists leave this out.
        if (libraryMode) RegularUiOnly {
            SegmentedRow(
                label = str("app.toolbarPosition"),
                options = listOf(str("app.toolbarPosition.top"), str("app.toolbarPosition.bottom")),
                selectedIndex = if (ToolbarPositionPreferences.atBottom.value) 1 else 0,
                onChange = { ToolbarPositionPreferences.set(it == 1) },
            )
        }

        if (libraryMode && !com.armsx2.BuildConfig.LINUX) {
            // Launcher/library rotation — independent of the per-game renderer rotation (Renderer tab).
            SegmentedRow(
                label = str("app.launcherRotation"),
                options = listOf(
                    str("app.launcherRotation.device"),
                    str("app.launcherRotation.landscape"),
                    str("app.launcherRotation.portrait"),
                    str("app.launcherRotation.auto"),
                ),
                selectedIndex = LauncherOrientationPreferences.mode.value.coerceIn(0, 3),
                description = str("app.launcherRotation.desc"),
                onChange = {
                    LauncherOrientationPreferences.set(it)
                    MainActivityRuntime.instance?.applyEmulationOrientation()  // live-apply (no game running)
                },
            )

        }

        AndroidOnly {
            remember { com.armsx2.ui.home.LibraryKeyboard.refreshUseSystemIme() }
            ToggleRow(
                label = str("app.keyboard.systemIme"),
                value = com.armsx2.ui.home.LibraryKeyboard.useSystemIme.value,
                description = str("app.keyboard.systemIme.desc"),
                onChange = com.armsx2.ui.home.LibraryKeyboard::setUseSystemIme,
            )
        }

        // How the regular UI looks: PS2 Mode draws the console's own screens, so its lists leave this out.
        if (libraryMode) RegularUiOnly {
            ToggleRow(
                label = str("app.library.recents"),
                value = LibraryChromePreferences.showRecents.value,
                description = str("app.library.recents.desc"),
                onChange = LibraryChromePreferences::setShowRecents,
            )

            // Moved off the library overflow menu, where it was the odd one out: every other
            // library-appearance preference already lives here beside cover size and opacity.


            IntSliderRow(
                label = str("app.library.coverSize"),
                value = (com.armsx2.ui.UiScale.coverScale.value * 100f).toInt().coerceIn(75, 250),
                min = 75,
                max = 250,
                valueFormatter = { "$it%" },
                onChange = { com.armsx2.ui.UiScale.setCoverScale(it / 100f) },
            )

            IntSliderRow(
                label = str("app.library.opacity"),
                value = LibraryChromePreferences.libraryOpacity.value,
                min = 20,
                max = 100,
                valueFormatter = { "$it%" },
                onChange = LibraryChromePreferences::setLibraryOpacity,
            )
        }

        if (libraryMode) CollapsibleSection(str("library.maintenance")) { ClearCacheRow() }
    }
}

@Composable
private fun LibraryBackgroundRows() {
    val appContext = LocalContext.current
    LaunchedEffect(Unit) { LibraryBackground.ensureLoaded() }
    val backgroundType = LibraryBackground.selectedType()
    val picker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { picked ->
        if (picked != null && !LibraryBackground.set(appContext, picked)) {
            com.armsx2.ui.ps2.ps2Toast(appContext, I18n.get("library.backgroundUnreadable"), long = true)
        }
    }
    SegmentedGridRow(
        label = str("library.backgroundType"),
        options = listOf(str("library.backgroundDefault"), str("library.backgroundImage"),
            str("library.backgroundSolid"), str("library.backgroundSimple")) + (0..6).map(LibraryBackground::saverName),
        selectedIndex = backgroundType,
        columns = 4,
        onChange = { type ->
            if (type == 1) {
                val remembered = LibraryBackground.savedImageUri.value
                if (remembered == null || !LibraryBackground.set(appContext, android.net.Uri.parse(remembered))) {
                    picker.launch(arrayOf("image/*"))
                }
            } else LibraryBackground.selectType(type)
        },
    )
    if (backgroundType == 1) {
        DescribedActionRow("library.background.choose", str("games.background.choose"), str("library.backgroundImageDescription")) {
            picker.launch(arrayOf("image/*"))
        }
        DescribedActionRow("library.background.clear", str("games.background.clear"), str("library.backgroundDefault")) {
            LibraryBackground.clearImage()
        }
    }
    if (backgroundType >= 4) {
        val kind = backgroundType - 4
        if (kind == 0) {
            // Values are Flurry's own preset enum; -1 is "insane" upstream and 99 is this
            // port's "pick one each time", so the list is not an index range.
            val presetValues = listOf(99, 0, 1, 2, 3, 4, 5, -1)
            SegmentedGridRow(
                label = str("library.backgroundPreset"),
                options = listOf(
                    str("app.bg.flurry.random"), "Water", "Fire", "Psychedelic",
                    "RGB", "Binary", "Classic", "Insane",
                ),
                selectedIndex = presetValues
                    .indexOf(com.armsx2.ui.home.LibraryBackground.flurryPreset.value)
                    .coerceAtLeast(0),
                columns = 4,
                onChange = {
                    com.armsx2.ui.home.LibraryBackground.setFlurryPreset(presetValues[it])
                },
            )
        } else if (kind != 4 && kind != 6) {
            // Hyperspace and Skyrocket ship no presets upstream, so they show no picker.
            // Six presets plus this port's 99 for "pick one each time", so not an index
            // range. Flux and SolarWinds ship their own named defaults; Plasma had none
            // upstream, so those are built from the settings its config dialog exposed.
            val rssValues = listOf(99, 1, 2, 3, 4, 5, 6)
            val names = when (kind) {
                1 -> listOf("Regular", "Hypnotic", "Insane", "Sparklers", "Paradigm", "Galactic")
                2 -> listOf("Classic", "Tight", "Wide", "Fast", "Slow drift", "Coarse")
                5 -> listOf("Regular", "Chainmail", "Brass Mesh", "Computer", "Slick", "Tasty")
                else -> listOf("Regular", "Cosmic Strings", "Cold Pricklies", "Space Fur", "Jiggly", "Undertow")
            }
            SegmentedGridRow(
                label = str("library.backgroundPreset"),
                options = listOf(str("app.bg.flurry.random")) + names,
                selectedIndex = rssValues
                    .indexOf(com.armsx2.ui.home.LibraryBackground.rssPreset.value)
                    .coerceAtLeast(0),
                columns = 4,
                onChange = {
                    com.armsx2.ui.home.LibraryBackground.setRssPreset(rssValues[it])
                },
            )
        }
    }
    if (backgroundType == 0 || backgroundType == 2 || backgroundType == 3) {
        SegmentedRow(
            label = str("app.bgColor"),
            options = listOf(str("library.colorFixed"), str("library.colorCycle")),
            selectedIndex = if (LibraryBackgroundColorPreferences.rgbCycle.value) 1 else 0,
            description = str("app.bgColor.rgb.desc"),
            onChange = { LibraryBackgroundColorPreferences.setRgbCycle(it == 1) },
        )
        if (!LibraryBackgroundColorPreferences.rgbCycle.value) {
            val customized = LibraryBackgroundColorPreferences.color.value != 0
            val argb = if (customized) LibraryBackgroundColorPreferences.color.value
                       else LibraryBackgroundColorPreferences.DefaultDisplayColor
            val r = android.graphics.Color.red(argb)
            val g = android.graphics.Color.green(argb)
            val b = android.graphics.Color.blue(argb)
            // Custom-slider mode: open when a non-preset colour is active, or the user taps "Custom".
            val customOpen = remember {
                mutableStateOf(customized && LibraryBackgroundColorPreferences.PRESETS.none { it == argb })
            }
            // Quick-pick presets (XMB palette) + a "Custom" chip that reveals the RGB sliders — the
            // same shape as the theme colour picker. The active swatch (or Custom) is ringed.
            Spacer(Modifier.height(9.dp))
            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(7.dp),
                verticalArrangement = Arrangement.spacedBy(7.dp),
            ) {
                LibraryBackgroundColorPreferences.PRESETS.forEach { preset ->
                    val selected = !customOpen.value && preset == argb
                    val pick = { customOpen.value = false; LibraryBackgroundColorPreferences.set(preset) }
                    Surface(
                        onClick = pick,
                        modifier = Modifier.size(34.dp)
                            .controllerFocusable("app.bgColor.preset.$preset", RoundedCornerShape(9.dp), onConfirm = pick),
                        shape = RoundedCornerShape(9.dp),
                        color = Color(preset),
                        border = BorderStroke(
                            if (selected) 3.dp else 1.dp,
                            if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outline,
                        ),
                    ) {}
                }
                val pickCustom = {
                    customOpen.value = true
                    if (!customized) LibraryBackgroundColorPreferences.set(LibraryBackgroundColorPreferences.DefaultDisplayColor)
                }
                ChoiceChip(str("app.theme.custom"), customOpen.value, "app.bgColor.custom", onClick = pickCustom)
            }
            // Preview + RGB sliders only in Custom mode (mirrors the theme colour picker).
            if (customOpen.value) {
                Spacer(Modifier.height(8.dp))
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Surface(
                        modifier = Modifier.size(width = 66.dp, height = 34.dp),
                        shape = RoundedCornerShape(9.dp),
                        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline),
                    ) {
                        Box(
                            Modifier.fillMaxSize().background(
                                Brush.verticalGradient(
                                    listOf(
                                        Color(r * 0.20f / 255f, g * 0.20f / 255f, b * 0.20f / 255f, 1f),
                                        Color(argb),
                                    )
                                )
                            )
                        )
                    }
                    Spacer(Modifier.width(10.dp))
                    Text(
                        String.format("#%06X", 0xFFFFFF and argb),
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
                listOf(
                    Triple("app.theme.custom.r", 16, r),
                    Triple("app.theme.custom.g", 8, g),
                    Triple("app.theme.custom.b", 0, b),
                ).forEach { (labelKey, shift, value) ->
                    IntSliderRow(
                        label = str(labelKey),
                        value = value,
                        min = 0,
                        max = 255,
                        onChange = { channel ->
                            val cleared = argb and (0xFF shl shift).inv()
                            LibraryBackgroundColorPreferences.set(cleared or (channel shl shift) or (0xFF shl 24))
                        },
                    )
                }
            }
            if (customized) {
                Spacer(Modifier.height(4.dp))
                val reset = {
                    customOpen.value = false
                    LibraryBackgroundColorPreferences.reset()
                }
                OutlinedButton(
                    onClick = reset,
                    modifier = Modifier.controllerFocusable("app.bgColor.reset", onConfirm = reset),
                ) { Text(str("action.reset")) }
            }
        }
    }
}

@Composable
private fun LibraryBarColourRows() {
    // Colour of the BAR itself (the rounded header pill), as opposed to the animated
    // backdrop the rest of this section controls. Requested because the background picker
    // is labelled "Library Bar Color" but recolours the background — so there was no way to
    // colour the actual bar. "Default" hands it back to the theme.
    run {
        val barArgb = com.armsx2.ui.theme.LibraryChromePreferences.barColor.value
        Spacer(Modifier.height(10.dp))
        Text(str("app.barColor"), style = MaterialTheme.typography.titleMedium)
        Text(
            str("app.barColor.desc"),
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        Spacer(Modifier.height(8.dp))
        FlowRow(
            horizontalArrangement = Arrangement.spacedBy(7.dp),
            verticalArrangement = Arrangement.spacedBy(7.dp),
        ) {
            val clearBar = { com.armsx2.ui.theme.LibraryChromePreferences.setBarColor(0) }
            ChoiceChip(str("app.barColor.default"), barArgb == 0, "app.barColor.default", onClick = clearBar)
            com.armsx2.ui.theme.LibraryChromePreferences.BAR_PRESETS.forEach { preset ->
                val pick = { com.armsx2.ui.theme.LibraryChromePreferences.setBarColor(preset) }
                val selected = barArgb == preset
                Surface(
                    onClick = pick,
                    modifier = Modifier.size(34.dp)
                        .controllerFocusable("app.barColor.$preset", RoundedCornerShape(9.dp), onConfirm = pick),
                    shape = RoundedCornerShape(9.dp),
                    color = Color(preset),
                    border = BorderStroke(
                        if (selected) 3.dp else 1.dp,
                        if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outline,
                    ),
                ) {}
            }
        }
    }
}

/** Clear cached, regenerable data: compiled shader/pipeline caches (Vulkan + GL), compiled
 *  VU programs and the cover-art image cache. All of it rebuilds automatically, so this only
 *  frees space and forces a clean rebuild — handy after a driver change or if a cache looks
 *  corrupt. */
@Composable
private fun ClearCacheRow() {
    val context = LocalContext.current
    var status by remember { mutableStateOf("") }
    var busy by remember { mutableStateOf(false) }
    val scope = rememberCoroutineScope()
    val clear: () -> Unit = {
        if (!busy) {
            if (!MainActivityRuntime.beginDataRootChange()) {
                status = I18n.get("library.stopGameFirst")
                com.armsx2.ui.ps2.ps2Toast(context, status, long = true)
            } else {
                busy = true
                scope.launch(start = kotlinx.coroutines.CoroutineStart.UNDISPATCHED) {
                    try {
                        status = withContext(Dispatchers.IO) { clearAppCaches(context) }
                        com.armsx2.ui.ps2.ps2Toast(context, status, long = false)
                    } finally {
                        MainActivityRuntime.endDataRootChange()
                        busy = false
                    }
                }
            }
        }
    }
    Surface(
        onClick = clear,
        enabled = !busy,
        modifier = Modifier.fillMaxWidth()
            .controllerFocusable("app.clearCache", RoundedCornerShape(20.dp), onConfirm = clear),
        shape = RoundedCornerShape(20.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.72f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.46f)),
    ) {
        Row(
            modifier = Modifier.fillMaxWidth().padding(horizontal = 14.dp, vertical = 12.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Surface(
                modifier = Modifier.size(46.dp),
                shape = RoundedCornerShape(14.dp),
                color = MaterialTheme.colorScheme.primaryContainer,
            ) {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.Center) {
                    Text("🧹", fontSize = 21.sp)
                }
            }
            Spacer(Modifier.width(12.dp))
            Column(Modifier.weight(1f)) {
                Text(str("app.clearCache"), style = MaterialTheme.typography.titleMedium)
                Text(
                    status.ifEmpty { str("app.clearCache.desc") },
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }
    }
}

/** Export / import everything a reinstall would destroy: save states, memory cards, artwork,
 *  per-game settings, controller profiles, patches and every preference. ROMs and BIOS are left
 *  out — those live outside the app and survive on their own. See [com.armsx2.BackupManager]. */
@Composable
private fun BackupRestoreRows() {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var busy by remember { mutableStateOf(false) }
    var status by remember { mutableStateOf("") }

    // Both directions run on IO: a full data root is tens to hundreds of MB and would jank (or ANR)
    // on the main thread. `busy` blocks a second tap while one is in flight.
    val exporter = rememberLauncherForActivityResult(
        ActivityResultContracts.CreateDocument("application/zip")
    ) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        if (!MainActivityRuntime.beginDataRootChange()) {
            status = I18n.get("library.stopGameFirst")
            return@rememberLauncherForActivityResult
        }
        busy = true
        status = I18n.get("app.backup.working")
        scope.launch(start = kotlinx.coroutines.CoroutineStart.UNDISPATCHED) {
            try {
                val r = withContext(Dispatchers.IO) {
                    runCatching {
                        context.contentResolver.openOutputStream(uri)?.use {
                            com.armsx2.BackupManager.export(context, it)
                        } ?: com.armsx2.BackupManager.BackupResult(false, "could not open destination")
                    }.getOrElse { com.armsx2.BackupManager.BackupResult(false, it.message ?: "failed") }
                }
                status = if (r.ok) I18n.get("app.backup.exported").replace("%s", r.detail)
                         else I18n.get("app.backup.failed").replace("%s", r.detail)
                com.armsx2.ui.ps2.ps2Toast(context, status, long = true)
            } finally {
                MainActivityRuntime.endDataRootChange()
                busy = false
            }
        }
    }
    var staged by remember { mutableStateOf<com.armsx2.BackupManager.StagedRestore?>(null) }
    val disposed = remember { java.util.concurrent.atomic.AtomicBoolean(false) }
    DisposableEffect(Unit) {
        disposed.set(false)
        onDispose { disposed.set(true); staged?.close() }
    }
    val importer = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        if (MainActivityRuntime.eState.value != EmuState.STOPPED) {
            status = I18n.get("library.stopGameFirst")
            return@rememberLauncherForActivityResult
        }
        busy = true
        status = I18n.get("app.backup.working")
        scope.launch {
            withContext(NonCancellable) {
                val result = withContext(Dispatchers.IO) {
                    runCatching {
                        context.contentResolver.openInputStream(uri)?.use {
                            com.armsx2.BackupManager.stageRestore(context, it)
                        } ?: error("Cannot open backup")
                    }
                }
                busy = false
                result.fold(
                    onSuccess = { if (disposed.get()) it.close() else staged = it },
                    onFailure = { status = I18n.get("app.backup.failed").replace("%s", it.message.orEmpty()) },
                )
            }
        }
    }
    staged?.let { prepared ->
        com.armsx2.ui.common.ConfirmOverlay(
            title = str("library.restoreConfirmTitle"),
            message = str("library.restoreConfirmLocalBody").format(prepared.fileCount),
            confirmLabel = str("action.import"),
            destructive = true,
            idPrefix = "backup-restore",
            onDismiss = { staged = null; prepared.close() },
            onConfirm = {
                staged = null
                if (!MainActivityRuntime.beginDataRootChange()) {
                    prepared.close()
                    status = I18n.get("library.stopGameFirst")
                } else {
                    busy = true
                    status = I18n.get("app.backup.working")
                    scope.launch(start = kotlinx.coroutines.CoroutineStart.UNDISPATCHED) {
                        try {
                            withContext(NonCancellable) {
                                val result = withContext(Dispatchers.IO) {
                                    com.armsx2.BackupManager.installRestoreReserved(context, prepared)
                                }
                                status = if (result.ok) I18n.get("app.backup.imported").replace("%s", result.detail)
                                    else I18n.get("app.backup.failed").replace("%s", result.detail)
                                com.armsx2.ui.ps2.ps2Toast(context, status, long = true)
                                if (result.ok) MainActivityRuntime.restartApp(context)
                            }
                        } finally {
                            MainActivityRuntime.endDataRootChange()
                            busy = false
                        }
                    }
                }
            },
        )
    }

    val doExport = { if (!busy) exporter.launch(com.armsx2.BackupManager.suggestedName(context)) }
    val stopped = MainActivityRuntime.eState.value == EmuState.STOPPED
    val doImport = {
        if (!busy && staged == null) {
            if (MainActivityRuntime.eState.value == EmuState.STOPPED)
                importer.launch(arrayOf("application/zip", "application/octet-stream"))
            else status = I18n.get("library.stopGameFirst")
        }
    }

    BackupActionRow("💾", "app.backup.export", "app.backup.export.desc", status, busy, doExport)
    BackupActionRow("📥", "app.backup.import", "app.backup.import.desc", if (stopped) "" else str("library.stopGameFirst"), busy || staged != null, doImport)
    GameSettingsTransferRows(busy || staged != null, gameKey = null)

    // Factory reset. Sits with Backup/Restore because Export is the thing to do first — the
    // prompt says so. Routed through GlobalConfirm rather than a local overlay: this row is
    // inside a scrolling tab, so a scrim drawn here would clip to the row's bounds.
    val doReset = {
        if (!busy && staged == null && MainActivityRuntime.eState.value == EmuState.STOPPED) {
            com.armsx2.ui.common.GlobalConfirm.ask(
                title = I18n.get("app.reset.title"),
                message = I18n.get("library.resetDescription"),
                confirmLabel = I18n.get("app.reset.confirm"),
                destructive = true,
            ) {
                if (MainActivityRuntime.beginDataRootChange()) {
                    try {
                        MainActivityRuntime.resetAppToDefaults(context)
                    } finally {
                        MainActivityRuntime.endDataRootChange()
                    }
                } else com.armsx2.ui.ps2.ps2Toast(context, I18n.get("library.stopGameFirst"), long = true)
            }
        }
    }
    BackupActionRow("♻️", "app.reset", "app.reset.desc", if (stopped) "" else str("library.stopGameFirst"), busy || staged != null || !stopped, doReset)
}

/** Every game's own settings to and from one file, to carry them into another install, such as a
 *  nightly beside a stable build. The backup above restores this same install. See
 *  [com.armsx2.config.GameSettingsTransfer]. */
@Composable
internal fun GameSettingsTransferRows(backupBusy: Boolean = false, gameKey: String? = null) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var busy by remember { mutableStateOf(false) }
    // While asking how much to export: the number of games with their own settings.
    var exportAsk by remember { mutableStateOf<Int?>(null) }
    var exportGlobal by remember { mutableStateOf(false) }
    var exportOnly by remember { mutableStateOf<String?>(null) }
    var importOnly by remember { mutableStateOf<String?>(null) }
    var importAsk by remember { mutableStateOf(false) }
    var plan by remember { mutableStateOf<com.armsx2.config.GameSettingsTransfer.Plan?>(null) }
    val failed = { e: Throwable -> I18n.get("app.gameSettings.failed").replace("%s", e.message ?: e.javaClass.simpleName) }

    val exporter = rememberLauncherForActivityResult(
        ActivityResultContracts.CreateDocument("application/json")
    ) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        busy = true
        val withGlobal = exportGlobal
        val only = exportOnly
        scope.launch(Dispatchers.IO) {
            val message = runCatching {
                val games = context.contentResolver.openOutputStream(uri)?.use {
                    com.armsx2.GameSettingsFiles.export(context, it, withGlobal, only)
                } ?: error("could not open the file")
                I18n.get("app.gameSettings.exported").replace("%d", games.toString())
            }.getOrElse(failed)
            withContext(Dispatchers.Main) {
                busy = false
                com.armsx2.ui.ps2.ps2Toast(context, message, long = true)
            }
        }
    }
    val importer = rememberLauncherForActivityResult(
        ActivityResultContracts.OpenDocument()
    ) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        busy = true
        val only = importOnly
        scope.launch(Dispatchers.IO) {
            val reading = runCatching { com.armsx2.GameSettingsFiles.read(context, uri, only) }
            withContext(Dispatchers.Main) {
                busy = false
                reading.fold(
                    onSuccess = { r ->
                        r.plan?.let { plan = it }
                        r.problem?.let { com.armsx2.ui.ps2.ps2Toast(context, I18n.get(it.messageKey), long = true) }
                    },
                    onFailure = { com.armsx2.ui.ps2.ps2Toast(context, failed(it), long = true) },
                )
            }
        }
    }

    val idle = !busy && !backupBusy
    val doExport = {
        if (idle) {
            exportAsk = com.armsx2.GameSettingsFiles.gamesWithSettings()
        }
    }
    val doImport = {
        if (idle) {
            if (gameKey != null) importAsk = true
            else {
                importOnly = null
                importer.launch(arrayOf("application/json", "application/zip", "*/*"))
            }
        }
    }
    if (importAsk) {
        com.armsx2.ui.common.ChoiceOverlay(
            title = str("app.gameSettings.import"),
            message = str("library.importScope"),
            choices = listOf(
                str("action.cancel") to { importAsk = false },
                str("library.thisGame") to {
                    importAsk = false
                    importOnly = gameKey
                    importer.launch(arrayOf("application/json", "application/zip", "*/*"))
                },
                str("library.gamesFromFile") to {
                    importAsk = false
                    importOnly = null
                    importer.launch(arrayOf("application/json", "application/zip", "*/*"))
                },
            ),
            onDismiss = { importAsk = false },
            idPrefix = "gameSettingsImportScope",
            focus = 1,
            primary = 1,
        )
    }
    BackupActionRow("📤", "app.gameSettings.export", "app.gameSettings.export.desc", "", !idle, doExport)
    BackupActionRow("🎮", "app.gameSettings.import", "app.gameSettings.import.desc", "", !idle, doImport)

    exportAsk?.let { games ->
        val save = { withGlobal: Boolean, only: String? ->
            exportAsk = null
            exportGlobal = withGlobal
            exportOnly = only
            exporter.launch(com.armsx2.GameSettingsFiles.suggestedName())
        }
        com.armsx2.ui.common.ChoiceOverlay(
            title = str("app.gameSettings.export"),
            message = if (gameKey == null) str("app.gameSettings.exportMessage").replace("%d", games.toString())
                else str("library.exportGameScope").format(gameKey, games),
            choices = buildList {
                add(str("action.cancel") to { exportAsk = null })
                if (gameKey != null) add(str("library.thisGame") to { save(false, gameKey) })
                if (games > 0) add(str("app.gameSettings.gamesOnly") to { save(false, null) })
                add(str("app.gameSettings.withGlobal") to { save(true, null) })
            },
            onDismiss = { exportAsk = null },
            idPrefix = "gameSettingsExport",
            focus = 1,
            primary = 1,
        )
    }

    plan?.let { p ->
        val message = buildString {
            append(com.armsx2.config.GameSettingsTransfer.describe(p, I18n::get, single = importOnly != null))
            if (p.applied.isNotEmpty()) {
                append("\n\n")
                append(I18n.get("library.importDestinations"))
                p.applied.forEach { entry ->
                    append("\n• ")
                    append(entry.title)
                    if (entry.key != null && entry.key != entry.title) append(" (${entry.key})")
                }
            }
            if (MainActivityRuntime.eState.value != EmuState.STOPPED) {
                append("\n\n")
                append(I18n.get("library.importNextBoot"))
            }
        }
        val run = { withGlobal: Boolean ->
            plan = null
            busy = true
            scope.launch(Dispatchers.IO) {
                val result = runCatching { com.armsx2.GameSettingsFiles.apply(p, withGlobal) }
                withContext(Dispatchers.Main) {
                    busy = false
                    if (result.isSuccess) com.armsx2.GameSettingsFiles.refreshShownSettings(p, withGlobal)
                    com.armsx2.ui.ps2.ps2Toast(context, result.fold({ I18n.get("app.gameSettings.imported") }, failed), long = true)
                }
            }
            Unit
        }
        val choices = buildList<Pair<String, () -> Unit>> {
            add(str("action.cancel") to { plan = null })
            if (p.applied.isNotEmpty()) {
                val label = if (importOnly != null) str("action.import") else str("app.gameSettings.gamesOnly")
                add(label to { run(false) })
            }
            if (p.global != null) add(str("app.gameSettings.withGlobal") to { run(true) })
        }
        com.armsx2.ui.common.ChoiceOverlay(
            title = str("app.gameSettings.importTitle"),
            message = message,
            choices = choices,
            onDismiss = { plan = null },
            idPrefix = "gameSettingsImport",
            focus = 0,
            primary = if (choices.size > 1) 1 else 0,
        )
    }
}

@Composable
private fun BackupActionRow(
    emoji: String,
    labelKey: String,
    descKey: String,
    status: String,
    busy: Boolean,
    onClick: () -> Unit,
) {
    Surface(
        onClick = onClick,
        enabled = !busy,
        modifier = Modifier.fillMaxWidth()
            .controllerFocusable(labelKey, RoundedCornerShape(20.dp), onConfirm = { if (!busy) onClick() }),
        shape = RoundedCornerShape(20.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.72f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.46f)),
    ) {
        Row(
            modifier = Modifier.fillMaxWidth().padding(horizontal = 14.dp, vertical = 12.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Surface(
                modifier = Modifier.size(46.dp),
                shape = RoundedCornerShape(14.dp),
                color = MaterialTheme.colorScheme.primaryContainer,
            ) {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.Center) {
                    Text(emoji, fontSize = 21.sp)
                }
            }
            Spacer(Modifier.width(12.dp))
            Column(Modifier.weight(1f)) {
                Text(str(labelKey), style = MaterialTheme.typography.titleMedium)
                Text(
                    status.ifEmpty { str(descKey) },
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }
    }
}

/** Clears the caches and returns the line for the row and the toast. */
private fun clearAppCaches(context: android.content.Context): String {
    val cache = MainActivityRuntime.dataFolder(MainActivityRuntime.assetCopyRoot(context), "cache")
    val before = com.armsx2.AppCaches.bytesIn(cache)
    runCatching { kr.co.iefriends.pcsx2.NativeApp.clearShaderCache() }
    val shaders = before - com.armsx2.AppCaches.bytesIn(cache)
    val bytes = shaders + com.armsx2.AppCaches.clear(cache, context.cacheDir) + clearCovers(context)
    if (bytes <= 0L) return I18n.get("app.clearCache.empty")
    val mb = bytes / (1024.0 * 1024.0)
    return if (mb >= 0.1) I18n.get("app.clearCache.done").replace("%s", String.format("%.1f MB", mb))
        else I18n.get("app.clearCache.doneSmall")
}

/** Empties the image loader's cache of downloaded covers (Pasx2Application), which it holds open. Returns its size. */
@OptIn(coil.annotation.ExperimentalCoilApi::class)
private fun clearCovers(context: android.content.Context): Long = runCatching {
    coil.Coil.imageLoader(context).diskCache?.run { size.also { clear() } }
}.getOrNull() ?: 0L
