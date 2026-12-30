// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.view.KeyEvent
import java.io.File
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertEquals

private fun prompt(down: Int, answer: String, delete: Boolean = false) {
    val root = Files.createTempDirectory("armsx2-resume").toFile()
    val state = File(root, "SLUS-20312 (BB3D833A).resume.p2s").apply { writeText("test") }
    val other = File(root, "SLUS-20312 (BB3D833A).01.p2s").apply { writeText("slot") }
    FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
    val host = FakeHost(root, resumeState = state.path)
    host.settle()
    host.picture("resume-$down")
    repeat(down) { host.press(KeyEvent.KEYCODE_DPAD_DOWN) }
    host.press(if (down < 0) host.back else host.confirm)
    assertEquals(listOf(answer), FakeCore.calls.filter { it.startsWith("answerResume(") || it == "exitApp()" })
    assertEquals(!delete, state.exists())
    assertEquals("slot", other.readText())
    host.exit()
}

class ResumeLoadTest {
    @Test fun load() = prompt(0, "answerResume(true)")
}

class ResumeBootTest {
    @Test fun boot() = prompt(1, "answerResume(false)")
}

class ResumeDeleteTest {
    @Test fun deleteAndBoot() = prompt(2, "answerResume(false)", delete = true)
}

class ResumeCancelTest {
    @Test fun cancel() = prompt(3, "exitApp()")
}

class ResumeBackTest {
    @Test fun back() = prompt(-1, "exitApp()")
}
