package com.armsx2.input

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class BuzzReportTest {
    private fun report(bits: Int) = byteArrayOf(
        0x7F, 0x7F, bits.toByte(), (bits shr 8).toByte(), (0xF0 or (bits shr 16)).toByte(),
    )

    @Test
    fun everyButtonHasItsOwnBind() {
        assertEquals((0 until 20).toSet(), (0 until 20).map(BuzzReport::bind).toSet())
        // Red, yellow, green, orange, blue of buzzers 1 and 4, as BuzzControlID.
        assertEquals(listOf(0, 4, 3, 2, 1), (0..4).map(BuzzReport::bind))
        assertEquals(listOf(15, 19, 18, 17, 16), (15..19).map(BuzzReport::bind))
    }

    @Test
    fun readsTheButtonBitsOnly() {
        assertEquals(0, BuzzReport.buttons(report(0)))
        for (bit in 0 until 20) assertEquals(1 shl bit, BuzzReport.buttons(report(1 shl bit)))
        assertNull(BuzzReport.buttons(ByteArray(8), size = 4))
    }

    @Test
    fun sendsOnlyWhatChanged() {
        val sent = mutableListOf<Pair<Int, Boolean>>()
        // Buzzer 1 lets go of red while buzzer 4 presses it; buzzer 2 keeps red held.
        BuzzReport.changes(0b100001, (1 shl 15) or (1 shl 5)) { bind, pressed -> sent += bind to pressed }
        assertEquals(listOf(0 to false, 15 to true), sent)
    }

    @Test
    fun eachLampHasItsOwnByte() {
        assertEquals(listOf<Byte>(0, 0, 0, 0, 0, 0, 0), BuzzReport.lamps(0).toList())
        assertEquals(listOf<Byte>(0, -1, 0, 0, -1, 0, 0), BuzzReport.lamps(0b1001).toList())
    }
}
