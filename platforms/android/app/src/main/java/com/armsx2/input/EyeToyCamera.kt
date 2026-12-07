// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

import android.content.Context
import com.armsx2.runtime.MainActivityRuntime
import kr.co.iefriends.pcsx2.NativeApp

/**
 * The camera an emulated EyeToy sees through. The core's EyeToy takes its frames from one of the
 * device's cameras (pcsx2/USB/usb-eyetoy/cam-android.cpp); this is the app's side of it: which
 * cameras there are, which one each port's EyeToy uses, and the permission.
 *
 * Android asks for the permission when a game turns the EyeToy on ([wanted]), and the EyeToy's
 * settings offer it ahead of time. The pick is stored in the ini, as the port's
 * webcam_device_name, where the core reads it.
 */
object EyeToyCamera {
    /** The core's type name for the EyeToy (EyeToyWebCamDevice::TypeName). */
    const val TYPE = "webcam"
    const val PERMISSION = "android.permission.CAMERA"

    /** Which way a camera faces, numbered as camera2 numbers it. */
    const val FRONT = 0
    const val BACK = 1
    const val EXTERNAL = 2

    data class Camera(val id: String, val facing: Int)

    fun granted(context: Context): Boolean = permissionGranted(context, PERMISSION)

    /** The device's cameras that give a picture, front first, then back, then external. */
    fun list(): List<Camera> = order(parse(runCatching { NativeApp.eyeToyCameras() }.getOrNull().orEmpty()))

    /** Native's list: one "<camera id>\t<facing>" per line. */
    internal fun parse(raw: String): List<Camera> = raw.lines().mapNotNull { line ->
        val tab = line.indexOf('\t')
        if (tab <= 0) return@mapNotNull null
        val facing = line.substring(tab + 1).trim().toIntOrNull() ?: return@mapNotNull null
        Camera(line.substring(0, tab), facing)
    }

    /** Front, then back, then external, each kind in the order Android lists it. */
    internal fun order(cameras: List<Camera>): List<Camera> = cameras.sortedBy { kind(it.facing) }

    /**
     * The camera a port's EyeToy opens for [picked], out of [cameras] as [order] has them: that one
     * while the device has it, else the first front camera, else the first back one, else the first.
     * cam-android-util.h's PickCamera makes the same pick.
     */
    internal fun effective(cameras: List<Camera>, picked: String): Camera? =
        cameras.firstOrNull { picked.isNotEmpty() && it.id == picked } ?: cameras.firstOrNull()

    /** Each camera's name in the picker, numbered where the device has more than one of its kind. */
    internal fun labels(cameras: List<Camera>, front: String, back: String, external: String): List<String> {
        val counts = cameras.groupingBy { kind(it.facing) }.eachCount()
        val seen = mutableMapOf<Int, Int>()
        return cameras.map { camera ->
            val kind = kind(camera.facing)
            val name = when (kind) {
                FRONT -> front
                BACK -> back
                else -> external
            }
            if ((counts[kind] ?: 0) > 1) {
                val n = (seen[kind] ?: 0) + 1
                seen[kind] = n
                "$name $n"
            } else {
                name
            }
        }
    }

    private fun kind(facing: Int): Int = if (facing == FRONT || facing == BACK) facing else EXTERNAL

    /** The camera id stored for [port]'s EyeToy, empty for the default. */
    fun picked(port: Int): String = runCatching { NativeApp.usbEyeToyCamera(port) }.getOrNull().orEmpty()

    /** Stores [id] for [port]'s EyeToy. An EyeToy in a running game switches to it at once. */
    fun pick(port: Int, id: String) {
        runCatching { NativeApp.usbSetEyeToyCamera(port, id) }
    }

    /**
     * A game turned the EyeToy on and the permission is not held (native, from the camera's
     * thread): ask for it. Android shows the prompt twice at most, so the EyeToy's settings also
     * open Android's own page for it.
     */
    fun wanted() {
        val activity = MainActivityRuntime.instance ?: return
        activity.runOnUiThread {
            if (!granted(activity)) runCatching { activity.cameraPermissionAction.launch(PERMISSION) }
        }
    }
}
