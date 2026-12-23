// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.memcard

import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * A PS2 memory card image for the JVM tests, laid out as the console lays out its cards but small: 512 KB, without
 * the spare bytes of each page. Made from a tree: a Map is a folder, a ByteArray a file, null a file whose place on
 * the card is lost.
 */
internal object CardImage {
    private const val CLUSTER = 1024
    private const val CLUSTERS = 512
    private const val FAT = 2
    private const val DATA = 4
    private const val DATA_CLUSTERS = 500
    private const val LAST = -1
    private const val FREE = 0x7FFFFFFF

    fun write(to: File, tree: Map<String, Any?>): File {
        val card = ByteBuffer.wrap(ByteArray(CLUSTERS * CLUSTER)).order(ByteOrder.LITTLE_ENDIAN)
        card.put(0, "Sony PS2 Memory Card Format 1.2.0.0".toByteArray())
        card.putShort(0x28, 512).putShort(0x2A, 2)
        card.putInt(0x30, CLUSTERS).putInt(0x34, DATA).putInt(0x38, DATA_CLUSTERS).putInt(0x3C, 0).putInt(0x50, 1)
        card.putInt(CLUSTER, FAT).putInt(CLUSTER + 4, FAT + 1)
        for (c in 0 until DATA_CLUSTERS) card.putInt(FAT * CLUSTER + c * 4, FREE)

        var next = 0
        fun clusters(bytes: Int) = (bytes + CLUSTER - 1) / CLUSTER
        fun take(bytes: Int): Int = next.also { next += clusters(bytes) }
        fun put(first: Int, data: ByteArray) {
            card.put((DATA + first) * CLUSTER, data)
            for (c in first until first + clusters(data.size))
                card.putInt(FAT * CLUSTER + c * 4, if (c == first + clusters(data.size) - 1) LAST else (c + 1) or Int.MIN_VALUE)
        }
        fun entry(mode: Int, length: Int, cluster: Int, name: String): ByteArray =
            ByteBuffer.allocate(512).order(ByteOrder.LITTLE_ENDIAN).putShort(0, mode.toShort()).putInt(4, length)
                .putInt(0x10, cluster).put(0x40, name.toByteArray()).array()
        fun folder(tree: Map<*, *>): Int {
            val count = tree.size + 2
            val first = take(count * 512)
            val entries = ArrayList<ByteArray>()
            entries += entry(DIR, count, 0, ".")
            entries += entry(DIR, 0, 0, "..")
            for ((name, value) in tree) entries += when (value) {
                is Map<*, *> -> entry(DIR, value.size + 2, folder(value), name as String)
                is ByteArray -> entry(FILE, value.size, if (value.isEmpty()) LAST else take(value.size).also { put(it, value) }, name as String)
                else -> entry(FILE, 2 * CLUSTER, take(CLUSTER), name as String)
            }
            put(first, entries.reduce { a, b -> a + b })
            return first
        }
        folder(tree)
        to.writeBytes(card.array())
        return to
    }

    private const val DIR = 0x8427
    private const val FILE = 0x8497
}
