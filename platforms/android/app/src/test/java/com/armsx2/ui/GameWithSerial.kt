package com.armsx2.ui

import com.armsx2.GameInfo

/** A library entry known by its [serial] alone, for the JVM tests that need a game running. Made
 *  without its constructor, which wants an android.net.Uri: a JVM test has none. */
internal fun gameWithSerial(serial: String): GameInfo {
    val unsafe = Class.forName("sun.misc.Unsafe").getDeclaredField("theUnsafe").apply { isAccessible = true }.get(null)
    val game = unsafe.javaClass.getMethod("allocateInstance", Class::class.java).invoke(unsafe, GameInfo::class.java) as GameInfo
    GameInfo::class.java.getDeclaredField("serial").apply { isAccessible = true }.set(game, serial)
    return game
}
