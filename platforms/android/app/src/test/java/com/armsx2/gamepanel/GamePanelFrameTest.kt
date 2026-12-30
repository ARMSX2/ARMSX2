// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Test
import java.io.File

class GamePanelFrameTest {
    /** The frame headers, found from the module's directory. */
    private val header: String = run {
        var dir: File? = File("").absoluteFile
        while (dir != null && !File(dir, HEADER).isFile) dir = dir.parentFile
        assertNotNull("$HEADER not found above ${File("").absolutePath}", dir)
        listOf(
            HEADER,
            "pcsx2/GamePanels/Fields.inc",
            "panels/ArmoredCore3/Layout.h",
            "pcsx2/GamePanels/RatchetLayout.h",
            "panels/DragonQuest8/Layout.h",
            "panels/Jak/Layout.h",
            "panels/GodOfWar/Layout.h",
        ).joinToString("\n") { File(dir, it).readText() }
    }

    private fun namesOf(declaration: String): List<String> {
        val body = header.substringAfter(declaration).substringAfter('{').substringBefore('}')
        return body.lines().map { it.substringBefore("//").trim().trimEnd(',') }.filter { it.isNotEmpty() }
    }

    // A frame crosses from C++ as bare numbers, so both sides have to agree on their order.
    @Test fun fieldsAreInTheEmulatorsOrder() {
        val fields = header.lineSequence().filter { it.startsWith("FIELD(") }.map { it.substringAfter('(').substringBefore(')') }
        assertEquals(fields.toList(), Field.entries.map { it.name })
        assertEquals("${GamePanelFrame.POINT_COUNT}", header.substringAfter("POINT_COUNT = ").substringBefore(';'))
        assertEquals("${GamePanelFrame.CROWD_COUNT}", header.substringAfter("CROWD_COUNT = ").substringBefore(';'))
        assertEquals(namesOf("enum class Item"), Item.entries.map { it.name })
        fun value(name: String) = Integer.decode(header.substringAfter("$name = ").substringBefore(';').substringBefore(','))
        assertEquals(Marker.SIZE, value("MARKER_SIZE"))
        assertEquals(Marker.NEAR, value("MARKER_NEAR"))
        assertEquals(Marker.PLAIN, value("MARKER_PLAIN"))
        assertEquals(namesOf("enum class MarkerForm"), MarkerForm.entries.map { it.name })
        assertEquals(namesOf("enum class Mount"), Mount.entries.map { it.name })
        assertEquals("${Weapon.SIZE}", header.substringAfter("WEAPON_SIZE = ").substringBefore(';'))
        assertEquals(namesOf("enum class RadarMark"), RadarMark.entries.map { it.name })
        assertEquals(listOf(GamePanelFrame.POINT_COUNT - ArmoredCore3Frame.MARKS, RadarReading.LOWEST), listOf(value("RADAR_BORDERS"), value("RADAR_LOWEST")))
        assertEquals("${Gun.SIZE}", header.substringAfter("GUN_SIZE = ").substringBefore(';'))
        assertEquals(namesOf("enum class Ailment"), Ailment.entries.map { it.name })
        assertEquals(listOf(Member.SIZE, FoeKind.SIZE), listOf(value("MEMBER_SIZE"), value("FOE_SIZE")))
        assertEquals("4 * MEMBER_SIZE", header.substringAfter("FOES_AT = ").substringBefore(';'))
        assertEquals(4 * Member.SIZE, FoeKind.AT)
        assertEquals(FoeKind.PLACE_SIZE * 4, value("PLACE_NAME"))
        assertEquals(listOf(4, 24), listOf(value("JAK_TEXT"), value("JAK_TEXT_SIZE")))
        assertEquals("JAK_TEXT + JAK_TEXT_SIZE", header.substringAfter("JAK_MARKS = ").substringBefore(';'))
        assertEquals("${Relic.SIZE}", header.substringAfter("RELIC_SIZE = ").substringBefore(';'))
        assertEquals(
            listOf("RANK" to RaceText.RANK, "LAP" to RaceText.LAP, "CLOCK" to RaceText.CLOCK, "LAST" to RaceText.LAST, "BEST" to RaceText.BEST, "POINTS" to RaceText.POINTS,
                "SPEEDS" to RaceText.SPEEDS)
                .map { (name, bit) -> "SHOWS_$name = $bit" },
            namesOf("enum RaceDisplay"),
        )
        assertEquals("${RaceText.NO_TIME}", header.substringAfter("NO_TIME = ").substringBefore(';'))
    }

    @Test fun pointsAreTwoSignedHalves() {
        val frame = GamePanelFrame()
        val data = KatamariFrame(frame)
        frame.values[Field.Points.ordinal + 1] = (-100 shl 16) or (200 and 0xffff)
        frame.values[Field.Points.ordinal + 2] = (32767 shl 16) or (-32768 and 0xffff)
        assertEquals(-100, data.right(1))
        assertEquals(200, data.down(1))
        assertEquals(32767, data.right(2))
        assertEquals(-32768, data.down(2))
    }

    @Test fun aGunIsReadBackFromItsValues() {
        val frame = GamePanelFrame()
        frame.values[Field.Selected.ordinal] = 3
        frame.values[Field.Points.ordinal + 6] = (399 shl 16) or 400
        frame.values[Field.Points.ordinal + 7] = (151 shl 16) or (8 shl 8) or 100
        val gun = Gun(frame, 3)
        assertEquals(listOf(399, 400, 151, 8, 100), listOf(gun.left, gun.most, gun.number, gun.version, gun.progress))
        assertEquals(listOf(true, false), listOf(gun.inHand, Gun(frame, 2).inHand))
    }

    @Test fun aWeaponIsReadBackFromItsValues() {
        val frame = GamePanelFrame()
        frame.values[Field.Weapons.ordinal] = 2
        frame.values[Field.Selected.ordinal] = 1
        val second = Field.Points.ordinal + Weapon.SIZE
        frame.values[second] = (40000 shl 16) or 50000
        frame.values[second + 1] = Mount.RightBack.ordinal
        "TEST LAUNCHER   ".forEachIndexed { i, ch ->
            frame.values[second + 2 + i / 4] = frame.values[second + 2 + i / 4] or (ch.code shl i % 4 * 8)
        }
        val weapon = Weapon(frame, 1)
        assertEquals(40000, weapon.left)
        assertEquals(50000, weapon.most)
        assertEquals(Mount.RightBack, weapon.mount)
        assertEquals("TEST LAUNCHER", weapon.kind)
        assertEquals(true, weapon.inHand)
        assertEquals(false, Weapon(frame, 0).inHand)
    }

    @Test fun aRadarIsReadBackFromBehindTheWeapons() {
        val frame = GamePanelFrame()
        frame.values[Field.Weapons.ordinal] = 2
        frame.values[Field.Nearby.ordinal] = 3
        val at = Field.Points.ordinal + 2 * Weapon.SIZE
        for (i in 0..3) frame.values[at + i] = (-400 - i shl 16) or (30000 - i)
        frame.values[at + 4] = (-1000 shl 21) or (1000 shl 10) or (RadarMark.Friend.ordinal shl 8)
        frame.values[at + 5] = (1000 shl 21) or (-1000 and 0x7ff shl 10) or (RadarMark.Missile.ordinal shl 8) or 127
        frame.values[at + 6] = (-1 and 0x7ff shl 10) or (-127 and 0xff)
        val radar = RadarReading(frame)
        assertEquals(listOf(listOf(-400, 30000, -401, 29999), listOf(-402, 29998, -403, 29997)), radar.borders.map { it.toList() })
        assertEquals(
            listOf(listOf(-1000, 1000, RadarMark.Friend, 0f), listOf(1000, -1000, RadarMark.Missile, 1f), listOf(0, -1, RadarMark.Foe, -1f)),
            radar.marks.map { listOf(it.right, it.ahead, it.kind, it.lower) },
        )
    }

    @Test fun aMarkerIsReadBackFromItsValues() {
        val frame = GamePanelFrame()
        val second = Field.Points.ordinal + Marker.SIZE
        frame.values[second] = (-24310 shl 16) or (-17363 and 0xffff)
        frame.values[second + 1] = 0xe2c06300.toInt() or 0x80 or 15
        val marker = Marker(frame, 1)
        assertEquals(-24310, marker.east)
        assertEquals(-17363, marker.north)
        assertEquals(0xffe2c063.toInt(), marker.color)
        assertEquals(true, marker.near)
        assertEquals(15, marker.icon)
        assertEquals(true, marker.hasIcon)
        frame.values[second + 1] = 63
        assertEquals(false, Marker(frame, 1).near)
        assertEquals(63, Marker(frame, 1).icon)
        assertEquals(true, Marker(frame, 1).hasIcon)
        for (form in MarkerForm.entries) {
            for (size in listOf(0, 1, 3, 15)) {
                frame.values[second + 1] = 0x36682c00 or Marker.PLAIN or (size shl 2) or form.ordinal
                val plain = Marker(frame, 1)
                assertEquals("$form $size", listOf(false, false, size, form, 0xff36682c.toInt()),
                    listOf(plain.hasIcon, plain.near, plain.size, plain.form, plain.color))
            }
        }
        frame.values[second + 1] = frame.values[second + 1] or Marker.NEAR
        assertEquals(true, Marker(frame, 1).near)
        assertEquals(15, Marker(frame, 1).size)
    }

    @Test fun historyTakesAValueEveryQuarterSecondAndKeepsHalfAMinute() {
        val history = History()
        assertEquals(true, history.add(1, 1000))
        assertEquals(false, history.add(2, 1249))
        assertEquals(true, history.add(3, 1250))
        assertEquals(listOf(1, 3), history.values.take(history.size))
        for (i in 1..200) history.add(i, 1250L + i * 250)
        assertEquals(120, history.size)
        assertEquals(81, history.values.first())
        assertEquals(200, history.values.last())
        history.clear()
        assertEquals(0, history.size)
    }

    private companion object {
        const val HEADER = "pcsx2/GamePanels/GamePanels.h"
    }

    @Test fun aTextHasFourCharactersToAValue() {
        fun frame(text: String) = GamePanelFrame().also {
            text.forEachIndexed { i, c ->
                val at = Field.Points.ordinal + 5 + i / 4
                it.values[at] = it.values[at] or (c.code shl i % 4 * 8)
            }
        }
        assertEquals("", GamePanelFrame().text(5, 3))
        assertEquals("Rosa", frame("Rosa").text(5, 3))
        assertEquals("up to its room", "Rosa: Salgin", frame("Rosa: Salgin and more").text(5, 3))
    }
}
