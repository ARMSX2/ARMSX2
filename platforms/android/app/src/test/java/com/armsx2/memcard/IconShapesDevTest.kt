package com.armsx2.memcard

import org.junit.Assume
import org.junit.Test
import java.io.File
import java.io.RandomAccessFile

/**
 * Judges every save icon on real memory cards against the bundled shape list. A game's save icon
 * is the one on its disc, so a save of a game the list knows should come out as its own or not
 * known; one called another game's would mean the disc search could pass over that game's own
 * icon. Saves made by other tools (Action Replay and the like) can carry the tool's icon, so
 * read the OTHER lines rather than counting them. Each test is skipped unless MEMCARD_TEST_CARDS
 * or MEMCARD_TEST_DISCS names cards or disc images (':'-separated): they are the user's own saves
 * and games and never live in the repository.
 */
class IconShapesDevTest {
    @Test
    fun savesAgainstTheShapeList() {
        val cards = System.getenv("MEMCARD_TEST_CARDS")?.split(':')?.filter { it.isNotBlank() }.orEmpty()
        Assume.assumeTrue(cards.isNotEmpty())
        val shapes = File("src/main/assets/memcard/icon_shapes.txt").useLines { IconShapes.parse(it) }
        val counts = sortedMapOf<String, Int>()
        val seen = HashSet<String>()
        for (path in cards) Ps2MemoryCard.open(File(path))?.use { card ->
            for (save in card.saves()) {
                val serial = save.serial ?: continue
                val sys = Ps2IconSys.parse(save.read("icon.sys")) ?: continue
                val icon = save.read(sys.iconNormal) ?: continue
                val shape = IconShapes.shape(icon) ?: continue
                if (!seen.add("$serial|$shape")) continue
                val verdict = if (shapes.knows(serial)) shapes.judge(serial, icon).name else "NOT_LISTED"
                counts.merge(verdict, 1, Int::plus)
                println("SHAPE %-10s %-11s %s %-24s %s".format(verdict, serial, shape, save.folder, sys.title.replace('\n', ' ')))
            }
        }
        println("SHAPE totals $counts")
    }

    /** MEMCARD_TEST_DISCS (':'-separated images): each disc searched without the list and with it.
     *  With MEMCARD_TEST_OUT, both picks are written there as NAME.plain.icn and NAME.judged.icn
     *  (DiscDevTest.rendersIconFiles draws them). */
    @Test
    fun discsAgainstTheShapeList() {
        val discs = System.getenv("MEMCARD_TEST_DISCS")?.split(':')?.filter { it.isNotBlank() }.orEmpty()
        Assume.assumeTrue(discs.isNotEmpty())
        val out = System.getenv("MEMCARD_TEST_OUT")?.let(::File)?.apply { mkdirs() }
        val shapes = File("src/main/assets/memcard/icon_shapes.txt").useLines { IconShapes.parse(it) }
        for (path in discs) {
            fun open() = RandomAccessFile(File(path), "r").let { raf -> DiscImage.open(ChannelSource(raf.channel) { raf.close() }) }
            val serial = open()?.use { bootSerial(it) } ?: run { println("DISC ${File(path).name}: no serial in SYSTEM.CNF"); continue }
            val plain = open()?.use { DiscIcons.find(it) }
            val judged = open()?.use { DiscIcons.find(it, judge = { b -> shapes.judge(serial, b) }) }
            println("DISC %s %s listed=%s | without the list: %s (%s) | with it: %s (%s)".format(
                File(path).name, serial, shapes.knows(serial), plain?.where, plain?.let { shapes.judge(serial, it.icon) },
                judged?.where, judged?.verdict))
            if (out != null) {
                val name = File(path).nameWithoutExtension
                plain?.let { File(out, "$name.plain.icn").writeBytes(it.icon) }
                judged?.let { File(out, "$name.judged.icn").writeBytes(it.icon) }
            }
        }
    }

    /** The serial SYSTEM.CNF boots ("BOOT2 = cdrom0:\SLUS_213.76;1"), from the root directory. */
    private fun bootSerial(disc: DiscImage): String? {
        val pvd = disc.read(16, 1)
        fun le32(b: ByteArray, o: Int) = (b[o].toInt() and 0xFF) or ((b[o + 1].toInt() and 0xFF) shl 8) or
            ((b[o + 2].toInt() and 0xFF) shl 16) or ((b[o + 3].toInt() and 0xFF) shl 24)
        val root = disc.read(le32(pvd, 158).toLong(), ((le32(pvd, 166) + DiscImage.SECTOR - 1) / DiscImage.SECTOR).coerceIn(1, 16))
        var o = 0
        while (o < root.size) {
            val n = root[o].toInt() and 0xFF
            if (n == 0) { o = (o / DiscImage.SECTOR + 1) * DiscImage.SECTOR; continue }
            val name = String(root, o + 33, root[o + 32].toInt() and 0xFF, Charsets.ISO_8859_1)
            if (name.startsWith("SYSTEM.CNF")) {
                val text = String(disc.readBytes(le32(root, o + 2).toLong() * DiscImage.SECTOR, minOf(le32(root, o + 10), 4096)), Charsets.ISO_8859_1)
                val m = Regex("""BOOT2\s*=\s*cdrom0:\\?([A-Z]{4})_(\d{3})\.(\d{2})""", RegexOption.IGNORE_CASE).find(text) ?: return null
                return "${m.groupValues[1]}-${m.groupValues[2]}${m.groupValues[3]}".uppercase()
            }
            o += n
        }
        return null
    }
}
