package com.armsx2.ui.ps2

import java.io.File

/**
 * The PS2 menu software's own resources, read from the user's BIOS when PS2 Mode starts: the boot
 * and menu textures, the system font, the sound banks and sequences. Nothing of Sony's ships in
 * the app; like XMB Mode on ARMSX3, everything comes from the console data the user supplies.
 *
 * The ROM carries a file table (ROMDIR) found by its "RESET" entry: 16-byte entries
 * {char name[10], u16 extinfo, u32 size}, the files following each other 16-byte aligned from
 * offset 0. FNTIMAGE, SNDIMAGE, TEXIMAGE and ICOIMAGE are file tables of their own, and their
 * entries are packed with the menu's LZ scheme ([unpack]).
 */
class Ps2Bios private constructor(private val rom: ByteArray) {
    private val top: Map<String, IntRange> = directory(rom, 0, rom.size)
    private val archives = HashMap<String, Map<String, IntRange>>()

    val valid: Boolean get() = "OSDSYS" in top && "TEXIMAGE" in top && "SNDIMAGE" in top

    /**
     * A packed entry of TEXIMAGE / FNTIMAGE / SNDIMAGE / ICOIMAGE, unpacked; null if absent or not
     * readable. Every read here comes back null rather than throwing: a file laid out otherwise than
     * expected is a missing picture, not a crash. The sound
     * thread and the scene's read it at once, so the tables are built under a lock.
     */
    fun resource(archive: String, name: String): ByteArray? = runCatching {
        val arc = top[archive] ?: return null
        val dir = synchronized(archives) { archives.getOrPut(archive) { directory(rom, arc.first, arc.last + 1) } }
        val r = dir[name] ?: return null
        unpack(rom, r.first, r.last + 1)
    }.getOrNull()

    /**
     * A boot, Browser or System Configuration texture (TEXO*, TEXB*, TEXC*) as RGBA8888. Alpha is
     * the console's 0..128 range doubled; textures without alpha are opaque.
     */
    fun texture(name: String): Ps2Texture? = runCatching { decode(name) }.getOrNull()

    private fun decode(name: String): Ps2Texture? {
        val d = resource("TEXIMAGE", name) ?: return null
        val header = d.size >= 24 && u32(d, 0) == 0x10
        return when {
            header && u32(d, 4) == 2 -> {
                // PSMCT16 (ABGR1555) after a 24-byte header that gives the size.
                val w = u16(d, 16); val h = u16(d, 18)
                if (24 + w * h * 2 > d.size) return null
                Ps2Texture(w, h, ByteArray(w * h * 4).also { out ->
                    for (i in 0 until w * h) {
                        val p = u16(d, 24 + i * 2)
                        out[i * 4] = expand5(p and 31)
                        out[i * 4 + 1] = expand5((p shr 5) and 31)
                        out[i * 4 + 2] = expand5((p shr 10) and 31)
                        out[i * 4 + 3] = 255.toByte()
                    }
                })
            }
            // RGBA32 after the header. The header's size is the GS buffer's; the image is 64 wide.
            header && u32(d, 4) == 4 -> rgba32(d, 24, 64, (d.size - 24) / 256)
            // Each at its known size; one too short for it is not one.
            name == "TEXCKABE" -> if (d.size >= 64 * 64 * 3) rgb24(d, 64, 64) else null
            name.startsWith("TEXCKLG") -> if (d.size >= 368 * 125 * 3) rgb24(d, 368, 125) else null
            name == "TEXCKLFN" -> if (d.size >= 135 * 97 * 3) rgb24(d, 135, 97) else null
            name == "TEXCKLFP" -> if (d.size >= 137 * 117 * 3) rgb24(d, 137, 117) else null
            name.startsWith("TEXOPNG") -> if (d.size >= 512 * 128 / 2) gray4(d, 512, 128) else null
            name == "TEXOSCE" -> if (d.size >= 512 * 64) gray8(d, 512, 64) else null
            d.size == 16384 -> rgba32(d, 0, 64, 64)
            d.size == 4096 || d.size == 8192 -> gray8(d, 64, d.size / 64)
            else -> null
        }
    }

    /**
     * A 32-bit texture with its alpha as stored (0-255): the orbs' glow and heart (TEXOCRBL,
     * TEXOCRLE). The GS sees half of it ([Ps2Gl.Blend.ADD_GS]): replayed so, the BIOS's frames come
     * out as its own pictures; read as stored, the glows were twice as bright.
     */
    fun textureGsAlpha(name: String): Ps2Texture? = runCatching { gsAlpha(name) }.getOrNull()

    private fun gsAlpha(name: String): Ps2Texture? {
        val d = resource("TEXIMAGE", name) ?: return null
        val off = when {
            d.size >= 24 && u32(d, 0) == 0x10 && u32(d, 4) == 4 -> 24
            d.size == 16384 -> 0
            else -> return texture(name)
        }
        val h = if (off == 24) (d.size - 24) / 256 else 64
        return Ps2Texture(64, h, d.copyOfRange(off, off + 64 * h * 4))
    }

    /**
     * An 8-bit texture as an alpha mask: black, each texel's value its alpha on the console's scale
     * (128 = 1.0), as the boot's cube faces lay TEXOBLP and TEXOBLPR over their reflections.
     */
    fun alphaMask(name: String): Ps2Texture? {
        val d = resource("TEXIMAGE", name) ?: return null
        if (d.size != 4096 && d.size != 8192) return null
        val h = d.size / 64
        return Ps2Texture(64, h, ByteArray(64 * h * 4).also { out -> for (i in 0 until 64 * h) out[i * 4 + 3] = d[i] })
    }

    /**
     * The ASCII sheet (FNTASCII): 4-bit, 256 wide, 32x40 cells, eight per row, characters 0x20..0x7F
     * in order. Each letter is a white fill (8..15) inside a solid outline (4) with a soft outer
     * edge (1..3), so it comes out as the console draws it: white on a black outline, the fill
     * tinted by the vertex colour.
     */
    fun asciiFont(): Ps2Texture? = runCatching { font4("FNTASCII", 256) }.getOrNull()?.takeIf { it.height >= ASCII_ROWS }

    /** The OSD's symbol sheet (FNTEXOSD): 4-bit, 512 wide, the same 32x40 cells and shading, sixteen a row. */
    fun osdSymbols(): Ps2Texture? = runCatching { font4("FNTEXOSD", 512) }.getOrNull()

    private fun font4(name: String, w: Int): Ps2Texture? {
        val d = resource("FNTIMAGE", name) ?: return null
        val h = d.size * 2 / w
        return Ps2Texture(w, h, ByteArray(w * h * 4).also { out ->
            for (i in 0 until w * h) {
                val b = d[i shr 1].toInt() and 0xFF
                val v = if (i and 1 == 0) b and 15 else b shr 4
                val lum = if (v <= 4) 0 else (v - 4) * 255 / 11
                val alpha = if (v >= 4) 255 else v * 64
                out[i * 4] = lum.toByte(); out[i * 4 + 1] = lum.toByte(); out[i * 4 + 2] = lum.toByte()
                out[i * 4 + 3] = alpha.toByte()
            }
        })
    }

    private fun rgba32(d: ByteArray, off: Int, w: Int, h: Int) = Ps2Texture(w, h, ByteArray(w * h * 4).also { out ->
        for (i in 0 until w * h) {
            out[i * 4] = d[off + i * 4]
            out[i * 4 + 1] = d[off + i * 4 + 1]
            out[i * 4 + 2] = d[off + i * 4 + 2]
            out[i * 4 + 3] = ((d[off + i * 4 + 3].toInt() and 0xFF) * 2).coerceAtMost(255).toByte()
        }
    })

    private fun rgb24(d: ByteArray, w: Int, h: Int) = Ps2Texture(w, h, ByteArray(w * h * 4).also { out ->
        for (i in 0 until w * h) {
            out[i * 4] = d[i * 3]; out[i * 4 + 1] = d[i * 3 + 1]; out[i * 4 + 2] = d[i * 3 + 2]
            out[i * 4 + 3] = -1
        }
    })

    private fun gray8(d: ByteArray, w: Int, h: Int) = Ps2Texture(w, h, ByteArray(w * h * 4).also { out ->
        for (i in 0 until w * h) {
            val v = d[i]
            out[i * 4] = v; out[i * 4 + 1] = v; out[i * 4 + 2] = v; out[i * 4 + 3] = v
        }
    })

    private fun gray4(d: ByteArray, w: Int, h: Int) = Ps2Texture(w, h, ByteArray(w * h * 4).also { out ->
        for (i in 0 until w * h) {
            val b = d[i shr 1].toInt() and 0xFF
            val v = ((if (i and 1 == 0) b and 15 else b shr 4) * 17).toByte()
            out[i * 4] = v; out[i * 4 + 1] = v; out[i * 4 + 2] = v; out[i * 4 + 3] = v
        }
    })

    companion object {
        /** The ASCII sheet's rows: 96 characters, eight to a row of 40-pixel cells. */
        private const val ASCII_ROWS = 12 * 40

        /** The BIOS file, or null if it isn't a PS2 BIOS this can read. */
        fun open(file: File): Ps2Bios? =
            runCatching { Ps2Bios(file.readBytes()).takeIf { it.valid } }.getOrNull()

        /**
         * The menu's LZ scheme, as OSDSYS unpacks it: u32 LE unpacked size, then groups. Each group
         * starts with a 4-byte big-endian flag word whose top 30 bits flag the next 30 items,
         * highest bit first (0 = a literal byte, 1 = a 2-byte big-endian token), and whose low 2 bits
         * k set the token split for the group: distance = (token & (0x3FFF >> k)) + 1,
         * length = (token >> (14 - k)) + 3, copied byte by byte (overlap allowed).
         */
        fun unpack(src: ByteArray, start: Int = 0, end: Int = src.size): ByteArray {
            val size = u32(src, start)
            require(size in 0..(64 shl 20)) { "bad packed size $size" }
            val out = ByteArray(size)
            var o = 0
            var p = start + 4
            while (o < size && p + 4 <= end) {
                val flags = ((src[p].toInt() and 0xFF) shl 24) or ((src[p + 1].toInt() and 0xFF) shl 16) or
                    ((src[p + 2].toInt() and 0xFF) shl 8) or (src[p + 3].toInt() and 0xFF)
                p += 4
                val k = flags and 3
                val shift = 14 - k
                val mask = 0x3FFF ushr k
                var i = 0
                while (i < 30 && o < size) {
                    if ((flags ushr (31 - i)) and 1 == 0) {
                        // Never past the entry: a short one ends here, and is refused below.
                        if (p >= end) break
                        out[o++] = src[p++]
                    } else {
                        if (p + 2 > end) break
                        val tok = ((src[p].toInt() and 0xFF) shl 8) or (src[p + 1].toInt() and 0xFF)
                        p += 2
                        val dist = (tok and mask) + 1
                        var len = (tok ushr shift) + 3
                        require(dist <= o) { "distance before start" }
                        while (len-- > 0 && o < size) { out[o] = out[o - dist]; o++ }
                    }
                    i++
                }
            }
            require(o == size) { "packed data ended early" }
            return out
        }

        /** A ROMDIR file table inside [data] between [from] and [to]: name -> byte range. */
        fun directory(data: ByteArray, from: Int, to: Int): Map<String, IntRange> {
            val reset = "RESET".toByteArray()
            var start = -1
            var i = from
            while (i + 16 <= to) {
                if (data[i] == reset[0] && matches(data, i, reset) && data[i + 5].toInt() == 0) { start = i; break }
                i += 16
            }
            if (start < 0) return emptyMap()
            val out = LinkedHashMap<String, IntRange>()
            var pos = start
            var off = from
            while (pos + 16 <= to) {
                if (data[pos].toInt() == 0) break
                var n = 0
                while (n < 10 && data[pos + n].toInt() != 0) n++
                val name = String(data, pos, n, Charsets.ISO_8859_1)
                val size = u32(data, pos + 12)
                // A size past 2 GB reads negative: no table of this ROM's, read no further.
                if (size < 0) break
                if (name != "-" && off >= from && off + size <= to) out[name] = off until off + size
                off += (size + 15) and 15.inv()
                pos += 16
            }
            return out
        }

        private fun matches(d: ByteArray, at: Int, s: ByteArray): Boolean {
            for (j in s.indices) if (d[at + j] != s[j]) return false
            return true
        }

        internal fun u16(d: ByteArray, o: Int) = (d[o].toInt() and 0xFF) or ((d[o + 1].toInt() and 0xFF) shl 8)
        internal fun u32(d: ByteArray, o: Int) = u16(d, o) or (u16(d, o + 2) shl 16)
        private fun expand5(v: Int): Byte = ((v shl 3) or (v shr 2)).toByte()
    }
}

/** An RGBA8888 image, rows top to bottom. */
class Ps2Texture(val width: Int, val height: Int, val rgba: ByteArray)
