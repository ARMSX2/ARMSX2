// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

/**
 * The watchers of the clock limits [AynClocks] holds down: small shells the firmware's service runs, one for a limit
 * and the value it is held at, which put the limit back to its top once the ARMSX2 process is gone.
 */
internal class ClockWatchers {
    /** The limit at [path] is at [cap] from [now] on (ms); null for no cap of ARMSX2's. True when that needs a watcher
     *  started. */
    fun needed(path: String, cap: Long?, now: Long): Boolean = cap != null

    companion object {
        /** Puts the limit at [path] back to [top] once [pid] is gone, unless it changed from [cap]
         *  meanwhile; ends by itself as soon as the limit is no longer [cap]. Its output is closed so the
         *  service doesn't wait on it. */
        fun command(path: String, cap: Long, top: Long, pid: Int, seconds: Int = 3): String =
            "f=$path;(while [ -d /proc/$pid ]&&[ \"$(cat ${'$'}f)\" = $cap ];do sleep $seconds;done;" +
                "[ \"$(cat ${'$'}f)\" = $cap ]&&echo $top >${'$'}f)</dev/null >/dev/null 2>&1 &"
    }
}
