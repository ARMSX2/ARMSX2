package com.armsx2.input

import android.view.InputDevice
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue

/**
 * Auto-assigns physical controllers to PS2 pad slots for local multiplayer.
 *
 *  - Multitap OFF (default): first distinct gamepad = Player 1 (slot 0); next = Player 2
 *    (slot 1, hot-plugged via [onPlayer2Joined]); any further pads fold into Player 1.
 *  - Multitap ON: up to 8 distinct gamepads claim unified slots 0..7. The unified layout
 *    matches the native engine (Sio.h): slots 0,1 = the two port mains; 2,3,4 = port-0
 *    taps; 5,6,7 = port-1 taps. Filling the next free slot yields (P1, P2, port-0 taps,
 *    port-1 taps) — the natural unified order — so no per-slot mapping is needed here.
 *
 * The tap slots (2-7) are armed natively at game boot / by the Multitap toggle, NOT from
 * this router (mirrors how [onPlayer2Joined] only hot-plugs the P2 main). The on-screen
 * touch controls and all menu navigation always use slot 0 — they never go through here.
 * Reset on VM start AND stop ([reset]) so each session re-pairs deterministically.
 *
 * Called only from the in-game input dispatch where a real `event.deviceId` is live.
 */
object PadRouter {
    /** Unified slot count: 2 port mains + 6 multitap slots. */
    const val MAX_PADS = 8
    // Unified slot -> claimed Android deviceId (-1 = unclaimed).
    private val slots = IntArray(MAX_PADS) { -1 }
    @Volatile private var directUsbSlots = 0
    @Volatile private var pad2Enabled = false

    /** Master gate. OFF (default) => classic 2-slot co-op (3rd+ pad folds to P1). ON =>
     *  up to 8 distinct gamepads claim slots 0..7. Seeded at app start from
     *  ControllerMappings.multitapEnabled() and updated by the Pad-tab toggle. */
    @Volatile var multitapEnabled = false

    /** How many slots the current Multitap setting actually arms. A pin beyond this is
     *  inert until Multitap is turned on -- honouring it would route a pad at an un-armed
     *  PS2 port, where its input goes nowhere at all (the #394 failure shape). */
    private fun activeSlotCount(): Int = if (multitapEnabled) MAX_PADS else 2

    /**
     * Player slots the user pinned by hand, identity key -> port.
     *
     * Keyed by the controller's persistent identity ([Pad.key]), not deviceId: ids are reassigned
     * on reconnect (the very thing [forgetDevice] exists for), so an id-keyed pin would survive
     * exactly one sleep/wake. The descriptor is derived from the device's identity and is stable
     * across reconnects. When two live controllers report the same descriptor, the fallback
     * counter gives the second a suffixed key (`descriptor#1`) so pinning one never overwrites
     * or reroutes its twin.
     *
     * Auto-assignment is first-to-press, which is fine until two people care WHICH player they
     * are -- an external pad and a handheld's built-in controller cannot be told apart by press
     * order alone. A pin overrides that for the pads it names and leaves the rest automatic.
     *
     * Several pads can be pinned to one player (e.g. a handheld's own controls and a pad for its
     * docked TV) and all of them play as it. The live slot holds whichever pressed last; the
     * player's rumble goes to all of them ([otherDevicesForPort]).
     */
    private val pinned = LinkedHashMap<String, Int>()
    private const val KEY_PINNED = "pad_router_pinned"

    /**
     * Where a controller's rumble should go, keyed like [pinned].
     *
     * Needed because a pad can ADVERTISE motors it cannot drive. A handheld that bridges an
     * external controller through its own HID node presents that node with a full vibrator
     * inventory -- ids, hasVibrator, the lot -- accepts every vibrate call without error, and
     * moves nothing, because it never forwards force feedback back to the pad. Nothing in the
     * API distinguishes that from a working motor, so the choice has to be the user's.
     */
    enum class RumbleMode { AUTO, CONTROLLER, DEVICE, OFF }

    private val rumbleModes = LinkedHashMap<String, RumbleMode>()
    private const val KEY_RUMBLE = "pad_router_rumble"

    /**
     * Every controller plays as player 1, whatever presses first and whatever is pinned.
     *
     * For one person on a handheld that gets docked: its own controls and a Bluetooth pad both
     * drive player 1. Saved pins apply again once this is off.
     */
    private var allToPlayer1State by mutableStateOf(false)
    val allToPlayer1: Boolean get() = allToPlayer1State
    private const val KEY_ALL_P1 = "pad_router_all_p1"

    fun setAllToPlayer1(on: Boolean) {
        UsbPadInput.resetAll()
        allToPlayer1State = on
        reset()
        com.armsx2.runtime.MainActivityRuntime.prefs.edit().putBoolean(KEY_ALL_P1, on).apply()
    }

    /** Load pins and rumble choices from prefs. Safe to call more than once. */
    fun loadPins() {
        pinned.clear()
        rumbleModes.clear()
        allToPlayer1State = runCatching {
            com.armsx2.runtime.MainActivityRuntime.prefs.getBoolean(KEY_ALL_P1, false)
        }.getOrDefault(false)
        runCatching {
            val raw = com.armsx2.runtime.MainActivityRuntime.prefs.getString(KEY_PINNED, null)
            if (raw != null) {
                val obj = org.json.JSONObject(raw)
                for (key in obj.keys()) {
                    val port = obj.optInt(key, -1)
                    if (port in 0 until MAX_PADS) pinned[key] = port
                }
            }
        }
        runCatching {
            val raw = com.armsx2.runtime.MainActivityRuntime.prefs.getString(KEY_RUMBLE, null)
            if (raw != null) {
                val obj = org.json.JSONObject(raw)
                for (key in obj.keys()) {
                    val name = obj.optString(key, "")
                    RumbleMode.entries.firstOrNull { it.name == name }?.let { rumbleModes[key] = it }
                }
            }
        }
    }

    /** Where this controller's rumble goes. [key] is [Pad.key]. */
    fun rumbleMode(key: String?): RumbleMode =
        key?.let { rumbleModes[it] } ?: RumbleMode.AUTO

    /** Rumble choice for a live device id, for the push-driven motor path. */
    fun rumbleModeForDevice(deviceId: Int): RumbleMode =
        rumbleMode(pinKeyForDevice(deviceId))

    fun setRumbleMode(key: String, mode: RumbleMode) {
        if (mode == RumbleMode.AUTO) rumbleModes.remove(key) else rumbleModes[key] = mode
        val obj = org.json.JSONObject()
        rumbleModes.forEach { (d, m) -> obj.put(d, m.name) }
        com.armsx2.runtime.MainActivityRuntime.prefs.edit().putString(KEY_RUMBLE, obj.toString()).apply()
    }

    private fun savePins() {
        val obj = org.json.JSONObject()
        pinned.forEach { (key, port) -> obj.put(key, port) }
        com.armsx2.runtime.MainActivityRuntime.prefs.edit()
            .putString(KEY_PINNED, obj.toString()).apply()
    }

    /** The user's pins, identity key -> port. */
    fun pins(): Map<String, Int> = LinkedHashMap(pinned)

    /** True when this controller is pinned to some OTHER player than [port]. */
    fun pinnedElsewhere(key: String?, port: Int): Boolean {
        val pin = key?.let { pinned[it] } ?: return false
        return pin != port
    }

    /**
     * Pin a controller to a player slot, or pass null to clear it. [key] is [Pad.key].
     *
     * The controllers already pinned to that player stay: they all play as it (see [pinned]).
     * Anything that merely claimed the slot by pressing first is displaced, the live claim with
     * it, otherwise the settings screen would disagree with where input actually goes until the
     * next reset.
     */
    @Synchronized
    fun setPin(key: String, port: Int?) {
        if (port == null) {
            pinned.remove(key)
        } else {
            if (port !in 0 until MAX_PADS) return
            pinned[key] = port
            val claimed = slots[port]
            val claimedBy = if (claimed >= 0) identityOf(claimed).key else null
            if (claimed >= 0 && claimedBy != key && pinned[claimedBy] != port) slots[port] = -1
            for (i in slots.indices) {
                if (i != port && slots[i] >= 0 && identityOf(slots[i]).key == key) slots[i] = -1
            }
        }
        syncSourceBindings()
        savePins()
    }

    private fun descriptorOf(deviceId: Int): String? =
        runCatching { InputDevice.getDevice(deviceId)?.descriptor }.getOrNull()

    /** One physical controller, as the settings screen lists it. */
    data class Pad(
        val descriptor: String,
        val name: String,
        val deviceId: Int,
        /** Distinct index among the connected pads (0, 1, ...) -> AndroidPad-N source id. */
        val instanceIndex: Int = 0,
        /** Occurrence among live pads sharing [descriptor] (0, 1, ...). */
        val collisionIndex: Int = 0,
        /** Distinct identifier handed through JNI to the native pad bindings. */
        val sourceId: String = "AndroidPad-$instanceIndex",
        /** Persistent key for pins/rumble/axis choices (descriptor, or descriptor#N on collision). */
        val key: String = if (collisionIndex == 0) descriptor else "$descriptor#$collisionIndex",
        /** UI label, numbered when another pad shares the name or descriptor. */
        val label: String = name,
        /** All Android input nodes of this physical controller; a Joy-Con pair has two. */
        val deviceIds: List<Int> = listOf(deviceId),
    )

    // Live identity snapshots. Refreshed from the OS when the device list changes or a new id is
    // seen; events hit the volatile map without binder traffic.
    @Volatile private var identityByDevice: Map<Int, Pad> = emptyMap()
    @Volatile private var sourceIdsByPort: Array<String?> = arrayOfNulls(MAX_PADS)
    private val fallbackPads = HashMap<Int, Pad>()
    private var fallbackNextIndex = MAX_PADS
    private val boundSourcePorts = HashMap<String, Int>()

    private fun syntheticSourceId(port: Int): String =
        "AndroidPad-USB-${port.coerceIn(0, MAX_PADS - 1)}"

    /** Scan live gamepad nodes and build identities. May call into Android's InputDevice service. */
    private fun scanPads(): List<Pad> {
        val nodes = ArrayList<PadIdentityIndex.Node>()
        val names = HashMap<Int, String>()
        for (id in runCatching { InputDevice.getDeviceIds() }.getOrDefault(IntArray(0))) {
            val dev = InputDevice.getDevice(id) ?: continue
            if (dev.isVirtual) continue
            val src = dev.sources
            val isGamepad = (src and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
            val isJoystick = (src and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
            if (!isGamepad && !isJoystick) continue
            val descriptor = dev.descriptor ?: continue
            val name = dev.name ?: "Controller"
            names[id] = name
            nodes.add(
                PadIdentityIndex.Node(
                    deviceId = id,
                    descriptor = descriptor,
                    gamepad = isGamepad,
                    name = name,
                    vendorId = dev.vendorId,
                    productId = dev.productId,
                ),
            )
        }
        val identities = PadIdentityIndex.index(nodes)
        val nameCounts = identities.groupingBy { names[it.deviceId] ?: "Controller" }.eachCount()
        val descriptorCounts = identities.groupingBy { it.descriptor }.eachCount()
        val nameOrdinals = HashMap<String, Int>()
        return identities.map { ident ->
            val name = names[ident.deviceId] ?: "Controller"
            val ordinal = nameOrdinals.getOrPut(name) { 0 }
            nameOrdinals[name] = ordinal + 1
            val label = when {
                (descriptorCounts[ident.descriptor] ?: 1) > 1 -> "$name #${ident.collisionIndex + 1}"
                (nameCounts[name] ?: 1) > 1 -> "$name #${ordinal + 1}"
                else -> name
            }
            Pad(
                descriptor = ident.descriptor,
                name = name,
                deviceId = ident.deviceId,
                instanceIndex = ident.instanceIndex,
                collisionIndex = ident.collisionIndex,
                sourceId = ident.sourceId,
                key = ident.key,
                label = label,
                deviceIds = ident.deviceIds,
            )
        }
    }

    /** Rebuild the identity snapshots from the OS and re-sync native source bindings. */
    @Synchronized
    fun refreshIdentities(): List<Pad> {
        val pads = scanPads()
        val byDevice = HashMap<Int, Pad>()
        for (pad in pads) for (id in pad.deviceIds) byDevice[id] = pad
        identityByDevice = byDevice
        // A Joy-Con half can be claimed before its partner shows up; when the two merge,
        // move the slot claim to the pair's canonical id so both halves share one slot.
        for (i in slots.indices) {
            val id = slots[i]
            if (id >= 0) {
                val canonical = byDevice[id]?.deviceId
                if (canonical != null && canonical != id) slots[i] = canonical
            }
        }
        val activeIds = runCatching { InputDevice.getDeviceIds() }.getOrDefault(IntArray(0)).toSet()
        fallbackPads.keys.retainAll { it in activeIds && it !in identityByDevice }
        syncSourceBindings()
        return pads
    }

    /** Begin session reset: drop cached identities and native source bindings. */
    private fun clearFallbackIdentities() {
        fallbackPads.clear()
        fallbackNextIndex = MAX_PADS
    }

    /** Connected gamepads, one entry per physical controller (see [PadIdentityIndex]). */
    fun connectedPads(): List<Pad> = refreshIdentities()

    /**
     * Identity of a live device id. Missing ids (a node the scan skipped, or a race with a hot
     * plug) get a fallback identity with a monotonic counter so they can never collide with a
     * connected pad's source id or key.
     */
    @Synchronized
    private fun identityOf(deviceId: Int): Pad {
        if (deviceId < 0) return Pad("", "Controller", deviceId)
        identityByDevice[deviceId]?.let { return it }
        refreshIdentities()
        identityByDevice[deviceId]?.let { return it }
        fallbackPads[deviceId]?.let { return it }
        val dev = runCatching { InputDevice.getDevice(deviceId) }.getOrNull()
        val descriptor = dev?.descriptor ?: descriptorOf(deviceId) ?: "unknown"
        val liveKeys = identityByDevice.values.map { it.key }.toSet() + fallbackPads.values.map { it.key }.toSet()
        val liveDescriptors = identityByDevice.values.map { it.descriptor }.toSet() +
            fallbackPads.values.map { it.descriptor }.toSet()
        var collision = if (descriptor in liveDescriptors) 1 else 0
        var key = if (collision == 0) descriptor else "$descriptor#$collision"
        while (key in liveKeys) {
            collision++
            key = "$descriptor#$collision"
        }
        val index = fallbackNextIndex++
        val pad = Pad(
            descriptor = descriptor,
            name = dev?.name ?: "Controller",
            deviceId = deviceId,
            instanceIndex = index,
            collisionIndex = collision,
            sourceId = "AndroidPad-$index",
            key = key,
            label = dev?.name ?: "Controller",
        )
        fallbackPads[deviceId] = pad
        return pad
    }

    /** Persistent identity key for a live device id (works after the pad has been scanned). */
    fun pinKeyForDevice(deviceId: Int): String? =
        if (deviceId < 0) descriptorOf(deviceId)
        else identityByDevice[deviceId]?.key ?: identityOf(deviceId).key

    /** Distinct JNI source identifier for a live device id, e.g. `AndroidPad-1`. */
    fun sourceIdForDevice(deviceId: Int): String {
        if (deviceId < 0) return sourceIdForPort(0)
        val synthetic = syntheticPads[deviceId]
        if (synthetic != null) return syntheticSourceId(synthetic)
        return identityByDevice[deviceId]?.sourceId ?: identityOf(deviceId).sourceId
    }

    /** Distinct source identifier for whoever currently drives [port], for the JNI output path.
     *  An unbound port gets a non-pad fallback id the native side leaves unmatched, so it uses
     *  the explicit port instead of an earlier pad's binding. */
    fun sourceIdForPort(port: Int): String =
        sourceIdsByPort.getOrNull(port) ?: "Port-${port.coerceIn(0, MAX_PADS - 1)}"

    /** Recompute source -> port bindings from the live slot claims and synthetic takes. Tells
     *  native only what changed, and unbinds sources that no longer drive a port. */
    @Synchronized
    private fun syncSourceBindings() {
        val desired = LinkedHashMap<String, Int>()
        for (i in slots.indices) {
            val id = slots[i]
            if (id < 0) continue
            val source = identityByDevice[id]?.sourceId ?: fallbackPads[id]?.sourceId ?: continue
            desired[source] = i
        }
        for (port in syntheticPads.values) {
            val target = port.coerceIn(0, MAX_PADS - 1)
            desired[syntheticSourceId(target)] = target
        }
        val next = arrayOfNulls<String>(MAX_PADS)
        for ((source, port) in desired) next[port] = source
        for ((source, oldPort) in boundSourcePorts.toList()) {
            if (desired[source] != oldPort) {
                boundSourcePorts.remove(source)
                runCatching { kr.co.iefriends.pcsx2.NativeApp.unbindPadSource(source) }
            }
        }
        for ((source, port) in desired) {
            if (boundSourcePorts[source] != port) {
                boundSourcePorts[source] = port
                runCatching { kr.co.iefriends.pcsx2.NativeApp.bindPadSource(source, port) }
            }
        }
        sourceIdsByPort = next
    }

    private fun unbindAllSources() {
        for (source in boundSourcePorts.keys.toList()) {
            runCatching { kr.co.iefriends.pcsx2.NativeApp.unbindPadSource(source) }
        }
        boundSourcePorts.clear()
        sourceIdsByPort = arrayOfNulls(MAX_PADS)
    }

    /** True while any real gamepad or joystick is attached, a handheld's built-in pad included.
     *  Virtual devices (the on-screen keyboard and the like, negative id) don't count. A pad the USB
     *  takeover drives has no Android input device at all, so it is counted separately. Asks the OS
     *  every time, so the answer is right straight after a hot-plug. */
    fun hasPhysicalGamepad(): Boolean {
        if (syntheticPads.isNotEmpty() || directUsbSlots != 0) return true
        for (id in runCatching { InputDevice.getDeviceIds() }.getOrDefault(IntArray(0))) {
            val dev = InputDevice.getDevice(id) ?: continue
            if (dev.isVirtual) continue
            val src = dev.sources
            if ((src and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
                (src and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
            ) return true
        }
        return false
    }

    /**
     * A pad we deliver ourselves, and the slot it belongs to.
     *
     * The USB takeover claims a controller's interface, which destroys its Android input device,
     * so its events are synthesised with an id no real device has. Without this they would fall
     * into the `deviceId < 0` case below and always play as player 1, silently ignoring the slot
     * the user pinned -- which is the one thing the pin exists to control.
     */
    @Volatile private var syntheticPads: Map<Int, Int> = emptyMap()

    @Synchronized
    fun setSyntheticPad(deviceId: Int, port: Int) {
        syntheticPads = syntheticPads + (deviceId to port.coerceIn(0, MAX_PADS - 1))
        syncSourceBindings()
    }

    @Synchronized
    fun clearSyntheticPad(deviceId: Int) {
        syntheticPads = syntheticPads - deviceId
        syncSourceBindings()
    }

    fun hasDirectUsbPad(port: Int): Boolean = directUsbSlots and (1 shl port) != 0

    fun directUsbPadCount(): Int = Integer.bitCount(directUsbSlots)

    /** USB reservations outlive VM resets because the input devices stay open across games. */
    fun reserveDirectUsbSlot(candidates: List<Pad>): Int? {
        val connected = connectedPads()
        val available = (0 until activeSlotCount()).filter { port ->
            !hasDirectUsbPad(port) && (port !in syntheticPads.values)
        }
        val port = available.firstOrNull { port ->
            val assigned = slots[port]
            val reservedByOther = connected.any { pad ->
                pinned[pad.key] == port && candidates.none { it.deviceId == pad.deviceId }
            }
            !reservedByOther &&
                (assigned == -1 || InputDevice.getDevice(assigned) == null ||
                    candidates.any { it.deviceId == assigned })
        } ?: return null
        directUsbSlots = directUsbSlots or (1 shl port)
        return port
    }

    fun releaseDirectUsbSlot(port: Int) {
        directUsbSlots = directUsbSlots and (1 shl port).inv()
    }

    fun defaultSyntheticPort(): Int =
        if (allToPlayer1) 0 else (0 until activeSlotCount()).firstOrNull { !hasDirectUsbPad(it) } ?: 0

    /**
     * The controller that should answer for [port] when nothing has claimed it yet.
     *
     * One pad must not be able to answer for every slot. Guessing used to mean "the pad you last
     * touched", and that names the SAME controller for every port -- so a single DualSense
     * swallowed both players' rumble and the other pad stayed silent no matter which slot it was
     * in. Instead, deal the controllers nobody has spoken for out to the players nobody has
     * spoken for, in order.
     *
     * Pinned pads and pinned ports are removed from both sides first, so an explicit assignment
     * is never part of the deal and never has a leftover handed to it. Returns -1 when this port
     * genuinely has no controller behind it -- buzzing someone else's pad is worse than silence.
     */
    fun fallbackDeviceIdForPort(port: Int): Int {
        if (port !in slots.indices) return -1
        if (allToPlayer1) return if (port == 0) connectedPads().firstOrNull()?.deviceId ?: -1 else -1
        val free = connectedPads().filter { pinned[it.key] == null }
        if (free.isEmpty()) return -1
        val pinnedPorts = pinned.values.toSet()
        var rank = 0
        for (p in 0 until port) if (p !in pinnedPorts) rank++
        return free.getOrNull(rank)?.deviceId ?: -1
    }

    /**
     * The other controllers playing as [port] besides [primary], so that player's rumble reaches
     * all of them: every connected pad pinned to it. Each still goes where its own rumble
     * setting says ([rumbleMode]), Off included. One device per physical controller, never
     * [primary]'s, and none for a pin Multitap does not arm.
     */
    fun otherDevicesForPort(port: Int, primary: Int): IntArray {
        if (allToPlayer1 && port != 0) return IntArray(0)
        if (!allToPlayer1 && (pinned.isEmpty() || port !in 0 until activeSlotCount())) return IntArray(0)
        val primaryKey = if (primary >= 0) identityOf(primary).key else null
        return connectedPads()
            .filter { (allToPlayer1 || pinned[it.key] == port) && it.key != primaryKey }
            .map { it.deviceId }
            .toIntArray()
    }

    /** Fired exactly once, the first time the 2nd controller (slot 1 = P2 main) joins,
     *  so the app can hot-plug the native Pad2 slot before any P2 input is sent. Tap
     *  slots (2-7) don't use this — they're armed at boot / by the Multitap toggle. */
    @Volatile var onPlayer2Joined: (() -> Unit)? = null

    @Synchronized
    fun reset() {
        for (i in slots.indices) slots[i] = -1
        pad2Enabled = false
        unbindAllSources()
        identityByDevice = emptyMap()
        clearFallbackIdentities()
    }

    /** Release the slot a now-departed device held, so a re-enumerated controller re-claims from the
     *  top. Called on device removal: AYANEO handhelds power-cycle the built-in pad on sleep/wake and
     *  it comes back with a NEW deviceId — the stale id otherwise keeps owning Player 1's slot, and
     *  the woken pad claims slot 1 (an un-armed PS2 port 2), so gameplay input goes nowhere (#394). */
    @Synchronized
    fun forgetDevice(deviceId: Int) {
        if (deviceId < 0) return
        for (i in slots.indices) if (slots[i] == deviceId) slots[i] = -1
        fallbackPads.remove(deviceId)
        // Drop the departed device from the snapshot so its source binding is unbound by the refresh.
        identityByDevice = identityByDevice - deviceId
        refreshIdentities()
    }

    /** Free every slot whose claimed device is no longer connected. Called on resume / focus regain
     *  as a backstop for [forgetDevice] when the remove event landed while we were paused.
     *  [activeDeviceIds] is `InputDevice.getDeviceIds()`. */
    @Synchronized
    fun pruneStale(activeDeviceIds: IntArray) {
        for (i in slots.indices) {
            val id = slots[i]
            if (id >= 0 && id !in activeDeviceIds) slots[i] = -1
        }
        syncSourceBindings()
        if (identityByDevice.keys.any { it !in activeDeviceIds } ||
            fallbackPads.keys.any { it !in activeDeviceIds }) {
            refreshIdentities()
        }
    }

    /** Whether a connected controller is pinned to player 2, whose port must then be plugged in
     *  even when it is the only controller there. A Joy-Con pair counts once. */
    fun player2Pinned(): Boolean =
        connectedPads().any { pinned[it.key] == 1 }

    /** Connected physical controllers, a Joy-Con pair once, plus USB-takeover pads. */
    fun connectedPadCount(): Int = connectedPads().size + directUsbPadCount()

    /** True once a second controller has joined this session (P2 main is live). */
    fun coopActive(): Boolean = slots[1] != -1

    /** Android InputDevice id assigned to a unified pad slot, or -1 if unclaimed.
     *  Lets per-slot PS2 rumble buzz the right pad. */
    @Synchronized
    fun deviceIdForPort(port: Int): Int {
        if (port !in slots.indices) return -1

        // Everything on player 1: the controller that pressed something last answers for it.
        if (allToPlayer1) {
            if (port != 0) return -1
            val live = slots[0]
            if (live >= 0 && runCatching { InputDevice.getDevice(live) }.getOrNull() != null) return live
            return -1
        }

        // A PIN OUTRANKS A CLAIM. Slots are filled first-to-press, so a pad can auto-claim a
        // port before the user ever states a preference -- on a handheld the built-in pad
        // usually claims 0, pushing an external controller to 1. Reading the slot first meant
        // the stale claim answered for the port the user had since assigned elsewhere, so a
        // DualSense pinned to player 1 still replied as player 2.
        //
        // Checked against connected pads, so a pin for a controller that is not plugged in
        // does not black-hole the port.
        //
        // Several pads can be pinned to one player: the one that pressed something last holds
        // the live slot and answers. The others get the player's rumble too (otherDevicesForPort).
        if (pinned.isNotEmpty()) {
            val pads = connectedPads()
            val live = slots[port]
            if (live >= 0) {
                val dev = runCatching { InputDevice.getDevice(live) }.getOrNull()
                if (dev != null && pinned[identityOf(live).key] == port) return live
            }
            for (pad in pads) {
                if (pinned[pad.key] == port) return pad.deviceId
            }
        }

        val claimed = slots[port]
        if (claimed >= 0) {
            // Drop the claim if the device is gone (ids are reassigned on every reconnect) or
            // if it has since been pinned to somebody else. Self-healing here keeps a stale
            // slot from outliving the session that made it.
            val dev = runCatching { InputDevice.getDevice(claimed) }.getOrNull()
            if (dev != null && !pinnedElsewhere(identityOf(claimed).key, port)) return claimed
            slots[port] = -1
            syncSourceBindings()
        }
        return -1
    }

    /**
     * Map a physical input device to a unified PS2 pad slot (0..7, or 0..1 when multitap
     * is off), claiming the next free slot. Synthetic / virtual events (deviceId < 0)
     * and non-gamepad nodes never claim a slot — they're treated as Player 1.
     */
    @Synchronized
    fun portForDevice(deviceId: Int): Int {
        if (allToPlayer1) {
            // Remembered as the last to press, so it answers for player 1 (deviceIdForPort). Only
            // a real pad node: a DualSense's touchpad node is not where its motors are.
            if (deviceId >= 0) {
                val src = runCatching { InputDevice.getDevice(deviceId)?.sources }.getOrNull() ?: 0
                if ((src and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
                    (src and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
                ) {
                    val canonical = identityOf(deviceId).deviceId
                    if (slots[0] != canonical) {
                        slots[0] = canonical
                        syncSourceBindings()
                    }
                }
            }
            return 0
        }
        // The USB takeover's synthetic id, which belongs to the slot it was started for.
        syntheticPads[deviceId]?.let { port ->
            if (port == 1 && !pad2Enabled) { pad2Enabled = true; onPlayer2Joined?.invoke() }
            return port
        }
        if (deviceId < 0) return 0
        val pad = identityOf(deviceId)
        // A Joy-Con pair's two halves share one Pad identity, so both resolve to its canonical
        // device id and claim the same slot. Two distinct pads (Switch-mode clones included)
        // have distinct identities and claim separate slots normally.
        val canonical = pad.deviceId
        // Fast path: already-claimed nodes (no InputDevice lookup).
        for (i in slots.indices) if (slots[i] == canonical) return i
        val dev = InputDevice.getDevice(deviceId)
        // Only a real GAMEPAD/JOYSTICK node may claim a slot. One physical controller
        // (notably a DualSense over Bluetooth) enumerates as SEVERAL InputDevices — a
        // gamepad node PLUS a touchpad/mouse node. Gating claims to gamepad sources stops
        // a secondary node from eating a slot and splitting one pad across two players.
        val src = dev?.sources ?: 0
        val isPad = (src and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
            (src and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
        if (!isPad) return 0 // touchpad / mouse / keyboard node → treat as P1, don't claim
        val maxSlots = activeSlotCount()
        // A hand-picked slot beats press order. Written into `slots` too, so everything reading
        // the live assignment agrees with the pin. A pin into a multitap slot is ignored while
        // Multitap is off: that PS2 port is not armed, so routing there drops the pad's input
        // entirely -- worse than the press-order slot it would otherwise get.
        pinned[pad.key]?.let { port ->
            if (port < maxSlots) {
                slots[port] = canonical
                if (port == 1 && !pad2Enabled) { pad2Enabled = true; onPlayer2Joined?.invoke() }
                syncSourceBindings()
                return port
            }
        }
        for (i in 0 until maxSlots) {
            // A pinned slot belongs to its controller even while that controller is away;
            // handing it to the next pad to press a button is what the pin exists to prevent.
            if (pinned.containsValue(i) || hasDirectUsbPad(i)) continue
            if (slots[i] == -1) {
                slots[i] = canonical
                if (i == 1 && !pad2Enabled) { pad2Enabled = true; onPlayer2Joined?.invoke() }
                syncSourceBindings()
                return i
            }
        }
        return 0 // all slots taken -> fold into Player 1
    }
}
