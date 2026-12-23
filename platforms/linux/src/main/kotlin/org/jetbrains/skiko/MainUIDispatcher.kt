// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

@file:JvmName("MainUIDispatcher_awtKt")

package org.jetbrains.skiko

import com.armsx2.linux.MainThread
import kotlinx.coroutines.CoroutineDispatcher

/**
 * Takes the place of Skiko's own, which is Swing's event thread. Compose runs its delayed work here, on the layout it is
 * building, so it has to be the thread that owns the scene. This class has to come before Skiko's on the class path.
 */
val MainUIDispatcher: CoroutineDispatcher = MainThread(false)
