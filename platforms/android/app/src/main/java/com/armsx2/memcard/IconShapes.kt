package com.armsx2.memcard

import android.content.Context
import android.util.Log
import java.security.MessageDigest

/**
 * Which titles a save icon's shape belongs to, going by the online icon set. A disc can carry
 * another game's icon besides its own (a studio's earlier game, left in the files), and the
 * biggest icon on the disc can be that one, so the disc search asks here before taking one.
 *
 * The list is assets/memcard/icon_shapes.txt, written by tools/memcard-icons/build_shapes.py:
 * one line per title, its serials and then the shapes of its icons.
 */
class IconShapes private constructor(
    private val groupOf: Map<String, Int>,
    private val groupsOf: Map<String, IntArray>,
) {
    enum class Verdict { OWN, OTHER_GAME, UNKNOWN }

    /** Whether the list has [serial]'s title, so an icon can be told apart from its own. */
    fun knows(serial: String): Boolean = serial.uppercase() in groupOf

    /**
     * [icon] for the game [serial]: one of its title's icons, one only another title has, or not
     * known. A shape several other titles share counts as not known: a stock model, maybe this
     * game's too.
     */
    fun judge(serial: String, icon: ByteArray): Verdict {
        val group = groupOf[serial.uppercase()] ?: return Verdict.UNKNOWN
        val groups = shape(icon)?.let { groupsOf[it] } ?: return Verdict.UNKNOWN
        return when {
            group in groups -> Verdict.OWN
            groups.size == 1 -> Verdict.OTHER_GAME
            else -> Verdict.UNKNOWN
        }
    }

    companion object {
        private const val TAG = "IconShapes"
        private const val ASSET = "memcard/icon_shapes.txt"

        @Volatile private var bundled: IconShapes? = null

        /** The list shipped with the app, read once; null if it can't be read. */
        fun load(context: Context): IconShapes? = bundled ?: runCatching {
            context.assets.open(ASSET).bufferedReader().useLines { parse(it) }
        }.onFailure { Log.w(TAG, "can't read $ASSET", it) }.getOrNull()?.also { bundled = it }

        /** "SERIAL,SERIAL,... SHAPE SHAPE ..." lines; "-" for a title with no serial, # for comments. */
        fun parse(lines: Sequence<String>): IconShapes {
            val groupOf = HashMap<String, Int>()
            val groupsOf = HashMap<String, MutableSet<Int>>()
            var group = 0
            for (line in lines) {
                val parts = line.trim().split(' ', '\t').filter { it.isNotEmpty() }
                if (parts.size < 2 || parts[0].startsWith("#")) continue
                if (parts[0] != "-") for (serial in parts[0].split(',')) if (serial.isNotEmpty()) groupOf[serial.uppercase()] = group
                for (shape in parts.drop(1)) groupsOf.getOrPut(shape.lowercase()) { HashSet() } += group
                group++
            }
            return IconShapes(groupOf, groupsOf.mapValues { it.value.toIntArray() })
        }

        /**
         * The first 8 bytes of SHA-1, in hex, over the vertex count (u32) and every vertex's
         * shape-0 position (x, y, z, s16), little-endian as in the icon; null when [icon] isn't
         * one. The position only, because the online set's copy of an icon has exactly the
         * game's positions but a texture that went through PNG. build_shapes.py computes the same.
         */
        fun shape(icon: ByteArray): String? {
            if (icon.size < 20 || u32(icon, 0) != 0x00010000L) return null
            val shapes = u32(icon, 4)
            val count = u32(icon, 16)
            if (shapes !in 1L..64L || count !in 3L..60_000L) return null
            val stride = (shapes * 8 + 16).toInt()
            if (20L + count * stride > icon.size) return null
            val md = MessageDigest.getInstance("SHA-1")
            md.update(icon, 16, 4)
            for (k in 0 until count.toInt()) md.update(icon, 20 + k * stride, 6)
            return md.digest().take(8).joinToString("") { "%02x".format(it) }
        }

        private fun u32(b: ByteArray, o: Int): Long =
            (b[o].toLong() and 0xFF) or ((b[o + 1].toLong() and 0xFF) shl 8) or
                ((b[o + 2].toLong() and 0xFF) shl 16) or ((b[o + 3].toLong() and 0xFF) shl 24)
    }
}
