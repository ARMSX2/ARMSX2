// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import com.armsx2.ui.about.AboutViewModel
import java.io.File
import java.nio.file.Files
import kotlin.test.Test

class AboutTest {
    @Test
    fun deviceDetailsLoadWithoutAndroidServices() {
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        val host = FakeHost(Files.createTempDirectory("armsx2-about").toFile())
        try {
            val about = host.onUi { AboutViewModel(android.app.Activity.application).also { it.load() } }
            host.waitFor("device details", 5) { host.onUi { about.state.value.cpu.isNotBlank() } }
        } finally {
            host.exit()
        }
    }
}
