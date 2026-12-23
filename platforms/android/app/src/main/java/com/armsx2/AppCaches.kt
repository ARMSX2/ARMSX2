// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2

import java.io.File

/** What Settings > App > "Clear cached data" deletes from the disk, besides the covers. */
internal object AppCaches {
    /**
     * Empties [cacheDir], the data root's `cache/`, and [osCacheDir], the one Android gives the app. No game may run.
     * Returns how many bytes went, or null when there was nothing to delete.
     */
    fun clear(cacheDir: File, osCacheDir: File): Long? {
        var removed = 0
        var bytes = 0L
        for (f in listOf(cacheDir, osCacheDir).flatMap { it.listFiles().orEmpty().asList() }) {
            val size = if (f.isFile) f.length() else 0L
            if (f.deleteRecursively()) { removed++; bytes += size }
        }
        return bytes.takeIf { removed > 0 }
    }
}
