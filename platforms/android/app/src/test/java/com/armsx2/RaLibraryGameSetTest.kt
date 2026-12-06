package com.armsx2

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * [RaLibrary.parseGameSet] against the shape of RetroAchievements' `API_GetGameInfoAndUserProgress`
 * answer: achievements keyed by id, dates that are JSON null while locked, a type that may be null.
 */
class RaLibraryGameSetTest {
    private val answer = """
        {
          "ID": 1, "Title": "Sonic the Hedgehog", "ConsoleID": 1, "NumAchievements": 4,
          "Achievements": {
            "12": {"ID": 12, "Title": "Third", "Description": "Locked", "Points": 10,
                   "BadgeName": "250338", "DisplayOrder": 3, "type": null,
                   "DateEarned": null, "DateEarnedHardcore": null},
            "9": {"ID": 9, "Title": "That Was Easy", "Description": "Complete the first act in Green Hill Zone",
                  "Points": 3, "BadgeName": "250336", "DisplayOrder": 1, "type": "progression",
                  "DateEarnedHardcore": "2016-03-12 17:47:29", "DateEarned": "2016-03-12 17:47:29"},
            "10": {"ID": 10, "Title": "Casual", "Description": "Softcore only", "Points": 5,
                   "BadgeName": "250337", "DisplayOrder": 2, "type": "missable",
                   "DateEarned": "2020-01-02 03:04:05"},
            "11": {"ID": 11, "Title": "Finale", "Description": "Win", "Points": 25,
                   "BadgeName": "250339", "DisplayOrder": 3, "type": "win_condition"}
          },
          "NumAwardedToUser": 2, "NumAwardedToUserHardcore": 1
        }
    """.trimIndent()

    @Test
    fun readsTheSetInItsOwnOrder() {
        val items = RaLibrary.parseGameSet(answer)!!
        // DisplayOrder first, then id for a tie (11 before 12).
        assertEquals(listOf(9, 10, 11, 12), items.map { it.id })
    }

    @Test
    fun tellsHardcoreFromSoftcore() {
        val byId = RaLibrary.parseGameSet(answer)!!.associateBy { it.id }
        assertEquals(3, byId.getValue(9).unlockedMask)   // hardcore counts as softcore too
        assertEquals(1, byId.getValue(10).unlockedMask)  // softcore only
        assertEquals(0, byId.getValue(11).unlockedMask)  // no dates at all
        assertEquals(0, byId.getValue(12).unlockedMask)  // dates present as JSON null
        assertTrue(byId.getValue(9).unlocked)
        assertTrue(!byId.getValue(12).unlocked)
    }

    @Test
    fun badgesTypesAndDates() {
        val byId = RaLibrary.parseGameSet(answer)!!.associateBy { it.id }
        assertEquals("https://media.retroachievements.org/Badge/250336.png", byId.getValue(9).iconUrl)
        assertEquals("https://media.retroachievements.org/Badge/250338_lock.png", byId.getValue(12).iconUrl)
        assertEquals(2, byId.getValue(9).type)
        assertEquals(1, byId.getValue(10).type)
        assertEquals(3, byId.getValue(11).type)
        assertEquals(0, byId.getValue(12).type)
        assertEquals("Complete the first act in Green Hill Zone", byId.getValue(9).description)
        assertTrue(byId.getValue(9).unlockedOn, byId.getValue(9).unlockedOn.startsWith("Unlocked ") && "2016" in byId.getValue(9).unlockedOn)
        assertTrue("2020" in byId.getValue(10).unlockedOn)
        assertEquals("", byId.getValue(12).unlockedOn)
        assertEquals("", byId.getValue(9).progress)
    }

    @Test
    fun anEmptySetComesAsAnArray() {
        assertEquals(emptyList<Any>(), RaLibrary.parseGameSet("""{"ID": 5, "Achievements": []}"""))
    }

    @Test
    fun aRefusalIsNotASet() {
        assertNull(RaLibrary.parseGameSet("""{"message": "Unauthenticated."}"""))
        assertNull(RaLibrary.parseGameSet("<html>error</html>"))
    }
}
