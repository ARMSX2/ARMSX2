package com.armsx2

import com.armsx2.ui.achievements.AchievementItem
import com.armsx2.ui.achievements.Subset
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

/**
 * A library game's bonus sets: [RaLibrary.parseSets] against what the core's
 * getAchievementSetsForHash answers, and the game's own set with its bonus sets as one list.
 */
class RaLibraryBonusSetsTest {
    @Test
    fun readsEachSetWithTheGameItIsListedUnder() {
        val sets = RaLibrary.parseSets(
            """{"sets":[{"id":1500,"gameId":2900,"type":0,"title":""},""" +
                """{"id":9100,"gameId":20255,"type":1,"title":"Bonus \"Extra\""}]}""",
        )!!
        assertEquals(listOf(1500, 9100), sets.map { it.id })
        assertEquals(listOf(2900, 20255), sets.map { it.gameId })
        assertEquals(listOf(0, 1), sets.map { it.type })
        assertEquals("", sets[0].title)
        assertEquals("Bonus \"Extra\"", sets[1].title)
    }

    @Test
    fun noAnswerIsNoSets() {
        assertNull(RaLibrary.parseSets(""))  // signed out, or the request failed
        assertNull(RaLibrary.parseSets("<html>error</html>"))
        // Every set turned off on the site: an answer, with nothing in it.
        assertEquals(emptyList<Any>(), RaLibrary.parseSets("""{"sets":[]}"""))
    }

    private fun item(id: Int, set: Int = 0) = AchievementItem(
        id = id, title = "t$id", description = "", points = 5, unlocked = false, unlockedMask = 0,
        progress = "", iconUrl = "", subsetId = set,
    )

    @Test
    fun theGameOwnSetFirstThenEachBonusSetMarkedWithItsSet() {
        val bonus = RaLibrary.Bonus(listOf(Subset(1500, "", 2), Subset(9100, "Bonus", 1)), listOf(item(30, 9100)))
        val loaded = RaLibrary.GameSet.Loaded(listOf(item(10), item(11)), 1L, bonus)
        val all = loaded.withBonus!!
        assertEquals(listOf(10, 11, 30), all.map { it.id })
        assertEquals(listOf(1500, 1500, 9100), all.map { it.subsetId })
        // The game's own set is still the one counted.
        assertEquals(listOf(10, 11), loaded.items.map { it.id })
    }

    @Test
    fun noBonusSetMeansNothingToListBeside() {
        val ownOnly = RaLibrary.Bonus(listOf(Subset(1500, "", 1)), emptyList())
        assertNull(RaLibrary.GameSet.Loaded(listOf(item(10)), 1L, ownOnly).withBonus)
        assertNull(RaLibrary.GameSet.Loaded(listOf(item(10)), 1L, RaLibrary.Bonus(emptyList(), emptyList())).withBonus)
        // Not fetched: Bonus Sets off.
        assertNull(RaLibrary.GameSet.Loaded(listOf(item(10)), 1L).withBonus)
    }
}
