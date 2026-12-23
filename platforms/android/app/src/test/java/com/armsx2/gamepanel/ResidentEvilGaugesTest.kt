// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.roundToInt

class ResidentEvilGaugesTest {
    private val gauges = PanelGame.ResidentEvil4.gauges!!()

    private fun frame(vararg values: Pair<Field, Int>) =
        GamePanelFrame().also { for ((f, v) in values) it.values[f.ordinal] = v }

    @Test fun aTapOnTheMapZooms() {
        val withMap = frame(Field.Room to 3)
        assertTrue(gauges.tap(withMap, 300f, 500f, false))
        assertFalse("on the gauges", gauges.tap(withMap, 300f, 100f, false))
        assertFalse("on the case", gauges.tap(withMap, 900f, 500f, false))
        assertFalse("where there is no map", gauges.tap(frame(Field.Room to -1), 300f, 500f, false))
    }

    @Test fun thereIsNoMapOnlyWhenNoneCanCome() {
        val onAMap = frame(Field.Room to 3)
        assertFalse("it is loading", ResidentEvilGauges.hasNoMap(onAMap, discToCome = true))
        assertTrue("the disc has none", ResidentEvilGauges.hasNoMap(onAMap, discToCome = false))
        assertTrue("he has none yet", ResidentEvilGauges.hasNoMap(frame(Field.Room to -1), discToCome = true))
    }

    @Test fun onlyTheItemsStayWhenTheAreaChanges() {
        assertEquals(GamePanelNative.DISC_PART, gauges.ofScene)
        assertEquals(listOf("item4", "item170"), listOf("item4", "room4", "item170", "sheets", "ground", "signs").filter(gauges::stays))
    }

    @Test fun aHallIsOnTheMapsOfTwoAreas() {
        assertTrue(gauges.beside(6, 7) && gauges.beside(7, 6))
        assertTrue("back before the other map was there", gauges.beside(6, 6))
        for ((area, other) in listOf(5 to 6, 7 to 8, 0 to 6, 7 to 0, 1 to 2)) assertFalse("$area $other", gauges.beside(area, other))
        val rooms = setOf(Field.Room, Field.RoomsShown, Field.RoomsEntered, Field.RoomsSealed, Field.Destination, Field.Merchants)
        assertEquals("what goes by the numbers of the map's rooms and marks", rooms + Field.Scene, gauges.ofMap.toSet())
    }

    // The same item as in the test of the emulator's side, which packs it.
    @Test fun anItemOfTheCaseIsUnpacked() {
        val v = frame(Field.Selected to 1)
        v.values[Field.Points.ordinal + 1] = 35 or (3 shl 8) or (7 shl 18) or (3 shl 22) or (5 shl 25)
        val item = CaseItem(v, 1)
        assertEquals(listOf(35, 3, 7, 3, 1), listOf(item.number, item.count, item.column, item.row, item.quarters))
        assertTrue(item.mirrored)
        assertTrue(item.inHand)
        assertFalse(CaseItem(v, 0).inHand)
    }

    @Test fun everyWeaponHasItsRounds() {
        val kinds = ResidentEvilGauges.KINDS
        for ((number, kind) in kinds) {
            assertTrue("$number", number in 0..255)
            val loads = kinds[kind.rounds]?.sort == ResidentEvilGauges.Sort.Ammunition
            assertEquals("$number", kind.sort == ResidentEvilGauges.Sort.Weapon, loads)
            val shows = kind.sort != ResidentEvilGauges.Sort.Ammunition && kind.sort != ResidentEvilGauges.Sort.Medicine
            assertEquals("$number can be in hand", shows, kind.name.isNotEmpty())
        }
    }

    @Test fun theSizesOfTheItemsComeFromTheGame() {
        val sizes = floatArrayOf(35f, 3f, 2f, 4f, 2f, 1f)
        assertEquals(ResidentEvilGauges.Size(3, 2), ResidentEvilGauges.size(sizes, 35))
        assertEquals(ResidentEvilGauges.Size(2, 1), ResidentEvilGauges.size(sizes, 4))
        assertNull("not an item of the case", ResidentEvilGauges.size(sizes, 3))
        assertNull("not there yet", ResidentEvilGauges.size(null, 35))
        assertTrue("they stay with the pictures of the items", gauges.stays("itemsizes"))
    }

    @Test fun anItemThatTheTableDoesNotHaveIsWithoutACaption() {
        assertEquals("", ResidentEvilGauges.name(130))
        assertEquals("Handgun", ResidentEvilGauges.name(35))
    }

    @Test fun onlyWhatCanRunOutHasANumberInTheCase() {
        fun counts(number: Int, count: Int): Boolean {
            val v = frame()
            v.values[Field.Points.ordinal] = number or (count shl 8)
            return ResidentEvilGauges.counts(CaseItem(v, 0))
        }
        assertTrue("an empty handgun", counts(35, 0))
        assertTrue("one round", counts(4, 1))
        assertTrue("two grenades", counts(1, 2))
        assertFalse("one grenade", counts(1, 1))
        assertTrue("two of something else", counts(130, 2))
        assertFalse("a weapon without end", counts(83, 1023))
        assertFalse("a launcher without end", counts(109, 1023))
    }

    @Test fun thePlaceOnTheMapGoesByTheTriangleHeStandsOn() {
        // Room 2 has a triangle that is on the map twice as large, one above it, and room 1 is turned to the right.
        val ground = floatArrayOf(
            1f, -4e6f, 0f, -4e6f, 1e7f, 0f, -4e6f, -4e6f, 0f, 1e7f, 0f, -.1f, 5f, .1f, 0f, 6f,
            2f, 0f, 0f, 0f, 1000f, 100f, 0f, 0f, 0f, 1000f, .2f, 0f, 0f, 0f, .2f, 0f,
            2f, 0f, 3000f, 1000f, 1000f, 3000f, 0f, 0f, 3000f, 0f, .3f, 0f, 0f, 0f, .3f, 0f,
            2f, -4e6f, 0f, -4e6f, 1e7f, 0f, -4e6f, -4e6f, 0f, 1e7f, .1f, 0f, 7f, 0f, .1f, 8f,
        )
        fun at(room: Int, x: Int, z: Int, height: Int = 0) =
            ResidentEvilGauges.spot(
                ground,
                frame(Field.Room to room, Field.East to x, Field.North to -z, Field.Height to height, Field.Facing to 90),
            )?.map { it.roundToInt() }
        assertEquals(listOf(45, 206, 180), at(1, 2000, -400))
        assertEquals(listOf(20, 80, 90), at(2, 100, 400))
        assertEquals("on the floor above", listOf(30, 120, 90), at(2, 100, 400, 2900))
        assertEquals(listOf(107, 48, 90), at(2, 1000, 400))
        assertNull(at(3, 0, 0))
    }

    @Test fun theMeterGoesOffTheScreenOnlyWithEverythingItShows() {
        assertEquals(setOf(Item.Health, Item.Weapon, Item.Ammunition), gauges.draws(Pictures(emptyMap())))
    }
}
