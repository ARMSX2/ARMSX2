// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

/**
 * Pure identity indexing for physical controllers, with no Android imports so it can be unit
 * tested on the JVM.
 *
 * A Bluetooth controller enumerates as a descriptor (hash of vendor/product/unique id) plus one
 * or more input nodes. Normally Android's EventHub gives every live device a distinct descriptor;
 * when two identical pads report the same descriptor (a driver without a unique id, or a nonce
 * collision), they must still be told apart. [index] assigns every physical pad an explicit
 * [Identity.instanceIndex] (0, 1, ...) and a distinct [Identity.sourceId] (`AndroidPad-0`,
 * `AndroidPad-1`), and qualifies the persistent [Identity.key] with a fallback counter
 * (`descriptor#1`, ...) only when descriptors collide. The first occurrence keeps the bare
 * descriptor so existing saved pins/axis choices survive.
 *
 * A real Joy-Con pair is one physical controller: Android enumerates its left (product 0x2006)
 * and right (product 0x2007) halves as two InputDevices under Nintendo's vendor id. Those two
 * halves are merged into one identity. Two identical Nintendo-vendor pads are NOT merged unless
 * one is a left half and one is a right half (e.g. Switch-mode clone pads reporting the same
 * product id stay separate controllers).
 */
object PadIdentityIndex {
    private const val NINTENDO_VENDOR_ID = 0x057E
    private const val JOYCON_L_PRODUCT_ID = 0x2006
    private const val JOYCON_R_PRODUCT_ID = 0x2007

    /** One Android InputDevice node. [gamepad] is true when it advertises SOURCE_GAMEPAD. */
    data class Node(
        val deviceId: Int,
        val descriptor: String,
        val gamepad: Boolean = true,
        val name: String = "",
        val vendorId: Int = 0,
        val productId: Int = 0,
    )

    data class Identity(
        val deviceId: Int,
        val descriptor: String,
        val instanceIndex: Int,
        val collisionIndex: Int,
        val key: String,
        val sourceId: String,
        /** Every Android device id of this physical controller; a Joy-Con pair has two. */
        val deviceIds: List<Int> = listOf(deviceId),
    )

    private enum class JoyConSide { LEFT, RIGHT }

    private fun joyConSide(node: Node): JoyConSide? =
        if (node.vendorId == NINTENDO_VENDOR_ID) {
            when (node.productId) {
                JOYCON_L_PRODUCT_ID -> JoyConSide.LEFT
                JOYCON_R_PRODUCT_ID -> JoyConSide.RIGHT
                else -> null
            }
        } else {
            null
        }

    private class Candidate(
        val descriptor: String,
        val node: Node,
        val deviceIds: List<Int>,
    )

    fun index(nodes: List<Node>): List<Identity> {
        // Group the nodes of one descriptor. Several nodes of ONE controller (a DualSense's
        // touchpad/motion/joystick nodes) share a descriptor; only one of them is its GAMEPAD
        // node, so when a GAMEPAD node exists keep those and drop joystick-only extras. Two
        // genuine identical pads both present GAMEPAD nodes (or both only JOYSTICK, for a
        // joystick-only pad), so both survive and the fallback counter separates them.
        val byDescriptor = LinkedHashMap<String, MutableList<Node>>()
        for (node in nodes) byDescriptor.getOrPut(node.descriptor) { ArrayList() }.add(node)

        val candidates = ArrayList<Candidate>()
        for ((descriptor, group) in byDescriptor) {
            val gamepads = group.filter { it.gamepad }.sortedBy { it.deviceId }
            val chosen = if (gamepads.isNotEmpty()) gamepads else group.sortedBy { it.deviceId }
            for (node in chosen) candidates.add(Candidate(descriptor, node, listOf(node.deviceId)))
        }

        // Pair each Joy-Con left half with a right half. Sorted by device id so the matching is
        // deterministic when more than one pair is connected; a lone half stays its own pad.
        val lefts = candidates.filter { joyConSide(it.node) == JoyConSide.LEFT }
            .sortedBy { it.node.deviceId }
        val rights = candidates.filter { joyConSide(it.node) == JoyConSide.RIGHT }
            .sortedBy { it.node.deviceId }
        val partnerRight = HashMap<Int, Candidate>()
        val pairedRightIds = HashSet<Int>()
        for (i in 0 until minOf(lefts.size, rights.size)) {
            partnerRight[lefts[i].node.deviceId] = rights[i]
            pairedRightIds.add(rights[i].node.deviceId)
        }
        val combined = ArrayList<Candidate>(candidates.size)
        for (candidate in candidates) {
            when (joyConSide(candidate.node)) {
                JoyConSide.LEFT -> {
                    val right = partnerRight[candidate.node.deviceId]
                    combined.add(
                        if (right == null) candidate
                        else Candidate(
                            descriptor = candidate.descriptor,
                            node = candidate.node,
                            deviceIds = candidate.deviceIds + right.deviceIds,
                        ),
                    )
                }
                JoyConSide.RIGHT -> if (candidate.node.deviceId !in pairedRightIds) combined.add(candidate)
                null -> combined.add(candidate)
            }
        }

        // Deterministic global numbering (descriptor, then device id) so the same set of
        // connected pads always yields the same AndroidPad-N source ids.
        val ordered = combined.sortedWith(compareBy({ it.descriptor }, { it.node.deviceId }))
        val collisionByDescriptor = HashMap<String, Int>()
        return ordered.mapIndexed { global, candidate ->
            val collision = collisionByDescriptor.getOrDefault(candidate.descriptor, 0)
            collisionByDescriptor[candidate.descriptor] = collision + 1
            Identity(
                deviceId = candidate.node.deviceId,
                descriptor = candidate.descriptor,
                instanceIndex = global,
                collisionIndex = collision,
                key = if (collision == 0) candidate.descriptor else "${candidate.descriptor}#$collision",
                sourceId = "AndroidPad-$global",
                deviceIds = candidate.deviceIds,
            )
        }
    }
}
