// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

/** Requests and completions are dispatched on the main thread. */
internal class QuickStateGate {
    private var busy = false
    var savingSlot: Int? = null
        private set
    private var pendingLoad: (() -> Unit)? = null

    fun request(slot: Int, saving: Boolean, start: () -> Unit) {
        if (busy) {
            if (!saving && slot == savingSlot && pendingLoad == null) pendingLoad = start
            return
        }
        busy = true
        if (saving) savingSlot = slot
        start()
    }

    fun finish(success: Boolean) {
        val load = pendingLoad
        pendingLoad = null
        savingSlot = null
        // Keep the gate closed through the load. An older file may survive a failed save.
        if (success && load != null) load() else busy = false
    }
}
