// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.bios

import com.armsx2.BiosInfo
import com.armsx2.arcade.Arcade
import java.io.File

/** The BIOS files in [folder] as the app finds them when it starts. [read]: what the core reads in a file, null when it is no PS2 BIOS. */
internal class BiosAtStart(private val folder: File, private val read: (File) -> BiosInfo?) {
    /** An install that needs no setup. [bios]: the one it starts with, or null when it has only an arcade board's. */
    class Prepared(val bios: File?)

    /** The BIOS to use where [stored] is the one chosen before. A companion file is no BIOS and no game starts with
     *  it, so the first console BIOS of the folder takes its place. Any other choice stays, though its file is gone or
     *  cannot be read now: it can be on a card that is not in. */
    fun chosen(stored: String?): String? {
        val file = stored?.takeIf(String::isNotEmpty)?.let(::File) ?: return stored
        if (!BiosImporter.isCompanion(file.name) || isConsoleBios(file)) return stored
        return files().firstOrNull(::isConsoleBios)?.absolutePath ?: stored
    }

    /** What the folder has for an install nobody has set up, or null when a BIOS is missing. [chosen] comes first if it
     *  is still there. An arcade board's BIOS is enough, as it is for the setup wizard: arcade games need no other. */
    fun prepared(chosen: String?): Prepared? {
        val before = chosen?.takeIf(String::isNotEmpty)?.let(::File)?.takeIf(::isConsoleBios)
        val console = before ?: files().firstOrNull(::isConsoleBios)
        return if (console != null || files().any(::isArcadeBios)) Prepared(console) else null
    }

    private fun files(): List<File> = folder.listFiles().orEmpty().sortedBy { it.name.lowercase() }

    /** An arcade board's BIOS cannot start a PS2 disc. */
    private fun isConsoleBios(file: File): Boolean = info(file)?.let { !Arcade.isArcadeBios(it) } == true

    private fun isArcadeBios(file: File): Boolean = info(file)?.let(Arcade::isArcadeBios) == true

    private fun info(file: File): BiosInfo? = if (file.isFile && !file.name.startsWith(".")) read(file) else null
}
