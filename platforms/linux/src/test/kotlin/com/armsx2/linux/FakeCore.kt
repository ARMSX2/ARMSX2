// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import kr.co.iefriends.pcsx2.NativeApp
import java.io.File
import java.nio.file.Files
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.CountDownLatch

/** Answers the native methods of NativeApp and HostBridge (tools/AndroidClasses.java, "fake"). It "runs" a game by waiting. */
object FakeCore {
    private val profiles = mutableSetOf<String>()
    var resumePath = ""
    val played = linkedMapOf<String, Pair<Long, Long>>()
    val checksums = mutableMapOf<String, String>()
    var canReset = true
    var copyTo: File? = null
    var desktop = false
    @Volatile var hardware = true
    var circleConfirm = false
    private var frames = 0
    /** PCSX2.ini as the program holds it. */
    val base = LinkedHashMap<String, List<String>>()
    /** Every call, oldest first, as name(arguments). */
    val calls = CopyOnWriteArrayList<String>()
    @Volatile var visible = false
    @Volatile var opaque = false
    var onInvalidate: () -> Unit = {}
    @Volatile private var game: CountDownLatch? = null

    fun bootFromHost() { game = CountDownLatch(1) }
    fun endFromHost() { game?.countDown(); game = null }

    fun loadIni(f: File) {
        var section = ""
        f.forEachLine { raw ->
            val l = raw.trim()
            if (l.startsWith("[")) section = l.trim('[', ']')
            else if ('=' in l && !l.startsWith(";")) base.merge(section + "/" + l.substringBefore('=').trim(), listOf(l.substringAfter('=').trim())) { a, b -> a + b }
        }
    }

    @JvmStatic
    fun call(name: String, returnType: String, a: Array<Any?>): Any? {
        calls += name + a.joinToString(",", "(", ")")
        val answer: Any? = when (name) {
            "getInputProfiles" -> profiles.toTypedArray()
            "getGameTitle" -> {
                val serial = File(a[0] as String).name.substringBefore(' ')
                val crc = checksums[serial] ?: return null
                "title|$serial|$serial ($crc)"
            }
            "saveInputProfile" -> profiles.add(a[0] as String) || a[1] == true
            "loadInputProfile" -> a[0] in profiles
            "resumePath" -> resumePath
            "getPlayHistory" -> played.flatMap { (serial, time) ->
                listOf(serial, time.first.toString(), time.second.toString())
            }.toTypedArray()
            "resetPlayTime" -> canReset && played.remove(a[0] as String) != null
            "copyGameSettings" -> copyTo?.also {
                check(a[0] == "SLUS-20312" && a[1] == "FF000001")
                it.writeText("[SPU2/Output]\nStandardVolume = 73\n")
            }?.let { arrayOf("SPU2/Output/StandardVolume", "73") }
            "hasDesktop" -> desktop
            "regionalCircleConfirm" -> circleConfirm
            "getPresentedFrameCount" -> ++frames
            "waitForVMEnd" -> { game?.await(); null }
            "saveStateToSlot", "loadStateFromSlot" -> true
            "setVisible" -> { visible = a[0] as Boolean; opaque = a[1] as Boolean; null }
            "invalidate" -> { onInvalidate(); null }
            "setBaseSetting" -> synchronized(base) {
                val v = a[3] as String?
                val key = "${a[0]}/${a[1]}"
                if (v == null) base.remove(key) else base[key] = if (a[2] == "list") v.split('\n') else listOf(v)
                null
            }
            "keyboardName" -> when (a[0]) { 224 -> "Control"; 4 -> "A"; else -> "" }
            "getMappingDevices" -> arrayOf("SDL-1", "Test gamepad")
            "getVibrationMotors" -> arrayOf("SDL-1/LargeMotor", "SDL-1/SmallMotor")
            "mapController" -> true
            "getInputOptions" -> arrayOf("Controller", "None", "Not connected", "Controller", "DualShock2", "DualShock 2",
                "DualShock2.motors", "LargeMotor", "Large motor", "DualShock2", "Cross", "Cross", "DualShock2", "LRight", "Left stick right", "Hotkeys", "OpenPauseMenu", "Open pause menu")
            "getBaseSettings" -> synchronized(base) { base.flatMap { (k, vs) -> vs.flatMap { listOf(k.substringBeforeLast('/'), k.substringAfterLast('/'), it) } }.toTypedArray() }
            // The serial is the first word of the file's name, if it looks like one.
            "getGameSerialFromFd" -> Files.readSymbolicLink(File("/proc/self/fd/${a[0]}").toPath()).fileName.toString().substringBefore(' ').takeIf { it.matches(Regex("[A-Z]{4}-\\d{5}")) }
            "getBiosInfoFromFd" -> com.armsx2.BiosInfo(0x0230, 1, "USA v02.30", "USA")
            "runVMThread", "runWithBootMode" -> {
                val over = CountDownLatch(1)
                game = over
                NativeApp.vmSetPaused(false)
                over.await()
                game = null
                true
            }
            "hasActiveVM" -> game != null
            "pause" -> { NativeApp.vmSetPaused(true); null }
            "resume" -> { NativeApp.vmSetPaused(false); null }
            "shutdownVM" -> { game?.countDown(); null }
            "isHardwareRenderer" -> hardware
            "toggleSoftwareRendering" -> { hardware = !hardware; null }
            "gameIniBeginWrite", "gameIniBeginWriteForSerial", "gameIniCommitWrite" -> true
            else -> null
        }
        return answer ?: when (returnType) {
            "Z" -> false; "I" -> 0; "J" -> 0L; "F" -> 0f; "D" -> 0.0; "B" -> 0.toByte(); "S" -> 0.toShort(); "C" -> ' '
            // The core answers a text it does not have with an empty one.
            "Ljava/lang/String;" -> if (name == "getGameSerialFromFd" || name == "missingCpuFeature") null else ""
            else -> null
        }
    }
}
