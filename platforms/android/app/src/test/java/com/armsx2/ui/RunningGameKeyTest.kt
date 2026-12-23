package com.armsx2.ui

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

/** The key a game started without a library entry stores its settings under, from the core's name for it. */
class RunningGameKeyTest {
    @Test
    fun aDiscsKeyIsItsBareSerial() {
        assertEquals("SLUS-21621", InGameOverlay.gameKey("SLUS-21621 (A422BB13)", arcade = false))
    }

    @Test
    fun nothingInTheDriveHasNoKey() {
        assertNull(InGameOverlay.gameKey(" (00000000)", arcade = false))
        assertNull(InGameOverlay.gameKey(" (A422BB13)", arcade = false))
    }

    @Test
    fun theBiosHasNoKeyThoughItReportsASerial() {
        assertNull(InGameOverlay.gameKey("20040614-100909 (00000000)", arcade = false))
    }

    @Test
    fun anArcadeGameHasItsOwnThoughItsCrcIsZero() {
        assertEquals("NM00012", InGameOverlay.gameKey("NM00012 (00000000)", arcade = true))
    }
}
