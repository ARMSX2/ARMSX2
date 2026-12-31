// SPDX-License-Identifier: GPL-3.0-or-later

package com.armsx2.ui.common

import android.content.Context
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.compose.currentStateAsState
import com.armsx2.i18n.str
import com.armsx2.ui.settings.SegmentedRow
import java.io.File
import java.security.MessageDigest
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import kr.co.iefriends.pcsx2.NativeApp

/** Local device preference, independent of ARMSX2's per-game settings/saves. */
internal object LsfgNpu {
    private const val KEY = "lsfg.tier"
    private const val HASH = "ad59bdfded60484eb8ea1eecf1bc043fa0bb38a4f1bbadf2fef9c8660cdda772"
    private fun prefs(c: Context) = c.getSharedPreferences("lsfg_npu", Context.MODE_PRIVATE)
    // 0 GPU, 1 Tier 1, 2/3/4 Tier 2 at 720/900/1080.
    fun tier(c: Context) = prefs(c).getInt(KEY, 0).takeIf { it in 0..4 } ?: 0
    fun resolution(c: Context) = prefs(c).getInt("lsfg.t2.size", 0).coerceIn(0, 2)

    @Synchronized
    fun choose(c: Context, tier: Int): Boolean {
        if (!NativeApp.lsfgNpuSelect(tier)) return false
        val edit = prefs(c).edit().putInt(KEY, tier)
        if (tier >= 2) edit.putInt("lsfg.t2.size", tier - 2)
        edit.apply()
        return true
    }

    // Only the application's own imported DLL and the pinned DSP asset.
    private val probeLock = Any()

    private fun check(c: Context, path: String): Int = synchronized(probeLock) { probe(c, path) }

    private fun probe(c: Context, path: String): Int = runCatching {
        val dll = File(c.filesDir, "lsfg/Lossless.dll")
        if (dll.absolutePath != path || !dll.isFile) return -2
        val root = File(c.filesDir, "lsfg-hexagon")
        File(root, "params").mkdirs()
        val dsp = File(root, "libthorflow_skel.so")
        fun valid(f: File): Boolean {
            if (!f.isFile) return false
            val hash = MessageDigest.getInstance("SHA-256").digest(f.readBytes())
            return hash.joinToString("") { "%02x".format(it.toInt() and 255) } == HASH
        }
        if (!valid(dsp)) {
            val tmp = File(root, "skel.tmp")
            c.assets.open(dsp.name).use { input -> tmp.outputStream().use { input.copyTo(it) } }
            require(valid(tmp) && tmp.renameTo(dsp))
        }
        NativeApp.lsfgNpuCheck(root.absolutePath, dll.absolutePath)
    }.getOrElse {
        android.util.Log.w("LsfgNPU", "DSP check failed", it)
        -1
    }

    // A restore can race a user selecting GPU. Always read the current preference
    // after probing. Never hold the selection lock while waiting for the DSP.
    @Synchronized
    private fun applyCurrent(c: Context) = NativeApp.lsfgNpuSelect(tier(c))

    // A previous session may have failed while settings were closed. Reopening
    // settings must not silently restart a tier that just exceeded its budget.
    @Synchronized
    fun clearFailedSession(c: Context) {
        if (NativeApp.lsfgNpuStatus() == -3 && tier(c) != 0) choose(c, 0)
    }

    fun checkAndRestore(c: Context, path: String): Int {
        clearFailedSession(c)
        val result = check(c, path)
        if (result > 0) applyCurrent(c)
        return result
    }

    fun restore(c: Context) {
        if (tier(c) == 0) return
        kotlin.concurrent.thread(name = "LSFG-DSP-check") {
            checkAndRestore(c, File(c.filesDir, "lsfg/Lossless.dll").absolutePath)
        }
    }
}

/** Show the GPU until both the DSP and the user's imported DLL pass the check. */
internal fun availableLsfgTier(status: Int, preference: Int): Int =
    if (status > 0 && preference in 1..4) preference else 0

@Composable
internal fun LsfgNpuRow(path: String, importCount: Int) {
    val context = LocalContext.current.applicationContext
    val lifecycle by LocalLifecycleOwner.current.lifecycle.currentStateAsState()
    val resumed = lifecycle.isAtLeast(Lifecycle.State.RESUMED)
    var selected by remember(path, importCount) { mutableIntStateOf(LsfgNpu.tier(context)) }
    var status by remember(path, importCount, resumed) { mutableIntStateOf(0) }

    // Only check on entry, resume or DLL replacement. Poll cheap native state
    // while visible so a mid-game fallback is reflected without retrying it.
    LaunchedEffect(path, importCount, resumed) {
        if (!resumed) return@LaunchedEffect
        status = withContext(Dispatchers.IO) { LsfgNpu.checkAndRestore(context, path) }
        selected = LsfgNpu.tier(context)
        while (status > 0) {
            delay(1000)
            status = NativeApp.lsfgNpuStatus()
        }
        if (status == -3) LsfgNpu.clearFailedSession(context)
    }

    val active = availableLsfgTier(status, selected)
    val choices = listOf(str("perf.lsfg.npu.gpu"), str("perf.lsfg.npu.tier1"), str("perf.lsfg.npu.tier2"))
    val detail = when {
        status == 0 -> str("perf.lsfg.npu.checking")
        status == -3 -> str("perf.lsfg.npu.failed")
        status == -2 -> str("perf.lsfg.npu.dll")
        status < 0 -> str("perf.lsfg.npu.unavailable")
        active == 1 -> str("perf.lsfg.npu.motion")
        active >= 2 -> str("perf.lsfg.npu.generate")
        else -> str("perf.lsfg.npu.ready")
    }
    SegmentedRow(
        label = str("perf.lsfg.npu.label"),
        options = choices,
        selectedIndex = active.coerceAtMost(2),
        description = detail,
        enabledCount = if (status > 0) choices.size else 1,
    ) { index ->
        if (index != 0 && status <= 0) return@SegmentedRow
        val mode = if (index == 2) 2 + LsfgNpu.resolution(context) else index
        if (LsfgNpu.choose(context, mode)) selected = mode
    }
    if (active >= 2) {
        SegmentedRow(
            str("perf.lsfg.npu.resolution"),
            listOf("720p", "900p", "1080p"),
            active - 2,
            str("perf.lsfg.npu.latency"),
        ) { size -> if (LsfgNpu.choose(context, size + 2)) selected = size + 2 }
    }
}
