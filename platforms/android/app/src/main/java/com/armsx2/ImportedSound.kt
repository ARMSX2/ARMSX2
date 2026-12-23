// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2

import java.io.File
import java.io.InputStream

/** Copies the sound [open] reads to [target], the app's own copy of what the player picked. False when it could not be read or written. */
internal fun importSound(target: File, open: () -> InputStream?): Boolean = runCatching {
    open()?.use { input -> target.outputStream().use { input.copyTo(it) } } != null
}.getOrDefault(false)
