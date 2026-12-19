package com.armsx2.ui.settings

import com.armsx2.config.valueDiffers
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * Which mark a settings row gets. Getting this wrong does not crash anything, it tells the player
 * something false: that a value is the game database's when it is not, or that it is a default
 * when it is not.
 */
class OverrideMarkTest {
    @Test
    fun picturePreferencesStayNeutralRegardlessOfSource() {
        for (field in listOf("upscaleFloat", "aspectRatio", "displayBilinear")) {
            assertEquals(OverrideMark.None, decideMark(false, false, false, gameDiffersFromGlobal = true, field = field))
            assertEquals(OverrideMark.None, decideMark(true, false, true, field = field))
            assertEquals(OverrideMark.None, decideMark(false, false, true, field = field))
        }
        assertEquals(OverrideMark.User, decideMark(false, false, false, gameDiffersFromGlobal = true, field = "accurateBlendingUnit"))
    }

    private fun mark(
        gameDbSetsIt: Boolean = false,
        overridesDatabase: Boolean = false,
        differsFromDefault: Boolean = false,
        gameDiffersFromGlobal: Boolean? = null,
    ) = decideMark(gameDbSetsIt, overridesDatabase, differsFromDefault, gameDiffersFromGlobal)

    @Test
    fun aValueAtItsDefaultHasNoMark() {
        assertEquals(OverrideMark.None, mark())
    }

    @Test
    fun aValueThatIsNotTheDefaultIsRed() {
        assertEquals(OverrideMark.User, mark(differsFromDefault = true))
    }

    @Test
    fun theDatabasesValueIsPurple() {
        assertEquals(OverrideMark.GameDb, mark(gameDbSetsIt = true))
    }

    @Test
    fun aDatabaseValueThatIsNotTheDefaultIsPurpleNotRed() {
        // The row shows what the game runs, so a database value that is not the default is purple, not red.
        assertEquals(OverrideMark.GameDb, mark(gameDbSetsIt = true, differsFromDefault = true))
    }

    @Test
    fun anOverrideOfTheDatabaseIsRedEvenAtTheFactoryDefault() {
        // For a setting the database sets, the game's default is the database's value.
        assertEquals(OverrideMark.User, mark(overridesDatabase = true, differsFromDefault = false))
    }

    // ---- on a game's screen (gameDiffersFromGlobal is null on the global screen)

    @Test
    fun aGamesOwnValueIsRedWhenItDiffersFromGlobal() {
        assertEquals(OverrideMark.User, mark(gameDiffersFromGlobal = true, differsFromDefault = false))
        assertEquals(OverrideMark.User, mark(gameDiffersFromGlobal = true, differsFromDefault = true))
    }

    @Test
    fun aGamesOwnValuePutBackAtGlobalHasNoMark() {
        // Set back to the global value, the game runs what it would inherit: the row clears.
        assertEquals(OverrideMark.None, mark(gameDiffersFromGlobal = false, differsFromDefault = false))
        assertEquals(OverrideMark.None, mark(gameDiffersFromGlobal = false, differsFromDefault = true))
    }

    @Test
    fun aValueTheGameTakesFromGlobalHasNoMarkWhateverItIs() {
        // Global's value is not the game's doing, so a changed global setting marks no game's row.
        assertEquals(OverrideMark.None, mark(gameDiffersFromGlobal = false, differsFromDefault = true))
        assertEquals(OverrideMark.None, mark(gameDiffersFromGlobal = false, differsFromDefault = false))
    }

    @Test
    fun theDatabasesValueIsPurpleOnAGamesScreen() {
        assertEquals(OverrideMark.GameDb, mark(gameDbSetsIt = true, gameDiffersFromGlobal = false, differsFromDefault = true))
    }

    @Test
    fun anOverrideOfTheDatabaseIsRedOnAGamesScreen() {
        assertEquals(OverrideMark.User, mark(overridesDatabase = true, gameDiffersFromGlobal = true))
    }

    @Test
    fun theGlobalScreenMarksWhatIsNotTheFactoryDefault() {
        assertEquals(OverrideMark.User, mark(gameDiffersFromGlobal = null, differsFromDefault = true))
        assertEquals(OverrideMark.None, mark(gameDiffersFromGlobal = null, differsFromDefault = false))
    }

    @Test
    fun valuesWithTheSameTextDoNotDiffer() {
        // A float out of toJson and the same number read back from stored text.
        assertFalse(valueDiffers(1.5f, 1.5))
        assertFalse(valueDiffers(true, true))
        assertFalse(valueDiffers(3, 3))
    }

    @Test
    fun valuesWithDifferentTextDiffer() {
        assertTrue(valueDiffers(3, 4))
        assertTrue(valueDiffers(true, false))
        assertTrue(valueDiffers("Sockets", "Auto"))
    }

    @Test
    fun aFieldMissingOnEitherSideIsNoDifference() {
        assertFalse(valueDiffers(null, 3))
        assertFalse(valueDiffers(3, null))
        assertFalse(valueDiffers(null, null))
    }
}
