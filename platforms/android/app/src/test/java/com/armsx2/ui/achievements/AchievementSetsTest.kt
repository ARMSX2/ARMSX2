package com.armsx2.ui.achievements

import org.junit.Assert.assertEquals
import org.junit.Test

/**
 * A game with a bonus set (RetroAchievements' subsets) as Achievements::GetAchievementsAsJSON gives
 * it: every achievement under "items" with its set's id, the sets under "subsets", the game's own
 * first. The counts are the game's own set's; the lists keep every set for their tabs.
 */
class AchievementSetsTest {
    private fun item(id: Int, subset: Int, unlocked: Boolean) =
        """{"id":$id,"title":"A$id","description":"","points":5,"unlocked":$unlocked,"subsetId":$subset}"""

    private val twoSets = """
        {"items":[${item(1, 100, true)},${item(2, 100, false)},${item(3, 200, true)},${item(4, 200, false)},${item(5, 200, false)}],
         "subsets":[{"id":100,"title":"","numAchievements":2},{"id":200,"title":"Bonus","numAchievements":3}]}
    """.trimIndent()

    @Test
    fun theGamesOwnSetIsTheFirstSubset() {
        val items = parseAchievementItems(twoSets)
        val subsets = parseSubsets(twoSets)
        assertEquals(listOf(100, 200), subsets.map { it.id })
        assertEquals(5, items.size)
        assertEquals(listOf(1, 2), items.baseSet(subsets).map { it.id })
        assertEquals(listOf(1, 2), parseBaseSet(twoSets).map { it.id })
    }

    @Test
    fun aGameWithOneSetKeepsEveryAchievement() {
        // One set: the native side gives every achievement subset 0, and one subset.
        val json = """{"items":[${item(1, 0, true)},${item(2, 0, false)}],"subsets":[{"id":100,"title":"","numAchievements":2}]}"""
        assertEquals(listOf(1, 2), parseBaseSet(json).map { it.id })
        // An older core that sends no subsets at all.
        assertEquals(listOf(1, 2), parseBaseSet("""{"items":[${item(1, 0, true)},${item(2, 0, false)}]}""").map { it.id })
    }
}
