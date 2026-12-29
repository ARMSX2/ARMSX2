// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2

import java.io.File
import java.io.InputStream

/**
 * Copies the sound [open] reads to [target], the app's own copy of what the player picked. False, with [target] left as
 * it was, when it could not be read or written or is empty. It is written beside [target] first: the file picked may be
 * [target] itself.
 */
internal fun importSound(target: File, open: () -> InputStream?): Boolean {
    val part = File(target.parentFile, ".${target.name}.import")
    return try {
        val copied = open()?.use { input -> part.outputStream().use { input.copyTo(it) } } ?: 0L
        copied > 0L && part.renameTo(target)
    } catch (_: Exception) {
        false
    } finally {
        part.delete()
    }
}
