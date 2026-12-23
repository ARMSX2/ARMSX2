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
    fun use(dir: File, cache: File) {
        if (!dir.isDirectory) return
        cache.mkdirs()
        val conf = File(cache, "fonts.conf")
        conf.writeText(
            """
            <?xml version="1.0"?>
            <!DOCTYPE fontconfig SYSTEM "fonts.dtd">
            <fontconfig>
              <dir>${dir.path.xml()}</dir>
              <cachedir>${cache.path.xml()}</cachedir>
              <include ignore_missing="yes">/etc/fonts/fonts.conf</include>
              <match target="pattern"><edit name="family" mode="prepend_first" binding="strong"><string>Roboto</string><string>Twemoji Mozilla</string><string>ARMSX2 Symbols</string></edit></match>
            </fontconfig>
            """.trimIndent(),
        )
        // Read by fontconfig when Skia first asks it for a font, in this process.
        val linker = Linker.nativeLinker()
        val setenv = linker.downcallHandle(linker.defaultLookup().findOrThrow("setenv"), FunctionDescriptor.of(ValueLayout.JAVA_INT, ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.JAVA_INT))
        Arena.ofConfined().use { a -> setenv.invokeWithArguments(a.allocateFrom("FONTCONFIG_FILE"), a.allocateFrom(conf.path), 1) }
    }

    private fun String.xml() = replace("&", "&amp;").replace("<", "&lt;")
}
