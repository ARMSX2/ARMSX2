// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

/**
 * The watchers of the clock limits [AynClocks] holds down: small shells the firmware's service runs, one for a limit
 * and the value it is held at, which put the limit back to its top once the ARMSX2 process is gone.
 */
internal class ClockWatchers {
    /** By limit, the values a watcher was started for, and when the limit left each ([HELD] while it is there). */
    private val started = HashMap<String, HashMap<Long, Long>>()

    /**
     * The limit at [path] is at [cap] from [now] on (ms); null for no cap of ARMSX2's. True when that needs a watcher
     * started. A cap the system lifted and ARMSX2 set again (every 10 s on the Odin) still has the one it had, and so
     * has a cap that was left for less than the time between two looks.
     */
    fun needed(path: String, cap: Long?, now: Long): Boolean {
        val caps = started.getOrPut(path) { HashMap() }
        for (e in caps) if (e.key != cap && e.value == HELD) e.setValue(now)
        if (cap == null) return false
        val left = caps.put(cap, HELD) ?: return true
        return left != HELD && now - left >= LOOK_SECONDS * 1000L
    }

    /** The watcher for [path] could not be started. */
    fun forget(path: String) {
        started.remove(path)
    }

    companion object {
        /** How often a watcher looks at its limit. */
        private const val LOOK_SECONDS = 3
        private const val HELD = -1L

        /** Puts the limit at [path] back to [top] once [pid] is gone, unless it changed from [cap]
         *  meanwhile; ends by itself once the limit was not at [cap] twice in a row. Its output is closed
         *  so the service doesn't wait on it. The service takes at most 255 bytes. */
        fun command(path: String, cap: Long, top: Long, pid: Int, seconds: Int = LOOK_SECONDS): String =
            "f=$path;(n=0;while [ -d /proc/$pid ]&&[ \$n -lt 2 ];do read v<\$f;[ \$v = $cap ]&&n=0||n=\$((n+1));" +
                "sleep $seconds;done;read v<\$f;[ \$n -lt 2 ]&&[ \$v = $cap ]&&echo $top >\$f)</dev/null >/dev/null 2>&1 &"
    }
}
