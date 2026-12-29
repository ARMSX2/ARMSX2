// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.remoteplay

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class LobbyShareTextTest {
    /** A friend with the app types the code; one on a computer opens the page, which has it already. */
    @Test fun theInviteHasTheCodeAndThePage() {
        val lines = lobbyShareText("K7M2QX").lines()
        assertTrue(lines.first().endsWith(": K7M-2QX"))
        assertEquals("On a computer, open: https://remote-play.armsx2mail.workers.dev/K7M-2QX", lines.last())
    }
}
