// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

import org.junit.Assert.assertEquals
import org.junit.Test

class QuickStateGateTest {
    private val gate = QuickStateGate()
    private val started = mutableListOf<String>()

    @Test fun cancelledFollowUpLeavesGateOpenForTheNextGame() {
        gate.request(4, true) { started += "save" }
        gate.request(4, false) {
            // The activity was replaced before the queued load could start.
            gate.finish(false)
        }
        gate.finish(true)
        gate.request(4, true) { started += "new game" }
        assertEquals(listOf("save", "new game"), started)
    }

    @Test fun loadWaitsForWriteAndRunsOnce() {
        var file = "old"
        gate.request(2, true) { started += "save" }
        gate.request(2, false) { started += file }
        gate.request(2, false) { started += "duplicate" }
        assertEquals(listOf("save"), started)
        file = "new"
        gate.finish(true)
        gate.request(2, true) { started += "overlap" }
        gate.finish(true)
        gate.request(3, true) { started += "next" }
        assertEquals(listOf("save", "new", "next"), started)
    }

    @Test fun failedSaveDoesNotLoadAnOldFileOrPoisonTheNextRequest() {
        val file = "old"
        gate.request(2, true) { started += "save" }
        gate.request(2, false) { started += file }
        gate.finish(false)
        gate.request(2, true) { started += "retry" }
        gate.finish(true)
        gate.request(2, false) { started += "explicit load" }
        assertEquals(listOf("save", "retry", "explicit load"), started)
    }

    @Test fun otherSlotsAndSavesCannotTakeThePendingLoad() {
        gate.request(0, true) { started += "save" }
        gate.request(1, false) { started += "wrong slot" }
        gate.request(0, true) { started += "second save" }
        gate.request(0, false) { started += "load" }
        gate.finish(true)
        gate.finish(false)
        gate.request(1, false) { started += "next" }
        assertEquals(listOf("save", "load", "next"), started)
    }

    @Test fun loadCannotQueueAnotherLoad() {
        gate.request(3, false) { started += "load" }
        gate.request(3, false) { started += "duplicate" }
        gate.finish(true)
        assertEquals(listOf("load"), started)
    }
}
