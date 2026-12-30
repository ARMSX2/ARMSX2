// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.content.ContentResolver
import android.net.Uri
import android.view.KeyEvent
import androidx.activity.result.contract.ActivityResultContracts
import com.armsx2.ui.settings.SettingsControllerNav
import java.io.File
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith

class ExportTest {
    @Test
    fun exportBesideLiveCard() {
        val root = Files.createTempDirectory("export").toFile()
        val cards = File(root, "memcards").apply { mkdirs() }
        System.setProperty("user.home", cards.path)
        val host = FakeHost(root)
        host.settle()
        val card = File(cards, "My.card.ps2").apply { writeText("live") }
        val resolver = ContentResolver()
        fun selected() = host.onUi { SettingsControllerNav.currentSelectedId() }
        fun choose(name: String = card.name): Uri {
            var result: Uri? = null
            host.onUi {
                val contract = ActivityResultContracts.CreateDocument("application/octet-stream")
                FilePicker.register("export", contract) { result = it }.launch(name)
            }
            host.waitFor("places") { selected()?.startsWith("files:") == true }
            val id = "files:/" + host.onUi { FilePicker.places().indexOf(cards) }
            for (step in 1..40) {
                if (selected() == id) break
                host.press(KeyEvent.KEYCODE_DPAD_DOWN)
            }
            assertEquals(id, selected())
            host.press(host.confirm)
            host.waitFor("save") { selected() == "files:${cards.path}/this" }
            host.press(host.confirm)
            return checkNotNull(result)
        }
        for (i in 1..2) {
            card.writeText("live $i")
            val uri = choose()
            resolver.openOutputStream(uri).use { out -> card.inputStream().use { it.copyTo(out) } }
            assertEquals("live $i", card.readText())
            assertEquals(File(cards, "My.card ($i).ps2").path, uri.path)
        }
        assertEquals("live 1", File(cards, "My.card (1).ps2").readText())
        assertEquals("live 2", File(cards, "My.card (2).ps2").readText())
        val late = choose("settings.json")
        assertEquals(File(cards, "settings.json").path, late.path)
        File(late.path!!).writeText("another export")
        assertFailsWith<java.io.IOException> { resolver.openOutputStream(late).close() }
        assertEquals("another export", File(late.path!!).readText())
        host.exit()
    }
}
