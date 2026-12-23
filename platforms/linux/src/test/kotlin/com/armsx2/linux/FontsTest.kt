// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import org.jetbrains.skia.FontMgr
import org.jetbrains.skia.FontStyle
import java.io.File
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertEquals

/** Every symbol and letter the app's texts use has a glyph in the fonts we ship, whatever the system has. */
class FontsTest {
    @Test
    fun everyCharacterHasAGlyph() {
        Fonts.system = "/none"
        Fonts.use(File(System.getProperty("test.fonts")), Files.createTempDirectory("fonts").toFile())
        val app = File(System.getProperty("test.app"), "main")
        val used = sortedSetOf<Int>()
        // What a line of code quotes, and the translations.
        val quoted = Regex("\"(?:[^\"\\\\]|\\\\.)*\"")
        File(app, "java/com/armsx2").walk().filter { it.extension == "kt" && "/ps2/" !in it.path && "/remoteplay/" !in it.path }
            .forEach { f -> f.forEachLine { l -> quoted.findAll(l).forEach { m -> m.value.codePoints().forEach(used::add) } } }
        File(app, "assets/i18n").listFiles()!!.forEach { f -> f.readText().codePoints().forEach(used::add) }
        val missing = used.filter { c ->
            c > 32 && !Character.isISOControl(c) && Character.getType(c) !in listOf(Character.FORMAT.toInt(), Character.PRIVATE_USE.toInt(), Character.NON_SPACING_MARK.toInt()) &&
                FontMgr.default.matchFamilyStyleCharacter(null, FontStyle.NORMAL, null, c) == null
        }
        assertEquals("", missing.joinToString(" ") { String(Character.toChars(it)) + "=U+%04X".format(it) })
        assertEquals("Roboto", FontMgr.default.matchFamilyStyleCharacter(null, FontStyle.NORMAL, null, 'a'.code)?.familyName)
        assertEquals("Twemoji Mozilla", FontMgr.default.matchFamilyStyleCharacter(null, FontStyle.NORMAL, null, 0x1F3AE)?.familyName)
    }
}
