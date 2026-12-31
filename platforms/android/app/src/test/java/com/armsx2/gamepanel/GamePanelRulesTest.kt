// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.GamePanelPage.Buttons
import com.armsx2.gamepanel.GamePanelPage.Gauges
import com.armsx2.gamepanel.GamePanelRules.NEVER
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class GamePanelRulesTest {
    private val now = 100_000L

    // ---- Which page ----

    @Test fun aGameWithoutGaugesShowsTheButtonsAndNoSwitch() {
        for (chosen in GamePanelPage.entries) {
            assertEquals(Buttons, GamePanelRules.page(chosen, NEVER, now))
            assertEquals(GamePanelSwitch.Hidden, GamePanelRules.switch(chosen, NEVER, NEVER, now))
        }
    }

    @Test fun gaugesShowWhileThereAreReadings() {
        assertEquals(Gauges, GamePanelRules.page(Gauges, now, now))
        assertEquals(GamePanelSwitch.ToButtons, GamePanelRules.switch(Gauges, now, now, now))
    }

    @Test fun gaugesWaitForTheFirstReading() {
        assertEquals(Buttons, GamePanelRules.page(Gauges, NEVER, now))
        assertEquals(GamePanelSwitch.Waiting, GamePanelRules.switch(Gauges, NEVER, now, now))
    }

    @Test fun gaugesStayForThreeSecondsWithoutAReadingAndComeBackWithTheNext() {
        assertEquals(Gauges, GamePanelRules.page(Gauges, now - 3000, now))
        assertEquals(Buttons, GamePanelRules.page(Gauges, now - 3001, now))
        assertEquals(GamePanelSwitch.Waiting, GamePanelRules.switch(Gauges, now - 3001, now, now))
        assertEquals(Gauges, GamePanelRules.page(Gauges, now + 500, now + 500))
    }

    @Test fun chosenButtonsStayWhateverTheGameDoes() {
        assertEquals(Buttons, GamePanelRules.page(Buttons, now, now))
        assertEquals(GamePanelSwitch.ToGauges, GamePanelRules.switch(Buttons, now, now, now))
        assertEquals(GamePanelSwitch.ToGauges, GamePanelRules.switch(Buttons, NEVER, now, now))
    }

    @Test fun theSwitchGoesWithTheGame() {
        for (chosen in GamePanelPage.entries)
            assertEquals(GamePanelSwitch.Hidden, GamePanelRules.switch(chosen, now - 3001, now - 3001, now))
    }

    @Test fun readingsComeFastWhileTheGaugesShowOrAreToComeBack() {
        val soon = GamePanelSwitch.entries.filter { GamePanelRules.readsSoon(it, paused = false) }
        assertEquals(listOf(GamePanelSwitch.ToButtons, GamePanelSwitch.Waiting), soon)
        assertTrue(GamePanelSwitch.entries.none { GamePanelRules.readsSoon(it, paused = true) })
    }

    // ---- When to ask for missing pictures ----

    private val disc = GamePanelNative.DISC_PART
    private val lasting = GamePanelNative.LASTING_PART

    /** Asks at [now] and leaves some parts missing. Returns what was asked for. */
    private fun PictureSearch.ask(now: Long, left: Int): Int {
        val asked = due(now)
        if (asked != 0) {
            begin()
            end(asked, asked and left, now)
        }
        return asked
    }

    /** The times between attempts, in seconds, looking every half a second for ten minutes. */
    private fun PictureSearch.waits(from: Long, left: Int): List<Long> {
        val at = (0 until 1200).map { from + it * 500L }.filter { ask(it, left) != 0 }
        return at.zipWithNext { a, b -> (b - a) / 1000 }
    }

    @Test fun picturesAreAskedForEightTimesLessAndLessOften() {
        val search = PictureSearch()
        assertEquals("before there is a game", 0, search.due(now))
        search.startOver()
        assertEquals(-1, search.due(now))
        assertEquals(listOf(2L, 4L, 8L, 16L, 30L, 30L, 30L), search.waits(now, left = 6))
        assertEquals(0, search.due(Long.MAX_VALUE))
        assertFalse(search.complete)
    }

    @Test fun aPictureThatIsNeededNowIsAskedForEveryTenSeconds() {
        val search = PictureSearch()
        search.startOver()
        search.waits(now, left = 6 or disc)
        val ended = now + 600_000
        assertEquals("the game has it now", 6, search.due(ended, needed = true))
        search.begin()
        search.end(6, 6, ended)
        assertEquals(0, search.due(ended + 9_999, needed = true))
        assertEquals("not without the need", 0, search.due(ended + 600_000))
        assertEquals("as long as it is needed", 6, search.due(ended + 10_000, needed = true))
        search.begin()
        search.end(6, 2, ended + 10_000)
        search.begin()
        search.end(2, 0, ended + 20_000)
        assertEquals("nothing is missing", 0, search.due(ended + 600_000, needed = true))

        val early = PictureSearch()
        early.startOver()
        early.ask(now, left = 6)
        assertEquals("the first attempts stay as they are", 0, early.due(now + 1_999, needed = true))
        assertEquals(6, early.due(now + 2_000, needed = true))
    }

    @Test fun picturesThatAreThereAreNotAskedForAgain() {
        val search = PictureSearch()
        search.startOver()
        search.ask(now, left = 6)
        assertEquals(6, search.ask(now + 2000, left = 4))
        assertEquals(4, search.ask(now + 6000, left = 0))
        assertTrue(search.complete)
        search.again()
        assertEquals(0, search.due(now + 60_000))
    }

    @Test fun theSearchStartsAgainWhenTheGameIsSomewhereElse() {
        val search = PictureSearch()
        search.startOver()
        search.waits(now, left = 6)
        search.again()
        assertEquals("at once", 6, search.due(now + 600_000))
        assertEquals(listOf(2L, 4L, 8L, 16L, 30L, 30L, 30L), search.waits(now + 600_000, left = 6))
        search.startOver()
        assertEquals("another game", -1, search.due(now + 1_200_000))
    }

    @Test fun theDiscIsReadAtMostThreeTimes() {
        for (part in listOf(disc, lasting)) {
            val search = PictureSearch()
            search.startOver()
            val asked = (0 until 1200).map { search.ask(now + it * 500L, left = part or 6) }.filter { it != 0 }
            assertEquals(listOf(-1, part or 6, part or 6, 6, 6, 6, 6, 6), asked)
            assertFalse(search.discToCome)
            search.again()
            assertEquals("nor in another scene", 6, search.due(now + 600_000))
        }
    }

    @Test fun whatEverySceneHasIsLoadedOnce() {
        val search = PictureSearch()
        search.startOver()
        search.ask(now, left = lasting)
        assertTrue("the first load was broken off", search.discToCome)
        search.startOver(disc)
        assertEquals(disc or lasting, search.ask(now + 1, left = 0))
        search.startOver(disc)
        assertEquals(disc, search.due(now + 2))
    }

    @Test fun aNewSceneAsksForItsOwnPartsAndForWhatIsStillMissing() {
        val search = PictureSearch()
        search.startOver()
        search.ask(now, left = 6)
        search.startOver(disc)
        assertEquals("at once", disc or 6, search.ask(now + 1, left = 0))
        search.startOver(disc)
        assertEquals(disc, search.due(now + 2))
    }

    @Test fun theDiscsPicturesMayComeUntilTheLastAttemptIsOver() {
        val search = PictureSearch()
        assertFalse("before there is a game", search.discToCome)
        search.startOver()
        for (attempt in 1..3) {
            assertTrue("before attempt $attempt", search.discToCome)
            search.begin()
            assertTrue("during attempt $attempt", search.discToCome)
            search.end(-1, disc or 6, now)
        }
        assertFalse("three have failed", search.discToCome)
        search.startOver(disc)
        assertTrue("another scene", search.discToCome)
        search.begin()
        search.end(disc or 6, 6, now)
        assertFalse("they are there", search.discToCome)
    }

    @Test fun aPictureThatChangesIsLoadedAgainAtMostEveryTwoSeconds() {
        val repainting = Repainting()
        assertFalse("nothing there", repainting.due(0, now))
        assertTrue("at once", repainting.due(900, now))
        assertFalse(repainting.due(900, now + 60_000))
        assertTrue(repainting.due(899, now + 60_000))
        assertFalse("too soon", repainting.due(898, now + 61_999))
        assertTrue("the last change is not lost", repainting.due(897, now + 62_000))
        assertFalse(repainting.due(897, now + 64_000))
        assertFalse("nothing there any more", repainting.due(0, now + 64_000))
        assertFalse(repainting.due(897, now + 64_000))
    }

    @Test fun aPictureThatDidNotArriveIsAskedForAgain() {
        val repainting = Repainting()
        assertTrue(repainting.due(900, now))
        repainting.again()
        assertFalse("not at once", repainting.due(900, now + 1999))
        assertTrue(repainting.due(900, now + 2000))
    }

    // ---- Taps ----

    private fun frame(scene: Int, room: Int, east: Int) = GamePanelFrame().apply {
        values[Field.Scene.ordinal] = scene
        values[Field.Room.ordinal] = room
        values[Field.East.ordinal] = east
    }

    private fun MapChange<String>.reads(shown: GamePanelFrame, next: GamePanelFrame) =
        next(shown, next, listOf(Field.Scene, Field.Room)) to listOf(next[Field.Scene], next[Field.Room], next[Field.East])

    @Test fun theOldMapStaysWithItsValuesUntilTheNextIsThere() {
        val map = MapChange<String>()
        assertEquals("first", map.loaded("first", all = true, toCome = false))
        assertEquals(null to listOf(6, 4, 100), map.reads(frame(6, 3, 99), frame(6, 4, 100)))

        map.begin(beside = true)
        val shown = frame(6, 4, 100)
        assertEquals(null to listOf(6, 4, 130), map.reads(shown, frame(7, 0, 130)))
        assertNull("not all of it", map.loaded("half", all = false, toCome = true))
        assertEquals(null to listOf(6, 4, 140), map.reads(shown, frame(7, 0, 140)))
        assertNull("it comes with the values that go with it", map.loaded("whole", all = true, toCome = false))
        assertEquals("whole" to listOf(7, 0, 150), map.reads(shown, frame(7, 0, 150)))
        assertEquals(null to listOf(7, 1, 160), map.reads(frame(7, 0, 150), frame(7, 1, 160)))
        assertEquals("later", map.loaded("later", all = true, toCome = false))
    }

    @Test fun theOldMapGoesWhenThereIsNoneToCome() {
        val map = MapChange<String>()
        map.begin(beside = true)
        assertNull(map.loaded("nothing", all = false, toCome = false))
        assertEquals("nothing" to listOf(7, 0, 150), map.reads(frame(6, 4, 100), frame(7, 0, 150)))
    }

    @Test fun theOldMapGoesAtOnceWhenHeIsSomewhereElse() {
        val map = MapChange<String>()
        map.begin(beside = true)
        assertNull(map.loaded("whole", all = true, toCome = false))
        map.begin(beside = false)
        assertEquals(null to listOf(9, 0, 150), map.reads(frame(6, 4, 100), frame(9, 0, 150)))
        assertEquals("other", map.loaded("other", all = false, toCome = true))
    }

    @Test fun aFingerThatStaysInPlaceIsATap() {
        val touch = Touch(100f, 200f, 16)
        assertTrue(touch.at(100f, 200f))
        assertTrue(touch.at(110f, 212f)) // 15.6 away
    }

    @Test fun aSwipeIsNoTapNorIsOneThatComesBack() {
        val swipe = Touch(100f, 200f, 16)
        assertFalse(swipe.at(112f, 212f)) // 17 away, though neither way by more than the slop
        assertFalse(swipe.at(100f, 200f))
    }

    // ---- The bar ----

    /** All letters are equally wide here, about what the phone's font and the BIOS's take on average. */
    private fun letters(size: Float, width: Float = .55f) = { text: String, scale: Float -> text.length * size * scale * width }

    @Test fun aTextGetsSmallerThenLosesPartsThenLetters() {
        val width = letters(10f, .6f) // 6 a letter
        val text = "FPS 59.94" + BarText.GAP + "Speed 100%" // 22 letters
        assertEquals(BarText(text, 1f), BarText.fit(text, 132f, width))
        assertEquals(BarText(text, .95f), BarText.fit(text, 131f, width))
        assertEquals(BarText(text, .75f), BarText.fit(text, 99.1f, width))
        assertEquals(BarText("FPS 59.94", 1f), BarText.fit(text, 98f, width))
        assertEquals(BarText("FPS 59.94", .9f), BarText.fit(text, 50f, width))
        assertEquals("a cut leaves no space before the dots", BarText("The…", .75f), BarText.fit("The gauges", 23f, width))
        assertEquals(BarText("", 1f), BarText.fit(text, 17f, width))
        assertEquals(BarText("", 1f), BarText.fit(text, -40f, width))
        assertEquals(BarText("", 1f), BarText.fit("", 0f, width))
    }

    /** What the bar says and what its switch is called, in every language. */
    private fun translations(): Map<String, Map<String, String>> {
        val main = generateSequence(File("").absoluteFile) { it.parentFile }
            .map { File(it, "platforms/android/app/src/main") }.first { it.isDirectory }
        val entry = Regex("\"(secondScreen\\.[^\"]*)\"\\s*(?:to|:)\\s*\"([^\"]*)\"")
        val files = File(main, "assets/i18n").listFiles()!!.toList() + File(main, "java/com/armsx2/i18n/I18n.kt")
        return files.associate { file ->
            file.name to entry.findAll(file.readText()).associate { it.groupValues[1] to it.groupValues[2] }
        }
    }

    // In the panel's own units: the Duo's second screen, and the Thor's, which is the narrowest of the handhelds.
    @Test fun theBarHasRoomForEveryLanguageOnEveryScreen() {
        val languages = translations()
        assertTrue("${languages.size}", languages.size > 15)
        for ((file, text) in languages) for (across in listOf(640, 472)) for (font in listOf(1f, 1.3f)) {
            val where = "$file on $across at $font"
            val width = letters(15 * font)
            fun fit(key: String, room: Float) = BarText.fit(text.getValue(key), room, width).also {
                assertTrue("$where: $it", width(it.text, it.scale) <= room)
            }
            val room = across - 28 - width("23:59", 1f) - width("CPU 99°   ⚡ 100%", 1f) - 24
            val waiting = fit("secondScreen.gauges.waiting", room).text
            assertTrue("$where: $waiting", waiting == text["secondScreen.gauges.waiting"] || waiting.length > 15)

            val switch = listOf("buttons", "gauges").maxOf { letters(14 * font)(text.getValue("secondScreen.page.$it"), 1f) }
            val beside = room - switch - 32 - 12
            assertTrue("$where: the switch has all of its text", beside >= 0)
            fit("secondScreen.gauges.paused", beside)
            if (font == 1f) assertEquals(where, 1f, fit("secondScreen.gauges.paused", beside).scale)
        }
    }

    // ---- Units ----

    @Test fun roadSpeedIsInMilesWhereRoadSignsAre() {
        for (country in listOf("US", "GB", "gb", "LR", "PR")) assertTrue(country, GamePanelRules.usesMiles(country))
        for (country in listOf("DE", "CA", "IE", "AU", "JP", "")) assertFalse(country, GamePanelRules.usesMiles(country))
    }

    // ---- Scaling ----

    private fun near(expected: Float, actual: Float) = assertEquals(expected, actual, 0.01f)

    @Test fun aDrawingOfItsOwnSizeIsNotScaled() {
        val fit = GamePanelFit(1280, 800)
        near(1f, fit.scale)
        near(0f, fit.offsetX)
        near(0f, fit.offsetY)
        near(0f, fit.left)
        near(1280f, fit.right)
        near(800f, fit.bottom)
    }

    // The sizes of the dual-screen handhelds and of a monitor, upright and on its side.
    @Test fun theDrawingFitsAnyViewWithOneScaleAndCentred() {
        for ((w, h) in listOf(1280 to 890, 1240 to 1010, 1920 to 1010, 1080 to 1850, 480 to 320, 3840 to 2160)) {
            val fit = GamePanelFit(w, h)
            val drawnWidth = 1280 * fit.scale
            val drawnHeight = 800 * fit.scale
            assertTrue("$w x $h", drawnWidth <= w + 0.01f && drawnHeight <= h + 0.01f)
            assertTrue("$w x $h touches two edges", w - drawnWidth < 0.01f || h - drawnHeight < 0.01f)
            near((w - drawnWidth) / 2, fit.offsetX)
            near((h - drawnHeight) / 2, fit.offsetY)
        }
    }

    @Test fun theBackgroundCoversTheWholeView() {
        val wide = GamePanelFit(2000, 800)
        near(-360f, wide.left)
        near(1640f, wide.right)
        near(0f, wide.top)
        near(800f, wide.bottom)
        val tall = GamePanelFit(640, 800)
        near(0f, tall.left)
        near(-400f, tall.top)
        near(1200f, tall.bottom)
    }

    @Test fun aTouchLandsOnWhatIsDrawnThere() {
        val fit = GamePanelFit(1920, 1010)
        for ((x, y) in listOf(0f to 0f, 706f to 400f, 1280f to 800f)) {
            near(x, fit.x(fit.offsetX + x * fit.scale))
            near(y, fit.y(fit.offsetY + y * fit.scale))
        }
    }

    @Test fun aViewWithoutASizeIsHarmless() {
        val fit = GamePanelFit(0, 0)
        near(0f, fit.scale)
        near(0f, fit.x(50f))
        near(0f, fit.y(50f))
    }

    @Test fun stretchedFitFillsBothAxesWithoutLetterboxing() {
        val fit = GamePanelFit(1920, 400, stretch = true)
        near(1920f / 1280f, fit.scaleX)
        near(400f / 800f, fit.scaleY)
        near(0f, fit.offsetX)
        near(0f, fit.offsetY)
        near(1280f, fit.x(1920f))
        near(800f, fit.y(400f))
    }

    // ---- Lists that have nothing in them ----

    @Test fun aPictureWithoutHeightIsOneThatGoes() {
        val receiver = PictureReceiver(MidnightClubGauges())
        receiver.accept("course", 8, 0, -1, IntArray(0))
        assertEquals(setOf("course"), receiver.gone)
        assertTrue(receiver.textures.isEmpty())
    }
}
