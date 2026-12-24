// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.touch

import com.armsx2.EmuState
import com.armsx2.config.FakeSharedPreferences
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.gameWithSerial
import java.io.File
import org.json.JSONObject
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

/** A touch profile holds a landscape and a portrait layout: which one is shown and saved, and the copies in the data folder. */
class TouchProfilesTest {
    @get:Rule val root = TemporaryFolder()

    /** The default layout with the cross button at [x]; [cross] tells which layout one is. */
    private fun layout(x: Float) =
        TouchLayout(TouchLayout.default().buttons.map { if (it.id == TouchButtonId.CROSS) it.copy(xFrac = x) else it })
    private fun cross(layout: TouchLayout) = layout.buttons.single { it.id == TouchButtonId.CROSS }.xFrac

    private val wide = 0.1f
    private val tall = 0.2f
    private val raceWide = 0.3f
    private val raceTall = 0.4f
    private val edited = 0.5f
    private val turnedEdit = 0.8f
    private val defaultWide = cross(TouchLayout.default())
    private val defaultTall = cross(TouchLayout.defaultPortrait())

    private fun profile(name: String, landscape: Float, portrait: Float? = null) =
        TouchProfile(name, layout(landscape), portrait?.let(::layout))

    @Before fun twoProfiles() {
        MainActivityRuntime.prefs = FakeSharedPreferences(folderChecked = true)
        dataFolder(root.root.path)
        folder.deleteRecursively()
        MainActivityRuntime.eState.value = EmuState.STOPPED
        TouchControls.discardEdits()
        profiles(profile("Default", wide, tall), profile("Racing", raceWide, raceTall))
    }

    @After fun landscapeAndNoGame() {
        dataFolder(null)
        TouchControls.portrait.value = false
        MainActivityRuntime.eState.value = EmuState.STOPPED
        MainActivityRuntime.currentGame.value = null
    }

    private fun profiles(vararg list: TouchProfile) {
        TouchControls.profiles.clear()
        TouchControls.profiles.addAll(list)
        TouchControls.activeProfileName.value = list.first().name
    }

    private fun hold(portrait: Boolean) {
        TouchControls.portrait.value = portrait
        TouchControls.applyActiveProfileForOrientation()
    }

    private fun edit() {
        TouchControls.activeLayout.value = layout(edited)
    }

    /** The game with [serial] is paused for an edit, with these layouts of its own. */
    private fun pausedGame(landscape: Float? = null, portrait: Float? = null, serial: String = SERIAL) {
        MainActivityRuntime.currentGame.value = gameWithSerial(serial)
        MainActivityRuntime.eState.value = EmuState.PAUSED
        val key = "touch.layout.game.$serial"
        MainActivityRuntime.prefs.edit()
            .putString(key, landscape?.let { layout(it).toJson().toString() })
            .putString("$key.portrait", portrait?.let { layout(it).toJson().toString() })
            .apply()
        TouchControls.applyForSerial(serial)
    }

    /** The landscape and the portrait layout the game with [serial] has of its own. */
    private fun savedForGame(serial: String = SERIAL) = listOf("", ".portrait").map { orientation ->
        MainActivityRuntime.prefs.getString("touch.layout.game.$serial$orientation", null)
            ?.let { cross(TouchLayout.fromJson(JSONObject(it))) }
    }

    private fun shown() = cross(TouchControls.activeLayout.value)

    /** The landscape and the portrait layout saved under [name]. */
    private fun saved(name: String) =
        TouchControls.profiles.single { it.name == name }.let { listOf(cross(it.layout), it.portraitLayout?.let(::cross)) }

    // ---- What is shown ----

    @Test fun pickingAProfileShowsItsLayoutForTheScreen() {
        hold(portrait = true)
        TouchControls.switchProfile("Racing")
        assertEquals(raceTall, shown())
        hold(portrait = false)
        TouchControls.switchProfile("Default")
        assertEquals(wide, shown())
    }

    @Test fun deletingTheProfileInUseShowsTheNextOnesLayoutForTheScreen() {
        TouchControls.switchProfile("Racing")
        hold(portrait = true)
        TouchControls.deleteProfile("Racing")
        assertEquals("Default", TouchControls.activeProfileName.value)
        assertEquals(tall, shown())
    }

    @Test fun aGameWithoutALayoutOfItsOwnStartsWithTheDefaultProfilesForTheScreen() {
        TouchControls.portrait.value = true
        TouchControls.applyForSerial("SLUS-20001")
        assertEquals(tall, shown())
        TouchControls.portrait.value = false
        TouchControls.applyForSerial("SLUS-20001")
        assertEquals(wide, shown())
    }

    @Test fun aGameWithAProfileOfItsOwnStartsWithThatProfilesLayoutForTheScreen() {
        MainActivityRuntime.prefs.edit().putString("touch.active.game.SLUS-20001", "Racing").apply()
        TouchControls.portrait.value = true
        TouchControls.applyForSerial("SLUS-20001")
        assertEquals("Racing", TouchControls.activeProfileName.value)
        assertEquals(raceTall, shown())
        TouchControls.portrait.value = false
        TouchControls.applyForSerial("SLUS-20001")
        assertEquals(raceWide, shown())
    }

    @Test fun aDiscWithoutASerialTurnsTheProfileInUseWithTheScreen() {
        MainActivityRuntime.eState.value = EmuState.RUNNING
        TouchControls.switchProfile("Racing")
        for ((portrait, expected) in listOf(true to raceTall, false to raceWide)) {
            TouchControls.portrait.value = portrait
            TouchControls.applyForSerial(null)
            assertEquals(expected, shown())
            assertEquals("Racing", TouchControls.activeProfileName.value)
        }
    }

    @Test fun aDiscWithoutASerialKeepsTheLayoutOnScreenWhilePlayGoesOn() {
        // An edit there has no game to be saved for, and lasts as long as the game does.
        MainActivityRuntime.eState.value = EmuState.PAUSED
        edit()
        TouchControls.applyForSerial(null)
        assertEquals(edited, shown())
    }

    @Test fun aGamesOwnLayoutComesBeforeTheProfiles() {
        MainActivityRuntime.prefs.edit().putString("touch.layout.game.SLUS-20001", layout(edited).toJson().toString()).apply()
        TouchControls.portrait.value = true
        TouchControls.applyForSerial("SLUS-20001")
        assertEquals(edited, shown())
    }

    @Test fun aProfileSavedBeforePortraitLayoutsShowsItsOnlyLayoutInPortrait() {
        val old = TouchProfile.fromJson(JSONObject().put("name", "Old").put("layout", layout(raceWide).toJson()))
        assertNull(old.portraitLayout)
        profiles(profile("Default", wide, tall), old)
        TouchControls.portrait.value = true
        TouchControls.switchProfile("Old")
        assertEquals(raceWide, shown())
    }

    // ---- Save As ----

    @Test fun saveAsFromPortraitKeepsTheLandscapeLayoutOfTheProfileInUse() {
        hold(portrait = true)
        edit()
        TouchControls.saveAsNewProfile("New")
        assertEquals(listOf(wide, edited), saved("New"))
        assertEquals(listOf(wide, tall), saved("Default"))
    }

    @Test fun saveAsFromLandscapeKeepsThePortraitLayoutOfTheProfileInUse() {
        hold(portrait = false)
        edit()
        TouchControls.saveAsNewProfile("New")
        assertEquals(listOf(edited, tall), saved("New"))
    }

    @Test fun saveAsOverAProfileKeepsItsOtherOrientation() {
        for ((portrait, expected) in listOf(false to listOf(edited, raceTall), true to listOf(raceWide, edited))) {
            twoProfiles()
            hold(portrait)
            edit()
            TouchControls.saveAsNewProfile("Racing")
            assertEquals(expected, saved("Racing"))
            assertEquals(listOf("Default", "Racing"), TouchControls.profiles.map { it.name })
        }
    }

    @Test fun aNameIsTakenByASavedProfile() {
        val taken = listOf("Racing", " Racing ", "Default", "racing", "New", "").filter(TouchControls::isProfileNameTaken)
        assertEquals(listOf("Racing", " Racing ", "Default"), taken)
    }

    @Test fun saveAsWithoutAPortraitLayoutAnywhereLeavesItOut() {
        profiles(profile("Default", wide))
        hold(portrait = false)
        edit()
        TouchControls.saveAsNewProfile("New")
        assertEquals(listOf(edited, null), saved("New"))
    }

    @Test fun saveAsAfterResetSavesTheDefaultsForBothOrientations() {
        for (portrait in listOf(true, false)) {
            twoProfiles()
            hold(portrait)
            TouchControls.resetActiveToDefault()
            TouchControls.saveAsNewProfile("New")
            assertEquals(listOf(defaultWide, defaultTall), saved("New"))
        }
    }

    @Test fun saveAsInAGameTakesItsOwnLayoutForTheOtherOrientation() {
        for ((portrait, expected) in listOf(false to listOf(edited, 0.7f), true to listOf(0.6f, edited))) {
            twoProfiles()
            TouchControls.portrait.value = portrait
            pausedGame(landscape = 0.6f, portrait = 0.7f)
            edit()
            TouchControls.saveAsNewProfile("New")
            assertEquals(expected, saved("New"))
            assertEquals(listOf(wide, tall), saved("Default"))
        }
    }

    @Test fun saveAsInAGameWithoutALayoutForTheOtherOrientationTakesTheProfiles() {
        pausedGame(landscape = 0.6f)
        edit()
        TouchControls.saveAsNewProfile("New")
        assertEquals(listOf(edited, tall), saved("New"))
    }

    @Test fun saveAsInAGameAfterPickingAProfileTakesThatProfiles() {
        pausedGame(landscape = 0.6f, portrait = 0.7f)
        TouchControls.switchProfile("Racing")
        edit()
        TouchControls.saveAsNewProfile("New")
        assertEquals(listOf(edited, raceTall), saved("New"))
    }

    @Test fun saveAsOutsideAGameTakesNothingFromTheLastOne() {
        pausedGame(landscape = 0.6f, portrait = 0.7f)
        MainActivityRuntime.eState.value = EmuState.STOPPED
        hold(portrait = false)
        edit()
        TouchControls.saveAsNewProfile("New")
        assertEquals(listOf(edited, tall), saved("New"))
    }

    @Test fun aResetEndsWithThePickOfAnotherProfile() {
        for (pick in listOf<() -> Unit>({ TouchControls.switchProfile("Racing") }, { TouchControls.deleteProfile("Default") })) {
            twoProfiles()
            hold(portrait = false)
            TouchControls.resetActiveToDefault()
            pick()
            edit()
            TouchControls.saveLiveLayoutToActive()
            assertEquals(listOf(edited, raceTall), saved("Racing"))
        }
    }

    @Test fun aResetEndsWithSaveAs() {
        hold(portrait = false)
        TouchControls.resetActiveToDefault()
        edit()
        TouchControls.saveAsNewProfile("New")
        hold(portrait = true)
        TouchControls.activeLayout.value = layout(0.6f)
        TouchControls.saveLiveLayoutToActive()
        assertEquals(listOf(edited, 0.6f), saved("New"))
    }

    @Test fun aResetOutsideAGameIsOverOnceItIsSavedAsAProfile() {
        // "Old" has no portrait layout: it shows the landscape one until portrait is saved.
        profiles(profile("Default", wide, tall), profile("Old", raceWide))
        hold(portrait = false)
        TouchControls.resetActiveToDefault()
        TouchControls.saveAsNewProfile("New")
        TouchControls.saveAsNewProfile("Old")
        TouchControls.saveLiveLayoutToActive()
        assertEquals(listOf(defaultWide, null), saved("Old"))
    }

    @Test fun saveAfterResetAndSaveAsReplacesBothLayoutsOfTheGame() {
        for ((portrait, expected) in listOf(false to listOf(edited, defaultTall), true to listOf(defaultWide, edited))) {
            twoProfiles()
            TouchControls.portrait.value = portrait
            pausedGame(landscape = 0.6f, portrait = 0.7f)
            TouchControls.resetActiveToDefault()
            edit()
            TouchControls.saveAsNewProfile("New")
            assertEquals(expected, saved("New"))
            assertEquals(listOf(0.6f, 0.7f), savedForGame())
            TouchControls.saveLiveLayoutToActive()
            assertEquals(expected, savedForGame())
        }
    }

    @Test fun saveAfterSaveAsInAGameKeepsItsLayoutForTheOtherOrientation() {
        pausedGame(landscape = 0.6f, portrait = 0.7f)
        edit()
        TouchControls.saveAsNewProfile("New")
        TouchControls.saveLiveLayoutToActive()
        assertEquals(listOf(edited, 0.7f), savedForGame())
    }

    /** In a game with these layouts of its own: Reset, an edit in landscape, Save As "New", and then the screen is
     *  turned and portrait edited too. */
    private fun resetSavedAsNewThenTurned(landscape: Float?, portrait: Float?) {
        twoProfiles()
        TouchControls.portrait.value = false
        pausedGame(landscape, portrait)
        TouchControls.resetActiveToDefault()
        edit()
        TouchControls.saveAsNewProfile("New")
        TouchControls.portrait.value = true
        TouchControls.applyForSerial(SERIAL)
        TouchControls.activeLayout.value = layout(turnedEdit)
    }

    @Test fun saveAsAgainAfterATurnKeepsWhatTheFirstOneSaved() {
        for (own in listOf(0.6f to 0.7f, null to null)) {
            resetSavedAsNewThenTurned(own.first, own.second)
            TouchControls.saveAsNewProfile("New")
            assertEquals(listOf(edited, turnedEdit), saved("New"))
            TouchControls.saveLiveLayoutToActive()
            assertEquals(listOf(edited, turnedEdit), savedForGame())
        }
    }

    @Test fun saveAfterSaveAsAndATurnGivesTheGameWhatSaveAsSaved() {
        for (own in listOf(0.6f to 0.7f, null to null)) {
            resetSavedAsNewThenTurned(own.first, own.second)
            TouchControls.saveLiveLayoutToActive()
            assertEquals(listOf(edited, turnedEdit), savedForGame())
            assertEquals(listOf(edited, defaultTall), saved("New"))
        }
    }

    @Test fun saveAsUnderAnotherNameAfterATurnTakesWhatTheFirstOneSaved() {
        resetSavedAsNewThenTurned(0.6f, 0.7f)
        TouchControls.saveAsNewProfile("Other")
        assertEquals(listOf(edited, turnedEdit), saved("Other"))
        TouchControls.saveLiveLayoutToActive()
        assertEquals(listOf(edited, turnedEdit), savedForGame())
    }

    @Test fun saveAsOverAnotherProfileAfterATurnKeepsItsOtherOrientation() {
        resetSavedAsNewThenTurned(0.6f, 0.7f)
        TouchControls.saveAsNewProfile("Racing")
        assertEquals(listOf(raceWide, turnedEdit), saved("Racing"))
        assertEquals(listOf(edited, defaultTall), saved("New"))
    }

    @Test fun aSecondResetAfterSaveAsIsForBothOrientationsAgain() {
        resetSavedAsNewThenTurned(0.6f, 0.7f)
        TouchControls.resetActiveToDefault()
        TouchControls.saveLiveLayoutToActive()
        assertEquals(listOf(defaultWide, defaultTall), savedForGame())
    }

    @Test fun aResetSavedAsAProfileEndsWithDiscardAndWithThePickOfAnother() {
        for (end in listOf<() -> Unit>(TouchControls::discardEdits, { TouchControls.switchProfile("Racing") })) {
            resetSavedAsNewThenTurned(0.6f, 0.7f)
            end()
            edit()
            TouchControls.saveLiveLayoutToActive()
            assertEquals(listOf(0.6f, edited), savedForGame())
        }
    }

    @Test fun aResetSavedAsAProfileIsNotForTheNextGame() {
        pausedGame(landscape = 0.6f, portrait = 0.7f)
        TouchControls.resetActiveToDefault()
        TouchControls.saveAsNewProfile("New")
        pausedGame(landscape = 0.6f, portrait = 0.7f, serial = "SLUS-20002")
        edit()
        TouchControls.saveLiveLayoutToActive()
        assertEquals(listOf(edited, 0.7f), savedForGame("SLUS-20002"))
    }

    /** The screen of the running game is turned. */
    private fun turn(serial: String? = SERIAL) {
        TouchControls.portrait.value = !TouchControls.portrait.value
        TouchControls.applyForSerial(serial)
    }

    @Test fun aTurnAfterResetInAGameShowsTheDefaultAndSaveStoresBoth() {
        for (portrait in listOf(false, true)) {
            twoProfiles()
            TouchControls.portrait.value = portrait
            pausedGame(landscape = 0.6f, portrait = 0.7f)
            TouchControls.resetActiveToDefault()
            turn()
            assertEquals(if (portrait) defaultWide else defaultTall, shown())
            TouchControls.saveLiveLayoutToActive()
            assertEquals(listOf(defaultWide, defaultTall), savedForGame())
        }
    }

    @Test fun aTurnAfterResetOutsideAGameShowsTheDefaultAndSaveStoresBoth() {
        for (portrait in listOf(false, true)) {
            twoProfiles()
            hold(portrait)
            TouchControls.resetActiveToDefault()
            hold(!portrait)
            assertEquals(if (portrait) defaultWide else defaultTall, shown())
            TouchControls.saveLiveLayoutToActive()
            assertEquals(listOf(defaultWide, defaultTall), saved("Default"))
        }
    }

    @Test fun aTurnAfterResetInAGameWithoutASerialShowsTheDefault() {
        MainActivityRuntime.eState.value = EmuState.PAUSED
        hold(portrait = false)
        TouchControls.resetActiveToDefault()
        turn(serial = null)
        assertEquals(defaultTall, shown())
    }

    @Test fun aTurnAfterSaveAsOfAResetShowsTheProfileSaved() {
        TouchControls.portrait.value = false
        pausedGame(landscape = 0.6f, portrait = 0.7f)
        TouchControls.resetActiveToDefault()
        edit()
        TouchControls.saveAsNewProfile("New")
        turn()
        assertEquals(defaultTall, shown())
        turn()
        assertEquals(edited, shown())
        assertEquals("New", TouchControls.activeProfileName.value)
    }

    @Test fun aTapOnTheProfileAResetWasSavedAsDoesNotEndIt() {
        for (turned in listOf(false, true)) {
            twoProfiles()
            TouchControls.portrait.value = false
            pausedGame(landscape = 0.6f, portrait = 0.7f)
            TouchControls.resetActiveToDefault()
            edit()
            TouchControls.saveAsNewProfile("New")
            if (turned) turn()
            TouchControls.switchProfile("New")
            TouchControls.saveLiveLayoutToActive()
            assertEquals(listOf(edited, defaultTall), savedForGame())
        }
    }

    @Test fun aResetIsNotForTheNextGame() {
        TouchControls.portrait.value = false
        pausedGame(landscape = 0.6f, portrait = 0.7f)
        TouchControls.resetActiveToDefault()
        pausedGame(landscape = 0.6f, portrait = 0.7f, serial = "SLUS-20002")
        assertEquals(0.6f, shown())
        edit()
        TouchControls.saveLiveLayoutToActive()
        assertEquals(listOf(edited, 0.7f), savedForGame("SLUS-20002"))
        assertEquals(listOf(0.6f, 0.7f), savedForGame())
    }

    @Test fun aResetInAGameIsNotForTheProfilesOnceItHasEnded() {
        TouchControls.portrait.value = false
        pausedGame(landscape = 0.6f, portrait = 0.7f)
        TouchControls.resetActiveToDefault()
        MainActivityRuntime.eState.value = EmuState.STOPPED
        hold(portrait = false)
        assertEquals(wide, shown())
        edit()
        TouchControls.saveLiveLayoutToActive()
        assertEquals(listOf(edited, tall), saved("Default"))
        // Nor for the same game when it is started again.
        pausedGame(landscape = 0.6f, portrait = 0.7f)
        assertEquals(0.6f, shown())
    }

    @Test fun aResetOfAProfileIsNotForAGameStartedMeanwhile() {
        hold(portrait = false)
        TouchControls.resetActiveToDefault()
        pausedGame(landscape = 0.6f, portrait = 0.7f)
        assertEquals(0.6f, shown())
        edit()
        TouchControls.saveLiveLayoutToActive()
        assertEquals(listOf(edited, 0.7f), savedForGame())
    }

    @Test fun aResetThatIsSavedOrDiscardedIsOver() {
        for (end in listOf(TouchControls::saveLiveLayoutToActive, TouchControls::discardEdits, TouchControls::exitEditMode)) {
            twoProfiles()
            hold(portrait = false)
            TouchControls.resetActiveToDefault()
            end()
            profiles(profile("Default", wide, tall))
            hold(portrait = true)
            assertEquals(tall, shown())
        }
    }

    @Test fun aResetEndsWithThePickOfAProfileInAGame() {
        pausedGame(landscape = 0.6f, portrait = 0.7f)
        TouchControls.resetActiveToDefault()
        TouchControls.switchProfile("Racing")
        TouchControls.saveLiveLayoutToActive()
        assertEquals(listOf(raceWide, 0.7f), savedForGame())
    }

    @Test fun aResetOutlivesTheDeletionOfAProfileNotInUse() {
        hold(portrait = false)
        TouchControls.resetActiveToDefault()
        TouchControls.deleteProfile("Racing")
        TouchControls.saveLiveLayoutToActive()
        assertEquals(listOf(defaultWide, defaultTall), saved("Default"))
    }

    @Test fun saveAfterResetSavesTheDefaultForTheOtherOrientation() {
        hold(portrait = false)
        TouchControls.resetActiveToDefault()
        edit()
        TouchControls.saveLiveLayoutToActive()
        assertEquals(listOf(edited, defaultTall), saved("Default"))
    }

    @Test fun saveKeepsTheOtherOrientation() {
        hold(portrait = true)
        edit()
        TouchControls.saveLiveLayoutToActive()
        assertEquals(listOf(wide, edited), saved("Default"))
    }

    // ---- The copies in the data folder ----

    private val folder get() = File(root.root, "inputprofiles")

    private fun dataFolder(path: String?) = MainActivityRuntime::class.java.getDeclaredField("lastInitDataRoot")
        .apply { isAccessible = true }.set(null, path)

    /** A change of any touch setting, which writes the copies too. */
    private fun changeASetting() = TouchControls.setGridSnap(true)

    /** The app started again: with what it had stored, or [moved] to another phone with nothing but the data folder. */
    private fun startAgain(moved: Boolean = false) {
        if (moved) MainActivityRuntime.prefs = FakeSharedPreferences(folderChecked = true)
        TouchControls::class.java.getDeclaredField("loaded").apply { isAccessible = true }.setBoolean(null, false)
        TouchControls.ensureLoaded()
    }

    private fun files() = folder.list()!!.sorted()
    private fun names() = TouchControls.profiles.map { it.name }.sorted()
    private fun put(file: String, text: String) = File(folder.apply { mkdirs() }, file).writeText(text)
    private fun put(file: String, profile: TouchProfile) = put(file, profile.toJson().toString())
    private fun fileOf(name: String) = files().single { JSONObject(File(folder, it).readText()).getString("name") == name }

    @Test fun profilesWhoseNamesDifferOnlyInOtherLettersHaveACopyEach() {
        val list = listOf(profile("سباق", wide, tall), profile("قتال", raceWide), profile("レース", edited))
        profiles(*list.toTypedArray())
        changeASetting()
        startAgain(moved = true)
        assertEquals(list.sortedBy { it.name }, TouchControls.profiles.sortedBy { it.name })
    }

    @Test fun profilesWhoseNamesDifferOnlyInCaseHaveACopyEach() {
        // A phone's shared storage and an SD card take the two names for one file.
        profiles(profile("GT", wide), profile("gt", raceWide))
        changeASetting()
        assertEquals(2, files().map { it.lowercase() }.distinct().size)
    }

    @Test fun aCopyUnderItsNameAloneIsReadAndReplaced() {
        val old = profile("Racing", raceWide, raceTall)
        put("Racing.touch.json", old)
        startAgain(moved = true)
        assertEquals(listOf(old), TouchControls.profiles.toList())
        changeASetting()
        assertEquals(1, files().size)
        startAgain(moved = true)
        assertEquals(listOf(old), TouchControls.profiles.toList())
    }

    @Test fun aDeletedProfilesCopyGoes() {
        changeASetting()
        assertEquals(2, files().size)
        TouchControls.deleteProfile("Racing")
        assertEquals(1, files().size)
        startAgain(moved = true)
        assertEquals(listOf("Default"), names())
    }

    @Test fun aFileThatIsNotAProfileIsLeftAlone() {
        val others = mapOf(
            "slip.touch.json" to "{\"name\": \"Mine\", \"layout\": {",
            "other.touch.json" to "{\"speed\": 3}",
            "pad.pad.json" to "{}",
        )
        others.forEach { (name, text) -> put(name, text) }
        changeASetting()
        assertEquals(others, others.mapValues { (name, _) -> File(folder, name).takeIf { it.isFile }?.readText() })
        startAgain()
        assertEquals(listOf("Default", "Racing"), names())
    }

    @Test fun aFilePutInWhileTheAppRunsBecomesAProfile() {
        changeASetting()
        put("friend.touch.json", profile("Friend", 0.6f, 0.7f))
        changeASetting()
        for (moved in listOf(false, true)) {
            assertEquals(listOf("Default", "Friend", "Racing"), names())
            assertEquals(listOf(0.6f, 0.7f), saved("Friend"))
            startAgain(moved)
        }
    }

    @Test fun aFileWithANameInUseAndOtherLayoutsBecomesAnotherProfile() {
        for (ownFile in listOf(false, true)) for (whileItRuns in listOf(true, false)) {
            twoProfiles()
            changeASetting()
            put(if (ownFile) fileOf("Racing") else "friend.touch.json", profile("Racing", 0.6f, 0.7f))
            if (!whileItRuns) startAgain()
            changeASetting()
            for (moved in listOf(false, true, false)) {
                assertEquals(listOf("Default", "Racing", "Racing (2)"), names())
                assertEquals(listOf(raceWide, raceTall), saved("Racing"))
                assertEquals(listOf(0.6f, 0.7f), saved("Racing (2)"))
                startAgain(moved)
                changeASetting()
            }
        }
    }

    @Test fun aProfileThatCameFromAFileCanBeEditedAndDeleted() {
        changeASetting()
        put("friend.touch.json", profile("Friend", 0.6f, 0.7f))
        put("racing.touch.json", profile("Racing", 0.6f, 0.7f))
        startAgain()
        assertEquals(listOf("Default", "Friend", "Racing", "Racing (2)"), names())
        for (name in listOf("Friend", "Racing (2)")) {
            TouchControls.switchProfile(name)
            edit()
            TouchControls.saveLiveLayoutToActive()
            assertEquals(listOf(edited, 0.7f), saved(name))
        }
        startAgain()
        assertEquals(listOf("Default", "Friend", "Racing", "Racing (2)"), names())
        TouchControls.deleteProfile("Friend")
        TouchControls.deleteProfile("Racing (2)")
        startAgain()
        assertEquals(listOf("Default", "Racing"), names())
        assertEquals(2, files().size)
    }

    @Test fun theProfilesOfAnOlderVersionStayOneEachWhenTheirButtonsAreChanged() {
        // The pause button in the middle and the pressure button shown: both are changed once, at the start.
        fun of(layout: TouchLayout, id: TouchButtonId) = layout.buttons.single { it.id == id }
        profiles(TouchProfile("Default", TouchLayout(TouchLayout.default().buttons.map {
            when (it.id) {
                TouchButtonId.PAUSE -> it.copy(xFrac = 0.48f, yFrac = 0.5f)
                TouchButtonId.PRESSURE -> it.copy(enabled = true)
                else -> it
            }
        })))
        changeASetting()
        startAgain()
        assertEquals(listOf("Default"), names())
        val layout = TouchControls.profiles.single().layout
        assertEquals(TouchControls.PAUSE_DEFAULT_X, of(layout, TouchButtonId.PAUSE).xFrac)
        assertEquals(false, of(layout, TouchButtonId.PRESSURE).enabled)
        assertEquals(1, files().size)
    }

    @Test fun theNameOfAFilePutInWhileTheAppRunsIsTaken() {
        put("friend.touch.json", profile("Friend", 0.6f, 0.7f))
        assertTrue(TouchControls.isProfileNameTaken("Friend"))
        edit()
        TouchControls.saveAsNewProfile("Friend")
        assertEquals(listOf("Default", "Friend", "Racing"), names())
        assertEquals(listOf(edited, 0.7f), saved("Friend"))
    }

    @Test fun aCopyThatCanNoLongerBeReadStaysAndTheProfileGetsAnotherOne() {
        changeASetting()
        val slip = "{\"name\": \"Racing\", \"layout\": {"
        val file = fileOf("Racing")
        put(file, slip)
        TouchControls.switchProfile("Racing")
        edit()
        TouchControls.saveLiveLayoutToActive()
        assertEquals(slip, File(folder, file).readText())
        startAgain(moved = true)
        assertEquals(listOf(edited, raceTall), saved("Racing"))
        // Once the slip is gone, the file counts again.
        put(file, profile("Racing", 0.6f, 0.7f))
        changeASetting()
        assertEquals(listOf("Default", "Racing", "Racing (2)"), names())
        assertEquals(3, files().size)
    }

    private companion object {
        const val SERIAL = "SLUS-20001"
    }
}
