// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.view.KeyEvent
import com.armsx2.EmuState
import com.armsx2.PlayTime
import com.armsx2.config.ConfigStore
import com.armsx2.ui.common.GlobalConfirm
import com.armsx2.i18n.I18n
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.WindowImpl
import com.armsx2.ui.home.HomeSort
import com.armsx2.ui.home.HomeViewModel
import com.armsx2.ui.settings.SettingsControllerNav
import java.io.File
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

/** From the library to a game and back with the controller alone. A picture of each step goes to build/test-pictures. */
class WalkTest {
    private lateinit var host: FakeHost
    private var step = 0
    /** Also counts what is drawn while nothing happens: each such frame costs battery. */
    private fun picture(name: String) {
        host.picture("%02d-%s".format(++step, name))
        val before = host.frames
        Thread.sleep(500)
        println("$name: ${host.frames - before} frames drawn in half a second of nothing")
    }

    /** Moves down until the row [id] is selected. */
    private fun select(id: String, key: Int = KeyEvent.KEYCODE_DPAD_DOWN) {
        val seen = ArrayList<String?>()
        repeat(25) {
            val now = host.onUi { SettingsControllerNav.currentSelectedId() }
            if (now == id) return
            seen += now
            host.press(key)
        }
        error("never reached $id, went over $seen")
    }

    @Test
    fun walk() {
        val root = library()
        val before = LinkedHashMap<String, List<String>>(FakeCore.base)

        host = FakeHost(root)
        host.waitFor("the games") { host.onUi { (MainActivityRuntime.prefs.getString("gamesCache", "") ?: "").split("\"uri\"").size > 3 } }
        host.settle()
        assertTrue(FakeCore.visible && FakeCore.opaque)
        picture("library")
        assertEquals<Map<String, List<String>>>(before, FakeCore.base, "starting changed PCSX2.ini")

        // The first press only shows where the selection is.
        host.press(KeyEvent.KEYCODE_DPAD_RIGHT)
        host.press(host.back)
        picture("drawer")
        select("drawer.action.settings")
        host.press(host.confirm)
        picture("settings")
        host.press(KeyEvent.KEYCODE_BUTTON_R1)
        picture("settings-performance")
        select("toggle:" + I18n.get("perf.lowLatencyMode.label"))
        host.press(host.confirm)
        picture("setting-changed")
        assertEquals<Map<String, List<String>>>(before + ("EmuCore/GS/VsyncQueueSize" to listOf("0")), FakeCore.base, "more or less than one setting changed")
        host.press(host.back)
        picture("library-again")

        host.press(host.confirm)
        host.waitFor("the game") { MainActivityRuntime.eState.value == EmuState.RUNNING }
        host.waitFor("the UI to go") { !FakeCore.visible }
        HostBridge.openPauseMenu()
        host.waitFor("the pause menu") { FakeCore.visible && MainActivityRuntime.eState.value == EmuState.PAUSED }
        host.settle()
        assertFalse(FakeCore.opaque)
        picture("pause-menu")
        assertTrue(host.alpha(100, 360) < 255, "the game does not show beside the pause menu")
        host.press(KeyEvent.KEYCODE_BUTTON_R1)
        picture("pause-menu-graphics")
        host.press(host.back)
        host.waitFor("the game to go on") { !FakeCore.visible && MainActivityRuntime.eState.value == EmuState.RUNNING }
        assertFalse(WindowImpl.frontendCovers)
        assertTrue(Thread.getAllStackTraces().keys.none { it.name.startsWith("AWT") }, "something runs on Swing's thread")
        assertEquals<Map<String, List<String>>>(before + ("EmuCore/GS/VsyncQueueSize" to listOf("0")), FakeCore.base, "playing changed PCSX2.ini")
        // The UI is away, so a message goes to the core's own display.
        host.onUi { android.widget.Toast.makeText(android.app.Activity.application, "Saved to slot 1", 0).show() }
        host.waitFor("the message") { FakeCore.calls.any { it.startsWith("osdMessage(Saved to slot 1") } }
        host.exit()
    }
}

private fun checkBootMode(fast: Boolean) {
    val root = library()
    val state = File(root, "test.resume.p2s").apply { writeText("resume") }
    FakeCore.resumePath = state.path
    val before = LinkedHashMap(FakeCore.base)
    val host = FakeHost(root)
    host.waitFor("the library") { host.onUi { "SLUS-20312" in MainActivityRuntime.prefs.getString("gamesCache", "").orEmpty() } }
    host.settle()
    host.press(KeyEvent.KEYCODE_DPAD_RIGHT)
    host.press(KeyEvent.KEYCODE_BUTTON_X)
    repeat(if (fast) 1 else 2) { host.press(KeyEvent.KEYCODE_DPAD_DOWN) }
    assertEquals(if (fast) "game-menu.fast" else "game-menu.full", host.onUi { SettingsControllerNav.currentSelectedId() })
    host.press(host.confirm)
    host.waitFor("the selected boot mode") {
        !FakeCore.visible && FakeCore.calls.any { it.startsWith("runWithBootMode(") && it.endsWith(".iso,$fast)") }
    }
    assertFalse(FakeCore.calls.any { it.startsWith("resumePath(") || it.startsWith("loadStateFrom") })
    assertEquals("resume", state.readText())
    assertEquals<Map<String, List<String>>>(before, FakeCore.base)
    FakeCore.endFromHost()
    host.waitFor("the library again") { FakeCore.visible && FakeCore.opaque }
    host.settle()
    host.press(KeyEvent.KEYCODE_DPAD_RIGHT)
    host.press(host.confirm)
    host.waitFor("ordinary Play to ask about resuming") { FakeCore.calls.any { it.startsWith("resumePath(") } }
    host.press(host.back)
    host.exit()
}

class FastBootTest {
    @Test fun once() = checkBootMode(true)
}

class FullBootTest {
    @Test fun once() = checkBootMode(false)
}

class CoverDownloaderTest {
    @Test fun missingCovers() {
        val root = library()
        val covers = File(root, "local artwork").apply { mkdirs() }
        FakeCore.base["Folders/Covers"] = listOf(covers.path)
        val old = File(covers, "SCUS-97113.jpg").apply { writeText("keep") }
        val host = FakeHost(root)
        host.waitFor("the library") { host.onUi { "SLUS-20312" in MainActivityRuntime.prefs.getString("gamesCache", "").orEmpty() } }
        host.settle()
        host.press(KeyEvent.KEYCODE_DPAD_RIGHT)
        host.press(KeyEvent.KEYCODE_DPAD_UP)
        repeat(4) { host.press(KeyEvent.KEYCODE_DPAD_RIGHT) }
        host.press(host.confirm)
        fun choose(id: String) {
            assertTrue(host.onUi { SettingsControllerNav.selectById(id) }, "missing $id")
            host.settle()
            host.press(host.confirm)
        }
        for (i in 0..24) {
            if (host.onUi { SettingsControllerNav.currentSelectedId() } == "library-overflow:Download Covers") break
            host.press(KeyEvent.KEYCODE_DPAD_DOWN)
        }
        assertEquals("library-overflow:Download Covers", host.onUi { SettingsControllerNav.currentSelectedId() })
        host.press(host.confirm)
        fun add(url: String) {
            choose("covers.add")
            host.onUi {
                val keyboard = com.armsx2.ui.home.LibraryKeyboard
                assertTrue(keyboard.visible.value)
                url.forEach { keyboard.pressKey(it.toString()) }
                keyboard.submit()
            }
            host.settle()
        }
        val png = java.util.Base64.getDecoder().decode("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNk+A8AAQUBAScY42YAAAAASUVORK5CYII=")
        val requests = java.util.concurrent.CopyOnWriteArrayList<String>()
        val release = java.util.concurrent.CountDownLatch(1)
        java.net.ServerSocket(0, 8, java.net.InetAddress.getByName("127.0.0.1")).use { server ->
            val base = "http://127.0.0.1:${server.localPort}"
            val worker = kotlin.concurrent.thread(isDaemon = true) {
                while (!server.isClosed) {
                    val client = try { server.accept() } catch (_: java.net.SocketException) { break }
                    client.use {
                        val reader = it.getInputStream().bufferedReader()
                        val path = reader.readLine().split(' ')[1]
                        requests += path
                        if (path.startsWith("/slow/")) release.await(15, java.util.concurrent.TimeUnit.SECONDS)
                        while (!reader.readLine().isNullOrEmpty()) Unit
                        val body = if (path.startsWith("/first/")) "Not artwork".toByteArray() else png
                        val output = it.getOutputStream()
                        output.write("HTTP/1.1 200 OK\r\nContent-Length: ${body.size}\r\nConnection: close\r\n\r\n".toByteArray())
                        output.write(body)
                    }
                }
            }
            add("$base/first/\${serial}")
            add("$base/next/\${filetitle}/\${title}")
            choose("covers.start")
            host.waitFor("both missing covers") { covers.listFiles().orEmpty().count { it.extension == "png" } == 2 }
            host.settle()
            assertEquals("covers.add", host.onUi { SettingsControllerNav.currentSelectedId() })
            assertEquals(4, requests.size)
            assertTrue(requests.chunked(2).all { it.first().startsWith("/first/") && it.last().startsWith("/next/") })
            val app = android.app.Activity.application
            val disc = com.armsx2.GameInfo(android.net.Uri.parse("file:///games/Disc%20A.v2.iso"), "A/B: 旅 & +", "AB-123")
            val template = "$base/next/\${title}/\${filetitle}/\${serial}"
            assertTrue(validTemplate(template))
            assertFalse(validTemplate("file:///tmp/{serial}"))
            assertFalse(validTemplate("$base/no-placeholder"))
            assertFalse(validTemplate("https://{title}.example.org/cover.png"))
            kotlinx.coroutines.runBlocking {
                downloadCovers(app, listOf(disc), listOf(template), true) {}
            }
            assertEquals("/next/A%2FB%3A%20%E6%97%85%20%26%20%2B/Disc%20A.v2/AB-123", requests.last())
            assertEquals(File(covers, "A_B: 旅 & +.png"), com.armsx2.CustomCovers.fileFor(app, disc))
            assertTrue(old.renameTo(File(root, "kept.jpg")))
            choose("covers.0")
            host.onUi {
                val keyboard = com.armsx2.ui.home.LibraryKeyboard
                keyboard.text.value = "$base/slow/{serial}"
                keyboard.submit()
            }
            host.settle()
            choose("covers.start")
            host.waitFor("the active request") { requests.last().startsWith("/slow/") }
            assertEquals("covers.stop", host.onUi { SettingsControllerNav.currentSelectedId() })
            host.press(host.confirm)
            release.countDown()
            host.waitFor("the editor again") { host.onUi { SettingsControllerNav.currentSelectedId() == "covers.add" } }
            assertFalse(File(covers, "SCUS-97113.png").exists())
            server.close()
            worker.join(2000)
        }
        assertEquals(6, requests.size)
        assertTrue(requests.any { it.startsWith("/next/SLUS-20312%20Final%20Fantasy%20X/") && !it.endsWith('/') })
        assertEquals("keep", File(root, "kept.jpg").readText())
        assertTrue(File(covers, "SLUS-20312.png").readBytes().contentEquals(png))
        assertTrue(File(covers, "SCES-53326.png").readBytes().contentEquals(png))
        host.press(host.back)
        host.exit()
    }
}

class CopySettingsTest {
    @Test fun confirmedCopy() {
        val root = library()
        val serial = "SLUS-20312"
        FakeCore.checksums[serial] = "FF000001"
        FakeCore.base["SPU2/Output/StandardVolume"] = listOf("73")
        val file = File(root, "gamesettings/${serial}_FF000001.ini")
        file.parentFile.mkdirs()
        file.writeText("[SPU2/Output]\nStandardVolume = 40\n")
        val host = FakeHost(root)
        host.waitFor("the library") { host.onUi { serial in MainActivityRuntime.prefs.getString("gamesCache", "").orEmpty() } }
        host.settle()
        fun volume() = host.onUi { ConfigStore.resolveForGame(serial).audio.audioVolume }
        assertEquals(40, volume())
        host.press(KeyEvent.KEYCODE_DPAD_RIGHT)
        fun prompt() {
            host.press(KeyEvent.KEYCODE_BUTTON_X)
            repeat(15) {
                if (host.onUi { SettingsControllerNav.currentSelectedId() } == "game-menu.copySettings") {
                    host.press(host.confirm)
                    assertTrue(host.onUi { GlobalConfirm.pending.value?.let { it.destructive && serial in it.message } == true })
                    return
                }
                host.press(KeyEvent.KEYCODE_DPAD_DOWN)
            }
            error("Missing Copy Settings")
        }
        prompt()
        host.press(host.back)
        assertFalse(FakeCore.calls.any { it.startsWith("copyGameSettings(") })
        prompt()
        host.press(KeyEvent.KEYCODE_DPAD_RIGHT)
        host.press(host.confirm)
        host.settle()
        assertTrue("copyGameSettings($serial,FF000001)" in FakeCore.calls)
        assertEquals(40, volume())
        FakeCore.copyTo = file
        prompt()
        host.press(KeyEvent.KEYCODE_DPAD_RIGHT)
        host.press(host.confirm)
        host.waitFor("the copied volume") { volume() == 73 }
        assertFalse(FakeCore.calls.any { it.startsWith("gameIniPut(") })
        host.onUi {
            val now = ConfigStore.resolveForGame(serial)
            ConfigStore.save(com.armsx2.config.SettingsScope.Game, serial,
                now.copy(cpu = now.cpu.copy(eeCycleRate = 1)), now)
        }
        assertTrue("gameIniPut(SPU2/Output,StandardVolume,73)" in FakeCore.calls)
        host.onUi {
            val g = ConfigStore.loadGlobal()
            ConfigStore.saveGlobal(g.copy(audio = g.audio.copy(audioVolume = 45)))
        }
        assertEquals(73, volume())
        host.exit()
    }
}

class PlayTimeTest {
    @Test fun resetFromLibrary() {
        val root = library()
        val serial = "SLUS-20312"
        FakeCore.played[serial] = 3720L to 1700000000L
        FakeCore.played["SCUS-97113"] = 45L to 1700000100L
        val host = FakeHost(root)
        host.waitFor("the library") { host.onUi { serial in MainActivityRuntime.prefs.getString("gamesCache", "").orEmpty() } }
        host.settle()
        assertEquals(3720L, PlayTime.playedSeconds(serial))
        assertEquals(1700000000000L, PlayTime.lastPlayedMillis(serial))
        host.press(KeyEvent.KEYCODE_DPAD_RIGHT)
        fun prompt() {
            host.press(KeyEvent.KEYCODE_BUTTON_X)
            repeat(18) {
                if (host.onUi { SettingsControllerNav.currentSelectedId() } == "game-menu.resetTime") {
                    host.press(host.confirm)
                    val request = host.onUi { requireNotNull(GlobalConfirm.pending.value) }
                    assertTrue(request.destructive && serial in request.message && "1h 2m" in request.message)
                    return
                }
                host.press(KeyEvent.KEYCODE_DPAD_DOWN)
            }
            error("No Reset Play Time row")
        }
        prompt()
        host.press(host.back)
        assertFalse(FakeCore.calls.any { it.startsWith("resetPlayTime(") })
        FakeCore.canReset = false
        prompt()
        host.press(KeyEvent.KEYCODE_DPAD_RIGHT)
        host.press(host.confirm)
        host.waitFor("the denied reset") { "resetPlayTime($serial)" in FakeCore.calls }
        host.settle()
        assertEquals(3720L, PlayTime.playedSeconds(serial))
        FakeCore.canReset = true
        prompt()
        host.press(KeyEvent.KEYCODE_DPAD_RIGHT)
        host.press(host.confirm)
        host.waitFor("the cleared history") { PlayTime.playedSeconds(serial) == 0L }
        assertEquals(0L, PlayTime.lastPlayedMillis(serial))
        assertEquals(45L, PlayTime.playedSeconds("SCUS-97113"))
        assertEquals(1, PlayTime.allPlayed().size)
        host.exit()
    }
}

private fun sortingLibrary(): File {
    FakeCore.checksums.putAll(mapOf("SLUS-20312" to "FF000001", "SCUS-97113" to "10000000", "SCES-53326" to "00000009"))
    FakeCore.played["SCUS-97113"] = 4500L to 1650000000L
    FakeCore.played["SLUS-20312"] = 600L to 1700000000L
    return library()
}

class SortFieldsTest {
    @Test fun bothDirections() {
        val root = sortingLibrary()
        FakeCore.base["UI/FullscreenUIGameSort"] = listOf("2")
        val host = FakeHost(root)
        host.waitFor("the library") { host.onUi { "SLUS-20312" in MainActivityRuntime.prefs.getString("gamesCache", "").orEmpty() } }
        host.settle()
        val model = host.onUi {
            val files = File(root, "games").listFiles()!!.sortedBy { it.name }
            val games = org.json.JSONArray()
            for ((i, file) in files.withIndex()) {
                file.writeBytes(ByteArray(listOf(9000, 5000, 7000)[i]))
                games.put(org.json.JSONObject().apply {
                    put("uri", android.net.Uri.fromFile(file).toString())
                    put("serial", listOf("SLUS-20312", "SCES-53326", "SCUS-97113")[i])
                    put("title", listOf("Cobra", "Delta", "Alpha")[i])
                    put("ext", if (i == 0) "ELF" else "ISO")
                    put("platform", if (i == 2) "ps1" else "ps2")
                    put("compat", listOf(3, 1, 2)[i])
                })
            }
            MainActivityRuntime.prefs.edit().putString("gamesCache", games.toString()).apply()
            HomeViewModel(android.app.Activity.application).apply { load(emptyList(), false) }
        }
        val expected = listOf(HomeSort.Type to "DAC", HomeSort.Serial to "DAC", HomeSort.Title to "ACD",
            HomeSort.FileTitle to "CDA", HomeSort.CRC to "CDA", HomeSort.TimePlayed to "DCA",
            HomeSort.RecentlyPlayed to "CAD", HomeSort.Size to "DAC", HomeSort.Compatibility to "CAD")
        for ((index, pair) in expected.withIndex()) {
            val (mode, order) = pair
            host.onUi { model.setSort(mode) }
            kotlinx.coroutines.runBlocking { model.updateSortKeys() }
            fun titles() = model.state.value.visibleGames.joinToString("") { it.title.take(1) }
            assertEquals(order, titles(), mode.name)
            val saved = FakeCore.base["UI/FullscreenUIGameSort"]?.single()
            assertEquals(if (mode == HomeSort.Compatibility) null else index.toString(), saved)
            host.onUi { model.reverseOrder() }
            assertEquals(order.reversed(), titles(), mode.name)
            host.onUi { model.reverseOrder() }
        }
        host.exit()
    }
}

class LibrarySortTest {
    @Test fun importedOrderAndController() {
        val root = sortingLibrary()
        FakeCore.base["UI/FullscreenUIGameSort"] = listOf("5")
        FakeCore.base["UI/FullscreenUIGameSortReverse"] = listOf("true")
        val before = LinkedHashMap(FakeCore.base)
        val host = FakeHost(root)
        host.waitFor("the library") { host.onUi { "SLUS-20312" in MainActivityRuntime.prefs.getString("gamesCache", "").orEmpty() } }
        host.settle()
        val prefs = MainActivityRuntime.prefs
        assertEquals("TimePlayed", prefs.getString("library.sort.mode", ""))
        assertTrue(prefs.getBoolean("library.sort.reverse", false))
        assertEquals<Map<String, List<String>>>(before, FakeCore.base)
        assertFalse(FakeCore.calls.any { it.startsWith("getGameTitle(") })
        host.press(KeyEvent.KEYCODE_DPAD_RIGHT)
        host.press(KeyEvent.KEYCODE_DPAD_UP)
        repeat(4) { host.press(KeyEvent.KEYCODE_DPAD_RIGHT) }
        fun choose(label: String) {
            host.press(host.confirm)
            repeat(12) {
                if (host.onUi { SettingsControllerNav.currentSelectedId() } == "library-overflow:$label") {
                    host.press(host.confirm)
                    return
                }
                host.press(KeyEvent.KEYCODE_DPAD_DOWN)
            }
            error("Did not reach $label at " + host.onUi { SettingsControllerNav.currentSelectedId() })
        }
        choose("Reverse order")
        assertEquals(listOf("false"), FakeCore.base["UI/FullscreenUIGameSortReverse"])
        choose("Sort by CRC")
        host.waitFor("the three disc CRCs") { FakeCore.calls.count { it.startsWith("getGameTitle(") } >= 3 }
        assertEquals(listOf("4"), FakeCore.base["UI/FullscreenUIGameSort"])
        host.settle()
        host.press(KeyEvent.KEYCODE_DPAD_DOWN)
        host.press(host.confirm)
        host.waitFor("the lowest unsigned CRC") { FakeCore.calls.any { it.startsWith("runVMThread(") && "Shadow of the Colossus" in it } }
        FakeCore.endFromHost()
        host.exit()
    }
}

private fun library(): File {
    val root = Files.createTempDirectory("armsx2-ui").toFile()
    val games = File(root, "games").apply { mkdirs() }
    for (n in listOf("SLUS-20312 Final Fantasy X", "SCUS-97113 ICO", "SCES-53326 Shadow of the Colossus")) File(games, "$n.iso").writeBytes(ByteArray(4096))
    File(root, "bios").mkdirs()
    File(root, "bios/scph39001.bin").writeBytes(ByteArray(4 * 1024 * 1024))
    FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
    FakeCore.base["GameList/RecursivePaths"] = listOf(games.path)
    FakeCore.base["Filenames/BIOS"] = listOf("scph39001.bin")
    return root
}

private fun checkDesktop(enabled: Boolean) {
    val root = library()
    FakeCore.desktop = enabled
    val host = FakeHost(root)
    host.waitFor("the library") { host.onUi { "Final Fantasy X" in MainActivityRuntime.prefs.getString("gamesCache", "").orEmpty() } }
    host.settle()
    host.press(KeyEvent.KEYCODE_DPAD_RIGHT)
    host.press(host.back)
    val id = "drawer.games.desktop"
    val rows = mutableListOf<String?>()
    for (i in 0..32) {
        rows += host.onUi { SettingsControllerNav.currentSelectedId() }
        if (rows.last() == "drawer.games.toolbar.exit") break
        host.press(KeyEvent.KEYCODE_DPAD_DOWN)
    }
    assertEquals("drawer.games.toolbar.exit", rows.last(), rows.toString())
    assertEquals(enabled, id in rows, rows.toString())
    if (enabled) {
        host.press(KeyEvent.KEYCODE_DPAD_UP)
        assertEquals(id, host.onUi { SettingsControllerNav.currentSelectedId() })
        host.press(host.confirm)
        assertTrue("returnToDesktop()" in FakeCore.calls)
        assertFalse("exitApp()" in FakeCore.calls)
        assertFalse(host.onUi { com.armsx2.navigation.UiNavigator.drawerOpen.value })
    }
}

class DesktopModeTest {
    @Test fun desktopMode() = checkDesktop(true)
}

class DesktopAbsentTest {
    @Test fun desktopAbsentOnHandheld() = checkDesktop(false)
}
