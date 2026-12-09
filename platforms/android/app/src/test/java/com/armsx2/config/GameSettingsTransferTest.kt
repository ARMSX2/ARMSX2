package com.armsx2.config

import com.armsx2.runtime.MainActivityRuntime
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream
import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Before
import org.junit.Test

/**
 * Game settings carried from one install to another ([GameSettingsTransfer]): what a file's sets keep,
 * what they leave out and why, how each kind of file reads, and how an import is stored.
 */
class GameSettingsTransferTest {
    private lateinit var prefs: FakeSharedPreferences

    @Before
    fun freshStore() {
        prefs = FakeSharedPreferences()
        MainActivityRuntime.prefs = prefs
    }

    private fun json(text: String) = JSONObject(text)

    /** JSON values compared as values: 2 and 2.0 alike, objects by their keys. */
    private fun same(a: Any?, b: Any?): Boolean = when {
        a is Number && b is Number -> a.toDouble() == b.toDouble()
        a is JSONObject && b is JSONObject ->
            a.length() == b.length() && a.keys().asSequence().all { b.has(it) && same(a.get(it), b.get(it)) }
        a is JSONArray && b is JSONArray -> a.length() == b.length() && (0 until a.length()).all { same(a.get(it), b.get(it)) }
        else -> a == b
    }

    // ---- what a set keeps

    @Test
    fun everyPerGameSettingThisBuildWritesIsKeptAsItIs() {
        // A set naming every setting, as this build writes them: nothing may be lost on the way in.
        val all = Settings().toJson()
        val checked = GameSettingsTransfer.checkGame(all)
        assertTrue("left out: ${checked.skipped}", checked.skipped.isEmpty())
        for (key in all.keys()) {
            if (key in Settings.PROCESS_WIDE_KEYS) {
                assertFalse("$key is not a game's own setting", checked.settings.has(key))
            } else {
                assertTrue("$key kept", same(all.get(key), checked.settings.opt(key)))
            }
        }
    }

    @Test
    fun aSetFromAnOlderBuildLoadsAsItIsAndWhatItLacksFollowsGlobal() {
        // An older build's set: some settings, none of the ones added since.
        val older = json("""{"eeCycleRate":2,"fastCDVD":false,"upscaleFloat":2.0,"enableCheats":true}""")
        val checked = GameSettingsTransfer.checkGame(older)
        assertTrue(checked.skipped.isEmpty())
        val global = Settings().copy(cpu = Settings().cpu.copy(vu1Instant = !Settings().cpu.vu1Instant))
        val resolved = Settings.merge(global, checked.settings)
        assertEquals(Settings.merge(global, older), resolved)
        assertEquals(global.cpu.vu1Instant, resolved.cpu.vu1Instant)
    }

    @Test
    fun theSettingsEveryGameCanHaveAreTheOnesMergeReads() {
        // The check keeps a key because this build's merge reads it. Changing each setting on its own
        // must reach the merged settings, except for the process-wide ones, which merge ignores.
        val defaults = Settings().toJson()
        for (key in defaults.keys()) {
            val d = defaults.get(key)
            val candidates: List<Any> = when (d) {
                is Boolean -> listOf(!d)
                is Int -> listOf(d + 1, d - 1)
                is Number -> listOf(d.toDouble() + 0.5)
                is String -> listOf(d + "x")
                is JSONArray -> listOf(JSONArray().put(JSONObject().put("name", "a").put("url", "b.example").put("ip", "1.2.3.4").put("enabled", true)))
                is JSONObject -> listOf(JSONObject().put("preset", JSONObject().put("p", 1.0)))
                else -> fail("$key has a value of no known type: $d").let { emptyList() }
            }
            val reached = candidates.any { v ->
                !same(d, Settings.merge(Settings(), JSONObject().put(key, v)).toJson().opt(key))
            }
            if (key in Settings.PROCESS_WIDE_KEYS) assertFalse("$key is read per game", reached)
            else assertTrue("$key is not read per game", reached)
        }
    }

    // ---- what a set leaves out

    @Test
    fun aSettingThisVersionDoesNotHaveIsLeftOutAndListed() {
        val checked = GameSettingsTransfer.checkGame(json("""{"fastCDVD":false,"someLaterToggle":true}"""))
        assertEquals("""{"fastCDVD":false}""", checked.settings.toString())
        assertEquals(mapOf("someLaterToggle" to GameSettingsTransfer.Skip.NOT_IN_THIS_VERSION), checked.skipped)
    }

    @Test
    fun aValueOfTheWrongTypeIsLeftOutSoTheGameStillLoads() {
        val file = json("""{"eeCycleRate":"fast","fastCDVD":1,"upscaleFloat":"2x","renderer":5,"fpsLimit":null,"enableCheats":true}""")
        // As stored, the set would stop the game's settings loading at every launch.
        assertTrue(runCatching { Settings.merge(Settings(), file) }.isFailure)
        val checked = GameSettingsTransfer.checkGame(file)
        assertEquals("""{"enableCheats":true}""", checked.settings.toString())
        assertEquals(
            setOf("eeCycleRate", "fastCDVD", "upscaleFloat", "renderer", "fpsLimit"),
            checked.skipped.filterValues { it == GameSettingsTransfer.Skip.UNREADABLE }.keys,
        )
        assertTrue(Settings.merge(Settings(), checked.settings).emuCore.enableCheats)
    }

    @Test
    fun aWholeNumberSettingTakesOnlyAWholeNumber() {
        val checked = GameSettingsTransfer.checkGame(json("""{"eeCycleRate":2.0,"eeCycleSkip":1.5,"fpsLimit":1000000000000}"""))
        assertEquals(2, checked.settings.get("eeCycleRate"))
        assertFalse(checked.settings.has("eeCycleSkip"))
        assertFalse(checked.settings.has("fpsLimit"))
        assertEquals(setOf("eeCycleSkip", "fpsLimit"), checked.skipped.keys)
    }

    @Test
    fun theOldAlphaTestNameIsStoredUnderTheNewOne() {
        val renamed = GameSettingsTransfer.checkGame(json("""{"hwAat":true}"""))
        assertEquals("""{"hwAccurateAlphaTest":true}""", renamed.settings.toString())
        // Both names: the current one wins, as in merge.
        val both = GameSettingsTransfer.checkGame(json("""{"hwAat":true,"hwAccurateAlphaTest":false}"""))
        assertEquals("""{"hwAccurateAlphaTest":false}""", both.settings.toString())
        assertTrue(both.skipped.isEmpty())
    }

    @Test
    fun aProcessWideSettingIsNotCarriedForAGame() {
        val checked = GameSettingsTransfer.checkGame(json("""{"pineEnabled":true,"pineSlot":28012,"fastCDVD":false}"""))
        assertEquals("""{"fastCDVD":false}""", checked.settings.toString())
        assertTrue(checked.skipped.isEmpty())
        // Global settings have them.
        val global = GameSettingsTransfer.checkGlobal(json("""{"pineEnabled":true,"pineSlot":28012}"""))
        assertEquals(2, global.settings.length())
    }

    @Test
    fun switchedOffDatabaseEntriesGoAcrossByName() {
        val checked = GameSettingsTransfer.checkGame(json("""{"gameDbOff":["gsHWFixes.textureInsideRT",3,""]}"""))
        assertEquals("""["gsHWFixes.textureInsideRT"]""", checked.settings.getJSONArray(GameDbOverrides.OFF_KEY).toString())
        val wrong = GameSettingsTransfer.checkGame(json("""{"gameDbOff":"gsHWFixes.textureInsideRT"}"""))
        assertFalse(wrong.settings.has(GameDbOverrides.OFF_KEY))
        assertEquals(GameSettingsTransfer.Skip.UNREADABLE, wrong.skipped[GameDbOverrides.OFF_KEY])
    }

    // ---- reading files

    @Test
    fun theExportReadsBackWhole() {
        val games = mapOf("SLUS-20062" to json("""{"fastCDVD":false}"""), "homebrew" to json("""{"eeCycleRate":1}"""))
        val file = GameSettingsTransfer.export(
            games, mapOf("SLUS-20062" to "A Game"), json("""{"fastCDVD":true}"""),
            GameSettingsTransfer.Source("3.0.3", 1880, "nightly"),
        )
        val read = GameSettingsTransfer.parse(file.toString(1))
        assertNotNull(read)
        read!!
        assertEquals("ARMSX2 3.0.3 nightly (1880)", read.source?.label)
        assertEquals(setOf("SLUS-20062", "homebrew"), read.games.map { it.key }.toSet())
        assertEquals("A Game", read.games.first { it.key == "SLUS-20062" }.title)
        assertNull(read.games.first { it.key == "homebrew" }.title)
        assertTrue(same(games["homebrew"], read.games.first { it.key == "homebrew" }.settings))
        assertTrue(same(json("""{"fastCDVD":true}"""), read.global))
    }

    @Test
    fun theDataFoldersSettingsFileReads() {
        val read = GameSettingsTransfer.parse("""{"global":{"fastCDVD":true},"games":{"SLUS-20062":{"fastCDVD":false},"bad":3}}""")!!
        assertNull(read.source)
        assertEquals(listOf("SLUS-20062"), read.games.map { it.key })
        assertTrue(same(json("""{"fastCDVD":true}"""), read.global))
    }

    @Test
    fun oneGamesSetReadsAsASetThatNamesNoGame() {
        val read = GameSettingsTransfer.parse("\uFEFF{\"fastCDVD\":false}")!!
        assertEquals(1, read.games.size)
        assertNull(read.games[0].key)
        assertNull(read.global)
    }

    @Test
    fun aFileThatIsNotAJsonObjectReadsAsNothing() {
        assertNull(GameSettingsTransfer.parse("not json"))
        assertNull(GameSettingsTransfer.parse("[1,2]"))
        assertNull(GameSettingsTransfer.read(ByteArrayInputStream(ByteArray(0))))
    }

    @Test
    fun aBackupZipReadsForItsCopyOfTheSettings() {
        val zip = ByteArrayOutputStream().also { bytes ->
            ZipOutputStream(bytes).use { z ->
                z.putNextEntry(ZipEntry("armsx2-backup.json"))
                z.write("""{"schemaVersion":1,"package":"com.armsx2","versionName":"3.0.2"}""".toByteArray())
                z.closeEntry()
                z.putNextEntry(ZipEntry("prefs/ARMSX2.xml"))
                z.write("<map/>".toByteArray())
                z.closeEntry()
                z.putNextEntry(ZipEntry("files/armsx2-settings.json"))
                z.write("""{"games":{"SLUS-20062":{"fastCDVD":false}}}""".toByteArray())
                z.closeEntry()
            }
        }.toByteArray()
        val read = GameSettingsTransfer.read(ByteArrayInputStream(zip))!!
        assertEquals("ARMSX2 3.0.2", read.source?.label)
        assertEquals(listOf("SLUS-20062"), read.games.map { it.key })
    }

    // ---- planning an import

    private fun plan(text: String, bios: Set<String> = emptySet(), drivers: Set<String> = emptySet(), only: String? = null) =
        GameSettingsTransfer.plan(GameSettingsTransfer.parse(text)!!, { it in bios }, { it in drivers }, { null }, only)

    @Test
    fun aBiosThisInstallLacksIsLeftOutAndADriverIsKept() {
        val p = plan(
            """{"games":{"A":{"biosFilename":"scph39001.bin","fastCDVD":false},"B":{"biosFilename":"here.bin"},"C":{"customDriverId":"turnip"}}}""",
            bios = setOf("here.bin"),
        )
        val a = p.games.first { it.key == "A" }
        assertEquals("scph39001.bin", a.missingBios)
        assertFalse(a.checked.settings.has("biosFilename"))
        val b = p.games.first { it.key == "B" }
        assertNull(b.missingBios)
        assertEquals("here.bin", b.checked.settings.getString("biosFilename"))
        val c = p.games.first { it.key == "C" }
        assertEquals("turnip", c.missingDriver)
        assertEquals("turnip", c.checked.settings.getString("customDriverId"))
    }

    @Test
    fun aGameWithNothingThisBuildCanReadIsLeftAsItIs() {
        val p = plan("""{"games":{"A":{"someLaterToggle":true},"B":{"biosFilename":"gone.bin"},"C":{"fastCDVD":false}}}""")
        assertEquals(listOf("C"), p.applied.map { it.key })
        assertEquals(1, p.settings)
    }

    @Test
    fun aGamesOwnImportTakesItsKeyElseTheFilesOnlySet() {
        val two = """{"games":{"A":{"fastCDVD":false},"B":{"fastCDVD":true}}}"""
        assertEquals(false, plan(two, only = "A").applied.single().checked.settings.getBoolean("fastCDVD"))
        assertTrue(plan(two, only = "Z").games.isEmpty())
        // One set: it goes to the game importing it, whatever key it had.
        assertEquals("Z", plan("""{"games":{"A":{"fastCDVD":false}}}""", only = "Z").applied.single().key)
        assertEquals("Z", plan("""{"fastCDVD":false}""", only = "Z").applied.single().key)
    }

    @Test
    fun onlyAGamesOwnImportOfAnEmptySetClearsIt() {
        assertEquals(listOf("Z"), plan("{}", only = "Z").applied.map { it.key })
        assertTrue(plan("""{"games":{"A":{}}}""").applied.isEmpty())
    }

    @Test
    fun theGlobalSettingsComeOnlyWithTheWholeImport() {
        val text = """{"global":{"fastCDVD":false,"later":1},"games":{"A":{"fastCDVD":true}}}"""
        val p = plan(text)
        assertNotNull(p.global)
        assertEquals(GameSettingsTransfer.Skip.NOT_IN_THIS_VERSION, p.global!!.checked.skipped["later"])
        assertNull(plan(text, only = "A").global)
    }

    @Test
    fun globalSettingsWithNothingThisBuildCanReadAreLeftOut() {
        val p = plan("""{"global":{"later":1,"fastCDVD":"yes"},"games":{"A":{"fastCDVD":true}}}""")
        assertNull(p.global)
        assertEquals(listOf("A"), p.applied.map { it.key })
    }

    @Test
    fun thePromptSaysWhatIsLeftOutAndWhatIsReplaced() {
        val text = { key: String ->
            when (key) {
                "app.gameSettings.from" -> "From: %s"
                "app.gameSettings.games" -> "Games: %d"
                "app.gameSettings.settings" -> "Settings: %d"
                else -> "<$key>"
            }
        }
        val p = plan(
            """{"format":"armsx2-game-settings","app":{"version":"3.0.2","channel":"stable"},
               "games":{"A":{"title":"Game A","settings":{"fastCDVD":false,"later":1,"biosFilename":"gone.bin"}},
                        "B":{"settings":{"eeCycleRate":"x","enableCheats":true}}}}""",
        )
        val shown = GameSettingsTransfer.describe(p, text)
        assertTrue(shown, shown.startsWith("From: ARMSX2 3.0.2 stable\nGames: 2\nSettings: 2\n\n"))
        assertTrue(shown, shown.contains("<app.gameSettings.unknown>\nlater"))
        assertTrue(shown, shown.contains("<app.gameSettings.unreadable>\neeCycleRate"))
        assertTrue(shown, shown.contains("<app.gameSettings.bios>\nGame A (gone.bin)"))
        assertTrue(shown, shown.endsWith("<app.gameSettings.replaceNote>"))
    }

    // ---- storing an import

    @Test
    fun anImportReplacesEachGamesSetAndLeavesTheOthers() {
        prefs.edit().putString("config.game.A", """{"fastCDVD":true,"eeCycleRate":1}""")
            .putString("config.game.B", """{"fastCDVD":true}""")
            .putString("config.game.C", """{"fastCDVD":true}""").apply()
        ConfigStore.importSettings(mapOf("A" to json("""{"enableCheats":true}"""), "B" to JSONObject()))
        assertEquals("""{"enableCheats":true}""", prefs.getString("config.game.A", null))
        assertNull(prefs.getString("config.game.B", null))
        assertEquals("""{"fastCDVD":true}""", prefs.getString("config.game.C", null))
        assertEquals(setOf("A", "C"), ConfigStore.allOverrides().keys)
    }

    @Test
    fun theGlobalSettingsAreStoredWhenGiven() {
        val global = Settings().copy(cpu = Settings().cpu.copy(fastCDVD = !Settings().cpu.fastCDVD))
        ConfigStore.importSettings(emptyMap(), global)
        assertEquals(global, Settings.fromJson(json(prefs.getString("config.global", null)!!)))
    }
}
