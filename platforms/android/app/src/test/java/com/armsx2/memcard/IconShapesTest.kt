package com.armsx2.memcard

import com.armsx2.memcard.IconShapes.Verdict
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.nio.ByteBuffer
import java.nio.ByteOrder

class IconShapesTest {
    companion object {
        /**
         * A one-shape icon of [triangles] triangles, laid out by [seed], with a one-run texture of
         * [texel]. It parses as an icon and passes DiscIcons' checks.
         */
        fun icon(triangles: Int, seed: Int, texel: Int = 0x001F): ByteArray {
            val n = triangles * 3
            val b = ByteBuffer.allocate(20 + n * 24 + 20 + 8).order(ByteOrder.LITTLE_ENDIAN)
            b.putInt(0x00010000).putInt(1).putInt(0xF).putFloat(1f).putInt(n)
            repeat(n) { v ->
                b.putShort(((v * 37 + seed * 101) % 4096).toShort())
                b.putShort((-((v * 53 + seed) % 4096)).toShort())
                b.putShort((seed * 7 + v).toShort()).putShort(0) // position
                b.putShort(0).putShort((-4096).toShort()).putShort(0).putShort(0) // normal
                b.putShort(0).putShort(0) // uv
                b.put(0x80.toByte()).put(0x80.toByte()).put(0x80.toByte()).put(0x80.toByte()) // colour
            }
            b.putInt(1).putInt(1).putFloat(1f).putInt(0).putInt(0) // animation: no frames
            b.putInt(4).putShort(16384).putShort(texel.toShort()) // texture: one run
            return b.array()
        }

        /** Ps2IconTest's triangle: x 0, 1, 2 at y -1. */
        private fun triangle(): ByteArray {
            val b = ByteBuffer.allocate(20 + 3 * 24 + 20 + 8).order(ByteOrder.LITTLE_ENDIAN)
            b.putInt(0x00010000).putInt(1).putInt(0xF).putFloat(1f).putInt(3)
            repeat(3) { v ->
                b.putShort((v * 4096).toShort()).putShort((-4096).toShort()).putShort(0).putShort(0)
                b.putShort(0).putShort((-4096).toShort()).putShort(0).putShort(0)
                b.putShort(0).putShort(0)
                b.put(0x80.toByte()).put(0x80.toByte()).put(0x80.toByte()).put(0x80.toByte())
            }
            b.putInt(1).putInt(1).putFloat(1f).putInt(0).putInt(0)
            b.putInt(4).putShort(16384).putShort(0x001F)
            return b.array()
        }
    }

    @Test
    fun shapeIsWhatTheListBuilderWrites() {
        // tools/memcard-icons/build_shapes.py's shape() of the same icon.
        assertEquals("d7efcbd374275a7f", IconShapes.shape(triangle()))
    }

    @Test
    fun shapeIsThePositionsOnly() {
        val a = icon(4, seed = 1)
        assertEquals(IconShapes.shape(a), IconShapes.shape(icon(4, seed = 1, texel = 0x7C00)))
        assertNotEquals(IconShapes.shape(a), IconShapes.shape(icon(4, seed = 2)))
        assertNotEquals(IconShapes.shape(a), IconShapes.shape(icon(3, seed = 1)))
    }

    @Test
    fun noShapeForWhatIsNotAnIcon() {
        assertNull(IconShapes.shape(ByteArray(64)))
        assertNull(IconShapes.shape(icon(4, seed = 1).copyOf(100)))
    }

    @Test
    fun judgesByTheTitlesAShapeBelongsTo() {
        val own = icon(4, seed = 1)
        val other = icon(4, seed = 2)
        val noSerial = icon(4, seed = 3)
        val stock = icon(4, seed = 4)
        val unknown = icon(4, seed = 5)
        fun s(b: ByteArray) = IconShapes.shape(b)!!
        val shapes = IconShapes.parse(
            """
            # comment
            SLES-00001,SLES-00002 ${s(icon(2, seed = 9))} ${s(own)}
            SLES-00003 ${s(other)}
            - ${s(noSerial)}
            SLES-00004 ${s(stock)}
            SLES-00005 ${s(stock)}
            """.trimIndent().lineSequence(),
        )
        assertEquals(Verdict.OWN, shapes.judge("SLES-00002", own))
        assertEquals(Verdict.OWN, shapes.judge("sles-00001", own))
        assertEquals(Verdict.OTHER_GAME, shapes.judge("SLES-00001", other))
        assertEquals(Verdict.OTHER_GAME, shapes.judge("SLES-00001", noSerial))
        // A shape two other titles share may be a stock model this game uses too.
        assertEquals(Verdict.UNKNOWN, shapes.judge("SLES-00001", stock))
        assertEquals(Verdict.UNKNOWN, shapes.judge("SLES-00001", unknown))
        // A game the list hasn't got can't be told apart from anything.
        assertEquals(Verdict.UNKNOWN, shapes.judge("SLES-09999", other))
        assertTrue(shapes.knows("SLES-00003"))
        assertFalse(shapes.knows("SLES-09999"))
    }
}
