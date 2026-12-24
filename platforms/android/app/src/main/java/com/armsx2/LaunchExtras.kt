// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.util.Log
import java.io.File

/**
 * Settings a launch intent can carry for that launch, for driving the app from a workstation with no hands on the
 * device. They are not in the UI and are never saved: each launch replaces those of the one before, once its start is
 * accepted. One without extras clears them, and so does a launch from the app's own library.
 *
 *   adb shell touch /sdcard/Android/data/<package>/files/allow-pine
 *   adb shell am start -n <package>/com.armsx2.Main -a android.intent.action.VIEW --es path <disc> \
 *       --ez armsx2.pine true --ei armsx2.pine_slot 28011 \
 *       --es armsx2.driver <installed driver's id or name, or "system"> \
 *       --es armsx2.driver_import <path on the device to a driver .zip>
 *
 * Any app can send a launch intent, and PINE lets every app on the device read and write the running game and its save
 * states. So the two PINE extras count only while the file allow-pine is in this app's own folder,
 * Android/data/<package>/files on the internal storage, on Android 11 or later: no other app can put it there. It
 * stays until it is deleted or the app is uninstalled. The folder is there once the app has run; a folder made with adb
 * belongs to the shell and not to the app. The PINE switch in the settings needs no file.
 *
 * `armsx2.driver_import` installs the pack (the install is kept, as an import from the driver manager is) and runs the
 * launch on it; `armsx2.driver` is then not needed. A driver is code that runs as this app, so the pack has to be in the
 * same folder, on Android 11 or later too. The log line "launch extras:" says what a launch brought once its start is
 * accepted, and "launch driver:" which driver it resolved to.
 */
object LaunchExtras {
    private const val TAG = "LaunchExtras"

    const val PINE = "armsx2.pine"
    const val PINE_SLOT = "armsx2.pine_slot"
    const val DRIVER = "armsx2.driver"
    const val DRIVER_IMPORT = "armsx2.driver_import"
    const val SYSTEM_DRIVER = "system"
    private const val ALLOW_PINE = "allow-pine"

    /** The extras of one launch intent, null where it has none. */
    data class Extras(
        val pine: Boolean? = null,
        val pineSlot: Int? = null,
        val driver: String? = null,
        val driverImport: String? = null,
    )

    @Volatile private var current = Extras()

    val pine: Boolean? get() = current.pine
    val pineSlot: Int? get() = current.pineSlot

    /** From now on [extras] count, instead of those of the launch before. */
    fun use(extras: Extras) {
        current = extras
        if (extras != Extras())
            Log.i(TAG, "launch extras: pine=${extras.pine} pine_slot=${extras.pineSlot} driver=${extras.driver} driver_import=${extras.driverImport}")
    }

    /** The extras of a launch [intent]. */
    fun of(context: Context, intent: Intent?): Extras {
        val extras = intent?.extras
        val appFiles = context.getExternalFilesDir(null)
        val asksPine = extras?.containsKey(PINE) == true || extras?.containsKey(PINE_SLOT) == true
        val takesPine = asksPine && pineAllowed(appFiles, Build.VERSION.SDK_INT)
        if (asksPine && !takesPine)
            Log.w(TAG, "launch extras: refused PINE: it takes the file $appFiles/$ALLOW_PINE, on Android 11 or later")
        return Extras(
            pine = if (takesPine) readBoolean(intent, PINE) else null,
            pineSlot = if (takesPine) readInt(intent, PINE_SLOT) else null,
            driver = intent?.getStringExtra(DRIVER)?.trim()?.takeIf { it.isNotEmpty() },
            driverImport = intent?.getStringExtra(DRIVER_IMPORT)?.trim()?.takeIf { it.isNotEmpty() },
        )
    }

    /**
     * The driver this launch runs on when the extras name one: a pair of (true, driver), where a null driver is the
     * system driver. (false, null) when the extras say nothing about the driver, and the settings decide. An import
     * that fails, or a name that matches no installed driver, falls back to the settings and says so in the log.
     * Runs on the VM launch thread: an import reads and unpacks the zip.
     */
    fun resolveDriver(context: Context, installed: List<CustomDriver.InstalledDriver>): Pair<Boolean, CustomDriver.InstalledDriver?> {
        current.driverImport?.let { path ->
            current = current.copy(driverImport = null)
            val appFiles = context.getExternalFilesDir(null)
            val pack = importablePack(path, appFiles, Build.VERSION.SDK_INT)
            val imported = pack?.let { CustomDriver.installFromUri(context, Uri.fromFile(it)) }
            if (imported != null) {
                current = current.copy(driver = imported.id)
                Log.i(TAG, "launch driver: imported '$path' as ${imported.id}")
                return true to imported
            }
            if (pack == null)
                Log.w(TAG, "launch driver: refused '$path': a pack must be in $appFiles, on Android 11 or later; the settings decide")
            else
                Log.w(TAG, "launch driver: could not import '$path'; the settings decide")
        }
        val wanted = current.driver ?: return false to null
        if (wanted.equals(SYSTEM_DRIVER, ignoreCase = true)) {
            Log.i(TAG, "launch driver: system")
            return true to null
        }
        val match = installed.firstOrNull { it.id == wanted }
            ?: installed.firstOrNull { it.name.equals(wanted, ignoreCase = true) }
        if (match == null) {
            Log.w(TAG, "launch driver: no installed driver is '$wanted' (installed: " +
                installed.joinToString { "${it.id} '${it.name}'" } + "); the settings decide")
            return false to null
        }
        Log.i(TAG, "launch driver: ${match.id} '${match.name}'")
        return true to match
    }

    /** The driver pack at [path], links resolved, when it is inside [appFiles], the app's own folder on shared storage;
     *  else null. Before Android 11 ([sdk] 30) an app with the storage permission can write there too, so no path will do. */
    internal fun importablePack(path: String, appFiles: File?, sdk: Int): File? {
        if (appFiles == null || sdk < Build.VERSION_CODES.R) return null
        return runCatching { File(path).canonicalFile.takeIf { it.startsWith(appFiles.canonicalFile) } }.getOrNull()
    }

    /** Whether a launch extra may turn PINE on or off: when the device's owner put [ALLOW_PINE] into [appFiles], the app's
     *  own folder on shared storage. Not before Android 11 ([sdk] 30), as in [importablePack]. */
    internal fun pineAllowed(appFiles: File?, sdk: Int): Boolean =
        appFiles != null && sdk >= Build.VERSION_CODES.R && File(appFiles, ALLOW_PINE).isFile

    // `am start --ez` sends a boolean, `--es` a string, `--ei` an int; take any of them.
    @Suppress("DEPRECATION")
    private fun readBoolean(intent: Intent?, key: String): Boolean? =
        when (val v = intent?.extras?.get(key)) {
            is Boolean -> v
            is String -> v.trim().lowercase().let { it == "true" || it == "1" || it == "on" }
            is Int -> v != 0
            else -> null
        }

    @Suppress("DEPRECATION")
    private fun readInt(intent: Intent?, key: String): Int? =
        when (val v = intent?.extras?.get(key)) {
            is Int -> v
            is Long -> v.toInt()
            is String -> v.trim().toIntOrNull()
            else -> null
        }
}
