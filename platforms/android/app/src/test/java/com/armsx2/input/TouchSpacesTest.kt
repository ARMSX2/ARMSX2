// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class TouchSpacesTest {
    private class P(val x: Float, val y: Float, val rawX: Float, val rawY: Float)

    private fun disagree(vararg p: P) = pointerSpacesDisagree(
        p.size, { p[it].x }, { p[it].y }, { p[it].rawX }, { p[it].rawY },
    )

    // A finger as the app gets it in a window whose coordinates are scaled by [scale] and whose
    // origin is at ([left], [top]) of the screen.
    private fun finger(screenX: Float, screenY: Float, scale: Float = 1f, left: Float = 0f, top: Float = 0f) =
        P((screenX - left) * scale, (screenY - top) * scale, screenX, screenY)

    @Test fun fullScreenWindowAgrees() {
        assertFalse(disagree(finger(537f, 863f), finger(1534f, 593f)))
    }

    @Test fun anOffsetWindowAgrees() {
        assertFalse(disagree(finger(537.5f, 863.25f, left = 960f, top = 63f), finger(1534.75f, 593f, left = 960f, top = 63f)))
    }

    @Test fun roundingUnderAPixelAgrees() {
        assertFalse(disagree(P(100f, 100f, 100f, 100f), P(500f, 300f, 500.8f, 299.2f)))
    }

    @Test fun aDownscaledWindowDisagrees() {
        assertTrue(disagree(finger(537f, 863f, scale = 0.75f), finger(1534f, 593f, scale = 0.75f)))
    }

    @Test fun eitherAxisAloneIsEnough() {
        assertTrue(disagree(finger(100f, 500f, scale = 0.75f), finger(900f, 500f, scale = 0.75f)))
        assertTrue(disagree(finger(500f, 100f, scale = 0.75f), finger(500f, 900f, scale = 0.75f)))
    }

    @Test fun aLaterFingerIsChecked() {
        assertTrue(disagree(P(100f, 100f, 100f, 100f), P(200f, 100f, 200f, 100f), P(600f, 400f, 800f, 400f)))
    }

    @Test fun oneFingerHasNothingToCompare() {
        assertFalse(disagree(finger(537f, 863f, scale = 0.75f)))
    }
}
