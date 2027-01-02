// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.settingshub

import com.armsx2.navigation.SettingsCategory

internal data class SettingsDestination(
    val category: SettingsCategory,
    val titleKey: String,
    val sections: List<String> = emptyList(),
    val globalOnly: Boolean = false,
    val gameOnly: Boolean = false,
    val stoppedOnly: Boolean = false,
) {
    fun available(gameSpecific: Boolean, gameMetadataAvailable: Boolean = true): Boolean =
        (!globalOnly || !gameSpecific) && (!gameOnly || gameSpecific) &&
            (!gameSpecific || gameMetadataAvailable || category !in listOf(SettingsCategory.Info, SettingsCategory.Patches)) &&
            (!stoppedOnly || com.armsx2.runtime.MainActivityRuntime.eState.value == com.armsx2.EmuState.STOPPED)
}


private fun destination(
    category: SettingsCategory,
    title: String,
    vararg sections: String,
) = SettingsDestination(category, title, sections.toList())

private val destinations = listOf(
    SettingsDestination(SettingsCategory.General, "hub.app", globalOnly = true),
    SettingsDestination(SettingsCategory.General, "savestate.settings.advanced",
        sections = listOf("savestate.settings.advanced"), globalOnly = true),
    SettingsDestination(SettingsCategory.Advanced, "perf.fix.skipBios", listOf("perf.gamedbFixes.title"), stoppedOnly = true),
    SettingsDestination(SettingsCategory.Info, "tab.info", gameOnly = true),
    destination(SettingsCategory.Audio, "tab.audio"),
    destination(SettingsCategory.OnScreen, "tab.overlay"),
    destination(SettingsCategory.Patches, "patches.dialog.patchesAndCheats"),
    destination(SettingsCategory.Graphics, "hub.graphicsApi", "renderer.section.displayResolution"),
    destination(SettingsCategory.Graphics, "hub.textureQuality", "renderer.section.texturesFiltering"),
    destination(SettingsCategory.Graphics, "hub.output", "renderer.section.displayEffects"),
    destination(SettingsCategory.Graphics, "renderer.section.overlayArt", "renderer.section.overlayArt"),
    destination(SettingsCategory.Graphics, "hub.rendererDiagnostics", "renderer.section.blendingAdvanced"),
    destination(SettingsCategory.Performance, "speed.frameTiming", "perf.speedhacks.title", "speed.frameTiming"),
    destination(SettingsCategory.Graphics, "hub.screenOutput", "renderer.section.displayResolution"),
    destination(SettingsCategory.Graphics, "hub.allGraphics"),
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
    destination(SettingsCategory.Network, "hub.networkDiagnostics"),
    SettingsDestination(SettingsCategory.General, "hub.virtualHdd", listOf("pause.virtualHdd"), globalOnly = true, stoppedOnly = true),
)

internal fun settingsDestinations(gameSpecific: Boolean, gameMetadataAvailable: Boolean = true): List<SettingsDestination> =
    destinations.filter {
        if (com.armsx2.BuildConfig.LINUX) when (it.category) {
            // The Linux input tab supplies its own search entries for individual controls.
            SettingsCategory.Controls -> if (it.sections.isNotEmpty()) return@filter false
            SettingsCategory.Hotkeys -> if (gameSpecific) return@filter false
            SettingsCategory.Skins, SettingsCategory.Underclocking -> return@filter false
            else -> Unit
        }
        it.available(gameSpecific, gameMetadataAvailable)
    }
