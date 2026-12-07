// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

import android.content.Context

/**
 * RECORD_AUDIO for the emulated PS2 mic. The SingStar device reads the host's built-in microphone
 * through Oboe (pcsx2/USB/usb-mic/audiodev-oboe.cpp), so attaching a mic port needs this permission.
 * It is declared in AndroidManifest.xml and requested here, only when the user turns the microphone
 * on in Settings → Audio — nothing else in the app touches the microphone, and online play's WebRTC path never
 * opens one either (RemotePlayRtc.kt).
 */
internal object Microphone {
    const val PERMISSION = "android.permission.RECORD_AUDIO"

    fun granted(context: Context): Boolean = permissionGranted(context, PERMISSION)
}
