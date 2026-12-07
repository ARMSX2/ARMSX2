package com.armsx2.memcard

import com.armsx2.memcard.IconShapes.Verdict
import com.armsx2.memcard.IconShapesTest.Companion.icon
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

/** DiscIcons on a small ISO built here: the game's own icon and a bigger one another game left. */
class DiscIconsTest {
    private val own = icon(2, seed = 1)
    private val other = icon(4, seed = 2) // bigger, so it wins on size alone

    private val shapes = IconShapes.parse(
        sequenceOf(
            "SLES-00001 ${IconShapes.shape(own)}",
            "SLES-05555 ${IconShapes.shape(other)}",
        ),
    )

    private fun judgeFor(serial: String): (ByteArray) -> Verdict = { shapes.judge(serial, it) }

    private class Bytes(private val b: ByteArray) : ByteSource {
        override val size = b.size.toLong()
        override fun read(pos: Long, dst: ByteArray, off: Int, len: Int): Int {
            val n = (b.size - pos).coerceIn(0, len.toLong()).toInt()
            if (n > 0) System.arraycopy(b, pos.toInt(), dst, off, n)
            return n
        }
        override fun close() {}
    }

    /** A 2048-byte-sector ISO9660 image of a game that boots SLES_000.01, with [icons] beside it. */
    private fun disc(vararg icons: Pair<String, ByteArray>): DiscImage {
        val files = listOf(
            "SYSTEM.CNF" to "BOOT2 = cdrom0:\\SLES_000.01;1\nVER = 1.00\nVMODE = PAL\n".toByteArray(),
            "SLES_000.01" to ByteArray(4096),
        ) + icons
        val sector = DiscImage.SECTOR
        // 16: volume descriptor, 17: terminator, 18: root directory, then the files.
        var next = 19
        val starts = files.map { (_, data) -> next.also { next += (data.size + sector - 1) / sector } }
        val image = ByteArray(next * sector)
        fun le32(at: Int, v: Int) { for (i in 0 until 4) image[at + i] = (v shr (8 * i)).toByte() }
        fun record(at: Int, extent: Int, size: Int, directory: Boolean, name: ByteArray): Int {
            val length = (33 + name.size + 1) and 1.inv()
            image[at] = length.toByte()
            le32(at + 2, extent)
            le32(at + 10, size)
            image[at + 25] = if (directory) 2 else 0
            image[at + 32] = name.size.toByte()
            name.copyInto(image, at + 33)
            return at + length
        }
        val pvd = 16 * sector
        image[pvd] = 1
        "CD001".toByteArray().copyInto(image, pvd + 1)
        image[pvd + 6] = 1
        record(pvd + 156, 18, sector, true, byteArrayOf(0))
        image[17 * sector] = 255.toByte()
        "CD001".toByteArray().copyInto(image, 17 * sector + 1)
        var at = 18 * sector
        at = record(at, 18, sector, true, byteArrayOf(0))
        at = record(at, 18, sector, true, byteArrayOf(1))
        files.forEachIndexed { i, (name, data) ->
            at = record(at, starts[i], data.size, false, "$name;1".toByteArray())
            data.copyInto(image, starts[i] * sector)
        }
        return DiscImage.open(Bytes(image)) ?: error("the test image doesn't open as a disc")
    }

    @Test
    fun withoutAJudgeTheBiggestIconWins() {
        val found = disc("OTHER.ICO" to other, "OWN.ICO" to own).use { DiscIcons.find(it) }
        assertEquals("OTHER.ICO", found?.where)
        assertEquals(Verdict.UNKNOWN, found?.verdict)
    }

    @Test
    fun anotherGamesIconIsPassedOverForTheGamesOwn() {
        val found = disc("OTHER.ICO" to other, "OWN.ICO" to own).use { DiscIcons.find(it, judge = judgeFor("SLES-00001")) }
        assertEquals("OWN.ICO", found?.where)
        assertEquals(Verdict.OWN, found?.verdict)
    }

    @Test
    fun aDiscWithOnlyAnotherGamesIconGivesNone() {
        assertNull(disc("OTHER.ICO" to other).use { DiscIcons.find(it, judge = judgeFor("SLES-00001")) })
    }

    @Test
    fun theGamesOwnIconBeatsABiggerUnknownOne() {
        val unknown = icon(5, seed = 3)
        val found = disc("BIG.ICO" to unknown, "OWN.ICO" to own).use { DiscIcons.find(it, judge = judgeFor("SLES-00001")) }
        assertEquals("OWN.ICO", found?.where)
    }

    @Test
    fun aGameTheListHasNotGotKeepsTheBiggestIcon() {
        val found = disc("OTHER.ICO" to other, "OWN.ICO" to own).use { DiscIcons.find(it, judge = judgeFor("SLES-09999")) }
        assertEquals("OTHER.ICO", found?.where)
    }
}
