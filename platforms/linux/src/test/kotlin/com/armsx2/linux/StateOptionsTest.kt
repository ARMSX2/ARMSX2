// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import com.armsx2.config.Settings
import com.armsx2.navigation.AppRoute
import com.armsx2.navigation.SettingsCategory
import com.armsx2.navigation.UiNavigator
import com.armsx2.ui.settings.SettingsControllerNav
import java.io.File
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

class StateOptionsTest {
    @Test
    fun shutdownAndCompression() {
        val root = Files.createTempDirectory("armsx2-state-options").toFile()
        File(root, "bios").mkdirs()
        File(root, "bios/scph39001.bin").writeBytes(ByteArray(4 * 1024 * 1024))
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        FakeCore.base["GameList/Paths"] = listOf(File(root, "games").apply { mkdirs() }.path)
        val host = FakeHost(root)
        val before = FakeCore.base.toMap()
        host.onUi { UiNavigator.navigate(AppRoute.Settings(SettingsCategory.General)) }
        host.settle()
        fun choose(id: String) {
            assertTrue(host.onUi { SettingsControllerNav.selectById(id) }, "missing $id")
            host.settle()
            host.press(host.confirm)
        }
        choose("section.Save states")
        choose("toggle:Save state on shutdown")
        choose("toggle:Keep a backup when overwriting a state")
        choose("segmented:Compression level")
        choose("segmented:Compression method")
        val changed = mapOf("EmuCore/SaveStateOnShutdown" to listOf("true"), "EmuCore/BackupSavestate" to listOf("false"),
            "EmuCore/SavestateCompressionType" to listOf("0"), "EmuCore/SavestateCompressionRatio" to listOf("0"))
        assertEquals(before + changed, FakeCore.base.toMap())
        host.onUi {
            val original = Settings().readFromIni(before.mapValues { it.value.last() })
            val game = original.readFromIni(changed.mapValues { it.value.last() })
            val restored = Settings.merge(original, Settings.diff(original, game))
            val emitted = Settings.fromJson(restored.toJson()).emittedKeys()
            changed.forEach { (id, value) -> assertEquals(value.single(), emitted[id], id) }
        }
        host.exit()
    }
}
