// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.content.SharedPreferences
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.FileOutputStream
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.util.concurrent.CopyOnWriteArraySet
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit

/**
 * Preferences in one JSON file, each value beside a letter for its type. Changes are in memory at once and on disk a
 * moment later, through a second file that takes the first one's place, so a power cut leaves the old or the new one whole.
 */
class FilePrefs(private val file: File) : SharedPreferences {
    private val values = HashMap<String, Any>()
    private val listeners = CopyOnWriteArraySet<SharedPreferences.OnSharedPreferenceChangeListener>()
    private var dirty = false

    init {
        val text = runCatching { file.readText() }.getOrNull()
        if (text != null) runCatching {
            val o = JSONObject(text)
            for (k in o.keys()) {
                val pair = o.getJSONArray(k)
                values[k] = when (pair.getString(0)) {
                    "i" -> pair.getInt(1)
                    "l" -> pair.getLong(1)
                    "f" -> pair.getDouble(1).toFloat()
                    "b" -> pair.getBoolean(1)
                    "a" -> pair.getJSONArray(1).let { a -> LinkedHashSet(List(a.length()) { a.getString(it) }) }
                    else -> pair.getString(1)
                }
            }
        }.onFailure {
            android.util.Log.e("FilePrefs", "cannot read $file, starting empty", it)
            file.renameTo(File(file.path + ".bad"))
        }
    }

    @Suppress("UNCHECKED_CAST")
    private fun <T> get(k: String, d: T): T = synchronized(this) { values[k] } as T? ?: d
    override fun getAll(): MutableMap<String, *> = synchronized(this) { HashMap(values) }
    override fun getString(k: String, d: String?): String? = get(k, d)
    override fun getStringSet(k: String, d: MutableSet<String>?): MutableSet<String>? = get(k, d)?.let(::LinkedHashSet)
    override fun getInt(k: String, d: Int): Int = get(k, d)
    override fun getLong(k: String, d: Long): Long = get(k, d)
    override fun getFloat(k: String, d: Float): Float = get(k, d)
    override fun getBoolean(k: String, d: Boolean): Boolean = get(k, d)
    override fun contains(k: String): Boolean = synchronized(this) { k in values }
    override fun registerOnSharedPreferenceChangeListener(l: SharedPreferences.OnSharedPreferenceChangeListener) { listeners += l }
    override fun unregisterOnSharedPreferenceChangeListener(l: SharedPreferences.OnSharedPreferenceChangeListener) { listeners -= l }

    override fun edit(): SharedPreferences.Editor = object : SharedPreferences.Editor {
        private val changes = LinkedHashMap<String, Any?>()
        private var wipe = false
        private fun put(k: String, v: Any?) = apply { changes[k] = v }
        override fun putString(k: String, v: String?) = put(k, v)
        override fun putStringSet(k: String, v: MutableSet<String>?) = put(k, v?.let(::LinkedHashSet))
        override fun putInt(k: String, v: Int) = put(k, v)
        override fun putLong(k: String, v: Long) = put(k, v)
        override fun putFloat(k: String, v: Float) = put(k, v)
        override fun putBoolean(k: String, v: Boolean) = put(k, v)
        override fun remove(k: String) = put(k, null)
        override fun clear() = apply { wipe = true }
        override fun commit(): Boolean { apply(); return save() }

        override fun apply() {
            val changed = ArrayList<String>()
            synchronized(this@FilePrefs) {
                if (wipe) { changed += values.keys; values.clear() }
                for ((k, v) in changes) {
                    val old = if (v == null) values.remove(k) else values.put(k, v)
                    if (old != v && k !in changed) changed += k
                }
                if (changed.isNotEmpty()) dirty = true
            }
            wipe = false
            changes.clear()
            if (changed.isEmpty()) return
            writer.schedule(::save, 200, TimeUnit.MILLISECONDS)
            for (k in changed) for (l in listeners) l.onSharedPreferenceChanged(this@FilePrefs, k)
        }
    }

    fun save(): Boolean = synchronized(file) {
        val text = synchronized(this) {
            if (!dirty) return true
            dirty = false
            JSONObject().apply {
                for ((k, v) in values) put(k, JSONArray().put(when (v) {
                    is Int -> "i"; is Long -> "l"; is Float -> "f"; is Boolean -> "b"; is Set<*> -> "a"; else -> "s"
                }).put(if (v is Set<*>) JSONArray(v) else if (v is Float) v.toDouble() else v))
            }.toString(1)
        }
        try {
            file.parentFile.mkdirs()
            val next = File(file.path + ".new")
            FileOutputStream(next).use { it.write(text.toByteArray()); it.fd.sync() }
            Files.move(next.toPath(), file.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING)
            true
        } catch (e: java.io.IOException) {
            android.util.Log.e("FilePrefs", "cannot write $file", e)
            synchronized(this) { dirty = true }
            false
        }
    }

    private companion object {
        val writer = Executors.newSingleThreadScheduledExecutor { Thread(it, "FilePrefs").apply { isDaemon = true } }
    }
}
