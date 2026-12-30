// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.app.Application
import android.content.ClipboardManager
import android.content.ContentResolver
import android.content.Context
import android.content.Intent
import android.content.SharedPreferences
import android.content.pm.PackageManager
import android.content.res.Resources
import java.io.File

/**
 * What the app asks Android's Context for. The data root stands for the app's folder on shared storage, where the core
 * keeps its files; what is the UI's own is in the folder "ui" inside it.
 */
class LinuxContext(private val dataRoot: File, uiDir: File) : Context() {
    private val own = File(dataRoot, "ui")
    private val prefs = HashMap<String, FilePrefs>()
    private val resources = Resources(File(uiDir, "res"), File(uiDir, "assets"), com.armsx2.R::class.java)
    private val resolver = ContentResolver()
    private val packages = PackageManager()
    private val clipboard = ClipboardManager()
    private fun dir(f: File) = f.apply { mkdirs() }

    override fun getApplicationContext(): Context = android.app.Activity.application
    override fun getSharedPreferences(name: String, mode: Int): SharedPreferences =
        synchronized(prefs) { prefs.getOrPut(name) { FilePrefs(File(own, "$name.json")) } }
    fun savePreferences() = synchronized(prefs) { prefs.values.toList() }.forEach { it.save() }

    override fun getDataDir() = dir(own)
    override fun getFilesDir() = dir(File(own, "files"))
    override fun getNoBackupFilesDir() = dir(File(own, "files"))
    override fun getDir(name: String, mode: Int) = dir(File(own, name))
    // Clear cached data recursively deletes this directory's contents. Fontconfig
    // and the open image cache have separate lifetimes.
    override fun getCacheDir() = dir(File(SettingsSync.uiCache, "tmp"))
    override fun getCodeCacheDir() = cacheDir
    override fun getExternalCacheDir() = cacheDir
    override fun getExternalFilesDir(type: String?) = if (type == null) dir(dataRoot) else dir(File(dataRoot, type))
    override fun getExternalFilesDirs(type: String?): Array<File> = arrayOf(getExternalFilesDir(type))
    override fun getResources() = resources
    override fun getAssets() = resources.assets
    override fun getContentResolver() = resolver
    override fun getPackageManager() = packages
    override fun getPackageName() = "com.armsx2"
    override fun getApplicationInfo() = packages.getApplicationInfo(packageName, 0)
    override fun getMainLooper() = android.os.Looper.getMainLooper()
    override fun getClassLoader(): ClassLoader = LinuxContext::class.java.classLoader
    override fun checkSelfPermission(permission: String) = PackageManager.PERMISSION_GRANTED

    /** Android's services do not exist: whoever asks for one has to do without, as on a device that lacks it. */
    override fun getSystemService(name: String): Any? = if (name == CLIPBOARD_SERVICE) clipboard else null
    override fun getSystemServiceName(c: Class<*>): String? = if (c == ClipboardManager::class.java) CLIPBOARD_SERVICE else null

    /** Nothing here can open a web page or another app, so the player is told the address instead. */
    override fun startActivity(intent: Intent) {
        val text = intent.dataString ?: intent.getStringExtra(Intent.EXTRA_TEXT) ?: return android.util.Log.w("LinuxContext", "nothing opens $intent").let {}
        android.widget.Toast.makeText(this, text, android.widget.Toast.LENGTH_LONG).show()
    }
    override fun startActivity(intent: Intent, options: android.os.Bundle?) = startActivity(intent)
}

fun linuxApplication(context: LinuxContext) = Application(context)
