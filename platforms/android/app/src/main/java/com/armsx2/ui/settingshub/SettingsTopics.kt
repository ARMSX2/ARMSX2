// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.settingshub

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.armsx2.i18n.str
import com.armsx2.navigation.SettingsCategory
import com.armsx2.ui.settings.CollapsibleSection
import com.armsx2.ui.settings.controllerFocusable

internal data class SettingsDestination(
    val category: SettingsCategory,
    val titleKey: String,
    val sections: List<String> = emptyList(),
    val globalOnly: Boolean = false,
    val gameOnly: Boolean = false,
    val stoppedOnly: Boolean = false,
) {
    val id: String get() = "settings.topic.${category.name}.$titleKey"
    fun available(gameSpecific: Boolean, gameMetadataAvailable: Boolean = true): Boolean =
        (!globalOnly || !gameSpecific) && (!gameOnly || gameSpecific) &&
            (!gameSpecific || gameMetadataAvailable || category !in listOf(SettingsCategory.Info, SettingsCategory.Patches)) &&
            (!stoppedOnly || com.armsx2.runtime.MainActivityRuntime.eState.value == com.armsx2.EmuState.STOPPED)
}

private data class SettingsTopic(val titleKey: String, val destinations: List<SettingsDestination>)

private fun destination(
    category: SettingsCategory,
    title: String,
    vararg sections: String,
) = SettingsDestination(category, title, sections.toList())

private val topics = listOf(
    SettingsTopic("hub.topic.game", listOf(
        SettingsDestination(SettingsCategory.General, "hub.app", globalOnly = true),
        SettingsDestination(SettingsCategory.General, "savestate.settings.advanced",
            sections = listOf("savestate.settings.advanced"), globalOnly = true),
        SettingsDestination(SettingsCategory.Advanced, "perf.fix.skipBios", listOf("perf.gamedbFixes.title"), stoppedOnly = true),
        SettingsDestination(SettingsCategory.Info, "tab.info", gameOnly = true),
        destination(SettingsCategory.Audio, "tab.audio"),
        destination(SettingsCategory.OnScreen, "tab.overlay"),
        destination(SettingsCategory.Patches, "patches.dialog.patchesAndCheats"),
    )),
    SettingsTopic("hub.topic.display", listOf(
        destination(SettingsCategory.Graphics, "hub.graphicsApi", "renderer.section.displayResolution"),
        destination(SettingsCategory.Graphics, "hub.textureQuality", "renderer.section.texturesFiltering"),
        destination(SettingsCategory.Graphics, "hub.output", "renderer.section.displayEffects"),
        destination(SettingsCategory.Graphics, "renderer.section.overlayArt", "renderer.section.overlayArt"),
        destination(SettingsCategory.Graphics, "hub.rendererDiagnostics", "renderer.section.blendingAdvanced"),
        destination(SettingsCategory.Performance, "speed.frameTiming", "perf.speedhacks.title", "speed.frameTiming"),
        destination(SettingsCategory.Graphics, "hub.screenOutput", "renderer.section.displayResolution"),
        destination(SettingsCategory.Graphics, "hub.allGraphics"),
    )),
    SettingsTopic("hub.topic.controls", listOf(
        destination(SettingsCategory.Controls, "hub.controllerMapping", "pad.section.buttonMapping"),
        destination(SettingsCategory.Controls, "pad.section.playerRumble", "pad.section.playerRumble"),
        destination(SettingsCategory.Controls, "pad.section.onScreenControls", "pad.section.onScreenControls"),
        destination(SettingsCategory.Controls, "pad.section.analogSticks", "pad.section.analogSticks"),
        destination(SettingsCategory.Controls, "pad.gyro.section", "pad.gyro.section"),
        destination(SettingsCategory.Controls, "pad.usb.section", "pad.usb.section"),
        destination(SettingsCategory.Controls, "pad.gesture.section", "pad.gesture.section"),
        destination(SettingsCategory.Controls, "pad.section.macros", "pad.section.macros"),
        destination(SettingsCategory.Hotkeys, "tab.hotkeys"),
        destination(SettingsCategory.Skins, "tab.skins"),
        destination(SettingsCategory.Controls, "hub.allControls"),
    )),
    SettingsTopic("hub.topic.speed", listOf(
        destination(SettingsCategory.Performance, "speed.emulationSpeed", "perf.speedhacks.title", "speed.emulationSpeed"),
        destination(SettingsCategory.Performance, "perf.advancedSpeedhacks.title", "perf.advancedSpeedhacks.title"),
        destination(SettingsCategory.Performance, "hub.rounding", "perf.speedhacks.title"),
        destination(SettingsCategory.Performance, "hub.allPerformance"),
        destination(SettingsCategory.Underclocking, "underclock.title"),
        destination(SettingsCategory.Advanced, "fixes.section.display", "fixes.section.display"),
        destination(SettingsCategory.Advanced, "fixes.section.upscaling", "fixes.section.upscaling"),
        destination(SettingsCategory.Advanced, "fixes.section.hardware", "fixes.section.hardware"),
        destination(SettingsCategory.Advanced, "fixes.section.software", "fixes.section.software"),
        destination(SettingsCategory.Advanced, "perf.gamedbFixes.title", "perf.gamedbFixes.title"),
        destination(SettingsCategory.Advanced, "tab.recompiler", "tab.recompiler"),
        destination(SettingsCategory.Advanced, "hub.clamping", "fixes.quick.clamping"),
        destination(SettingsCategory.Advanced, "fixes.section.memory", "fixes.section.memory"),
        destination(SettingsCategory.Advanced, "fixes.section.pine", "fixes.section.pine"),
        destination(SettingsCategory.Advanced, "hub.allFixes"),
    )),
    SettingsTopic("hub.topic.network", listOf(
        destination(SettingsCategory.Network, "hub.networkDiagnostics"),
        SettingsDestination(SettingsCategory.General, "hub.virtualHdd", listOf("pause.virtualHdd"), globalOnly = true, stoppedOnly = true),
    )),
)

internal fun settingsDestinations(gameSpecific: Boolean, gameMetadataAvailable: Boolean = true): List<SettingsDestination> =
    topics.flatMap { it.destinations }.filter { it.available(gameSpecific, gameMetadataAvailable) }

@Composable
internal fun SettingsTopics(
    gameSpecific: Boolean,
    gameMetadataAvailable: Boolean,
    onSelect: (SettingsDestination) -> Unit,
    onAchievements: () -> Unit,
) {
    Column(Modifier.fillMaxWidth().padding(horizontal = 8.dp)) {
        topics.forEach { topic ->
            CollapsibleSection(str(topic.titleKey), initiallyExpanded = true) {
                topic.destinations.filter { it.available(gameSpecific, gameMetadataAvailable) }.forEach { target ->
                    SettingsTopicRow(target.id, str(target.titleKey)) { onSelect(target) }
                }
                if (topic.titleKey == "hub.topic.network") {
                    SettingsTopicRow("settings.topic.achievements", str("ra.title"), onAchievements)
                }
            }
        }
    }
}

@Composable
private fun SettingsTopicRow(id: String, title: String, action: () -> Unit) {
    val shape = RoundedCornerShape(12.dp)
    Surface(
        onClick = action,
        modifier = Modifier.fillMaxWidth().padding(vertical = 3.dp)
            .controllerFocusable(id, shape, onConfirm = action),
        shape = shape,
        color = MaterialTheme.colorScheme.surfaceVariant,
    ) {
        Row(Modifier.padding(horizontal = 14.dp, vertical = 12.dp), verticalAlignment = Alignment.CenterVertically) {
            Text(title, modifier = Modifier.weight(1f), style = MaterialTheme.typography.titleMedium)
            Text("›", color = MaterialTheme.colorScheme.primary)
        }
    }
}
