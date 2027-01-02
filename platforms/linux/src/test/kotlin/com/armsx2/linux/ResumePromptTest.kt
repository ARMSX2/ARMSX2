// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.view.KeyEvent
import android.view.InputDevice
import android.net.Uri
import com.armsx2.GameInfo
import com.armsx2.runtime.MainActivityRuntime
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

class ResumeEscapeTest {
    @Test fun escapeCancelsOnlyOnce() {
        val root = Files.createTempDirectory("armsx2-escape").toFile()
        val state = File(root, "game.resume.p2s").apply { writeText("test") }
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        val host = FakeHost(root, resumeState = state.path)
        host.settle()
        fun escape(down: Boolean, repeat: Int) =
            HostBridge.onKey(5, InputDevice.SOURCE_KEYBOARD, KeyEvent.KEYCODE_ESCAPE, 41, down, repeat)
        escape(true, 0)
        escape(true, 1)
        escape(false, 0)
        host.settle()
        assertEquals(listOf("exitApp()"), FakeCore.calls.filter { it.startsWith("answerResume(") || it == "exitApp()" })
        assertEquals("test", state.readText())
        host.exit()
    }
}

class ResumeFailureTest {
    @Test fun startNormallyAfterFailedLoad() {
        val root = Files.createTempDirectory("armsx2-failed-resume").toFile()
        val state = File(root, "game.resume.p2s").apply { writeText("truncated") }
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        val host = FakeHost(root, resumeState = state.path)
        host.settle()
        host.press(host.confirm)
        host.waitFor("the load request") { "answerResume(true)" in FakeCore.calls }
        HostBridge.resumeFailed()
        host.settle()
        host.picture("resume-failed")
        host.press(host.confirm)
        host.waitFor("normal startup") { "answerResume(false)" in FakeCore.calls }
        assertEquals("truncated", state.readText())
        host.exit()
    }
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

class LibraryResumeTest {
    @Test fun backThenLoad() {
        val root = Files.createTempDirectory("armsx2-library-resume").toFile()
        val games = File(root, "games").apply { mkdirs() }
        val disc = File(games, "SLUS-20312 Final Fantasy X.iso").apply { writeBytes(ByteArray(4096)) }
        File(root, "bios/scph39001.bin").apply { parentFile.mkdirs(); writeBytes(ByteArray(4 * 1024 * 1024)) }
        val state = File(root, "SLUS-20312 (BB3D833A).resume.p2s").apply { writeText("resume") }
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        FakeCore.base["GameList/RecursivePaths"] = listOf(games.path)
        FakeCore.base["Filenames/BIOS"] = listOf("scph39001.bin")
        FakeCore.resumePath = state.path
        val host = FakeHost(root)
        host.waitFor("the library") { host.onUi { MainActivityRuntime.prefs.getString("gamesCache", "")!!.contains("SLUS-20312") } }
        host.settle()
        fun open() {
            val count = FakeCore.calls.size
            host.onUi { MainActivityRuntime.launchGame(disc.path, GameInfo(Uri.fromFile(disc), "Final Fantasy X", "SLUS-20312")) }
            host.waitFor("the resume lookup", 4) { FakeCore.calls.drop(count).any { it == "resumePath(${disc.path})" } }
            host.settle()
            assertEquals(0, FakeCore.calls.count { it.startsWith("runVMThread(") })
        }
        open()
        host.press(host.back)
        assertEquals(false, "exitApp()" in FakeCore.calls)
        assertEquals("resume", state.readText())
        open()
        host.press(host.confirm)
        host.waitFor("the resume slot", 6) { "loadStateFromSlot(-1)" in FakeCore.calls }
        assertEquals(1, FakeCore.calls.count { it.startsWith("runVMThread(") })
        host.exit()
    }
}
