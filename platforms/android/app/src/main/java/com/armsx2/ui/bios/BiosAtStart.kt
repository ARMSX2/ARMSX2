// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.bios

import com.armsx2.BiosInfo
import com.armsx2.arcade.Arcade
import java.io.File

/** The BIOS files in [folder] as the app finds them when it starts. [read]: what the core reads in a file, null when it is no PS2 BIOS. */
internal class BiosAtStart(private val folder: File, private val read: (File) -> BiosInfo?) {
    /** The BIOS an install that needs no setup starts with. */
    class Prepared(val bios: File)

    /** The BIOS to use where [stored] is the one chosen before. A companion file is no BIOS and no game starts with
     *  it, so the first console BIOS of the folder takes its place. Any other choice stays, though its file is gone or
     *  cannot be read now: it can be on a card that is not in. */
    fun chosen(stored: String?): String? {
        val file = stored?.takeIf(String::isNotEmpty)?.let(::File) ?: return stored
        if (!BiosImporter.isCompanion(file.name) || isConsoleBios(file)) return stored
        return files().firstOrNull(::isConsoleBios)?.absolutePath ?: stored
    }

    /** What the folder has for an install nobody has set up, or null when a BIOS is missing. [chosen] comes first if it is still there. */
    fun prepared(chosen: String?): Prepared? {
        val before = chosen?.takeIf(String::isNotEmpty)?.let(::File)?.takeIf(::isConsoleBios)
        return (before ?: files().firstOrNull(::isConsoleBios))?.let(::Prepared)
    }

    private fun files(): List<File> = folder.listFiles().orEmpty().sortedBy { it.name.lowercase() }

    /** The wizard's own test, and not an arcade board's BIOS, which cannot start a PS2 disc. */
    private fun isConsoleBios(file: File): Boolean =
        file.isFile && !file.name.startsWith(".") && read(file)?.let { !Arcade.isArcadeBios(it) } == true
}
