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
    private fun mark(
        gameDbSetsIt: Boolean = false,
        overridesDatabase: Boolean = false,
        differsFromDefault: Boolean = false,
        gamesOwn: Boolean? = null,
    ) = decideMark(gameDbSetsIt, overridesDatabase, differsFromDefault, gamesOwn)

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

    // ---- on a game's screen (gamesOwn is null on the global screen)

    @Test
    fun aGamesOwnValueIsRedEvenAtTheFactoryDefault() {
        // Set back to the default for this game, it no longer follows global: the row has to say so.
        assertEquals(OverrideMark.User, mark(gamesOwn = true, differsFromDefault = false))
        assertEquals(OverrideMark.User, mark(gamesOwn = true, differsFromDefault = true))
    }

    @Test
    fun aValueTheGameTakesFromGlobalHasNoMarkWhateverItIs() {
        // Global's value is not the game's doing, so a changed global setting marks no game's row.
        assertEquals(OverrideMark.None, mark(gamesOwn = false, differsFromDefault = true))
        assertEquals(OverrideMark.None, mark(gamesOwn = false, differsFromDefault = false))
    }

    @Test
    fun theDatabasesValueIsPurpleOnAGamesScreen() {
        assertEquals(OverrideMark.GameDb, mark(gameDbSetsIt = true, gamesOwn = false, differsFromDefault = true))
    }

    @Test
    fun anOverrideOfTheDatabaseIsRedOnAGamesScreen() {
        assertEquals(OverrideMark.User, mark(overridesDatabase = true, gamesOwn = true))
    }

    @Test
    fun theGlobalScreenMarksWhatIsNotTheFactoryDefault() {
        assertEquals(OverrideMark.User, mark(gamesOwn = null, differsFromDefault = true))
        assertEquals(OverrideMark.None, mark(gamesOwn = null, differsFromDefault = false))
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
