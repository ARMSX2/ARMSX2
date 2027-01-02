// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import java.io.File
import java.lang.foreign.Arena
import java.lang.foreign.FunctionDescriptor
import java.lang.foreign.Linker
import java.lang.foreign.ValueLayout

/**
 * The fonts shipped with the UI. Skia finds fonts through fontconfig, so a configuration that puts ours first is all it
 * takes; the system's stay behind them for the scripts ours lack.
 */
internal object Fonts {
    /** The system's configuration. The tests point it nowhere, so that a symbol our fonts lack shows as missing. */
    var system = "/etc/fonts/fonts.conf"

    fun use(dir: File, cache: File) {
        if (!dir.isDirectory) return
        cache.mkdirs()
        val order = listOf("Roboto", "Twemoji Mozilla", "Noto Sans Symbols", "Noto Sans Symbols 2", "Noto Sans Math", "Noto Sans Arabic", "Noto Sans Thai", "Droid Sans Fallback", "NanumGothic")
        val conf = File(cache, "fonts.conf")
        conf.writeText(
            """
            <?xml version="1.0"?>
            <!DOCTYPE fontconfig SYSTEM "fonts.dtd">
            <fontconfig>
              <dir>${dir.path.xml()}</dir>
              <cachedir>${cache.path.xml()}</cachedir>
              <include ignore_missing="yes">$system</include>
              <match target="pattern"><edit name="family" mode="append" binding="strong">${order.joinToString("") { "<string>$it</string>" }}</edit></match>
            </fontconfig>
            """.trimIndent(),
        )
        // Skia reads the variable whenever it makes a font manager, and it makes more than one, so it stays set.
        val linker = Linker.nativeLinker()
        val setenv = linker.downcallHandle(linker.defaultLookup().findOrThrow("setenv"), FunctionDescriptor.of(ValueLayout.JAVA_INT, ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.JAVA_INT))
        Arena.ofConfined().use { a -> setenv.invokeWithArguments(a.allocateFrom("FONTCONFIG_FILE"), a.allocateFrom(conf.path), 1) }
    }

    private fun String.xml() = replace("&", "&amp;").replace("<", "&lt;")
}
