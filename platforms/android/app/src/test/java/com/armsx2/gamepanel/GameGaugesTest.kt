// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Rect
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import kotlin.math.max
import kotlin.math.min
import kotlin.math.pow

class GameGaugesTest {
    // ---- The panel's bar ----

    /** The contrast ratio of two opaque colours, from 1 to 21, as WCAG 2 defines it. */
    private fun contrast(a: Int, b: Int): Double {
        fun light(color: Int): Double {
            fun part(shift: Int): Double {
                val c = ((color ushr shift) and 255) / 255.0
                return if (c <= 0.04045) c / 12.92 else ((c + 0.055) / 1.055).pow(2.4)
            }
            return 0.2126 * part(16) + 0.7152 * part(8) + 0.0722 * part(0)
        }
        return (max(light(a), light(b)) + 0.05) / (min(light(a), light(b)) + 0.05)
    }

    @Test fun theBarIsEasyToReadInEveryGamesColours() {
        assertEquals(21.0, contrast(0xff000000.toInt(), 0xffffffff.toInt()), 0.01)
        for (game in PanelGame.entries - PanelGame.None) {
            val bar = game.gauges!!().bar
            for (color in intArrayOf(bar.ground, bar.text, bar.accent)) assertEquals("$game is opaque", 255, color ushr 24)
            assertTrue("$game text ${contrast(bar.ground, bar.text)}", contrast(bar.ground, bar.text) >= 4.5)
            assertTrue("$game switch ${contrast(bar.ground, bar.accent)}", contrast(bar.ground, bar.accent) >= 4.5)
        }
    }

    // ---- The game's own display ----

    @Test fun granTurismoLeavesOutItsWholeDashboardAndAfterATapOnlyItsMap() {
        val gauges = PanelGame.GranTurismo4.gauges!!()
        val withTrack = Pictures(emptyMap(), track = Rect())
        val everything = setOf(Item.Map, Item.Speed, Item.Rank, Item.Lap, Item.Times)
        assertEquals(everything, gauges.draws(withTrack))
        assertEquals("before the outline is there", emptySet<Item>(), gauges.draws(Pictures(emptyMap())))
        for (height in listOf(800f, 896f, 1049f)) {
            val pen = NotingPen(height, withTrack)
            pen.page(gauges, GamePanelFrame())
            assertFalse("on the map", pen.tap(700f, 400f, false))
            assertEquals(everything, gauges.draws(withTrack))

            assertTrue("on the instruments", pen.tapOn("KM/H"))
            assertEquals(setOf(Item.Map), gauges.draws(withTrack))
            assertEquals("the next time it runs", setOf(Item.Map), PanelGame.GranTurismo4.gauges!!().draws(withTrack))

            assertTrue("on the words for it", pen.tapOn("TAP TO SHOW"))
            assertEquals(everything, gauges.draws(withTrack))
        }
    }

    @Test fun shadowOfTheColossusLeavesOutItsGauges() {
        val drawn = PanelGame.Colossus.gauges!!().draws(Pictures(emptyMap()))
        assertEquals(setOf(Item.Health, Item.Stamina, Item.Weapon, Item.Foe), drawn)
    }

    @Test fun ratchetAndClankLeavesOutItsGauges() {
        val drawn = PanelGame.RatchetClank3.gauges!!().draws(Pictures(emptyMap()))
        assertEquals(setOf(Item.Health, Item.Money, Item.Weapon), drawn)
    }

    @Test fun spiderManLeavesOutItsGaugesAndItsMapWhenTheCityIsDrawn() {
        val gauges = PanelGame.SpiderMan3.gauges!!()
        val always = setOf(Item.Health, Item.Adrenaline, Item.HeroPoints)
        assertEquals(always, gauges.draws(Pictures(emptyMap())))
        assertEquals(always + Item.Map, gauges.draws(Pictures(emptyMap(), hasStreets = true)))
    }

    @Test fun aCityLeavesOutItsGaugesAndItsRadarWhenTheStreetsAreDrawn() {
        for (game in CITIES) {
            val gauges = game.gauges!!()
            val always = mutableSetOf(Item.Health, Item.Money, Item.Wanted, Item.Clock)
            if (game == PanelGame.SanAndreas || game == PanelGame.SanAndreas3) always += Item.Ammunition
            assertEquals("$game", always, gauges.draws(Pictures(emptyMap())))
            assertEquals("$game", always + Item.Map, gauges.draws(Pictures(emptyMap(), hasStreets = true)))
        }
    }

    @Test fun theOtherProgramsOfACityHaveItsPage() {
        val pictures = Pictures(emptyMap(), hasStreets = true)
        for ((city, others) in mapOf(
            PanelGame.SanAndreas to listOf(PanelGame.SanAndreas3, PanelGame.SanAndreasEurope, PanelGame.SanAndreasEurope2),
            PanelGame.ViceCity to listOf(PanelGame.ViceCityEarlier, PanelGame.ViceCityEurope),
        )) {
            val page = city.gauges!!() as CityGauges
            for (other in others) {
                val same = other.gauges!!() as CityGauges
                assertEquals("$other", page.draws(pictures), same.draws(pictures))
                assertEquals("$other", page.layers, same.layers)
                assertEquals("$other", listOf(page.bar.ground, page.bar.text, page.bar.accent), listOf(same.bar.ground, same.bar.text, same.bar.accent))
            }
        }
    }

    @Test fun rogueGalaxyLeavesOutThePartyAndItsMapWhenThatIsDrawn() {
        val gauges = PanelGame.RogueGalaxy.gauges!!()
        assertEquals(setOf(Item.Party), gauges.draws(Pictures(emptyMap())))
        assertEquals(setOf(Item.Party, Item.Map, Item.Compass), gauges.draws(Pictures(emptyMap(), hasStreets = true)))
    }

    @Test fun snakeEaterKeepsTheLetteringOfEachDisc() {
        for (game in listOf(PanelGame.SnakeEater, PanelGame.SnakeEaterOriginal, PanelGame.SnakeEaterEurope)) {
            val page = game.gauges!!()
            val colours = intArrayOf(0, 0x404040, 0xffffff)
            page.recolour("type", colours)
            assertEquals("$game", 0, colours[0] ushr 24)
            assertEquals("$game", if (game == PanelGame.SnakeEater) 0 else 64, colours[1] ushr 24)
            assertEquals("$game", 255, colours[2] ushr 24)
            assertEquals("$game", setOf(Item.Health, Item.Stamina, Item.Camouflage), page.draws(Pictures(emptyMap())))
        }
    }

    @Test fun theOtherGamesLeaveOutTheirGauges() {
        val drawn = mapOf<PanelGame, Set<Item>>(
            PanelGame.GodOfWar2 to setOf(Item.Health, Item.Magic, Item.Rage, Item.Money),
            PanelGame.GodOfWar to setOf(Item.Health, Item.Magic, Item.Rage, Item.Money),
            PanelGame.ArmoredCore3 to setOf(Item.Health, Item.Heat, Item.Energy, Item.Weapon, Item.Ammunition, Item.Map),
            PanelGame.Katamari to setOf(Item.Size, Item.Goal),
            PanelGame.Burnout3 to setOf(Item.Speed),
            PanelGame.DragonQuest8 to setOf(Item.Party),
            PanelGame.AceCombat5 to setOf(
                Item.Map, Item.Speed, Item.Altitude, Item.Compass, Item.Clock, Item.Score, Item.Goal, Item.Weapon, Item.Ammunition, Item.Health,
                Item.Party,
            ),
        )
        for ((game, items) in drawn) assertEquals("$game", items, game.gauges!!().draws(Pictures(emptyMap())))
    }

    /** It stands for what no page has. */
    @Test fun noGameLeavesOutTheOtherItem() {
        for (game in PanelGame.entries - PanelGame.None) {
            assertFalse("$game", Item.Other in game.gauges!!().draws(Pictures(emptyMap(), track = Rect(), hasStreets = true)))
        }
    }

    // ---- Lettering ----

    @Test fun aTimeHasTheSameDigitsInEveryLanguage() = inOtherLanguages {
        assertTrue("this language has others", "%d".format(5) != "5")
        assertEquals("0'59\"166", SonicUnleashedGauges.timeOf(59166))
        assertEquals("00:11:29", SonicHeroesGauges.timeOf(1129))
        assertEquals("00'50\"68", SonicRidersGauges.timeOf(5068))
        assertEquals("01:02:03", StuntmanGauges.time(6203))
        assertEquals("-00:09.05", DriverGauges.time(-905))
        assertEquals("9:24", AceCombatGauges.clock(56499))
    }

    /** One row of cells 8 wide and 2 high. Each string has the inked columns of its character. */
    private fun spacing(characters: String, vararg cells: String, shaped: Boolean = true, loose: Boolean = false): Spacing {
        val width = cells.size * 8
        val pixels = IntArray(width * 2)
        cells.forEachIndexed { i, cell ->
            cell.forEachIndexed { x, c -> if (c == '#') pixels[(x and 1) * width + i * 8 + x] = 0x01ffffff }
        }
        return Spacing(Sheet("sheet", characters, cells.size, 8, 2, shaped = shaped, gap = 1, space = 3, loose = loose), pixels, width)
    }

    @Test fun aLetterTakesTheRoomOfItsShape() {
        val spacing = spacing("IM ", " ##", " ######", "")
        assertEquals(listOf(1, 1), spacing.from.take(2))
        assertEquals(listOf(3, 7), spacing.until.take(2))
        assertEquals(2 + 1 + 6 + 1 + 2, spacing.width("IMI"))
        assertEquals(2 + 1 + 3 + 2, spacing.width("I I"))
    }

    @Test fun aNumberKeepsItsWidthWhileItChanges() {
        val spacing = spacing("0123", " #####", "  ##", " ######", "  ####")
        assertEquals(spacing.width("000"), spacing.width("111"))
        assertEquals(spacing.width("123"), spacing.width("320"))
        assertEquals(6, spacing.width("1"))
    }

    @Test fun theDigitsOfALooseSheetHaveTheirOwnWidths() {
        val spacing = spacing("01", " #####", "  ##", loose = true)
        assertEquals(5 + 1 + 2, spacing.width("01"))
        assertEquals(2 + 1 + 2, spacing.width("11"))
    }

    @Test fun aSheetWithoutShapesIsSetCellByCell() {
        val sheet = Sheet("sheet", "AI", 2, 8, 2)
        val spacing = Spacing(sheet, IntArray(0), 0)
        assertEquals(24, spacing.width("A I"))
        assertEquals(listOf(0, 0), spacing.from.toList())
        assertEquals(listOf(8, 8), spacing.until.toList())
    }

    // ---- The street map ----

    /** With north up, and turned like a game's small map, with what is ahead above. */
    @Test fun aMapIsTurnedAroundAPlace() {
        val whole = MapView(100f, 200f, 10f, 20f, 5f, 0f)
        assertEquals(listOf(100f, 200f), listOf(whole.across(10f, 20f), whole.down(10f, 20f)))
        assertEquals(listOf(110f, 185f), listOf(whole.across(12f, 23f), whole.down(12f, 23f)))
        // The camera looks to the east.
        val near = MapView(100f, 200f, 10f, 20f, 5f, -90f)
        assertEquals(100f, near.across(12f, 20f), .01f)
        assertEquals("ahead is above", 190f, near.down(12f, 20f), .01f)
        assertEquals("the north is to the left", 85f, near.across(10f, 23f), .01f)
        assertEquals(200f, near.down(10f, 23f), .01f)
        assertEquals(-15f, near.right(10f, 23f), .01f)
        assertEquals(-10f, near.below(12f, 20f), .01f)
    }

    @Test fun aMapStaysAsItIsWhileTheGameDoesNotSay() {
        val name = "pcsx2/GamePanels/GamePanels.h"
        val header = generateSequence(File("").absoluteFile) { it.parentFile }.map { File(it, name) }.first { it.isFile }.readText()
        assertEquals("${MapTurn.KEEPS}", header.substringAfter("KEEPS_TURN = ").substringBefore(';'))
        val turn = MapTurn()
        val frame = GamePanelFrame()
        for ((says, degrees) in listOf(-905 to -90.5f, MapTurn.KEEPS to -90.5f, 5 to .5f)) {
            frame.values[Field.Turned.ordinal] = says
            turn.sample(frame)
            assertEquals(degrees, turn.degrees, 0f)
        }
    }

    @Test fun thePlayersArrowIsOnTopInSanAndreasOnly() {
        val layers = listOf(PanelGame.LibertyCity, PanelGame.ViceCity, PanelGame.SanAndreas, PanelGame.SanAndreas3, PanelGame.LibertyStories)
            .map { CityGauges(it).layers }
        assertTrue("the icons are at the bottom", layers.all { it.size == 3 && it.first() == CityGauges.Layer.Icons })
        val (plain, player) = CityGauges.Layer.Plain to CityGauges.Layer.Player
        assertEquals(listOf(plain, plain, player, player, plain), layers.map { it.last() })
    }

    @Test fun aTapOnTheLandZoomsShadowOfTheColossus() {
        val gauges = PanelGame.Colossus.gauges!!()
        val frame = GamePanelFrame()
        assertTrue("on the map", gauges.tapped(frame, 341f, 400f))
        assertFalse("a hold", gauges.tapped(frame, 341f, 400f, true))
        assertFalse("beside it", gauges.tapped(frame, 900f, 400f))
    }

    private companion object {
        val CITIES = listOf(PanelGame.LibertyCity, PanelGame.ViceCity, PanelGame.SanAndreas, PanelGame.SanAndreas3, PanelGame.LibertyStories)
    }
}
