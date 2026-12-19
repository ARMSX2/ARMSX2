// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.config

import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.IOException

class SettingsEditTest {
    @get:Rule val root = TemporaryFolder()

    @Test fun setupBeforeFolderSelectionDoesNotPreemptRecovery() {
        val prefs = FakeSharedPreferences()
        com.armsx2.runtime.MainActivityRuntime.prefs = prefs
        ConfigStore.saveSetupChoices(driver = "picked")
        ConfigStore.saveSetupChoices(autoTune = true)
        assertFalse(prefs.contains("config.global"))
        ConfigStore.saveGlobal(Settings())
        assertFalse(prefs.contains("config.global"))
        assertFalse(ConfigStore.canExport("A"))

        val mirror = root.newFile("settings.json")
        mirror.writeText("""{"global":{"eeCycleRate":-1},"games":{"A":{"eeCycleRate":1}}}""")
        val edit = prefs.edit()
        checkNotNull(ConfigStore.readMirror(mirror)).forEach { (key, value) -> edit.putString(key, value) }
        edit.putBoolean("config.migrated.folderReconcile", true).apply()
        ConfigStore.saveSetupChoices()
        val settings = ConfigStore.loadGlobal()
        assertEquals(-1, settings.cpu.eeCycleRate)
        assertEquals("picked", settings.output.customDriverId)
        assertTrue(settings.emuCore.autoTune)
        assertEquals(1, ConfigStore.resolveForGame("A").cpu.eeCycleRate)
        ConfigStore.saveGlobal(settings.copy(emuCore = settings.emuCore.copy(autoTune = false)))
        ConfigStore.saveSetupChoices()
        assertFalse(ConfigStore.loadGlobal().emuCore.autoTune)
    }

    @Test fun fallbackSettingsMustNeverBeExported() {
        assertTrue(ConfigStore.validForExport(null, null))
        assertFalse(ConfigStore.validForExport("{", "{}"))
        assertFalse(ConfigStore.validForExport("{}", """{"eeCycleRate":"bad"}"""))
        assertTrue(ConfigStore.validForExport("{}", """{"eeCycleRate":0}"""))
    }

    @Test fun absentIsEmptyButDamageAborts() {
        assertNull(ConfigStore.forEdit(null, SettingsScope.Game))
        for (bad in listOf("", "{", "[]", "{} trailing", """{"eeCycleRate":"bad"}""")) {
            assertTrue(bad, runCatching { ConfigStore.forEdit(bad, SettingsScope.Game) }.isFailure)
            assertTrue(bad, runCatching { ConfigStore.forEdit(bad, SettingsScope.Global) }.isFailure)
        }
    }

    @Test fun aBadGameMustNotDisappearFromTheBackup() {
        val prefs = mutableMapOf("config.game.A" to """{"eeCycleRate":0,"future":3}""", "config.game.B" to "{")
        assertTrue(runCatching { ConfigStore.mirrorSnapshot(prefs) }.isFailure)
        prefs.remove("config.game.B")
        val game = ConfigStore.mirrorSnapshot(prefs).getJSONObject("games").getJSONObject("A")
        assertEquals(2, game.length())
        assertEquals(0, game.getInt("eeCycleRate"))
        assertEquals(3, game.getInt("future"))
    }

    @Test fun restoreReadsEverythingBeforeCommitting() {
        val file = java.io.File(root.root, "mirror.json")
        assertNull(ConfigStore.readMirror(file))
        file.mkdir()
        assertTrue(runCatching { ConfigStore.readMirror(file) }.isFailure)
        assertFalse(ConfigStore.canSeedGlobal(reconciled = false, hasGlobal = false))
        check(file.delete())
        file.writeText("""{"global":{},"games":{"A":{},"B":1}}""")
        assertTrue(runCatching { ConfigStore.readMirror(file) }.isFailure)
        file.writeText("""{"global":{},"games":{"A":{"eeCycleRate":0}}}""")
        assertTrue(ConfigStore.canSeedGlobal(reconciled = true, hasGlobal = false))
        assertEquals("""{"eeCycleRate":0}""", ConfigStore.readMirror(file)?.get("config.game.A"))
    }

    @Test fun interruptedWriteKeepsPriorMirror() {
        val file = root.newFile("mirror.json")
        file.writeText("""{"global":{}}""")
        val result = runCatching {
            ConfigStore.replaceMirror(file) {
                it.write(123)
                throw IOException("short write")
            }
        }
        assertTrue(result.isFailure)
        assertEquals("""{"global":{}}""", file.readText())
        assertEquals(1, root.root.listFiles()!!.size)
        ConfigStore.replaceMirror(file) { it.write("{}".toByteArray()) }
        assertEquals("{}", file.readText())
    }
}
