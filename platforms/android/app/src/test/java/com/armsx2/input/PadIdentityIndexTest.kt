// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

import org.junit.Assert.assertEquals
import org.junit.Test

class PadIdentityIndexTest {
    @Test fun identicalControllersSharingDescriptorGetDistinctKeysAndSources() {
        val ids = PadIdentityIndex.index(
            listOf(
                PadIdentityIndex.Node(deviceId = 7, descriptor = "same", gamepad = true, name = "AceGamer Mini"),
                PadIdentityIndex.Node(deviceId = 3, descriptor = "same", gamepad = true, name = "AceGamer Mini"),
            ),
        )
        assertEquals(listOf(3, 7), ids.map { it.deviceId })
        assertEquals(listOf(0, 1), ids.map { it.instanceIndex })
        assertEquals(listOf(0, 1), ids.map { it.collisionIndex })
        assertEquals(listOf("same", "same#1"), ids.map { it.key })
        assertEquals(listOf("AndroidPad-0", "AndroidPad-1"), ids.map { it.sourceId })
        assertEquals(listOf(listOf(3), listOf(7)), ids.map { it.deviceIds })
    }

    @Test fun joystickAndMotionNodesOfOneControllerStayOnePad() {
        val ids = PadIdentityIndex.index(
            listOf(
                PadIdentityIndex.Node(deviceId = 5, descriptor = "dualsense", gamepad = true),
                PadIdentityIndex.Node(deviceId = 6, descriptor = "dualsense", gamepad = false),
                PadIdentityIndex.Node(deviceId = 7, descriptor = "dualsense", gamepad = false),
            ),
        )
        assertEquals(1, ids.size)
        assertEquals(5, ids.single().deviceId)
        assertEquals("dualsense", ids.single().key)
        assertEquals("AndroidPad-0", ids.single().sourceId)
        assertEquals(listOf(5), ids.single().deviceIds)
    }

    @Test fun distinctDescriptorsKeepBareKeysAndDistinctSourceIds() {
        val ids = PadIdentityIndex.index(
            listOf(
                PadIdentityIndex.Node(deviceId = 11, descriptor = "bbb", gamepad = true),
                PadIdentityIndex.Node(deviceId = 2, descriptor = "aaa", gamepad = true),
            ),
        )
        assertEquals(listOf("aaa", "bbb"), ids.map { it.key })
        assertEquals(listOf(2, 11), ids.map { it.deviceId })
        assertEquals(listOf("AndroidPad-0", "AndroidPad-1"), ids.map { it.sourceId })
        assertEquals(listOf(0, 0), ids.map { it.collisionIndex })
    }

    @Test fun joystickOnlyControllerStillGetsAnIdentity() {
        val ids = PadIdentityIndex.index(
            listOf(PadIdentityIndex.Node(deviceId = 9, descriptor = "js", gamepad = false)),
        )
        assertEquals(1, ids.size)
        assertEquals(0, ids.single().instanceIndex)
        assertEquals("js", ids.single().key)
    }

    @Test fun identicalJoystickOnlyControllersStayDistinct() {
        val ids = PadIdentityIndex.index(
            listOf(
                PadIdentityIndex.Node(deviceId = 4, descriptor = "js-same", gamepad = false),
                PadIdentityIndex.Node(deviceId = 8, descriptor = "js-same", gamepad = false),
            ),
        )
        assertEquals(listOf(4, 8), ids.map { it.deviceId })
        assertEquals(listOf("js-same", "js-same#1"), ids.map { it.key })
        assertEquals(listOf("AndroidPad-0", "AndroidPad-1"), ids.map { it.sourceId })
    }

    @Test fun twoNintendoVendorClonePadsStayTwoControllers() {
        // Switch-mode clone pads report Nintendo's vendor id and the same product id, but they
        // are two physical controllers (not a left/right Joy-Con pair).
        val ids = PadIdentityIndex.index(
            listOf(
                PadIdentityIndex.Node(
                    deviceId = 12, descriptor = "clone-a", gamepad = true,
                    name = "Switch-mode pad", vendorId = 0x057E, productId = 0x2009,
                ),
                PadIdentityIndex.Node(
                    deviceId = 5, descriptor = "clone-b", gamepad = true,
                    name = "Switch-mode pad", vendorId = 0x057E, productId = 0x2009,
                ),
            ),
        )
        assertEquals(listOf(12, 5), ids.map { it.deviceId })
        assertEquals(listOf(listOf(12), listOf(5)), ids.map { it.deviceIds })
        assertEquals(listOf("AndroidPad-0", "AndroidPad-1"), ids.map { it.sourceId })
    }

    @Test fun twoIdenticalNintendoVendorPadsWithCollidingDescriptorStaySeparate() {
        val ids = PadIdentityIndex.index(
            listOf(
                PadIdentityIndex.Node(
                    deviceId = 12, descriptor = "clone", gamepad = true,
                    vendorId = 0x057E, productId = 0x2009,
                ),
                PadIdentityIndex.Node(
                    deviceId = 5, descriptor = "clone", gamepad = true,
                    vendorId = 0x057E, productId = 0x2009,
                ),
            ),
        )
        assertEquals(listOf(5, 12), ids.map { it.deviceId })
        assertEquals(listOf("clone", "clone#1"), ids.map { it.key })
        assertEquals(listOf("AndroidPad-0", "AndroidPad-1"), ids.map { it.sourceId })
    }

    @Test fun joyConLeftAndRightHalvesMergeIntoOneController() {
        val ids = PadIdentityIndex.index(
            listOf(
                PadIdentityIndex.Node(
                    deviceId = 9, descriptor = "joycon-r", gamepad = false,
                    name = "Joy-Con (R)", vendorId = 0x057E, productId = 0x2007,
                ),
                PadIdentityIndex.Node(
                    deviceId = 4, descriptor = "joycon-l", gamepad = false,
                    name = "Joy-Con (L)", vendorId = 0x057E, productId = 0x2006,
                ),
            ),
        )
        assertEquals(1, ids.size)
        assertEquals(4, ids.single().deviceId)
        assertEquals(listOf(4, 9), ids.single().deviceIds)
        assertEquals("joycon-l", ids.single().key)
        assertEquals("AndroidPad-0", ids.single().sourceId)
    }

    @Test fun twoJoyConLeftHalvesDoNotPairWithEachOther() {
        val ids = PadIdentityIndex.index(
            listOf(
                PadIdentityIndex.Node(
                    deviceId = 4, descriptor = "joycon-l1", gamepad = false,
                    vendorId = 0x057E, productId = 0x2006,
                ),
                PadIdentityIndex.Node(
                    deviceId = 9, descriptor = "joycon-l2", gamepad = false,
                    vendorId = 0x057E, productId = 0x2006,
                ),
            ),
        )
        assertEquals(listOf(4, 9), ids.map { it.deviceId })
        assertEquals(listOf(listOf(4), listOf(9)), ids.map { it.deviceIds })
        assertEquals(listOf("AndroidPad-0", "AndroidPad-1"), ids.map { it.sourceId })
    }

    @Test fun twoJoyConPairsBecomeTwoControllers() {
        val ids = PadIdentityIndex.index(
            listOf(
                PadIdentityIndex.Node(
                    deviceId = 4, descriptor = "pair1-l", gamepad = false,
                    vendorId = 0x057E, productId = 0x2006,
                ),
                PadIdentityIndex.Node(
                    deviceId = 5, descriptor = "pair1-r", gamepad = false,
                    vendorId = 0x057E, productId = 0x2007,
                ),
                PadIdentityIndex.Node(
                    deviceId = 8, descriptor = "pair2-l", gamepad = false,
                    vendorId = 0x057E, productId = 0x2006,
                ),
                PadIdentityIndex.Node(
                    deviceId = 9, descriptor = "pair2-r", gamepad = false,
                    vendorId = 0x057E, productId = 0x2007,
                ),
            ),
        )
        assertEquals(2, ids.size)
        assertEquals(listOf(listOf(4, 5), listOf(8, 9)), ids.map { it.deviceIds })
        assertEquals(listOf("AndroidPad-0", "AndroidPad-1"), ids.map { it.sourceId })
    }
}
