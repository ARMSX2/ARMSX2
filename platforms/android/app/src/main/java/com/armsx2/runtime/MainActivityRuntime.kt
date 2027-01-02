package com.armsx2.runtime

import android.app.ActivityManager
import android.content.Context
import android.content.Intent
import android.content.SharedPreferences
import android.content.res.Configuration
import android.content.pm.ActivityInfo
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.ParcelFileDescriptor
import android.os.Process
import android.os.SystemClock
import android.provider.DocumentsContract
import android.view.InputDevice
import android.view.KeyCharacterMap
import android.view.KeyEvent
import android.view.MotionEvent
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.addCallback
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.ActivityResult
import androidx.activity.result.contract.ActivityResultContracts.RequestPermission
import androidx.activity.result.contract.ActivityResultContracts.StartActivityForResult
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.focusable
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.material3.Text
import androidx.compose.runtime.mutableStateOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.core.view.ViewCompat
import androidx.lifecycle.lifecycleScope
import com.armsx2.BuildConfig
import com.armsx2.bugreport.BootFailure
import com.armsx2.bugreport.BugReport
import com.armsx2.data.library.FileProblem
import com.armsx2.data.library.LaunchFiles
import com.armsx2.data.library.LibraryRefresh
import com.armsx2.i18n.I18n
import com.armsx2.EmuState
import com.armsx2.FilenameParser
import com.armsx2.GameInfo
import com.armsx2.LegacyGpuCache
import com.armsx2.MemoryCardBackup
import com.armsx2.PlayTime
import com.armsx2.i18n.str
import com.armsx2.input.ControllerMappings
import com.armsx2.input.ControllerPreviewState
import com.armsx2.input.HotkeyDevices
import com.armsx2.input.SpeedHotkeys
import com.armsx2.input.SoftKeyboard
import com.armsx2.runtime.MainActivityRuntime.Companion.internalBiosDir
import com.armsx2.runtime.MainActivityRuntime.Companion.romsDirs
import com.armsx2.ui.Colors
import com.armsx2.ui.InGameOverlay
import com.armsx2.ui.WindowImpl
import com.armsx2.ui.common.detachedFromParent
import compose.icons.LineAwesomeIcons
import compose.icons.lineawesomeicons.Android
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import kotlinx.coroutines.launch
import kr.co.iefriends.pcsx2.MainActivity
import kr.co.iefriends.pcsx2.NativeApp
import org.libsdl.app.HIDDeviceManager
import org.libsdl.app.SDLControllerManager
import java.io.File
import java.io.IOException
import java.util.concurrent.Executors
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.min
import kotlin.math.pow
import androidx.core.net.toUri
import androidx.core.content.edit

private const val LIGHT_NAVIGATION_BAR_SCRIM = 0x04000000
private const val DARK_NAVIGATION_BAR_SCRIM = 0x0A000000

private const val STICK_DEAD = 0.15f
// Trigger (L2/R2) dead-low: much smaller than the stick deadzone — triggers want fine
// control and full range. Just enough to swallow resting-axis noise on cheaper / non-Xbox
// pads; the value is re-normalized past it (see sendTrigger) so pressure ramps smoothly
// from 0 instead of flickering on/off at a hard threshold — the jitter those pads showed.
private const val TRIGGER_DEAD = 0.06f
// Travel past which a trigger counts as the L2/R2 BUTTON being held rather than a pressure
// value — what the bind capture records, what fires a trigger-bound hotkey, and what makes a
// held trigger a combo modifier. Well above TRIGGER_DEAD: pressure ramps from a brush, but
// "pressed" should mean a deliberate press.
private const val TRIGGER_DIGITAL_THRESHOLD = 0.5f
// Travel a HELD trigger has to fall below before it counts as released. Lower than the press
// threshold so a trigger resting near it cannot chatter across and fire a hotkey twice.
private const val TRIGGER_RELEASE_THRESHOLD = 0.35f
// Threshold past which a stick remapped to D-pad / face buttons registers as a
// digital press. Higher than STICK_DEAD so a resting/wobbling stick doesn't fire.
private const val STICK_DIGITAL_THRESHOLD = 0.5f
// Off-axis bleed gate for the RADIAL analog path (accumStickRadial): the minor axis is
// dropped when it's below this fraction of the major axis, so a near-cardinal push on a
// stick that isn't perfectly centered on the other axis doesn't leak a phantom second
// direction ("up also presses right"). 0.15 ≈ snaps only ~<9° diagonals to the cardinal;
// genuine diagonals (minor axis well above this) pass through untouched.
private const val STICK_CROSS_GATE = 0.15f
private const val UI_NAV_RELEASE_DEAD = 0.06f
private const val UI_HAT_DEAD = 0.50f
private const val UI_NAV_DOMINANCE = 1.35f
private const val UI_OVERLAY_RELEASE_MS = 80L
private const val UI_KEY_AXIS_SUPPRESS_MS = 220L
// Hold-to-repeat cadence for controller menu navigation: first auto-repeat
// after the initial hold, then steady repeats while the stick/dpad is held.
private const val NAV_REPEAT_INITIAL_MS = 340L
private const val NAV_REPEAT_INTERVAL_MS = 110L

// During a hotkey capture, a 2nd keycode arriving within this window of the
// first DOWN is treated as part of the SAME physical press (some controllers
// emit two codes per button) rather than a deliberate modifier+key combo.
// A real combo is a held first button + a later second press, well past this.
private const val COMBO_MIN_GAP_MS = 40L

open class MainActivityRuntime : ComponentActivity() {
    open val returnToDesktop: (() -> Unit)? = null

    /** A desktop host can defer an ordinary library boot to offer its resume slot. */
    protected open fun askToResume(path: String, proceed: (Boolean?) -> Unit): Boolean = false

    private var lastUiNavCode = 0
    private var lastUiNavAt = 0L
    private var lastUiNavWasAxis = false
    private var overlayAxisX = 0
    private var overlayAxisY = 0
    private var overlayHorizontalReleaseAt = 0L
    private var libraryAxisX = 0
    private var libraryAxisY = 0

    companion object {
        var instance: MainActivityRuntime? = null
        lateinit var prefs: SharedPreferences

        // Tap-to-hold state (#612). In the companion rather than beside handleTurbo because the
        // boot path that has to clear it -- a latch must not outlive the game it was set in --
        // runs here, while the dispatch that sets it is an instance method. Instance methods see
        // companion members, so both reach it.
        private val latchDown = HashSet<Long>()  // physical buttons currently held, device|physical
        private val latchHeld = HashMap<Long, String>()  // PS2 targets currently latched ON, port|target

        /** A latch must not outlive the game it was set in. Called on each fresh start. */
        fun clearLatches() {
            latchDown.clear()
            latchHeld.clear()
        }

        /**
         * Release whatever is latched right now, through the normal dispatch so the analog and
         * pressure bookkeeping unwinds with it.
         *
         * Turning tap-to-hold off for a button that is currently HELD would otherwise strand it
         * pressed: the second tap that would have released it no longer toggles anything, so the
         * game sees the button down forever. Called whenever the setting changes.
         */
        fun releaseLatches() {
            val held = latchHeld.toMap()
            clearLatches()
            val act = instance ?: return
            held.forEach { (key, owner) ->
                act.cancelTurbo(owner)
                act.sendKeyAction(
                    KeyEventType.KeyUp,
                    (key and 0xffffffffL).toInt(),   // target, as packed by turboMapKey
                    (key ushr 32).toInt(),           // port
                    owner = owner,
                )
            }
        }
        val setupComplete = mutableStateOf(false)
        // Set at launch when a restored-but-unusable setup is detected (Auto Backup
        // brought back prefs incl. setupComplete, but the ROMs folder permission
        // didn't survive the reinstall). Drives a one-time explanatory toast; the
        // wizard is re-shown so the user can re-grant folder access.
        val setupRecoveryNeeded = mutableStateOf(false)
        val setupEditorVisible = mutableStateOf(false)
        val nativeReady = mutableStateOf(false)
        // Tree URI of the user-picked PCSX2 system folder (where bios/,
        // memcards/, etc. should live). Persisted as `systemDir` pref.
        // When unset, emucore falls back to getExternalFilesDir(null)
        // (Android/data/<package>/files).
        val systemDir = mutableStateOf<String?>(null)
        val bios = mutableStateOf<String?>(null)
        // Tree URI of the folder the user picked their BIOS from. Persisted
        // separately from `bios` (the path of the copied private file) so
        // re-entering setup can re-scan the original folder without
        // forcing the user to re-pick.
        val biosDir = mutableStateOf<String?>(null)

        /** Persisted list of ROM-folder tree URIs. Replaces the legacy
         *  single-folder `romsDir` pref (kept readable as a one-element
         *  list at load time). The setup wizard's ROMs page lets the user
         *  add/remove entries; the library scans every entry and merges
         *  results de-duplicated by URI. Empty list = no library. */
        val romsDirs = mutableStateOf<List<String>>(emptyList())

        /** Update [romsDirs] state and persist as JSON. Drops the legacy
         *  single-string pref so we don't keep two views in sync forever. */
        fun setRomsDirs(dirs: List<String>) {
            romsDirs.value = dirs
            val arr = org.json.JSONArray()
            for (d in dirs) arr.put(d)
            // A folder taken out of the library takes its subfolder choice with it.
            val withoutSubfolders = romsDirsWithoutSubfolders.value.filterTo(LinkedHashSet()) { it in dirs }
            romsDirsWithoutSubfolders.value = withoutSubfolders
            prefs.edit {
                putString("romsDirs", arr.toString())
                    .putStringSet(KEY_ROMS_DIRS_WITHOUT_SUBFOLDERS, withoutSubfolders)
                    .remove("roms")
            }
        }

        /** The game folders in [romsDirs] whose subfolders the library leaves out: only the files
         *  directly in them are scanned. Every other folder is scanned with all its subfolders. */
        val romsDirsWithoutSubfolders = mutableStateOf<Set<String>>(emptySet())
        private const val KEY_ROMS_DIRS_WITHOUT_SUBFOLDERS = "romsDirsWithoutSubfolders"

        fun setRomsDirSubfolders(dir: String, include: Boolean) {
            val updated = LinkedHashSet(romsDirsWithoutSubfolders.value).apply { if (include) remove(dir) else add(dir) }
            romsDirsWithoutSubfolders.value = updated
            prefs.edit { putStringSet(KEY_ROMS_DIRS_WITHOUT_SUBFOLDERS, updated) }
        }

        // Default backend is "vulkan", the same as Settings' default; the
        // saved settings replace it at launch. "auto" lets emucore's
        // GSUtil::GetPreferredRenderer pick per device. The setup wizard does
        // not ask; the Renderer tab is where users override.
        // `upscale` (1.0..5.0) still persists; it's exposed in the in-game
        // overlay's Renderer tab.
        val renderer = mutableStateOf("vulkan")
        val upscale = androidx.compose.runtime.mutableFloatStateOf(1.0f)

        /** Active custom Vulkan driver id (matches `CustomDriver.InstalledDriver.id`).
         *  Null = system Vulkan loader. Set from the setup wizard's driver
         *  chip. Applied to native via CustomDriver.applyToNative inside
         *  applyRendererPrefs BEFORE runVMThread enters MTGS::Open, which
         *  is when Vulkan::LoadVulkanLibrary reads the pinned path. */
        val customDriverId = mutableStateOf<String?>(null)

        private val eDispatcher = Executors.newSingleThreadExecutor().asCoroutineDispatcher()
        private val eScope = CoroutineScope(eDispatcher)

        /**
         * Scope for boot-time synthetic input that must run WHILE the VM is booting.
         *
         * It cannot be [eScope]: [eDispatcher] is a single thread, and start()'s `invoke { }` block
         * occupies it with the BLOCKING `NativeApp.runVMThread()` for the entire game session.
         * Coroutine dispatch is cooperative, so a job launched on [eScope] during boot is starved
         * until the game EXITS and the thread frees — which is exactly why the Auto-Progressive-Scan
         * Triangle+Cross hold never fired for anyone (it "released" 15 s after a long-dead VM). Run it
         * on an independent pool instead — the same shape EmuCoreX uses (`Dispatchers.Default`). Every
         * JNI it touches (setPadButton/hasActiveVM/getGameCRC) is already thread-safe.
         */
        private val auxScope = CoroutineScope(kotlinx.coroutines.SupervisorJob() + Dispatchers.Default)

        /**
         * Resolve the user-chosen system folder (a SAF tree URI persisted
         * as `systemDir`) to a POSIX path emucore can use as
         * `EmuFolders::DataRoot`. Memcards / savestates / configs land
         * under it.
         *
         * Tree URIs from OpenDocumentTree look like
         *   content://com.android.externalstorage.documents/tree/primary%3APCSX2
         * The "primary:" prefix means the volume is the primary external
         * storage (`/storage/emulated/0`); other prefixes are SD-card or
         * removable volume IDs which mount under `/storage/<volumeId>`.
         *
         * Returns null when systemDir is unset, malformed, or this
         * Android build can't translate the tree URI (rare). Caller
         * falls back to the app's externalFilesDir in that case.
         *
         * Caveat: emucore's POSIX FileSystem APIs require the resolved path to
         * be writable without broad shared-storage privileges. On modern
         * Android, that generally means app-private storage.
         */
        fun systemDirPosix(): String? {
            val v = systemDir.value ?: return null
            // Volume-choice model stores an absolute app-specific path directly
            // (e.g. the SD card's Android/data/<pkg>/files). Legacy installs may
            // still hold a SAF tree-URI string; resolve those the old way.
            return if (v.startsWith("content://")) resolveTreeUriToPosix(v) else v
        }

        /** `<DataRoot>/inputprofiles/` — the portable folder both touch-layout and
         *  controller-mapping profiles mirror themselves into, so they survive a
         *  data-folder move and can be shared or hand-dropped. Null when no system
         *  dir is configured yet; created on demand.
         *
         *  Lives here rather than in either profile store because BOTH need it and
         *  the fallback below is the subtle part: systemDirPosix() is null for the
         *  DEFAULT (private app folder), so it falls back to getExternalFilesDir,
         *  which is exactly where the native core puts EmuFolders::InputProfiles.
         *  Two copies of that reasoning would be one copy too many. */
        fun inputProfilesDir(): File? {
            val root = dataRootOrNull() ?: return null
            val dir = dataFolder(root, "inputprofiles")
            if (!dir.exists()) runCatching { dir.mkdirs() }
            return if (dir.isDirectory) dir else null
        }

        /** The host: filesystem root, matching EmuFolders::DataRoot/hostfs on the native side.
         *  Same fallback as [inputProfilesDir] and for the same reason. Created on demand so it
         *  is already there when someone goes looking for it. */
        fun hostfsDir(): File? {
            // Asked of the core, NOT rebuilt here. EmuFolders::DataRoot and systemDirPosix()
            // are different paths whenever the data folder sits on an SD card, and deriving
            // this locally put the ISO extraction and the ELF copy in separate folders.
            val fromCore = runCatching { kr.co.iefriends.pcsx2.NativeApp.getHostfsDir() }.getOrNull()
            if (!fromCore.isNullOrBlank()) {
                val dir = File(fromCore)
                if (!dir.exists()) runCatching { dir.mkdirs() }
                if (dir.isDirectory) return dir
            }
            // Native not up yet (library scan can run before the core initialises).
            val root = dataRootOrNull() ?: return null
            val dir = File(root, "hostfs")
            if (!dir.exists()) runCatching { dir.mkdirs() }
            return if (dir.isDirectory) dir else null
        }

        /** App-specific data dir on a removable/secondary volume (SD card),
         *  e.g. /storage/<volId>/Android/data/<pkg>/files. Always raw-writable
         *  by the native core with NO permission under scoped storage, which is
         *  why it works on the Play build where arbitrary folders cannot.
         *  getExternalFilesDirs()[0] is primary/internal; [1..] are removable
         *  volumes (entries may be null while a card is unmounting). Returns the
         *  first usable secondary path, or null when no SD card is present. */
        fun sdCardDataDir(context: Context): String? {
            val dirs = context.getExternalFilesDirs(null)
            for (i in 1 until dirs.size) {
                val d = dirs[i] ?: continue
                return d.absolutePath
            }
            return null
        }

        /** Directory holding the configured BIOS file, used by
         *  NativeApp.initializeOnce to point EmuFolders::Bios at the real
         *  BIOS location. Null when no BIOS is configured yet —
         *  initializeOnce then falls back to [internalBiosDir]. */
        fun biosFolderPosix(): String? =
            bios.value?.takeIf { it.isNotEmpty() }?.let { File(it).parent }

        /** App-private BIOS folder, ALWAYS readable by the native core regardless
         *  of the chosen data root. The BIOS must live here (NOT under a custom /
         *  SD systemDir): on Android 11+ the native FileSystem APIs can't reliably
         *  open a BIOS that sits on a removable volume or a SAF-picked folder, so a
         *  game booted with the data root on SD failed VM init (BIOS load) and
         *  bounced back to the library. This mirrors the design documented in
         *  native-lib initialize() ("p_szbiosfolder is always externalFilesDir/bios").
         *  Memcards / saves / configs still follow the chosen data root. */
        fun internalBiosDir(context: Context): File =
            folderOnLinux?.invoke("bios") ?: File(context.getExternalFilesDir(null) ?: context.dataDir, "bios")

        /** On Linux the settings file can put each of the core's folders anywhere: gives the one meant by its usual
         *  name ("memcards"). Null on Android. */
        var folderOnLinux: ((String) -> File)? = null

        /** The core's folder [name] in the data folder [root]. */
        fun dataFolder(root: String, name: String): File = folderOnLinux?.invoke(name) ?: File(root, name)

        /** URI-string-independent POSIX resolver. Pulled out of
         *  systemDirPosix so the setup wizard can probe a freshly-picked
         *  URI for writability before persisting it. Returns null if the
         *  URI is malformed or its volume ID isn't translatable. */
        fun resolveTreeUriToPosix(uriString: String?): String? {
            val raw = uriString ?: return null
            // A plain path, or a link to one, is what the core opens already.
            if (raw.startsWith("/")) return raw
            if (raw.startsWith("file:")) return raw.toUri().path
            val uri = try {
                raw.toUri() } catch (_: Exception) { return null }
            val docId = try {
                android.provider.DocumentsContract.getTreeDocumentId(uri)
            } catch (_: Exception) { null } ?: return null
            val parts = docId.split(":", limit = 2)
            if (parts.size != 2) return null
            val (volumeId, relPath) = parts
            return when (volumeId) {
                "primary" -> "/storage/emulated/0/$relPath"
                else -> "/storage/$volumeId/$relPath"
            }
        }

        /**
         * Probe the resolved POSIX path for emucore-compatible write
         * access. Creates a `.armsx2-write-probe` file, deletes it,
         * returns true on success.
         *
         * Catches the scoped-storage trap: Android lets the SAF tree-URI
         * permission survive the picker, so reads work, but raw `fopen`/`mkdir`
         * from emucore can still fail with EACCES during memcard / savestate /
         * config generation. We probe up-front so the wizard can refuse to
         * advance and keep writable emulator data in app-private storage.
         */
        fun validateSystemDirWritable(posixPath: String): Boolean {
            return try {
                val dir = File(posixPath)
                if (!dir.exists() && !dir.mkdirs()) return false
                if (!dir.isDirectory) return false
                // A fresh name per check. This used to create one fixed name with
                // createNewFile, which returns false when the file already exists: two checks
                // running at once (several threads resolve the data root at startup) made the
                // loser report the folder unwritable, and a probe left behind by a process
                // killed between create and delete failed every check after it. Either way the
                // app quietly ran from app-private storage and the player's saves "vanished".
                File(dir, ".armsx2-write-probe").delete()
                File.createTempFile(".armsx2-write-probe-", ".tmp", dir).delete()
                true
            } catch (_: Exception) {
                false
            }
        }

        val surface = mutableStateOf<EmulationSurface?>(null)

        @JvmField
        val eState = mutableStateOf(EmuState.STOPPED)

        // Active quick save/load slot (0-9), cycled by the "Cycle Save Slot"
        // hotkey. Quick Save/Load State hotkeys read this so users aren't pinned
        // to slot 0.
        val currentSaveSlot = androidx.compose.runtime.mutableIntStateOf(0)
        val quickStateRevision = androidx.compose.runtime.mutableIntStateOf(0)
        val rotateQuickStates by lazy {
            androidx.compose.runtime.mutableStateOf(prefs.getBoolean("rotateQuickStates", false))
        }

        // Numbered slots use native indices 0–9; index 10 is the separate history choice.
        fun quickSlotChoice(): Int = if (rotateQuickStates.value) 10 else currentSaveSlot.intValue

        fun selectQuickSlot(choice: Int) {
            require(choice in 0..10)
            if (choice < 10) currentSaveSlot.intValue = choice
            rotateQuickStates.value = choice == 10
            prefs.edit().putBoolean("rotateQuickStates", choice == 10).apply()
        }

        fun cycleQuickSlot(step: Int) {
            selectQuickSlot(((quickSlotChoice() + step) % 11 + 11) % 11)
        }

        // Each successful write has its own directory. The basename stays compatible
        // with the native game-identity check without using any numbered manual slot.
        private fun quickHistoryRoot(): java.io.File? {
            val slot = NativeApp.getGamePathSlot(0)?.let { java.io.File(it) } ?: return null
            return java.io.File(slot.parentFile, "quick-history/" + slot.name)
        }

        fun latestQuickState(): java.io.File? = quickHistoryFiles().firstOrNull()

        fun quickHistoryFiles(): List<java.io.File> {
            val root = quickHistoryRoot() ?: return emptyList()
            return root.listFiles().orEmpty()
                .filter { it.isDirectory && it.name.toLongOrNull() != null }
                .sortedByDescending { it.name.toLong() }
                .map { java.io.File(it, root.name) }
                .filter { it.isFile }
        }

        private fun writeQuickHistory(): Boolean {
            val root = quickHistoryRoot() ?: return false
            if (!root.isDirectory && !root.mkdirs()) return false
            val sequence = maxOf(System.currentTimeMillis(),
                (root.listFiles().orEmpty().mapNotNull { it.name.toLongOrNull() }.maxOrNull() ?: 0L) + 1)
            val pending = java.io.File(root, "pending-" + java.util.UUID.randomUUID())
            if (!pending.mkdir()) return false
            try {
                val file = java.io.File(pending, root.name)
                if (!NativeApp.saveStateToPath(file.absolutePath) || !file.isFile || file.length() == 0L)
                    return false
                if (!pending.renameTo(java.io.File(root, sequence.toString()))) return false
                quickHistoryFiles().drop(3).forEach { it.parentFile?.deleteRecursively() }
                return true
            } finally {
                if (pending.exists()) pending.deleteRecursively()
            }
        }

        /** How long [waitForDataRoot] keeps checking an unreachable data folder before asking:
         *  10 tries, one second apart. */
        private const val DATA_ROOT_WAIT_TRIES = 10
        private const val DATA_ROOT_WAIT_STEP_MS = 1000L

        // Slider positions 2..10 are finite Turbo multipliers, 11 is Unlimited.
        const val FF_SPEED_UNLIMITED = 11
        private const val KEY_FF_SPEED = "ff.speed"
        fun fastForwardSpeed(): Int =
            runCatching { prefs.getInt(KEY_FF_SPEED, FF_SPEED_UNLIMITED) }
                .getOrDefault(FF_SPEED_UNLIMITED).coerceIn(2, FF_SPEED_UNLIMITED)

        fun setFastForwardSpeed(v: Int) {
            runCatching { prefs.edit().putInt(KEY_FF_SPEED, v.coerceIn(2, FF_SPEED_UNLIMITED)).apply() }
            if (fastForwardToggleActive || speed.hold.active) applySpeed()
        }

        private val speed = SpeedHotkeys()
        val fastForwardToggleActive get() = speed.latched == SpeedHotkeys.Toggle.FAST
        fun isFastForwardActive(): Boolean = fastForwardToggleActive

        internal fun hasSpeedOverride() = speed.latched != null || speed.hold.active

        private fun applySpeed() {
            val multiplier = fastForwardSpeed()
            val hardcore = speed.latched == SpeedHotkeys.Toggle.SLOW && NativeApp.isHardcoreMode()
            val mode = speed.mode(InGameOverlay.frameLimitOn.value, multiplier == FF_SPEED_UNLIMITED, hardcore)
            NativeApp.speedhackLimitermode(mode, multiplier, speed.hold.active || fastForwardToggleActive)
            surface.value?.applyFrameRatePreference()
        }

        internal fun changeFrameLimit(enabled: Boolean) {
            if (InGameOverlay.frameLimitOn.value == enabled) return
            InGameOverlay.frameLimitOn.value = enabled
            speed.reset()
            applySpeed()
        }

        private fun resetSpeed() {
            speed.reset()
            instance?.buttonsByDevice?.cancel()
        }

        internal fun cancelFastForwardHold(deviceId: Int? = null) {
            if (deviceId == null) instance?.buttonsByDevice?.cancel()
            if (speed.hold.clear(deviceId)) applySpeed()
        }

        // Runtime gyro enable (issue #337), driven by the GYRO_TOGGLE / GYRO_HOLD hotkeys.
        // Session-only by design — a mid-game silence, not a persisted preference, so it
        // never contradicts the Gyro Mode setting the user chose. Compose state:
        // TouchControlsOverlay's DisposableEffect keys on it and starts/stops the sensor.
        // Stopping emits (0,0), which releases the gyro's contribution to the merged
        // stick, so the physical stick is left driving on its own.
        val gyroActive = mutableStateOf(true)

        // Bridge to the live AndroidGyroscopeInput's recenter(). The sensor instance is
        // remembered inside TouchControlsOverlay, so the runtime (which owns hotkey
        // dispatch) has no other handle on it. Set while a gyro session is registered and
        // nulled on dispose, so GYRO_RECENTER can tell "no motion running" from a real
        // recenter instead of silently doing nothing.
        @Volatile var gyroRecenterHook: (() -> Unit)? = null

        // #254: whether the emulated USB keyboard is attached for the running
        // game (resolved Settings.usbKeyboard, cached at launch in
        // applyRendererPrefs). Read hot in dispatchKeyEvent to decide whether a
        // physical keyboard's key events should be forwarded to the USB device
        // instead of driving the pad / frontend. Cheap flag so the per-event
        // path doesn't touch ConfigStore.
        @Volatile var usbKeyboardActive = false

        /** TOGGLE_KEYBOARD hotkey: raise or drop the Android IME that feeds the emulated USB
         *  keyboard. Bound to a spare pad button so chat can be opened mid-game without
         *  pausing — which is the whole point, and why this isn't a settings toggle.
         *
         *  Reports instead of silently doing nothing when the USB keyboard isn't attached:
         *  the keystrokes would go nowhere and the user would have no way to tell why. */
        fun toggleSoftKeyboard() {
            val act = instance ?: return
            if (eState.value == EmuState.STOPPED) return
            if (!usbKeyboardActive) {
                act.runOnUiThread {
                    android.widget.Toast.makeText(
                        act,
                        "Turn on Emulate USB Keyboard (Network settings) first",
                        android.widget.Toast.LENGTH_SHORT,
                    ).show()
                }
                return
            }
            act.runOnUiThread { SoftKeyboard.toggle(act) }
        }

        // Cached metadata for the currently-running game. Populated when
        // The library opens a card (so we have title, serial, compatibility,
        // extension and the cover URL ready), cleared when the user
        // launches via paths that don't have a GameInfo handy (Swap/Boot Disc
        // file picker, BIOS-only boot). InGameOverlay reads this for its
        // top-left game info block — falls back to NativeApp.getPause* +
        // a runtime compat lookup when it's null.
        val currentGame = mutableStateOf<GameInfo?>(null)

        val focusRequester = FocusRequester()

        private var m_szGamefile = ""
        // The game another app asked for, with the extras of its intent, until the start is tried.
        private val pendingExternalLaunch = mutableStateOf<Pair<String, com.armsx2.LaunchExtras.Extras>?>(null)
        // A library game tapped before native init finished — deferred and fired once
        // nativeReady. Fixes the first-cold-launch / DeX crash: applyRendererPrefs
        // pushed GS settings before the base settings layer existed → native SIGSEGV.
        private val pendingLaunch = mutableStateOf<GameLaunch?>(null)
        @Volatile private var acceptedLaunch: GameLaunch? = null
        @Volatile private var historyOnStart: GameLaunch? = null

        /** Names of the memory cards a pending launch found unreadable, when a verified backup
         *  exists to put back. Non-empty holds the boot and shows the recovery prompt; the prompt
         *  either restores and retries, or sets [memoryCardRecoveryBypass] and retries. */
        val memoryCardRecovery = mutableStateOf<List<String>>(emptyList())

        /** Set by "Start anyway" so the next [start] does not re-ask about the same card. Cleared
         *  once that launch has gone through, so a later session asks again. */
        private var memoryCardRecoveryBypass = false

        fun dismissMemoryCardRecovery(startAnyway: Boolean) {
            memoryCardRecovery.value = emptyList()
            if (startAnyway) memoryCardRecoveryBypass = true
        }

        fun invoke(task: suspend () -> Unit) {
            eScope.launch {
                task()
            }
        }

        private val vmLifecycleLock = Any()
        private var changingDataRoot = false

        // A frontend intent can arrive even while the setup wizard is on screen. Reserve the
        // stopped VM under the same lock as both boot paths, without holding it during file I/O.
        fun beginDataRootChange(): Boolean = synchronized(vmLifecycleLock) {
            if (changingDataRoot || vmStopInProgress || vmStopTasks != 0 || vmRunLoopActive || eState.value != EmuState.STOPPED)
                return false
            changingDataRoot = true
            true
        }

        fun endDataRootChange() = synchronized(vmLifecycleLock) { changingDataRoot = false }

        @Volatile private var vmStopInProgress = false
        /** Stop tasks queued on vmStopControl and not finished yet. Guarded by vmLifecycleLock. */
        private var vmStopTasks = 0
        @Volatile private var vmRestartAfterStop = false
        @Volatile private var vmRunLoopActive = false

        // Quit-after-the-VM-stops latch — set by the "Close Game & Quit" hotkey, or by
        // a frontend-launched game's Close Game. One-shot: read+cleared by
        // finishToLauncherIfRequested in whichever terminal STOPPED branch fires first.
        @Volatile var quitAfterStop = false
        // True while the CURRENT game was launched from an external frontend intent.
        @Volatile var launchedExternally = false

        /** Terminal (non-restart) STOPPED branches call this: if a quit was requested,
         *  finish the Activity back to the launcher/frontend AFTER the VM has fully
         *  unwound and flushed (memcards/savestate). Marshalled to the UI thread. */
        private fun finishToLauncherIfRequested() {
            if (quitAfterStop) {
                quitAfterStop = false
                finishApp()
            }
        }

        /** Ends the app and with it the process (onDestroy). An achievement that is still on its way to the
         *  server gets [FINISH_ACHIEVEMENTS_WAIT_S] to arrive first. The app can be used in that time: with a game that is
         *  started then, or a backup, a restore or the like that is still under way, it stays open ([canFinish]). For the
         *  latter it says why: the player is back in the library. */
        private fun finishApp() {
            auxScope.launch(Dispatchers.IO) {
                // A server that answers soon is not worth a message.
                if (!NativeApp.flushAchievements(0.5f)) {
                    instance?.runOnUiThread { com.armsx2.ui.WelcomeBanner.show(com.armsx2.i18n.I18n.get("exit.achievements.waiting")) }
                    NativeApp.flushAchievements(FINISH_ACHIEVEMENTS_WAIT_S)
                }
                instance?.runOnUiThread {
                    if (canFinish()) instance?.finishAndRemoveTask()
                    else if (eState.value == EmuState.STOPPED && !vmRunLoopActive)
                        com.armsx2.ui.WelcomeBanner.show(com.armsx2.i18n.I18n.get("exit.filesBusy"))
                }
            }
        }

        /** Whether the end of the app would cut nothing off: no game runs, and nothing works on the data folder, also not
         *  the import of a memory card that began during a game and so did not reserve the folder. */
        internal fun canFinish(): Boolean = synchronized(vmLifecycleLock) {
            eState.value == EmuState.STOPPED && !vmRunLoopActive && !changingDataRoot && !com.armsx2.ui.memorycards.importRuns()
        }

        /** Close the running game the way the user asked for. When the game came from an
         *  external frontend (ES-DE / Cocoon / Daijishō) and the opt-in is on, finish the
         *  app so the frontend regains focus instead of dropping the user into the ARMSX2
         *  library.
         *
         *  EVERY close route must come through here. The hotkeys used to inline this check
         *  while the in-game menu's Close action called stop() directly, so the menu
         *  silently ignored "Exit to launcher on close" and users had to bind a hotkey to
         *  work around it. One chokepoint means the two can't drift apart again. */
        @JvmStatic
        fun closeGame(saveAutosave: Boolean = false) {
            if (launchedExternally && prefs.getBoolean("ui.exitToLauncherExternal", true))
                quitAfterStop = true
            stop(saveAutosave = saveAutosave)
        }

        /** The Close Game and Close Game & Quit hotkeys ask first: a hotkey is easy to press by mistake,
         *  and closing loses whatever the game has not saved. The game holds paused while the question
         *  is up; Cancel, B or BACK goes back to it. Cancel is selected first, and the open prompt
         *  swallows the hotkey itself, so pressing it twice cannot close the game. */
        fun confirmCloseGame(quit: Boolean) {
            // A stop already under way can run the game for some seconds (stopOnStopThread).
            if (com.armsx2.ui.common.GlobalConfirm.pending.value != null || vmStopInProgress) return
            val wasRunning = eState.value == EmuState.RUNNING
            if (wasRunning) pauseForOverlay()
            com.armsx2.ui.common.GlobalConfirm.ask(
                title = com.armsx2.i18n.I18n.get(if (quit) "hotkeys.confirmQuit.title" else "hotkeys.confirmClose.title"),
                message = com.armsx2.i18n.I18n.get("hotkeys.confirmClose.message"),
                confirmLabel = com.armsx2.i18n.I18n.get(if (quit) "games.toolbar.exit" else "action.close"),
                destructive = true,
                onDismiss = { if (wasRunning) resume() },
            ) { closeFromHotkey(quit) }
        }

        /** The no-confirm Close Game hotkeys: close at once. Not while a question is up, which
         *  would be left over the library. */
        fun closeGameNow(quit: Boolean) {
            if (com.armsx2.ui.common.GlobalConfirm.pending.value != null) return
            closeFromHotkey(quit)
        }

        /** Stops the VM (flushes memcards/savestate); for Close Game & Quit the app finishes once the
         *  VM has fully unwound, never inline (stop() is async). */
        private fun closeFromHotkey(quit: Boolean) {
            if (quit) {
                quitAfterStop = true
                stop()
            } else {
                closeGame()
            }
        }

        /** Fully exit the app (the library Exit button and hold-back gesture route
         *  here). VM-safe: if a game is running, flush it first (quitAfterStop +
         *  async stop(), which finishes once the VM unwinds via the STOPPED branch);
         *  if already stopped, finish without a stop. Never finish inline on a running
         *  VM — stop() is async and inline finish would skip the memcard/savestate
         *  flush (the same reason QUIT_APP uses the latch). */
        @JvmStatic
        fun exitApp() {
            if (eState.value == EmuState.STOPPED && !vmStopInProgress && !vmRunLoopActive) {
                finishApp()
            } else {
                quitAfterStop = true
                stop()
            }
        }

        @JvmStatic
        fun isVmStopInProgress(): Boolean = vmStopInProgress

        /** True from game/BIOS boot until we are back in the library. This — not currentGame —
         *  decides which rotation tier applyEmulationOrientation() uses: a BIOS boot has no
         *  GameInfo yet is still emulation, so keying on currentGame made the BIOS follow the
         *  LAUNCHER rotation (reported as "BIOS ignores the Renderer rotation and goes portrait"). */
        private var emulationOwnsOrientation = false

        /** Writes the crash marker for the VM about to run: which game, which GPU driver, and the disc's CRC.
         *
         *  The CRC is worked out from the image here, before the VM exists, because the running VM
         *  reports 0 for some ISO and CHD boots and a crash report wants it. This is the only point
         *  it can be read without the VM's one CDVD being busy (see DiscIdentity); the result is
         *  memoised, so a repeat boot of the same file costs nothing. [identifyDisc] is false for a
         *  BIOS boot (no disc) and an arcade launch (not a disc image). */
        private fun armBugReportMarker(identifyDisc: Boolean = true) {
            runCatching {
                val game = currentGame.value
                val crc = if (identifyDisc) runCatching { com.armsx2.DiscIdentity.crcOf(m_szGamefile) }.getOrNull().orEmpty() else ""
                com.armsx2.bugreport.BugReport.armCrashMarker(
                    serial = game?.serial.orEmpty(),
                    title = game?.title ?: "BIOS",
                    driverId = customDriverId.value.orEmpty(),
                    crc = crc,
                )
            }
        }

        /** The single "we're back in the library" cleanup: drop the current-game pointer (so
         *  Settings reverts to Global scope) and hand the Activity's rotation back to the
         *  launcher preference.
         *
         *  This MUST run on every terminal path out of the VM. It used to live only inside
         *  stop()'s post-shutdown branch, which is guarded on `!vmRunLoopActive` — a flag the
         *  VM thread clears from its own finally. stop() usually evaluates that guard first, so
         *  the block was skipped and the surviving path never reverted anything: the launcher
         *  stayed locked in the game's landscape until the process was killed. Idempotent. */
        private fun onReturnedToLibrary() {
            historyOnStart = null
            currentGame.value = null
            emulationOwnsOrientation = false
            // Never leave the device pinned once the game is gone (#425).
            com.armsx2.ui.ScreenPinning.stop()
            stopAutoProgressiveScanHold()
            // Drop pressure-modifier bookkeeping: a button still held when the game exits would
            // otherwise stay in the set and be re-emitted into the NEXT session.
            android.os.Handler(android.os.Looper.getMainLooper()).post {
                instance?.resetPadInput()
                com.armsx2.ui.touch.TouchControls.resetPadOutputs()
            }
            com.armsx2.BatteryWatcher.resetForNewSession()
            instance?.runOnUiThread { instance?.applyEmulationOrientation() }
        }

        // ---- Auto Progressive Scan -------------------------------------------------------
        // Some PS2 titles (Tekken 4, a number of Criterion games) offer 480p progressive output
        // only if Triangle+Cross are held while the game boots — on real hardware you hold them
        // from power-on. We reproduce that as a synthetic pad hold; games without the prompt
        // simply ignore it. Codes match applyPadButton()'s switch in native-lib.cpp.
        private const val PAD_CODE_TRIANGLE = 100
        private const val PAD_CODE_CROSS = 96

        /** Hard ceiling on the hold, from the first press: a full BIOS intro before the ELF plus the
         *  post-ELF window below. Titles probe the combo at very different points, so this
         *  deliberately spans the whole boot sequence. */
        private const val AUTO_PROGRESSIVE_HOLD_MS = 60_000L
        // Achievement-progress capture cadence. The first wait lets RetroAchievements resolve the
        // set over the network after boot; the poll only exists so a process killed mid-session
        // still leaves a recent figure in the library. Neither is latency-sensitive.
        private const val ACHIEVEMENT_SNAPSHOT_FIRST_MS = 15_000L
        private const val ACHIEVEMENT_SNAPSHOT_POLL_MS = 120_000L

        /// How often the synthetic Triangle+Cross hold is re-pressed. Must be well under a frame
        /// budget's worth of pad polling so the game never samples a gap, and short enough that a
        /// pad re-init can't swallow the whole hold.
        private const val AUTO_PROGRESSIVE_REASSERT_MS = 200L
        /// Re-press only until the ELF has run this long, which covers the pad setup at boot. After
        /// that the hold rests on the pad state alone, so a button the player presses and lets go
        /// stays released instead of being pressed again under them.
        private const val AUTO_PROGRESSIVE_REASSERT_POST_ELF_MS = 3_000L
        /// Keep holding this long after the game's ELF starts, then let go. Criterion titles such as
        /// Burnout 3 look for the combo well into their intro, after the publisher logos. A held
        /// button presents no fresh press edge, so it does not drive the menus in the meantime.
        private const val AUTO_PROGRESSIVE_POST_ELF_MS = 30_000L

        /** Pad writes are dropped while no VM exists (applyPadButton bails on !HasValidVM), so
         *  wait for boot rather than pressing into the void. Bounded so a failed boot can't spin. */
        private const val AUTO_PROGRESSIVE_VM_WAIT_MS = 15_000L

        private var autoProgressiveScanJob: Job? = null

        private fun startAutoProgressiveScanHold() {
            stopAutoProgressiveScanHold()
            // ★ auxScope, NOT eScope. The old eScope.launch was the whole bug: eScope's single thread
            // is held by the blocking runVMThread() for the entire session, so this coroutine never
            // got to run during boot — it did nothing for anyone (the "fix" that added re-assertion
            // couldn't run either). On the independent auxScope it runs alongside the booting VM.
            autoProgressiveScanJob = auxScope.launch {
                var held = false
                try {
                    var waited = 0L
                    while (!NativeApp.hasActiveVM() && waited < AUTO_PROGRESSIVE_VM_WAIT_MS) {
                        delay(100)
                        waited += 100
                    }
                    if (!NativeApp.hasActiveVM())
                        return@launch
                    held = true
                    // Re-assert on a short interval through boot rather than pressing once. The state
                    // itself persists (Pad::SetControllerState), so a single press would mostly work,
                    // but re-pressing cheaply survives the pad (re)init during boot ("Pad: DS2 Config
                    // Finished" lands after the VM goes active) with no gap for the game to sample.
                    //
                    // Let go once the game's own ELF has run for AUTO_PROGRESSIVE_POST_ELF_MS: holding
                    // Triangle+Cross any longer would fight the player in the menus. CRC goes non-zero
                    // exactly when the ELF is running, so it is the right edge to watch.
                    // AUTO_PROGRESSIVE_HOLD_MS remains the hard ceiling.
                    var elapsed = 0L
                    var sinceElf = -1L
                    while (elapsed < AUTO_PROGRESSIVE_HOLD_MS) {
                        if (!NativeApp.hasActiveVM())
                            return@launch
                        if (sinceElf < AUTO_PROGRESSIVE_REASSERT_POST_ELF_MS) {
                            com.armsx2.ui.touch.TouchControls.outputs.set("boot", 0, PAD_CODE_TRIANGLE, true, 0, force = true)
                            com.armsx2.ui.touch.TouchControls.outputs.set("boot", 0, PAD_CODE_CROSS, true, 0, force = true)
                        }
                        delay(AUTO_PROGRESSIVE_REASSERT_MS)
                        elapsed += AUTO_PROGRESSIVE_REASSERT_MS
                        val elfRunning = runCatching { NativeApp.getGameCRC() }.getOrNull()
                            ?.let { it.length == 8 && it != "00000000" } ?: false
                        if (elfRunning) {
                            if (sinceElf < 0) sinceElf = 0
                            else sinceElf += AUTO_PROGRESSIVE_REASSERT_MS
                            if (sinceElf >= AUTO_PROGRESSIVE_POST_ELF_MS)
                                break
                        }
                    }
                } finally {
                    // Release on every exit path, cancellation included — a stuck Triangle+Cross
                    // would make the game unplayable. These are plain JNI calls, not suspends, so
                    // they still run in a cancelled coroutine.
                    if (held) {
                        com.armsx2.ui.touch.TouchControls.outputs.set("boot", 0, PAD_CODE_TRIANGLE, false)
                        com.armsx2.ui.touch.TouchControls.outputs.set("boot", 0, PAD_CODE_CROSS, false)
                    }
                }
            }
        }

        private fun stopAutoProgressiveScanHold() {
            autoProgressiveScanJob?.cancel()
            autoProgressiveScanJob = null
        }

        fun start() {
            // Pre-boot memory card pass. Here rather than after the VM is up because the card file
            // is not open yet, so an unreadable card can still be put back before the game ever
            // mounts it — and once the console has mounted a card it caches its own picture of the
            // directory, which a restore underneath would not update.
            if (!memoryCardRecoveryBypass && MemoryCardBackup.isEnabled()) {
                val broken = instance?.applicationContext?.let { ctx ->
                    runCatching {
                        MemoryCardBackup.unreadableActiveCards(ctx, currentGame.value)
                    }.getOrDefault(emptyList())
                }.orEmpty()
                if (broken.isNotEmpty()) {
                    // Held, not cancelled: the prompt calls start() again either way.
                    memoryCardRecovery.value = broken
                    return
                }
            }
            synchronized(vmLifecycleLock) {
                if (changingDataRoot) return
                if (vmStopInProgress || vmRunLoopActive || eState.value != EmuState.STOPPED) {
                    vmRestartAfterStop = true
                    return
                }
                quickStateSession = Any()
                vmRunLoopActive = true
            }
            // Only now that this launch has actually committed. Clearing it above the early return
            // would drop the user's "start anyway" on a deferred launch, and ask them again when
            // the restart came round.
            memoryCardRecoveryBypass = false
            val attempt = acceptedLaunch
            acceptedLaunch = null
            historyOnStart = attempt
            resetSpeed()

            invoke {
                // Set once the VM thread has returned. A Java exception or a dead process leaves it
                // false and the crash marker armed (see BugReport.armCrashMarker).
                var vmReturned = false
                try {
                    eState.value = EmuState.RUNNING
                    clearLatches()
                    println("@@ANDROID_START_VM@@ kind=game path=${m_szGamefile.take(240)}")
                    // Local co-op: re-pair controllers each session (first pad = P1,
                    // next = P2) so player slots are deterministic per boot.
                    com.armsx2.input.PadRouter.reset()
                    WindowImpl.showLibrary.value = false
                    WindowImpl.overlayVisible.value = false
                    WindowImpl.toolbarVisible.value = false
                    emulationOwnsOrientation = true
                    // Opt-in only: blocks a controller's Home button from minimising the game,
                    // which the app cannot do any other way — HOME never reaches us (#425).
                    instance?.let { com.armsx2.ui.ScreenPinning.start(it) }
                    applyRendererPrefs()
                    // The game's settings, per-game ∘ global.
                    val bootCfg = com.armsx2.config.ConfigStore
                        .resolveForGame(currentGame.value?.settingsKey)
                    // The hold itself waits for the VM to come up. BIOS boots skip it, and so do
                    // arcade games, where Triangle+Cross are two of the cabinet's buttons.
                    val arcadeLaunch = com.armsx2.arcade.Arcade.isArcadeLaunch(m_szGamefile, currentGame.value)
                    if (bootCfg.output.autoProgressiveScan && !arcadeLaunch)
                        startAutoProgressiveScanHold()
                    // Bank a copy of the cards this boot will mount, while they are still closed.
                    // Cheap and silent: it only writes when the card verifies AND its contents
                    // differ from the newest copy, so relaunching without saving costs nothing.
                    runCatching {
                        instance?.applicationContext?.let { ctx ->
                            println("@@ANDROID_MCDBAK@@ " + MemoryCardBackup.snapshotActiveCards(
                                ctx, currentGame.value, MemoryCardBackup.Reason.SESSION))
                        }
                    }
                    stagePerGameSettingsFile(currentGame.value?.settingsKey)
                    // The microphones as they are now, by name, for a game that opens one (MicDevices).
                    runCatching { instance?.applicationContext?.let { com.armsx2.input.MicDevices.push(it) } }
                    // Armed on disk before the VM can take the process down, cleared below when the
                    // VM thread returns in an orderly way. Still armed at the next launch = a crash.
                    armBugReportMarker(identifyDisc = !arcadeLaunch)
                    if (arcadeLaunch)
                        runArcadeGame(m_szGamefile)
                    else
                        NativeApp.runVMThread(m_szGamefile)
                    vmReturned = true
                    if (!arcadeLaunch && !vmRestartAfterStop)
                        noteBootFailure("bugreport.boot.message", biosAdvice = true, attempt = attempt)
                } finally {
                    if (vmReturned) runCatching { com.armsx2.bugreport.BugReport.clearCrashMarker() }
                    finishVmRunLoop()
                }
            }
        }

        /** Track a game already running in the host without starting a second VM. */
        internal fun trackHostGame(path: String, waitForExit: () -> Unit) {
            synchronized(vmLifecycleLock) {
                check(!vmRunLoopActive && !vmStopInProgress)
                m_szGamefile = path
                quickStateSession = Any()
                vmRunLoopActive = true
            }
            eState.value = EmuState.RUNNING
            invoke {
                try {
                    waitForExit()
                } finally {
                    finishVmRunLoop()
                }
            }
        }

        // Both paths wait for native shutdown before allowing another launch.
        private fun finishVmRunLoop() {
            eState.value = EmuState.STOPPED
            val restartNow = synchronized(vmLifecycleLock) {
                vmRunLoopActive = false
                vmStopInProgress = false
                if (vmRestartAfterStop) {
                    vmRestartAfterStop = false
                    true
                } else {
                    false
                }
            }
            if (restartNow) {
                start()
            } else {
                failPendingFileLoadOnBoot()
                WindowImpl.toolbarVisible.value = true
                WindowImpl.showLibrary.value = false
                WindowImpl.overlayVisible.value = false
                // This is the branch that actually fires on a normal game exit (stop()'s
                // equivalent block loses the vmRunLoopActive race), so the return-to-library
                // cleanup has to happen here or the launcher keeps the game's rotation.
                onReturnedToLibrary()
                finishToLauncherIfRequested()
            }
        }

        /** Push setup-wizard renderer/upscale choices into emucore's
         *  EmuConfig before runVMThread. ApplySettings inside Initialize
         *  picks them up; if a VM is already up, the JNI helpers also
         *  call MTGS::ApplySettings inline.
         *
         *  Also resolves and applies the per-game / global Settings from
         *  ConfigStore (MTVU and friends) — currentGame.serial picks the
         *  right override tier; null falls back to global. Resolution
         *  order: per-game JSON overlay → global → hardcoded defaults. */
        /** The physical gamepads/joysticks connected right now (no virtual devices), and
         *  whether a Joy-Con pair is among them, which [connectedPadCount] counts once. */
        private fun connectedGamepads(): Pair<List<InputDevice>, Boolean> {
            val pads = ArrayList<InputDevice>()
            var sawJoyCon = false
            for (id in InputDevice.getDeviceIds()) {
                val dev = InputDevice.getDevice(id) ?: continue
                if (dev.isVirtual) continue
                val s = dev.sources
                val isPad = (s and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
                    (s and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
                if (!isPad) continue
                // Joy-Cons enumerate as two InputDevices per pair but are combined onto ONE PS2
                // port (see PadRouter.portForDevice), so count all the halves as a SINGLE logical
                // controller — a lone pair must not auto-enable PS2 port 2. Every other
                // controller, Nintendo's own included, is counted per device.
                if (com.armsx2.input.JoyCon.isHalf(dev.vendorId, dev.productId)) { sawJoyCon = true; continue }
                pads.add(dev)
            }
            return pads to sawJoyCon
        }

        /** How many controllers are connected, a Joy-Con pair once. Drives the boot-time PS2-port-2
         *  enable for local co-op: 2+ connect Player 2's controller at VM init. Counts pads, not
         *  players, because port 2 cannot be plugged in mid-game (see onCreate): two pads both pinned
         *  to Player 1 still get it, so moving one of them to Player 2 later has a port to go to. */
        private fun connectedPadCount(): Int {
            val (pads, sawJoyCon) = connectedGamepads()
            return pads.size + (if (sawJoyCon) 1 else 0) + com.armsx2.input.PadRouter.directUsbPadCount()
        }

        /**
         * Runs an arcade game (.acgame): its files are found and its dongle put in place first (Arcade).
         * Anything that keeps it from starting is shown over the library, not only logged.
         */
        private fun runArcadeGame(path: String) {
            val ctx = instance?.applicationContext ?: return
            val launch = com.armsx2.arcade.Arcade.prepare(ctx, path).getOrElse {
                println("@@ANDROID_ARCADE@@ not started: $it")
                com.armsx2.arcade.Arcade.notice.value = it.message ?: it.toString()
                return
            }
            println("@@ANDROID_ARCADE@@ ${launch.game.gameId} mode=${launch.mode} elf=${launch.elf.take(200)} media=${launch.media.take(200)}")
            NativeApp.setArcadeLaunchFiles(launch.elf, launch.media, launch.sram)
            com.armsx2.arcade.Arcade.sessionMode.intValue = launch.mode
            com.armsx2.arcade.Arcade.sessionGameId.value = launch.game.gameId
            // The player's own layout for this game's cabinet (Arcade controls), before any press arrives.
            com.armsx2.arcade.ArcadeControls.apply(launch.game.gameId)
            // The microphones as they are now, by name, for a game that opens one (MicDevices).
            runCatching { com.armsx2.input.MicDevices.push(ctx) }
            try {
                // The game's .acgame, or for a game kept as its own files the one written for it.
                NativeApp.runVMThread(launch.manifest)
            } finally {
                com.armsx2.arcade.Arcade.sessionMode.intValue = -1
                com.armsx2.arcade.Arcade.sessionGameId.value = null
                com.armsx2.arcade.ArcadeControls.apply(null)
            }
            // Shown with a "Report a problem" button, like any other game that fails to start.
            noteBootFailure("arcade.error.boot", biosAdvice = false)
        }

        /**
         * After a VM thread returns: if the core says the game could not boot, show why and offer a
         * problem report. [messageKey] is the string that wraps the core's description. The marker
         * was never going to say anything about this, since nothing crashed.
         *
         * With [biosAdvice], a boot the core refused for want of a usable BIOS gets this app's own
         * advice: the core's text for a missing BIOS describes the desktop app's folders and menus.
         * Arcade launches go without it, since Arcade.prepare checks their BIOS before booting and
         * the core's arcade text already says what to do.
         */
        private fun noteBootFailure(messageKey: String, biosAdvice: Boolean, attempt: GameLaunch? = null) {
            val error = runCatching { NativeApp.getLastBootError() }.getOrNull().orEmpty()
            if (error.isBlank()) return
            val result = runCatching { NativeApp.getLastBootResult() }.getOrDefault(NativeApp.BOOT_RESULT_FAILURE)
            runCatching {
                val issue = attempt?.let { fileProblem(NativeApp.getLastBootFileError()) }
                if (issue != null) {
                    val recovery = LaunchRecovery(issue, attempt)
                    BugReport.noteBootFailure(recovery.text(), recovery.actions)
                    return
                }
                val i18n = com.armsx2.i18n.I18n
                val text = when {
                    biosAdvice && result == NativeApp.BOOT_RESULT_BIOS_NOT_FOUND -> i18n.get("bugreport.boot.biosMissing")
                    biosAdvice && result == NativeApp.BOOT_RESULT_BIOS_NOT_USABLE -> i18n.get("bugreport.boot.biosBad").format(error)
                    else -> i18n.get(messageKey).format(error)
                }
                com.armsx2.bugreport.BugReport.noteBootFailure(text)
            }
        }

        /**
         * Hand the core this game's per-game settings file, for it to write as it loads it: the
         * first moment the file can be named, because the name carries the disc CRC.
         *
         * That file is how the core tells the player's choices for a game from inherited ones, and
         * only those outrank the game database (PerGameOverrides). It used to be written only by an
         * in-game save, so settings changed from the library never reached it and the database
         * quietly overwrote them on every boot. A game with no settings of its own stages nothing,
         * and its file, if it has one, is left exactly as it was.
         */
        private fun stagePerGameSettingsFile(serial: String?) {
            runCatching {
                val key = serial?.takeIf { it.isNotBlank() }
                val overrides = key?.let { com.armsx2.config.ConfigStore.loadOverrides(it) }
                if (key == null || overrides == null || overrides.length() == 0) {
                    NativeApp.gameIniClearStage()
                    return
                }
                com.armsx2.config.ConfigStore.resolveForGame(key)
                    .stageGameSettingsIni(com.armsx2.config.ConfigStore.loadGlobal(), key)
            }.onFailure {
                println("@@ANDROID_GAMEINI@@ stage failed: $it")
                runCatching { NativeApp.gameIniClearStage() }
            }
        }

        /** The serial of the game that slot 1 got its card for, at its start. [currentGame] will not do: for a
         *  game started from another app it can be filled in while the game already runs on the shared card. */
        @Volatile internal var cardSerial: String? = null

        /** The settings [game] boots with: per-game (∘ global). Resolved via settingsKey (serial for discs,
         *  filename stem for serial-less ELF/homebrew) so ELF per-game settings survive a reboot
         *  instead of falling back to global (issue #253). */
        private fun bootSettings(game: GameInfo?): com.armsx2.config.Settings =
            com.armsx2.config.ConfigStore.resolveForGame(game?.settingsKey)

        private fun applyRendererPrefs() {
            // Resolve per-game (∘ global) settings up front so the renderer backend
            // and internal resolution come from THIS title's tier, not a stale
            // global value. Sync the session state the Renderer UI reads, too.
            val game = currentGame.value
            val resolved = bootSettings(game)
            cardSerial = game?.serial
            com.armsx2.ui.emulation.DiscSwap.forget()
            // Build immutable input maps before the VM starts so the first ABXY
            // edge never pays SharedPreferences parsing on the UI thread.
            ControllerMappings.warmRuntimeCaches()
            // Per-game BIOS: boot with the game's chosen BIOS if it set one, else fall
            // back to the global BIOS — so a previous game's per-game pick never sticks.
            // The file is in the same app-private BIOS dir as the global one, so only the
            // Filenames/BIOS *filename* changes; commit before the VM's LoadBIOS runs.
            run {
                val effectiveBios = resolved.system.biosFilename.takeIf { it.isNotBlank() }
                    ?: bios.value?.takeIf { it.isNotEmpty() }?.let { File(it).name }
                if (!effectiveBios.isNullOrBlank()) {
                    NativeApp.setSetting("Filenames", "BIOS", "string", effectiveBios)
                    NativeApp.commitSettings()
                }
            }
            upscale.value = resolved.output.upscaleFloat
            renderer.value = resolved.output.renderer
            NativeApp.renderUpscalemultiplier(upscale.value)
            // Pin custom Vulkan driver (if any) BEFORE the renderer write —
            // the renderer JNI may trigger MTGS::ApplySettings which can
            // re-open the GS device and run Vulkan::LoadVulkanLibrary. The
            // VK loader reads the pinned path lazily so the order matters.
            val ctx = instance?.applicationContext
            // Per-game GPU driver: pin THIS title's resolved driver. If that driver has been
            // deleted, fall back to the global one, and to the system driver if that is gone too.
            val installedDrivers = if (ctx != null) com.armsx2.CustomDriver.listInstalled(ctx) else emptyList()
            val pickedId = com.armsx2.CustomDriver.effectiveId(
                resolved.output.customDriverId,
                com.armsx2.config.ConfigStore.loadGlobal().output.customDriverId,
                installedDrivers.map { it.id },
            )
            val (launchDriverSet, launchDriver) =
                if (ctx != null) com.armsx2.LaunchExtras.resolveDriver(ctx, installedDrivers) else (false to null)
            val picked = if (launchDriverSet) launchDriver else installedDrivers.firstOrNull { it.id == pickedId }
            customDriverId.value = picked?.id
            // The core's malisx2 notice needs to know whether the pack is installed, not only which
            // driver this boot selected. A pack a launch extra just imported counts as installed.
            com.armsx2.CustomDriver.pushInstalledMaliSX2(
                if (picked != null && installedDrivers.none { it.id == picked.id }) installedDrivers + picked else installedDrivers,
                com.armsx2.GpuInfo.rendererName(),
            )
            // Turnip options (#719) go into the environment before the device is created.
            com.armsx2.CustomDriver.applyDriverEnv()
            if (ctx != null) {
                com.armsx2.CustomDriver.applyToNative(ctx, picked)
                applyAngleEnv(ctx, resolved)
            }
            when (renderer.value) {
                "vulkan" -> NativeApp.renderVulkan()
                "opengl" -> NativeApp.renderOpenGL()
                "software" -> NativeApp.renderSoftware()
                else -> NativeApp.renderAuto()
            }
            InGameOverlay.frameLimitOn.value = resolved.frameLimit.frameLimitEnable
            instance?.runOnUiThread { InGameOverlay.loadStartedGame() }
            resolved.applyTo()
            // applyTo() pushed the per-stat OSD flags (= "Custom"); re-assert the stored OSD
            // mode on top so a Full / Min / Off choice from the menu or hotkey survives a
            // relaunch instead of snapping back to the per-stat selection every boot.
            InGameOverlay.applyStoredOsdMode()
            // Per-game screen orientation: apply THIS title's rotation now that currentGame is
            // set. requestedOrientation is an Activity property → hop to the UI thread (we're on
            // the VM launch thread here). Reverts to global on exit-to-library (see stop()).
            instance?.runOnUiThread { instance?.applyEmulationOrientation() }
            // #254: cache whether this title runs with the emulated USB keyboard so
            // dispatchKeyEvent can forward physical-keyboard keys to it. applyTo()
            // already pushed [USB1] Type + the live attach (usbApplyPorts).
            usbKeyboardActive = resolved.system.usbKeyboard
            // A Cal armed in the previous game must not turn this one's first shot into a
            // calibration shot, nor a pressure modifier toggled on (#304) soften its first press.
            com.armsx2.input.Lightgun.calibrateNext.value = false
            com.armsx2.ui.touch.TouchControls.outputs.clearModifiers()

            // Neutralize the NATIVE pad analog deadzone before the VM loads [Pad1].
            // A stale [Pad1]/Deadzone in an existing config (from the old, non-saving
            // deadzone slider) imposed a huge ~0.45 fake deadzone on BOTH physical and
            // on-screen sticks (they share PadDualshock2::Set). The app-side "Stick
            // Deadzone" (ControllerMappings.stickDeadzone, re-normalized in
            // shapeStickMag) is the single authority now, so keep the native radial
            // deadzone off so it can't re-deaden the already-shaped input. AxisScale
            // (1.33, helps small sticks reach full deflection) is left untouched.
            // Player 1 unless the block below plugs in port 2 for the touch controls, so a failed
            // write here can't leave touch aimed at the previous game's Player 2.
            com.armsx2.ui.touch.TouchControls.playerPort = 0
            runCatching {
                NativeApp.setSetting("Pad1", "Deadzone", "float", "0")
                NativeApp.setSetting("Pad2", "Deadzone", "float", "0")
                // Local co-op: enable PS2 port 2 at BOOT (here, before runVMThread →
                // Pad::LoadConfig) when a second controller is already connected —
                // NOT by hot-plugging it mid-game, which rebuilt the live pad list and
                // crashed. Single controller → "None" (port 2 off; zero change for
                // solo play). So: connect BOTH controllers before launching the game.
                //
                // The touch controls can be the second player too (Controls > On-Screen
                // Controls), one person on a controller and one on the screen. Fixed here
                // for the whole session, for the same reason: this is the only point port 2
                // can be plugged in, so a mid-game switch would aim touch at an empty port.
                val touchIsP2 = com.armsx2.ui.touch.TouchControls.touchPlayer.intValue == 1
                // A pad pinned to Player 2 needs port 2 even on its own.
                val twoPads = connectedPadCount() >= 2 || touchIsP2 ||
                    com.armsx2.input.PadRouter.hasDirectUsbPad(1) ||
                    com.armsx2.input.PadRouter.player2Pinned(connectedGamepads().first)
                NativeApp.setSetting("Pad2", "Type", "string", if (twoPads) "DualShock2" else "None")
                if (twoPads) {
                    NativeApp.setSetting("Pad2", "AxisScale", "float", "1.33")
                    NativeApp.setSetting("Pad2", "ButtonDeadzone", "float", "0")
                }
                // Only once port 2 is set to be plugged in (reset to Player 1 above this block).
                if (touchIsP2) com.armsx2.ui.touch.TouchControls.playerPort = 1
                // PS2 Multitap: when enabled, arm BOTH ports as 4-slot multitaps at BOOT
                // (before runVMThread -> Pad::LoadConfig) so a game launched with 3-8
                // controllers sees them. Flag keys are off-by-one: [Pad] MultitapPort1 ->
                // physical port 0, MultitapPort2 -> port 1. Unified slots: [Pad2] = port-1
                // main, [Pad3..Pad5] = port-0 taps, [Pad6..Pad8] = port-1 taps. Force all
                // 8 slots on for a complete pair of taps; idle slots are harmless (games
                // ignore unused pads). Unconditional-when-ON so a pad joining after boot
                // still lands on a live slot; the Pad-tab toggle covers mid-session enable.
                // This game's own value if it has one (currentGame is set by now), else global;
                // the router follows it, so routing and the armed ports agree for this game.
                val multitap = ControllerMappings.multitapEnabled()
                com.armsx2.input.PadRouter.multitapEnabled = multitap
                if (multitap) {
                    NativeApp.setSetting("Pad", "MultitapPort1", "bool", "true")
                    NativeApp.setSetting("Pad", "MultitapPort2", "bool", "true")
                    for (s in 2..8) {
                        NativeApp.setSetting("Pad$s", "Type", "string", "DualShock2")
                        NativeApp.setSetting("Pad$s", "Deadzone", "float", "0")
                        NativeApp.setSetting("Pad$s", "AxisScale", "float", "1.33")
                        NativeApp.setSetting("Pad$s", "ButtonDeadzone", "float", "0")
                    }
                } else {
                    // Off has to be written as well. These flags live in the settings file, and
                    // switching Multitap off with no game running never reaches the core
                    // (setMultitap needs a VM), so a tap armed once stayed plugged in on every
                    // later boot. A game that looks for a multitap then found one on port 1 and
                    // took its players from there, never from port 2 where the second
                    // controller plays: Marvel Ultimate Alliance and Sonic Riders (#586).
                    NativeApp.setSetting("Pad", "MultitapPort1", "bool", "false")
                    NativeApp.setSetting("Pad", "MultitapPort2", "bool", "false")
                    for (s in 3..8) NativeApp.setSetting("Pad$s", "Type", "string", "None")
                }
            }
        }

        /**
         * Set the active game path/URI and restart the VM. Used by
         * Library card taps — the URI comes from the user's persisted
         * ROMs tree (already has read perm) so emucore's FileSystem
         * routines can open it via the content:// JNI bridge.
         *
         * `info` is the GameInfo from the library scan when available;
         * stored on MainActivityRuntime.currentGame so the in-game overlay can show
         * cover art / extension badge / pre-resolved compat stars
         * without re-querying gamedb. Pass null when launching from a
         * path that doesn't have a GameInfo (Swap/Boot Disc file picker).
         *
         * [extras] are those of another app's intent, null for a launch from the app itself,
         * which runs on the settings alone.
         *
         * A launch can be refused, and a running game then goes on: nothing the app knows about
         * that one changes before the launch is accepted. Returns whether it is, which it also is
         * when it has to wait for the core.
         */
        fun launchGame(
            uri: String,
            info: GameInfo? = null,
            extras: com.armsx2.LaunchExtras.Extras? = null,
            onStarted: (() -> Unit)? = null,
        ): Boolean = launchGameImpl(uri, info, extras, onStarted, null, true)

        private fun launchGameImpl(
            uri: String, info: GameInfo?, extras: com.armsx2.LaunchExtras.Extras?,
            onStarted: (() -> Unit)?, resume: Boolean?, checkResume: Boolean,
        ): Boolean {
            if (uri.isBlank()) {
                println("@@ANDROID_LAUNCH_REJECT@@ reason=blank_uri title=${info?.title ?: ""}")
                return false
            }
            val name = uri.substringBefore('?').substringBefore('#').substringAfterLast('/').substringAfterLast(':')
            LaunchFiles.problem(name)?.let {
                showSelectionProblem(it)
                return false
            }
            instance?.selectionJob?.cancel()
            val request = GameLaunch(uri, info, extras, onStarted)
            println(
                "@@ANDROID_LAUNCH_GAME@@ title=${info?.title ?: "<direct>"} " +
                    "uri=${uri.take(240)} state=${eState.value} runLoop=$vmRunLoopActive " +
                    "stopping=$vmStopInProgress nativeReady=${nativeReady.value}"
            )
            // Native GS/settings calls in start()→applyRendererPrefs null-deref if the
            // base settings layer isn't installed yet (initialize() not finished). On a
            // cold first launch — reliably on Samsung DeX — a fast game tap races init
            // and crashes with no error. Defer until nativeReady; the LaunchedEffect
            // watching pendingLaunch fires it once init completes.
            if (!nativeReady.value) {
                println("@@ANDROID_LAUNCH_DEFER@@ nativeReady=false — queuing '${info?.title ?: uri.take(80)}'")
                pendingLaunch.value = request
                return true
            }
            // No game starts while the app works on the data folder, as for a backup or the import of a memory card.
            if (synchronized(vmLifecycleLock) { changingDataRoot })
                return refuseLaunch(uri, "data_folder_busy", "games.toast.filesBusy")
            // A playlist boots its first disc, and stays the current game for Swap Disc. When its discs cannot be
            // reached, say how to reach them, rather than boot the playlist itself.
            val (bootPath, game) = playlistLaunch(uri, info)
                ?: return refuseLaunch(uri, "playlist_unreachable", "games.toast.playlistUnreachable")
            if (checkResume && extras == null && pendingFileLoadOnBoot == null && pendingSlotLoadOnBoot == null &&
                eState.value == EmuState.STOPPED && !vmStopInProgress && !vmRunLoopActive &&
                instance?.askToResume(bootPath) { load ->
                    launchGameImpl(uri, info, extras, onStarted, load, false)
                } == true) return true
            // A question still up was asked before this launch. Its answer, such as closing the game with its state
            // not saved, must not reach the game that starts.
            com.armsx2.ui.common.GlobalConfirm.dismiss()
            com.armsx2.LaunchExtras.use(extras ?: com.armsx2.LaunchExtras.Extras())
            // Remember the game for a post-exit re-launch from the Save Manager (#374).
            if (info != null) contextGame.value = info
            currentGame.value = game
            launchedExternally = extras != null
            BugReport.bootFailure = null
            acceptedLaunch = request.copy(game = game)
            // Arm a one-shot auto-load of the autosave state for this boot (fired by
            // onVmRunning once the game's CRC is set). Set here — not in start() — so
            // a manual Reset Game (which re-enters start() directly) doesn't re-load.
            if (resume == true) pendingSlotLoadOnBoot = -1
            pendingAutoLoadOnBoot = resume == null && (if (game != null) AutoLoadOnBoot.appliesTo(game.settingsKey) else AutoLoadOnBoot.mayApply())
            // The core opens paths and documents, not file:// links, which another app may send.
            m_szGamefile = com.armsx2.DiscIdentity.nativePath(bootPath.toUri())
            synchronized(vmLifecycleLock) {
                if (eState.value != EmuState.STOPPED || vmStopInProgress || vmRunLoopActive) {
                    vmRestartAfterStop = true
                }
            }
            if (eState.value == EmuState.STOPPED && !vmStopInProgress && !vmRunLoopActive)
                start()
            else
                stop(restartAfterStop = true)
            return true
        }

        /** Says on the screen, with the text [message], why [launchGame] or [startBios] does not start [uri]. */
        private fun refuseLaunch(uri: String, reason: String, message: String): Boolean {
            println("@@ANDROID_LAUNCH_REJECT@@ reason=$reason uri=${uri.take(200)}")
            instance?.let { act ->
                act.runOnUiThread { com.armsx2.ui.ps2.ps2Toast(act, com.armsx2.i18n.I18n.get(message), long = true) }
            }
            return false
        }

        /**
         * What a launch boots, and the game it runs as. A playlist (.m3u, see M3uPlaylist) boots
         * its first disc: a library entry carries its discs from the scan, and a playlist opened on
         * its own (the file picker, another app) is read here: by its path when the app may read it
         * (All files access), else through a games folder the app was given that holds it.
         * Anything else boots as it is. Null when neither reaches the playlist's discs: without
         * All files access, a playlist outside every games folder, as Android gives the app that
         * one file and not the discs beside it.
         */
        private fun playlistLaunch(uri: String, info: GameInfo?): Pair<String, GameInfo?>? {
            val playlists = com.armsx2.data.library.M3uPlaylist
            info?.discs?.firstOrNull()?.let { first ->
                println("@@ANDROID_PLAYLIST@@ boot discs=${info.discs.size} first=${first.toString().take(200)}")
                return playlists.launchPath(first) to info
            }
            if (!playlists.isPlaylistName(uri)) return uri to info
            val file = playlists.devicePath(uri)?.let(::File)?.takeIf { it.isFile && it.canRead() }
            val byPath = file?.let(playlists::rawDiscs)?.map(Uri::fromFile)?.takeIf { it.isNotEmpty() }
            val inFolder = if (byPath == null) instance?.let { playlists.grantedDiscs(it, uri) } else null
            val discs = byPath ?: inFolder?.map { it.uri }.orEmpty()
            val first = discs.firstOrNull()
            if (first == null) {
                // Reached but naming no disc that exists, it boots as it is, as before. Reached means a
                // games folder holds it, or its folder can be listed by path: a readable path alone is
                // not enough, since without All files access a .m3u can be read as media while the
                // discs beside it cannot.
                val listsByPath = file != null &&
                    (Build.VERSION.SDK_INT < Build.VERSION_CODES.R || android.os.Environment.isExternalStorageManager())
                val reached = inFolder != null || listsByPath
                println("@@ANDROID_PLAYLIST@@ unread uri=${uri.take(200)} reached=$reached")
                return if (reached) uri to info else null
            }
            val bootPath = playlists.launchPath(first)
            println("@@ANDROID_PLAYLIST@@ boot discs=${discs.size} first=${bootPath.take(200)} (opened on its own)")
            val name = uri.toUri().lastPathSegment?.substringAfterLast('/')?.substringAfterLast(':').orEmpty()
            val game = (externalGameInfo(bootPath) ?: GameInfo(uri = first, title = "", serial = null)).copy(
                uri = info?.uri ?: file?.let(Uri::fromFile) ?: uri.toUri(),
                title = name.substringBeforeLast('.'),
                extension = playlists.EXTENSION.uppercase(),
                discs = discs,
            )
            return bootPath to game
        }

        /** An intent has come in with [extras], for the game at [uri], or for none. The extras count once the
         *  game's start is accepted; without a game they count at once, unless one runs. */
        internal fun launchFromIntent(uri: String?, extras: com.armsx2.LaunchExtras.Extras) {
            if (uri == null) {
                if (eState.value == EmuState.STOPPED) com.armsx2.LaunchExtras.use(extras)
                return
            }
            pendingExternalLaunch.value = uri to extras
            launchPendingExternalGameIfReady()
        }

        private fun launchPendingExternalGameIfReady() {
            if (!setupComplete.value || !nativeReady.value) return
            // A deferred library launch (nativeReady-gated) fires first, keeping its
            // GameInfo so per-game settings / title still apply.
            pendingLaunch.value?.let { deferred ->
                pendingLaunch.value = null
                deferred.retry()
                return
            }
            val (queued, extras) = pendingExternalLaunch.value ?: return
            pendingExternalLaunch.value = null
            // Launching from a frontend (Cocoon/Daijisho/ES-DE) used to pass a null GameInfo,
            // so settingsKey was null and launchGame resolved GLOBAL settings — per-game
            // settings, per-game memory cards and per-game orientation all silently ignored,
            // while the same title launched from our own library applied them correctly.
            // Build a GameInfo for the incoming URI so the external path keys off the same
            // settingsKey the library path does (serial for discs, filename stem otherwise).
            launchGame(queued, externalGameInfo(queued), extras)
        }

        /**
         * Minimal [GameInfo] for a URI arriving from outside the app. The serial is probed
         * off the image the same way the library scan does (SYSTEM.CNF via
         * NativeApp.getGameSerialFromFd) so per-game settings stored under the serial are
         * found. A failed probe is fine and expected for ELF/homebrew — settingsKey then
         * falls back to the filename stem, matching issue #253's behaviour.
         */
        private fun externalGameInfo(uriString: String): GameInfo? = runCatching {
            val uri = uriString.toUri()
            val name = uri.lastPathSegment?.substringAfterLast('/')?.substringAfterLast(':').orEmpty()
            val stem = name.substringBeforeLast('.').ifBlank { name }
            val serial = runCatching {
                val ctx = instance ?: return@runCatching null
                // detachFd() hands ownership of the fd to native, which closes it — same
                // contract GameLibraryRepository.probeDocument/probeRaw use. Do NOT wrap in
                // use{}: closing an already-detached descriptor is not ours to do.
                val raw = if (uri.scheme == "content") {
                    val pfd = ctx.contentResolver.openFileDescriptor(uri, "r") ?: return@runCatching null
                    NativeApp.getGameSerialFromFd(pfd.detachFd())
                } else {
                    val f = java.io.File(uri.path ?: return@runCatching null)
                    if (!f.isFile) return@runCatching null
                    val pfd = ParcelFileDescriptor.open(f, ParcelFileDescriptor.MODE_READ_ONLY)
                    NativeApp.getGameSerialFromFd(pfd.detachFd())
                }
                // The probe tags its result "<platform>:<serial>" when SYSTEM.CNF parsed.
                raw?.takeIf { it.isNotBlank() }?.substringAfterLast(':')?.takeIf { it.isNotBlank() }
            }.getOrNull()
            GameInfo(
                uri = uri,
                title = stem,
                serial = serial,
                extension = name.substringAfterLast('.', "").uppercase(),
            )
        }.getOrNull()

        /**
         * Boot to BIOS (no game disc). Unlike `start()` this does NOT
         * hide the toolbar — the BIOS action in the library wants the
         * library/toolbar to remain visible so the user can pick a game
         * once BIOS finishes booting.
         */
        fun startBios() {
            if (synchronized(vmLifecycleLock) { changingDataRoot }) {
                refuseLaunch("<bios>", "data_folder_busy", "games.toast.filesBusy")
                return
            }
            instance?.selectionJob?.cancel()
            acceptedLaunch = null
            historyOnStart = null
            BugReport.bootFailure = null
            // Like a game from the library, on the settings alone.
            com.armsx2.LaunchExtras.use(com.armsx2.LaunchExtras.Extras())
            currentGame.value = null
            m_szGamefile = ""
            val shouldStart = synchronized(vmLifecycleLock) {
                if (changingDataRoot) return
                if (vmStopInProgress || vmRunLoopActive || eState.value != EmuState.STOPPED) {
                    vmRestartAfterStop = true
                    false
                } else {
                    quickStateSession = Any()
                    vmRunLoopActive = true
                    true
                }
            }
            if (!shouldStart) {
                stop(restartAfterStop = true)
                return
            }
            resetSpeed()
            invoke {
                var vmReturned = false
                try {
                    eState.value = EmuState.RUNNING
                    clearLatches()
                    println("@@ANDROID_START_VM@@ kind=bios path=<empty>")
                    com.armsx2.input.PadRouter.reset()
                    // The BIOS is emulation too: claim the renderer rotation tier so it honours the
                    // Renderer page (global, since there is no game) instead of the launcher's.
                    emulationOwnsOrientation = true
                    applyRendererPrefs()
                    // The BIOS mounts the cards too, and its memory card manager can format one or
                    // delete saves off it — so this boot is worth a copy for the same reason a game
                    // boot is. No serial here, so the global card choice is the right one.
                    runCatching {
                        instance?.applicationContext?.let { ctx ->
                            println("@@ANDROID_MCDBAK@@ bios " + MemoryCardBackup.snapshotActiveCards(
                                ctx, null, MemoryCardBackup.Reason.SESSION))
                        }
                    }
                    // No game of its own, so nothing staged by an earlier launch may be written.
                    stagePerGameSettingsFile(null)
                    armBugReportMarker(identifyDisc = false)
                    NativeApp.runVMThread(m_szGamefile)
                    vmReturned = true
                    noteBootFailure("bugreport.boot.message", biosAdvice = true)
                } finally {
                    if (vmReturned) runCatching { com.armsx2.bugreport.BugReport.clearCrashMarker() }
                    eState.value = EmuState.STOPPED
                    val restartNow = synchronized(vmLifecycleLock) {
                        vmRunLoopActive = false
                        vmStopInProgress = false
                        if (vmRestartAfterStop) {
                            vmRestartAfterStop = false
                            true
                        } else {
                            false
                        }
                    }
                    if (restartNow) {
                        start()
                    } else {
                        failPendingFileLoadOnBoot()
                        // BIOS exit had no cleanup at all — it relied entirely on stop()'s racy
                        // branch, so quitting the BIOS also left the launcher stuck in its rotation.
                        onReturnedToLibrary()
                    }
                }
            }
        }

        // pause/resume run on a dedicated serialized executor, NOT the UI
        // thread. The native side queues the real pause/resume onto the CPU
        // thread, so a fast open→close still lands in the right order without
        // making the Android UI wait for MTVU/MTGS to park.
        // eState is updated by Host::OnVMPaused/Resumed → vmSetPaused, so the
        // UI never claims PAUSED before the VM actually parked.
        private val vmControl = Executors.newSingleThreadExecutor { r ->
            Thread(r, "VMControl")
        }
        private val vmStopControl = Executors.newSingleThreadExecutor { r ->
            Thread(r, "VMStop")
        }
        private val vmStopDispatcher = vmStopControl.asCoroutineDispatcher()

        fun pause() {
            cancelFastForwardHold()
            if (vmStopInProgress)
                return
            vmControl.execute {
                if (!vmStopInProgress)
                    NativeApp.pause()
            }
        }

        fun pauseForOverlay() {
            cancelFastForwardHold()
            if (vmStopInProgress)
                return
            // Routed through vmControl exactly like resume(), NOT inline. The comment above the
            // executor claims pause and resume are serialised against each other; while this
            // bypassed it they were enqueued from two different Java threads, so a pause raised
            // while a resume was still in flight could be evaluated first and swallowed (native
            // pause() only acts when the VM is exactly Running, and never retries) — which leaves
            // the VM RUNNING in the background after the app is gone.
            vmControl.execute {
                if (vmStopInProgress)
                    return@execute
                pauseForOverlayOnVmThread()
            }
        }

        private fun pauseForOverlayOnVmThread() {
            // ★ Keep the audio device OPEN across an overlay pause. Otherwise SPU2::SetOutputPaused
            // pauses the Oboe stream, Android reclaims an idle low-latency stream after a few
            // seconds (#333), and then the RESUME has to Close/Open/Start it again — inline on the
            // CPU thread, inside the resume task, AHEAD of Host::OnVMResumed(). That is why coming
            // back from another app can sit "stuck on pause" for seconds before the game moves.
            // Suppressed, the stream underruns to silence instead: nothing to reclaim, nothing to
            // rebuild. native-lib.cpp has always documented pauseForOverlay as the caller that sets
            // this — it simply never called it.
            runCatching { NativeApp.setOutputPauseSuppressed(true) }
            NativeApp.pause()
        }

        /**
         * A pause the USER asked for and expects to stay.
         *
         * The stuck-paused backstop below resumes a VM that is paused with nothing covering the
         * screen, on the reasoning that such a state can only be a lost resume. That was true
         * while every pause came with a frontend over it -- pauseForOverlay() is what the quick
         * menu, the library and backgrounding all use. The second screen broke the assumption:
         * its Pause tile is the one caller of plain pause(), and it deliberately leaves the game
         * on screen. The backstop then undid it 700ms later, which is what "pause immediately
         * unpauses itself" was.
         *
         * Compose state rather than a plain flag because the backstop keys a LaunchedEffect on it.
         */
        val userHeldPause = mutableStateOf(false)

        fun resume() {
            // Whatever the user was holding, they are done holding it.
            userHeldPause.value = false
            if (vmStopInProgress)
                return
            vmControl.execute {
                if (!vmStopInProgress) {
                    NativeApp.resume()
                    // Cleared only after the resume lands, so a later non-overlay pause (VM stop,
                    // shutdown) still releases the device normally.
                    runCatching { NativeApp.setOutputPauseSuppressed(false) }
                }
            }
        }

        /** [closeUnsaved]: the player was told that the autosave could not be written, and closes the game without it. */
        fun stop(saveAutosave: Boolean = false, restartAfterStop: Boolean = false, closeUnsaved: Boolean = false) {
            // Drop any latched fast-forward / slow-down toggle; the next game boots
            // at normal speed. Same for the gyro hotkey latch — a game left with gyro
            // toggled off must not silently start the next one with gyro dead.
            val speedChanged = hasSpeedOverride()
            speed.reset()
            gyroActive.value = true
            val nativeActive = runCatching { NativeApp.hasActiveVM() }.getOrDefault(false)
            var repeat = false
            val shouldStop = synchronized(vmLifecycleLock) {
                if (restartAfterStop)
                    vmRestartAfterStop = true
                else
                    vmRestartAfterStop = false

                val go = if (vmStopInProgress) {
                    // A stop is under way already, and this request only says whether it restarts.
                    // While that stop's own work runs (the autosave, the shutdown) it is left to
                    // finish: queued behind it, a second press of Save State & Exit ran a whole stop
                    // again, autosave included, kept from writing only by the autosave's own check
                    // for a VM. Only a stop whose work is over with the VM still up is tried again.
                    repeat = true
                    vmStopTasks == 0 && nativeActive
                } else if (eState.value == EmuState.STOPPED && !vmRunLoopActive && !nativeActive) {
                    false
                } else {
                    vmStopInProgress = true
                    true
                }
                if (go) vmStopTasks++
                go
            }
            if (!shouldStop) {
                if (repeat) {
                    // The stop under way returns to the library (or restarts) when it is done.
                    println("@@ANDROID_STOP_JAVA@@ repeat dropped: a stop is under way")
                    if (waitsForCard && !restartAfterStop) showExitWait()
                    return
                }
                // Nothing left to stop (the VM self-terminated). Still reconcile the library
                // state — this early return also used to leak a stale per-game rotation.
                if (!vmRestartAfterStop) failPendingFileLoadOnBoot()
                onReturnedToLibrary()
                return
            }

            WindowImpl.overlayVisible.value = false
            WindowImpl.showLibrary.value = false
            // Auto-save-on-exit: any normal close (not a reset/restart) writes the
            // autosave state when the user has the toggle on, so the next boot can
            // auto-load it. An explicit Save-and-Exit still forces it via saveAutosave.
            // Not while that load is still to come.
            // A stop tried again never saves: its first try did, from the game as it was.
            val doAutosave = !repeat && !closeUnsaved && (saveAutosave || (!restartAfterStop && autoSaveOnExit() && !isStateToBeLoaded()))
            // The game can run on for its autosave, and stay open if there is none.
            if (doAutosave && speedChanged) applySpeed()
            val allowResume = !repeat && !closeUnsaved && !restartAfterStop && !isStateToBeLoaded()
            vmStopControl.execute {
                try {
                    stopOnStopThread(doAutosave, saveAutosave, restartAfterStop, allowResume)
                } finally {
                    synchronized(vmLifecycleLock) { vmStopTasks-- }
                }
            }
        }

        /**
         * Runs and holds the game for a stop's autosave. [eState] stands still during a stop
         * (NativeApp.vmSetPaused), so it cannot say whether the game runs: the game is always let
         * run and then held, which does nothing to one that already is, and nothing here waits for it.
         */
        private object StopControl : com.armsx2.bugreport.GameControl {
            override fun isPaused() = true
            override fun resume() = NativeApp.resume()
            override fun pause() = pauseForOverlayOnVmThread()
            override fun awaitRunning(timeoutMs: Long) = true
            override fun awaitPaused(timeoutMs: Long) = true
        }

        private fun coreState(): CoreState = CoreState.entries[NativeApp.getVMState()]

        /** A stop lets the game run until it is done with its memory card. */
        @Volatile private var waitsForCard = false

        /** The menu has closed and the game runs again: says what it is waiting for. */
        private fun showExitWait() {
            android.os.Handler(android.os.Looper.getMainLooper()).post {
                com.armsx2.ui.WelcomeBanner.show(com.armsx2.i18n.I18n.get("exitsave.waiting"))
            }
        }

        /**
         * Calls a stop off because its autosave was not written: the game stays open, held, and the
         * player is told and asked whether to close it all the same. False when a restart or another
         * launch was asked for meanwhile: that stop goes on.
         */
        private fun stayOpen(why: ExitAutosave): Boolean {
            val quit = synchronized(vmLifecycleLock) {
                if (vmRestartAfterStop) return false
                vmStopInProgress = false
                quitAfterStop.also { quitAfterStop = false }
            }
            android.os.Handler(android.os.Looper.getMainLooper()).post {
                // By now the game can have ended by itself, or another stop be under way.
                if (!ExitAutosave.canAsk(vmStopInProgress, eState.value, coreState())) return@post
                pauseForOverlay()
                // The core's own report of the pause is dropped when it comes during a stop
                // (NativeApp.vmSetPaused).
                eState.value = EmuState.PAUSED
                val lost = com.armsx2.i18n.I18n.get("hotkeys.confirmClose.message")
                com.armsx2.ui.common.GlobalConfirm.ask(
                    title = com.armsx2.i18n.I18n.get("exitsave.failed.title"),
                    message = if (why == ExitAutosave.CARD_BUSY)
                        com.armsx2.i18n.I18n.get("exitsave.failed.card") + "\n\n" + lost else lost,
                    confirmLabel = com.armsx2.i18n.I18n.get(if (quit) "games.toolbar.exit" else "action.close"),
                    destructive = true,
                    // The stop closed the menu, so the game goes on, unless a menu or a screen of it was opened again.
                    onDismiss = { if (!WindowImpl.screenCovers && !com.armsx2.ui.touch.TouchControls.editMode.value) resume() },
                ) {
                    quitAfterStop = quit
                    stop(closeUnsaved = true)
                }
            }
            return true
        }

        /** Auto-save on exit, for the game that runs. */
        private fun autoSaveOnExit() = runCatching { AutoSaveOnExit.appliesTo(InGameOverlay.runningGameKey()) }.getOrDefault(false)

        /** The state asked for with the launch is still to be loaded. The game is in its opening then, and an autosave of
         *  that would be the one the next start loads, in place of the player's. */
        private fun isStateToBeLoaded() =
            loadsOnBoot || pendingAutoLoadOnBoot || pendingSlotLoadOnBoot != null || pendingFileLoadOnBoot != null

        /** The app is out of sight, from onStop to onStart. */
        @Volatile private var outOfSight = false

        /**
         * Auto-save on exit for a game that is open when the app goes out of sight. Android ends an app that is swiped
         * out of the recent apps, or whose memory it needs, without another call into it, so this is the last chance
         * that is sure to come. It runs on the stop thread, after a stop or an interval autosave that is under way, and
         * writes nothing if the game has not run since the last autosave.
         *
         * The game is held already. If the player is back and resumes it while this still writes, it goes on when the
         * file is complete, a second or two later. One try only, for the reason autosaveBeforeFinish gives.
         */
        private fun autosaveOutOfSight() {
            if (!autoSaveOnExit() || !coreState().hasGame) return
            val toBeLoaded = isStateToBeLoaded()
            vmStopControl.execute {
                if (ExitAutosave.saveOutOfSight(!outOfSight, coreState(), NativeApp.isHardcoreMode(), toBeLoaded) && canAutosave())
                    println("@@ANDROID_STOP_JAVA@@ out of sight autosave=${NativeApp.saveAutosaveState(autosaveKeep(), true)}")
            }
        }

        /**
         * Auto-save on exit for a game that is still open when Android ends the app through onDestroy. Being swiped out
         * of the recent apps mostly ends it before that: that is what autosaveOutOfSight is for. This writes nothing if
         * that one is there. It runs behind whatever the stop thread is doing, a stop or an autosave, and this waits
         * for it up to [FINISH_AUTOSAVE_WAIT_MS]. One try only: the game is held by now, so a memory card that is
         * busy would stay busy. The game wrote it within the last seconds, so little is lost.
         */
        private fun autosaveBeforeFinish() {
            if (!autoSaveOnExit() || isStateToBeLoaded() || !coreState().hasGame) return
            val save = vmStopControl.submit {
                // A stop that was under way can have closed the game.
                if (coreState().hasGame && canAutosave())
                    println("@@ANDROID_STOP_JAVA@@ finish autosave=${NativeApp.saveAutosaveState(autosaveKeep(), false)}")
            }
            runCatching { save.get(FINISH_AUTOSAVE_WAIT_MS, java.util.concurrent.TimeUnit.MILLISECONDS) }
                .onFailure { println("@@ANDROID_STOP_JAVA@@ finish autosave not done: $it") }
        }

        /** Whether what the core runs can have an autosave. */
        private fun canAutosave(): Boolean = ExitAutosave.canSave(
            NativeApp.getPauseGameSerial(), NativeApp.isArcadeSession(), NativeApp.isReplayingDump())

        private fun stopOnStopThread(doAutosave: Boolean, saveAutosave: Boolean, restartAfterStop: Boolean, allowResume: Boolean) {
            println("@@ANDROID_STOP_JAVA@@ begin saveAutosave=$doAutosave forced=$saveAutosave restart=$restartAfterStop")
            // Auto-save on exit has nothing to do in the BIOS, which has no save states. Save State &
            // Exit still says that it could not save.
            if (doAutosave && (saveAutosave || canAutosave())) {
                waitsForCard = NativeApp.isMemcardBusy()
                if (waitsForCard) showExitWait()
                val outcome = ExitAutosave.run(
                    save = { NativeApp.saveAutosaveState(autosaveKeep(), false) },
                    memcardBusy = { NativeApp.isMemcardBusy() },
                    control = StopControl,
                    restarting = { vmRestartAfterStop },
                    core = ::coreState,
                )
                waitsForCard = false
                println("@@ANDROID_STOP_JAVA@@ autosave=$outcome")
                if (outcome != ExitAutosave.CLOSE && stayOpen(outcome)) return
            }
            NativeApp.shutdownVM(allowResume && !vmRestartAfterStop)
            println("@@ANDROID_STOP_JAVA@@ shutdown_return active=${NativeApp.hasActiveVM()} runLoop=$vmRunLoopActive state=${eState.value}")
            if (!vmRunLoopActive && (eState.value == EmuState.STOPPED || !NativeApp.hasActiveVM())) {
                eState.value = EmuState.STOPPED
                val restartNow = synchronized(vmLifecycleLock) {
                    vmStopInProgress = false
                    if (vmRestartAfterStop) {
                        vmRestartAfterStop = false
                        true
                    } else {
                        false
                    }
                }
                if (restartNow) {
                    start()
                } else {
                    failPendingFileLoadOnBoot()
                    synchronized(vmLifecycleLock) {
                        WindowImpl.toolbarVisible.value = true
                        WindowImpl.showLibrary.value = false
                        WindowImpl.overlayVisible.value = false
                    }
                    // Clear the current-game pointer (so Settings reverts to Global scope) and
                    // hand rotation back to the launcher. Shared with the other terminal paths.
                    onReturnedToLibrary()
                    finishToLauncherIfRequested()
                }
            }
        }

        fun restart() {
            synchronized(vmLifecycleLock) {
                vmRestartAfterStop = true
            }
            if (eState.value == EmuState.STOPPED && !vmStopInProgress && !vmRunLoopActive)
                start()
            else
                stop(restartAfterStop = true)
        }

        /** Open a file picker to swap the mounted disc WITHOUT rebooting the VM.
         *  The picked URI is handed to NativeApp.changeDisc (see swapDiscAction),
         *  which parks the CPU thread and cycles the CDVD tray so the running game
         *  detects the new disc — needed for multi-disc titles and cheat discs
         *  (CodeBreaker/GameShark) that hand off to a game disc. Bridges Compose
         *  (the in-game menu) to the Activity-scoped ActivityResult launcher; the
         *  picker + native swap were intact but had no trigger after the monorepo
         *  UI migration, so Swap Disc silently did nothing. */
        /** Puts [uri] in the drive of the running game: from the file picker, or from the discs
         *  of this game in the library (DiscSwap). */
        fun swapDiscTo(uri: String) {
            // Swap the mounted disc instead of rebooting. The old path
            // (restart()) booted the picked disc as a fresh VM, which
            // dropped CodeBreaker/multi-disc hand-offs and never showed
            // a "disc changed" notification. NativeApp.changeDisc keeps
            // the running VM, cycles the tray so the game detects the
            // new disc, and emits the on-screen "Disc changed to …" OSD.
            // Runs off-thread since it parks the CPU thread and blocks.
            quickStateSession = Any()
            println("@@ANDROID_SWAP_DISC@@ uri=${uri.take(240)}")
            kotlin.concurrent.thread {
                val runningSerial = runCatching { NativeApp.getGameSerial() }.getOrNull()
                val ok = runCatching { NativeApp.changeDisc(uri) }.getOrDefault(false)
                instance?.runOnUiThread {
                    if (ok) {
                        com.armsx2.ui.emulation.DiscSwap.noteMounted(uri, runningSerial)
                        // changeDisc parks the VM to swap on the CPU
                        // thread; unpause so the game runs and detects
                        // the new disc (otherwise the screen sits frozen
                        // on the paused frame).
                        resume()
                    } else {
                        // Swap Disc is swap-only. If native rejected
                        // the image it already restored the old disc,
                        // so just resume the existing session.
                        resume()
                    }
                }
            }
        }

        /** From the core's CPU thread: the disc in the drive has started its own program. When a
         *  swap put another game's disc there, this is where the game running changes, so the app
         *  now runs as that game, with the settings an ordinary launch gives it. Its BIOS, graphics
         *  driver, renderer and multitap are set only at a boot and wait for the next one. */
        @JvmStatic
        fun onDiscProgramStarted(serial: String) {
            instance?.runOnUiThread { runCatching {
                if (vmStopInProgress || eState.value == EmuState.STOPPED) return@runOnUiThread
                val disc = com.armsx2.ui.emulation.DiscSwap.started(serial) ?: return@runOnUiThread
                val game = gameFromDisc(disc.uri, serial) ?: return@runOnUiThread
                println("@@ANDROID_SWAP_DISC@@ now running $serial")
                currentGame.value = game
                contextGame.value = game
                m_szGamefile = disc.uri
                val settings = bootSettings(game)
                cardSerial = game.serial
                InGameOverlay.loadRunningGame()
                InGameOverlay.refreshFrameLimit()
                usbKeyboardActive = settings.system.usbKeyboard
                upscale.value = settings.output.upscaleFloat
                NativeApp.renderUpscalemultiplier(upscale.value)
                EmulationSurface.output?.applyOutputScale()
                // A game with nothing of its own keeps its settings file as it is, as at a boot.
                if (com.armsx2.config.ConfigStore.loadOverrides(serial) == null) settings.applyTo()
                else com.armsx2.config.ConfigStore.resolveForGame(serial).applyToRunningGame(serial, base = settings)
            }.onFailure { println("@@ANDROID_SWAP_DISC@@ change-over failed: $it") } }
        }

        fun promptSwapDisc() {
            val activity = instance ?: return
            val intent = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
                addCategory(Intent.CATEGORY_OPENABLE)
                type = "*/*"
                addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            }
            runCatching { activity.swapDiscAction.launch(intent) }
        }

        /** System pickers may label a valid disc as generic binary data. Check the selected name afterwards. */
        fun promptLaunchGame() {
            val activity = instance ?: return
            val intent = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
                addCategory(Intent.CATEGORY_OPENABLE)
                type = "*/*"
                addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            }
            runCatching { activity.bootDiscAction.launch(intent) }
                .onFailure { activity.showFolderError("boot.unavailable") }
        }

        fun launchPickedGame(uri: Uri) {
            instance?.prepareSelection(uri, null)
        }

        private fun showSelectionProblem(issue: FileProblem) {
            if (instance == null) return
            // No boot was attempted. A report here would contain the previous game's log.
            val recovery = LaunchRecovery(issue, null)
            BugReport.bootFailure = BootFailure(I18n.get(recovery.message), null, "", recovery.actions, canReport = false)
        }

        /** ANGLE (GLES-on-Vulkan) for the OpenGL renderer. Ported from sashkinbro/EmuCoreX:
         *  when the AndroidUseAngleOpenGL setting is on AND the renderer is OpenGL, point the
         *  ARMSX2_ANGLE_EGL_LIBRARY / _GLES_LIBRARY env vars at the bundled ANGLE .so in the
         *  native-lib dir; GLContextEGL::LoadEGL (native) then loads ANGLE's EGL instead of the
         *  system GLES driver — useful where the native GLES stack is broken (e.g. some MediaTek
         *  Mali). Cleared otherwise. Env vars are read by native getenv in this same process, so
         *  this Kotlin call is the whole hook. MUST run before the GS thread opens the GL context,
         *  so that applyRendererPrefs calls it before every boot with [settings]. Renderer restart
         *  applies a live toggle (like the GPU-profile override). */
        fun applyAngleEnv(context: Context, settings: com.armsx2.config.Settings) {
            val eligible = settings.display.useAngleOpenGL && settings.output.renderer == "opengl"
            val libDir = context.applicationInfo.nativeLibraryDir
            val egl = File(libDir, "libEGL_angle.so")
            val gles = File(libDir, "libGLESv2_angle.so")
            // The GS split choice rides on every line: the back thread is the OTHER ANGLE suspect
            // (ANGLE binds an EGL context to a single thread far more strictly than the native
            // GLES drivers do). This is the player's choice (0 Auto, 1 On, 2 Off); under Auto the
            // core decides later.
            val ctx = "renderer=${settings.output.renderer} useAngle=${settings.display.useAngleOpenGL} gsSplitChoice=${settings.display.gsSplitChoice}"
            try {
                if (eligible && egl.exists() && gles.exists()) {
                    android.system.Os.setenv("ARMSX2_ANGLE_EGL_LIBRARY", egl.absolutePath, true)
                    android.system.Os.setenv("ARMSX2_ANGLE_GLES_LIBRARY", gles.absolutePath, true)
                    android.util.Log.i("ARMSX2", "ANGLE OpenGL enabled: ${egl.absolutePath}")
                    angleEmit("enabled $ctx egl=${egl.absolutePath}")
                } else {
                    runCatching { android.system.Os.unsetenv("ARMSX2_ANGLE_EGL_LIBRARY") }
                    runCatching { android.system.Os.unsetenv("ARMSX2_ANGLE_GLES_LIBRARY") }
                    // Distinguish "user never picked ANGLE" from "user picked ANGLE but the
                    // bundled .so isn't in the APK". The latter silently fell back to the system
                    // GLES driver, which reads to the user as "ANGLE is broken" — that silence
                    // is exactly why the 2.6.3 ANGLE report couldn't be diagnosed from a log.
                    if (eligible) {
                        android.util.Log.e("ARMSX2", "ANGLE selected but libs missing in $libDir")
                        angleEmit("MISSING_LIBS $ctx dir=$libDir egl=${egl.exists()} gles=${gles.exists()} -> fell back to system GLES")
                    } else {
                        angleEmit("off $ctx")
                    }
                }
            } catch (e: Exception) {
                android.util.Log.e("ARMSX2", "applyAngleEnv failed: ${e.message}")
                angleEmit("error $ctx ${e.javaClass.simpleName}: ${e.message}")
            }
        }

        /** Mirrors the @@JOYCON@@ diagnostic: logcat AND emulog, so a tester's emulog file
         *  alone answers "did ANGLE actually load?" without needing a live adb logcat. */
        private fun angleEmit(msg: String) {
            android.util.Log.i("ARMSX2", "@@ANGLE@@ $msg")
            runCatching { NativeApp.emulog("@@ANGLE@@ $msg") }
        }

        // Armed per-launch in launchGame when "Auto-load last state on boot" is on;
        // consumed once by onVmRunning. Set in launchGame (NOT start) so a manual
        // Reset Game — which re-enters start() directly — never re-loads the state.
        @Volatile
        var pendingAutoLoadOnBoot = false

        /** The load asked for with the launch waits until the game shows a picture (onVmRunning). Changed on the main thread
         *  only. Set to false, it ends the wait. */
        @Volatile private var loadsOnBoot = false

        @Volatile
        private var pendingSlotLoadOnBoot: Int? = null

        @Volatile
        private var pendingFileLoadOnBoot: PendingFileLoad? = null

        /** A load to run once the booted game is up. [autosave] is the autosave to load (1 = newest)
         *  instead of the file at [path]: the core's load-by-file only accepts a numbered slot's
         *  name, so an autosave has to go through its own loaders. */
        private data class PendingFileLoad(
            val path: String,
            val onResult: (Boolean) -> Unit,
            val autosave: Int? = null,
        )

        private fun failPendingFileLoadOnBoot() {
            val request = synchronized(vmLifecycleLock) {
                val pending = pendingFileLoadOnBoot ?: return
                pendingFileLoadOnBoot = null
                pending
            }
            android.os.Handler(android.os.Looper.getMainLooper()).post { request.onResult(false) }
        }

        // The last game we booted, retained across exit-to-library so the Save Manager can
        // re-launch + load a save AFTER the game was exited. Kept SEPARATE from currentGame
        // (which stop() nulls for settings-scope) so it can't resurrect per-game scope in the
        // library. GitHub #374 — "exit, press Load → nothing boots" because currentGame was null.
        val contextGame = mutableStateOf<GameInfo?>(null)

        /**
         * Boot [game] and load the save-state file at [path] once it is running; [onResult] gets
         * whether the load worked, on the main thread. Takes the file itself rather than a slot
         * number so a numbered slot or a backup copy of one loads whichever of the save folders it
         * sits in. (Not an autosave: see [launchGameFromAutosave].) Launching over a running game
         * stops that one first.
         */
        fun launchGameFromSaveFile(game: GameInfo, path: String, onResult: (Boolean) -> Unit): Boolean =
            path.isNotBlank() && launchWithPendingLoad(game, PendingFileLoad(path, onResult))

        /** Boot [game] and load its autosave number [n] (1 = the newest) once it is running. */
        fun launchGameFromAutosave(game: GameInfo, n: Int, onResult: (Boolean) -> Unit): Boolean =
            launchWithPendingLoad(game, PendingFileLoad("", onResult, autosave = n))

        private fun launchWithPendingLoad(game: GameInfo, pending: PendingFileLoad): Boolean {
            val launchPath = if (game.uri.scheme == "file") {
                game.uri.path ?: game.uri.toString()
            } else {
                game.uri.toString()
            }
            if (launchPath.isBlank()) return false
            pendingFileLoadOnBoot = pending
            pendingSlotLoadOnBoot = null
            pendingAutoLoadOnBoot = false
            if (launchGame(launchPath, game)) return true
            // The game that runs goes on, and must not take this load for its own.
            pendingFileLoadOnBoot = null
            return false
        }

        /**
         * Boot [game] and load save slot [slot] once it is running.
         *
         * Names the game explicitly: from the library nothing is booted, so currentGame and
         * contextGame can both be null. The Save Manager loads by file ([launchGameFromSaveFile])
         * instead, since a slot number cannot say which save folder the file is in.
         */
        fun launchGameFromSaveSlot(game: GameInfo, slot: Int): Boolean {
            val launchPath = if (game.uri.scheme == "file") {
                game.uri.path ?: game.uri.toString()
            } else {
                game.uri.toString()
            }
            if (launchPath.isBlank()) return false
            pendingSlotLoadOnBoot = slot
            pendingFileLoadOnBoot = null
            pendingAutoLoadOnBoot = false
            launchGame(launchPath, game)
            return true
        }

        /**
         * Give an externally-launched game the same identity a library-launched one has.
         *
         * A front-end (Daijisho / Lisi / Cocoon) hands us a bare content:// with no
         * GameInfo, so [launchGame] can leave [currentGame] null. That split
         * the game's identity in two: the settings hub keys its Global/Game switch off
         * currentGame, so the switch VANISHED — while the save path resolves the serial
         * from the running core and happily wrote per-game. Hence the report of settings
         * "showing as Global but saving as Per Game" only when launched from a front-end.
         *
         * The core knows the serial once the disc is read, which is the same key the save
         * path uses — so build the missing GameInfo from it and the two agree again.
         */
        /** Minutes between interval autosaves. 0 = off, which is the default: writing a
         *  savestate costs a visible hitch, so it is never turned on for you. */
        const val KEY_AUTOSAVE_INTERVAL_MIN = "autoSaveIntervalMin"

        /** How many autosaves a game keeps, the newest and the ones before it (save state
         *  picker, "Autosaves to keep"): each autosave moves the earlier ones a place older, so
         *  one written just before a death is not the only one left. */
        const val KEY_AUTOSAVE_KEEP = "autosaveKeep"
        const val AUTOSAVE_KEEP_DEFAULT = 3
        const val AUTOSAVE_KEEP_MAX = 5

        fun autosaveKeep(): Int =
            runCatching { prefs.getInt(KEY_AUTOSAVE_KEEP, AUTOSAVE_KEEP_DEFAULT) }
                .getOrDefault(AUTOSAVE_KEEP_DEFAULT).coerceIn(1, AUTOSAVE_KEEP_MAX)

        /** How long a quick save or load waits for the game to finish writing its memory card: the
         *  card counts as busy for 300 frames, five seconds, after the last write (quickState). */
        private const val QUICK_STATE_WAIT_MS = 10_000L
        private val quickStates = QuickStateGate()
        // A delayed card retry or load must not follow a new game, even a restart of the same disc.
        @Volatile private var quickStateSession = Any()

        /** How often the job below wakes to check. Well under the shortest interval (1
         *  minute), so a freshly-lowered setting takes effect promptly without the job
         *  spinning. */
        private const val AUTOSAVE_POLL_MS = 15_000L

        /** How long the end of the app waits for its autosave. The shutdown after it waits up to five seconds more. */
        private const val FINISH_AUTOSAVE_WAIT_MS = 5_000L

        /** The longest wait of [finishApp], as long as on the desktop. */
        private const val FINISH_ACHIEVEMENTS_WAIT_S = 10f

        private var autosaveIntervalJob: kotlinx.coroutines.Job? = null

        /**
         * The game is held for an interval autosave. [eState] goes on saying RUNNING for that second or two
         * (NativeApp.vmSetPaused), so the controller stays with the game and does not work the menus behind it.
         */
        @Volatile private var autosaveHoldsGame = false

        @JvmStatic
        fun isAutosaveHoldingGame(): Boolean = autosaveHoldsGame

        /**
         * Interval autosave: while a game is actually RUNNING, write the autosave slot
         * every N minutes so a crash or a flat battery costs at most that much progress.
         *
         * Writes the SAME dedicated `.autosave.p2s` that auto-save-on-exit uses, so the
         * numbered slots 0-9 stay entirely the user's and auto-load-on-boot picks this up
         * with no extra plumbing.
         *
         * Started once and self-gating rather than hooked to VM start/stop: the state it
         * cares about (running, not covered by a menu, interval > 0) is all readable here,
         * and a single long-lived job can't be leaked by a boot path that forgets to stop
         * it. It deliberately does NOT fire while paused or while the pause menu / a
         * manager screen is up — the game isn't advancing, so a save then costs a hitch
         * and buys nothing.
         */
        private fun startAutosaveIntervalJob() {
            autosaveIntervalJob?.cancel()
            autosaveIntervalJob = instance?.lifecycleScope?.launch {
                val autosave = IntervalAutosave()
                while (true) {
                    kotlinx.coroutines.delay(AUTOSAVE_POLL_MS)
                    val minutes = runCatching { prefs.getInt(KEY_AUTOSAVE_INTERVAL_MIN, 0) }.getOrDefault(0)
                    val playing = eState.value == EmuState.RUNNING && !WindowImpl.frontendCovers &&
                        !vmStopInProgress && canAutosave()
                    if (!autosave.due(SystemClock.elapsedRealtime(), minutes, playing)) continue
                    // On the stop thread: the game stops for the save, the app does not, and a stop asked for
                    // meanwhile waits, as two autosaves at once would mix up the older ones.
                    autosaveHoldsGame = true
                    val result = try {
                        withContext(vmStopDispatcher) {
                            if (vmStopInProgress) null
                            else com.armsx2.bugreport.SavestateAttempt.once(
                                save = { runCatching { NativeApp.saveAutosaveState(autosaveKeep(), false) }.getOrDefault(false) },
                                memcardBusy = { NativeApp.isMemcardBusy() },
                            )
                        }
                    } finally {
                        autosaveHoldsGame = false
                        // The menu was opened meanwhile: the game stays held after the save.
                        if (!vmStopInProgress && coreState() == CoreState.PAUSED) eState.value = EmuState.PAUSED
                    } ?: continue
                    val texts = autosave.done(result, SystemClock.elapsedRealtime())
                    // A game that ended meanwhile was not saved because of that.
                    if (texts.isNotEmpty() && !vmStopInProgress && eState.value != EmuState.STOPPED)
                        com.armsx2.ui.WelcomeBanner.show(texts.joinToString(" ") { com.armsx2.i18n.I18n.get(it) })
                }
            }
        }

        /** The entry of a game known only by its disc's [path] and the core's [serial] for it. */
        private fun gameFromDisc(path: String, serial: String): GameInfo? {
            val uri = runCatching { Uri.parse(path) }.getOrNull() ?: return null
            val name = uri.lastPathSegment?.substringAfterLast('/')?.substringAfterLast(':')
                ?: path.substringAfterLast('/')
            return GameInfo(
                uri = uri,
                title = FilenameParser.parse(name).first,
                serial = serial,
                extension = name.substringAfterLast('.', "").uppercase(),
            )
        }

        private fun adoptExternalGameIdentity() {
            if (!launchedExternally || currentGame.value != null) return
            val path = m_szGamefile.takeIf { it.isNotEmpty() } ?: return
            val handler = android.os.Handler(android.os.Looper.getMainLooper())
            handler.post(object : Runnable {
                var attempts = 0
                override fun run() {
                    // A library launch that lands mid-poll wins: it has the real entry.
                    if (vmStopInProgress || eState.value == EmuState.STOPPED) return
                    if (currentGame.value != null) return
                    // "00000000" is the placeholder the core reports before the disc is
                    // read — the same value TouchControls.coreSerial() rejects.
                    val serial = runCatching { NativeApp.getGameSerial() }.getOrNull()
                        ?.trim()?.uppercase()?.takeIf { it.isNotEmpty() && it != "00000000" }
                    if (serial == null) {
                        // ~10s of looking. A serial-less boot (ELF/homebrew) just never
                        // adopts one, and settingsKey's filename fallback still applies.
                        if (++attempts < 40) handler.postDelayed(this, 250)
                        return
                    }
                    currentGame.value = gameFromDisc(path, serial) ?: return
                    InGameOverlay.loadStartedGame()
                }
            })
        }

        /** The core has loaded a state, whoever asked for it. None is to be loaded at the start of the game any more. */
        @JvmStatic
        fun onStateLoaded() {
            android.os.Handler(android.os.Looper.getMainLooper()).post { loadsOnBoot = false }
        }

        /** Fired when the VM reaches RUNNING (from NativeApp.vmSetPaused). If the
         *  user enabled auto-load-on-boot, restore the autosave state once — but only
         *  after the renderer is actually presenting frames (polls getPresentedFrameCount),
         *  because restoring before the present loop is flowing leaves a black screen.
         *  Polls every 250ms, giving up after ~15s if the game never starts presenting. The time
         *  the app is out of sight or the game is paused does not count. */
        @JvmStatic
        fun onVmRunning() {
            // Also called on resume. Count the launch only once and never count a failed start.
            historyOnStart?.let { attempt ->
                historyOnStart = null
                runCatching { com.armsx2.ui.ps2.Ps2History.record(attempt.game?.serial) }
                attempt.onStarted?.invoke()
            }
            // The GS device is open by the time the VM runs: record which driver it really got.
            runCatching { com.armsx2.bugreport.BugReport.noteRendererOpened() }
            adoptExternalGameIdentity()
            val requestedSlot = pendingSlotLoadOnBoot
            val requestedFile = pendingFileLoadOnBoot
            val loadAutosave = pendingAutoLoadOnBoot && requestedSlot == null && requestedFile == null
            if (requestedSlot == null && requestedFile == null && !loadAutosave) return
            pendingSlotLoadOnBoot = null
            pendingFileLoadOnBoot = null
            pendingAutoLoadOnBoot = false
            val session = quickStateSession
            val handler = android.os.Handler(android.os.Looper.getMainLooper())
            val tryLoad = object : Runnable {
                var attempts = 0
                var lastFrame = -1
                var advancingPolls = 0
                fun again() {
                    loadsOnBoot = true
                    handler.postDelayed(this, 250)
                }
                override fun run() {
                    // The player has loaded a state himself (onStateLoaded), which this one would replace.
                    if (!loadsOnBoot) {
                        requestedFile?.onResult?.invoke(true)
                        return
                    }
                    loadsOnBoot = false
                    if (vmStopInProgress || eState.value == EmuState.STOPPED || session !== quickStateSession) {
                        requestedFile?.onResult?.invoke(false)
                        return
                    }
                    // Not while the player is away or the game is paused: it shows no frames then, and that is no try.
                    if (outOfSight || eState.value == EmuState.PAUSED) {
                        lastFrame = -1
                        again()
                        return
                    }
                    // Wait until the renderer is actually PRESENTING frames before restoring the
                    // state. A boot-time load that fires as soon as the disc CRC is known — before
                    // the present loop is flowing — leaves the restored frame undisplayed (a black
                    // screen); loading the same state manually works only because the game is
                    // already rendering by then. The present counter can read stale-high across a
                    // re-launch (the GS may not fully reset between games), so gate on SUSTAINED
                    // advancement rather than an absolute value: require frames to have grown
                    // across a few consecutive polls (~0.75s of continuous presenting). (Native
                    // then forces one present of the restored frame so it shows immediately.)
                    val frame = runCatching { NativeApp.getPresentedFrameCount() }.getOrDefault(0)
                    advancingPolls = if (lastFrame in 0 until frame) advancingPolls + 1 else 0
                    lastFrame = frame
                    if (advancingPolls < 3) {
                        if (++attempts < 60) again()
                        else requestedFile?.onResult?.invoke(false)
                        return
                    }
                    if (requestedFile != null) {
                        val autosave = requestedFile.autosave
                        if (autosave != null) {
                            // The core finds an autosave itself, by the running game's name, and
                            // says no until the game's disc ID is known, so keep asking.
                            val ok = runCatching {
                                if (autosave > 1) NativeApp.loadAutosaveStateAt(autosave) else NativeApp.loadAutosaveState()
                            }.getOrDefault(false)
                            if (!ok && ++attempts < 60) again()
                            else requestedFile.onResult(ok)
                            return
                        }
                        val status = runCatching { NativeApp.loadStateFromFile(requestedFile.path) }.getOrDefault(-1)
                        if (status == 0 && ++attempts < 60) again()
                        else requestedFile.onResult(status == 1)
                        return
                    }
                    // A game that another app started is known by now, and may have a choice of its own.
                    if (requestedSlot == null) {
                        val key = InGameOverlay.runningGameKey()
                        if (!AutoLoadOnBoot.appliesTo(key)) {
                            if (key == null && ++attempts < 60) again()
                            return
                        }
                    }
                    val loaded = runCatching {
                        if (requestedSlot != null) NativeApp.loadStateFromSlot(requestedSlot)
                        else NativeApp.loadAutosaveState()
                    }.getOrDefault(false)
                    if (!loaded && ++attempts < 60)
                        again()
                }
            }
            tryLoad.again()
        }

        /**
         * Treat an install a launcher has already prepared as set up, so nobody has to walk the
         * wizard to say so. A launcher that installs ARMSX2, puts a BIOS in its BIOS folder and starts
         * a game by path has done everything setup asks for, and an external launch waits for
         * setupComplete, so without this the game it was asked to start never boots.
         *
         * Checked against the filesystem rather than any flag a caller could set: a BIOS the
         * wizard itself would accept, in the folder the core boots from, plus a game, either a
         * ROMs folder already configured or the one this launch hands over. If placement failed,
         * setup runs and the user can fix it, which a skip flag would have hidden.
         *
         * Persisted once decided, matching finishSetup, so a working install is not put back into
         * setup by a later change to the folder.
         */
        private fun adoptPreparedSetup(context: Context, launchHasGame: Boolean) {
            if (setupComplete.value) return
            if (romsDirs.value.isEmpty() && !launchHasGame) return

            val prepared = biosAtStart(context).prepared(bios.value) ?: return

            android.util.Log.i("ARMSX2", "setup: a BIOS and a game are already in place, skipping the wizard")
            prepared.bios?.let { bios.value = it.absolutePath }
            prefs.edit(commit = true) {
                prepared.bios?.let { putString("bios", it.absolutePath) }
                putBoolean("setupComplete", true)
            }
            setupComplete.value = true
        }

        private fun biosAtStart(context: Context) = com.armsx2.ui.bios.BiosAtStart(internalBiosDir(context)) { file ->
            runCatching {
                NativeApp.getBiosInfoFromFd(ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY).detachFd())
            }.getOrNull()
        }

        fun finishSetup() {
            prefs.edit { putBoolean("setupComplete", true) }
            setupComplete.value = true
            setupEditorVisible.value = false
        }

        fun reopenSetup() {
            setupEditorVisible.value = true
        }

        /** The data root that NativeApp.initialize() was actually handed
         *  (captured in kickoffEmucoreInit). EmuFolders::DataRoot is pinned
         *  ONCE per process, so the setup wizard compares against this to know
         *  whether a storage-location change actually needs a process restart
         *  to take effect (it can't be hot-swapped while the process lives). */
        @Volatile private var lastInitDataRoot: String? = null
        fun currentInitDataRoot(): String? = lastInitDataRoot

        /** The player chose "use internal storage this time" when their data folder could not
         *  be reached at startup. Process-wide, so it lasts exactly until the next launch. */
        @Volatile var dataRootFallbackAccepted = false

        /** The chosen data folder that could not be reached at startup, while we wait for the
         *  player to retry or fall back; null otherwise. Drives the prompt in setContent. */
        val dataRootUnavailable = mutableStateOf<String?>(null)

        /**
         * Factory-reset every app SETTING and cold-restart.
         *
         * Wipes all preferences (settings, controls, hotkeys, touch layouts, per-game overrides,
         * library cache, recents, onboarding state) plus the on-disk settings layers that would
         * otherwise re-seed them — see [ConfigStore.purgeAllSettingsFiles], which is what stops
         * the reset being silently undone on the next launch.
         *
         * Deliberately does NOT delete content: games, BIOS, saves, memory cards, save states,
         * covers, texture packs and shaders all survive. Setup runs again afterwards because the
         * chosen data root is a preference; pointing it at the same folder restores everything.
         */
        fun resetAppToDefaults(context: Context) {
            // Files first — clearing prefs drops the data-root pref that locates them.
            runCatching { com.armsx2.config.ConfigStore.purgeAllSettingsFiles(context) }
            // ★ commit, not apply. restartApp calls Runtime.exit(0) immediately below, and
            // apply() only guarantees the in-memory update — its disk write is asynchronous and
            // an abrupt exit can beat it. A reset that survives the restart is the entire point.
            runCatching { prefs.edit().clear().commit() }
            restartApp(context)
        }

        /** Cold-restart the app so native re-runs initialize() with the newly
         *  chosen data root. Used after the user moves app data between Internal
         *  and SD in the setup wizard. */
        fun restartApp(context: Context) {
            // An exit the app chose is not a crash, even with a game running.
            runCatching { com.armsx2.bugreport.BugReport.clearCrashMarker() }
            val intent = context.packageManager.getLaunchIntentForPackage(context.packageName)
            if (intent != null) {
                intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_CLEAR_TASK)
                context.startActivity(intent)
            }
            Runtime.getRuntime().exit(0)
        }

        fun renderOpenGL() {
            NativeApp.renderOpenGL()
        }

        fun renderVulkan() {
            NativeApp.renderVulkan()
        }

        fun renderSoftware() {
            NativeApp.renderSoftware()
        }

        /** Resolved root that bundled APK assets (resources/, bios/) are
         *  copied to. This prefers a custom systemDir only when it resolves to
         *  a writable POSIX path; otherwise it falls back to app-private
         *  storage. Game folders are separate and accessed through SAF. */
        /** True if at least one configured ROMs folder is actually reachable right
         *  now. content:// folders need a live persisted SAF read permission;
         *  file:// (all-files build) needs the path readable. Android Auto Backup
         *  restores the folder URIs but NOT their permissions, so after a reinstall
         *  or device-restore the saved folders can be present yet unreadable — this
         *  is how launch detects that and re-runs setup instead of stranding the
         *  user in an empty, perpetually-scanning library. */
        fun romsAccessible(context: Context, romsDirs: List<String>): Boolean {
            if (romsDirs.isEmpty()) return false
            // content://: still hold the EXACT persisted SAF read grant (string-prefix
            // matching is unsafe — "…ROMs" prefixes "…ROMs2"). The all-files build can
            // ALSO reach a content:// folder by resolving it to a POSIX path under
            // MANAGE_EXTERNAL_STORAGE, so honor that too (checking the grant itself, not
            // raw canRead, so a temporarily-unmounted SD isn't misread as lost access).
            val persisted = runCatching { context.contentResolver.persistedUriPermissions }
                .getOrDefault(emptyList())
                .filter { it.isReadPermission }
                .map { it.uri.toString() }
                .toHashSet()
            val allFiles = Build.VERSION.SDK_INT >= Build.VERSION_CODES.R &&
                android.os.Environment.isExternalStorageManager()
            // R+ scoped storage: a /storage path is only TRULY readable with all-files.
            // File.canRead() FALSE-POSITIVES there — it returns true for a path whose
            // contents scoped storage then refuses to list — which silently defeated this
            // whole check after an Auto Backup restore (folder URI restored, permission not,
            // yet canRead said "fine" → no recovery → empty library). So on R+ trust the
            // all-files grant and never canRead; canRead is only meaningful on pre-R legacy.
            fun posixReadable(path: String?): Boolean {
                if (path == null) return false
                if (allFiles) return true
                return Build.VERSION.SDK_INT < Build.VERSION_CODES.R &&
                    runCatching { File(path).canRead() }.getOrDefault(false)
            }
            return romsDirs.any { raw ->
                when {
                    raw.startsWith("content:") ->
                        raw in persisted || (allFiles && resolveTreeUriToPosix(raw) != null)
                    raw.startsWith("file:") -> posixReadable(raw.toUri().path)
                    else -> posixReadable(raw)
                }
            }
        }

        fun assetCopyRoot(context: Context): String =
            lastInitDataRoot ?: resolveDataRoot(context)

        /** [assetCopyRoot] for callers without a Context to hand. Null only before the activity
         *  exists. */
        fun dataRootOrNull(): String? =
            lastInitDataRoot ?: instance?.applicationContext?.let(::resolveDataRoot)

        private fun internalDataRoot(context: Context): String =
            context.getExternalFilesDir(null)?.absolutePath ?: context.dataDir.absolutePath

        /** A systemDir saved as a SAF tree URI by an older build. On the Play build those can
         *  resolve to a folder the core was never able to write, so such installs have always
         *  run from app-private storage and must keep doing so without a prompt every launch. */
        private fun systemDirIsLegacyTreeUri(): Boolean =
            systemDir.value?.startsWith("content://") == true

        /**
         * Where the data root should be, deciding afresh. Only [kickoffEmucoreInit] should rely
         * on this directly: once it has pinned [lastInitDataRoot] — the folder the core was
         * handed — every caller gets that, so no screen can read or write a different folder
         * from the one the core is using.
         *
         * Deliberately does NOT probe a chosen SD card or custom folder. Whether it is reachable
         * is decided once, at startup, and an unreachable one is put to the player rather than
         * swapped for app-private storage behind their back.
         */
        private fun resolveDataRoot(context: Context): String {
            if (dataRootFallbackAccepted) return internalDataRoot(context)
            val chosen = systemDirPosix() ?: return internalDataRoot(context)
            if (systemDirIsLegacyTreeUri() && !validateSystemDirWritable(chosen))
                return internalDataRoot(context)
            return chosen
        }

        fun copyAssetAll(p_context: Context, srcPath: String) {
            copyAssetAll(p_context, srcPath, assetCopyRoot(p_context))
        }

        private fun copyAssetAll(p_context: Context, srcPath: String, rootDir: String) {
            val assetMgr = p_context.assets
            try {
                val destPath = rootDir + File.separator + srcPath
                assetMgr.list(srcPath)?.let {
                    if (it.isEmpty()) {
                        MainActivity.copyFile(p_context, srcPath, destPath)
                    } else {
                        val dir = File(destPath)
                        if (!dir.exists()) dir.mkdirs()
                        for (element in it) {
                            copyAssetAll(p_context, srcPath + File.separator + element, rootDir)
                        }
                    }
                }
            } catch (e: IOException) {
                android.util.Log.e("ARMSX2", "copyAssetAll failed: $srcPath -> $rootDir: ${e.message}")
            }
        }

        /**
         * Puts the APK's resources in the data folder for the core (fonts, fullscreenui, the controller
         * DB, at <data folder>/resources), copying only what is missing, and on a new install
         * of the app drops the GPU cache files older builds left (LegacyGpuCache). Off the main thread,
         * before the core starts.
         *
         * The GS shaders, the GameDB, our overrides and patches.zip are compiled into the core and not
         * copied: a file here is never replaced, so an updated app would keep its first version's. Older
         * builds rewrote their copies here on every update, and some phones then read the new files back
         * empty until a reboot. Those copies are left in place: the core ignores them, and an older
         * install sharing the data folder still reads them.
         */
        private fun ComponentActivity.prepareDataFolder() {
            val info = runCatching { packageManager.getPackageInfo(packageName, 0) }.getOrNull()
            val install = "$packageName ${BuildConfig.VERSION_CODE} ${BuildConfig.VERSION_NAME} ${info?.lastUpdateTime}"
            val root = assetCopyRoot(applicationContext)

            copyAssetAll(applicationContext, "resources")
            runCatching { com.armsx2.ui.memorycards.removeUnfinishedImport(File(root, "memcards")) }

            // The pictures in resources/ (the fullscreen UI's icons and backgrounds) are the core's,
            // not the player's: a .nomedia keeps them out of the phone's gallery. Only that folder:
            // screenshots and covers stay in the gallery. The folder is scanned once as the file goes
            // in, so pictures the gallery already listed leave it now rather than at its next scan.
            runCatching {
                val res = File(root, "resources")
                val nomedia = File(res, ".nomedia")
                if (res.isDirectory && !nomedia.exists() && nomedia.createNewFile()) {
                    android.media.MediaScannerConnection.scanFile(applicationContext, arrayOf(res.absolutePath), null, null)
                }
            }

            // On any new install of the app, drop what GPU caches from before the stamped format left
            // (LegacyGpuCache). The current caches stay: each carries the stamps of what it depends on and
            // discards itself on a mismatch, so a wipe here only made every game compile everything again
            // after every update, and took the game list and catalog caches with it. The marker lives in
            // the data root beside the caches, not in this package's preferences, and is written only
            // after every legacy file went, so a failed pass is retried on the next launch.
            runCatching {
                val cacheDir = File(root, "cache")
                val marker = File(cacheDir, ".install")
                val recorded = runCatching { marker.readText() }.getOrNull()
                if (recorded != install) {
                    val legacy = LegacyGpuCache.select(cacheDir.list()?.toList() ?: emptyList())
                    val gone = legacy.all { name -> File(cacheDir, name).let { !it.exists() || it.deleteRecursively() } }
                    if (gone && (cacheDir.isDirectory || cacheDir.mkdirs())) {
                        marker.writeText(install)
                        android.util.Log.i("ARMSX2", "New install ($install): removed ${legacy.size} pre-stamp GPU cache files")
                    } else {
                        android.util.Log.w("ARMSX2", "New install ($install): could not remove the pre-stamp GPU caches in ${cacheDir.path}")
                    }
                }
            }
        }

        private fun sameFilePath(a: File, b: File): Boolean {
            val ca = runCatching { a.canonicalFile }.getOrDefault(a.absoluteFile)
            val cb = runCatching { b.canonicalFile }.getOrDefault(b.absoluteFile)
            return ca == cb
        }

        private fun copyFileViaTemp(src: File, target: File): Boolean {
            if (sameFilePath(src, target))
                return target.exists() && target.length() > 0L
            if (!src.exists() || src.length() <= 0L)
                return false

            val parent = target.parentFile ?: return false
            if (!parent.exists() && !parent.mkdirs())
                return false

            val tmp = File(parent, ".${target.name}.migrate.tmp")
            if (tmp.exists())
                tmp.delete()

            return runCatching {
                src.copyTo(tmp, overwrite = true)
                if (tmp.length() <= 0L)
                    return@runCatching false
                if (target.exists() && !target.delete())
                    return@runCatching false
                val installed = tmp.renameTo(target) || runCatching {
                    tmp.copyTo(target, overwrite = true)
                    true
                }.getOrDefault(false)
                installed && target.exists() && target.length() > 0L
            }.getOrDefault(false).also {
                tmp.delete()
            }
        }

        fun getSupportedGLESVersion(context: Context): Double {
            val am = context.getSystemService(ACTIVITY_SERVICE) as ActivityManager
            val info = am.deviceConfigurationInfo
            return info.glEsVersion.toDouble()
        }

        fun isAndroidEmulator(): Boolean {
            return Build.MODEL.startsWith("sdk_")
        }
    }

    val swapDiscAction = registerForActivityResult(
        StartActivityForResult()
    ) { result: ActivityResult ->
        if (result.resultCode == RESULT_OK) {
            try {
                val intent = result.data
                val uri = intent?.dataString ?: ""
                if (uri.isNotEmpty()) swapDiscTo(uri)
            } catch (_: Exception) { }
        }
    }

    val bootDiscAction = registerForActivityResult(StartActivityForResult()) { result ->
        if (result.resultCode == RESULT_OK) result.data?.data?.let { uri ->
            println("@@ANDROID_BOOT_DISC@@")
            launchPickedGame(uri)
        }
    }

    private var folderRepair: Pair<Uri, GameLaunch>? = null
    private val repairFolderAction = registerForActivityResult(
        androidx.activity.result.contract.ActivityResultContracts.OpenDocumentTree()
    ) { picked ->
        val (original, request) = folderRepair ?: return@registerForActivityResult
        folderRepair = null
        if (picked == null) return@registerForActivityResult
        if (picked != original || original.toString() !in romsDirs.value) {
            showFolderError("boot.sameFolder", request)
        } else if (!LaunchFiles.keepFolder(this, picked)) {
            showFolderError("boot.folderFailed", request)
        } else {
            LibraryRefresh.request()
            retryGame(request)
        }
    }

    internal fun restoreGameFolder(tree: Uri, request: GameLaunch) {
        folderRepair = tree to request
        runCatching {
            // EXTRA_INITIAL_URI takes a document, while the saved permission names a tree.
            repairFolderAction.launch(DocumentsContract.buildDocumentUri(tree.authority!!, DocumentsContract.getTreeDocumentId(tree)))
        }.onFailure {
            folderRepair = null
            showFolderError("boot.folderFailed", request)
        }
    }

    internal fun retryGame(request: GameLaunch) {
        val game = request.game ?: return request.retry()
        val serial = game.serial
        if (serial.isNullOrBlank()) return request.retry()
        selectionJob?.cancel()
        selectionJob = lifecycleScope.launch {
            // A different disc can now occupy the old path. Never apply the previous game's
            // settings, memory cards or autosave to a different serial.
            val disc = game.discs.firstOrNull()?.let(com.armsx2.DiscIdentity::nativePath) ?: request.location
            val current = withContext(Dispatchers.IO) { externalGameInfo(disc)?.serial }
            selectionJob = null
            if (current != null && !current.equals(serial, true)) {
                LibraryRefresh.request()
                showFolderError("boot.changed")
            } else {
                request.retry()
            }
        }
    }

    private fun showFolderError(key: String, request: GameLaunch? = null) {
        val actions = request?.let { LaunchRecovery(FileProblem.Unavailable, it).actions }.orEmpty()
        BugReport.bootFailure = BootFailure(I18n.get(key), null, "", actions, canReport = false)
    }

    /**
     * The camera permission, asked for when a game starts an EyeToy without it (EyeToyCamera.wanted).
     * Nothing to do with the answer: the camera keeps trying to open while the game has it on, so
     * it comes up within a second of the permission being given.
     */
    val cameraPermissionAction = registerForActivityResult(RequestPermission()) { }

    init {
        instance = this
    }

    /** Latched on first kickoffEmucoreInit so a second call (e.g. after
     *  the user re-enters setup via the cog) is a no-op. Heavy init —
     *  asset copy, EmuFolders setup, JIT test prelude — must run once
     *  per process. */
    private var emucoreInitDone = false
    // Square's press opened a setting's description, so its release is swallowed too.
    private var squareOpenedInfo = false

    /** The instruction set extension this APK was compiled for that the CPU lacks, or null.
     *  The a11/a13/a15 APKs are built for ARMv8.2 with FP16 and DotProd; on a CPU without them
     *  the core dies with SIGILL, often minutes into a game. When this is non-null the core is
     *  never started and the app shows [CpuUnsupportedScreen] instead. */
    private val missingCpuFeature: String? by lazy {
        if (NativeApp.hasNoNativeBinary) null
        else runCatching { NativeApp.missingCpuFeature() }.getOrNull()
    }

    /** Latch for the debug-build auto-boot-to-BIOS path. Fires once per
     *  process from kickoffEmucoreInit's tail so JIT tests finish first,
     *  then runs startBios() with no game disc. Used for perfape baseline
     *  captures without manually tapping the BIOS card. */
    private var autoBootBiosFired = false

    private var dataRootWaitJob: Job? = null

    /** The chosen data folder was not writable at startup. An SD card can take a few seconds to
     *  mount after the device wakes or Android restarts the app, so keep checking for a while
     *  before asking the player what to do. */
    private fun waitForDataRoot(path: String) {
        if (dataRootWaitJob?.isActive == true) return
        dataRootWaitJob = lifecycleScope.launch {
            repeat(DATA_ROOT_WAIT_TRIES) {
                delay(DATA_ROOT_WAIT_STEP_MS)
                if (withContext(Dispatchers.IO) { validateSystemDirWritable(path) }) {
                    kickoffEmucoreInit()
                    return@launch
                }
            }
            android.util.Log.w("ARMSX2", "Data folder unreachable after waiting: $path")
            dataRootUnavailable.value = path
        }
    }

    /** Build-config flag for the auto-boot-to-BIOS path above. Flip to
     *  true (here, or move to BuildConfig via app/build.gradle.kts if a
     *  variant-level toggle is wanted) to drop straight into the BIOS
     *  shell on app launch — useful for perfape captures. */
    private val AUTO_BOOT_BIOS = false

    /**
     * Run the heavy one-shot emucore init (asset copy + EmuFolders +
     * SDL/HID setup + EE/VIF JIT-test prelude). MUST be called only
     * AFTER the user has finished the setup wizard so `MainActivityRuntime.systemDir`
     * resolves to the chosen path before `NativeApp.initializeOnce`
     * locks `EmuFolders::AppRoot` in for the rest of the process.
     *
     * Idempotent — guarded by emucoreInitDone. Safe to call from both
     * onCreate (returning user, setupComplete already true) and the
     * setContent LaunchedEffect (first-time user, setupComplete just
     * flipped).
     */
    private fun kickoffEmucoreInit() {
        if (emucoreInitDone || missingCpuFeature != null) return
        // A chosen SD card or custom folder must be reachable before the core is pointed at it.
        // If it is not, hold init rather than fall back: falling back is how saves "vanished",
        // since the core then ran from app-private storage with a fresh, empty set of cards.
        // Skipped once this process has pinned a root: a recreated activity must not second-guess
        // the folder the core is already using.
        val chosen = systemDirPosix()
        if (lastInitDataRoot == null && chosen != null && !systemDirIsLegacyTreeUri() &&
            !dataRootFallbackAccepted && !validateSystemDirWritable(chosen)
        ) {
            waitForDataRoot(chosen)
            return
        }
        emucoreInitDone = true
        // Pin the root native is about to be handed. NativeApp.initializeOnce reads this rather
        // than deciding again, every Kotlin caller of assetCopyRoot gets it from here on, and a
        // later storage change is detected against it to trigger a restart.
        lastInitDataRoot = lastInitDataRoot ?: resolveDataRoot(applicationContext)
        // Before the core starts and before any game can boot: if the last run died with a game
        // running, its emulog is still on disk and the next boot would truncate it.
        runCatching { lastInitDataRoot?.let { com.armsx2.bugreport.BugReport.onDataRootReady(it) } }

        // #9: one-time recovery for a fresh install that reuses an old data folder — restore
        // settings from the in-folder mirror, or seed from the folder's old PCSX2-Android.ini,
        // BEFORE the core loads/rewrites it. No-op (guarded) for anyone already on the new UI.
        runCatching { com.armsx2.config.ConfigStore.reconcileReusedFolder() }
        // A genuinely empty install gets capability-aware frame-queue defaults only
        // after reused-folder recovery had its chance. Capable handhelds start in
        // low-latency mode (queue 0); low-end devices retain the smoother queue 2.
        runCatching { com.armsx2.config.ConfigStore.seedFreshInstallDefaults(applicationContext) }
        runCatching { com.armsx2.config.ConfigStore.saveSetupChoices() }
        // One-time: existing capable devices also get the Low Latency default (matches fresh installs).
        runCatching { com.armsx2.config.ConfigStore.migrateLowLatencyOff(applicationContext) }
        runCatching { com.armsx2.config.ConfigStore.migrateIopThreadLag() }
        runCatching { com.armsx2.config.ConfigStore.migrateGameThreadChoices() }
        runCatching { com.armsx2.config.ConfigStore.migrateAchievementsToSettings() }
        // Steer the renderer's Auto resolution. Vulkan HW on Adreno (tile-memory framebuffer-fetch
        // fast path), on any device whose GL driver cannot read the render target in-tile (OpenGL then
        // flushes the tile on every self-referential draw), and on every Mali that malisx2 drives;
        // other Mali stays on OpenGL, its fast path. The verdict is computed natively, from the
        // driver-bug database and the Mali model table; here we only hand over the probed GL strings. Sets a native
        // flag GSUtil::GetPreferredRenderer reads before the GS starts, so an explicit GL/SW pick
        // still wins. Re-asserted each launch.
        runCatching {
            val gl = com.armsx2.GpuInfo.glStrings()
            kr.co.iefriends.pcsx2.NativeApp.setAutoRendererGpuStrings(gl.vendor, gl.renderer, gl.version)
        }
        // Whether there is a malisx2 to get for this GPU. The core pairs it with the driver the
        // open Vulkan device is on and posts the "get malisx2" OSD notice at game start. Same GL
        // probe as above, and re-asserted each launch like it.
        runCatching {
            kr.co.iefriends.pcsx2.NativeApp.setMaliSX2Offered(
                com.armsx2.CustomDriver.hasMaliSX2Release(com.armsx2.GpuInfo.rendererName()),
            )
        }

        // The shipped resources and the post-install GPU cache wipe are done by prepareDataFolder at the
        // start of the background block below, before the core starts. On the main thread they stalled the
        // first screen long enough on an SD card to trigger an ANR.

        // Keep the configured BIOS in app-private internal storage (NOT under a
        // custom/SD data root). The native core can't reliably open a BIOS off a
        // removable/SAF volume on Android 11+, so a data-root-on-SD setup failed VM
        // init and bounced back to the library. This also MIGRATES any BIOS an older
        // build moved onto the SD data root back to internal. No-op when no BIOS is
        // set or it's already internal; on copy failure we leave the pref untouched
        // so biosFolderPosix still points emucore at the old (working) location.
        bios.value?.takeIf { it.isNotEmpty() }?.let { current ->
            val src = File(current)
            val target = File(internalBiosDir(applicationContext).apply { mkdirs() }, src.name)
            if (!sameFilePath(target, src)) {
                val present = (target.exists() && target.length() > 0L) ||
                    copyFileViaTemp(src, target)
                if (present) {
                    bios.value = target.absolutePath
                    prefs.edit { putString("bios", target.absolutePath) }
                }
            } else if (target.exists() && target.length() > 0L) {
                bios.value = target.absolutePath
                prefs.edit { putString("bios", target.absolutePath) }
            }
        }

        // (BIOS data-root mirror runs in the background invoke{} block below — it's
        // cosmetic and must not block first paint / risk an ANR on slow SD cards.)

        invoke {
            prepareDataFolder()
            NativeApp.initializeOnce(applicationContext)
            nativeReady.value = true

            // Lightgun: read the pref and re-assert the USB device type. The ini is
            // authoritative, but this covers a first run that has no USB section yet.
            runCatching {
                com.armsx2.input.UsbDevices.load()
                com.armsx2.input.Lightgun.load()
                com.armsx2.input.UsbDevices.applyAtBoot()
            }
            // The Overlay tab's switch for the free-software notice at game start (#453).
            runCatching { NativeApp.setFreeSoftwareNotice(prefs.getBoolean("ui.freeSoftwareNotice", true)) }

            // Pin Filenames/BIOS to the file the setup wizard copied —
            // deferred to here because Host::SetBaseStringSettingValue
            // null-derefs when called before initializeOnce installs the
            // base settings layer. The onboarding flow only
            // persists to MainActivityRuntime.bios + Java prefs; the actual setSetting
            // happens here, AFTER the layer is installed AND
            // SetDefaultSettings has run (so default-empty doesn't
            // overwrite our pin).
            //
            // Without this pin emucore's LoadBIOS falls back to
            // FindBiosImage()'s alphabetical scan, ignoring the wizard's
            // selection — see armsx2_bios_filename_pin memo.
            bios.value?.let { biosPath ->
                val name = File(biosPath).name
                if (name.isNotEmpty()) {
                    NativeApp.setSetting("Filenames", "BIOS", "string", name)
                    NativeApp.commitSettings()
                }
            }
            // The arcade games' BIOS is never picked: each game starts with one it runs on (Arcade.forgetArcadeBiosPick).
            runCatching { com.armsx2.arcade.Arcade.forgetArcadeBiosPick() }

            // Mirror the canonical (app-private) BIOS into the user's data root at
            // <dataRoot>/bios so it's visible/backup-able next to cache/covers/etc.
            // COPY-ONLY (the emulator reads the app-private copy pinned above), so
            // it can never break boot. Runs here on the background init thread so it
            // never blocks first paint / risks an ANR on slow SD cards. The migration
            // block above (inline) has already populated internalBios. Skips dotfiles
            // and ".migrate.tmp" scratch leftovers so junk never lands in the mirror.
            runCatching {
                val rootPosix = systemDirPosix()
                if (!rootPosix.isNullOrEmpty()) {
                    val internalBios = internalBiosDir(applicationContext)
                    val mirrorDir = File(rootPosix, "bios")
                    if (mirrorDir.absolutePath != internalBios.absolutePath) {
                        mirrorDir.mkdirs()
                        internalBios.listFiles { f ->
                            f.isFile && !f.name.startsWith(".") && !f.name.endsWith(".migrate.tmp")
                        }?.forEach { f ->
                            val dst = File(mirrorDir, f.name)
                            if (!dst.exists() || dst.length() != f.length()) copyFileViaTemp(f, dst)
                        }
                    }
                }
            }

            // Set up JNI
            SDLControllerManager.nativeSetupJNI()
            SDLControllerManager.initialize()
            HIDDeviceManager(applicationContext)

            println("PCSX2_INIT")

            // Debug-build auto-boot to BIOS. Lets us drop straight into the
            // BIOS shell on app launch for perfape baseline captures —
            // skips tapping through the library. One-shot via latch so
            // re-entering Setup and back doesn't relaunch. Currently
            // gated off via AUTO_BOOT_BIOS — flip to true to re-enable.
            @Suppress("KotlinConstantConditions")
            if (AUTO_BOOT_BIOS && BuildConfig.DEBUG && !autoBootBiosFired &&
                eState.value == EmuState.STOPPED) {
                autoBootBiosFired = true
                startBios()
            }
        }
    }

    // ---- Turbo / rapid-fire ------------------------------------------------
    // While a turbo-flagged physical button is held, alternately press/release its
    // PS2 target at ~15 Hz on the main thread. Keyed by device and physical key so
    // multiple turbo buttons (and both players) autofire independently.
    private val turboHandler = android.os.Handler(android.os.Looper.getMainLooper())
    private val turboRunnables = HashMap<String, Runnable>()
    // What each firing owner presses (target, port, from a controller), for toggleTurbo.
    private val turboTargets = HashMap<String, Triple<Int, Int, Boolean>>()
    private fun cancelTurbo(owner: String) {
        turboRunnables.remove(owner)?.let { turboHandler.removeCallbacks(it) }
        turboTargets.remove(owner)
    }
    private fun turboMapKey(physicalCode: Int, port: Int) =
        (port.toLong() shl 32) or (physicalCode.toLong() and 0xffffffffL)

    // ---- Tap to hold (latch) -----------------------------------------------
    // #612, requested by bobo123g: the on-screen buttons have had "tap to hold" since they
    // existed, but physical buttons always followed the button exactly. A game that wants one
    // held while you work another control -- MGS2 holding R1 to aim -- is then unplayable for
    // anyone who cannot hold two controls at once.
    //
    // Modelled as a TRANSFORM on the event stream rather than a branch beside turbo: a tap
    // becomes a synthetic KeyDown, the next tap a synthetic KeyUp, and everything in between is
    // swallowed. Turbo then composes with it for free -- flag a button both and a tap toggles
    // autofire on and off, which is what a shmup wants.
    /**
     * The event to act on for a latch-flagged button, or null when there is nothing to do.
     *
     * Keyed on the PHYSICAL code for "is this a fresh press" (ACTION_DOWN auto-repeats while a
     * key is held, and each repeat would otherwise toggle) and on the TARGET for "is it latched",
     * so two physical buttons bound to the same PS2 button cannot desync.
     */
    private fun latchEdge(physKey: Long, type: KeyEventType, target: Int, port: Int, owner: String): KeyEventType? {
        if (type != KeyEventType.KeyDown) {
            // Releasing the physical button is exactly what a latch ignores.
            latchDown.remove(physKey)
            return null
        }
        if (!latchDown.add(physKey)) return null // auto-repeat, not a new press
        val tgtKey = turboMapKey(target, port)
        return if (latchHeld.remove(tgtKey) != null) KeyEventType.KeyUp
        else { latchHeld[tgtKey] = owner; KeyEventType.KeyDown }
    }

    private fun handleTurbo(physicalCode: Int, type: KeyEventType, target: Int, port: Int, key: String) {
        val fromController = !isVolumeKey(physicalCode)
        if (type == KeyEventType.KeyDown) {
            if (turboRunnables.containsKey(key)) return // already firing (auto-repeat DOWNs)
            var pressed = false
            val r = object : Runnable {
                override fun run() {
                    pressed = !pressed
                    sendKeyAction(if (pressed) KeyEventType.KeyDown else KeyEventType.KeyUp, target, port, fromController, owner = key)
                    turboHandler.postDelayed(this, 33L) // ~15 presses/sec (33ms on, 33ms off)
                }
            }
            turboRunnables[key] = r
            turboTargets[key] = Triple(target, port, fromController)
            turboHandler.post(r)
        } else {
            cancelTurbo(key)
            sendKeyAction(KeyEventType.KeyUp, target, port, fromController, owner = key) // guarantee released on let-go
        }
    }

    fun sendKeyAction(p_action: KeyEventType, p_keycode_in: Int, port: Int = 0, fromController: Boolean = true,
        pressure: Int? = null, owner: String, macroRange: Int? = null) {
        // Any physical gamepad key event implies the user is on a
        // controller — latch the on-screen touch controls hidden until a
        // screen press flips them back on. Idempotent. Not for the phone's own volume keys
        // ([fromController] false): they are how people add triggers to touch-only play, and
        // hiding the touch controls on every press left them nothing else to play with.
        if (fromController) com.armsx2.ui.touch.TouchControls.onControllerInputDetected(port)
        // D-pad as left analog stick: a physical d-pad press (arriving as a key,
        // not a HAT) drives the left stick instead of the digital d-pad. The
        // remapped code is >=110 so the analog-force branch below gives a
        // (near-)full deflection. HAT-style d-pads are folded into the stick in
        // dispatchStick instead. 19=Up 20=Down 21=Left 22=Right ->
        // 110=L_Up 112=L_Down 113=L_Left 111=L_Right.
        val p_keycode = if (ControllerMappings.dpadAsLeftStick()) {
            when (p_keycode_in) {
                19 -> 110; 20 -> 112; 21 -> 113; 22 -> 111; else -> p_keycode_in
            }
        } else p_keycode_in
        val range = when {
            pressure != null -> com.armsx2.input.UsbPadInput.pressureRange(pressure)
            p_keycode >= 110 -> (90f * 32766f / 100).toInt()
            else -> macroRange
        }
        com.armsx2.ui.touch.TouchControls.outputs.set(owner, port, p_keycode, p_action == KeyEventType.KeyDown, range)
    }

    /** Apply the user's Emulation Screen Orientation choice, resolved per-game (∘ global).
     *  0=Use Device Setting, 1=Landscape, 2=Portrait, 3=Auto-Rotate. SENSOR_* variants let
     *  the device still flip 180° within the locked axis. Called on launch, on change, at
     *  game boot (applyRendererPrefs) and on exit-to-library — emulationOwnsOrientation decides
     *  the tier: emulation gets the renderer rotation, the library/menus get the launcher one. */
    fun applyEmulationOrientation() {
        // Emulation (game OR BIOS) uses the renderer rotation, resolved per-game when there is a
        // game and global otherwise; the launcher/library uses its own app-level rotation
        // (AetherSX2-style split). Both share the 0/1/2/3 mapping below.
        val orientation = if (emulationOwnsOrientation)
            com.armsx2.config.ConfigStore.resolveForGame(currentGame.value?.settingsKey).output.orientation
        else
            com.armsx2.ui.theme.LauncherOrientationPreferences.mode.value
        val requested = when (orientation) {
            1 -> ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
            2 -> ActivityInfo.SCREEN_ORIENTATION_SENSOR_PORTRAIT
            3 -> ActivityInfo.SCREEN_ORIENTATION_FULL_SENSOR
            else -> ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED
        }
        // ★ Only ASSIGN when it actually changes. Writing requestedOrientation makes Android
        // re-evaluate orientation even when the value is identical, and with the default
        // SCREEN_ORIENTATION_UNSPECIFIED there is no lock to hold it — so a handheld device can
        // resolve portrait for one frame and snap back to landscape, producing TWO configuration
        // changes. Each one destroys and recreates the Vulkan swapchain and re-uploads every ImGui
        // resource, which freezes the PICTURE for seconds while the EE keeps running untouched.
        // Confirmed on a Retroid Pocket 6: two "finishDrawing of orientation change" from
        // WindowManager landing exactly on two "Creating a swap chain" (1080x1920 then 1920x1080).
        // This function is called from several paths (boot, settings edits, and a LaunchedEffect
        // keyed on the resolved settings tier), so redundant calls are normal and must be free.
        if (requestedOrientation != requested)
            requestedOrientation = requested
    }

    private fun applyEdgeToEdge() {
        enableEdgeToEdge(
            statusBarStyle = SystemBarStyle.auto(
                android.graphics.Color.TRANSPARENT,
                android.graphics.Color.TRANSPARENT,
            ),
            navigationBarStyle = SystemBarStyle.auto(
                LIGHT_NAVIGATION_BAR_SCRIM,
                DARK_NAVIGATION_BAR_SCRIM,
            ),
        )
    }

    private fun applySystemBarTheme(darkTheme: Boolean, showSystemBars: Boolean) {
        // Re-apply edge-to-edge along with icon appearance. Some Android versions
        // reset one half of this state when the app switches theme at runtime.
        applyEdgeToEdge()
        WindowCompat.setDecorFitsSystemWindows(window, false)
        WindowInsetsControllerCompat(window, window.decorView).apply {
            val useDarkIcons = !darkTheme
            isAppearanceLightStatusBars = useDarkIcons
            isAppearanceLightNavigationBars = useDarkIcons
            if (showSystemBars) show(WindowInsetsCompat.Type.systemBars())
            else hide(WindowInsetsCompat.Type.systemBars())
            systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        applyEdgeToEdge()
        super.onCreate(savedInstanceState)
        com.armsx2.navigation.UiNavigator.drawerOpen.value = false
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            window.isStatusBarContrastEnforced = false
            window.isNavigationBarContrastEnforced = false
        }
        // Local co-op: PS2 port 2 is enabled at GAME BOOT (applyRendererPrefs) when a
        // 2nd controller is already connected — NOT hot-plugged mid-game, which crashed
        // by rebuilding the live pad list. So PadRouter only ROUTES P2 input; it must
        // not trigger a runtime Pad::LoadConfig. (onPlayer2Joined left unset = no-op.)
        // Swallow back presses unconditionally. Compose BackHandlers (the
        // in-game overlay's submenu drill-down, the library's eventual
        // back-to-game escape, etc.) register at higher priority and
        // consume the event when they're appropriate; this low-priority
        // no-op catches anything they don't, so the system never falls
        // through to finish() on the activity. Same callback also stops
        // controller "B"/"Circle" buttons that the OS maps to KEYCODE_BACK
        // (Xbox/DualShock default) from killing the app.
        onBackPressedDispatcher.addCallback(this) {
            // #384: the system Back button / gesture opens the in-game menu (Nether/Eden-style) when
            // a game is running and neither the overlay nor the library is already up. Controller
            // B/Circle never reach here — dispatchKeyEvent maps + consumes them as the PS2 Circle
            // button first — so this fires only for the actual system back. Toggle in Hotkeys
            // (input.backOpensMenu, default on). When off / on the library / with the overlay already
            // up, it stays a pure stay-alive no-op so the system never falls through to finish().
            val inGame = eState.value == EmuState.RUNNING || eState.value == EmuState.PAUSED
            if (inGame &&
                !WindowImpl.overlayVisible.value &&
                !WindowImpl.showLibrary.value &&
                prefs.getBoolean("input.backOpensMenu", true)
            ) {
                com.armsx2.ui.InGameOverlay.open()
            }
        }
        prefs = applicationContext.getSharedPreferences("ARMSX2", MODE_PRIVATE)
        ControllerMappings.installRuntimeCacheInvalidation()
        com.armsx2.i18n.I18n.init(applicationContext)
        applyEmulationOrientation()
        com.armsx2.CoverArtStyle.load()
        com.armsx2.CoverSource.load()
        com.armsx2.GridLabels.load()
        com.armsx2.EnglishTitles.load()
        com.armsx2.CustomNames.load()
        com.armsx2.HiddenGames.load()
        com.armsx2.ArcadeOnly.load()
        com.armsx2.LibraryTitles.load()
        com.armsx2.LibraryRecentShelf.load()
        // Discord needs an Activity to launch its sign-in browser and has no other way to obtain
        // one. Handing it over costs nothing when the user has not opted in — start() returns
        // immediately unless the feature is enabled AND a token is stored.
        com.armsx2.DiscordPresence.attachActivity(this)
        com.armsx2.DiscordPresence.start()
        com.armsx2.LibraryView.load()
        com.armsx2.ui.UiScale.load()
        com.armsx2.ui.theme.ThemePreferences.load()
        com.armsx2.ui.theme.BootLogoPreferences.load()
        com.armsx2.BootIntro.load(this)
        com.armsx2.ui.ScreenPinning.load()
        AynClocks.load()
        TvMode.load()
        AynClocks.restoreLeftover()
        com.armsx2.ui.QuickMenuSide.load()
        com.armsx2.ui.theme.ToolbarPositionPreferences.load()
        com.armsx2.ui.theme.LibraryChromePreferences.load()
        com.armsx2.ui.theme.LauncherOrientationPreferences.load()
        com.armsx2.ui.theme.LibraryBackgroundColorPreferences.load()
        com.armsx2.LibraryMusic.load()
        com.armsx2.PauseMusic.load()
        com.armsx2.MenuSfx.load(applicationContext)
        com.armsx2.ControllerSkinStore.load(applicationContext)
        // Low-battery / high-temperature banners. Registers for the sticky battery broadcast, so
        // there is no polling; the toggle lives in App settings.
        com.armsx2.OverlayRepo.load()
        com.armsx2.CoverRegionIndex.load()
        // Only parses the 2.6MB GameDB when a non-default cover region is actually in use.
        if (com.armsx2.CoverRegionIndex.needsIndex())
            com.armsx2.CoverRegionIndex.ensureBuilt(applicationContext)
        // Second-display utility panel (Ayn Thor / Retroid dual screen). No-op with one display.
        com.armsx2.SecondScreen.load()
        runCatching { com.armsx2.Thermals.loadOsdEnabled(applicationContext) }
        com.armsx2.SecondScreenLayout.load()
        com.armsx2.SecondScreen.attach(applicationContext)
        com.armsx2.BatteryWatcher.load()
        com.armsx2.BatteryWatcher.start(applicationContext)
        startAutosaveIntervalJob()
        // Restore the saved rumble master toggle into the native gate (NativeApp.onPadRumble).
        NativeApp.sRumbleEnabled = ControllerMappings.rumbleEnabled()
        // Push the saved haptic strength + achievement-sound volume into their native gates before
        // any rumble or unlock sound can fire (both default to 1.0 = as authored until set here).
        ControllerMappings.syncHapticIntensity()
        ControllerMappings.syncRumbleFallback()
        com.armsx2.input.UsbRumble.loadTakeover()
        // Player-slot pins, so a controller the user assigned by hand is on its slot
        // before the first button press rather than after it.
        com.armsx2.input.PadRouter.loadPins()
        com.armsx2.ui.achievements.AchievementsViewModel.syncSoundVolume()
        // Seed the pad-router's multitap gate before any in-game input is dispatched, so
        // slot routing (2 vs 8 slots) is correct from the first controller event.
        com.armsx2.input.PadRouter.multitapEnabled = ControllerMappings.multitapEnabled()
        com.armsx2.input.UsbRumble.start(this)
        // #394: watch for controller unplug / re-enumeration so a departed pad frees its slot (see
        // inputDeviceListener). Registered until onDestroy so a sleep/wake remove is caught even
        // while the activity is paused.
        getSystemService(android.hardware.input.InputManager::class.java)
            ?.registerInputDeviceListener(inputDeviceListener, null)
        // The listener only reports changes from here on, and the activity can be recreated while
        // the process (and TouchControls' last answer) lives on, so ask again.
        com.armsx2.ui.touch.TouchControls.refreshGamepadConnected()
        setupComplete.value = prefs.getBoolean("setupComplete", false)
        systemDir.value = prefs.getString("systemDir", null)
        bios.value = biosAtStart(applicationContext).chosen(prefs.getString("bios", null))
        com.armsx2.ui.ps2.Ps2Mode.load()
        biosDir.value = prefs.getString("biosDir", null)
        // Load roms folders. New format: JSON array under "romsDirs" pref.
        // Legacy format: single string under "roms" pref (pre-multi-dir).
        // Migration path: read legacy if present, hoist into the list, keep
        // both keys in sync until the user re-confirms in setup. Once the
        // user adds/removes via the new picker the legacy key is dropped.
        romsDirs.value = run {
            val newJson = prefs.getString("romsDirs", null)
            if (newJson != null) {
                runCatching {
                    val arr = org.json.JSONArray(newJson)
                    List(arr.length()) { arr.getString(it) }
                }.getOrDefault(emptyList())
            } else {
                val legacy = prefs.getString("roms", null)
                if (legacy != null) listOf(legacy) else emptyList()
            }
        }
        romsDirsWithoutSubfolders.value =
            runCatching { prefs.getStringSet(KEY_ROMS_DIRS_WITHOUT_SUBFOLDERS, null)?.toSet() }.getOrNull().orEmpty()
        adoptPreparedSetup(applicationContext, launchHasGame = extractLaunchUri(intent) != null)
        // Setup recovery. Auto Backup can restore our prefs (incl. setupComplete + the
        // ROMs URIs) on reinstall, but SAF/all-files PERMISSIONS are never backed up — so
        // a restored setup can point at a folder we can no longer read, which would strand
        // the user in an empty library with the wizard skipped. Cached games can offer
        // folder repair when launched. Fall back to setup only without such an entry.
        // Only when there is a ROMs folder to lose: a launcher-prepared install has none (see
        // adoptPreparedSetup), and romsAccessible counts an empty list as lost.
        if (setupComplete.value && romsDirs.value.isNotEmpty() && !romsAccessible(this, romsDirs.value) &&
            com.armsx2.data.library.GameLibraryRepository(this).loadCached().games.none {
                LaunchFiles.libraryTree(it.uri, romsDirs.value) != null
            }
        ) {
            setupComplete.value = false
            setupRecoveryNeeded.value = true
        }
        // Renderer + upscale now live in the Settings tier (global ∘ per-game);
        // ConfigStore.loadGlobal() also one-time-seeds them from the legacy
        // "renderer"/"upscaleFloat" prefs. Read the global baseline for the
        // pre-launch UI; applyRendererPrefs re-resolves per-game at boot.
        com.armsx2.config.ConfigStore.loadGlobal().let { g0 ->
            renderer.value = g0.output.renderer
            upscale.value = g0.output.upscaleFloat
            // customDriverId/orientation now live in the Settings tier too (ConfigStore
            // one-time-seeds them from the legacy "customDriverId"/"ui.orientation" prefs).
            // Seed the pre-launch driver mirror from the global baseline; applyRendererPrefs
            // re-resolves per-game at boot.
            customDriverId.value = g0.output.customDriverId.takeIf { it.isNotBlank() }
        }
        surface.value = EmulationSurface(this)
        WindowCompat.setDecorFitsSystemWindows(window, false)
        window.statusBarColor = android.graphics.Color.TRANSPARENT
        window.navigationBarColor = android.graphics.Color.TRANSPARENT
        // Light is the only light theme; System follows the OS and every colour theme is dark.
        // Written as an else rather than one branch per mode so adding a hue can't silently
        // give it the wrong system-bar contrast.
        val startupTheme = com.armsx2.ui.theme.ThemePreferences.mode.value
        val initialLightSystemBars = when {
            // System AND Material You both defer light/dark to the OS, so the bars follow it too.
            startupTheme.followsSystemDarkMode ->
                resources.configuration.uiMode and Configuration.UI_MODE_NIGHT_MASK !=
                    Configuration.UI_MODE_NIGHT_YES
            startupTheme == com.armsx2.ui.theme.ThemeMode.Light -> true
            else -> false
        }
        WindowInsetsControllerCompat(window, window.decorView).let { controller ->
            controller.show(WindowInsetsCompat.Type.systemBars())
            controller.isAppearanceLightStatusBars = initialLightSystemBars
            controller.isAppearanceLightNavigationBars = initialLightSystemBars
            controller.systemBarsBehavior =
                WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
        ViewCompat.requestApplyInsets(window.decorView)

        // Sustained Performance Mode (API 24+): holds a steady, thermally-
        // sustainable clock instead of boost-then-throttle. GOOD for long sessions
        // on thermally-limited devices, but it CAPS the peak clock — which hurts
        // peak-hungry games (e.g. GoW2's VU1) that need max MHz in the moment. So
        // it's OPT-IN, default OFF (pref "ui.sustainedPerf"); most users want peak.
        if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.N &&
            prefs.getBoolean("ui.sustainedPerf", false)) {
            runCatching { window.setSustainedPerformanceMode(true) }
        }

        // ADPF CPU clock hint (experimental, default OFF): re-assert the saved state to native
        // before any game runs. Referencing NativeApp also loads the native lib (static init).
        runCatching { kr.co.iefriends.pcsx2.NativeApp.setAdpfEnabled(prefs.getBoolean("ui.adpf", false)) }

        // Arcade holds Compose state the first frame reads (its launch notice), and the emucore
        // init below reaches it first, from its own thread (forgetArcadeBiosPick). A state made on another
        // thread while a composition is running cannot be read by that composition, so it is made
        // here, on the main thread, before either of them starts.
        com.armsx2.arcade.Arcade.forgetArcadeBiosPick()

        // Defer asset copy + emucore init until setup is complete. On the
        // first-ever run, `systemDir` isn't picked yet at onCreate time —
        // so initializeOnce would resolve to the app-private fallback and
        // wedge `EmuFolders::AppRoot` there for the rest of the process,
        // even after the user finishes the wizard. Memcards then read
        // from the wrong dir on first boot ("scary empty cards"); next
        // app launch picks up the correct path from prefs and saves
        // re-appear. Gating on setupComplete avoids the misroute.
        //
        // Idempotent guard: kickoffEmucoreInit checks emucoreInitDone so
        // setupComplete flipping multiple times (re-entry via cog button
        // doesn't toggle it back to false, but be defensive) only fires
        // the heavy init once.
        if (setupComplete.value) {
            kickoffEmucoreInit()
        }
        // else: setContent's LaunchedEffect(setupComplete.value) below
        // calls kickoffEmucoreInit when the wizard finishes.

        val glVersion = getSupportedGLESVersion(this)

        if (glVersion < 3.1) {
            eState.value = EmuState.RENDER_UNSUPPORTED
            println("RENDER_UNSUPPORTED")
        }

        if (isAndroidEmulator()) {
            eState.value = EmuState.EMULATOR_UNSUPPORTED
            println("DEVICE_UNSUPPORTED")
        }
        handleExternalLaunchIntent(intent)
        setContent {
            com.armsx2.ui.theme.Armsx2Theme {
            val themedWindowBackground = androidx.compose.material3.MaterialTheme.colorScheme.background
            androidx.compose.runtime.SideEffect {
                window.setBackgroundDrawable(android.graphics.drawable.ColorDrawable(themedWindowBackground.toArgb()))
            }
            // Keep the library/menu immersive (nav bar hidden, swipe-transient) just like
            // in-game, so it doesn't sit on top of the toolbar. Bars stay visible only where
            // reliable system UI is genuinely needed: the setup wizard, the touch-layout
            // editor, and the unsupported-hardware error screens. (Previously `showLibrary`
            // and plain STOPPED forced the bar on for the whole library.)
            val showSystemBars = missingCpuFeature != null ||
                !setupComplete.value ||
                setupEditorVisible.value ||
                eState.value == EmuState.RENDER_UNSUPPORTED ||
                eState.value == EmuState.EMULATOR_UNSUPPORTED
            val themeMode = com.armsx2.ui.theme.ThemePreferences.mode.value
            val darkTheme = when {
                themeMode.followsSystemDarkMode -> androidx.compose.foundation.isSystemInDarkTheme()
                themeMode == com.armsx2.ui.theme.ThemeMode.Light -> false
                else -> true // every colour theme is a dark theme
            }
            androidx.compose.runtime.SideEffect {
                applySystemBarTheme(darkTheme = darkTheme, showSystemBars = showSystemBars)
            }
            // Auto-update-on-launch (github sideload flavor only, opt-in via the App-tab toggle,
            // default off). Renders nothing unless a newer GitHub release is found on boot, then
            // pops the update prompt. Play flavor's AutoUpdateGate is a no-op stub.
            if (com.armsx2.BuildConfig.IN_APP_UPDATER) {
                com.armsx2.update.AutoUpdateGate()
            }
            com.armsx2.arcade.ArcadeNotice()
            // First-time setup deferral: when the wizard finishes and
            // setupComplete flips to true, kick off the heavy emucore
            // init now that `MainActivityRuntime.systemDir` reflects the user's pick.
            // The kickoff helper is idempotent (emucoreInitDone latch),
            // so this firing AFTER an onCreate-time call (returning user
            // with setupComplete already true) is a no-op.
            androidx.compose.runtime.LaunchedEffect(setupComplete.value) {
                if (setupComplete.value) {
                    kickoffEmucoreInit()
                }
            }

            // One-time notice when setup was re-shown because a restored config
            // pointed at a folder we can no longer read (see the recovery check in
            // onCreate). Explains why the wizard reappeared.
            androidx.compose.runtime.LaunchedEffect(setupRecoveryNeeded.value) {
                if (setupRecoveryNeeded.value) {
                    android.widget.Toast.makeText(
                        applicationContext,
                        "Couldn't open your saved game folder. This can happen after reinstalling or restoring a backup. Please re-select it.",
                        android.widget.Toast.LENGTH_LONG,
                    ).show()
                    setupRecoveryNeeded.value = false
                }
            }

            androidx.compose.runtime.LaunchedEffect(
                setupComplete.value,
                nativeReady.value,
                pendingExternalLaunch.value,
                pendingLaunch.value,
            ) {
                launchPendingExternalGameIfReady()
            }

            // The driver offer after an app update, looked for once the library is up: not during
            // setup (its own driver page asks), and not on a launch straight into a game.
            androidx.compose.runtime.LaunchedEffect(
                setupComplete.value,
                setupEditorVisible.value,
                nativeReady.value,
                eState.value,
                pendingExternalLaunch.value,
            ) {
                if (setupComplete.value && !setupEditorVisible.value && nativeReady.value &&
                    eState.value == EmuState.STOPPED && pendingExternalLaunch.value == null &&
                    BugReport.bootFailure == null && selectionJob?.isActive != true
                ) {
                    com.armsx2.DriverUpdateOffer.lookOnce(applicationContext)
                }
            }

            // Setup wizard runs once. After it persists prefs and flips
            // setupComplete the main emulator UI takes over. Re-entering
            // setup requires clearing app data (or wiping the prefs key).
            val missingCpu = missingCpuFeature
            if (missingCpu != null) {
                CpuUnsupportedScreen(missingCpu)
            } else if (!setupComplete.value || setupEditorVisible.value) {
                com.armsx2.ui.onboarding.OnboardingScreen()
            } else if (setupComplete.value) {
                // The chosen data folder could not be reached at startup (see waitForDataRoot).
                // Back / Retry is the default: falling back is the choice that has to be made on
                // purpose, because saves made in app-private storage are not where the player's
                // real ones are.
                dataRootUnavailable.value?.let { path ->
                    com.armsx2.ui.common.ConfirmOverlay(
                        title = str("dataroot.unavailable.title"),
                        message = str("dataroot.unavailable.body").format(path),
                        confirmLabel = str("dataroot.unavailable.internal"),
                        dismissLabel = str("dataroot.unavailable.retry"),
                        idPrefix = "dataroot-unavailable",
                        onConfirm = {
                            dataRootUnavailable.value = null
                            dataRootFallbackAccepted = true
                            kickoffEmucoreInit()
                        },
                        onDismiss = {
                            dataRootUnavailable.value = null
                            kickoffEmucoreInit()
                        },
                    )
                }
                // A launch found an active memory card it could not read, and has a verified
                // backup to put back. The boot is held until this is answered — restoring after
                // the console has mounted the card would be overwritten by its cached directory.
                memoryCardRecovery.value.takeIf { it.isNotEmpty() }?.let { broken ->
                    val ctx = androidx.compose.ui.platform.LocalContext.current
                    val cardName = broken.first()
                    val newest = androidx.compose.runtime.remember(cardName) {
                        com.armsx2.MemoryCardBackup.list(ctx, cardName).firstOrNull { it.healthy }
                    }
                    com.armsx2.ui.common.ConfirmOverlay(
                        title = str("memcard.recovery.title"),
                        message = str("memcard.recovery.body")
                            .format(cardName, newest?.takenAtText.orEmpty()),
                        confirmLabel = str("memcard.recovery.restore"),
                        dismissLabel = str("memcard.recovery.ignore"),
                        idPrefix = "memcard-recovery",
                        onConfirm = {
                            val snap = newest
                            dismissMemoryCardRecovery(startAnyway = true)
                            invoke {
                                if (snap != null) {
                                    withContext(Dispatchers.IO) {
                                        com.armsx2.MemoryCardBackup.restore(ctx, snap)
                                    }
                                }
                                start()
                            }
                        },
                        onDismiss = {
                            dismissMemoryCardRecovery(startAnyway = true)
                            start()
                        },
                    )
                }
                // Per-game play-time tracking: count while RUNNING, accumulate on
                // pause / stop / background. Keyed on the serial too so the session
                // re-arms once currentGame resolves shortly after launch.
                androidx.compose.runtime.LaunchedEffect(eState.value, currentGame.value?.serial) {
                    if (eState.value == EmuState.RUNNING)
                        PlayTime.startSession(currentGame.value?.serial)
                    else
                        PlayTime.endSession()
                }
                // Capture achievement progress while the game is loaded. Only the achievements panel
                // used to do this, so the library showed nothing for anyone who never opened it. The
                // core cannot be asked about a game it has not loaded, so the numbers have to be
                // taken now: once shortly after the set resolves, then on a slow poll so a killed
                // process still leaves a recent figure behind, and once more on the way out of
                // RUNNING (pausing or quitting) to bank whatever was earned since.
                androidx.compose.runtime.LaunchedEffect(eState.value, currentGame.value?.serial) {
                    val serial = currentGame.value?.serial
                    if (eState.value != EmuState.RUNNING) {
                        // Still paused here, not yet shut down, so the set is still queryable.
                        withContext(Dispatchers.Default) { com.armsx2.AchievementsProgress.snapshot(serial) }
                        return@LaunchedEffect
                    }
                    // The set is not loaded at the instant the VM starts running; RA resolves it
                    // over the network a moment later. snapshot() no-ops until it is there.
                    delay(ACHIEVEMENT_SNAPSHOT_FIRST_MS)
                    while (true) {
                        withContext(Dispatchers.Default) { com.armsx2.AchievementsProgress.snapshot(serial) }
                        delay(ACHIEVEMENT_SNAPSHOT_POLL_MS)
                    }
                }
                // Drop the emulated-keyboard IME when the VM stops. Reactive off eState for the
                // same reason as the orientation effect below: three separate paths set STOPPED,
                // and a sink view left holding focus would keep the keyboard over the library.
                androidx.compose.runtime.LaunchedEffect(eState.value) {
                    if (eState.value == EmuState.STOPPED) {
                        SoftKeyboard.release(this@MainActivityRuntime)
                    }
                }
                // Library music follows the same signal from the other side: it plays only
                // with no VM up, and a booting game silences it. Driven off eState rather
                // than from the launch/stop call sites for the same reason as the effects
                // around it — several paths reach each state and one of them always gets
                // forgotten.
                // PS2 Mode, and its way out, play the BIOS's own music (Ps2Music) in the library's place.
                val ps2Music = com.armsx2.ui.ps2.Ps2Mode.active.value || com.armsx2.ui.ps2.Ps2Shutdown.running.value
                androidx.compose.runtime.LaunchedEffect(eState.value, com.armsx2.LibraryMusic.enabled.value, ps2Music) {
                    if (ps2Music) {
                        com.armsx2.LibraryMusic.stop(this@MainActivityRuntime)
                        return@LaunchedEffect
                    }
                    if (eState.value == EmuState.STOPPED) {
                        // RETRY, don't fire once. LibraryMusic defers to whatever is already
                        // playing, and on a cold boot that is OUR OWN splash: boot_intro.mp4
                        // carries an audio track and MainActivity is launched from the video's
                        // completion callback, so the stream is still tearing down when this
                        // first runs. A single attempt loses that race and never retries —
                        // eState stays STOPPED — which made music work only after a game had
                        // been launched and exited. Retrying rides out the handover while
                        // still leaving a genuinely-playing app (Spotify, a podcast) alone
                        // once the attempts run out.
                        // Poll for up to ~12s. On game EXIT the emulator's OWN Oboe/SPU2 stream can
                        // take several seconds to fully release; start() politely defers while
                        // AudioManager still reports audio active (so it never stomps Spotify/a
                        // podcast), so 6×700ms (~4.2s) wasn't long enough for that teardown and the
                        // music stayed silent until the user toggled it off/on. A longer, finer poll
                        // rides out the handover; a genuinely-playing third-party app just runs the
                        // poll out and is left alone.
                        // start() no longer waits on game streams, ours included (see
                        // LibraryMusic.otherMediaPlaying), so a game exit no longer holds it back;
                        // the poll now covers the splash video and the pause-menu track letting go.
                        repeat(24) {
                            com.armsx2.LibraryMusic.start(this@MainActivityRuntime)
                            if (com.armsx2.LibraryMusic.isPlaying()) return@LaunchedEffect
                            kotlinx.coroutines.delay(500)
                        }
                    } else {
                        com.armsx2.LibraryMusic.stop(this@MainActivityRuntime)
                    }
                }
                // In-game pause music: the mirror image of the above — it plays only while a
                // frontend surface covers a running game, and goes quiet the moment the game
                // resumes. Both the pause menu AND the in-game manager screens count, because
                // openInGameScreen() closes the menu as it opens Settings/Achievements/etc., and
                // sitting in those is exactly the long silence this exists to fill.
                //
                // Driven off the same states the overlay itself is drawn from rather than from
                // InGameOverlay.open()/close(), for the reason the comment above gives: many paths
                // reach each state (back button, menu button, hotkey, dismissInGameScreen, a boot
                // that force-closes the overlay) and hooking them individually always misses one.
                val pauseMenuUp = WindowImpl.overlayVisible.value || WindowImpl.inGameScreen.value != null
                // Whether a game ran since PS2 Mode's music last played for its menus.
                val ps2WasInGame = androidx.compose.runtime.remember { booleanArrayOf(false) }
                androidx.compose.runtime.LaunchedEffect(pauseMenuUp, com.armsx2.PauseMusic.enabled.value, ps2Music, eState.value) {
                    if (ps2Music) {
                        // PS2 Mode's in-game menu plays the BIOS's main theme; the game plays alone.
                        com.armsx2.PauseMusic.stop()
                        if (eState.value != EmuState.STOPPED) {
                            ps2WasInGame[0] = true
                            // It holds its place while the game plays, and goes on from there in the
                            // pause menu and after the game, rather than starting over each time.
                            if (pauseMenuUp) com.armsx2.ui.ps2.Ps2Music.play(com.armsx2.ui.ps2.Ps2Music.Theme.MENU)
                            else com.armsx2.ui.ps2.Ps2Music.hold()
                        } else if (ps2WasInGame[0]) {
                            // Back from the game to the Browser: the main theme goes on, as it played
                            // before the game (the scene behind the Browser starts it only as it draws).
                            ps2WasInGame[0] = false
                            com.armsx2.ui.ps2.Ps2Music.play(com.armsx2.ui.ps2.Ps2Music.Theme.MENU)
                        }
                        return@LaunchedEffect
                    }
                    if (pauseMenuUp) {
                        // start() plays immediately now (no active-audio deference — the game's own
                        // stream stays open-but-silent behind the overlay). A couple of light
                        // retries only cover a transient MediaPlayer prepare hiccup.
                        repeat(3) {
                            com.armsx2.PauseMusic.start(this@MainActivityRuntime)
                            if (com.armsx2.PauseMusic.isPlaying()) return@LaunchedEffect
                            kotlinx.coroutines.delay(250)
                        }
                    } else {
                        com.armsx2.PauseMusic.stop()
                    }
                }
                // Screen orientation follows whichever tier is live: a running game's per-game
                // rotation, the library's global one. Driven reactively off currentGame rather
                // than from each site that mutates it — THREE paths clear it (stop-to-library,
                // startBios, external-launch intent) and only stop-to-library re-applied, so a
                // per-game landscape lock leaked into the library and left the global setting
                // looking dead until the app was killed. Keyed on the same settingsKey
                // applyEmulationOrientation resolves with, so it re-fires exactly when the
                // resolved tier changes. The explicit calls elsewhere are kept: they fire on
                // the non-Compose paths (boot, settings edit) without waiting for recomposition.
                androidx.compose.runtime.LaunchedEffect(currentGame.value?.settingsKey) {
                    instance?.applyEmulationOrientation()
                }
                androidx.compose.runtime.LaunchedEffect(
                    eState.value, currentGame.value?.settingsKey, surface.value
                ) {
                    surface.value?.setGameActive(eState.value == EmuState.RUNNING)
                    com.armsx2.SecondScreen.setInGame(applicationContext, eState.value == EmuState.RUNNING || eState.value == EmuState.PAUSED)
                }
                WindowImpl.Window {
                    if (surface.value != null) {
                        // Keep focus on the SurfaceView while gameplay is active.
                        // Activity-level key dispatch no longer depends on Compose
                        // focus, but the surface still needs focus for IME/pointer
                        // interoperability and to keep frontend focus transitions
                        // deterministic.
                        //
                        // Keying only on surface.value (which is created once at
                        // onCreate and never reassigned) meant focus was grabbed
                        // a single time at startup and never again — so launching
                        // a game from the library left the surface un-focused on
                        // the STOPPED->RUNNING transition. Android's focus
                        // traversal then ate the first few physical face-button
                        // presses (A->confirm, B->back move focus in) before the
                        // surface finally took focus, which is why users had to
                        // mash Cross/Triangle a few times to "wake" the pad and
                        // Square (no traversal fallback) appeared totally dead.
                        // Re-key on eState + showLibrary so focus follows the
                        // launch transition; skip while an overlay is open (the
                        // effect below owns focus in that case).
                        androidx.compose.runtime.LaunchedEffect(
                            surface.value, eState.value, WindowImpl.showLibrary.value
                        ) {
                            if (eState.value == EmuState.RUNNING &&
                                !WindowImpl.showLibrary.value &&
                                !WindowImpl.overlayVisible.value
                            ) {
                                surface.value?.isFocusable = true
                                surface.value?.isFocusableInTouchMode = true
                                runCatching { focusRequester.requestFocus() }
                            }
                        }
                        // Controller menu nav: the embedded game SurfaceView holds
                        // Android-level focus, and while an embedded View has focus
                        // the D-pad bypasses Compose's focus system entirely (so the
                        // pause overlay can never receive it). When the overlay opens,
                        // drop the SurfaceView's View-level focusability + clear its
                        // focus so Android focus moves into the Compose tree and the
                        // overlay's requestFocus can take it. Restore it (and re-grab
                        // game input) when the overlay closes.
                        // The surface must release Android focus whenever the pad
                        // drives the frontend — either a Compose surface covers a
                        // running game (frontendCovers) OR no game is running at all
                        // (the root library + every manager/settings sub-screen). If
                        // the focusable surface kept focus at rest it would swallow
                        // the synthetic D-pad meant for those Compose screens.
                        val frontendOwnsFocus = WindowImpl.frontendCovers ||
                            eState.value != EmuState.RUNNING
                        androidx.compose.runtime.LaunchedEffect(frontendOwnsFocus) {
                            val sv = surface.value
                            if (frontendOwnsFocus) {
                                sv?.isFocusableInTouchMode = false
                                sv?.isFocusable = false
                                sv?.clearFocus()
                            } else {
                                sv?.isFocusable = true
                                sv?.isFocusableInTouchMode = true
                                if (eState.value == EmuState.RUNNING)
                                    runCatching { focusRequester.requestFocus() }
                                // Invariant: the pause overlay is the only thing
                                // that keeps the game paused from the UI. When it
                                // closes, make sure the VM is running again —
                                // several close paths (applying a controller/
                                // settings profile, swap disc) left it PAUSED with
                                // NO overlay shown, so the game looked "frozen"
                                // until the user re-opened the menu and hit Resume.
                                // Library manages its own run state; touch-layout
                                // edit mode is intentionally kept paused for a
                                // stable editing screen (it resumes on exit, see
                                // TouchControls.exitEditMode). No-op if running.
                                if (eState.value == EmuState.PAUSED &&
                                    !WindowImpl.showLibrary.value &&
                                    !com.armsx2.ui.touch.TouchControls.editMode.value
                                ) {
                                    resume()
                                }
                            }
                        }
                        // ★ The REAL stuck-resume backstop. The block above cannot serve as one:
                        // it sits in the `else` of LaunchedEffect(frontendOwnsFocus), and reaching
                        // that `else` requires frontendOwnsFocus == false, i.e. eState was already
                        // RUNNING — so its `if (eState == PAUSED)` can only fire in the sliver
                        // between composition and coroutine start, never in the state it was
                        // written for. Keyed on the actual stuck condition instead, and it RETRIES:
                        // the native resume() only acts when the VM is exactly Paused and there is
                        // no retry anywhere, so a resume issued a moment too early is simply lost.
                        val stuckPaused = !WindowImpl.frontendCovers &&
                            eState.value == EmuState.PAUSED &&
                            !WindowImpl.showLibrary.value &&
                            !com.armsx2.ui.touch.TouchControls.editMode.value &&
                            // A pause with nothing over it is not always a lost resume -- the
                            // second screen pauses on purpose and leaves the game visible.
                            !userHeldPause.value
                        androidx.compose.runtime.LaunchedEffect(stuckPaused) {
                            if (!stuckPaused) return@LaunchedEffect
                            // The normal close path posts its resume after a 220 ms dismiss
                            // animation, so let that win first; only then start nudging.
                            repeat(4) {
                                kotlinx.coroutines.delay(700)
                                if (eState.value != EmuState.PAUSED || WindowImpl.frontendCovers ||
                                    WindowImpl.showLibrary.value ||
                                    com.armsx2.ui.touch.TouchControls.editMode.value ||
                                    userHeldPause.value
                                ) return@LaunchedEffect
                                println("@@ANDROID_RESUME_RETRY@@ attempt=$it eState=${eState.value}")
                                resume()
                            }
                        }
                        AndroidView(factory = { surface.value!!.detachedFromParent() }, modifier = Modifier
                            // Drop the surface from the focus system while ANY
                            // Compose frontend surface (pause overlay, in-game
                            // manager/Save-Load screen, library) is open, or while
                            // no game is running, so it can't hold or steal focus
                            // away from that surface's controller nav.
                            .focusable(!frontendOwnsFocus)
                            .focusRequester(focusRequester)
                            .fillMaxSize()
                            .pointerInput(Unit) {
                                // In-game pausing moved OFF the surface-wide
                                // long-press: it fired on accidental presses in
                                // empty screen space. The pause overlay now opens
                                // via long-press on the invisible PAUSE hotspot
                                // widget between the DPad and face buttons (see
                                // TouchControlsOverlay.PauseWidget). Long-press
                                // here only toggles the toolbar when no game is
                                // up (games-list screen).
                                //
                                // onPress fires on every initial pointer down on
                                // the surface (events that don't land on a touch
                                // button — the buttons consume their own touches).
                                // Any such tap means the user is using the screen,
                                // so unlatch any controller-mode hide so the touch
                                // controls reappear. onPress doesn't consume the
                                // gesture; long-press detection continues to run.
                                detectTapGestures(
                                    onPress = {
                                        com.armsx2.ui.touch.TouchControls.onSurfaceTouched()
                                    },
                                    onLongPress = {
                                        if (eState.value != EmuState.RUNNING &&
                                            eState.value != EmuState.PAUSED) {
                                            WindowImpl.toolbarVisible.value = !WindowImpl.toolbarVisible.value
                                        }
                                    },
                                )
                            })
                    }

                    // Screens swapped: the second screen's panel, where the game was.
                    com.armsx2.SecondScreen.mainScreenPanel.value?.let { panel ->
                        androidx.compose.runtime.key(panel) {
                            AndroidView(factory = { panel.detachedFromParent() },
                                modifier = Modifier.fillMaxSize().background(androidx.compose.ui.graphics.Color.Black))
                        }
                    }

                    // TV mode drawing the game on the TV from here: black behind the controls and
                    // menus instead of the last frame, saying where the game went, as the remote
                    // screen does when the whole app is on the TV.
                    if (TvMode.active.value) {
                        Box(Modifier.fillMaxSize().background(androidx.compose.ui.graphics.Color.Black)) {
                            Column(
                                Modifier.align(Alignment.Center).padding(horizontal = 48.dp),
                                horizontalAlignment = Alignment.CenterHorizontally,
                            ) {
                                Text(com.armsx2.i18n.str("tvmode.onTv"), fontSize = 22.sp, color = androidx.compose.ui.graphics.Color.White,
                                    textAlign = androidx.compose.ui.text.style.TextAlign.Center)
                                Text(com.armsx2.i18n.str("tvmode.onTv.desc"), fontSize = 15.sp,
                                    color = androidx.compose.ui.graphics.Color.White.copy(alpha = 0.67f),
                                    textAlign = androidx.compose.ui.text.style.TextAlign.Center,
                                    modifier = Modifier.padding(top = 12.dp))
                            }
                        }
                    }

                    if (eState.value == EmuState.STOPPED || eState.value == EmuState.RENDER_UNSUPPORTED || eState.value == EmuState.EMULATOR_UNSUPPORTED) {
                        Box(Modifier
                            .fillMaxSize()
                            .background(Colors.surface.value)) {
                            if (eState.value == EmuState.EMULATOR_UNSUPPORTED) {
                                Box(Modifier.align(Alignment.Center)) {
                                    Column {
                                        Image(LineAwesomeIcons.Android, "",
                                            colorFilter = ColorFilter.tint(Colors.pasx2_blue),
                                            modifier = Modifier
                                                .size(150.dp)
                                                .align(Alignment.CenterHorizontally)
                                        )
                                        Text(
                                            "Android Emulator is not supported", fontSize = 22.sp, color = Colors.pasx2_blue,
                                            modifier = Modifier.align(Alignment.CenterHorizontally)
                                        )
                                        Text(
                                            "Please use a physical device", fontSize = 22.sp, color = Colors.pasx2_blue,
                                            modifier = Modifier.align(Alignment.CenterHorizontally)
                                        )
                                    }
                                }
                            } else {
                                // Games list — replaces the old runtime-test panel.
                                // The tests still run automatically on first composition
                                // (above); their results are now available via the bug
                                // toolbar button instead of taking up the main screen.
                                com.armsx2.navigation.AppNavigation()
                            }
                        }
                    }
                }
            }

            // THE modal host and THE on-screen keyboard host — exactly one of each, at the
            // Compose root, above every surface in either arm of the branch above.
            //
            // Both used to live inside WindowImpl.Window. That is one arm of an `if` whose other
            // arm is the setup wizard, so nothing hosted in there exists during setup at all —
            // and the wizard raises its own prompt. Hosting per-surface is the same mistake the
            // keyboard already made once, when it lived inside HomeScreen and vanished the
            // moment the user navigated to Settings (a sibling destination, so HomeScreen and
            // its host both unmounted). One level up from the last place it broke is not a
            // rule; the Compose root is.
            //
            // Keyboard AFTER the modal host, so a modal that hands text entry over to the
            // keyboard cannot draw on top of it. ScaledUi is reapplied because these are no
            // longer inside Window's copy of it, and an overlay that ignored the UI Size setting
            // while every screen behind it honoured it would read as a rendering bug.
            com.armsx2.ui.ScaledUi {
                androidx.compose.foundation.layout.Box(Modifier.fillMaxSize()) {
                    com.armsx2.ui.common.PadModalHost()
                    com.armsx2.ui.home.LibraryKeyboard.Overlay(this)
                }
            }

            // "<friend> is now online", over whatever is on screen.
            //
            // At the Compose root rather than inside the library's nav host, because in a game
            // the library is not composed at all — the same banner has to serve both. This
            // replaces the emulator OSD message that used to handle the in-game case: the OSD is
            // text only, so it could never show an avatar, and it looked nothing like the
            // library's version of the same event.
            androidx.compose.foundation.layout.Box(
                Modifier.fillMaxSize(),
                contentAlignment = Alignment.TopCenter,
            ) {
                androidx.compose.foundation.layout.Column(horizontalAlignment = Alignment.CenterHorizontally) {
                    com.armsx2.ui.friends.FriendOnlineBanner()
                    // Remote play: a friend joining or leaving as player 2, for the host.
                    com.armsx2.remoteplay.RemotePlayNoticeBanner()
                }
            }
            }
        }
    }

    /** In place of everything else when this APK needs instructions the CPU lacks. */
    @androidx.compose.runtime.Composable
    private fun CpuUnsupportedScreen(missing: String) {
        Box(Modifier
            .fillMaxSize()
            .background(Colors.surface.value)) {
            Column(Modifier
                .align(Alignment.Center)
                .padding(24.dp)) {
                Text(
                    str("cpu.unsupported.title"), fontSize = 22.sp, color = Colors.pasx2_blue,
                    modifier = Modifier.align(Alignment.CenterHorizontally)
                )
                Text(
                    str("cpu.unsupported.body").format(missing), fontSize = 16.sp, color = Colors.pasx2_blue,
                    modifier = Modifier.padding(top = 16.dp)
                )
            }
        }
    }

    private val buttonsByDevice = HotkeyDevices(com.armsx2.input.PadRouter::controllerOf)
    private fun buttons(deviceId: Int) = buttonsByDevice[deviceId]

    private fun startFastForwardHold(deviceId: Int, customKey: Int? = null) {
        val action = ControllerMappings.SysHotkey.FAST_FORWARD
        val mainKey = customKey ?: ControllerMappings.hotkeyCode(action)
        val modifier = if (customKey != null) null else ControllerMappings.hotkeyModCode(action)
            .takeUnless { it == KeyEvent.KEYCODE_UNKNOWN }
        val partners = if (modifier == null) emptySet<Int>()
            else buttonsByDevice.partners(deviceId, setOf(mainKey, modifier))
        speed.hold.start(mainKey, modifier, deviceId, partners)
        applySpeed()
    }

    private fun releaseFastForwardHold(key: Int, deviceId: Int) {
        if (speed.hold.release(key, deviceId)) applySpeed()
    }

    // Hold-BACK-to-exit (Dolphin-style) timer. Instance-scoped because
    // dispatchKeyEvent is an Activity method; the posted runnable is cancelled on
    // BACK release so it only fires on a genuine hold.
    private val backHoldHandler = android.os.Handler(android.os.Looper.getMainLooper())
    private var backHoldRunnable: Runnable? = null

    // Nintendo Joy-Cons report EVERY button (d-pad, face, SL/SR) as KEYCODE_UNKNOWN —
    // Android ships no key layout for vendor 0x057E, so the keyCode is always 0 and the
    // buttons differ ONLY by their raw scanCode (emulog-150 confirmed: 20+ distinct presses,
    // all code=0). Synthesise a stable, distinct keycode from the scanCode so each Joy-Con
    // button flows through the normal keyCode capture/dispatch path — bind it once in the
    // remap menu and it sticks. Gated to 0x057E so no other controller is affected; the
    // 0x10000 base sits far above any real Android keycode so it can never collide.
    private fun effectiveKeyCode(event: KeyEvent): Int {
        if (event.keyCode == KeyEvent.KEYCODE_UNKNOWN && event.scanCode != 0 &&
            InputDevice.getDevice(event.deviceId)?.vendorId == 0x057E) {
            return 0x10000 + event.scanCode
        }
        return event.keyCode
    }

    private fun dispatchSystemImeKeyEvent(event: KeyEvent): Boolean {
        val kc = event.keyCode
        val isController = event.isFromSource(InputDevice.SOURCE_GAMEPAD) ||
            event.isFromSource(InputDevice.SOURCE_JOYSTICK)
        if (kc != KeyEvent.KEYCODE_BACK && !isController) {
            return when (kc) {
                KeyEvent.KEYCODE_TAB, KeyEvent.KEYCODE_NAVIGATE_NEXT, KeyEvent.KEYCODE_NAVIGATE_PREVIOUS -> true
                // Alt+Up/Down are the field's Home/End; plain Up/Down would only move focus.
                KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN ->
                    if (event.isAltPressed) super.dispatchKeyEvent(event) else true
                else -> super.dispatchKeyEvent(event)
            }
        }
        if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) {
            when (kc) {
                KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_DPAD_CENTER ->
                    com.armsx2.ui.home.LibraryKeyboard.submit()
                KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BACK ->
                    com.armsx2.ui.home.LibraryKeyboard.close()
                KeyEvent.KEYCODE_BUTTON_X -> com.armsx2.ui.home.LibraryKeyboard.backspace()
            }
        }
        return true
    }

    /** The corrected copy [SonyPadLayout] made of the event being dispatched, so its own
     *  re-dispatch below is not corrected a second time. */
    private var sonyKeyInFlight: KeyEvent? = null
    private var sonyMotionInFlight: MotionEvent? = null

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        // A DualSense or DualShock 4 that Android delivers out of the standard layout (Bluetooth on
        // phones whose kernel lacks the PlayStation driver: Circle and R1 as Button C / Z, every
        // other face and shoulder button one place off) is put back first, so menus, binding,
        // hotkeys and the game all see Cross as Cross. No-op for every other controller.
        if (event !== sonyKeyInFlight) {
            val fixed = com.armsx2.input.SonyPadLayout.fixKey(event)
            if (fixed !== event) {
                sonyKeyInFlight = fixed
                try {
                    return com.armsx2.input.SonyPadLayout.dispatchFixed(fixed) { dispatchKeyEvent(it) }
                } finally { sonyKeyInFlight = null }
            }
        }
        // Before anything can consume it: whether the pad is driving the menus decides whether
        // selection highlights show at all.
        com.armsx2.ui.common.PadInput.onKey(event)
        // The library screensaver sees every key first: any input resets its clock, and the press
        // that wakes it goes no further, so it can't also start a game.
        if (com.armsx2.ui.home.LibraryScreensaver.onKey(event)) return true
        // Joy-Con buttons all arrive as KEYCODE_UNKNOWN (no Android key layout for 0x057E,
        // so keyCode is always 0 — emulog-150). Rewrite to a stable scanCode-derived keycode
        // ONCE here and re-dispatch, so EVERY downstream path — bind-capture, nav, AND the
        // in-game Compose binding lookup reached via super.dispatchKeyEvent — sees the same
        // real, matchable key. One seam beats patching each path; gated to 0x057E inside
        // effectiveKeyCode() so no other controller is touched. Re-entry is single (the
        // synthetic keycode is no longer UNKNOWN, so it doesn't rewrite again).
        val effKc = effectiveKeyCode(event)
        if (effKc != event.keyCode) {
            return dispatchKeyEvent(
                KeyEvent(
                    event.downTime, event.eventTime, event.action, effKc, event.repeatCount,
                    event.metaState, event.deviceId, event.scanCode, event.flags, event.source,
                ),
            )
        }
        // Controller-input diagnostic (ARMSX2_JOYCON): dump the device once + this key, ahead of
        // the menus below that take the pad, so the log shows every press.
        logControllerDeviceOnce(event.deviceId)
        logControllerKey(event)
        // Controller Preview (the Controls screen's, or PS2 Mode's): sample the press before PS2
        // Mode's menus or any nav/capture path can act on it, and while capture is on keep the
        // button from the menus. The system BACK key is left alone, and holding B hands the pad
        // back ([ControllerPreviewState]).
        if (ControllerPreviewState.active.value &&
            ControllerMappings.capturePadAction.value == null &&
            !ControllerMappings.padCapturing.value &&
            ControllerMappings.captureHotkey.value == null &&
            (event.isFromSource(InputDevice.SOURCE_GAMEPAD) ||
                event.isFromSource(InputDevice.SOURCE_JOYSTICK))
        ) {
            ControllerPreviewState.onKey(event, event.keyCode)
            if (ControllerPreviewState.captureInput.value && event.keyCode != KeyEvent.KEYCODE_BACK) return true
        }
        // PS2 Mode's menus take the pad while it is up and no game runs.
        if (com.armsx2.ui.ps2.Ps2Input.onKey(event)) return true
        val kc = event.keyCode
        val buttons = buttons(event.deviceId)
        val heldKeys = buttons.keys
        val trigger = kc == KeyEvent.KEYCODE_BUTTON_L2 || kc == KeyEvent.KEYCODE_BUTTON_R2
        val triggerRelease = trigger && event.action == KeyEvent.ACTION_UP &&
            buttons.triggerEdge(kc, axis = false, down = false)
        if (kc != KeyEvent.KEYCODE_UNKNOWN) {
            if (!trigger && event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) heldKeys.add(kc)
            if (event.action == KeyEvent.ACTION_UP && (!trigger || triggerRelease)) {
                heldKeys.remove(kc)
                releaseFastForwardHold(kc, event.deviceId)
            }
        }
        // The PS (or guide) button in a game opens and closes the quick menu, so a player on the couch
        // never needs the handheld. Unless the player bound it to a hotkey of their own, which keeps
        // doing what they chose, or mapped it to a PS2 button, or is binding a button right now.
        if (kc == KeyEvent.KEYCODE_BUTTON_MODE &&
            (eState.value == EmuState.RUNNING || eState.value == EmuState.PAUSED) &&
            ControllerMappings.captureHotkey.value == null &&
            ControllerMappings.capturePadAction.value == null &&
            !ControllerMappings.padCapturing.value &&
            !ControllerMappings.isHotkeyKeyOrModifier(kc) &&
            // Mapped to a PS2 button (Select, often): the game gets it, as before.
            ControllerMappings.targetForPhysical(kc, ControllerMappings.P1) == null &&
            ControllerMappings.targetForPhysical(kc, ControllerMappings.P2) == null
        ) {
            if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) InGameOverlay.toggle()
            return true
        }
        // On the TV, an unused PS press would fall back to Android's Home and leave ARMSX2 with the
        // TV still showing it. Kept inside the app.
        if (kc == KeyEvent.KEYCODE_BUTTON_MODE && TvMode.appOnTv &&
            ControllerMappings.captureHotkey.value == null && !ControllerMappings.isHotkeyKeyOrModifier(kc)
        ) return true
        // Track the active gamepad so PS2 rumble routes to its vibrator.
        if (event.isFromSource(InputDevice.SOURCE_GAMEPAD) ||
            event.isFromSource(InputDevice.SOURCE_JOYSTICK)) {
            NativeApp.sRumbleDeviceId = event.deviceId
        }
        // The release of a key whose press reached the pad reaches it too, even with the game paused or
        // a menu holding the controller, where the gameplay path below stands down. Otherwise a release
        // during a save or load pause, or while the pause menu is open, is dropped and the button stays
        // held in the game until pressed again. Only the pad hears it; the event goes on below unchanged.
        if (event.action == KeyEvent.ACTION_UP &&
            (eState.value != EmuState.RUNNING || controllerDrivesFrontend()) &&
            padHeldKey(event) in padHeldKeys
        ) {
            dispatchGameplayKey(event, releaseOnly = true)
        }
        // #254 Emulated USB keyboard. When a game runs with the USB HID keyboard
        // attached (Settings.usbKeyboard, e.g. EQOA / Konami-keyboard titles),
        // forward physical/Bluetooth keyboard key events to it. Gated so it only
        // fires for real keyboard-source keys while the game is front-and-centre —
        // NOT while (re)binding, and NOT while any menu/overlay is up (those need
        // normal D-pad/confirm nav). Only a mappable keyboard key is consumed;
        // everything else (and all gamepad buttons) falls through to the pad /
        // hotkey / nav handling below unchanged.
        if (forwardKeyToUsbKeyboard(event, kc)) {
            return true
        }
        // System-hotkey capture (from the Hotkeys tab). Handled here, not in
        // Compose, so it can capture KEYCODE_BACK and back-paddle keys (the back
        // dispatcher swallows those before they'd reach onPreviewKeyEvent).
        // Press one button to bind it; press a second while holding the first to
        // bind a combo (first = modifier, second = main key).
        val capturing = ControllerMappings.captureHotkey.value
        if (capturing != null) {
            if (kc != KeyEvent.KEYCODE_UNKNOWN) {
                val buf = ControllerMappings.captureKeys
                if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) {
                    if (buf.isEmpty()) {
                        // First button of this capture.
                        buf.add(kc)
                        ControllerMappings.captureFirstDownMs = event.eventTime
                    } else if (!buf.contains(kc) &&
                        event.eventTime - ControllerMappings.captureFirstDownMs >= COMBO_MIN_GAP_MS
                    ) {
                        // A distinct 2nd button pressed deliberately (held the first,
                        // then pressed this) → modifier combo. The time gate rejects a
                        // 2nd keycode fired ~instantly by one physical press (some pads
                        // emit two codes per button), which would otherwise block
                        // single-button binds entirely.
                        buf.add(kc)
                        ControllerMappings.bindHotkeyCombo(capturing, buf[0], buf[1])
                        ControllerMappings.endHotkeyCapture()
                    }
                } else if (event.action == KeyEvent.ACTION_UP) {
                    // Released before a second button arrived → single-button bind.
                    if (buf.size == 1 && buf.contains(kc)) {
                        if (ControllerMappings.requiresHotkeyChord(capturing)) {
                            buf.clear()
                        } else {
                            ControllerMappings.bindHotkey(capturing, buf[0])
                            ControllerMappings.endHotkeyCapture()
                        }
                    }
                }
            }
            return true // swallow down + up while capturing
        }
        // Pad-button capture (Controls screen): bind here — like the hotkey capture above —
        // instead of via Compose's onPreviewKeyEvent, because the bind prompt is no longer a
        // focus-stealing dialog (a Dialog window would swallow controller keys before Compose or
        // this handler saw them — the 2.6.0 "can't remap buttons" bug). Bind the first real key
        // press; swallow down+up so nav (B = exit, A = confirm) can't fire mid-capture.
        val padCapture = ControllerMappings.capturePadAction.value
        if (padCapture != null) {
            if (kc != KeyEvent.KEYCODE_UNKNOWN && event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) {
                padCapture(kc)
            }
            return true
        }
        // Pad-button capture (Pad tab): let every key fall through to Compose's
        // onPreviewKeyEvent so ANY button binds — without this the overlay nav
        // below eats B (exit), A (confirm), Y, D-pad and L1/R1 before they reach
        // the binder. Normal nav resumes the moment capture ends.
        if (ControllerMappings.padCapturing.value) {
            // The event is already scanCode-rewritten at the top (Joy-Con code=0 → synthetic),
            // so Compose's binder and the in-game lookup both see the same real key.
            return super.dispatchKeyEvent(event)
        }
        // A modal is up (PadModal). It owns the pad outright and swallows everything else.
        //
        // Placed HIGH on purpose — above the L1/R1 settings-tab flick and the hold-BACK-to-exit
        // block below, and far above the library cover grid — because those are precisely the
        // things that must not act behind a scrim. Making that a matter of PRECEDENCE kills the
        // whole class of "the tabs behind the prompt changed while it was up" bug structurally,
        // rather than adding a modal term to three separate blocks that then have to stay
        // correct independently as each one is edited.
        //
        // The on-screen keyboard is the one surface that outranks a modal: a modal with a text
        // field hands entry over to it, and it must keep input until it closes. Its own block
        // sits BELOW this one, so that exception has to be spelled out here. (The motion ladder
        // needs no such guard — see fireNavMove.)
        if (com.armsx2.ui.common.PadModals.visible &&
            !com.armsx2.ui.home.LibraryKeyboard.visible.value
        ) {
            // Except the phone's own volume keys, which are the system's with a modal up or not:
            // swallowing them left the volume stuck while any menu or prompt was open.
            if (isVolumeKey(kc)) return false
            val firstDown = event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0
            when (kc) {
                KeyEvent.KEYCODE_DPAD_UP -> if (firstDown) modalNavMove(0, -1)
                KeyEvent.KEYCODE_DPAD_DOWN -> if (firstDown) modalNavMove(0, 1)
                KeyEvent.KEYCODE_DPAD_LEFT -> if (firstDown) modalNavMove(-1, 0)
                KeyEvent.KEYCODE_DPAD_RIGHT -> if (firstDown) modalNavMove(1, 0)
                KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_DPAD_CENTER,
                KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER ->
                    if (firstDown) com.armsx2.ui.settings.SettingsControllerNav.confirm()
                KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BACK -> if (firstDown) {
                    com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.BACK)
                    com.armsx2.ui.common.PadModals.dismissTop()
                }
            }
            // Swallow EVERYTHING, not only what was handled. Face buttons and shoulders exist
            // ONLY on this path, so this is the sole place they can be absorbed — a stray Y or
            // L1 leaking past a modal lands on the screen behind it.
            return true
        }
        // Square on a highlighted setting opens its full description: the "i" beside a setting is
        // touch only, and the row itself shows three lines at most. Only when a setting row is
        // highlighted and has one, so Square keeps every other job (the library's game menu, the
        // pad in a game).
        if (kc == KeyEvent.KEYCODE_BUTTON_X && !com.armsx2.ui.settingshub.SettingsSearch.visible.value) {
            if (event.action == KeyEvent.ACTION_DOWN) {
                if (event.repeatCount > 0 && squareOpenedInfo) return true
                squareOpenedInfo = event.repeatCount == 0 && com.armsx2.ui.settings.SettingsControllerNav.openInfo()
                if (squareOpenedInfo) return true
            } else if (event.action == KeyEvent.ACTION_UP && squareOpenedInfo) {
                squareOpenedInfo = false
                return true
            }
        }
        // L1/R1 flick between settings tabs (as the old Refresh UI did). Handled here, not in
        // Compose, because a shoulder button never reaches a Composable — the overlay nav
        // further down consumes gamepad keys first (same reason the capture handlers above
        // live here). The hook is non-null ONLY while the settings screen is composed, so
        // in-game L1/R1 still goes to the pad untouched. Placed after the capture blocks so
        // binding a shoulder button still works.
        if (kc == KeyEvent.KEYCODE_BUTTON_L1 || kc == KeyEvent.KEYCODE_BUTTON_R1) {
            val cycleTab = com.armsx2.ui.settingshub.SettingsCategoryNav.cycle
            if (cycleTab != null) {
                if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0)
                    cycleTab(if (kc == KeyEvent.KEYCODE_BUTTON_L1) -1 else 1)
                // Swallow the UP too, so a stray shoulder release can't leak to the pad.
                return true
            }
        }
        // Hold the hardware/software BACK button to exit the app (Dolphin-style).
        // Scoped to IN-GAME with no overlay/menu up — where a short BACK press does
        // nothing today (it's swallowed) — so it can't disturb library/menu back
        // navigation. Behind a default-on pref. Handles BACK from ANY source
        // (handheld back buttons are often gamepad-sourced). Diagnostic log so a
        // device where it "does nothing" reveals whether BACK even arrives + the gate.
        if (kc == KeyEvent.KEYCODE_BACK) {
            // If the user bound BACK to a hotkey (e.g. Menu), that binding WINS — do
            // not hijack it for hold-to-exit. (Regression fix: hold-back consumed
            // BACK before the hotkey dispatch below, killing a BACK-bound Menu key.)
            val backBoundToHotkey =
                ControllerMappings.isHotkeyKeyOrModifier(KeyEvent.KEYCODE_BACK)
            val inGame = eState.value == EmuState.RUNNING &&
                !WindowImpl.overlayVisible.value && !WindowImpl.showLibrary.value
            if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0)
                println("@@ANDROID_HOLDBACK@@ back_down source=0x${Integer.toHexString(event.source)} inGame=$inGame backBound=$backBoundToHotkey pref=${prefs.getBoolean("ui.holdBackToExit", true)}")
            if (!backBoundToHotkey && inGame && prefs.getBoolean("ui.holdBackToExit", true)) {
                when (event.action) {
                    KeyEvent.ACTION_DOWN -> if (event.repeatCount == 0) {
                        backHoldRunnable?.let { backHoldHandler.removeCallbacks(it) }
                        val r = Runnable {
                            // Re-check state at fire time — the game may have been
                            // paused or an overlay opened during the hold.
                            if (eState.value == EmuState.RUNNING &&
                                !WindowImpl.overlayVisible.value &&
                                !WindowImpl.showLibrary.value
                            ) {
                                println("@@ANDROID_HOLDBACK@@ firing exitApp")
                                exitApp()
                            }
                            backHoldRunnable = null
                        }
                        backHoldRunnable = r
                        backHoldHandler.postDelayed(r, 700)
                    }
                    KeyEvent.ACTION_UP -> {
                        val shortPress = backHoldRunnable != null
                        backHoldRunnable?.let { backHoldHandler.removeCallbacks(it) }
                        backHoldRunnable = null
                        if (shortPress) {
                            com.armsx2.ui.emulation.EmulationMenuInputController.open()
                        }
                    }
                }
                return true
            }
        }
        // Pressure modifier (hold): while the bound button is down, pressure-capable
        // PS2 buttons report a soft press (see sendKeyAction / TouchControls). Consume
        // it so it's neither forwarded to the PS2 nor fired as a one-shot hotkey.
        // Single-button binding only (combos keep their normal hotkey behaviour).
        run {
            val pm = ControllerMappings.SysHotkey.PRESSURE_MOD
            if (ControllerMappings.matchesSingleHotkey(pm, kc)) {
                if (event.action == KeyEvent.ACTION_DOWN || event.action == KeyEvent.ACTION_UP) {
                    com.armsx2.ui.touch.TouchControls.outputs.modifier(
                        "pad${event.deviceId}:modifierKey$kc", event.action == KeyEvent.ACTION_DOWN,
                    )
                }
                return true
            }
        }
        // Controller search keyboard (library). While it's up it owns the pad —
        // directional input arrives via the motion path (fireNavMove, so the RP6 HAT
        // and the stick both work); here we take the face buttons: A presses the
        // highlighted key, X backspaces, B/Back closes. D-pad keys are handled too for
        // pads that report the D-pad as KEYCODE_DPAD_*. Placed before every other
        // frontend handler so nothing leaks to the grid behind it.
        if (com.armsx2.ui.home.LibraryKeyboard.visible.value) {
            if (isVolumeKey(kc)) return false
            if (com.armsx2.ui.home.LibraryKeyboard.useSystemIme.value) {
                return dispatchSystemImeKeyEvent(event)
            }
            if (event.action == KeyEvent.ACTION_DOWN) {
                when (kc) {
                    KeyEvent.KEYCODE_DPAD_UP -> com.armsx2.ui.home.LibraryKeyboard.move(0, -1)
                    KeyEvent.KEYCODE_DPAD_DOWN -> com.armsx2.ui.home.LibraryKeyboard.move(0, 1)
                    KeyEvent.KEYCODE_DPAD_LEFT -> com.armsx2.ui.home.LibraryKeyboard.move(-1, 0)
                    KeyEvent.KEYCODE_DPAD_RIGHT -> com.armsx2.ui.home.LibraryKeyboard.move(1, 0)
                    KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_DPAD_CENTER,
                    KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER ->
                        if (event.repeatCount == 0) com.armsx2.ui.home.LibraryKeyboard.press()
                    KeyEvent.KEYCODE_BUTTON_X ->
                        if (event.repeatCount == 0) com.armsx2.ui.home.LibraryKeyboard.backspace()
                    KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BACK, KeyEvent.KEYCODE_ESCAPE ->
                        if (event.repeatCount == 0) com.armsx2.ui.home.LibraryKeyboard.close()
                }
            }
            return true
        }
        // Settings search, result-browse mode (reached once the on-screen keyboard is dismissed
        // with Done — the keyboard block above owns input while it's up). D-pad moves the result
        // selection, A jumps to the setting, Y re-opens the keyboard, B closes. Owns the pad so
        // nothing leaks to the settings screen behind.
        if (com.armsx2.ui.settingshub.SettingsSearch.visible.value) {
            if (isVolumeKey(kc)) return false
            if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) {
                when (kc) {
                    KeyEvent.KEYCODE_DPAD_UP -> com.armsx2.ui.settingshub.SettingsSearch.move(-1)
                    KeyEvent.KEYCODE_DPAD_DOWN -> com.armsx2.ui.settingshub.SettingsSearch.move(1)
                    KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_DPAD_CENTER,
                    KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER ->
                        com.armsx2.ui.settingshub.SettingsSearch.activate()
                    KeyEvent.KEYCODE_BUTTON_Y ->
                        com.armsx2.ui.settingshub.SettingsSearch.reopenKeyboard()
                    KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BACK ->
                        com.armsx2.ui.settingshub.SettingsSearch.close()
                }
            }
            return true
        }
        // Shader-parameter editor. Owns the pad while it's up, ahead of the pause menu it
        // was opened from — otherwise the menu behind keeps the input and the editor is
        // read-only (which is exactly what shipped in vc1150). Placed AFTER the keyboard
        // block above on purpose: naming a preset hands input to LibraryKeyboard, and it
        // must keep it until it closes.
        if (com.armsx2.ui.common.ShaderParamsEditor.visible) {
            // The phone's volume keys stay the system's: the catch-all below swallowed them, so
            // the volume could not be changed while the editor was open.
            if (isVolumeKey(kc)) return false
            val editor = com.armsx2.ui.common.ShaderParamsEditor
            val down = event.action == KeyEvent.ACTION_DOWN
            when (kc) {
                // Repeats allowed on the adjust/move axes: holding a direction should walk
                // a 900-row list and sweep a 2000-step range, not step once per press.
                KeyEvent.KEYCODE_DPAD_UP -> { if (down) editor.move(0, -1); return true }
                KeyEvent.KEYCODE_DPAD_DOWN -> { if (down) editor.move(0, 1); return true }
                KeyEvent.KEYCODE_DPAD_LEFT -> { if (down) editor.move(-1, 0); return true }
                KeyEvent.KEYCODE_DPAD_RIGHT -> { if (down) editor.move(1, 0); return true }
                KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_DPAD_CENTER,
                KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> {
                    if (down && event.repeatCount == 0) editor.confirm()
                    return true
                }
                KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BACK -> {
                    if (down && event.repeatCount == 0) editor.back()
                    return true
                }
                // Swallow the rest: nothing behind this screen may act on a stray button.
                else -> return true
            }
        }
        if (WindowImpl.overlayVisible.value) {
            // Pause menu two-zone nav (EmulationMenuInputController): the left tab
            // column is walked with Up/Down (Right steps into the content pane); the
            // content pane's controls are SettingsControllerNav registry items that
            // move()/confirm() drive. L1/R1 cycle tabs from anywhere; Y jumps to the
            // All Settings; B backs out (content → tabs → resume). Edge-triggered.
            val emu = com.armsx2.ui.emulation.EmulationMenuInputController
            val down = event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0
            val handled = when (kc) {
                KeyEvent.KEYCODE_DPAD_LEFT -> { if (down) emu.move(-1, 0); true }
                KeyEvent.KEYCODE_DPAD_RIGHT -> { if (down) emu.move(1, 0); true }
                KeyEvent.KEYCODE_DPAD_UP -> { if (down) emu.move(0, -1); true }
                KeyEvent.KEYCODE_DPAD_DOWN -> { if (down) emu.move(0, 1); true }
                KeyEvent.KEYCODE_BUTTON_L1 -> { if (down) emu.tab(-1); true }
                KeyEvent.KEYCODE_BUTTON_R1 -> { if (down) emu.tab(1); true }
                KeyEvent.KEYCODE_BUTTON_Y -> { if (down) emu.openSettings(); true }
                KeyEvent.KEYCODE_BUTTON_A,
                KeyEvent.KEYCODE_DPAD_CENTER,
                KeyEvent.KEYCODE_ENTER,
                KeyEvent.KEYCODE_NUMPAD_ENTER -> { if (down) emu.confirm(); true }
                KeyEvent.KEYCODE_BUTTON_B,
                KeyEvent.KEYCODE_BACK -> { if (down) emu.back(); true }
                else -> false
            }
            if (handled) return true
        }
        // A quick save parks the VM during compression. Accept only its matching load
        // while parked, without enabling gameplay keys behind a menu or a user pause.
        if (eState.value == EmuState.PAUSED && quickStates.savingSlot != null &&
            !userHeldPause.value && !WindowImpl.frontendCovers && !com.armsx2.ui.ps2.Ps2InGame.open.value &&
            !com.armsx2.ui.touch.TouchControls.editMode.value &&
            event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0
        ) {
            val h = ControllerMappings.matchHotkey(kc, buttonsByDevice.heldWith(event.deviceId))
            val slot = when {
                h == ControllerMappings.SysHotkey.LOAD_STATE -> currentSaveSlot.value
                h != null && h in slotHotkeys && !ControllerMappings.isSaveSlotHotkey(h) ->
                    ControllerMappings.slotForHotkey(h)
                else -> -1
            }
            if (slot == quickStates.savingSlot) {
                if (trigger && !buttons.triggerEdge(kc, axis = false, down = true)) return true
                currentSaveSlot.value = slot
                quickState(slot, saving = false)
                return true
            }
        }
        // Android's own focus goes over the setup pages: they have no rows in the registry below, and the
        // library behind them must not get their keys.
        if (setupTakesPad()) {
            val key = com.armsx2.ui.onboarding.SetupKeys.keyFor(kc) ?: return true
            if (key == kc) return super.dispatchKeyEvent(event)
            super.dispatchKeyEvent(
                KeyEvent(
                    event.downTime, event.eventTime, event.action, key, event.repeatCount, event.metaState,
                    event.deviceId, event.scanCode, event.flags, event.source,
                ),
            )
            return true
        }
        if (controllerDrivesFrontend()) {
            // Library COVER grid/list/shelf gets the dedicated data-driven spatial
            // model (HomeInputController). It must yield when something is layered
            // ON TOP of the library — the nav drawer, an in-game manager screen, or
            // the pause overlay — so those own the pad instead of the grid behind.
            if (!WindowImpl.overlayVisible.value &&
                WindowImpl.inGameScreen.value == null &&
                !com.armsx2.navigation.UiNavigator.drawerOpen.value &&
                com.armsx2.ui.home.HomeInputController.active()
            ) {
                // Square button (or the Menu hotkey) opens the per-game MENU for the
                // highlighted cover — the controller equivalent of long-press, and the same
                // menu a touch user gets. It used to jump straight to that game's settings,
                // which is one of the menu's six rows; the other five had no controller route
                // at all while the menu was a bottom sheet.
                if (ControllerMappings.hotkeyFor(kc) == ControllerMappings.SysHotkey.MENU ||
                    kc == KeyEvent.KEYCODE_BUTTON_X
                ) {
                    if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0)
                        com.armsx2.ui.home.HomeInputController.openSelectedGameMenu()
                    return true
                }
                // #267: Y (Triangle) opens the library SEARCH — the requested
                // single-button access. While the panel is open Y is swallowed
                // (the panel owns nav; B closes it).
                if (kc == KeyEvent.KEYCODE_BUTTON_Y) return true
                // Shoulder buttons drive the touch-only toolbar toggles so the
                // whole library is controller-reachable: R1 cycles the view mode
                // (Grid → List → Shelf — "all 3 modes"), L1 cycles the sort order.
                if (kc == KeyEvent.KEYCODE_BUTTON_R1) {
                    if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0)
                        com.armsx2.ui.home.HomeInputController.cycleLayout()
                    return true
                }
                if (kc == KeyEvent.KEYCODE_BUTTON_L1) {
                    if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0)
                        com.armsx2.ui.home.HomeInputController.cycleSort()
                    return true
                }
                val handled = when (kc) {
                    KeyEvent.KEYCODE_DPAD_LEFT -> event.action != KeyEvent.ACTION_DOWN || run {
                        if (event.repeatCount == 0) {
                            val now = SystemClock.uptimeMillis()
                            if (!shouldSuppressUiNav(kc, fromAxis = false, now)) {
                                recordUiNav(kc, fromAxis = false)
                                com.armsx2.ui.home.HomeInputController.move(-1, 0)
                            }
                        }
                        true
                    }
                    KeyEvent.KEYCODE_DPAD_RIGHT -> event.action != KeyEvent.ACTION_DOWN || run {
                        if (event.repeatCount == 0) {
                            val now = SystemClock.uptimeMillis()
                            if (!shouldSuppressUiNav(kc, fromAxis = false, now)) {
                                recordUiNav(kc, fromAxis = false)
                                com.armsx2.ui.home.HomeInputController.move(1, 0)
                            }
                        }
                        true
                    }
                    KeyEvent.KEYCODE_DPAD_UP -> event.action != KeyEvent.ACTION_DOWN || run {
                        if (event.repeatCount == 0) {
                            val now = SystemClock.uptimeMillis()
                            if (!shouldSuppressUiNav(kc, fromAxis = false, now)) {
                                recordUiNav(kc, fromAxis = false)
                                com.armsx2.ui.home.HomeInputController.move(0, -1)
                            }
                        }
                        true
                    }
                    KeyEvent.KEYCODE_DPAD_DOWN -> event.action != KeyEvent.ACTION_DOWN || run {
                        if (event.repeatCount == 0) {
                            val now = SystemClock.uptimeMillis()
                            if (!shouldSuppressUiNav(kc, fromAxis = false, now)) {
                                recordUiNav(kc, fromAxis = false)
                                com.armsx2.ui.home.HomeInputController.move(0, 1)
                            }
                        }
                        true
                    }
                    KeyEvent.KEYCODE_BUTTON_A,
                    KeyEvent.KEYCODE_DPAD_CENTER,
                    KeyEvent.KEYCODE_ENTER,
                    KeyEvent.KEYCODE_NUMPAD_ENTER -> event.action != KeyEvent.ACTION_DOWN ||
                        com.armsx2.ui.home.HomeInputController.confirm()
                    KeyEvent.KEYCODE_BUTTON_B,
                    KeyEvent.KEYCODE_BACK -> event.action != KeyEvent.ACTION_DOWN ||
                        com.armsx2.ui.home.HomeInputController.back()
                    else -> false
                }
                if (handled) return true
            }
            // Everything else layered over/instead of the game — the nav drawer,
            // an in-game manager/Save-Load/settings screen, a library sub-screen,
            // and every root manager/settings screen — is driven through the manual
            // SettingsControllerNav REGISTRY, the exact model the memory-card dialog
            // and the settings rows already use. Compose's own focus system is NOT
            // usable here: the game view is an embedded SurfaceView, so the Compose
            // tree never reliably holds Android focus and synthetic D-pad keys go
            // nowhere. Instead every navigable control on these screens registers
            // itself via Modifier.controllerFocusable(id, onConfirm, onLeft, onRight)
            // (position tracked by onGloballyPositioned), and here we step the
            // registry directly: Up/Down move between rows, Left/Right adjust the
            // focused control's value (falling back to horizontal move when it has
            // no adjust action, e.g. the memcard's Slot 1 / Slot 2), A confirms, B
            // dismisses the topmost surface.
            val nav = com.armsx2.ui.settings.SettingsControllerNav
            when (kc) {
                KeyEvent.KEYCODE_DPAD_UP -> {
                    if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) nav.moveSpatial(0, -1)
                    return true
                }
                KeyEvent.KEYCODE_DPAD_DOWN -> {
                    if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) nav.moveSpatial(0, 1)
                    return true
                }
                KeyEvent.KEYCODE_DPAD_LEFT -> {
                    if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) {
                        if (!nav.adjust(-1)) nav.moveSpatial(-1, 0)
                    }
                    return true
                }
                KeyEvent.KEYCODE_DPAD_RIGHT -> {
                    if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) {
                        if (!nav.adjust(1)) nav.moveSpatial(1, 0)
                    }
                    return true
                }
                KeyEvent.KEYCODE_BUTTON_A,
                KeyEvent.KEYCODE_DPAD_CENTER,
                KeyEvent.KEYCODE_ENTER,
                KeyEvent.KEYCODE_NUMPAD_ENTER -> {
                    if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) nav.confirm()
                    return true
                }
                KeyEvent.KEYCODE_BUTTON_B,
                KeyEvent.KEYCODE_BACK -> {
                    if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) handleFrontendBack()
                    return true
                }
            }
        }
        // Runtime: bound system hotkeys. Caught here so back-button bindings work
        // (and aren't eaten by the back handler).
        if (eState.value == EmuState.RUNNING && !controllerDrivesFrontend()) {
            val down = event.action == KeyEvent.ACTION_DOWN
            if (trigger) {
                if (down && (event.repeatCount != 0 || !buttons.triggerEdge(kc, axis = false, down = true))) return true
                if (!down && !triggerRelease && padHeldKey(event) !in padHeldKeys) return true
            }
            val held = buttonsByDevice.heldWith(event.deviceId)
            val matchKeys = if (down) held else held + kc
            val matched = ControllerMappings.matchHotkey(kc, matchKeys)
            if (!down && matched != null && padHeldKey(event) in padHeldKeys)
                dispatchGameplayKey(event)
            // Two buttons bound to the pressure modifier stay the game's own; one button was taken above.
            if (matched != null && matched != ControllerMappings.SysHotkey.PRESSURE_MOD) {
                com.armsx2.input.hotkeyKeyEvent(matched, down, event.repeatCount, aim = { gyroActive.value = it }) {
                    runEdgeHotkey(matched, event.deviceId)
                }
                return true
            }
        }
        // Gameplay buttons take the shortest path after every higher-priority
        // frontend/capture/hotkey owner has declined them. This avoids routing
        // ABXY through View -> Compose -> onKeyEvent before the JNI pad write.
        if (dispatchGameplayKey(event)) return true
        return super.dispatchKeyEvent(event)
    }

    /** The physical keys (by device and keycode) whose press reached the emulated pad and whose release
     *  has not yet: that release must reach the pad too, whatever is on screen by then. */
    private val padHeldKeys: MutableSet<Long> = java.util.Collections.synchronizedSet(HashSet())

    private fun padHeldKey(event: KeyEvent): Long =
        (event.deviceId.toLong() shl 32) or (event.keyCode.toLong() and 0xffffffffL)

    private val usbPressureTargets = HashMap<Long, Pair<Int, Int>>()

    /** Continuous pressure has no key edge: never re-fire a hotkey, macro or menu action. */
    fun updateUsbButtonPressure(deviceId: Int, keyCode: Int) {
        if (eState.value != EmuState.RUNNING || controllerDrivesFrontend()) return
        val key = (deviceId.toLong() shl 32) or (keyCode.toLong() and 0xffffffffL)
        val (port, target) = usbPressureTargets[key] ?: return
        if (com.armsx2.input.PadRouter.portForDevice(deviceId) != port ||
            ControllerMappings.targetForPhysical(keyCode, port) != target ||
            ControllerMappings.isTurboTarget(target, port) || ControllerMappings.isLatchTarget(target, port) ||
            com.armsx2.ui.touch.TouchControls.macroForPhysicalCode(keyCode) != null
        ) return
        val pressure = com.armsx2.input.UsbPadInput.pressureFor(deviceId, keyCode) ?: return
        sendKeyAction(KeyEventType.KeyDown, target, port, pressure = pressure, owner = "pad$deviceId:key$keyCode")
    }

    /** Release one device on USB or Android disconnect, even while a menu owns dispatch. */
    fun releaseUsbPadInput(deviceId: Int) {
        buttonsByDevice.remove(deviceId)
        triggerAxisKeys.forgetDevice(deviceId)
        cancelFastForwardHold(deviceId)
        val prefix = "pad$deviceId:"
        usbPressureTargets.keys.removeAll { (it shr 32).toInt() == deviceId }
        padHeldKeys.removeAll { (it shr 32).toInt() == deviceId }
        latchDown.removeAll { (it shr 32).toInt() == deviceId }
        latchHeld.values.removeAll { it.startsWith(prefix) }
        turboRunnables.keys.filter { it.startsWith(prefix) }.forEach(::cancelTurbo)
        motionPrev.keys.removeAll { it.first == deviceId }
        if (stickDevice == deviceId) {
            lastPhysStickX.fill(0f)
            lastPhysStickY.fill(0f)
            stickDevice = null
            otherMotion.clear()
        }
        com.armsx2.ui.touch.TouchControls.releaseDevice(deviceId)
    }

    private fun resetPadInput() {
        turboRunnables.keys.toList().forEach(::cancelTurbo)
        motionPrev.clear()
        buttonsByDevice.clear()
        padHeldKeys.clear()
        usbPressureTargets.clear()
        lastPhysStickX.fill(0f)
        lastPhysStickY.fill(0f)
        stickDevice = null
        otherMotion.clear()
    }

    /** Route key edges through mappings and macros, including releases while a menu is open. */
    private fun dispatchGameplayKey(event: KeyEvent, releaseOnly: Boolean = false): Boolean {
        if (!releaseOnly && (eState.value != EmuState.RUNNING || controllerDrivesFrontend())) return false
        val type = when (event.action) {
            KeyEvent.ACTION_DOWN -> KeyEventType.KeyDown
            KeyEvent.ACTION_UP -> KeyEventType.KeyUp
            else -> return false
        }
        val physicalCode = event.keyCode
        val usbKey = padHeldKey(event)
        usbPressureTargets.remove(usbKey)
        if (physicalCode == KeyEvent.KEYCODE_UNKNOWN) return false
        if (type == KeyEventType.KeyDown) padHeldKeys.add(padHeldKey(event)) else padHeldKeys.remove(padHeldKey(event))

        // Local co-op routing and macro precedence exactly match the old Compose
        // onKeyEvent path; only the dispatch layer has changed.
        val port = com.armsx2.input.PadRouter.portForDevice(event.deviceId)
        val fromController = !isVolumeKey(physicalCode)
        com.armsx2.ui.touch.TouchControls.macroForPhysicalCode(physicalCode)?.let { macro ->
            com.armsx2.ui.touch.TouchControls.fireMacro(
                macro, "pad${event.deviceId}:key$physicalCode", type == KeyEventType.KeyDown,
            ) { code, pressed, owner, range ->
                sendKeyAction(
                    if (pressed) KeyEventType.KeyDown else KeyEventType.KeyUp,
                    code, port, fromController, owner = owner, macroRange = range,
                )
            }
            return true
        }

        val target = ControllerMappings.targetForPhysical(physicalCode, port) ?: return false
        // Pads that report a trigger both as an axis and as a key send KEYCODE_BUTTON_L2/R2
        // partway through the pull. The axis path already sends the bound control the
        // proportional travel (sendTrigger), and this key would write a full press over it: a
        // half-pulled trigger bound to a stick direction or a pressure button jumps to 100%
        // (#674). Once that pad's axis has moved, its trigger keys are consumed here without
        // touching the pad. Turbo and tap-to-hold targets keep the key, since they act on key
        // edges the axis path does not produce. See TriggerAxisKeys.
        if (physicalCode == KeyEvent.KEYCODE_BUTTON_L2 || physicalCode == KeyEvent.KEYCODE_BUTTON_R2) {
            if (triggerAxisKeys.drop(
                    event.deviceId,
                    left = physicalCode == KeyEvent.KEYCODE_BUTTON_L2,
                    down = type == KeyEventType.KeyDown,
                    repeat = event.repeatCount > 0,
                    needsKeyEdges = ControllerMappings.isTurboTarget(target, port) ||
                        ControllerMappings.isLatchTarget(target, port),
                )
            ) {
                return true
            }
        }
        return dispatchPadEdge(event.deviceId, physicalCode, target, type, port)
    }

    private fun dispatchPadEdge(deviceId: Int, physicalCode: Int, target: Int, type: KeyEventType, port: Int): Boolean {
        val usbKey = (deviceId.toLong() shl 32) or (physicalCode.toLong() and 0xffffffffL)
        val fromController = !isVolumeKey(physicalCode)
        // Tap to hold rewrites the edges before anything else sees them (#612); a swallowed event
        // is still consumed, or the key would fall through to the frontend.
        val latched = ControllerMappings.isLatchTarget(target, port)
        val physical = "pad$deviceId:key$physicalCode"
        val owner = if (latched) latchHeld[turboMapKey(target, port)] ?: physical else physical
        val edge = if (latched)
            latchEdge(usbKey, type, target, port, owner) ?: return true
        else type
        if (ControllerMappings.isTurboTarget(target, port)) {
            handleTurbo(physicalCode, edge, target, port, owner)
        } else {
            val pressure = if (!ControllerMappings.isLatchTarget(target, port))
                com.armsx2.input.UsbPadInput.pressureFor(deviceId, physicalCode) else null
            if (pressure != null && type == KeyEventType.KeyDown)
                usbPressureTargets[usbKey] = port to target
            sendKeyAction(edge, target, port, fromController, pressure, owner)
        }
        return true
    }

    /** The phone's own volume keys. Bindable as buttons, but not a controller. */
    private fun isVolumeKey(code: Int): Boolean =
        code == KeyEvent.KEYCODE_VOLUME_UP || code == KeyEvent.KEYCODE_VOLUME_DOWN ||
            code == KeyEvent.KEYCODE_VOLUME_MUTE

    /** #254: forward a hardware keyboard KeyEvent to the emulated USB keyboard.
     *  Returns true (event consumed) only when the game runs with the USB
     *  keyboard attached, the event comes from a real keyboard, no menu/overlay
     *  or binding capture is active, and the native side accepted the key (i.e.
     *  it mapped to a HID usage). Otherwise returns false so the event keeps
     *  flowing to the normal pad / hotkey / nav handling. */
    private fun forwardKeyToUsbKeyboard(event: KeyEvent, kc: Int): Boolean {
        if (!usbKeyboardActive) return false
        if (eState.value != EmuState.RUNNING) return false
        // Don't steal keys the frontend/menus need for navigation, or while
        // (re)binding a pad button / hotkey.
        if (controllerDrivesFrontend()) return false
        if (ControllerMappings.padCapturing.value ||
            ControllerMappings.captureHotkey.value != null) return false
        // Must be a real keyboard key. SOURCE_KEYBOARD is set for hardware/BT
        // keyboards; gamepad buttons (SOURCE_GAMEPAD) share some keyCodes (the
        // D-pad arrows) so require the keyboard source and reject anything that
        // also claims to be a gamepad/joystick, keeping pad input on its own path.
        if (!event.isFromSource(InputDevice.SOURCE_KEYBOARD)) return false
        if (event.isFromSource(InputDevice.SOURCE_GAMEPAD) ||
            event.isFromSource(InputDevice.SOURCE_JOYSTICK)) return false
        if (kc == KeyEvent.KEYCODE_UNKNOWN) return false
        // Never divert the system Back/Home keys into the emulated keyboard —
        // the user still needs Back to open the overlay / leave the game.
        if (kc == KeyEvent.KEYCODE_BACK || kc == KeyEvent.KEYCODE_HOME) return false
        val pressed = when (event.action) {
            KeyEvent.ACTION_DOWN -> true
            KeyEvent.ACTION_UP -> false
            else -> return false // MULTIPLE etc. — ignore
        }
        return runCatching {
            NativeApp.usbKeyboardKey(0, kc, pressed)
        }.getOrDefault(false)
    }

    /** Flip the runtime gyro enable (issue #337). Shared by the GYRO_TOGGLE hotkey and the
     *  edge-triggered (stick/combo) path. Only silences the sensor for this session — the
     *  user's Gyro Mode setting is untouched, so re-enabling restores their configured mode. */
    private fun toggleGyro() {
        val on = !gyroActive.value
        gyroActive.value = on
        hotkeyToast(if (on) "Gyro ON" else "Gyro OFF")
    }

    /** The PRESSURE_MOD_TOGGLE hotkey (#304): flips the soft-press modifier and leaves it, applied
     *  to buttons already held just as the hold binding does. */
    private fun togglePressureModifier() {
        val on = com.armsx2.ui.touch.TouchControls.outputs.toggleModifier()
        hotkeyToast(if (on) "Pressure modifier ON" else "Pressure modifier OFF")
    }

    /** The TURBO_TOGGLE hotkey: every turbo-flagged button plain, or rapid-fire again. */
    private fun toggleTurbo() {
        if (!ControllerMappings.hasTurboTargets()) {
            hotkeyToast("No turbo buttons. Turn Turbo on for a button in Button Mapping")
            return
        }
        val paused = !ControllerMappings.turboPaused
        ControllerMappings.turboPaused = paused
        if (paused) {
            // A button firing right now is let go here: with its flag off, its release may take a
            // path that knows nothing of the turbo (a trigger's axis). A key still held presses
            // again at its next repeat. A tap-to-hold one starts over, so its next tap holds.
            for (owner in turboRunnables.keys.toList()) {
                val firing = turboTargets[owner]
                cancelTurbo(owner)
                latchHeld.values.removeAll { it == owner }
                firing?.let { (target, port, fromController) ->
                    sendKeyAction(KeyEventType.KeyUp, target, port, fromController, owner = owner)
                }
            }
        }
        hotkeyToast(if (paused) "Turbo OFF" else "Turbo ON")
    }

    /** Re-zero the motion neutral. Routed through [gyroRecenterHook] because the sensor
     *  instance is owned by the touch overlay composable, not the runtime. No-op (with a
     *  toast either way) when no gyro session is live, so the binding never feels dead. */
    private fun recenterGyro() {
        val hook = gyroRecenterHook
        if (hook == null) {
            hotkeyToast("Motion not active")
            return
        }
        hook()
        hotkeyToast("Motion recentered")
    }

    fun toggleFastForward() {
        speed.toggle(SpeedHotkeys.Toggle.FAST)
        applySpeed()
        hotkeyToast(if (fastForwardToggleActive) "Fast Forward ON" else "Fast Forward OFF")
    }

    fun toggleSlowDown() {
        if (NativeApp.isHardcoreMode()) {
            hotkeyToast("Slow Down is disabled in RetroAchievements Hardcore mode")
            return
        }
        speed.toggle(SpeedHotkeys.Toggle.SLOW)
        applySpeed()
        hotkeyToast(if (speed.latched == SpeedHotkeys.Toggle.SLOW) "Slow Down ON (50%)" else "Slow Down OFF")
    }

    // Hotkey pop-up toasts (Fast-Forward, etc.). Android Toasts QUEUE, so toggling a
    // hotkey rapidly stacks a long backlog that blocks the screen — cancel the previous
    // one before showing the next so only the latest shows. Honors "ui.hotkeyToasts"
    // (default on) so they can be silenced entirely.
    private var lastHotkeyToast: android.widget.Toast? = null
    private fun hotkeyToast(text: String) {
        if (!prefs.getBoolean("ui.hotkeyToasts", true)) return
        lastHotkeyToast?.cancel()
        lastHotkeyToast = android.widget.Toast.makeText(this, text, android.widget.Toast.LENGTH_SHORT)
            .also { it.show() }
    }

    /** Quick save / load to the active slot — shared by the SAVE_STATE/LOAD_STATE
     *  hotkeys and the on-screen Save/Load State touch buttons. Runs off the UI thread. */
    /**
     * RetroAchievements hardcore forbids save states — enforced HERE so every entry point is
     * covered at once.
     *
     * The slot picker checked it, but these direct quick-save/load helpers did not, so anything
     * bypassing the picker (the second-display panel, the on-screen state buttons, the hotkeys)
     * could still load a state in hardcore — precisely the cheat the mode exists to prevent.
     */
    private fun blockedByHardcore(): Boolean {
        val hardcore = runCatching { NativeApp.isHardcoreMode() }.getOrDefault(false)
        if (hardcore) {
            runOnUiThread {
                com.armsx2.ui.WelcomeBanner.show(com.armsx2.i18n.I18n.get("savestate.error.hardcore"))
            }
        }
        return hardcore
    }

    fun saveState() = quickState(currentSaveSlot.value, saving = true)

    fun loadState(onLoaded: (() -> Unit)? = null) = quickState(currentSaveSlot.value, saving = false, onLoaded)

    // The pause menu passes the target displayed when the player pressed the action.
    // Recheck it on the worker before touching disk.
    fun quickStateFromMenu(
        slot: Int,
        rotate: Boolean,
        saving: Boolean,
        gameSlotPath: String,
        expectedPath: String?,
        expectedStamp: Long,
        expectedSize: Long,
        onLoaded: (() -> Unit)? = null,
    ) {
        quickState(slot, saving, onLoaded, allowRotation = rotate, explicitRotation = rotate,
            targetStillValid = {
                val currentPath = NativeApp.getGamePathSlot(slot)
                val file = if (rotate) latestQuickState()
                    else currentPath?.let { java.io.File(it) }?.takeIf { it.isFile }
                currentPath == gameSlotPath && file?.absolutePath == expectedPath &&
                    (file?.lastModified() ?: 0L) == expectedStamp &&
                    (file?.length() ?: 0L) == expectedSize
            })
    }

    /**
     * Saves to or loads from [slot] on a thread of its own, for the hotkeys, the on-screen and
     * second-screen buttons and the menu. One at a time, so a held hotkey cannot start a new save
     * or load on every key repeat.
     *
     * The core refuses both while the game is writing to its memory card, and for 300 frames after
     * (MemcardBusy), so that a state never holds a card half written. The countdown runs while the
     * game runs, so then this waits for the card and goes ahead, up to [QUICK_STATE_WAIT_MS]. Paused
     * (the menu), it cannot clear, so it says so. Any other failure says so too. [onLoaded] runs on
     * the main thread after a successful load. Check whether the game runs before each job starts,
     * since even a refused load can park it briefly.
     */
    private fun quickState(
        slot: Int,
        saving: Boolean,
        onLoaded: (() -> Unit)? = null,
        allowRotation: Boolean = true,
        explicitRotation: Boolean? = null,
        targetStillValid: (() -> Boolean)? = null,
    ) {
        val session = quickStateSession
        runOnUiThread {
            if (session !== quickStateSession || blockedByHardcore()) return@runOnUiThread
            quickStates.request(slot, saving) {
                runQuickState(slot, saving, onLoaded, session, explicitRotation ?: (allowRotation && rotateQuickStates.value), targetStillValid)
            }
        }
    }

    private fun runQuickState(slot: Int, saving: Boolean, onLoaded: (() -> Unit)?, session: Any,
                              rotate: Boolean, targetStillValid: (() -> Boolean)?) {
        fun current() = vmRunLoopActive && !vmStopInProgress && session === quickStateSession
        fun active() = current() && instance === this && !isFinishing &&
            lifecycle.currentState.isAtLeast(androidx.lifecycle.Lifecycle.State.RESUMED)
        if (!active() || blockedByHardcore()) {
            quickStates.finish(false)
            return
        }
        val running = eState.value == EmuState.RUNNING
        kotlin.concurrent.thread(name = "armsx2-quick-state") {
            var ok = false
            try {
                fun attempt() = current() && runCatching {
                    if (targetStillValid?.invoke() == false) return@runCatching false
                    when {
                        rotate && saving -> writeQuickHistory()
                        rotate -> latestQuickState()?.let { NativeApp.loadStateFromFile(it.absolutePath) == 1 } ?: false
                        saving -> NativeApp.saveStateToSlot(slot)
                        else -> NativeApp.loadStateFromSlot(slot)
                    }
                }.getOrDefault(false)
                fun cardBusy() = runCatching { NativeApp.isMemcardBusy() }.getOrDefault(false)
                ok = attempt()
                val deadline = SystemClock.uptimeMillis() + QUICK_STATE_WAIT_MS
                while (!ok && current() && running && cardBusy() && SystemClock.uptimeMillis() < deadline) {
                    Thread.sleep(100)
                    if (!cardBusy()) ok = attempt()
                }
                if (!ok) {
                    val key = when {
                        !cardBusy() -> if (saving) "savestate.error.save" else "savestate.error.load"
                        // Paused, a save is told to resume the game first. A load from the menu
                        // resumes it anyway once it is over, so "in a few seconds" is right for it.
                        running || !saving -> "savestate.error.memcardBusyLong"
                        else -> "savestate.error.memcardBusy"
                    }
                    val text = com.armsx2.i18n.I18n.get(key).let {
                        if (key == "savestate.error.load") com.armsx2.ui.saves.withStateLoadReason(it) else it
                    }
                    runOnUiThread { if (active()) com.armsx2.ui.WelcomeBanner.show(text) }
                }
            } finally {
                runOnUiThread { quickStates.finish(ok && current()) }
            }
            // Resume/dismiss only AFTER the load lands. The caller used to resume
            // immediately, which raced the async load (the menu resumed the VM before
            // the state was restored) — that's why "Load" appeared to do nothing.
            if (ok) runOnUiThread {
                if (current()) quickStateRevision.intValue++
                if (!saving && active()) onLoaded?.invoke()
            }
        }
    }

    /** Every per-slot save/load hotkey. */
    private val slotHotkeys: Set<ControllerMappings.SysHotkey> by lazy {
        ControllerMappings.SysHotkey.values()
            .filter { ControllerMappings.slotForHotkey(it) >= 0 }
            .toSet()
    }

    /** Save to or load from the slot named by [h], and make it the selected slot so the
     *  Quick Save/Load pair and the panel's slot readout agree with what just happened. */
    private fun fireSlotHotkey(h: ControllerMappings.SysHotkey) {
        val slot = ControllerMappings.slotForHotkey(h)
        if (slot < 0) return
        selectQuickSlot(slot)
        quickState(slot, saving = ControllerMappings.isSaveSlotHotkey(h), allowRotation = false)
    }

    private fun cycleSaveSlot(step: Int = 1) {
        cycleQuickSlot(step)
        val label = if (rotateQuickStates.value) com.armsx2.i18n.I18n.get("savestate.quick.rotate")
            else com.armsx2.i18n.I18n.get("savestate.quick.slot").format(currentSaveSlot.intValue + 1)
        android.widget.Toast.makeText(this, label, android.widget.Toast.LENGTH_SHORT).show()
    }

    private fun stepResolution(dir: Int) {
        val now = InGameOverlay.stepResolution(dir)
        val label = com.armsx2.i18n.I18n.get("hotkeys.resolution").format(now.toString().removeSuffix(".0") + "x")
        android.widget.Toast.makeText(this, label, android.widget.Toast.LENGTH_SHORT).show()
    }

    /** Cycle the panel through the refresh rates it supports AT THE CURRENT RESOLUTION, so the
     *  request never doubles as a resolution change (the same filter EmulationSurface applies to
     *  its frame-rate vote). Highest first, wrapping — one press on a 120Hz phone gives 120 → 90
     *  → 60 → 120.
     *
     *  While a window mode is set, EmulationSurface withdraws its automatic frame-rate hint.
     *
     *  Session-only, deliberately: it is a "right now, on this panel" control, and a persisted
     *  refresh override would follow the user onto a device whose modes don't match. */
    private var refreshModeIndex = -1
    /** The second-screen panel on or off: the same setting as App settings and the in-game menu. */
    private fun toggleSecondScreen() {
        val on = !com.armsx2.SecondScreen.enabled.value
        com.armsx2.SecondScreen.set(applicationContext, on)
        hotkeyToast(if (on) "Second screen ON" else "Second screen OFF")
    }

    private fun toggleSwapScreens() {
        val on = !com.armsx2.SecondScreen.swap.value
        if (com.armsx2.SecondScreen.setSwap(this, on, hotkey = true)) {
            hotkeyToast(com.armsx2.i18n.I18n.get(if (on) "secondScreen.swap.on" else "secondScreen.swap.off"))
        }
    }

    private fun cycleDisplayRefresh() {
        @Suppress("DEPRECATION")
        val disp = runCatching {
            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.R)
                display else windowManager.defaultDisplay
        }.getOrNull() ?: return
        val modes = disp.supportedModes
            .filter {
                it.physicalWidth == disp.mode.physicalWidth &&
                    it.physicalHeight == disp.mode.physicalHeight && it.refreshRate > 0f
            }
            // One entry per distinct rate — panels list several mode ids at the same Hz.
            .distinctBy { Math.round(it.refreshRate) }
            .sortedByDescending { it.refreshRate }
        if (modes.size < 2) {
            hotkeyToast("Only ${Math.round(disp.mode.refreshRate)} Hz available")
            return
        }
        // Start from whatever the panel is on now, not from index 0, so the first press
        // steps DOWN from the current rate instead of jumping to the top of the list.
        if (refreshModeIndex < 0)
            refreshModeIndex = modes.indexOfFirst { it.modeId == disp.mode.modeId }.coerceAtLeast(0)
        refreshModeIndex = (refreshModeIndex + 1) % modes.size
        val next = modes[refreshModeIndex]
        runCatching {
            window.attributes = window.attributes.apply { preferredDisplayModeId = next.modeId }
            surface.value?.applyFrameRatePreference()
        }
        hotkeyToast("Display ${Math.round(next.refreshRate)} Hz")
    }

    // Corrects the Samsung QHD on-screen-touch offset before the event is dispatched (a strict no-op
    // on every other device — see maybeCorrectTouchScale). ALWAYS returns super, so it can never
    // block or consume a tap.
    override fun dispatchTouchEvent(ev: MotionEvent): Boolean {
        // A touch hands the menus back from the pad, so selection highlights hide (PadInput).
        com.armsx2.ui.common.PadInput.onTouch(ev)
        if (com.armsx2.ui.home.LibraryScreensaver.onTouch(ev)) return true
        maybeCorrectTouchScale(ev)
        // Keeps the second and later fingers in place when raw and window coordinates differ.
        val event = com.armsx2.input.withMatchingPointerSpaces(ev, window.decorView)
        try {
            return super.dispatchTouchEvent(event)
        } finally {
            if (event !== ev) event.recycle()
        }
    }

    // Empirically-learned touch-coordinate extent (largest x/y ever delivered), plus the last window
    // size so a stale extent is dropped on resize. Drives maybeCorrectTouchScale — see there.
    private var touchPeakX = 0f
    private var touchPeakY = 0f
    private var lastDecorW = 0
    private var lastDecorH = 0

    // How far touches had reached when one first left the window, per window size (-1 = not
    // yet). The one question a tester's log could not answer is what opened the gate.
    private var escapePeakX = -1
    private var escapePeakY = -1

    // What logTouchScaleOnce last reported. It runs on every touch event, so it compares these
    // before building anything: formatting the line to find it unchanged cost a string on every
    // event of every session.
    private var loggedDecorW = -1
    private var loggedDecorH = -1
    private var loggedReported: Pair<Float, Float>? = null
    private var loggedEscaped = false
    private var loggedSx = Float.NaN
    private var loggedSy = Float.NaN

    /** One line per distinct touch-scale state. Turns "does it feel right" into a pasteable fact.
     *  [reported] is the digitizer as the device published it and [digitizer] as it was used,
     *  turned to the display when they differ. */
    private fun logTouchScaleOnce(
        decorW: Int,
        decorH: Int,
        reported: Pair<Float, Float>?,
        digitizer: Pair<Float, Float>?,
        escaped: Boolean,
        sx: Float,
        sy: Float,
    ) {
        if (decorW == loggedDecorW && decorH == loggedDecorH && reported == loggedReported &&
            escaped == loggedEscaped && sx == loggedSx && sy == loggedSy) return
        loggedDecorW = decorW; loggedDecorH = decorH; loggedReported = reported
        loggedEscaped = escaped; loggedSx = sx; loggedSy = sy

        fun size(p: Pair<Float, Float>) = "${p.first.toInt()}x${p.second.toInt()}"
        val line = buildString {
            append("window=${decorW}x$decorH digitizer=")
            append(reported?.let(::size) ?: "unavailable")
            if (digitizer != null && digitizer != reported) append(" (turned to ${size(digitizer)})")
            append(" escaped=$escaped")
            if (escaped) append(" reaching $escapePeakX,$escapePeakY")
            append(" applied=%.4f,%.4f".format(sx, sy))
        }
        android.util.Log.i("ARMSX2-Touch", line)
        // Testers send the emulog (Save Log), never logcat.
        runCatching { NativeApp.emulog("@@TOUCH@@ $line") }
    }

    /**
     * The digitizer's own extent, straight off the input device, or null.
     *
     * This is the one size in Android that is not derived from the window. A vendor "high
     * resolution mode" downscales the DISPLAY the app is laid out in; the touchscreen keeps
     * reporting in its physical space, and its InputDevice motion ranges describe that space.
     * Every display API (decorView, maximumWindowMetrics, getRealMetrics) reports the
     * downscaled size and so cannot see the discrepancy at all.
     *
     * Null when the device does not publish ranges, or publishes ones that are not a plausible
     * screen, in which case the learned fallback takes over.
     */
    private fun digitizerExtent(ev: MotionEvent): Pair<Float, Float>? = runCatching {
        val device = ev.device ?: return null
        val rx = device.getMotionRange(MotionEvent.AXIS_X, ev.source) ?: return null
        val ry = device.getMotionRange(MotionEvent.AXIS_Y, ev.source) ?: return null
        // Inclusive range: a 1920-wide digitizer reports 0..1919, so the count is max-min+1.
        // Without this the Odin read 1919x1079 against a 1920x1080 window and computed a scale
        // of 1.0005, which is harmless here only because it clamps, and would be quietly wrong
        // by a pixel on a device that does need correcting.
        val w = rx.max - rx.min + 1f
        val h = ry.max - ry.min + 1f
        if (w < 1f || h < 1f) return null
        w to h
    }.getOrNull()

    /** Un-scaled physical display size in the current rotation. Only a SEED for the touch-space
     *  estimate below, never trusted alone: Samsung's QHD game-downscale reports this DOWNSCALED too
     *  (observed 1080 at QHD+), so the observed touch extent is the ground truth. */
    @Suppress("DEPRECATION")
    private fun realPanelMetrics(): android.util.DisplayMetrics? = runCatching {
        val dm = android.util.DisplayMetrics()
        val disp = if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.R)
            display else windowManager.defaultDisplay
        disp?.getRealMetrics(dm)
        dm.takeIf { it.widthPixels > 0 && it.heightPixels > 0 }
    }.getOrNull()

    /**
     * [digitizer] turned to the display's current orientation.
     *
     * Android 13 publishes a touchscreen's motion ranges in the panel's own unrotated space
     * ("InputReader works in the un-rotated display coordinate space", TouchInputMapper), while
     * Android 14 onwards publishes them rotated to the display. A handheld built around a
     * portrait panel and held in landscape therefore reads 1080x1920 on 13 against a 1920x1080
     * window. The Odin 3 is on 15 and reads 1920x1080, which is why it could never show this.
     *
     * Taken as it came, that pairs the window's height with the panel's LONG side: a vertical
     * scale of 0.5625, and the horizontal 1.78 hidden by the clamp. Once the gate opened, every
     * touch landed at 56% of its height, so menus picked the row a couple above the finger and
     * the bottom 44% of the screen could not be touched at all (Odin 2 Mini on Android 13,
     * reported on ARMSX3 #132).
     *
     * A touchscreen covers the display it belongs to, so when one is landscape and the other
     * portrait the ranges are the unrotated ones, and turning them is the whole fix. Checked
     * against the display rather than the window, since a split-screen window can be portrait
     * on a landscape display; the display is only asked when the window already disagrees.
     */
    private fun orientedToDisplay(digitizer: Pair<Float, Float>, decorW: Int, decorH: Int): Pair<Float, Float> {
        if (digitizer.first == digitizer.second) return digitizer
        val digitizerLandscape = digitizer.first > digitizer.second
        if (digitizerLandscape == decorW > decorH) return digitizer
        val real = realPanelMetrics() ?: return digitizer.second to digitizer.first
        if (real.widthPixels == real.heightPixels) return digitizer
        return if (digitizerLandscape != real.widthPixels > real.heightPixels) digitizer.second to digitizer.first
        else digitizer
    }

    /**
     * Correct the touch offset on devices whose "high resolution mode" downscales the app.
     *
     * Reported on Samsung QHD+ (S24 Ultra, ≈1.33 scale) and on Honor's 1.5K mode (Magic6,
     * 2800x1264 vs a 2450x1106 window, ≈1.14). The window is laid out in the downscaled space
     * while the digitizer still delivers touch in the physical one, so on-screen controls sit
     * up-and-left of where the finger must press, the error growing with distance from the
     * origin. Standard resolution is a consistent single space and is unaffected.
     *
     * The digitizer's own extent is the ground truth, so the scale is exact from the first
     * event and needs no learning. Where the device publishes no usable ranges, fall back to
     * the old behaviour of learning the extent from where fingers actually reach.
     *
     * ## Why the learned version was not enough
     *
     * It engaged only once a touch had escaped the WINDOW, with the two axes gated
     * independently. At 33% that happens readily. At 14% almost nothing escapes: a control at
     * 80% across a 2450-wide window reports about 2200, which is offset by 275px and still
     * inside. So the gate never fired on that axis.
     *
     * That is why multi-touch failed while single touch looked fine (ARMSX3 #132, the same
     * function). Holding the left stick keeps x small and drives y large, so the y gate fires
     * and the x gate does not; the second finger then taps a face button whose x is never
     * corrected. A lone tap appears to work because it updates the peak on its own event
     * before the scale is computed, which a held finger prevents.
     *
     * Self-gating either way: on a device with no downscale the digitizer and the window
     * describe the same space, the scale is 1 and nothing is touched. That holds only once the
     * digitizer is turned to the display (see [orientedToDisplay]); Android 13 publishes it
     * unrotated, and on a portrait panel held in landscape the two spaces did not match.
     */
    private fun maybeCorrectTouchScale(ev: MotionEvent) {
        runCatching {
            val decorW = window.decorView.width
            val decorH = window.decorView.height
            if (decorW <= 0 || decorH <= 0) return
            val slop = 8f
            // Drop the learned extent when the window size changes (rotation, or Samsung's game-mode
            // resolution switch), so a stale peak from a previous mode can't mis-scale the new one.
            if (decorW != lastDecorW || decorH != lastDecorH) {
                touchPeakX = 0f; touchPeakY = 0f
                lastDecorW = decorW; lastDecorH = decorH
                escapePeakX = -1; escapePeakY = -1
            }
            // Grow the observed extent from THIS event's pointers (raw, before any correction),
            // capped at 2x the window so one spurious out-of-range sample can't over-shrink touch.
            val capX = decorW * 2f
            val capY = decorH * 2f
            for (i in 0 until ev.pointerCount) {
                if (ev.getX(i) > touchPeakX) touchPeakX = minOf(ev.getX(i), capX)
                if (ev.getY(i) > touchPeakY) touchPeakY = minOf(ev.getY(i), capY)
            }
            val reported = digitizerExtent(ev)
            val digitizer = reported?.let { orientedToDisplay(it, decorW, decorH) }

            // THE GATE: has a touch ever landed outside the window?
            //
            // A digitizer larger than the window is NOT on its own a reason to rescale. Android
            // normally maps touch into the window for you, and it does so in split screen, in
            // freeform, and under an `adb shell wm size` override. In all of those the digitizer
            // is legitimately bigger and the coordinates are already correct, so scaling them
            // again lands every touch short. Measured: a 720x1280 override on a 1080x1920 panel
            // reported scale 0.667 and would have moved every touch a third of the way to the
            // origin.
            //
            // A coordinate BEYOND the window is the one thing that cannot happen when the OS is
            // mapping touch for you, so it is the proof that it is not. Either axis is enough:
            // the downscale is a property of the display, not of one direction, which is what
            // the old per-axis gating got wrong.
            val escaped = touchPeakX > decorW + slop || touchPeakY > decorH + slop
            if (escaped && escapePeakX < 0) {
                escapePeakX = touchPeakX.toInt(); escapePeakY = touchPeakY.toInt()
            }

            var sx = 1f
            var sy = 1f

            if (escaped) {
                if (digitizer != null) {
                    // Exact, and known in full from the first escaping touch rather than
                    // converged towards over several.
                    val rx = decorW / digitizer.first
                    val ry = decorH / digitizer.second
                    // And only when it IS a downscale. A vendor resolution mode shrinks both
                    // axes by one factor (Samsung 0.75, Honor 0.875), and a window stopping short
                    // of a cutout skews that by a few percent. Axes further apart than that are
                    // two unrelated sizes, and scaling by them moves touch instead of correcting
                    // it: the Odin 2 Mini's unturned ranges gave 1.78 against 0.5625.
                    if (kotlin.math.abs(rx - ry) <= 0.05f) {
                        sx = rx.coerceIn(0.5f, 1f)
                        sy = ry.coerceIn(0.5f, 1f)
                    }
                } else {
                    // No usable ranges: fall back to the extent learned from the touches.
                    val real = realPanelMetrics()
                    val spaceW = maxOf(touchPeakX, (real?.widthPixels ?: 0).let { if (it > decorW) it.toFloat() else 0f })
                    val spaceH = maxOf(touchPeakY, (real?.heightPixels ?: 0).let { if (it > decorH) it.toFloat() else 0f })
                    sx = (decorW / maxOf(spaceW, decorW.toFloat())).coerceIn(0.5f, 1f)
                    sy = (decorH / maxOf(spaceH, decorH.toFloat())).coerceIn(0.5f, 1f)
                }
            }

            logTouchScaleOnce(decorW, decorH, reported, digitizer, escaped, sx, sy)

            if (sx != 1f || sy != 1f) {
                ev.transform(android.graphics.Matrix().apply { setScale(sx, sy) })
            }
        }
    }

    override fun dispatchGenericMotionEvent(ev: MotionEvent): Boolean {
        // The same pads' sticks and triggers, moved back to where a standard pad has them (their
        // analog triggers otherwise arrive on axes nothing reads as triggers). See dispatchKeyEvent.
        if (ev !== sonyMotionInFlight) {
            val fixed = com.armsx2.input.SonyPadLayout.fixMotion(ev)
            if (fixed !== ev) {
                sonyMotionInFlight = fixed
                try { return dispatchGenericMotionEvent(fixed) } finally { sonyMotionInFlight = null; fixed.recycle() }
            }
        }
        // Finish a gameplay trigger released in the menu before navigation consumes it.
        if (controllerDrivesFrontend() && buttons(ev.deviceId).triggers.isNotEmpty() &&
            (ev.isFromSource(InputDevice.SOURCE_JOYSTICK) || ev.isFromSource(InputDevice.SOURCE_GAMEPAD))) {
            for (left in booleanArrayOf(true, false)) {
                if (triggerKeyCode(left) !in buttons(ev.deviceId).triggers) continue
                val travel = triggerTravel(ev, left)
                if (travel >= 0f && travel <= TRIGGER_RELEASE_THRESHOLD)
                    sendTrigger(ev, left, com.armsx2.input.PadRouter.portForDevice(ev.deviceId), releaseOnly = true)
            }
        }
        com.armsx2.ui.common.PadInput.onMotion(ev)
        if (com.armsx2.ui.home.LibraryScreensaver.onMotion(ev)) return true
        // Controller-input diagnostic (ARMSX2_JOYCON): logged before ANY gate so it
        // captures the raw axes even mid-(re)bind and for SOURCE_DPAD-only events the
        // gameplay path would drop. Pure logging — no behaviour change.
        logControllerDeviceOnce(ev.deviceId)
        logControllerMotion(ev)
        // Live trigger readout for the Pad tab's pressure rows. Sampled HERE, ahead of every
        // gate below, because that tab is a settings screen: the gameplay path is gated on
        // EmuState.RUNNING and the frontend-nav path consumes the event, so neither would ever
        // feed the row. Pure observation — nothing is consumed, and the flag is only set while
        // those rows are on screen.
        if (ControllerMappings.triggerMonitorActive) noteTriggerLive(ev)
        // Controls-screen Preview: sample axes/sticks/triggers before the frontend-nav path
        // consumes the motion, and while capture is on keep the stick from scrolling the
        // settings list the diagram is being watched in.
        // Only a pad's: a stylus hovering or a mouse would otherwise become the controller shown.
        if (ControllerPreviewState.active.value &&
            ControllerMappings.capturePadAction.value == null &&
            !ControllerMappings.padCapturing.value &&
            ControllerMappings.captureHotkey.value == null &&
            (ev.isFromSource(InputDevice.SOURCE_GAMEPAD) ||
                ev.isFromSource(InputDevice.SOURCE_JOYSTICK))
        ) {
            notePreviewMotion(ev)
            if (ControllerPreviewState.captureInput.value) return true
        }
        // While (re)binding a pad button or a hotkey, the physical D-pad on many
        // handhelds (AYN Odin 3, RP6, etc.) arrives HERE as a HAT *axis*, never as
        // a key in dispatchKeyEvent — so the capture (which only listens for key
        // events) never saw it, and the HAT instead navigated the settings UI. When
        // a capture is armed, translate the HAT direction into a synthetic D-pad
        // KeyEvent and route it through dispatchKeyEvent (which reaches both the pad
        // capture in Compose and the hotkey capture in dispatchKeyEvent), and
        // consume the motion so nothing navigates.
        if (ControllerMappings.padCapturing.value || ControllerMappings.captureHotkey.value != null) {
            return handleCaptureMotion(ev)
        }
        captureHatX = 0
        captureHatY = 0
        if (captureHeldSynth.isNotEmpty()) {
            // Capture ended while a synthetic direction was still "held": no UP was
            // ever dispatched for it, so also purge it from heldKeys or a stale
            // direction would satisfy combo-modifier checks forever after.
            buttons(ev.deviceId).keys.removeAll(captureHeldSynth)
            captureHeldSynth.clear()
        }
        // Android makes direction keys of a stick or a HAT D-pad that nobody takes, and those move the focus.
        if (setupTakesPad()) return super.dispatchGenericMotionEvent(ev)
        if (controllerDrivesFrontend() && handleControllerUiMotion(ev)) {
            return true
        }
        if (eState.value == EmuState.RUNNING) {
            // Only true gamepad/joystick motion drives the PS2 pads. A DualSense's
            // touchpad/mouse node also emits generic motion (pointer AXIS_X/Y); reading
            // it as stick input injects garbage AND (via PadRouter) lets a non-pad node
            // grab a player slot — which pushed the real 2nd pad onto Player 1.
            if (!ev.isFromSource(InputDevice.SOURCE_JOYSTICK) &&
                !ev.isFromSource(InputDevice.SOURCE_GAMEPAD)) {
                return super.dispatchGenericMotionEvent(ev)
            }
            // Local co-op: which PS2 port this physical device drives (P1=0 / P2=1).
            // Stick mode + CUSTOM binds are read per-player; emits route to `port`.
            val port = com.armsx2.input.PadRouter.portForDevice(ev.deviceId)
            // SOURCE_TOUCHSCREEN motion events go through dispatchTouchEvent,
            // not here — generic motion is gamepad / mouse / stylus. A controller
            // that is actually being used latches the touch controls off; its
            // resting noise does not (see isDeliberateControllerMotion).
            if (isDeliberateControllerMotion(ev)) com.armsx2.ui.touch.TouchControls.onControllerInputDetected(port)
            // Analog sticks → analog (default) OR remapped to the D-pad / face
            // buttons (per ControllerMappings.{left,right}StickMode) — useful for
            // fighting games on analog-centric pads (e.g. left stick = D-pad).
            if (port == 0) {
                // Leave the previous device with just its own physical contribution.
                if (stickDevice != null && stickDevice != ev.deviceId && (gyroVecX != 0f || gyroVecY != 0f)) {
                    analogAccum.putAll(otherMotion)
                    emitCombinedSticks(0f, 0f)
                }
                lastPhysStickX.fill(0f)
                lastPhysStickY.fill(0f)
            }
            val lsAxes = leftStickAxes(ev.deviceId)
            dispatchStick(ev, ControllerMappings.leftStickMode(port),
                lsAxes.first, lsAxes.second,
                aXPos = 111, aXNeg = 113, aYPos = 112, aYNeg = 110, // L right/left, down/up
                leftStick = true, port = port)
            // Right-stick axes resolved per-device (Joy-Con RX/RY; RZ-as-trigger pads → RX/RY) — was
            // hard-coded Z/RZ, which read an RZ trigger as stick-Y on AYANEO Xbox-mode pads (#394).
            val rsAxes = rightStickAxes(ev.deviceId)
            dispatchStick(ev, ControllerMappings.rightStickMode(port),
                rsAxes.first, rsAxes.second,
                aXPos = 121, aXNeg = 123, aYPos = 122, aYNeg = 120, // R right/left, down/up
                leftStick = false, port = port)
            // Fire any ARMSX2 hotkey bound (Hotkeys tab) to a stick DIRECTION — lets an
            // unused stick trigger Quick Save/Load etc. The stick still drives the pad.
            fireStickHotkeys(ev)
            // D-pad: the physical HAT *and* any stick remapped to D-pad drive the
            // same four PAD buttons. Combine every source and write each direction
            // once — otherwise the centered HAT released the stick-as-D-pad press
            // on the very same motion event (last write wins), so a stick set to
            // D-pad never registered while face-button mapping (different codes)
            // worked fine.
            dispatchDpadCombined(ev, port)
            // Analog triggers (L2/R2). Xbox / DualShock / most modern pads report these as
            // 0..1 motion-axis values, not KEYCODE_BUTTON_L2/R2 key events, so the direct key
            // path never sees them. Which axes that means per device is triggerAxes' job.
            sendTrigger(ev, left = true, port = port)
            sendTrigger(ev, left = false, port = port)
            // Physical STICK DIRECTIONS bound to a PS2 control via the "(send)"
            // rows — e.g. R-Stick Down bound to send Square. The analog "(send)"
            // targets contribute to the merge layer like every other writer. A bound
            // direction no longer drives its own stick direction too (dispatchStick).
            dispatchStickDirBindings(ev, port)
            // Single write per analog code per event, merged across ALL writers.
            if (port == 0) {
                if (stickDevice == null) {
                    com.armsx2.ui.touch.TouchControls.outputs.release("gyro:")
                    motionPrev.remove(Pair<Int?, Int>(null, 0))
                }
                stickDevice = ev.deviceId
                otherMotion.clear()
                otherMotion.putAll(analogAccum)
                emitCombinedSticks()
            } else {
                flushAnalogAxes(port, ev.deviceId)
            }
            debugStickProbe(ev)
            return true
        }
        return super.dispatchGenericMotionEvent(ev)
    }

    // ---- Physical stick-direction → bound PS2 control ("(send)" rows) ------
    // The Pad tab's stick-target rows may be bound to ANY physical input; when the
    // physical side is a stick direction (reserved keycodes 1000-1007), keys never
    // fire for it in gameplay — this pass reads the axes each motion event and
    // drives the bound PS2 target: proportionally for an analog target (via the
    // merge layer), thresholded for a digital one (change-tracked per code so we
    // only write edges, like dispatchDpadCombined).
    /** Whether this physical stick direction is bound to a PS2 control in Button mapping. */
    private fun stickDirBound(left: Boolean, dir: ControllerMappings.StickDir, port: Int): Boolean =
        ControllerMappings.targetForPhysical(ControllerMappings.stickHotkeyKeyCode(left, dir), port) != null

    private fun dispatchStickDirBindings(ev: MotionEvent, port: Int) {
        val leftAxes = leftStickAxes(ev.deviceId)
        val rightAxes = rightStickAxes(ev.deviceId)
        for (left in booleanArrayOf(true, false)) {
            // Same axis correction the main dispatch applies (swap, then inverts).
            val (axisX, axisY) = if (left) leftAxes else rightAxes
            var vx = ev.getAxisValue(axisX)
            var vy = ev.getAxisValue(axisY)
            if (ControllerMappings.stickSwapXY(left)) { val t = vx; vx = vy; vy = t }
            if (ControllerMappings.stickInvertX(left)) vx = -vx
            if (ControllerMappings.stickInvertY(left)) vy = -vy
            for (dir in ControllerMappings.StickDir.values()) {
                val physCode = ControllerMappings.stickHotkeyKeyCode(left, dir)
                val target = ControllerMappings.targetForPhysical(physCode, port) ?: continue
                val mag = when (dir) {
                    ControllerMappings.StickDir.UP -> -vy
                    ControllerMappings.StickDir.DOWN -> vy
                    ControllerMappings.StickDir.LEFT -> -vx
                    ControllerMappings.StickDir.RIGHT -> vx
                }.coerceAtLeast(0f)
                if (target in 110..123) {
                    accumAnalog(target, shapeStickMag(mag, left))
                } else {
                    if (mag > STICK_DIGITAL_THRESHOLD) accumAnalog(target, 1f)
                }
            }
        }
    }

    // Rate-limited raw-axis probe for the right-stick diagonals report (Area 51:
    // camera moves only in a cross pattern on Android). OFF unless the tester sets
    // prefs boolean "debug.stickLog" true. Shows the raw axes, the corrected pair
    // and the shaped radial output in logcat + the exportable emulog.
    // Right-stick axis pair, resolved per device and cached.
    //
    // Standard Android pads put the right stick on AXIS_Z/AXIS_RZ, but some controllers —
    // Nintendo Joy-Cons notably — report it on AXIS_RX/AXIS_RY. Every right-stick path here
    // read Z/RZ unconditionally, so on those pads the right stick's DIRECTIONS were simply
    // invisible: they couldn't be bound, folded onto the D-pad, or fire a stick hotkey — while
    // R3 bound fine, because R3 is a KEYCODE and not an axis. That asymmetry is exactly what
    // was reported. InputDevice.getDevice() is a binder call and motion events arrive far too
    // often to query per event, hence the cache.
    //
    // Worked out once for a pad in AxisMapping.axes.
    private fun leftStickAxes(deviceId: Int): Pair<Int, Int> = com.armsx2.input.AxisMapping.axes(deviceId).leftStick
    private fun rightStickAxes(deviceId: Int): Pair<Int, Int> = com.armsx2.input.AxisMapping.axes(deviceId).rightStick

    // Which axes carry the [left]/right trigger on this pad: LTRIGGER/RTRIGGER (modern),
    // BRAKE/GAS (older Moga, some BT mappings), or plain Z/RZ when Android has no vendor key
    // layout for the pad and passes raw HID through — AYANEO Xbox mode on the right (#394), a
    // plain Xbox controller on BOTH. Only a 0..1 range qualifies (a stick axis spans -1..1), so
    // a standard pad's right stick is never taken for a trigger; -1 = absent. The left side had
    // no such fallback, so on those pads LT was read by nothing at all. One resolver for capture
    // AND gameplay, so a bind can't capture an axis gameplay doesn't read.
    private fun triggerAxes(deviceId: Int, left: Boolean): Triple<Int, Int, Int> =
        com.armsx2.input.AxisMapping.axes(deviceId).let { if (left) it.leftTrigger else it.rightTrigger }

    /** 0..1 travel on the [left]/right trigger — highest of the candidate axes, negatives
     *  clamped (some pads idle an unused trigger axis at -1). Returns **-1 when the pad has no
     *  trigger axis on that side**, which is not the same as one resting at zero: a Switch Pro
     *  Controller sends L2/R2 as key events only, and reading its absent axes as 0.0 once wrote
     *  "released" every motion event, cancelling a held R2 whenever the stick moved. */
    private fun triggerTravel(ev: MotionEvent, left: Boolean): Float {
        // A user-chosen axis, or an Xbox clone's Z/RZ, may be SIGNED (resting at -1). Normalise it
        // from its own reported range so rest reads 0 and full press reads 1 — the same 0..1 travel
        // the other trigger axes give. A pick the pad does not have falls through to those.
        val axes = com.armsx2.input.AxisMapping.axes(ev.deviceId)
        val scaled = if (left) axes.leftScaledTrigger else axes.rightScaledTrigger
        if (scaled != com.armsx2.input.AxisResolver.AUTO)
            return com.armsx2.input.AxisResolver.normalizeTrigger(ev.getAxisValue(scaled), axes.pad.ranges[scaled])
        val (a, b, c) = triggerAxes(ev.deviceId, left)
        if (!deviceHasTriggerAxis(ev.deviceId, left))
            return -1f
        return maxOf(
            maxOf(ev.getAxisValue(a), ev.getAxisValue(b)),
            if (c >= 0) ev.getAxisValue(c) else 0f,
        ).coerceIn(0f, 1f)
    }

    /**
     * Whether this joystick event is someone actually using the controller: a stick pushed past
     * halfway, a trigger past its press point, or a HAT (d-pad) direction.
     *
     * Auto mode hides the touch controls when a controller is used, and it took ANY joystick event
     * as use. Pads send those at rest too, from a stick that drifts or a controller clipped to the
     * phone reporting its resting noise, so the controls kept disappearing on someone who was only
     * touching the screen. Reads the same axes the pad does (rightStickAxes, triggerTravel), so a
     * pad that idles a trigger axis at -1 does not read as held.
     */
    private fun isDeliberateControllerMotion(ev: MotionEvent): Boolean {
        if (ev.getAxisValue(MotionEvent.AXIS_HAT_X) != 0f || ev.getAxisValue(MotionEvent.AXIS_HAT_Y) != 0f) return true
        val (leftX, leftY) = leftStickAxes(ev.deviceId)
        val (rightX, rightY) = rightStickAxes(ev.deviceId)
        if (hypot(ev.getAxisValue(leftX), ev.getAxisValue(leftY)) >= STICK_DIGITAL_THRESHOLD) return true
        if (hypot(ev.getAxisValue(rightX), ev.getAxisValue(rightY)) >= STICK_DIGITAL_THRESHOLD) return true
        return triggerTravel(ev, left = true) > TRIGGER_DIGITAL_THRESHOLD ||
            triggerTravel(ev, left = false) > TRIGGER_DIGITAL_THRESHOLD
    }

    /** Deadzone off the bottom, re-normalized, then the user's response curve. One helper so
     *  the Pad tab's live readout and the value the PS2 actually receives can never disagree —
     *  the readout exists precisely to show what the game gets. */
    private fun shapeTrigger(raw: Float, left: Boolean, port: Int): Float {
        val out = if (raw <= TRIGGER_DEAD) 0f else (raw - TRIGGER_DEAD) / (1f - TRIGGER_DEAD)
        // The curve belongs to analog-pressure mode; with the option off this is exactly the
        // plain re-normalized travel the frontend has always sent.
        if (out <= 0f || !ControllerMappings.isTriggerPressure(left, port)) return out
        val exp = ControllerMappings.triggerCurve(left, port)
        return if (exp == 1f) out else out.toDouble().pow(exp.toDouble()).toFloat()
    }

    /** Publish both triggers' current travel for the Pad tab's pressure rows: the same
     *  post-deadzone percentage [sendTrigger] would hand the PS2, or -1 when the pad has no
     *  analog axis on that side. Only writes on a CHANGE, so a pad idling its axes doesn't
     *  recompose the settings list every motion sample. */
    private fun noteTriggerLive(ev: MotionEvent) {
        if (!ev.isFromSource(InputDevice.SOURCE_JOYSTICK) &&
            !ev.isFromSource(InputDevice.SOURCE_GAMEPAD))
            return
        // Which player's pad this is, resolved the same way the gameplay path resolves it, so
        // two pads paired for local co-op each drive their OWN row and each is shaped by its
        // own player's settings. Sampling as P1 unconditionally meant the second pad overwrote
        // the first's reading, and the P2 rows showed P1's curve.
        val port = com.armsx2.input.PadRouter.portForDevice(ev.deviceId)
        val tier = ControllerMappings.liveTier(port)
        for (left in booleanArrayOf(true, false)) {
            val raw = triggerTravel(ev, left)
            val pct = if (raw < 0f) -1
                else (shapeTrigger(raw, left, port) * 100f).toInt().coerceIn(0, 100)
            val slot = ControllerMappings.triggerLive[tier][if (left) 0 else 1]
            if (slot.intValue != pct) slot.intValue = pct
        }
    }

    /** Feed the Controls screen's Preview diagram. Reads the same resolved axes gameplay does,
     *  so the picture shows what the pad actually sends: the right stick on RX/RY for a pad that
     *  has no Z/RZ, and the triggers on whichever axis this device really uses. */
    private fun notePreviewMotion(ev: MotionEvent) {
        val (leftXAxis, leftYAxis) = leftStickAxes(ev.deviceId)
        val (rightXAxis, rightYAxis) = rightStickAxes(ev.deviceId)
        ControllerPreviewState.onMotion(
            ev,
            ev.getAxisValue(leftXAxis),
            ev.getAxisValue(leftYAxis),
            ev.getAxisValue(rightXAxis),
            ev.getAxisValue(rightYAxis),
            triggerTravel(ev, left = true),
            triggerTravel(ev, left = false),
        )
    }

    /** True when this pad reports the [left]/right trigger as an ANALOG AXIS at all. False for
     *  pads whose L2/R2 are key events only (a Switch Pro Controller), where the key path is the
     *  one and only signal and must keep driving the pad. */
    private fun deviceHasTriggerAxis(deviceId: Int, left: Boolean): Boolean {
        val (a, b, c) = triggerAxes(deviceId, left)
        return deviceHasAxis(deviceId, a) || deviceHasAxis(deviceId, b) ||
            (c >= 0 && deviceHasAxis(deviceId, c))
    }

    /** The keycode a trigger stands in for. The binding model is keyed on keycodes and most
     *  pads give their triggers none, so every trigger path — capture and gameplay — refers to
     *  them by the code a key-emitting pad would send. */
    private fun triggerKeyCode(left: Boolean): Int =
        if (left) KeyEvent.KEYCODE_BUTTON_L2 else KeyEvent.KEYCODE_BUTTON_R2

    private var lastStickProbeMs = 0L
    private fun debugStickProbe(ev: MotionEvent) {
        if (!prefs.getBoolean("debug.stickLog", false)) return
        val now = SystemClock.uptimeMillis()
        if (now - lastStickProbeMs < 250) return
        lastStickProbeMs = now
        val z = ev.getAxisValue(MotionEvent.AXIS_Z)
        val rz = ev.getAxisValue(MotionEvent.AXIS_RZ)
        val rx = ev.getAxisValue(MotionEvent.AXIS_RX)
        val ry = ev.getAxisValue(MotionEvent.AXIS_RY)
        val mag = kotlin.math.hypot(z, rz)
        println("@@STICKPROBE@@ dev=${ev.deviceId} Z=%.3f RZ=%.3f RX=%.3f RY=%.3f mag=%.3f shaped=%.3f".format(
            z, rz, rx, ry, mag, shapeStickMag(mag.coerceAtMost(1f), false)))
    }

    // ---- Joy-Con / controller input diagnostic (tag: ARMSX2_JOYCON) --------
    // Dumps EXACTLY what a physical controller emits so a reporter can capture
    // (adb logcat -s ARMSX2_JOYCON) what e.g. a Nintendo Joy-Con d-pad actually
    // sends on their Android build — the unknown that blocks the real remap fix.
    // Pure logging, zero behaviour change. Release builds never enable this path.
    // Debug builds default OFF and can opt in with prefs "debug.joyconLog"=true.
    // Full device info
    // is logged once per deviceId; the per-event axis dump is throttled + non-zero.
    private val joyconLoggedDevices = HashSet<Int>()
    private var lastJoyconMotionLogMs = 0L
    private fun joyconLogEnabled(): Boolean =
        // Pref-gated, NOT BuildConfig.DEBUG-gated. The old `BuildConfig.DEBUG && pref` form
        // made this permanently unreachable in a release build — i.e. unreachable for exactly
        // the testers whose controllers we need to identify. It cost a round trip on the
        // 8BitDo/Switch-Pro trigger report. Default off; costs one boolean read per event.
        prefs.getBoolean("debug.joyconLog", false)

    /** Emit a diagnostic line to BOTH logcat (adb `-s ARMSX2_JOYCON`) AND the emulog (in-app
     *  Save Log — so a handheld tester with no PC can capture it). NativeApp.emulog no-ops
     *  safely when the native console isn't open yet (e.g. pre-boot). */
    private fun joyconEmit(msg: String) {
        android.util.Log.d("ARMSX2_JOYCON", msg)
        runCatching { NativeApp.emulog("@@JOYCON@@ $msg") }
    }

    /** One-time full dump of a controller: ids, name, sources, and every motion axis
     *  (id + name + range/flat/fuzz). Fires the first time a gamepad deviceId is seen. */
    private fun logControllerDeviceOnce(deviceId: Int) {
        if (!joyconLogEnabled() || deviceId < 0) return
        if (!joyconLoggedDevices.add(deviceId)) return
        val dev = InputDevice.getDevice(deviceId) ?: return
        val src = dev.sources
        val isPad = (src and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
            (src and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
        if (!isPad) return
        joyconEmit(
            "DEVICE id=%d vendor=0x%04x product=0x%04x sources=0x%08x name=\"%s\"".format(
                deviceId, dev.vendorId, dev.productId, src, dev.name ?: "?"))
        for (r in dev.motionRanges) {
            joyconEmit(
                "  axis=%d (%s) src=0x%08x min=%.3f max=%.3f flat=%.3f fuzz=%.3f".format(
                    r.axis, MotionEvent.axisToString(r.axis), r.source, r.min, r.max, r.flat, r.fuzz))
        }
        com.armsx2.input.SonyPadLayout.layoutOf(deviceId)?.let { joyconEmit("  corrected from $it") }
    }

    /** Throttled dump of every NON-ZERO axis on a controller motion event, so a reporter
     *  can see which axis (HAT? stick? something else?) the Joy-Con d-pad actually drives.
     *  Accepts DPAD-sourced events too — those are exactly the ones we're hunting. */
    private fun logControllerMotion(ev: MotionEvent) {
        if (!joyconLogEnabled()) return
        if (!ev.isFromSource(InputDevice.SOURCE_JOYSTICK) &&
            !ev.isFromSource(InputDevice.SOURCE_GAMEPAD) &&
            !ev.isFromSource(InputDevice.SOURCE_DPAD)) return
        val now = SystemClock.uptimeMillis()
        if (now - lastJoyconMotionLogMs < 80) return
        val ranges = ev.device?.motionRanges ?: return
        val axes = LinkedHashSet<Int>()
        for (r in ranges) axes.add(r.axis)
        // A corrected PlayStation pad's triggers are on axes its raw device may not list.
        if (com.armsx2.input.SonyPadLayout.layoutOf(ev.deviceId) != null) {
            axes.add(MotionEvent.AXIS_LTRIGGER); axes.add(MotionEvent.AXIS_RTRIGGER)
        }
        val sb = StringBuilder()
        for (axis in axes) {
            val v = ev.getAxisValue(axis)
            if (kotlin.math.abs(v) > 0.001f) sb.append(" %s=%.3f".format(MotionEvent.axisToString(axis), v))
        }
        if (sb.isEmpty()) return
        lastJoyconMotionLogMs = now
        joyconEmit(
            "MOTION id=%d vendor=0x%04x src=0x%08x%s".format(
                ev.deviceId, ev.device?.vendorId ?: -1, ev.source, sb))
    }

    /** Log a controller key event (code + name + action). Low frequency, so no throttle. */
    private fun logControllerKey(event: KeyEvent) {
        if (!joyconLogEnabled()) return
        if (!event.isFromSource(InputDevice.SOURCE_GAMEPAD) &&
            !event.isFromSource(InputDevice.SOURCE_JOYSTICK)) return
        val a = when (event.action) {
            KeyEvent.ACTION_DOWN -> "DOWN"; KeyEvent.ACTION_UP -> "UP"; else -> "?"
        }
        joyconEmit(
            "KEY id=%d vendor=0x%04x code=%d (%s) scan=%d %s repeat=%d".format(
                event.deviceId, InputDevice.getDevice(event.deviceId)?.vendorId ?: -1,
                event.keyCode, KeyEvent.keyCodeToString(event.keyCode), event.scanCode, a, event.repeatCount))
    }

    // True whenever a Compose frontend surface is drawn over (or instead of) the
    // game and should own the gamepad. Every navigable surface must be listed
    // here or its D-pad/A/B never reach Compose. The three explicit surfaces cover
    // the in-game overlays (pause menu, Save/Load & manager screens, the library
    // shown over a running game); when NO game is RUNNING the whole app IS the
    // frontend (root library + every manager/settings sub-screen reached from the
    // drawer), so the pad drives it unconditionally.
    private fun controllerDrivesFrontend(): Boolean =
        WindowImpl.overlayVisible.value ||
            WindowImpl.inGameScreen.value != null ||
            WindowImpl.showLibrary.value ||
            // A modal can be raised over a RUNNING game with none of the above up. Without
            // this the motion ladder is never even entered (its caller gates on this
            // predicate), so the modal would answer a D-pad and ignore a stick — and the
            // gameplay hotkeys below would keep firing behind the scrim.
            com.armsx2.ui.common.PadModals.visible ||
            eState.value != EmuState.RUNNING

    /** The setup is on the screen, and no modal is over it. */
    // A Linux frontend can boot a disc before the library has ever opened.
    internal fun setupTakesPad(): Boolean =
        (!BuildConfig.LINUX || eState.value == EmuState.STOPPED) &&
        (!setupComplete.value || setupEditorVisible.value) && !com.armsx2.ui.common.PadModals.visible

    // B / BACK from any frontend surface EXCEPT the pause overlay and the library
    // cover grid (each consumes its own B earlier). Peels
    // the topmost layer: modal dialog > nav drawer > in-game manager screen >
    // library sub-route (Settings/Bios/... reached inside the in-game library) >
    // the library overlay itself > a root sub-route > (root Home) open the drawer.
    private fun handleFrontendBack() {
        com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.BACK)
        val nav = com.armsx2.navigation.UiNavigator
        val onHome = nav.route.value == com.armsx2.navigation.AppRoute.Home
        when {
            nav.drawerOpen.value -> nav.drawerOpen.value = false
            WindowImpl.inGameScreen.value != null -> WindowImpl.dismissInGameScreen()
            WindowImpl.showLibrary.value && !onHome -> nav.back()
            WindowImpl.showLibrary.value -> WindowImpl.showLibrary.value = false
            !onHome -> nav.back()
            // Root library home with nothing above it: B opens the nav drawer
            // (mirrors the cover-grid B handled in HomeInputController.back()).
            else -> nav.drawerOpen.value = true
        }
    }

    // --- Controller menu nav hold-to-repeat ---------------------------------
    // The per-frame stick handlers below are edge-triggered (one move per push),
    // which makes holding a direction feel dead/clunky. While a direction is
    // held we run a repeat loop so the selection keeps travelling, matching
    // normal D-pad-menu behaviour.
    private var navRepeatJob: kotlinx.coroutines.Job? = null
    private var navRepeatDx = 0
    private var navRepeatDy = 0

    private fun directionKeyCode(dx: Int, dy: Int): Int = when {
        dx < 0 -> KeyEvent.KEYCODE_DPAD_LEFT
        dx > 0 -> KeyEvent.KEYCODE_DPAD_RIGHT
        dy < 0 -> KeyEvent.KEYCODE_DPAD_UP
        dy > 0 -> KeyEvent.KEYCODE_DPAD_DOWN
        else -> 0
    }

    /** The one place a modal's directional input is interpreted, called from BOTH ladders.
     *  Shared on purpose: the key path and the motion path have drifted apart before, and a
     *  modal that walks on a D-pad but not on a stick — or that adjusts a value on one and
     *  moves the selection on the other — is exactly the failure this rung exists to prevent.
     *
     *  Horizontal adjusts the focused control first (stepper −/+, toggle off/on) and only moves
     *  when that control has no adjust action; vertical always moves. Same semantics the
     *  registry already uses on the base screens, so a widget behaves identically inside a
     *  modal and outside one. */
    private fun modalNavMove(dx: Int, dy: Int) {
        val nav = com.armsx2.ui.settings.SettingsControllerNav
        val acted = if (dx != 0 && dy == 0) {
            nav.adjust(dx) || nav.moveSpatial(dx, 0)
        } else {
            nav.moveSpatial(dx, dy)
        }
        // Nowhere left to move: scroll the panel body instead. A modal whose only focusable is
        // its Close button — an info panel, an error notice — would otherwise show a long
        // message with no way to read past the fold, which is the same defect as the window
        // dialog it replaced. Silently does nothing when the modal declared no scrollable body.
        if (!acted && dy != 0) com.armsx2.ui.common.PadModals.scrollTop(dy)
    }

    private fun fireNavMove(dx: Int, dy: Int) {
        // Mirror the key-event routing priority so the analog stick drives every
        // surface the D-pad does.
        when {
            // PS2 Mode powering down: its keys are held back (Ps2Input.onKey), and so is the stick
            // and a HAT D-pad, which would move the library's highlight behind the intro.
            com.armsx2.ui.ps2.Ps2Shutdown.running.value -> Unit
            com.armsx2.ui.home.LibraryKeyboard.visible.value -> {
                // Controller search keyboard owns the stick/HAT/D-pad while it's up
                // (this is the RP6 path — its D-pad arrives here as a HAT axis).
                com.armsx2.ui.home.LibraryKeyboard.move(dx, dy)
            }
            com.armsx2.ui.common.PadModals.visible -> {
                // A modal owns the stick and the HAT, mirroring the key rung near the top of
                // dispatchKeyEvent. Note the asymmetry with that rung, which is deliberate: it
                // needs an explicit keyboard exception because the keyboard's block sits below
                // it, whereas this `when` is ordered and terminal, so the keyboard branch above
                // already wins here for free.
                modalNavMove(dx, dy)
            }
            // PS2 Mode's menus, out of a game: the stick and a HAT D-pad move them as the D-pad keys do.
            com.armsx2.ui.ps2.Ps2Input.takesNav() -> com.armsx2.ui.ps2.Ps2Input.nav(dx, dy)
            com.armsx2.ui.settingshub.SettingsSearch.visible.value -> {
                // Settings-search result browse (keyboard dismissed): vertical list nav.
                if (dy != 0) com.armsx2.ui.settingshub.SettingsSearch.move(if (dy < 0) -1 else 1)
            }
            com.armsx2.ui.common.ShaderParamsEditor.visible -> {
                // THE path that matters for this editor: on this hardware the D-pad is a
                // HAT axis, so it arrives here and never as KEYCODE_DPAD_*. Missing this
                // is why vc1150's editor did nothing while the pause menu behind it moved.
                // Rides the shared hold-repeat, so a held direction walks the list and
                // sweeps a value.
                com.armsx2.ui.common.ShaderParamsEditor.move(dx, dy)
            }
            WindowImpl.overlayVisible.value -> {
                // Pause menu — two-zone controller handles both the tab column and
                // the registry-driven content pane.
                com.armsx2.ui.emulation.EmulationMenuInputController.move(dx, dy)
            }
            // Library cover grid — only when it actually owns input (same gate as
            // the key path: not behind the drawer / an in-game screen).
            WindowImpl.inGameScreen.value == null &&
                !com.armsx2.navigation.UiNavigator.drawerOpen.value &&
                com.armsx2.ui.home.HomeInputController.active() -> {
                com.armsx2.ui.home.HomeInputController.move(dx, dy)
            }
            // Drawer, in-game manager/Save-Load screens, library sub-routes and
            // every root manager/settings screen: the manual registry (same as the
            // D-pad path). Left/Right adjust the focused control, else move.
            controllerDrivesFrontend() -> {
                val nav = com.armsx2.ui.settings.SettingsControllerNav
                if (dx != 0 && dy == 0) { if (!nav.adjust(dx)) nav.moveSpatial(dx, 0) }
                else nav.moveSpatial(dx, dy)
            }
            else -> {
                // Menu closed while a direction was held — stop repeating.
                stopNavRepeat()
            }
        }
    }

    private fun startNavRepeat(dx: Int, dy: Int) {
        if (dx == 0 && dy == 0) {
            stopNavRepeat()
            return
        }
        if (navRepeatJob?.isActive == true && navRepeatDx == dx && navRepeatDy == dy) return
        stopNavRepeat()
        navRepeatDx = dx
        navRepeatDy = dy
        fireNavMove(dx, dy)
        navRepeatJob = lifecycleScope.launch {
            kotlinx.coroutines.delay(NAV_REPEAT_INITIAL_MS)
            while (true) {
                fireNavMove(navRepeatDx, navRepeatDy)
                kotlinx.coroutines.delay(NAV_REPEAT_INTERVAL_MS)
            }
        }
    }

    private fun stopNavRepeat() {
        navRepeatJob?.cancel()
        navRepeatJob = null
        navRepeatDx = 0
        navRepeatDy = 0
    }

    private fun handleControllerUiMotion(ev: MotionEvent): Boolean {
        if (!ev.isFromSource(InputDevice.SOURCE_JOYSTICK) &&
            !ev.isFromSource(InputDevice.SOURCE_GAMEPAD)
        ) {
            return false
        }
        NativeApp.sRumbleDeviceId = ev.deviceId  // track active gamepad for rumble

        // Gated like the in-game path: the hidden state carries into the next game, so noise
        // in the library would start it with the touch controls already gone.
        if (isDeliberateControllerMotion(ev)) com.armsx2.ui.touch.TouchControls.onControllerInputDetected()
        return if (WindowImpl.overlayVisible.value) {
            handleOverlayControllerMotion(ev)
        } else {
            handleLibraryControllerMotion(ev)
        }
    }

    private fun handleLibraryControllerMotion(ev: MotionEvent): Boolean {
        val scrollY = uiScrollValue(ev.getAxisValue(rightStickAxes(ev.deviceId).second))
        handleControllerUiScroll(scrollY)

        // Accept BOTH the left stick and the D-pad (HAT axis on this hardware) so
        // handhelds with or without a stick can browse the library.
        val (leftX, leftY) = leftStickAxes(ev.deviceId)
        val (stickDx, stickDy) = com.armsx2.ui.common.PadInput.stickDirection(
            ev.getAxisValue(leftX),
            ev.getAxisValue(leftY),
        )
        val dx = uiHatDirection(ev.getAxisValue(MotionEvent.AXIS_HAT_X))
            .let { if (it != 0) it else stickDx }
        val dy = uiHatDirection(ev.getAxisValue(MotionEvent.AXIS_HAT_Y))
            .let { if (it != 0) it else stickDy }
        if (dx == 0 && dy == 0) {
            if (libraryAxisX != 0 || libraryAxisY != 0) stopNavRepeat()
            libraryAxisX = 0
            libraryAxisY = 0
            return true
        }

        if (dx != libraryAxisX || dy != libraryAxisY) {
            libraryAxisX = dx
            libraryAxisY = dy
            startNavRepeat(dx, dy)
        }
        return true
    }

    private fun handleOverlayControllerMotion(ev: MotionEvent): Boolean {
        // The overlay accepts BOTH the D-pad and the left analog stick, so
        // handhelds with or without a stick work. On this hardware the D-pad is a
        // HAT axis (not KEYCODE_DPAD_*); the stick is AXIS_X/Y. The adjust
        // skip/stuck bug was in the settings registry (now fixed), not the input
        // layer, so the stick is safe to use again. Right stick scrolls lists.
        handleControllerUiScroll(uiScrollValue(ev.getAxisValue(rightStickAxes(ev.deviceId).second)))

        val (leftX, leftY) = leftStickAxes(ev.deviceId)
        val (stickDx, stickDy) = com.armsx2.ui.common.PadInput.stickDirection(
            ev.getAxisValue(leftX),
            ev.getAxisValue(leftY),
        )
        val dirX = uiHatDirection(ev.getAxisValue(MotionEvent.AXIS_HAT_X))
            .let { if (it != 0) it else stickDx }
        val dirY = uiHatDirection(ev.getAxisValue(MotionEvent.AXIS_HAT_Y))
            .let { if (it != 0) it else stickDy }

        // Vertical = move between settings; horizontal = adjust the focused setting
        // (slider / segment). BOTH hold-to-repeat now — slider tweaks were previously
        // one-step-per-press, painful on long sliders (deadzone/sensitivity/etc.).
        // One repeat job at a time, so pick the dominant axis (vertical wins a tie);
        // returning to centre stops it. Toggle onLeft/onRight are idempotent (set
        // once then no-op), so repeating a held direction on a toggle is safe.
        when {
            dirY != 0 -> {
                if (dirY != overlayAxisY || overlayAxisX != 0) startNavRepeat(0, dirY)
                overlayAxisY = dirY
                overlayAxisX = 0
            }
            dirX != 0 -> {
                if (dirX != overlayAxisX || overlayAxisY != 0) startNavRepeat(dirX, 0)
                overlayAxisX = dirX
                overlayAxisY = 0
            }
            else -> {
                if (overlayAxisX != 0 || overlayAxisY != 0) stopNavRepeat()
                overlayAxisX = 0
                overlayAxisY = 0
            }
        }
        return true
    }

    private fun handleControllerUiScroll(velocityY: Float) {
        if (WindowImpl.overlayVisible.value) {
            com.armsx2.ui.settings.SettingsControllerNav.setScrollVelocity(velocityY)
        } else if (com.armsx2.ui.home.HomeInputController.active()) {
            com.armsx2.ui.home.HomeInputController.scroll(velocityY)
        }
    }

    // Last HAT direction seen during an active capture, so a held D-pad binds once
    // (on the neutral→direction transition) instead of repeating. Reset to 0 on any
    // non-capture motion event so each capture session starts fresh.
    private var captureHatX = 0
    private var captureHatY = 0

    /** During a pad/hotkey (re)bind, turn HAT-axis D-pad presses and firm stick
     *  pushes into synthetic KeyEvents routed through the normal capture path.
     *  Always consumes the motion so the D-pad/stick can't navigate the UI while
     *  capturing.
     *
     *  HELD-STATE MODEL (stick/D-pad + button combos): each engaged direction
     *  dispatches a synthetic DOWN when it engages and a synthetic UP only when it
     *  RELEASES — mirroring a real button. The old code fired DOWN+UP instantly,
     *  which (a) finalized every capture as a single-key bind the moment a stick
     *  moved ("the moment you hold the stick it registers just the stick"), and
     *  (b) made a direction unusable as a combo member (the zero eventTime of the
     *  bare KeyEvent constructor failed the combo anti-ghost gap check). Synthetic
     *  events now carry real uptimeMillis timestamps, so hold-direction-then-press-
     *  button and hold-button-then-push-direction both bind combos, and a push
     *  released with nothing else still binds the plain single direction. */
    private val captureHeldSynth = HashSet<Int>()
    private fun handleCaptureMotion(ev: MotionEvent): Boolean {
        // Desired engaged-direction set for this event: at most one per HAT axis
        // pair and one per stick (dominant direction), so sweeping through a
        // diagonal can't spuriously bind a two-direction combo.
        val want = HashSet<Int>()
        val dx = uiHatDirection(ev.getAxisValue(MotionEvent.AXIS_HAT_X))
        val dy = uiHatDirection(ev.getAxisValue(MotionEvent.AXIS_HAT_Y))
        if (dx != 0) want.add(if (dx > 0) KeyEvent.KEYCODE_DPAD_RIGHT else KeyEvent.KEYCODE_DPAD_LEFT)
        if (dy != 0) want.add(if (dy > 0) KeyEvent.KEYCODE_DPAD_DOWN else KeyEvent.KEYCODE_DPAD_UP)
        val (capLeftX, capLeftY) = leftStickAxes(ev.deviceId)
        captureStickCode(ev, capLeftX, capLeftY, true).takeIf { it != 0 }?.let { want.add(it) }
        // Right stick via the per-device pair — on a Joy-Con this is RX/RY, and reading Z/RZ
        // here is why its directions could never be bound.
        val (capRightX, capRightY) = rightStickAxes(ev.deviceId)
        captureStickCode(ev, capRightX, capRightY, false).takeIf { it != 0 }?.let { want.add(it) }
        // Analog TRIGGERS, same treatment: on a pad whose triggers are axis-only (an Xbox
        // controller, and most modern pads) the capture saw nothing at all when one was pulled
        // — and since this method consumes the motion, not even a UI twitch to explain why.
        // Standing in the keycode a key-emitting pad would send makes the trigger an ordinary
        // button downstream, and gameplay resolves that same code back (sendTrigger).
        for (left in booleanArrayOf(true, false)) {
            if (triggerTravel(ev, left) > TRIGGER_DIGITAL_THRESHOLD) want.add(triggerKeyCode(left))
        }
        captureHatX = dx
        captureHatY = dy
        val now = SystemClock.uptimeMillis()
        // Releases first (a direction that flipped is an UP then a DOWN).
        val released = captureHeldSynth.filter { it !in want }
        for (code in released) {
            captureHeldSynth.remove(code)
            // Re-enter dispatchKeyEvent (not super) so it reaches the hotkey
            // capture AND, while padCapturing, falls through to Compose's
            // onPreviewKeyEvent which records the pad bind.
            dispatchKeyEvent(KeyEvent(now, now, KeyEvent.ACTION_UP, code, 0, 0, ev.deviceId, 0))
        }
        for (code in want) {
            if (captureHeldSynth.add(code))
                dispatchKeyEvent(KeyEvent(now, now, KeyEvent.ACTION_DOWN, code, 0, 0, ev.deviceId, 0))
        }
        // Binding may have completed mid-loop (endHotkeyCapture); drop any held
        // state so the next capture session starts clean (incl. heldKeys, since no
        // UP will ever arrive for these synthetic codes).
        if (ControllerMappings.captureHotkey.value == null && !ControllerMappings.padCapturing.value) {
            buttons(ev.deviceId).keys.removeAll(captureHeldSynth)
            captureHeldSynth.clear()
        }
        return true
    }

    /** The reserved hotkey keycode for whichever direction of the [left]/right stick is
     *  pushed past a firm threshold during capture, or 0 if centered. */
    private fun captureStickCode(ev: MotionEvent, axisX: Int, axisY: Int, left: Boolean): Int {
        val x = ev.getAxisValue(axisX)
        val y = ev.getAxisValue(axisY)
        val t = 0.7f
        return when {
            y <= -t -> ControllerMappings.stickHotkeyKeyCode(left, ControllerMappings.StickDir.UP)
            y >= t -> ControllerMappings.stickHotkeyKeyCode(left, ControllerMappings.StickDir.DOWN)
            x <= -t -> ControllerMappings.stickHotkeyKeyCode(left, ControllerMappings.StickDir.LEFT)
            x >= t -> ControllerMappings.stickHotkeyKeyCode(left, ControllerMappings.StickDir.RIGHT)
            else -> 0
        }
    }

    private fun uiHatDirection(value: Float): Int = when {
        value > UI_HAT_DEAD -> 1
        value < -UI_HAT_DEAD -> -1
        else -> 0
    }

    private fun uiScrollValue(value: Float): Float {
        val dead = 0.18f
        return when {
            value > dead -> ((value - dead) / (1f - dead)).coerceIn(0f, 1f)
            value < -dead -> ((value + dead) / (1f - dead)).coerceIn(-1f, 0f)
            else -> 0f
        }
    }

    private fun recordUiNav(keyCode: Int, fromAxis: Boolean) {
        lastUiNavCode = keyCode
        lastUiNavAt = SystemClock.uptimeMillis()
        lastUiNavWasAxis = fromAxis
    }

    private fun shouldSuppressUiNav(keyCode: Int, fromAxis: Boolean, now: Long): Boolean {
        if (lastUiNavCode != keyCode) return false
        val age = now - lastUiNavAt
        return lastUiNavWasAxis != fromAxis && age <= UI_KEY_AXIS_SUPPRESS_MS
    }

    private fun dispatchSyntheticUiKey(keyCode: Int): Boolean {
        val now = SystemClock.uptimeMillis()
        val flags = KeyEvent.FLAG_FROM_SYSTEM or KeyEvent.FLAG_VIRTUAL_HARD_KEY
        val source = InputDevice.SOURCE_KEYBOARD or InputDevice.SOURCE_DPAD
        val down = KeyEvent(
            now, now, KeyEvent.ACTION_DOWN, keyCode, 0, 0,
            KeyCharacterMap.VIRTUAL_KEYBOARD, 0, flags, source
        )
        val up = KeyEvent(
            now, now, KeyEvent.ACTION_UP, keyCode, 0, 0,
            KeyCharacterMap.VIRTUAL_KEYBOARD, 0, flags, source
        )
        val downHandled = super.dispatchKeyEvent(down)
        val upHandled = super.dispatchKeyEvent(up)
        return downHandled || upHandled
    }

    /** Apply the user's stick sensitivity (linear output scale) + acceleration
     *  (exponential response curve) to a post-deadzone magnitude in [0,1]. accel 0
     *  = linear; higher = finer control near center, faster toward full tilt. Only
     *  shapes real analog output (native passthrough + CUSTOM analog targets). */
    private fun shapeStickMag(m: Float, left: Boolean): Float {
        val dz = ControllerMappings.stickDeadzone(left)
        if (m <= dz) return 0f
        // Re-normalize the window [dz, 1-outer] to [0, 1] so output ramps smoothly
        // from 0 past the inner deadzone (no jump), and reaches FULL at (1-outer) —
        // the outer/anti-deadzone lets a short-throw stick that can't physically
        // reach its corners still hit 100%. Then apply the accel curve + sensitivity.
        // ALL feel tunables are PER-STICK now (left/right independent).
        val outer = ControllerMappings.stickOuterDeadzone(left)
        val hi = (1f - outer).coerceAtLeast(dz + 0.01f) // upper edge; guard hi > dz
        val t = ((m - dz) / (hi - dz)).coerceIn(0f, 1f)
        val accel = ControllerMappings.stickAcceleration(left)
        // Acceleration + the response-curve preset compose into one exponent (both reshape
        // magnitude; exp==1 = linear = unchanged).
        val exp = 1f + accel + ControllerMappings.stickCurveGamma(left)
        val curved =
            if (exp != 1f) Math.pow(t.toDouble(), exp.toDouble()).toFloat()
            else t
        val out = (curved * ControllerMappings.stickSensitivity(left)).coerceIn(0f, 1f)
        // Anti-deadzone (output floor): lift ANY non-zero output up to start at the floor,
        // so a game with its own large stick deadzone responds the instant the stick moves
        // and the rest of the travel maps proportionally above it (no dead bottom, no jump).
        // True center (out == 0) stays 0. 0 floor = unchanged behaviour.
        if (out <= 0f) return 0f
        val anti = ControllerMappings.stickAntiDeadzone(left)
        return if (anti > 0f) (anti + out * (1f - anti)).coerceIn(0f, 1f) else out
    }

    // One motion event describes the entire device. Combine remaps and digital directions
    // before updating this device's contribution to each output.
    private val analogAccum = HashMap<Int, Float>()
    private val motionPrev = HashMap<Pair<Int?, Int>, HashMap<Int, Float>>()
    private var stickDevice: Int? = null
    private val otherMotion = HashMap<Int, Float>()

    // ---- Gyro <-> physical-stick ADDITIVE combine (P1 / port 0) -----------
    // The aim/steer gyro drives a PS2 analog stick; so does the physical stick.
    // They used to clobber (raw setPadButton, last-writer-wins), so moving one
    // killed the other. Instead the gyro is folded in as a SIGNED addend on top
    // of the physical stick that shares its axis, then clamped to the unit circle
    // by accumStickRadial — coarse stick aim + fine gyro adjust AT ONCE. Both the
    // MotionEvent path and the sensor callback run on the main looper, so these
    // are read/written without extra locking (volatile documents the sharing).
    @Volatile private var gyroCombineLeft = false     // gyro drives left(true)/right(false) stick
    @Volatile private var gyroVecX = 0f               // signed gyro contribution, [-1,1]
    @Volatile private var gyroVecY = 0f
    private val lastPhysStickX = floatArrayOf(0f, 0f) // [0]=left [1]=right, P1 physical analog
    private val lastPhysStickY = floatArrayOf(0f, 0f)

    private fun accumAnalog(code: Int, v: Float) {
        if (v <= 0f) return
        val cur = analogAccum[code] ?: 0f
        if (v > cur) analogAccum[code] = v
    }

    private fun flushAnalogAxes(port: Int, deviceId: Int?) {
        val prev = motionPrev.getOrPut(deviceId to port) { HashMap() }
        val owner = if (deviceId == null) "gyro:" else "pad$deviceId:motion"
        val outputs = com.armsx2.ui.touch.TouchControls.outputs
        for (code in prev.keys) {
            if (code !in analogAccum) outputs.set(owner, port, code, false)
        }
        for ((code, v) in analogAccum) {
            if (prev[code] != v) outputs.set(owner, port, code, true, (v * 32767).toInt().coerceAtLeast(1))
        }
        prev.clear()
        prev.putAll(analogAccum)
        analogAccum.clear()
    }

    /** RADIAL analog-stick shaping: deadzone/curve/sensitivity applied to the
     *  stick's radial magnitude (not per-axis), so diagonals shape identically to
     *  cardinals — a per-axis deadzone was a "square" zone that ate diagonals.
     *  Direction is preserved exactly; only the magnitude is reshaped. */
    private fun accumStickRadial(vx: Float, vy: Float, left: Boolean,
                                 aXPos: Int, aXNeg: Int, aYPos: Int, aYNeg: Int) {
        // Off-axis BLEED gate (fixes the "push up also presses right" regression). Moving
        // the deadzone from per-axis to radial (above) stopped diagonals being eaten, but
        // the old per-axis zone was also silently cleaning up small perpendicular values —
        // so a near-cardinal push on a stick that doesn't sit perfectly centered on the
        // other axis now leaks that value through. Restore the cleanup WITHOUT the square
        // zone: drop the minor axis only when it's a small fraction of the major one. That
        // snaps just very shallow (~<9°) diagonals to the cardinal; genuine diagonals (minor
        // axis well above STICK_CROSS_GATE of the major) are untouched, so 8-way is intact.
        var gx = vx
        var gy = vy
        val ax = abs(gx)
        val ay = abs(gy)
        if (ax >= ay) { if (ay < ax * STICK_CROSS_GATE) gy = 0f }
        else { if (ax < ay * STICK_CROSS_GATE) gx = 0f }
        val mag = kotlin.math.hypot(gx, gy)
        if (mag <= 0f) return
        val shaped = shapeStickMag(mag.coerceAtMost(1f), left)
        val scale = shaped / mag // preserves direction; caps square-gate diagonals at unit circle
        val ox = gx * scale
        val oy = gy * scale
        if (ox > 0f) accumAnalog(aXPos, ox) else if (ox < 0f) accumAnalog(aXNeg, -ox)
        if (oy > 0f) accumAnalog(aYPos, oy) else if (oy < 0f) accumAnalog(aYNeg, -oy)
    }

    /** Gyro (aim mode 1 / steer mode 2) as an ADDITIVE stick contributor. Called
     *  from the sensor callback on the main looper. [gx],[gy] are the signed,
     *  smoothed gyro vector in [-1,1]; (0,0) on settle/stop releases it. The gyro
     *  sums with whichever physical stick shares its axis (aim -> right, or the
     *  user-chosen left for RE4-style games; steer -> left) so coarse stick aim
     *  and fine gyro adjustment work together instead of clobbering each other. */
    fun onGyroAnalog(mode: Int, gx: Float, gy: Float) {
        gyroCombineLeft =
            (mode == 2 && ControllerMappings.gyroSteerStick() == ControllerMappings.GYRO_STICK_LEFT) ||
            (mode == 1 && ControllerMappings.gyroAimStick() == ControllerMappings.GYRO_STICK_LEFT)
        gyroVecX = gx; gyroVecY = gy
        analogAccum.putAll(otherMotion)
        emitCombinedSticks()
    }

    /** Re-drive BOTH P1 sticks from their last physical vector plus the gyro addend
     *  on the target side, then flush once. Re-contributing the NON-target stick is
     *  what stops flushAnalogAxes' release pass from dropping it when only the gyro
     *  moved (single owner of the analog codes = the shared merge layer). flush only
     *  writes codes whose value changed, so an unchanged stick costs nothing. */
    private fun emitCombinedSticks(gx: Float = gyroVecX, gy: Float = gyroVecY) {
        val gxL = if (gyroCombineLeft) gx else 0f
        val gyL = if (gyroCombineLeft) gy else 0f
        val gxR = if (gyroCombineLeft) 0f else gx
        val gyR = if (gyroCombineLeft) 0f else gy
        accumStickRadial(lastPhysStickX[0] + gxL, lastPhysStickY[0] + gyL, true,  111, 113, 112, 110)
        accumStickRadial(lastPhysStickX[1] + gxR, lastPhysStickY[1] + gyR, false, 121, 123, 122, 120)
        flushAnalogAxes(0, stickDevice)
    }

    /** Route one physical stick's two axes to the PS2 pad per [mode]: native analog
     *  stick (default), thresholded digital D-pad / face presses, or per-direction
     *  CUSTOM binds. [leftStick] selects which stick's CUSTOM binds to read. */
    private fun dispatchStick(
        event: MotionEvent, mode: ControllerMappings.StickMode,
        axisX: Int, axisY: Int,
        aXPos: Int, aXNeg: Int, aYPos: Int, aYNeg: Int,
        leftStick: Boolean, port: Int,
    ) {
        // Read the raw axis values once, then apply the per-stick axis correction
        // (swap X/Y first, then invert each) BEFORE any mode dispatch — so it fixes
        // pads that read rotated/mirrored ("down is up, left is right") in Analog,
        // Face and Custom modes alike.
        var vx = event.getAxisValue(axisX)
        var vy = event.getAxisValue(axisY)
        if (ControllerMappings.stickSwapXY(leftStick)) { val t = vx; vx = vy; vy = t }
        if (ControllerMappings.stickInvertX(leftStick)) vx = -vx
        if (ControllerMappings.stickInvertY(leftStick)) vy = -vy
        // A direction bound in Button mapping (a "(send)" row) drives only that binding, in
        // dispatchStickDirBindings. Driving the stick's own direction as well sent both at once:
        // swapping the right stick's left and right that way put R-Left and R-Right on the same
        // axis together, and they cancelled out (#604).
        if (vx < 0f && stickDirBound(leftStick, ControllerMappings.StickDir.LEFT, port)) vx = 0f
        if (vx > 0f && stickDirBound(leftStick, ControllerMappings.StickDir.RIGHT, port)) vx = 0f
        if (vy < 0f && stickDirBound(leftStick, ControllerMappings.StickDir.UP, port)) vy = 0f
        if (vy > 0f && stickDirBound(leftStick, ControllerMappings.StickDir.DOWN, port)) vy = 0f
        when (mode) {
            ControllerMappings.StickMode.ANALOG -> {
                // Radial shaping into the merge layer (flushAnalogAxes writes once
                // per event, after every contributor has been folded in).
                // P1 (port 0): remember this stick's PHYSICAL vector and, when the
                // gyro is driving THIS stick, sum the gyro's signed addend on top so
                // coarse stick aim + fine gyro adjust simultaneously (onGyroAnalog).
                // Stored value is pre-gyro so the sensor path can add gyro cleanly.
                if (port == 0) {
                    val si = if (leftStick) 0 else 1
                    lastPhysStickX[si] = vx
                    lastPhysStickY[si] = vy
                } else {
                    accumStickRadial(vx, vy, leftStick, aXPos, aXNeg, aYPos, aYNeg)
                }
                if (leftStick && ControllerMappings.dpadAsLeftStick()) {
                    // Fold the physical D-pad (HAT) into the left stick so the
                    // D-pad drives analog movement — full deflection, unshaped
                    // (a d-pad press is digital). The HAT is gated out of
                    // dispatchDpadCombined while this is on.
                    val hx = event.getAxisValue(MotionEvent.AXIS_HAT_X)
                    val hy = event.getAxisValue(MotionEvent.AXIS_HAT_Y)
                    if (hx > STICK_DEAD) accumAnalog(aXPos, hx) else if (hx < -STICK_DEAD) accumAnalog(aXNeg, -hx)
                    if (hy > STICK_DEAD) accumAnalog(aYPos, hy) else if (hy < -STICK_DEAD) accumAnalog(aYNeg, -hy)
                }
            }
            ControllerMappings.StickMode.FACE -> {
                sendAxisDigital(vx, posCode = 97, negCode = 99)  // Circle / Square (right/left)
                sendAxisDigital(vy, posCode = 96, negCode = 100) // Cross / Triangle (down/up)
            }
            ControllerMappings.StickMode.DPAD -> {
                // "Stick as D-pad" preset (opt-in; the nightly's default for Joy-Cons).
                // The bit-writes happen in dispatchDpadCombined — the single, change-
                // tracked d-pad owner, keyed off stickModeFor(...)==DPAD — so a DPAD
                // stick and the physical HAT can never release each other. The swap/
                // invert correction above still applied; dispatchDpadCombined re-reads
                // the raw axes for the fold. Nothing to emit here by design.
            }
            ControllerMappings.StickMode.CUSTOM -> {
                // Each direction is bound to any PS2 button (per-player). D-pad targets
                // (19-22) are owned by dispatchDpadCombined() (avoids the release race);
                // emitCustom keeps analog targets proportional, others thresholded.
                fun emit(dir: ControllerMappings.StickDir, value: Float) {
                    val code = ControllerMappings.customStickCode(leftStick, dir, port)
                    emitCustom(code, value.coerceAtLeast(0f), port, leftStick, event.deviceId, dir)
                }
                emit(ControllerMappings.StickDir.RIGHT, vx)
                emit(ControllerMappings.StickDir.LEFT, -vx)
                emit(ControllerMappings.StickDir.DOWN, vy)
                emit(ControllerMappings.StickDir.UP, -vy)
            }
        }
    }

    private fun fireStickHotkeys(ev: MotionEvent) {
        val (hkLeftX, hkLeftY) = leftStickAxes(ev.deviceId)
        fireStickHotkeyAxis(ev, hkLeftX, hkLeftY, true)
        val (hkRightX, hkRightY) = rightStickAxes(ev.deviceId)
        fireStickHotkeyAxis(ev, hkRightX, hkRightY, false)
    }
    private fun fireStickHotkeyAxis(ev: MotionEvent, axisX: Int, axisY: Int, left: Boolean) {
        val x = ev.getAxisValue(axisX)
        val y = ev.getAxisValue(axisY)
        val buttons = buttons(ev.deviceId)
        val dirs = arrayOf(
            ControllerMappings.StickDir.UP to -y, ControllerMappings.StickDir.DOWN to y,
            ControllerMappings.StickDir.LEFT to -x, ControllerMappings.StickDir.RIGHT to x,
        )
        for ((dir, value) in dirs) {
            val code = ControllerMappings.stickHotkeyKeyCode(left, dir)
            val pressed = value > STICK_DIGITAL_THRESHOLD
            if (!buttons.stickEdge(code, pressed)) continue
            if (pressed) {
                buttons.keys.add(code)
                ControllerMappings.matchHotkey(code, buttonsByDevice.heldWith(ev.deviceId))
                    ?.let { runEdgeHotkey(it, ev.deviceId) }
            } else {
                buttons.keys.remove(code)
                releaseFastForwardHold(code, ev.deviceId)
            }
        }
    }

    /** What a hotkey does when its button, trigger or stick direction is pressed. */
    private fun runEdgeHotkey(h: ControllerMappings.SysHotkey, deviceId: Int, customKey: Int? = null) {
        when (h) {
            ControllerMappings.SysHotkey.MENU -> InGameOverlay.toggle()
            ControllerMappings.SysHotkey.SCREENSHOT -> com.armsx2.Screenshots.capture(applicationContext)
            ControllerMappings.SysHotkey.SAVE_STATE -> quickState(currentSaveSlot.value, saving = true)
            ControllerMappings.SysHotkey.LOAD_STATE -> quickState(currentSaveSlot.value, saving = false)
            ControllerMappings.SysHotkey.CYCLE_SLOT -> cycleSaveSlot()
            ControllerMappings.SysHotkey.TEXTURE_DUMP -> {
                val on = runCatching { NativeApp.toggleTextureDumping() }.getOrDefault(false)
                android.widget.Toast.makeText(this,
                    com.armsx2.i18n.I18n.get(if (on) "hotkeys.textureDumping.on" else "hotkeys.textureDumping.off"),
                    android.widget.Toast.LENGTH_SHORT).show()
            }
            ControllerMappings.SysHotkey.FAST_FORWARD -> startFastForwardHold(deviceId, customKey)
            ControllerMappings.SysHotkey.FAST_FORWARD_TOGGLE -> toggleFastForward()
            ControllerMappings.SysHotkey.GYRO_TOGGLE -> toggleGyro()
            ControllerMappings.SysHotkey.PRESSURE_MOD_TOGGLE -> togglePressureModifier()
            ControllerMappings.SysHotkey.TURBO_TOGGLE -> toggleTurbo()
            // From a stick direction only: a button or trigger has the hold follow it down and up
            // (hotkeyKeyEvent, sendTrigger). A stick direction gives no release here, so it toggles.
            ControllerMappings.SysHotkey.GYRO_HOLD -> toggleGyro()
            ControllerMappings.SysHotkey.GYRO_RECENTER -> recenterGyro()
            ControllerMappings.SysHotkey.RES_UP -> stepResolution(1)
            ControllerMappings.SysHotkey.RES_DOWN -> stepResolution(-1)
            ControllerMappings.SysHotkey.ACHIEVEMENTS -> com.armsx2.ui.emulation.EmulationMenuInputController.openAchievements()
            ControllerMappings.SysHotkey.CLOSE_GAME -> confirmCloseGame(quit = false)
            ControllerMappings.SysHotkey.QUIT_APP -> confirmCloseGame(quit = true)
            ControllerMappings.SysHotkey.CLOSE_GAME_NOW -> closeGameNow(quit = false)
            ControllerMappings.SysHotkey.QUIT_APP_NOW -> closeGameNow(quit = true)
            ControllerMappings.SysHotkey.SAVE_AND_EXIT -> closeGame(saveAutosave = true)
            ControllerMappings.SysHotkey.RESET_GAME -> restart()
            ControllerMappings.SysHotkey.SLOW_DOWN -> toggleSlowDown()
            ControllerMappings.SysHotkey.TOGGLE_OSD -> hotkeyToast(InGameOverlay.cycleOsd())
            ControllerMappings.SysHotkey.TOGGLE_KEYBOARD -> toggleSoftKeyboard()
            ControllerMappings.SysHotkey.DISPLAY_REFRESH -> cycleDisplayRefresh()
            ControllerMappings.SysHotkey.SECOND_SCREEN -> toggleSecondScreen()
            ControllerMappings.SysHotkey.SWAP_SCREENS -> toggleSwapScreens()
            ControllerMappings.SysHotkey.PREV_SLOT -> cycleSaveSlot(-1)
            ControllerMappings.SysHotkey.PRESSURE_MOD -> {}
            // Per-slot save/load: same one-shot meaning on a stick edge as on a button.
            else -> if (h in slotHotkeys) fireSlotHotkey(h)
        }
    }

    /** Emit one CUSTOM stick-direction binding given its 0..1 deflection [mag]
     *  toward that direction. D-pad codes (19-22) are skipped — dispatchDpadCombined
     *  owns them; analog codes (110-123) stay proportional; others are thresholded. */
    private fun emitCustom(code: Int, mag: Float, port: Int, srcLeft: Boolean, deviceId: Int, dir: ControllerMappings.StickDir) {
        ControllerMappings.hotkeyForStickCode(code)?.let { hk ->
            if (ControllerMappings.requiresHotkeyChord(hk)) return
            // Distinguish custom assignments from Hotkeys-tab directions.
            val key = -ControllerMappings.stickHotkeyKeyCode(srcLeft, dir)
            val pressed = mag > STICK_DIGITAL_THRESHOLD
            if (!buttons(deviceId).stickEdge(key, pressed)) return
            if (pressed) runEdgeHotkey(hk, deviceId, key)
            else releaseFastForwardHold(key, deviceId)
            return
        }
        if (code in 19..22) return
        if (code in 110..123) {
            // Analog target: shape with the SOURCE stick's feel settings (the stick
            // being physically moved), and contribute to the merge layer instead of
            // writing directly, so a CUSTOM direction can't fight the other stick's
            // ANALOG writer (or a trigger/button bound to the same direction).
            val m = shapeStickMag(mag, srcLeft)
            accumAnalog(code, m)
        } else {
            if (mag > STICK_DIGITAL_THRESHOLD) accumAnalog(code, 1f)
        }
    }

    /** Stick-as-button: press [posCode] / [negCode] once the axis passes the digital
     *  threshold. setPadButton is a state set, so re-sending the same state is a no-op. */
    // [v] is the already-corrected axis value (swap/invert applied by dispatchStick).
    private fun sendAxisDigital(v: Float, posCode: Int, negCode: Int) {
        if (v > STICK_DIGITAL_THRESHOLD) accumAnalog(posCode, 1f)
        if (v < -STICK_DIGITAL_THRESHOLD) accumAnalog(negCode, 1f)
    }

    /** True when any CUSTOM-mode stick has a direction bound to a D-pad code, for
     *  the given player. */
    private fun customTargetsDpad(port: Int): Boolean {
        for (isLeft in booleanArrayOf(true, false)) {
            if (ControllerMappings.stickModeFor(isLeft, port) != ControllerMappings.StickMode.CUSTOM) continue
            for (dir in ControllerMappings.StickDir.values())
                if (ControllerMappings.customStickCode(isLeft, dir, port) in 19..22) return true
        }
        return false
    }

    /** Drive the PS2 D-pad from every non-KeyEvent source that can map to it — the
     *  physical HAT, a stick in DPAD mode, and CUSTOM directions bound to a D-pad
     *  code — through ONE change-tracked owner. Writing all four codes every event
     *  (the old approach) released a held direction whenever the stick re-centered
     *  or another stick emitted an event; tracking our own presses avoids that and
     *  never clobbers a physical D-pad arriving as KeyEvents. */
    private fun dispatchDpadCombined(ev: MotionEvent, port: Int) {
        // When the D-pad drives the left stick, the HAT is folded into the stick
        // in dispatchStick — ignore it here so it doesn't ALSO press the d-pad.
        val dpadAsStick = ControllerMappings.dpadAsLeftStick()
        val hatX = if (dpadAsStick) 0f else ev.getAxisValue(MotionEvent.AXIS_HAT_X)
        val hatY = if (dpadAsStick) 0f else ev.getAxisValue(MotionEvent.AXIS_HAT_Y)
        val hatActive = hatX != 0f || hatY != 0f
        // "Stick as D-pad" preset (StickMode.DPAD, opt-in): a stick in DPAD mode drives
        // the PS2 d-pad through THIS single change-tracked owner (folded via foldStick
        // below) so it can never release — or be released by — the physical HAT. Left
        // stick = AXIS_X/Y, right = AXIS_Z/RZ. dispatchStick's DPAD branch is a no-op by
        // design so there is exactly one writer. The combined owner also still handles
        // the physical HAT and CUSTOM directions bound to a d-pad code.
        val leftDpad = ControllerMappings.stickModeFor(true, port) == ControllerMappings.StickMode.DPAD
        val rightDpad = ControllerMappings.stickModeFor(false, port) == ControllerMappings.StickMode.DPAD
        if (!hatActive && !leftDpad && !rightDpad && !customTargetsDpad(port)) return
        // HAT → D-pad only when that direction is still bound. The physical HAT never
        // flows through the keycode binding path (it arrives as a motion axis), so
        // clearing/reassigning a D-pad direction in the Pad tab was previously ignored
        // here. The custom-stick→D-pad fold below is a SEPARATE binding and stays
        // active even when the physical D-pad is cleared.
        val dpRightBound = ControllerMappings.targetForPhysical(KeyEvent.KEYCODE_DPAD_RIGHT, port) != null
        val dpLeftBound = ControllerMappings.targetForPhysical(KeyEvent.KEYCODE_DPAD_LEFT, port) != null
        val dpDownBound = ControllerMappings.targetForPhysical(KeyEvent.KEYCODE_DPAD_DOWN, port) != null
        val dpUpBound = ControllerMappings.targetForPhysical(KeyEvent.KEYCODE_DPAD_UP, port) != null
        var right = hatX > 0.5f && dpRightBound
        var left = hatX < -0.5f && dpLeftBound
        var down = hatY > 0.5f && dpDownBound
        var up = hatY < -0.5f && dpUpBound

        fun foldStick(axisX: Int, axisY: Int) {
            val x = ev.getAxisValue(axisX)
            val y = ev.getAxisValue(axisY)
            right = right || x > STICK_DIGITAL_THRESHOLD
            left = left || x < -STICK_DIGITAL_THRESHOLD
            down = down || y > STICK_DIGITAL_THRESHOLD
            up = up || y < -STICK_DIGITAL_THRESHOLD
        }
        val (foldLeftX, foldLeftY) = leftStickAxes(ev.deviceId)
        val (foldRightX, foldRightY) = rightStickAxes(ev.deviceId)
        if (leftDpad) foldStick(foldLeftX, foldLeftY)
        if (rightDpad) foldStick(foldRightX, foldRightY)

        // Fold CUSTOM directions that target a D-pad code so they share this owner.
        fun foldCustom(isLeft: Boolean, axisX: Int, axisY: Int) {
            if (ControllerMappings.stickModeFor(isLeft, port) != ControllerMappings.StickMode.CUSTOM) return
            val x = ev.getAxisValue(axisX)
            val y = ev.getAxisValue(axisY)
            fun mark(dir: ControllerMappings.StickDir, active: Boolean) {
                if (!active) return
                when (ControllerMappings.customStickCode(isLeft, dir, port)) {
                    22 -> right = true
                    21 -> left = true
                    20 -> down = true
                    19 -> up = true
                }
            }
            mark(ControllerMappings.StickDir.RIGHT, x > STICK_DIGITAL_THRESHOLD)
            mark(ControllerMappings.StickDir.LEFT, x < -STICK_DIGITAL_THRESHOLD)
            mark(ControllerMappings.StickDir.DOWN, y > STICK_DIGITAL_THRESHOLD)
            mark(ControllerMappings.StickDir.UP, y < -STICK_DIGITAL_THRESHOLD)
        }
        foldCustom(true, foldLeftX, foldLeftY)
        foldCustom(false, foldRightX, foldRightY)

        fun apply(code: Int, on: Boolean) {
            if (on) accumAnalog(code, 1f)
        }
        apply(22, right) // D-pad right
        apply(21, left)  // D-pad left
        apply(20, down)  // D-pad down
        apply(19, up)    // D-pad up
    }

    /** Does this device actually report the given motion axis? InputDevice.getDevice is a
     *  binder call and motion events arrive far too often to query per event, hence the cache. */
    private val axisPresenceCache = HashMap<Long, Boolean>()
    private fun deviceHasAxis(deviceId: Int, axis: Int): Boolean {
        com.armsx2.input.UsbPadInput.hasAxis(deviceId, axis)?.let { return it }
        com.armsx2.input.SonyPadLayout.hasAxis(deviceId, axis)?.let { return it }
        if (axis < 0) return false
        return axisPresenceCache.getOrPut((deviceId.toLong() shl 32) or (axis.toLong() and 0xffffffffL)) {
            runCatching { InputDevice.getDevice(deviceId)?.getMotionRange(axis) }.getOrNull() != null
        }
    }

    /** Which L2/R2 key events duplicate a trigger axis; see dispatchGameplayKey. */
    private val triggerAxisKeys = com.armsx2.input.TriggerAxisKeys()

    /** The hotkey of the trigger [code], also as it is let go: by then it is no longer among the held keys. */
    private fun matchTrigger(deviceId: Int, code: Int, pressed: Boolean): ControllerMappings.SysHotkey? {
        val held = buttonsByDevice.heldWith(deviceId)
        return ControllerMappings.matchHotkey(code, if (pressed) held else held + code)
    }

    private fun sendTrigger(event: MotionEvent, left: Boolean, port: Int, releaseOnly: Boolean = false) {
        // -1 = no trigger axis on this side; its L2/R2 is a key event, key path owns it.
        val raw = triggerTravel(event, left)
        if (raw < 0f) return
        if (raw > TRIGGER_DEAD) triggerAxisKeys.axisMoved(event.deviceId, left)
        // An axis that has never moved isn't this trigger's signal either: the pad sends L2/R2 as
        // keys (an AYN pad in digital trigger mode declares the axes and leaves them at rest).
        // Its resting zero, written below on every motion event, released a held trigger
        // whenever a stick moved. The key path drives it until the axis moves.
        if (!triggerAxisKeys.axisDrives(event.deviceId, left)) return
        val code = triggerKeyCode(left)
        val buttons = buttons(event.deviceId)
        val held = buttons.triggers
        // Hysteresis: a held trigger stays held until it falls well below the press threshold.
        val pressed = raw > (if (held.contains(code)) TRIGGER_RELEASE_THRESHOLD else TRIGGER_DIGITAL_THRESHOLD)

        var ours = false
        if (pressed != held.contains(code)) {
            if (pressed) held.add(code) else held.remove(code)
            ours = buttons.triggerEdge(code, axis = true, down = pressed)
            if (ours && !pressed) releaseFastForwardHold(code, event.deviceId)
            if (ours) matchTrigger(event.deviceId, code, pressed)?.let { hk ->
                when (hk) {
                    ControllerMappings.SysHotkey.PRESSURE_MOD ->
                        com.armsx2.ui.touch.TouchControls.outputs.modifier("pad${event.deviceId}:modifierAxis$code", pressed)
                    ControllerMappings.SysHotkey.GYRO_HOLD -> gyroActive.value = pressed
                    else -> if (pressed) runEdgeHotkey(hk, event.deviceId)
                }
            }
            // Macros are keyed on the physical code too, and the Pad tab now lets a trigger be
            // captured for one. Same both-edges firing as dispatchGameplayKey.
            if (ours) com.armsx2.ui.touch.TouchControls.macroForPhysicalCode(code)?.let { macro ->
                com.armsx2.ui.touch.TouchControls.fireMacro(macro, "pad${event.deviceId}:key$code", pressed) { c, p, owner, range ->
                    sendKeyAction(if (p) KeyEventType.KeyDown else KeyEventType.KeyUp, c, port, owner = owner, macroRange = range)
                }
            }
        }
        // A trigger bound to a hotkey or a macro doesn't also drive the pad — the precedence
        // the key path and emitCustom already apply. The hotkey match is combo-aware, so a
        // trigger that is merely a MODIFIER keeps working as L2/R2.
        if (matchTrigger(event.deviceId, code, pressed) != null) return
        if (com.armsx2.ui.touch.TouchControls.macroForPhysicalCode(code) != null) return

        // Honor the L2/R2 binding: triggers arrive as motion axes, never through the
        // keycode binding path, so clearing/remapping them in the Pad tab was ignored.
        // Resolve the physical trigger keycode to its mapped PS2 target — null = cleared,
        // so the trigger is disabled; otherwise drive the resolved (possibly remapped) code.
        val target = ControllerMappings.targetForPhysical(code, port) ?: return
        // Deadzone off the bottom, re-normalized (so pressure ramps from zero instead of
        // flicking on/off at a hard threshold — the jitter non-Xbox pads showed), then the
        // user's response curve. Same helper the live readout uses.
        // Key and axis reports share the first edge chosen by HotkeyButtons. Continuous
        // travel on a turbo or latch binding would hold the target through its off phase.
        com.armsx2.ui.touch.TouchControls.outputs.routeTrigger(
            ControllerMappings.isTurboTarget(target, port), ControllerMappings.isLatchTarget(target, port), ours,
            edge = {
                val type = if (pressed) KeyEventType.KeyDown else KeyEventType.KeyUp
                dispatchPadEdge(event.deviceId, code, target, type, port)
            },
            travel = { if (!releaseOnly) accumAnalog(target, shapeTrigger(raw, left, port)) },
        )
    }

    /** Set in onPause when the screen goes off (a real sleep), consumed in onResume so the sleep
     *  chime is paired with a wake chime + a brief "Welcome Back!" — never on a plain background. */
    private var wasAsleep = false

    /** Frees a pad's slot in PadRouter when its controller is unplugged / power-cycled, so a
     *  re-enumerated device (a NEW deviceId after AYANEO sleep/wake) re-claims Player 1 instead of
     *  the stale dead id owning it and shunting gameplay to an un-armed pad (#394). Registered in
     *  onCreate and kept alive across pause so the wake-time remove/add is caught.
     *
     *  Also keeps TouchControls.gamepadConnected current, which is what hides the on-screen
     *  controls (Auto mode) and the pause button while a pad is attached. */
    private val inputDeviceListener = object : android.hardware.input.InputManager.InputDeviceListener {
        override fun onInputDeviceAdded(deviceId: Int) {
            com.armsx2.input.SonyPadLayout.forget(deviceId)
            com.armsx2.input.AxisMapping.forget(deviceId)
            com.armsx2.ui.touch.TouchControls.refreshGamepadConnected()
        }
        override fun onInputDeviceChanged(deviceId: Int) {
            com.armsx2.input.SonyPadLayout.forget(deviceId)
            triggerAxisKeys.forgetDevice(deviceId)
            com.armsx2.input.AxisMapping.forget(deviceId)
            com.armsx2.ui.touch.TouchControls.refreshGamepadConnected()
        }
        override fun onInputDeviceRemoved(deviceId: Int) {
            releaseUsbPadInput(deviceId)
            com.armsx2.input.SonyPadLayout.forget(deviceId, removed = true)
            com.armsx2.input.AxisMapping.forget(deviceId)
            com.armsx2.input.PadRouter.forgetDevice(deviceId)
            com.armsx2.ui.touch.TouchControls.refreshGamepadConnected()
        }
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (!hasFocus && instance === this) {
            cancelFastForwardHold()
        }
    }

    override fun onPause() {
        // A window TV mode replaced: it pauses after the new one on the TV has resumed, so the app
        // is not leaving and the game, music and menus carry on.
        if (instance !== this || TvMode.isReplaced(this)) { super.onPause(); return }
        cancelFastForwardHold()
        // Take the second-display panel down with the app. A Presentation is not torn down by the
        // activity stopping, so it otherwise stayed on the external screen while the user was off
        // doing something else (reported).
        runCatching { com.armsx2.SecondScreen.setForeground(applicationContext, false) }
        // DS-lid-style chime when the SCREEN is going off (device sleeping) — gated on isInteractive
        // so a plain background (home / recents, screen still on) stays silent. Fires before we pause
        // audio below so the blip is heard as the device sleeps.
        if ((getSystemService(android.content.Context.POWER_SERVICE) as? android.os.PowerManager)?.isInteractive == false) {
            wasAsleep = true
            com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.SLEEP)
        }
        com.armsx2.navigation.UiNavigator.drawerOpen.value = false
        // Mark backgrounded BEFORE opening the overlay below. open() sets overlayVisible = true,
        // which re-fires the pause-music LaunchedEffect — and without this flag already false, that
        // effect would call start() and play the track on the OS home screen. setForeground(false)
        // also pauses whatever is currently playing.
        com.armsx2.PauseMusic.setForeground(false)
        com.armsx2.ui.ps2.Ps2Music.setForeground(false)
        com.armsx2.ui.ps2.Ps2CdAudio.setForeground(false)
        // Leaving the app (home / recents / slide-out) while a game is running:
        // open the pause OVERLAY instead of a silent pause. A bare pause left
        // users staring at a frozen game with no obvious way back — they had to
        // know to open the menu and tap Resume. open() pauses the VM AND shows
        // the pause menu, so returning lands straight on the Resume button.
        // No-op if the overlay is already up (it already paused the game).
        if (eState.value == EmuState.RUNNING)
            InGameOverlay.open()
        // Persist Vulkan pipeline cache before Android can reap the process.
        // ~VKShaderCache only fires on a clean device teardown, but swipe-kill
        // / OOM-kill skip that path — every cold launch would otherwise
        // re-compile every TFX pipeline from scratch. No-op on OpenGL.
        NativeApp.flushShaderCache()
        // PGO instrument build: flush profile counters so a profiling run survives
        // an Android process kill. No-op in normal builds.
        runCatching { NativeApp.dumpPgoProfile() }
        // Library music must not keep playing out of a backgrounded app — it would sound
        // like the emulator ignoring the home button. Paused, not stopped, so returning
        // to the library picks it back up.
        com.armsx2.LibraryMusic.pause()
        // Pause-menu track was already paused by setForeground(false) at the top of onPause.
        super.onPause()
    }

    override fun onStart() {
        super.onStart()
        // Underclocking holds only while ARMSX2 is in front (AynClocks).
        AynClocks.onForeground(this, true)
        // A game that is running is in view again: its crash marker says foreground (BugReport).
        runCatching { com.armsx2.bugreport.BugReport.onActivityStarted() }
        outOfSight = false
        runCatching { NativeApp.setAppBackgrounded(false) }
        com.armsx2.DiscordPresence.setForeground(true)
        // Keeps the core's microphone list current while microphones are plugged in and out (MicDevices).
        com.armsx2.input.MicDevices.watch(applicationContext)
    }

    // Stopped, not paused: a split-screen or picture-in-picture app is paused but still in sight.
    // The overlay pause opened in onPause keeps the game's audio device running for a quick
    // resume; out of sight that kept Android's audio mixer holding a wakelock overnight with the
    // device locked. Native pauses it for real until onStart. Discord idles too.
    override fun onStop() {
        // A window TV mode replaced (the app now runs in a new one on the TV): the app is not going
        // to the background, so nothing here applies.
        if (instance !== this || TvMode.isReplaced(this)) { super.onStop(); return }
        // Out of sight, so any underclock is lifted; onStart applies it again.
        AynClocks.onForeground(this, false)
        // First, and on disk before anything else here can stall: from now on a death of this
        // process is not one the user was there to see.
        runCatching { com.armsx2.bugreport.BugReport.onActivityStopped() }
        runCatching { NativeApp.setAppBackgrounded(true) }
        outOfSight = true
        runCatching { autosaveOutOfSight() }
        com.armsx2.DiscordPresence.setForeground(false)
        super.onStop()
    }

    override fun onResume() {
        super.onResume()
        runCatching { com.armsx2.SecondScreen.setForeground(applicationContext, true) }
        TvMode.refresh(this)
        // Woke from a real sleep (paired with the onPause sleep chime): play the wake chime + a brief
        // top-left "Welcome Back!". A plain background return never set wasAsleep, so this only fires
        // after an actual screen-off sleep.
        if (wasAsleep) {
            wasAsleep = false
            com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.WAKE)
            if (prefs.getBoolean("ui.hotkeyToasts", true))
                com.armsx2.ui.WelcomeBanner.show(com.armsx2.i18n.I18n.get("app.welcomeBack"))
        }
        // #394 backstop: a controller that slept and woke returns with a NEW deviceId, so drop any
        // pad slot whose device is no longer connected — the re-enumerated pad then re-claims Player 1
        // rather than the dead id silently owning it. (inputDeviceListener catches the live remove;
        // this covers a remove that landed while we were paused / was never delivered.)
        com.armsx2.input.PadRouter.pruneStale(android.view.InputDevice.getDeviceIds())
        // Returning to the foreground: call start(), not resume(). A PERMANENT audio-focus
        // loss (another media app took over — YouTube, iiSU) releases our player entirely,
        // and resume() only un-pauses an existing player, so the music stayed dead until a
        // full app restart (#398-adjacent report). start() rebuilds a released player — and
        // still just un-pauses a merely-paused one — while its own guards keep it a no-op
        // when the setting is off, a VM is running, or that other app is still playing.
        com.armsx2.LibraryMusic.start(this)
        // Back in the foreground: clear the background guard first, THEN restart the pause track if a
        // menu is still up. The LaunchedEffect won't do it — the overlay states didn't change while
        // we were away, so it never re-runs — and start() no-ops until foreground is true again.
        com.armsx2.PauseMusic.setForeground(true)
        com.armsx2.ui.ps2.Ps2Music.setForeground(true)
        com.armsx2.ui.ps2.Ps2CdAudio.setForeground(true)
        if (WindowImpl.overlayVisible.value || WindowImpl.inGameScreen.value != null) {
            com.armsx2.PauseMusic.start(this)
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        // TV mode moving the app to the TV: nothing to launch.
        if (intent.getBooleanExtra(TvMode.EXTRA_TV_MOVE, false)) return
        setIntent(intent)
        handleExternalLaunchIntent(intent)
    }

    override fun onConfigurationChanged(newConfig: android.content.res.Configuration) {
        super.onConfigurationChanged(newConfig)
        // Moving between the handheld and a TV arrives as a configuration change.
        TvMode.refresh(this)
    }

    override fun onDestroy() {
        getSystemService(android.hardware.input.InputManager::class.java)
            ?.unregisterInputDeviceListener(inputDeviceListener)
        // On a CONFIGURATION-driven recreate (e.g. Samsung DeX moving the activity to
        // an external display, density/uiMode change) Android destroys+recreates us.
        // Do NOT tear down the native VM or hard-kill the process then — that races the
        // recreate and crashes ("this app has a bug"). Only shut down on a real finish.
        if (isChangingConfigurations()) {
            super.onDestroy()
            return
        }
        // The window TV mode replaced: the app lives on in the new one, so no shutdown.
        if (instance !== this || TvMode.isReplaced(this)) {
            super.onDestroy()
            return
        }
        // Any underclock ends with the app.
        runCatching { AynClocks.restore() }
        // Real finish only — a configuration recreate must NOT tear the second-display panel
        // down (it would flicker away and rebuild on every rotation/density change).
        runCatching { com.armsx2.SecondScreen.release(applicationContext) }
        runCatching { autosaveBeforeFinish() }
        NativeApp.shutdown()
        // The game was stopped by the app's own exit. The VM thread's own clear races the kill
        // below, so do it here, where it is certain to run before the process goes.
        runCatching { com.armsx2.bugreport.BugReport.clearCrashMarker() }
        super.onDestroy()

        val appPid = Process.myPid()
        Process.killProcess(appPid)
    }

    private fun handleExternalLaunchIntent(intent: Intent?) {
        val extras = com.armsx2.LaunchExtras.of(applicationContext, intent)
        val raw = extractLaunchUri(intent) ?: return launchFromIntent(null, extras)
        persistReadGrant(intent, raw)
        prepareSelection(raw, extras)
    }

    protected var selectionJob: Job? = null

    /** A slow document provider must not replace a later selection or block controller input. */
    private fun prepareSelection(uri: Uri, extras: com.armsx2.LaunchExtras.Extras?) {
        selectionJob?.cancel()
        selectionJob = lifecycleScope.launch {
            val selection = withContext(Dispatchers.IO) { LaunchFiles.resolve(this@MainActivityRuntime, uri) }
            selectionJob = null
            val selected = selection.uri.toString()
            when {
                selection.problem != null -> showSelectionProblem(selection.problem)
                extras != null -> launchFromIntent(selected, extras)
                else -> launchGame(selected)
            }
        }
    }

    private fun extractLaunchUri(intent: Intent?): Uri? {
        if (intent == null)
            return null

        intent.data?.let { return it }

        val stream: Uri? = if (Build.VERSION.SDK_INT >= 33) {
            intent.getParcelableExtra(Intent.EXTRA_STREAM, Uri::class.java)
        } else {
            @Suppress("DEPRECATION")
            intent.getParcelableExtra(Intent.EXTRA_STREAM) as? Uri
        }
        stream?.let { return it }

        intent.clipData?.takeIf { it.itemCount > 0 }?.getItemAt(0)?.uri?.let { return it }

        for (key in listOf("path", "game", "rom", "uri", "android.intent.extra.STREAM")) {
            val value = intent.getStringExtra(key)?.takeIf { it.isNotBlank() } ?: continue
            return value.toUri()
        }

        return null
    }

    private fun persistReadGrant(intent: Intent?, uri: Uri) {
        if (uri.scheme != "content" || intent == null)
            return

        val flags = intent.flags
        if ((flags and Intent.FLAG_GRANT_READ_URI_PERMISSION) == 0 ||
            (flags and Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION) == 0)
            return

        runCatching {
            contentResolver.takePersistableUriPermission(
                uri,
                Intent.FLAG_GRANT_READ_URI_PERMISSION,
            )
        }
    }
}
