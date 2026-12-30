// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import com.armsx2.config.Settings
import com.armsx2.navigation.AppRoute
import com.armsx2.navigation.SettingsCategory
import com.armsx2.navigation.UiNavigator
import com.armsx2.ui.home.LibraryKeyboard
import com.armsx2.ui.settings.SettingsControllerNav
import com.armsx2.ui.settingshub.SETTINGS_SEARCH_INDEX
import com.armsx2.ui.settingshub.SettingsSearch
import com.armsx2.ui.settingshub.available
import com.armsx2.ui.settingshub.settingsDestinations
import java.io.File
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

class SettingsSearchTest {
    @Test
    fun controllerJumpsFromSearchToAutomaticMapping() {
        val root = Files.createTempDirectory("armsx2-search").toFile()
        File(root, "bios").mkdirs()
        File(root, "bios/scph39001.bin").writeBytes(ByteArray(4 * 1024 * 1024))
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        FakeCore.base["GameList/Paths"] = listOf(File(root, "games").apply { mkdirs() }.path)
        val host = FakeHost(root)
        try {
            host.onUi { UiNavigator.navigate(AppRoute.Settings(SettingsCategory.General)) }
            host.settle()
            assertTrue(host.onUi { SettingsControllerNav.selectById("settings.action.search") })
            host.press(host.confirm)
            host.onUi {
                LibraryKeyboard.close()
                SettingsSearch.setQuery("Automatic mapping")
            }
            host.settle()
            assertEquals("input.map", SettingsSearch.results.firstOrNull()?.focusId)
            host.press(host.confirm)
            host.settle()
            assertEquals("input.map", host.onUi { SettingsControllerNav.currentSelectedId() })
        } finally {
            host.exit()
        }
    }

    @Test
    fun searchTopicsMatchTheLinuxInputTabs() {
        for (game in listOf(false, true)) {
            val topics = settingsDestinations(game).filter {
                it.category in listOf(SettingsCategory.Controls, SettingsCategory.Hotkeys,
                    SettingsCategory.Skins, SettingsCategory.Underclocking)
            }
            val expected = if (game) setOf("hub.allControls") else setOf("hub.allControls", "tab.hotkeys")
            assertEquals(expected, topics.map { it.titleKey }.toSet())
        }
    }

    @Test
    fun searchSkipsAndroidOnlyRows() {
        val defaults = Settings()
        val shared = setOf("backend.graphicsApi.label", "renderer.landscapePosition.label", "audio.volume.label")
        val hidden = setOf("backend.gpuDriver.label", "backend.glDriver.label",
            "renderer.orientation.label", "renderer.portraitPosition.label",
            "audio.openSles.label", "audio.recordingCompatible.label", "underclock.open")
        for (renderer in listOf("auto", "vulkan", "opengl")) {
            val settings = defaults.copy(output = defaults.output.copy(renderer = renderer),
                graphics = defaults.graphics.copy(lsfgEnabled = true, lsfgModel = 1))
            for (stopped in listOf(true, false)) {
                val visible = SETTINGS_SEARCH_INDEX.filter {
                    (it.text in shared || it.text in hidden || it.text.startsWith("perf.lsfg.")) &&
                        it.available(settings, stopped)
                }
                assertEquals(shared, visible.map { it.text }.toSet(), "$renderer stopped=$stopped")
            }
        }
    }
}
