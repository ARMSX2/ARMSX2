package com.armsx2.update

import android.content.Context
import android.content.Intent
import android.os.Build
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.core.content.FileProvider
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.withResumed
import com.armsx2.BuildConfig
import com.armsx2.i18n.I18n
import com.armsx2.i18n.str
import com.armsx2.input.SonyPadKeysHere
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.common.GlassPanel
import com.armsx2.ui.common.SettingSwitchRow
import com.armsx2.ui.settings.controllerFocusable
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.net.HttpURLConnection
import java.net.URL

/**
 * In-app updater — GitHub sideload flavor ONLY. Renders a "Check for updates" panel in the About
 * screen: it hits the GitHub releases/latest API, compares the latest STABLE release tag against the
 * installed build, and offers to download + install the APK. The play flavor gets the no-op stub in
 * src/play, so this code (and REQUEST_INSTALL_PACKAGES / the FileProvider) never enters the AAB —
 * build-play-aab.sh also fails closed if the permission ever leaks in.
 *
 * Channel-aware: the build carries BuildConfig.CHANNEL ("stable" or "nightly"), baked in at build
 * time, and each package follows only its own channel. A nightly package (com.armsx2.nightly) is
 * never offered a stable; a stable package is never offered a nightly, because the nightly is a
 * different package and installing it would add a second app rather than update this one. The
 * installed nightly's build day is its versionCode, which the nightly pipeline sets to YYYYMMDD, so
 * it is compared directly against the nightly-YYYYMMDD tag — no epoch arithmetic.
 */

private const val LATEST_URL = "https://api.github.com/repos/ARMSX2/ARMSX2/releases/latest"
private const val RELEASES_URL = "https://api.github.com/repos/ARMSX2/ARMSX2/releases?per_page=20"

/** True for a nightly package: it always follows the nightly channel, toggle or not. */
private val IS_NIGHTLY: Boolean = BuildConfig.CHANNEL == "nightly"

private sealed interface UpdateState {
    data object Idle : UpdateState
    data object Checking : UpdateState
    data object UpToDate : UpdateState
    /** [apkId] is the asset's id on GitHub. An APK uploaded again under the same name keeps its URL
     *  and gets a new id. */
    data class Available(val version: String, val notes: String, val apkUrl: String, val apkId: Long) : UpdateState
    data class Downloading(val pct: Int) : UpdateState
    data class Error(val msg: String) : UpdateState
}

@Composable
fun UpdaterEntry() {
    val context = LocalContext.current
    val lifecycle = LocalLifecycleOwner.current.lifecycle
    val scope = rememberCoroutineScope()
    var state by remember { mutableStateOf<UpdateState>(UpdateState.Idle) }
    // str() is @Composable, so resolve the strings the background check / onClick handlers need
    // here and capture them (they run outside composition).
    val checkFailedPrefix = str("update.checkFailed")
    val downloadFailedPrefix = str("update.downloadFailed")

    // PS2 Mode: the updater as one of its lists, its answer in the console's dialog.
    com.armsx2.ui.ps2.LocalPs2Collector.current?.let { c ->
        val status = when (val s = state) {
            is UpdateState.Checking -> str("update.checking")
            is UpdateState.UpToDate -> if (IS_NIGHTLY) str("update.onNightly") else str("update.upToDate")
            is UpdateState.Error -> s.msg
            is UpdateState.Downloading -> "${str("update.downloading")} ${s.pct}%"
            else -> "${str("update.currentVersion")}: ${BuildConfig.VERSION_NAME}"
        }
        val (on, off) = com.armsx2.ui.ps2.ps2OnOff()
        val runCheck: () -> Unit = {
            if (state !is UpdateState.Checking && state !is UpdateState.Downloading) scope.launch {
                state = UpdateState.Checking
                state = checkForUpdate(checkFailedPrefix)
            }
        }
        val checkTitle = str("update.check")
        val onLaunchTitle = str("update.checkOnLaunch")
        val onLaunchDesc = str("update.checkOnLaunch.desc")
        com.armsx2.ui.ps2.Ps2Collected(
            c,
            com.armsx2.ui.ps2.Ps2Node.Folder("update", str("update.title"), sub = status.takeIf { it.length <= 32 }, live = true) {
                listOf(
                    com.armsx2.ui.ps2.Ps2Node.Action("update.check", checkTitle, sub = status) { runCheck() },
                    com.armsx2.ui.ps2.Ps2Node.Setting(
                        "update.checkOnLaunch", onLaunchTitle,
                        com.armsx2.ui.ps2.Ps2Editor.Toggle({ MainActivityRuntime.prefs.getBoolean("update.checkOnLaunch", false) }) {
                            MainActivityRuntime.prefs.edit().putBoolean("update.checkOnLaunch", it).apply()
                        },
                        { if (MainActivityRuntime.prefs.getBoolean("update.checkOnLaunch", false)) on else off },
                        description = onLaunchDesc,
                    ),
                )
            },
        )
        Ps2UpdatePrompt(state, { state = it }, downloadFailedPrefix, later = false, manual = true)
        return
    }

    GlassPanel(Modifier.fillMaxWidth().padding(horizontal = 8.dp, vertical = 6.dp)) {
        Column(Modifier.padding(4.dp)) {
            Text(str("update.title"), style = MaterialTheme.typography.titleMedium)
            Text(
                "${str("update.currentVersion")}: ${BuildConfig.VERSION_NAME}",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            Spacer(Modifier.height(8.dp))
            when (val s = state) {
                is UpdateState.Checking -> Row(verticalAlignment = Alignment.CenterVertically) {
                    CircularProgressIndicator(Modifier.size(16.dp), strokeWidth = 2.dp)
                    Spacer(Modifier.width(8.dp))
                    Text(str("update.checking"), style = MaterialTheme.typography.bodySmall)
                }
                is UpdateState.UpToDate -> Text(
                    if (IS_NIGHTLY) str("update.onNightly")
                    else str("update.upToDate"),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.primary,
                )
                is UpdateState.Error -> Text(
                    s.msg, style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.error,
                )
                is UpdateState.Downloading -> Column {
                    Text("${str("update.downloading")} ${s.pct}%", style = MaterialTheme.typography.bodySmall)
                    Spacer(Modifier.height(4.dp))
                    LinearProgressIndicator(
                        progress = { s.pct / 100f },
                        modifier = Modifier.fillMaxWidth(),
                    )
                }
                else -> {}
            }
            Spacer(Modifier.height(8.dp))
            // Extracted so the controller's confirm and the touch onClick share one action, and
            // the button joins the nav registry ("update.check") — the whole updater section was
            // touch-only before.
            val runCheck: () -> Unit = {
                scope.launch {
                    state = UpdateState.Checking
                    state = checkForUpdate(checkFailedPrefix)
                }
            }
            Button(
                enabled = state !is UpdateState.Checking && state !is UpdateState.Downloading,
                onClick = runCheck,
                modifier = Modifier.controllerFocusable("update.check", onConfirm = runCheck),
            ) { Text(str("update.check")) }

            // Opt-in: silently check GitHub for a newer release on every app launch (default off).
            var checkOnLaunch by remember {
                mutableStateOf(MainActivityRuntime.prefs.getBoolean("update.checkOnLaunch", false))
            }
            SettingSwitchRow(
                title = str("update.checkOnLaunch"),
                description = str("update.checkOnLaunch.desc"),
                checked = checkOnLaunch,
                onCheckedChange = {
                    checkOnLaunch = it
                    MainActivityRuntime.prefs.edit().putBoolean("update.checkOnLaunch", it).apply()
                },
            )

            // No channel switcher here. Each package follows only its own channel: a nightly
            // installs as a second app (com.armsx2.nightly) rather than replacing this one, so an
            // "include nightlies" opt-in would offer that same nightly on every check and never a
            // new stable. People who want nightlies install the nightly app.
        }
    }

    // ARMSX2's own overlay, not a dialog window: a controller works it (Later under the cursor),
    // and the notes scroll with Up and Down.
    (state as? UpdateState.Available)?.let { avail ->
        val install = {
            scope.launch {
                state = UpdateState.Downloading(0)
                try {
                    downloadAndInstall(context, lifecycle, avail) { pct -> state = UpdateState.Downloading(pct) }
                    state = UpdateState.Idle
                } catch (e: CancellationException) {
                    throw e
                } catch (e: Exception) {
                    state = UpdateState.Error("$downloadFailedPrefix: ${e.message}")
                }
            }
            Unit
        }
        UpdateOfferOverlay(avail, str("action.cancel"), onLater = { state = UpdateState.Idle }, onInstall = install, idPrefix = "update.offer.manual")
    }
}

/**
 * Boot-time auto-check (github flavor only). Mounted once at the app root; when the "check on
 * launch" toggle is on, it runs a single silent GitHub check on start and pops the update prompt
 * ONLY if a newer release exists — no "up to date" popup, no noise on every boot. Reuses the exact
 * check/download/install path as the manual button. Follows this package's own channel.
 */
/**
 * The check on launch, kept by the process rather than a window: TV mode (and DeX) reopen the app
 * in a new window, which closed the first one mid-check (in PS2 Mode the check waits for the boot),
 * and the new window never asked again. Whichever window is showing takes up the result.
 */
private object LaunchCheck {
    var started = false
    val state = mutableStateOf<UpdateState>(UpdateState.Idle)
    val scope = kotlinx.coroutines.MainScope()
}

@Composable
fun AutoUpdateGate() {
    val context = LocalContext.current
    val lifecycle = LocalLifecycleOwner.current.lifecycle
    val scope = rememberCoroutineScope()
    var state by LaunchCheck.state
    val checkFailedPrefix = str("update.checkFailed")
    val downloadFailedPrefix = str("update.downloadFailed")
    var progressHidden by remember { mutableStateOf(false) }

    LaunchedEffect(Unit) {
        // Once per start of the app, not per window (see LaunchCheck).
        if (LaunchCheck.started) return@LaunchedEffect
        LaunchCheck.started = true
        if (MainActivityRuntime.prefs.getBoolean("update.checkOnLaunch", false)) LaunchCheck.scope.launch {
            val result = checkForUpdate(checkFailedPrefix)
            android.util.Log.i("ARMSX2", "Update: check on launch found ${(result as? UpdateState.Available)?.version ?: result::class.simpleName}")
            if (result is UpdateState.Available) {
                // In PS2 Mode a dialog stops the scene, so the offer waits for the boot to have
                // played (or a minute, should the scene not be drawing). Looked at four times a
                // second: the scene sets it from its own thread.
                if (com.armsx2.ui.ps2.Ps2Mode.active.value) {
                    var waited = 0
                    while (!com.armsx2.ui.ps2.Ps2Mode.menuShown.value && waited < 240) {
                        kotlinx.coroutines.delay(250)
                        waited++
                    }
                    android.util.Log.i("ARMSX2", "Update: PS2 Mode boot ${if (com.armsx2.ui.ps2.Ps2Mode.menuShown.value) "done" else "not seen"} after ${waited / 4} s")
                }
                LaunchCheck.state.value = result  // stay silent on up-to-date / errors
            }
        }
    }

    // PS2 Mode asks in the console's dialog.
    if (com.armsx2.ui.ps2.ps2Showing()) {
        Ps2UpdatePrompt(state, { state = it }, I18n.get("update.downloadFailed"), later = true)
        return
    }
    // ARMSX2's own overlays, not dialog windows, so a controller works them.
    when (val s = state) {
        is UpdateState.Available -> {
            val install = {
                scope.launch {
                    state = UpdateState.Downloading(0)
                    // Caught here: an exception left to the coroutine closes the app.
                    state = try {
                        downloadAndInstall(context, lifecycle, s) { pct -> state = UpdateState.Downloading(pct) }
                        UpdateState.Idle
                    } catch (e: CancellationException) {
                        throw e
                    } catch (e: Exception) {
                        UpdateState.Error("$downloadFailedPrefix: ${e.message}")
                    }
                }
                Unit
            }
            UpdateOfferOverlay(s, str("update.later"), onLater = { state = UpdateState.Idle }, onInstall = install, idPrefix = "update.offer")
        }
        is UpdateState.Downloading -> if (!progressHidden) {
            // Closing it only hides it: the download goes on, and the installer opens when it is done.
            com.armsx2.ui.common.NotifyOverlay(
                title = str("update.downloading"),
                message = "${s.pct}%",
                onDismiss = { progressHidden = true },
                buttonLabel = str("action.close"),
                idPrefix = "update.progress",
            )
        }
        is UpdateState.Error -> com.armsx2.ui.common.NotifyOverlay(
            title = str("update.title"),
            message = s.msg,
            onDismiss = { state = UpdateState.Idle },
            idPrefix = "update.error",
        )
        else -> {}
    }
}

private suspend fun checkForUpdate(checkFailedPrefix: String): UpdateState = withContext(Dispatchers.IO) {
    try {
        // Each package follows only its own channel. A stable app is never offered a nightly: the
        // nightly is a different package, so installing it would add a second app rather than
        // update this one, and with no installed nightly to measure against it would be offered
        // again on every check — while a nightly sits above the stable in the list, so the user
        // would stop seeing stable updates too.
        if (!IS_NIGHTLY) {
            val obj = JSONObject(httpGet(LATEST_URL))
            val apk = apkAssetForThisDevice(obj) ?: return@withContext UpdateState.UpToDate
            val tag = obj.getString("tag_name")
            return@withContext if (isNewer(tag, BuildConfig.VERSION_NAME))
                UpdateState.Available(tag, obj.optString("body", ""), apk.getString("browser_download_url"), apk.optLong("id"))
            else UpdateState.UpToDate
        }

        // Nightly channel: GitHub returns releases newest-first, so offer the first genuinely-newer
        // one that has an APK. Nightlies are pre-releases tagged nightly-YYYYMMDD, and the installed
        // nightly's versionCode IS its build day (YYYYMMDD), so the two compare directly. A stable
        // release is never offered here: this is the nightly package, which a stable cannot update.
        val arr = JSONArray(httpGet(RELEASES_URL))
        val installedDay = BuildConfig.VERSION_CODE
        for (i in 0 until arr.length()) {
            val rel = arr.getJSONObject(i)
            if (rel.optBoolean("draft", false)) continue
            val apk = apkAssetForThisDevice(rel) ?: continue
            val tag = rel.getString("tag_name")
            val isNightlyRel = rel.optBoolean("prerelease", false) || tag.startsWith("nightly-", ignoreCase = true)
            val newer = isNightlyRel && nightlyTagDay(tag) > installedDay
            if (newer) return@withContext UpdateState.Available(tag, rel.optString("body", ""), apk.getString("browser_download_url"), apk.optLong("id"))
        }
        UpdateState.UpToDate
    } catch (e: Exception) {
        UpdateState.Error("$checkFailedPrefix: ${e.message}")
    }
}

// Release tier markers. A release carries four APKs and their names are the only thing
// distinguishing them, so these are a contract with build-release-targets.sh:
//   -sdk26   legacy — armv8-a + outline atomics. The build every device can run.
//   -sdk30   a11    — armv8.2-a+fp16+dotprod.
//   -sdk33   a13    — same codegen.
//   -sdk35   a15    — same codegen, newest NDK.
// Keyed off the minSdk suffix alone because those four strings are mutually exclusive.
// The previous scheme keyed off "-v82" and "-v82-sdk35", where one marker was a substring
// of the other and only a carefully ordered `when` kept Android 15 devices off the wrong
// build — a hazard that grows with every tier added. Nothing here can overlap.
private const val LEGACY_MARKER = "-sdk26"
private const val A11_MARKER = "-sdk30"
private const val A13_MARKER = "-sdk33"
private const val A15_MARKER = "-sdk35"

/**
 * Does this CPU implement the ARMv8.2 extensions the a11/a13/a15 builds are compiled against?
 *
 * Read off `/proc/cpuinfo`'s Features line, which exposes the kernel's HWCAP names:
 * `asimdhp` = FEAT_FP16, `asimddp` = FEAT_DotProd. Both are OPTIONAL at ARMv8.2 — a core can
 * be v8.2 and have neither — so the architecture level is not a usable proxy and the flags
 * have to be read directly.
 *
 * **Fails closed.** Anything unexpected — unreadable file, unparseable Features line, a
 * feature missing — returns false and the device gets the baseline build. That asymmetry is
 * deliberate: handing the v8.2 APK to a CPU without these instructions is a SIGILL on the
 * first hot path, and a user whose emulator no longer launches cannot reach the updater to
 * get back off it. A device that merely misses out on the faster build is unharmed.
 */
private fun supportsV82Build(): Boolean = runCatching {
    val features = File("/proc/cpuinfo").useLines { lines ->
        lines.firstOrNull { it.startsWith("Features", ignoreCase = true) }
    } ?: return@runCatching false
    // Match whole tokens: a substring test would accept "asimddp" as evidence of "asimd".
    val tokens = features.substringAfter(':', "").trim().split(Regex("\\s+")).toHashSet()
    "asimdhp" in tokens && "asimddp" in tokens
}.getOrDefault(false)

/**
 * The `.apk` asset this device should install, or null if the release has none.
 *
 * A release carries four APKs — one baseline and three ARMv8.2 tiers — so taking the first
 * asset GitHub happened to list would hand out an arbitrary one. Prefer the highest tier this
 * device satisfies on BOTH gates, and fall back down the list from there. If the only APKs
 * present are ones this device cannot run, offer nothing rather than an update that bricks
 * the install.
 *
 * An APK whose name carries no recognised marker counts as legacy. That is what makes older
 * releases — published before tiering, as a single `ARMSX2-<version>.apk` — still resolve.
 */
private fun apkAssetForThisDevice(release: JSONObject): JSONObject? {
    val assets = release.optJSONArray("assets") ?: return null
    var legacy: JSONObject? = null
    var a11: JSONObject? = null
    var a13: JSONObject? = null
    var a15: JSONObject? = null
    for (i in 0 until assets.length()) {
        val a = assets.getJSONObject(i)
        val name = a.getString("name")
        if (!name.endsWith(".apk", ignoreCase = true)) continue
        when {
            name.contains(A15_MARKER, ignoreCase = true) -> if (a15 == null) a15 = a
            name.contains(A13_MARKER, ignoreCase = true) -> if (a13 == null) a13 = a
            name.contains(A11_MARKER, ignoreCase = true) -> if (a11 == null) a11 = a
            // -sdk26 and "no marker at all" are the same tier; see the KDoc above.
            else -> if (legacy == null) legacy = a
        }
    }

    // Walk DOWN from the best tier this device qualifies for, so a release that omits a tier
    // degrades to the next one rather than offering nothing. Two independent gates: the CPU
    // must have the instructions the v8.2 builds are compiled against, and the OS must be at
    // least the build's minSdk — installing below it fails at the package manager with an
    // error no user can act on, which is a worse outcome than staying on the current build.
    val cpuOk = supportsV82Build()
    val sdk = Build.VERSION.SDK_INT
    return when {
        cpuOk && sdk >= 35 -> a15 ?: a13 ?: a11 ?: legacy
        cpuOk && sdk >= 33 -> a13 ?: a11 ?: legacy
        cpuOk && sdk >= 30 -> a11 ?: legacy
        else -> legacy
    }
}

/** "nightly-YYYYMMDD" -> YYYYMMDD as an int (0 if the tag isn't a dated nightly). */
private fun nightlyTagDay(tag: String): Int =
    Regex("nightly-(\\d{8})", RegexOption.IGNORE_CASE).find(tag)?.groupValues?.get(1)?.toIntOrNull() ?: 0

/** Semantic-version compare of the release tag vs the installed versionName. Non-numeric suffixes
 *  (e.g. the "2.6.4.3.r" tag) are dropped — only the leading dotted integers matter. With the same
 *  numbers, a test build ("3.0.3-test16") is older than the release it leads up to ("3.0.3"), as a
 *  pre-release is in semantic versioning, so a tester is offered that release when it comes out. */
internal fun isNewer(remoteTag: String, installed: String): Boolean {
    fun parts(v: String) = v.trim().removePrefix("v").split('.', '-')
        .map { it.takeWhile(Char::isDigit) }.mapNotNull { it.toIntOrNull() }
    val r = parts(remoteTag); val i = parts(installed)
    for (k in 0 until maxOf(r.size, i.size)) {
        val a = r.getOrElse(k) { 0 }; val b = i.getOrElse(k) { 0 }
        if (a != b) return a > b
    }
    return isTestBuild(installed) && !isTestBuild(remoteTag)
}

/** A test build's versionName: a "-" and a letter after the numbers, as in "3.0.3-test16" or
 *  "2.7.2-arcade-test1". */
private fun isTestBuild(versionName: String): Boolean = Regex("-[A-Za-z]").containsMatchIn(versionName)

private fun httpGet(url: String): String {
    val conn = URL(url).openConnection() as HttpURLConnection
    return try {
        conn.connectTimeout = 10_000
        conn.readTimeout = 15_000
        conn.setRequestProperty("Accept", "application/vnd.github+json")
        conn.setRequestProperty("User-Agent", "ARMSX2-Updater")
        conn.inputStream.bufferedReader().use { it.readText() }
    } finally {
        conn.disconnect()
    }
}

/** The release asset (its id and URL) the APK in the updates folder was downloaded from. Written only
 *  once that APK is whole and removed before a download starts, so a download that stopped part way
 *  is never taken for a finished one. */
private const val KEY_DOWNLOADED_ASSET = "update.downloadedAsset"

/**
 * Downloads the update and hands it to the system package installer, where the player confirms the
 * install. [lifecycle] is the caller's: the installer opens only while the app is on screen.
 *
 * Callers show [UpdateState.Downloading] before calling this. Its first progress comes once the
 * connection is made, and an Install pressed again before then would start a second download into
 * the same file.
 */
private suspend fun downloadAndInstall(
    context: Context,
    lifecycle: Lifecycle,
    info: UpdateState.Available,
    onProgress: (Int) -> Unit,
) {
    val apk = withContext(Dispatchers.IO) {
        val dir = File(context.externalCacheDir, "updates").apply { mkdirs() }
        val out = File(dir, "armsx2-update.apk")
        val asset = "${info.apkId} ${info.apkUrl}"
        // Already downloaded, for an install that was closed or never opened: install that one.
        if (out.isFile && MainActivityRuntime.prefs.getString(KEY_DOWNLOADED_ASSET, null) == asset)
            return@withContext out
        MainActivityRuntime.prefs.edit().remove(KEY_DOWNLOADED_ASSET).commit()
        dir.listFiles()?.forEach { it.delete() }  // keep only the current download
        val conn = URL(info.apkUrl).openConnection() as HttpURLConnection
        try {
            conn.connectTimeout = 10_000
            conn.readTimeout = 30_000
            conn.setRequestProperty("User-Agent", "ARMSX2-Updater")
            val total = conn.contentLengthLong
            var read = 0L
            var lastPct = -1
            conn.inputStream.use { input ->
                out.outputStream().use { sink ->
                    val buf = ByteArray(64 * 1024)
                    while (true) {
                        val n = input.read(buf)
                        if (n < 0) break
                        sink.write(buf, 0, n)
                        read += n
                        if (total > 0) {
                            val pct = ((read * 100) / total).toInt()
                            if (pct != lastPct) {
                                lastPct = pct
                                withContext(Dispatchers.Main) { onProgress(pct) }
                            }
                        }
                    }
                }
            }
            if (total > 0 && read != total) throw java.io.IOException("$read of $total bytes")
        } finally {
            conn.disconnect()
        }
        MainActivityRuntime.prefs.edit().putString(KEY_DOWNLOADED_ASSET, asset).commit()
        out
    }
    // Android drops an activity start from an app in the background without a word, so a download
    // that finishes while the player is in another app has to wait for them to come back.
    lifecycle.withResumed {
        val uri = FileProvider.getUriForFile(context, "${context.packageName}.updateprovider", apk)
        val intent = Intent(Intent.ACTION_VIEW).apply {
            setDataAndType(uri, "application/vnd.android.package-archive")
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_ACTIVITY_NEW_TASK)
        }
        context.startActivity(intent)
    }
}

/**
 * An update that was found, in PS2 Mode's dialog (its notes over Install and Cancel or Later), then
 * the console's bar while it downloads; the installer itself is the system's.
 */
@Composable
private fun Ps2UpdatePrompt(state: UpdateState, setState: (UpdateState) -> Unit, downloadFailedPrefix: String, later: Boolean, manual: Boolean = false) {
    val context = LocalContext.current
    val lifecycle = LocalLifecycleOwner.current.lifecycle
    val scope = rememberCoroutineScope()
    val controller = com.armsx2.ui.ps2.Ps2Ui.controller
    // Asked for by hand, the check shows it is working, and says what it found, in the console's
    // bar and dialog: the list's own line alone was too quiet to notice.
    LaunchedEffect(manual && state is UpdateState.Checking) {
        if (!manual || state !is UpdateState.Checking) return@LaunchedEffect
        val p = controller.startProgress(I18n.get("update.checking"))
        try {
            kotlinx.coroutines.awaitCancellation()
        } finally {
            controller.finish(p)
        }
    }
    LaunchedEffect(state) {
        when (state) {
            // The check on launch says nothing when there is nothing new. Its only error is a download
            // the player started, which is told like any other.
            is UpdateState.UpToDate -> if (manual) controller.tell(I18n.get(if (IS_NIGHTLY) "update.onNightly" else "update.upToDate"), error = false)
            is UpdateState.Error -> controller.tell(state.msg)
            else -> {}
        }
    }
    LaunchedEffect(state is UpdateState.Available) {
        val avail = state as? UpdateState.Available ?: return@LaunchedEffect
        // As ARMSX3's XMB offers it: a page of its own, Download and Install and Later at the top,
        // then the release notes with their pictures, as PS2 Mode's News shows a release. Down
        // past the buttons scrolls the notes.
        val install: () -> Unit = {
            scope.launch {
                setState(UpdateState.Downloading(0))
                try {
                    downloadAndInstall(context, lifecycle, avail) { pct -> setState(UpdateState.Downloading(pct)) }
                    setState(UpdateState.Idle)
                } catch (e: CancellationException) {
                    throw e
                } catch (e: Exception) {
                    setState(UpdateState.Error("$downloadFailedPrefix: ${e.message}"))
                }
            }
        }
        var installing = false
        val blocks = com.armsx2.News.blocksFrom(avail.notes)
        val page = com.armsx2.ui.ps2.Ps2Node.Folder(
            "update.offer", "${I18n.get("update.available")}  ${avail.version}",
            sub = "${I18n.get("update.currentVersion")}: ${BuildConfig.VERSION_NAME}",
            layout = com.armsx2.ui.ps2.Ps2Layout.TEXT,
            // Leaving the page is Later; Install leaves it too, with the download under way.
            onClose = { if (!installing) setState(UpdateState.Idle) },
        ) {
            buildList {
                add(com.armsx2.ui.ps2.Ps2Node.Action("update.offer.install", I18n.get("update.install")) {
                    installing = true
                    controller.back()
                    install()
                })
                add(com.armsx2.ui.ps2.Ps2Node.Action("update.offer.later", I18n.get(if (later) "update.later" else "action.cancel")) {
                    controller.back()
                })
                if (blocks.isEmpty()) {
                    addAll(com.armsx2.ui.ps2.ps2Paragraphs("update.offer.notes", readableNotes(avail.notes).ifBlank { I18n.get("update.notesUnavailable") }))
                }
                blocks.forEachIndexed { i, block ->
                    when (block) {
                        is com.armsx2.News.Block.Text -> addAll(com.armsx2.ui.ps2.ps2Paragraphs("update.offer.text$i", readableNotes(block.text)))
                        is com.armsx2.News.Block.Image -> add(
                            com.armsx2.ui.ps2.Ps2Node.Line(
                                "update.offer.image$i", "", com.armsx2.ui.ps2.Ps2LineStyle.IMAGE,
                                com.armsx2.ui.ps2.Ps2Art.Image("news:${block.url}") { com.armsx2.ui.ps2.netPicture(context, block.url) },
                            ),
                        )
                    }
                }
            }
        }
        // Once: PS2 Mode's lists outlive a window, so a window opened over it (TV mode) finds it there.
        if (controller.levels.none { it.node.key == "update.offer" }) controller.open(page)
        android.util.Log.i("ARMSX2", "Update: offer page open in PS2 Mode (${controller.levels.size} deep)")
    }
    LaunchedEffect(state is UpdateState.Downloading) {
        if (state !is UpdateState.Downloading) return@LaunchedEffect
        val p = controller.startProgress(I18n.get("update.downloading"))
        try {
            kotlinx.coroutines.awaitCancellation()
        } finally {
            controller.finish(p)
        }
    }
    (state as? UpdateState.Downloading)?.let { d -> controller.progress?.fraction = d.pct / 100f }
}

/**
 * Release notes as text to read: the GitHub release body is Markdown with HTML in it (screenshots
 * as <img> tags), which the dialogs showed as it was, link addresses and all.
 */
internal fun readableNotes(raw: String): String = raw
    .replace(Regex("(?s)<!--.*?-->"), "")
    .replace(Regex("(?s)<[^>]*>"), "")
    .replace(Regex("!\\[[^\\]]*]\\([^)]*\\)"), "")
    .replace(Regex("\\[([^\\]]*)]\\([^)]*\\)"), "$1")
    .replace(Regex("(?m)^\\s*https?://\\S+\\s*$"), "")
    .replace(Regex("(?m)^#{1,6}\\s*"), "")
    .replace("**", "").replace("__", "")
    .replace(Regex("(?m)^\\s*[-*]\\s+"), "• ")
    .replace(Regex("[ \\t]+\\n"), "\n")
    .replace(Regex("\\n{3,}"), "\n\n")
    .trim()

/**
 * An update on offer, in ARMSX2's own overlay (a controller works it): the release notes as News
 * shows them, pictures and all, scrolling with Up and Down, over Later (under the cursor) and
 * Install. ARMSX3's XMB offers it the same way.
 */
@Composable
private fun UpdateOfferOverlay(
    avail: UpdateState.Available,
    laterLabel: String,
    onLater: () -> Unit,
    onInstall: () -> Unit,
    idPrefix: String,
) {
    val layer = "update-offer:$idPrefix"
    val bodyScroll = rememberScrollState()
    val blocks = remember(avail.notes) { com.armsx2.News.blocksFrom(avail.notes) }
    val none = str("update.notesUnavailable")
    com.armsx2.ui.common.PadModal(
        key = layer,
        onDismiss = onLater,
        initialFocusId = "$layer.later",
        scrollState = bodyScroll,
    ) {
        androidx.compose.material3.Surface(
            modifier = Modifier.padding(24.dp).widthIn(max = 560.dp),
            shape = androidx.compose.foundation.shape.RoundedCornerShape(20.dp),
            color = MaterialTheme.colorScheme.surface,
            border = androidx.compose.foundation.BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.5f)),
            tonalElevation = 6.dp,
        ) {
            Column(Modifier.padding(20.dp)) {
                Text(
                    "${str("update.available")}  ${avail.version}",
                    style = MaterialTheme.typography.titleMedium,
                    fontWeight = androidx.compose.ui.text.font.FontWeight.SemiBold,
                )
                Text(
                    "${str("update.currentVersion")}: ${BuildConfig.VERSION_NAME}",
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
                Spacer(Modifier.height(10.dp))
                Column(
                    Modifier.heightIn(max = 380.dp).verticalScroll(bodyScroll),
                    verticalArrangement = androidx.compose.foundation.layout.Arrangement.spacedBy(10.dp),
                ) {
                    if (blocks.isEmpty()) {
                        Text(readableNotes(avail.notes).ifBlank { none }, style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                    blocks.forEach { block ->
                        when (block) {
                            is com.armsx2.News.Block.Text -> Text(readableNotes(block.text), style = MaterialTheme.typography.bodyMedium,
                                color = MaterialTheme.colorScheme.onSurfaceVariant)
                            is com.armsx2.News.Block.Image -> com.armsx2.ui.news.NotePicture(block)
                        }
                    }
                }
                Spacer(Modifier.height(18.dp))
                androidx.compose.foundation.layout.Row(
                    Modifier.fillMaxWidth(),
                    horizontalArrangement = androidx.compose.foundation.layout.Arrangement.spacedBy(10.dp, Alignment.End),
                ) {
                    com.armsx2.ui.common.ConfirmButton(
                        label = laterLabel,
                        id = "$layer.later",
                        onClick = onLater,
                        container = MaterialTheme.colorScheme.surfaceVariant,
                        content = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                    com.armsx2.ui.common.ConfirmButton(
                        label = str("update.install"),
                        id = "$layer.install",
                        onClick = onInstall,
                        container = MaterialTheme.colorScheme.primaryContainer,
                        content = MaterialTheme.colorScheme.onPrimaryContainer,
                    )
                }
            }
        }
    }
}
