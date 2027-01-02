package kr.co.iefriends.pcsx2;

import android.content.ContentResolver;
import android.content.Context;
import android.net.Uri;
import android.os.Build;
import android.os.Handler;
import android.os.ParcelFileDescriptor;
import android.os.Looper;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.os.VibratorManager;
import android.view.InputDevice;
import android.view.Surface;

import com.armsx2.BiosInfo;
import com.armsx2.EmuState;
import com.armsx2.runtime.MainActivityRuntime;

import java.io.File;
import java.lang.ref.WeakReference;

public class NativeApp {
	// One core for every kernel page size: the core reads the page size when it loads.
	static {
		try {
			System.loadLibrary("emucore");
			hasNoNativeBinary = false;
			System.out.println("PCSX2_LOAD emucore");
		} catch (UnsatisfiedLinkError e) {
			hasNoNativeBinary = true;
			System.err.println("PCSX2_LOAD_FAILED emucore: " + e.getMessage());
		}
	}

	public static boolean hasNoNativeBinary;


	protected static WeakReference<Context> mContext;
	public static Context getContext() {
		return mContext != null ? mContext.get() : null;
	}

	public static void initializeOnce(Context context) {
		mContext = new WeakReference<>(context);

		// Compute the app's externalFilesDir up front — it's the BIOS
		// folder (always app-owned + writable, where the setup wizard's
		// finishBiosStep deposits the BIOS file) and the fallback for
		// DataRoot when the user hasn't picked one.
		File externalFilesDir = context.getExternalFilesDir(null);
		if (externalFilesDir == null) {
			externalFilesDir = context.getDataDir();
		}

		// DataRoot: the folder MainActivityRuntime.kickoffEmucoreInit pinned. It is
		// decided there, once, so the core and every Kotlin screen use the same folder;
		// deciding again here could come out differently and split the player's saves
		// across two folders.
		String dataPath = MainActivityRuntime.Companion.currentInitDataRoot();
		if (dataPath == null || dataPath.isEmpty()) {
			dataPath = externalFilesDir.getAbsolutePath();
		}

		// BIOS folder: the directory that actually holds the configured BIOS file.
		// The setup wizard (and the migration in MainActivityRuntime.kickoffEmucoreInit) keep the
		// BIOS in app-private internal storage — NOT under a custom/SD data root —
		// because the native FileSystem APIs can't reliably open a BIOS off a
		// removable/SAF volume on Android 11+ (that made a data-root-on-SD game fail
		// VM init and bounce back to the library). Falls back to externalFilesDir/bios
		// (always app-owned + readable), matching that decoupled-BIOS design.
		String biosFolder = MainActivityRuntime.Companion.biosFolderPosix();
		if (biosFolder == null || biosFolder.isEmpty()) {
			biosFolder = externalFilesDir.getAbsolutePath() + java.io.File.separator + "bios";
		}

		// A user-selected data root can be on shared storage. Keep debugger grants internal.
		File grants = new File(context.getFilesDir(), "pine");
		String privateDir = "";
		if (grants.isDirectory() || grants.mkdir()) {
			try {
				android.system.Os.chmod(grants.getAbsolutePath(), 0700);
				privateDir = grants.getAbsolutePath();
			} catch (android.system.ErrnoException e) {
				android.util.Log.w("NativeApp", "Cannot secure the PINE grant directory", e);
			}
		}
		initialize(dataPath, biosFolder, privateDir, android.os.Build.VERSION.SDK_INT);

		// Replay a host override that arrived via broadcast while the native
		// library was not yet loaded.
		com.armsx2.RetroAchievementsHostOverrideReceiver.applyPending(context);
	}

	public static native void initialize(String path, String biosFolder, String privateDir, int apiVer);

	// PGO instrument build only: flush collected profile counters to disk.
	// No-op in normal builds (the native impl is empty without -fprofile-generate).
	public static native void dumpPgoProfile();

	/** The tweakable parameters a .slangp preset declares, as JSON, or null if it can't be
	 *  read (no librashader in this build, or an unreadable preset). Pure file parsing — no
	 *  renderer or running game needed. */
	public static native String shaderPresetParams(String presetPath);

	/** Queues parameter values for the running shader chain; the GS thread applies them on
	 *  its next frame. Safe to call from any thread, and safe with no VM or renderer up —
	 *  the values just sit there until a chain reads them.
	 *
	 *  [names]/[values] are parallel arrays of assignments, NOT the chain's full state:
	 *  a parameter left out keeps what the chain has, so resetting one means sending its
	 *  initial value rather than omitting it. [presetPath] must be the preset the values
	 *  were read off, so a stale set can't land on a chain that has moved on. */
	public static native void setShaderChainParams(String presetPath, String[] names, float[] values);

	// Save a GS dump (.gs of GPU commands) to the snaps folder for diagnosing
	// rendering bugs. frames <= 0 captures a single frame.
	public static native void captureGsDump(int frames);
	/** PNG screenshot into the snapshots folder. No-op with no VM. */
	public static native void saveScreenshot(String pngPath);

	/**
	 * GS dump with the output location chosen by the caller, for the problem report. Queues a dump
	 * of the next [frames] frames whose bundle will be "[basePath].gs.zip" (anything after a
	 * trailing .gs.zip/.gs/.png on [basePath] is dropped). The zip appears whole once the dump has
	 * closed, so the caller polls for it. Needs a running VM that draws frames: a paused game never
	 * opens the dump, so resume it and wait. Blocks until the GS thread has taken the request; not
	 * for the UI thread. False if there is no VM or a snapshot is already pending.
	 */
	public static native boolean captureGsDumpTo(String basePath, int frames);

	/**
	 * Where the dump queued by captureGsDumpTo has got to, as {phase, vsyncsToOpen, vsyncsToRecorded}
	 * (null if the array could not be allocated). Phase: 0 idle, 1 queued, 2 recording, 3 packing
	 * (every frame is recorded, the zip is still being built), 4 done. The vsync counts are GS
	 * vsyncs since the request, 0 until known. Cheap and safe from any thread.
	 */
	public static native long[] getGsDumpStatus();

	/**
	 * Writes a save state to [path] and nowhere else: it never touches the numbered slots, the
	 * autosave or their backups. Refused (false) while the memory card is busy, with no game CRC
	 * or with no VM. Blocks until the file is complete; not for the UI thread.
	 */
	public static native boolean saveStateToPath(String path);

	/**
	 * The GS driver report (the same JSON that sits beside a GS dump) written to [jsonPath]. Works
	 * with no game running; the renderer sections are then empty. Blocks; not for the UI thread.
	 */
	public static native boolean writeSystemReport(String jsonPath);

	/** What the last Vulkan load was asked for and what it got, as JSON. Works with no game. */
	public static native String getCustomDriverStatus();

	/** fps, speed, thread usage and frame times as JSON. {"valid":false} with no VM. */
	public static native String getPerfSnapshot();

	/** The display-timing decisions of this game session as JSON, for a problem report. */
	public static native String getPanelReport();

	/** Whether the panel lock would follow with the screen at the game's own rate, so that the app asks for it. */
	public static native boolean panelLockWantsMode();

	/** The surface asked Android for this refresh rate (0 withdraws); kept in memory for reports. */
	public static native void notePanelVote(float hz, boolean accepted);

	/**
	 * Live clock state as JSON: per-core current/rated/policy kHz and governor, GPU current and
	 * maximum clock with its governor, and the thermal zones. Works with no game running, and
	 * unlike the perf snapshot the policy fields do not depend on load. File reads only.
	 */
	public static native String getPowerSnapshot();

	// ADPF (PerformanceHintManager): hint the OS to clock the EE/GS threads' cores up toward
	// the frame deadline instead of the DVFS governor under-clocking emulation. Applies live;
	// no-op below API 33. Persisted app-side (pref "ui.adpf") and re-applied at startup.
	public static native void setAdpfEnabled(boolean enabled);

	/**
	 * Push one EmuCore setting into the base settings layer. Mirrors
	 * pcsx2-qt's Settings save flow — Host::SetBase*SettingValue sticks
	 * in s_settings_interface. type ∈ {"bool","int","float","string"};
	 * value is the stringified payload (e.g. "true", "2", "2.5").
	 *
	 * Setting writes here are NOT live until commitSettings() is called.
	 * Batch the writes, then commit once so the VM applies them atomically.
	 */
	public static native void setSetting(String section, String key, String type, String value);

	/**
	 * Apply queued settings to a running VM (and the GS thread). Calls
	 * VMManager::ApplySettings + MTGS::ApplySettings. No-op when no VM
	 * is running — settings still take effect on the next runVMThread
	 * because they were pushed to the persistent base settings layer.
	 *
	 * With a VM running this queues the apply on the emulator's CPU thread and
	 * returns without waiting for it: a renderer-init setting can hold that thread
	 * for seconds. Native calls made after it that also go through the CPU thread
	 * (live GS pokes, OSD flags, pause and resume) run after the apply.
	 *
	 * Some settings need a VM restart (recompiler enables, EE cycle rate);
	 * the UI layer should flag those.
	 */
	public static native void commitSettings();

	/** Diagnostic: write a line to the native emulog (Console) so it shows in the in-app
	 *  Save Log export. Used by the Joy-Con input diagnostic; no-ops if the console isn't open. */
	public static native void emulog(String msg);

	/** True while the core has logs/emulog.txt open for writing. It opens the file when the app
	 *  starts and again at the boot of each game after the first, and closes it when a game ends.
	 *  A caller that wants to move the file must wait until this is false. */
	public static native boolean isEmulogOpen();

	public static native int reloadPatches();
	public static native boolean reloadTextureReplacements();

	// ---- texture-pack tar+zstd streaming decoder ----------------------------------------------
	// Strict single-frame zstd decoder used by the texture-pack installer (plan
	// 2026-09-06-0905). Handles are opaque and thread-confined: create, drive, close on ONE
	// thread, always through a try/finally. Any error poisons the handle; a poisoned handle
	// rejects further decode calls and must still be closed exactly once.

	/**
	 * Creates a decoder whose cumulative decompressed output is capped at [maxOutputBytes]
	 * (positive, at most 16 GiB). The zstd window is capped at 2^27 bytes before initialization.
	 * Returns an opaque handle, or 0 on failure (never throws).
	 */
	public static native long zstdDecoderCreate(long maxOutputBytes);

	/**
	 * Streams one bounded step (at most 256 KiB of input consumed and output produced).
	 *
	 * [status] must be long[3]: 0 = input consumed, 1 = output produced, 2 = 1 once the frame
	 * has completed (from then on the decoder rejects further calls). Input not consumed stays
	 * buffered natively; feed more with subsequent calls. Returns the produced byte count, or -1
	 * after poisoning (truncation, corruption, dictionary-required, oversized window, trailing
	 * bytes, output-cap breach). Never throws.
	 */
	public static native int zstdDecoderDecode(long handle, byte[] in, int inOff, int inLen,
		byte[] out, int outOff, int outLen, long[] status);

	/** Frees the decoder. Safe to call with 0; must be called exactly once per created handle. */
	public static native void zstdDecoderDestroy(long handle);

	/**
	 * Set which named patches/cheats are enabled (the [Patches]/[Cheats]
	 * "Enable" list PCSX2 actually applies). Pass ALL of the game's entry names
	 * for that category plus the selected subset; persisted, then call
	 * {@link #reloadPatches()} to apply. Writing the .pnach file alone is NOT
	 * enough — a patch is inert unless its name is enabled here.
	 * <p>
	 * {@code disabledNames}, of allNames too, go in the "Disable" list. It holds off a patch that runs
	 * without being enabled by name: by the widescreen or no-interlacing option, or for an arcade game.
	 * <p>
	 * {@code serial} and {@code crc} (hex digits) name the game, null for the running one. False, with
	 * nothing switched on, when that does not say which game's list it is: the global list counts for
	 * every game, so names are only ever taken out of it.
	 */
	public static native boolean setEnabledPatches(boolean cheats, String[] allNames, String[] enabledNames, String[] disabledNames, String serial, String crc);
	/** The names in a game's "Enable" or "Disable" list, as {@link #setEnabledPatches} stores them and the core reads them. */
	public static native String[] getPatchNames(boolean cheats, boolean disabled, String serial, String crc);
	/**
	 * The pnach files compiled into the core whose names start with {@code prefix}, ignoring case:
	 * name, text, name, text, and so on, each as the file's bytes. Needs no running game.
	 */
	public static native byte[][] getBundledPnachFiles(String prefix);
	/**
	 * One-time repair: drop the GLOBAL [Patches]/[Cheats] "Enable" lists.
	 * <p>
	 * Older builds filled these automatically just by opening the Patch Manager, and because
	 * patches are enabled by NAME those entries armed the same-named group in the bundled pnach
	 * archive for every game. Per-game lists are left alone. Call once, gated on a pref.
	 */

	// ---- USB lightgun (GunCon 2) ----------------------------------------------
	/** GunCon2 binding ids, from pcsx2/USB/usb-lightgun/guncon2.cpp. */
	public static final int GUNCON_C = 1;
	public static final int GUNCON_B = 2;
	public static final int GUNCON_A = 3;
	public static final int GUNCON_DPAD_UP = 4;
	public static final int GUNCON_DPAD_RIGHT = 5;
	public static final int GUNCON_DPAD_DOWN = 6;
	public static final int GUNCON_DPAD_LEFT = 7;
	public static final int GUNCON_TRIGGER = 13;
	public static final int GUNCON_SELECT = 14;
	public static final int GUNCON_START = 15;
	/** Fires a deliberately off-screen shot — how these games are reloaded. */
	public static final int GUNCON_SHOOT_OFFSCREEN = 16;
	public static final int GUNCON_RECALIBRATE = 17;

	/**
	 * Set the emulated device in a USB port. {@code type} is a core type name
	 * ("guncon2", "None", ...); port is 0 or 1. A running game gets the device plugged
	 * in straight away, but a restart is still recommended: many games only look for USB
	 * devices at boot.
	 */
	public static native void usbSetDeviceType(int port, String type);

	/**
	 * Every USB device the core can emulate. Records are separated by U+001E, and each record is
	 * {@code typeName} U+001F {@code displayName} then one U+001F-separated entry per subtype.
	 * Enumerated from the core's own registry, so the list cannot drift from what it supports.
	 */
	public static native String usbDeviceTypes();

	/** Pick a subtype for whatever device is in {@code port}; devices without subtypes ignore it. */
	public static native void usbSetDeviceSubtype(int port, int subtype);

	// ---- EyeToy camera (Controls, USB Devices) ---------------------------------

	/** The device's cameras as one {@code "<camera id>\t<facing>"} per line, the facing numbered as
	 *  camera2 numbers it (0 front, 1 back, 2 external). Read by EyeToyCamera. */
	public static native String eyeToyCameras();

	/** The camera id the EyeToy on {@code port} sees through, empty for the default. */
	public static native String usbEyeToyCamera(int port);

	/** Store the camera for the EyeToy on {@code port}; an EyeToy in a running game switches to it. */
	public static native void usbSetEyeToyCamera(int port, String id);

	/** The screen's turn from the device's natural orientation, in degrees, which a built-in
	 *  camera's picture is turned back by. Pushed by EmulationSurface. */
	public static native void setCameraDisplayRotation(int degrees);

	/** Called from native (the camera's own thread) when a game starts the EyeToy and the camera
	 *  permission is not held: the app asks for it. Nothing may escape: native makes no exception
	 *  check beyond clearing one. */
	public static void onEyeToyCameraWanted() {
		try {
			com.armsx2.input.EyeToyCamera.INSTANCE.wanted();
		} catch (Throwable t) {
			android.util.Log.e("ARMSX2", "onEyeToyCameraWanted failed", t);
		}
	}

	/** Called from native (the thread that emulates the USB) when a game changes the lamps of the Buzz
	 *  controller in {@code port}. Bit 0 of {@code lights} is buzzer 1. */
	public static void onBuzzLights(int port, int lights) {
		try {
			com.armsx2.input.BuzzUsb.INSTANCE.lights(port, lights);
		} catch (Throwable t) {
			android.util.Log.e("ARMSX2", "onBuzzLights failed", t);
		}
	}

	// ---- Microphone (Audio settings) -------------------------------------------

	/** The phone's microphones as one {@code "<Android device id>\t<name>"} per line, where the name is
	 *  what the settings store. Android lists input devices to Java only and re-ids a device on every
	 *  plug-in, so this goes again before each game starts and whenever one comes or goes. */
	public static native void setMicDevices(String list);

	/** Start the microphone test: opens the capture a game gets (the Oboe source device) for {@code device}. */
	public static native boolean micTestStart(String device);

	/** How loud what arrived since the last call was, 0 to 1 over -60 to 0 dBFS; -1 with no test running. */
	public static native float micTestLevel();

	/** Stop the microphone test and release the capture. */
	public static native void micTestStop();

	/** Aim, as a fraction (0..1) of the screen area the game surface covers. Native scales it
	 *  to the surface buffer, which can have fewer pixels than the screen. */
	public static native void usbLightgunAim(float x, float y);

	/** Press/release one GUNCON_* binding on a port. */
	public static native void usbLightgunButton(int port, int bind, boolean pressed);

	/** Cabinet controls, from the core's JVS_MODE (pcsx2/DEV9/ACJV.h). */
	public static final int ARCADE_MODE_GENERIC = 0;
	public static final int ARCADE_MODE_LIGHTGUN = 1;
	public static final int ARCADE_MODE_FIGHTING = 2;
	public static final int ARCADE_MODE_RACING = 3;
	public static final int ARCADE_MODE_DRUM = 4;
	public static final int ARCADE_MODE_TOUCH = 5;
	public static final int ARCADE_MODE_STANDARD = 6;
	public static final int ARCADE_MODE_TWINSTICK = 7;

	/**
	 * Where the files an .acgame names were found (boot ELF, media image, SRAM file), as paths or
	 * content:// URIs, for the next runVMThread only. A null or empty one is looked for next to the
	 * .acgame, which only works for a plain path.
	 */
	public static native void setArcadeLaunchFiles(String elf, String media, String sram);

	/** Why the last runVMThread could not boot, or "" when it did. */
	public static native String getLastBootError();

	/** The core's VMBootResult for the last runVMThread that could not boot, BOOT_RESULT_SUCCESS when it did. */
	public static native int getLastBootResult();

	/** File failure within a failed boot. The native reader supplies the reason before translation. */
	public static native int getLastBootFileError();
	public static final int FILE_UNAVAILABLE = 1;
	public static final int FILE_DENIED = 2;
	public static final int FILE_EMPTY = 3;
	public static final int FILE_SIZE_UNKNOWN = 4;
	public static final int FILE_UNRECOGNIZED = 5;
	public static final int FILE_READ_FAILED = 6;

	// VMBootResult values (pcsx2/VMManager.h); native-lib.cpp asserts they match.
	public static final int BOOT_RESULT_SUCCESS = 0;
	public static final int BOOT_RESULT_FAILURE = 1;
	/** No BIOS is set up, or the one that was is gone, and the BIOS folder has no other. */
	public static final int BOOT_RESULT_BIOS_NOT_FOUND = 3;
	/** The BIOS file is there but could not be read, or is not a PS2 BIOS. */
	public static final int BOOT_RESULT_BIOS_NOT_USABLE = 4;

	/** The cabinet controls (ARCADE_MODE_*) the core gives a game ID such as NM00004. */
	public static native int arcadeModeForGameId(String gameId);

	public static native boolean isArcadeSession();

	/** A coin in player 1's (0) or player 2's (1) slot. */
	public static native void arcadeInsertCoin(int player);

	/** Holds or lets go of the cabinet's Service button. */
	public static native void arcadeService(boolean pressed);

	/** Flips the board's Test switch (the game's test menu). */
	public static native void arcadeToggleTest();
	/** The running arcade game's card reader, "" for none (fields in native-lib.cpp's arcadeCardInfo). */
	public static native String arcadeCardInfo();
	public static native String arcadeCardList();
	public static native boolean arcadeCardInsert(int slot, String name);
	public static native boolean arcadeCardEject(int slot);
	public static native String arcadeCardCreate(String name, int region);
	public static native boolean arcadeCardDelete(String name);

	public static native boolean arcadeTestModeOn();

	/** Whether a BIOS file is an arcade board's (COH-H). */
	public static native boolean isArcadeBios(String path);

	/** The board whose BIOS the arcade game needs when none of the arcade BIOS files there runs it
	 *  ("System 246" for Battle Gear 3, which rejects the System 256 one), else "": the core's choice at boot. */
	public static native String getArcadeBiosNeed(String gameId);

	/** The jobs the pad's buttons do on an arcade game's cabinet, for the Arcade controls settings:
	 *  "mode\tN" first, then a job a line (name, default pad keys, fixed), as native-lib.cpp says. */
	public static native String getArcadeControls(String gameId);

	/** The player's own layout for the arcade game being played: pairs of pad keys (a button, then the
	 *  button whose job it does, -1 for none). Null or empty: the cabinet's own layout. */
	public static native void setArcadeRemap(int[] pairs);

	/** Every arcade game the database knows, one per line: game ID, name, board (System246,
	 *  System256 or System SUPER256) and media (CD, DVD or HDD), tab separated. */
	public static native String getArcadeGames();

	public static native String getGameTitle(String path);
	public static native String getGameSerial();
	public static native String getGameCRC();
	public static native float getFPS();
	public static native float getInternalFPS();
	/** Current game's nominal emulated refresh (~59.94 NTSC / 50 PAL), or 0 without a VM. */
	public static native float getNominalFrameRate();

	/** The rest of the in-game OSD's figures, for the second-screen panel. All return 0 with
	 *  no VM running rather than the last value, so an idle panel reads as idle. */
	/** Push device temperatures to the performance overlay. ARMSX2_THERMAL_NONE means
	 *  "no reading" — the overlay then omits that figure rather than drawing a zero. */
	public static native void setThermals(float cpu, float gpu, float battery, boolean show);

	public static native float getVPS();
	public static native float getEmuSpeedPercent();
	public static native float getCpuThreadUsage();
	public static native float getGsThreadUsage();
	public static native float getGpuUsage();
	public static native float getAverageFrameTime();

	/** Build version string from BuildVersion::GitRev — formatted as
	 *  "GitTagHi.GitTagMid.GitTagLo.ARMSX2Build-SNAPSHOT". Used by the
	 *  setup wizard + in-game overlay branding so the displayed version
	 *  tracks the C++ constants without a Kotlin-side hardcoded copy. */
	public static native String getBuildVersion();

	public static native String getPauseGameTitle();
	public static native String getPauseGameSerial();

	/** Snapshot the current game's achievements as JSON for the in-game
	 *  overlay's right-side panel. See Achievements::GetAchievementsAsJSON
	 *  in the C++ side for the schema. Returns the empty-state payload
	 *  (active=false, items=[]) when no game is loaded or not logged in. */
	public static native String getAchievementsJSON();

	/** RetroAchievements hash for a disc image, computed without booting it — the key used to look a
	 *  game up in RA's game list so the library can show progress for games never played. Empty
	 *  string if the image is unreadable, has no PS2 boot ELF, or a VM is currently running (it
	 *  repoints the global CDVD, so it declines rather than disturb a live game). Reads the disc:
	 *  call off the UI thread. */
	public static native String getAchievementsHashForPath(String imagePath);

	/** The achievement sets RetroAchievements loads for the signed-in player with the disc of this
	 *  hash ({@link #getAchievementsHashForPath}), each with the game id its achievements are listed
	 *  under on the site: {"sets":[{"id","gameId","type","title"}]}, type 0 the game's own set, 1 a
	 *  bonus set. Empty when signed out or on a failure. Waits on the network: off the UI thread. */
	public static native String getAchievementSetsForHash(String hash);

	/** Live RetroAchievements rich-presence string. Recomputed every
	 *  second on the native side from the game's RAM. Empty when no game,
	 *  no client, or RP not supported by the loaded set. */
	public static native String getRichPresence();

	/** RetroAchievements password login. Returns null on success or a
	 *  human-readable error string. Synchronous — runs the HTTP login
	 *  request to completion, may take a few seconds. Callers MUST
	 *  dispatch off the Main thread (Dispatchers.IO from Compose).
	 *  After success the next getAchievementsJSON poll will reflect
	 *  loggedIn=true; no separate callback wiring needed. */
	public static native String loginAchievements(String username, String password);

	/** RetroAchievements logout. Idempotent. Waits for the CPU thread, which can be busy for
	 *  seconds: callers MUST dispatch off the Main thread. */
	public static native void logoutAchievements();

	/** Gives the unlocks and scores that are on their way to RetroAchievements up to that many
	 *  seconds to arrive, those of a game that has ended too. Returns at once when there are none, and
	 *  false when some are still on their way. Callers MUST dispatch off the Main thread. */
	public static native boolean flushAchievements(float seconds);

	/** True iff the rcheevos hardcore flag is currently set. The Kotlin
	 *  achievements panel polls this for the badge / button colour. */
	public static native boolean isHardcoreMode();

	/** Toggle a RetroAchievements presentation option. {@code key} is one of
	 *  "notifications", "leaderboardNotifications", "overlays", "lbOverlays",
	 *  "soundEffects" (mapped native-side to the [Achievements] INI key).
	 *  Persists + applies live; current values are reported in
	 *  {@link #getAchievementsJSON}. */
	public static native void setAchievementsOption(String key, boolean enabled);

	public static native void setAchievementsOptionInt(String key, int value);

	// Custom achievement-unlock sound. `path` is an app-private absolute file the
	// MediaPlayer can read; an empty string clears it back to the bundled default.
	public static native void setAchievementsUnlockSound(String path);

	/** Repoint the RetroAchievements client at a loopback proxy. Persists
	 *  the [Achievements] Host setting (read by CreateClient) and rebuilds
	 *  the client so a running session picks up the new host. The core
	 *  keeps hardcore off while it is set. */
	public static native void setAchievementsHostOverride(String host);

	/** Drop the host override set by {@link #setAchievementsHostOverride}
	 *  and rebuild the client. */
	public static native void clearAchievementsHostOverride();

	/** True iff the GS is currently in a HW renderer (OGL/VK), false for
	 *  SW. Mirrors GSIsHardwareRenderer() from the GS thread. Polled by
	 *  the in-game overlay's renderer pill so emucore-driven swaps
	 *  (e.g. SoftwareRendererFMVHack) stay in sync with the UI. */
	public static native boolean isHardwareRenderer();

	/** Master OSD toggle — flips every OsdShow* bit we enable at first
	 *  init. Backs the in-game overlay's OSD pill. */
	public static native void osdShowAll(boolean enabled);

	// Live-only OSD flag apply (no persist) — lets the OSD on/off hotkey hide/restore stats
	// without clobbering the user's saved per-stat selection.
	public static native void osdApplyFlags(boolean fps, boolean vps, boolean speed, boolean cpu,
		boolean gpu, boolean res, boolean gsStats, boolean frameTimes, boolean hwInfo,
		boolean version, boolean settings, boolean inputs);

	/** Per-element OSD toggles (Performance Overlay tab). Apply live via
	 *  EmuConfig.GS + MTGS::ApplySettings; persistence to base is done on
	 *  the Kotlin side via setSetting. Disabling GPU also stops the GPU
	 *  timing queries (real perf win), see GS.cpp. */
	public static native void osdShowFPS(boolean enabled);
	public static native void osdShowVPS(boolean enabled);
	public static native void osdShowSpeed(boolean enabled);
	public static native void osdShowCPU(boolean enabled);
	public static native void osdShowGPU(boolean enabled);
	public static native void osdShowResolution(boolean enabled);
	public static native void osdShowGSStats(boolean enabled);
	public static native void osdShowFrameTimes(boolean enabled);
	public static native void osdShowHardwareInfo(boolean enabled);
	public static native void osdShowMessages(boolean enabled);
	public static native void osdShowGpuStats(boolean enabled);
	public static native void osdShowVersion(boolean enabled);
	public static native void osdShowSettings(boolean enabled);
	public static native void osdShowInputs(boolean enabled);
	/** OSD size (percentage; 25–500, 100 = normal). Applies live via MTGS. */
	public static native void osdSetScale(float scale);

	/** OSD text colour as 0xRRGGBB; 0 = default white. */
	public static native void osdSetColor(int rgb);

	/** Per-game settings export — writes only the keys that differ from global
	 *  into gamesettings/<serial>_<CRC>.ini for the running game (sparse, like
	 *  PCSX2's desktop UI). Stream: gameIniBeginWrite() once, gameIniPut() per
	 *  override key, gameIniCommitWrite() to save (or delete when empty). */
	public static native boolean gameIniBeginWrite();
	/** VM-less variant of {@link #gameIniBeginWrite()}: targets a game's INI by serial (globbing
	 *  gamesettings/&lt;serial&gt;_*.ini) when nothing is running, so a per-game Reset from the
	 *  library can still clear a stale, in-game-written override file. Returns false when no such
	 *  file exists — there is then nothing to rewrite and the caller should skip the put/commit. */
	public static native boolean gameIniBeginWriteForSerial(String serial);

	/** Where host: reads from. The single source of truth -- do NOT rebuild this path in
	 *  Kotlin: DataRoot and the user-facing system-directory preference differ whenever the
	 *  data folder is on an SD card. */
	public static native String getHostfsDir();

	/** Copy an ISO's files into hostfs/&lt;subdir&gt;/ so a host:-loading ELF can read them.
	 *  Android cannot mount an ISO, so the app has to do this itself. Returns how many files
	 *  were written and how many could not be, or null when the disc could not be read at
	 *  all. Must not be called while a game is running. */
	public static native int[] extractIsoToHostfs(String isoPath, String subdir);

	/** Pair a boot ELF with the disc it needs -- desktop's "Properties -> Disc Path".
	 *  Without it VMManager boots the ELF with NoDisc and a game that reads from the disc
	 *  hangs on its loading screen. Pass an empty discPath to clear the pairing.
	 *  Returns false when the file is not a readable ELF or yields no CRC. */
	public static native boolean setElfDiscOverride(String elfPath, String discPath);

	/** The disc currently paired with elfPath, or "" when there is none. */
	public static native String getElfDiscOverride(String elfPath);
	public static native void gameIniPut(String section, String key, String value);
	public static native boolean gameIniCommitWrite();
	/** Keep section/key in the INI being written even if nothing was put for it: the key's
	 *  presence is what tells the core the player decided that setting for this game, so the
	 *  game database leaves it alone. The value is filled in natively at commit. */
	public static native void gameIniClaim(String section, String key);
	/** Same stream as {@link #gameIniBeginWrite()}, but held until the core loads this game's
	 *  settings at boot: at launch the file cannot be named yet (its name carries the disc CRC).
	 *  Written once, just before the core reads it. */
	public static native boolean gameIniBeginStage(String serial);
	/** Drop anything staged by {@link #gameIniBeginStage(String)}. */
	public static native void gameIniClearStage();
	/** Reload the running game's INI on the CPU thread. Apply a pacing-only change there
	 *  or leave a full settings change to the following {@link #commitSettings()}. */
	public static native void reloadGameSettingsLayer(boolean pacingOnly);

	/** What auto-tune changed for a game, one readable line each, then the steps it tried without
	 *  benefit. Empty when it changed nothing. [serial] names the game: the running one, else the
	 *  one settings file on disk for that serial (blank = the running game). */
	public static native String[] autoTuneDescribe(String serial);
	/** Puts back what auto-tune changed in the game's settings file and forgets what it learned
	 *  (applied on the CPU thread when the game is running). Returns null when the name of the game's
	 *  file is not known (the game does not run, has no file on disk and is no arcade game), else
	 *  {hadRecord "1"/"0"} followed by kind, section, key, value for each key the record named. Kind
	 *  "restored": put back, the value is what the file holds again (null: the key was deleted).
	 *  Kind "absent" or "changed": left alone because the key is not in the file or the file holds
	 *  another value, the value is what auto-tune wrote. The app must do the same to its own copy of
	 *  the game's settings (AutoTuneStore.applyReset). */
	public static native String[] autoTuneReset(String serial);

	/** Called from native (the CPU thread) after auto-tune moved one setting into the game's
	 *  settings file. [serial] is the running disc's serial, empty for homebrew. The app keeps its
	 *  own copy of per-game settings and regenerates the file from it, so the value is written into
	 *  that copy (AutoTuneStore.onCommitted). Nothing may escape: native makes no exception check
	 *  beyond clearing one. */
	public static void onAutoTuneCommitted(String serial, String section, String key, String value) {
		try {
			com.armsx2.config.AutoTuneStore.INSTANCE.onCommitted(serial, section, key, value);
		} catch (Throwable t) {
			android.util.Log.e("ARMSX2", "onAutoTuneCommitted failed: " + section + "/" + key, t);
		}
	}
	/** The output surface as auto-tune has to see it, pushed from EmulationSurface.applyOutputScale:
	 *  [hwScaler] is the "Display Resolution (HW scaler)" in effect, an auto-tune trial included (0 = Screen,
	 *  N = the short side is held to 448 * N), and [baseShortSide] the surface's short side in pixels before
	 *  the setting shrinks it. */
	public static native void setOutputScaleState(int hwScaler, int baseShortSide);
	/** Called from native (the CPU thread) when auto-tune tries a display scale: [value] >= 0 is put in
	 *  effect in place of the saved setting, -1 hands the surface back to it (AutoTuneStore.onDisplayScale).
	 *  Nothing may escape: native makes no exception check beyond clearing one. */
	public static void onAutoTuneDisplayScale(int value) {
		try {
			com.armsx2.config.AutoTuneStore.INSTANCE.onDisplayScale(value);
		} catch (Throwable t) {
			android.util.Log.e("ARMSX2", "onAutoTuneDisplayScale failed: " + value, t);
		}
	}
	/** What the game database sets for a serial: one line per setting a per-game key can claim,
	 *  "name TAB value TAB flags TAB section/key|section/key". See GameDbOverrides. */
	public static native String getGameDbEntries(String serial);
	/** Every "section/key" whose presence in a per-game INI claims a game database setting,
	 *  one per line. */
	public static native String gameDbClaimingKeys();

	/** Pin a custom Vulkan driver (e.g. Mesa Turnip) for the next VM
	 *  start. Must be called BEFORE MainActivityRuntime.start() — the first MTGS::Open
	 *  triggers Vulkan::LoadVulkanLibrary which reads these paths. Pass
	 *  empty strings to revert to the system loader.
	 *
	 *  driverDir:    /data/.../files/drivers/&lt;id&gt;/ (trailing slash required)
	 *  driverName:   e.g. "libvulkan_freedreno.so"
	 *  redirectDir:  /data/.../files/drivers/&lt;id&gt;/cache/ — Turnip shader cache target
	 *  hookLibDir:   ApplicationInfo.nativeLibraryDir — where the adrenotools
	 *                hook .so's (main_hook etc.) were extracted. */
	public static native void setCustomVulkanDriver(
		String driverDir, String driverName,
		String redirectDir, String hookLibDir);

	public static native void setPadVibration(boolean isonoff);
	public static native void setPadButton(int index, int range, boolean iskeypressed);
	/** Local co-op: like setPadButton but routes to PS2 controller port 0 (Player 1)
	 *  or 1 (Player 2). The plain setPadButton above stays port-0 for touch controls. */
	public static native void setPadButtonForPort(int port, int index, int range, boolean iskeypressed);
	/** Local co-op: hot-plug a 2nd DualShock2 into PS2 port 2 when a second physical
	 *  controller joins. Idempotent; briefly parks the VM to rebuild the pad list. */
	public static native void enablePad2();
	/** PS2 Multitap: enable/disable the 3 extra pad slots on one physical port
	 *  (port 0 = PS2 port 1 / unified slots 2,3,4; port 1 = PS2 port 2 / slots 5,6,7).
	 *  Idempotent; briefly parks the VM (up to ~3s) to rebuild the pad list, so call
	 *  it OFF the UI thread. */
	public static native void setMultitap(int port, boolean enabled);
	public static native void resetKeyStatus();

	// ---- USB keyboard (#254: EQOA / Konami-keyboard games) ----
	/** Plug the devices the settings name for both USB ports into a running game, and
	 *  unplug what they no longer name. Called after Settings.applyTo writes [USB1] Type
	 *  for the keyboard switch; a no-op with no VM running. */
	public static native void usbApplyPorts();

	/** Show the free-software notice when a game boots (#453). On by default. */
	public static native void setFreeSoftwareNotice(boolean show);
	/** Feed one Android hardware {@link android.view.KeyEvent} to the emulated USB
	 *  keyboard on {@code port}. {@code androidKeyCode} is {@code KeyEvent.keyCode};
	 *  {@code pressed} is the down/up state. Returns {@code true} iff a USB keyboard
	 *  is attached to that port AND the key mapped to a HID usage — i.e. the event
	 *  was consumed by the emulated keyboard and should NOT also drive the pad /
	 *  frontend. No-op (returns {@code false}) otherwise. */
	public static native boolean usbKeyboardKey(int port, int androidKeyCode, boolean pressed);

	// ---- Controller rumble (BT/USB gamepads via Android InputDevice) ----
	// Device id of the most-recently-used gamepad, set from MainActivityRuntime.dispatchKeyEvent.
	public static volatile int sRumbleDeviceId = -1;
	// Master enable (default on).
	public static volatile boolean sRumbleEnabled = true;
	// One-shot length; cancelled on zero. The core sends a level again when the game
	// changes it, and one the game holds every two seconds (RumbleRelay).
	private static final int RUMBLE_MS = 3000;

	/** Called from native (IOP thread) when PS2 pad motor intensity changes for
	 *  [pad] (unified slot: 0 = Player 1, 1 = Player 2). largeMotor/smallMotor are
	 *  0..255. Local co-op: routes the rumble to THAT player's controller. Falls
	 *  back to the last-used gamepad when the port isn't claimed yet (single-player,
	 *  or before first input) — solo play is unchanged. No-op with no vibrator. */
	public static void onPadRumble(int pad, int largeMotor, int smallMotor) {
		// Remote play: player 2 is on a friend's device, so player 2's rumble goes there and not to
		// a controller here, whatever this device's vibration setting (the friend's applies there).
		if (pad == 1 && sRemotePlayer2) {
			sRemotePlayer2Rumble = (Math.max(0, Math.min(255, largeMotor)) << 8) | Math.max(0, Math.min(255, smallMotor));
			return;
		}
		if (!sRumbleEnabled) return;
		// Native calls this with no exception check (Native::onPadRumble), so nothing may escape:
		// a throw would leave the IOP thread with a pending exception, which aborts the app at
		// its next JNI call.
		try {
			rumblePlayer(pad, largeMotor, smallMotor);
		} catch (Throwable ignored) {
		}
	}

	// Remote play, host: set while a friend plays as player 2 over a stream (RemotePlayHost), and that
	// player's motors as the game last set them, (large << 8) | small, read every 30 ms and sent on.
	public static volatile boolean sRemotePlayer2 = false;
	public static volatile int sRemotePlayer2Rumble = 0;

	/** Remote play, viewer: runs this device's motors as the host's game asks, on the controller in use
	 *  ([deviceId], -1 for none yet) or else the handheld's own motor, with this device's vibration
	 *  settings. 0, 0 stops them. Main thread. */
	public static void playRemoteRumble(int deviceId, int largeMotor, int smallMotor) {
		if (!sRumbleEnabled && (largeMotor > 0 || smallMotor > 0)) return;
		try {
			float low = Math.max(0f, Math.min(1f, largeMotor / 255f));
			float high = Math.max(0f, Math.min(1f, smallMotor / 255f));
			vibrateDevice(deviceId >= 0 ? deviceId : sRumbleDeviceId, low, high, RUMBLE_MS, true);
		} catch (Throwable ignored) {
		}
	}

	private static void rumblePlayer(int pad, int largeMotor, int smallMotor) {
		float low = Math.max(0f, Math.min(1f, largeMotor / 255f));   // low-frequency / large
		float high = Math.max(0f, Math.min(1f, smallMotor / 255f));  // high-frequency / small
		// A DualShock 3 under the USB takeover has no Android input device, so it is found by port.
		if (com.armsx2.input.UsbRumble.INSTANCE.rumbleDualShock3(pad, usbMotorLevel(low), usbMotorLevel(high))) return;
		int devId = com.armsx2.input.PadRouter.INSTANCE.deviceIdForPort(pad);
		// Nothing has claimed this slot yet: deal out the pads nobody has spoken for, rather
		// than guessing. "The pad you last touched" names the SAME controller for every port,
		// so one DualSense answered for BOTH players and the second pad stayed silent whatever
		// slot it was in.
		if (devId < 0) devId = com.armsx2.input.PadRouter.INSTANCE.fallbackDeviceIdForPort(pad);
		// Player 1 alone may fall back to whatever last sent input -- Player 2 stays silent,
		// because buzzing Player 1's controller for Player 2 is worse than not buzzing.
		if (devId < 0 && pad == 0) devId = sRumbleDeviceId;
		// The phone's own haptic belongs to whoever plays on the touch screen: Player 1
		// normally (issue #241), Player 2 when the touch controls are set to play as Player 2.
		// A player with no controller and no touch controls has nothing to buzz.
		final int touchPad = com.armsx2.ui.touch.TouchControls.playerPort;
		if (devId < 0 && pad != touchPad) return;
		vibratePlayer(pad, devId, low, high, RUMBLE_MS, pad == touchPad);
	}

	/** [devId] and every other controller playing as [port] (PadRouter.otherDevicesForPort): a
	 *  handheld's own controls and a pad for the TV can both be player 1, and both should feel
	 *  it. Each goes where its own rumble setting says. The handheld's own motor, which several
	 *  of them can fall back to, is driven once. */
	private static void vibratePlayer(int port, int devId, float low, float high, int ms, boolean allowSystemFallback) {
		boolean handheld = vibrateDevice(devId, low, high, ms, allowSystemFallback);
		for (int other : com.armsx2.input.PadRouter.INSTANCE.otherDevicesForPort(port, devId)) {
			handheld |= vibrateDevice(other, low, high, ms, allowSystemFallback && !handheld);
		}
	}

	// ---- Achievement / notification sound playback ----
	// Called from native Common::PlaySoundAsync (RetroAchievements unlock/info/
	// leaderboard-submit .wav). Fire-and-forget; must never throw back to JNI.
	// Uses MediaPlayer, not SoundPool: SoundPool decoded/resampled the 44.1 kHz
	// stereo PCM oddly and it came out "weird". MediaPlayer plays the .wav straight,
	// matching desktop PCSX2. One short-lived player per shot, released on complete.
	// Strong references to the currently-playing sound players. Without this the
	// MediaPlayer below is a pure local; once start() returns and the worker thread
	// exits, nothing roots it, so the GC (very active under a running emulator) could
	// finalize and release it MID-PLAYBACK — that's why unlock sounds dropped at random
	// with no error logged. Held from before start() until the completion/error callback.
	private static final java.util.Set<android.media.MediaPlayer> sActiveSounds =
			java.util.Collections.synchronizedSet(new java.util.HashSet<>());

	/** Volume (0..1) for RA unlock / info / leaderboard-submit sounds. Set from Kotlin
	 *  (AchievementsViewModel.setSoundVolume) so a slider tames the effect without editing the
	 *  .wav. 1.0 = the sound as authored. */
	public static volatile float sSoundVolume = 1.0f;

	public static void playSound(String path) {
		if (path == null || path.isEmpty()) return;
		// An RA sound means the set just changed state, so re-read the counts now rather than waiting
		// for the slow poll — this is what makes the library's progress figure move as you play.
		// Off-thread because it builds and parses the set JSON, and this call is on the emu thread.
		new Thread(com.armsx2.AchievementsProgress::snapshotCurrentGame, "ach-progress").start();
		// Cap concurrent players — a burst of simultaneous unlocks (combo/milestone) could
		// otherwise exhaust the device's MediaPlayer/codec pool and make start() no-op.
		if (sActiveSounds.size() >= 4) return;
		new Thread(() -> {
			android.media.MediaPlayer mp = null;
			try {
				mp = new android.media.MediaPlayer();
				mp.setAudioAttributes(new android.media.AudioAttributes.Builder()
						// USAGE_GAME, not ASSISTANCE_SONIFICATION: the unlock jingle is game audio and
						// must play on the media/game path. SONIFICATION is a UI/system-feedback usage
						// that Do Not Disturb silences — which is why cheevo sounds went quiet with DND
						// on. Game/media audio is exempt from DND, so this plays regardless.
						.setUsage(android.media.AudioAttributes.USAGE_GAME)
						.setContentType(android.media.AudioAttributes.CONTENT_TYPE_SONIFICATION)
						.build());
				mp.setDataSource(path);
				mp.setOnCompletionListener(m -> { sActiveSounds.remove(m); try { m.release(); } catch (Throwable ignore) {} });
				mp.setOnErrorListener((m, what, extra) -> { sActiveSounds.remove(m); try { m.release(); } catch (Throwable ignore) {} return true; });
				sActiveSounds.add(mp);
				mp.prepare();
				mp.setVolume(sSoundVolume, sSoundVolume);
				mp.start();
			} catch (Throwable t) {
				if (mp != null) { sActiveSounds.remove(mp); try { mp.release(); } catch (Throwable ignore) {} }
				android.util.Log.e("ARMSX2", "playSound failed: " + path, t);
			}
		}, "armsx2-ra-sound").start();
	}

	/** Drive [devId]'s vibrator(s) with the PS2 large/high motor intensities for [ms].
	 *  When the controller exposes no usable vibrator and [allowSystemFallback] is set,
	 *  drive the device's own haptic motor instead (issue #241 — handhelds like the
	 *  Odin 3 whose built-in gamepad has no rumble actuator, only system haptics).
	 *  @return true when it drove the device's own haptic motor. */
	private static boolean vibrateDevice(int devId, float low, float high, int ms, boolean allowSystemFallback) {
		try {
			InputDevice dev = (devId >= 0) ? InputDevice.getDevice(devId) : null;

			// Per-controller override. A pad can ADVERTISE motors it cannot drive -- a handheld
			// that bridges an external controller through its own HID node presents that node with
			// a full vibrator inventory, accepts every vibrate() call without error, and moves
			// nothing. Nothing in the API distinguishes that from a working motor, so "send this
			// player's rumble somewhere else" has to be sayable by hand.
			com.armsx2.input.PadRouter.RumbleMode mode =
				com.armsx2.input.PadRouter.INSTANCE.rumbleModeForDevice(devId);
			if (mode == com.armsx2.input.PadRouter.RumbleMode.OFF) return false;
			boolean forceDevice = mode == com.armsx2.input.PadRouter.RumbleMode.DEVICE;

			// For a single motor, which can't reproduce both PS2 actuators. Vibration Strength is in it.
			float combined = com.armsx2.input.RumbleBlend.level(low, high, sHapticScale);
			boolean drove = false;

			if (!forceDevice) {
				// The pad addressed directly over USB wins. On a handheld that bridges the
				// controller, the motors the input API offers for it are fiction; this is the
				// hardware itself, and it carries BOTH motors independently.
				com.armsx2.input.UsbRumble.Pad usb = com.armsx2.input.UsbRumble.INSTANCE.padFor(dev);
				if (usb != null && usb.rumble(usbMotorLevel(low), usbMotorLevel(high))) return false;
				drove = driveMotors(motorsOf(dev), low, high, combined, ms);
			}

			// No controller actuator handled it → fall back to the device's built-in
			// haptic (issue #241), when permitted (Player 1 / explicit test) so a
			// vibrator-less P2 pad never buzzes the handheld that P1 is holding.
			//
			// ...but NOT when the pad is an EXTERNAL controller. Xbox pads over Bluetooth
			// report hasVibrator() == false through InputDevice even though they rumble
			// perfectly well by other means, so this fallback fired for them and buzzed the
			// PHONE — sitting in a pocket or a stand — while the user held the controller
			// (#433). The #241 case is the opposite shape: a handheld whose own built-in pad
			// has no actuator, where the "device" and the thing in your hands are the same
			// object and buzzing it is exactly right.
			if (!drove && allowSystemFallback
				&& (forceDevice || sRumbleFallbackExternal || !isExternalPad(dev))) {
				return rumbleAt(systemVibrator(), combined, ms);
			}
		} catch (Throwable ignored) {
		}
		return false;
	}

	/**
	 * Every motor on [dev], or an empty list when Android exposes none.
	 *
	 * defaultVibrator FIRST: it is the addressing mode that actually drives hardware on the
	 * handhelds that bridge a controller. Per-id vibrators are a fallback for pads whose default
	 * reports nothing, NOT a replacement -- putting them first silenced pads that worked. The
	 * legacy per-device API is last: some pads (certain DualShock/DualSense Bluetooth modes)
	 * expose nothing at all to VibratorManager while still driving fine through it.
	 */
	private static java.util.List<Vibrator> motorsOf(InputDevice dev) {
		java.util.ArrayList<Vibrator> motors = new java.util.ArrayList<>(2);
		if (dev == null) return motors;
		try {
			if (Build.VERSION.SDK_INT >= 31) {
				VibratorManager vm = dev.getVibratorManager();
				if (vm != null) {
					Vibrator def = vm.getDefaultVibrator();
					if (def != null && def.hasVibrator()) motors.add(def);
					if (motors.isEmpty()) {
						for (int id : vm.getVibratorIds()) {
							Vibrator v = vm.getVibrator(id);
							if (v != null && v.hasVibrator()) motors.add(v);
						}
					}
				}
			}
			if (motors.isEmpty()) {
				Vibrator legacy = dev.getVibrator();
				if (legacy != null && legacy.hasVibrator()) motors.add(legacy);
			}
		} catch (Throwable ignored) {
		}
		return motors;
	}

	/** Drive [motors]: two get a motor each, one gets [combined], which has the Vibration Strength in it already. */
	private static boolean driveMotors(java.util.List<Vibrator> motors, float low, float high,
	                                   float combined, int ms) {
		if (motors.isEmpty()) return false;
		if (motors.size() >= 2) {
			boolean drove = rumbleOne(motors.get(0), low, ms);
			drove |= rumbleOne(motors.get(1), high, ms);
			return drove;
		}
		return rumbleAt(motors.get(0), combined, ms);
	}

	/** User-set haptic strength multiplier (0..2, default 1.0 = as authored). Scales EVERY
	 *  vibration — controller rumble (RumbleBlend for a single motor) AND touch ticks — so one
	 *  "Vibration Strength" slider tames or boosts all of it. Set from Kotlin
	 *  (ControllerMappings.setHapticIntensity) live and at app start. */
	public static volatile float sHapticScale = 1.0f;

	/** A motor level 0..1 scaled by [sHapticScale], as the 0..255 a pad driven over USB takes. */
	private static int usbMotorLevel(float level) {
		float scale = (Float.isFinite(sHapticScale) && sHapticScale >= 0f) ? sHapticScale : 1f;
		return Math.max(0, Math.round(Math.min(1f, level * scale) * 255f));
	}

	/** Opt back in to buzzing THIS device when an external controller exposes no motor.
	 *  Default false, which is the #433 behaviour: a phone in a pocket must not buzz for a
	 *  pad in your hands. But some pads (Xbox Series X/S over Bluetooth, some DualSense BT
	 *  modes) cannot be driven through InputDevice at all, so suppressing the fallback leaves
	 *  the user with no feedback whatsoever (#646 — filed by the same reporter as #433).
	 *  Neither default is right for everyone, so the choice is the user's.
	 *  Mirrored from ControllerMappings.setRumbleFallbackExternal. */
	public static volatile boolean sRumbleFallbackExternal = false;

	/**
	 * True when [dev] is a controller the user is holding SEPARATELY from this device.
	 *
	 * InputDevice.isExternal() answers this exactly but is @hide, so it is reached by
	 * reflection and may be refused on newer platforms. When it cannot be read this returns
	 * false — meaning "assume built-in", which keeps the #241 handheld fallback working. The
	 * cost of guessing wrong in that direction is a phone buzzing when it should not; the cost
	 * of guessing wrong the other way is a handheld that stops rumbling at all. The first is
	 * the better failure, and it is also the one the user can see and report.
	 */
	private static boolean isExternalPad(InputDevice dev) {
		if (dev == null) return false;
		try {
			Object r = InputDevice.class.getMethod("isExternal").invoke(dev);
			if (r instanceof Boolean) return (Boolean) r;
		} catch (Throwable ignored) {
		}
		return false;
	}

	/** @return true if [v] is a real, usable vibrator that was driven (or cancelled). */
	private static boolean rumbleOne(Vibrator v, float intensity, int ms) {
		return rumbleAt(v, intensity * sHapticScale, ms);
	}

	/** [rumbleOne] for an intensity that has the Vibration Strength in it already. */
	private static boolean rumbleAt(Vibrator v, float intensity, int ms) {
		if (v == null || !v.hasVibrator()) return false;
		if (intensity <= 0f) {
			try { v.cancel(); } catch (Throwable ignored) {}
			return true;
		}
		int amp = Math.round(intensity * 255f);
		if (amp < 1) amp = 1;
		if (amp > 255) amp = 255;
		try {
			v.vibrate(VibrationEffect.createOneShot(ms, amp));
		} catch (Throwable t) {
			try { v.vibrate(ms); } catch (Throwable ignored) {}
		}
		return true;
	}

	// The device's own haptic motor (system vibrator), resolved once. On handhelds
	// like the Odin 3 the built-in gamepad exposes no rumble actuator — only this —
	// so it's the fallback target when a controller has no usable vibrator (issue #241).
	private static volatile Vibrator sSystemVibrator;
	private static Vibrator systemVibrator() {
		Vibrator v = sSystemVibrator;
		if (v != null) return v;
		try {
			Context ctx = getContext();
			if (ctx != null) {
				if (Build.VERSION.SDK_INT >= 31) {
					VibratorManager vm = (VibratorManager) ctx.getSystemService(Context.VIBRATOR_MANAGER_SERVICE);
					v = (vm != null) ? vm.getDefaultVibrator() : null;
				} else {
					v = (Vibrator) ctx.getSystemService(Context.VIBRATOR_SERVICE);
				}
				if (v != null) sSystemVibrator = v;
			}
		} catch (Throwable ignored) {
		}
		return v;
	}

	// Short crisp haptic "tick" for on-screen touch button presses (issue #247),
	// PPSSPP/Azahar-style. Driven by the device's own vibrator and INDEPENDENT of
	// game rumble. The UI gates it via the Touch Haptics setting, so this is only
	// invoked when enabled. Coalesced: simultaneous multi-touch presses (d-pad +
	// face land in the same frame) collapse to ONE tick, and fast mashing is rate-
	// limited, so the vibrator queue can't be saturated on low-end devices.
	private static volatile long sLastTouchHapticMs = 0L;
	public static void touchHaptic() {
		long now = android.os.SystemClock.uptimeMillis();
		if (now - sLastTouchHapticMs < 24L) return;
		sLastTouchHapticMs = now;
		try { rumbleOne(systemVibrator(), 0.6f, 12); } catch (Throwable ignored) {}
	}

	/** Index (0-based) of the [index]th connected physical gamepad, or -1. Used as a
	 *  fallback so the rumble test works even before a port has been claimed in-game. */
	private static int nthGamepadDeviceId(int index) {
		int n = 0;
		for (int id : InputDevice.getDeviceIds()) {
			InputDevice d = InputDevice.getDevice(id);
			if (d == null) continue;
			int src = d.getSources();
			boolean pad = (src & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
					|| (src & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK;
			if (!pad) continue;
			if (n == index) return id;
			n++;
		}
		return -1;
	}

	/** Strongly buzz the controller mapped to [port] (0 = P1, 1 = P2) for ~500ms.
	 *  Falls back to the Nth gamepad when no port is claimed yet (tested outside a game). */
	public static void testRumble(int port) {
		int devId = com.armsx2.input.PadRouter.INSTANCE.deviceIdForPort(port);
		// Resolved exactly as in-game rumble resolves it, so the test cannot pass while the
		// real thing buzzes a different pad.
		if (devId < 0) devId = com.armsx2.input.PadRouter.INSTANCE.fallbackDeviceIdForPort(port);
		if (devId < 0) devId = nthGamepadDeviceId(port);
		// devId may stay -1 (touch-only / Odin built-in with no rumble); vibrateDevice
		// then falls back to the device's own haptic so the test still buzzes (issue #241).
		vibratePlayer(port, devId, 0.9f, 0.9f, 500, true);
	}

	/** One-line report of [port]'s controller and whether Android exposes any vibrator
	 *  for it (new VibratorManager + legacy API). Lets the Pad tab tell the user whether
	 *  a missing rumble is a routing issue or the pad just isn't drivable by Android. */
	public static String rumbleStatusForPort(int port) {
		if (com.armsx2.input.UsbRumble.INSTANCE.drivesDualShock3(port)) {
			return "Player " + (port + 1) + ": DualShock 3 (USB). Rumble OK (driven directly over USB, 2 motors)";
		}
		int devId = com.armsx2.input.PadRouter.INSTANCE.deviceIdForPort(port);
		boolean mapped = devId >= 0;
		if (devId < 0) devId = com.armsx2.input.PadRouter.INSTANCE.fallbackDeviceIdForPort(port);
		if (devId < 0) devId = nthGamepadDeviceId(port);
		if (devId < 0) return "Player " + (port + 1) + ": no controller found";
		InputDevice d = InputDevice.getDevice(devId);
		String name = (d != null && d.getName() != null) ? d.getName() : ("device " + devId);
		String head = "Player " + (port + 1) + ": " + name + (mapped ? "" : " (not active in-game yet)");

		com.armsx2.input.PadRouter.RumbleMode mode =
			com.armsx2.input.PadRouter.INSTANCE.rumbleModeForDevice(devId);
		if (mode == com.armsx2.input.PadRouter.RumbleMode.OFF) return head + ". Rumble turned off for this pad";
		if (mode == com.armsx2.input.PadRouter.RumbleMode.DEVICE) return head + ". Set to vibrate this device";

		// Reported through the SAME discovery the motors are actually driven from, so the
		// diagnosis cannot disagree with the behaviour it is describing.
		if (com.armsx2.input.UsbRumble.INSTANCE.padFor(d) != null) {
			return head + ". Rumble OK (driven directly over USB, 2 motors)";
		}
		int motors = motorsOf(d).size();
		if (motors > 0) {
			return head + ". Rumble OK (" + motors + " motor" + (motors == 1 ? "" : "s") + ")";
		}
		return head + ". NO rumble exposed by Android"
			+ (sRumbleFallbackExternal ? " (vibrating this device instead)"
				: " (turn on \"Vibrate this device instead\" to feel it here)");
	}

	public static native void setAspectRatio(int type);
	public static native void setFmvAspectRatio(int type);
	public static native void speedhackLimitermode(int mode, int turboMultiplier, boolean fastForwardRequested);
	/** Custom speed / FPS cap as a percent of native (100 = full speed).
	 *  Applies live to the running VM's frame pacer. */
	public static native void setNominalSpeed(int percent);
	/** Cap presented frames per second (0 = uncapped). Throttles only the
	 *  display swap, so emulation keeps running at 100% speed while the
	 *  on-screen FPS is limited. Applies live. */
	public static native void setFpsCap(int fps);
	/** Frame skip: present 1 frame, skip the next N (0 = off). Display-only
	 *  throttle; applies live. */
	public static native void setFrameSkip(int skip);

	/** GitHub #375: top-align the render in portrait (true) vs vertical-center (false). */
	public static native void setPortraitRenderTop(boolean top);

	/** Top-align the render in a LANDSCAPE window (foldables / clamshell controllers). */
	public static native void setLandscapeRenderTop(boolean top);

	/** Side-by-side VR for phone headsets: the game drawn once in each half of the screen.
	 *  [sizePercent] 30..100 of each half, [distancePercent] and [heightPercent] -100..100 of the
	 *  room left around the pictures. Applies live. */
	public static native void setSideBySideVR(boolean enabled, int sizePercent, int distancePercent, int heightPercent);

	/** Pixels to keep clear at the top of a PORTRAIT render for a punch-hole/notch camera. Taken
	 *  from the window's display cutout; 0 on devices without one. Only affects portrait
	 *  top-aligned output. */
	public static native void setPortraitRenderTopInset(int pixels);
	/** SPU2 output volume, percent (0..200). Applies live + persists. */
	public static native void setAudioVolume(int volume);
	/** Mute/unmute SPU2 output. Applies live + persists. */
	public static native void setAudioMuted(boolean muted);
	/** Swap final stereo output channels L&lt;-&gt;R (flipped-speaker devices). Applies live + persists. */
	public static native void setAudioSwapChannels(boolean swap);
	public static native void speedhackEecyclerate(int value);
	public static native void speedhackEecycleskip(int value);
	public static native void setInstantVU1(boolean enabled);

	public static native void renderUpscalemultiplier(float value);
	public static native void renderMipmap(int value);
	public static native void renderHalfpixeloffset(int value);
	public static native void renderTvShader(int value);
	public static native void renderShadeBoost(boolean enabled, int brightness, int contrast, int saturation, int gamma);
	public static native void renderSoftware();
	public static native void renderOpenGL();
	public static native void renderVulkan();
	public static native void renderAuto();
	/** Pushes the probed GL strings so the core can decide whether Auto resolves to Vulkan HW
	 *  instead of OpenGL. The decision needs the driver-bug database (keyed on a parsed driver
	 *  revision), which lives natively, so the app supplies the strings rather than the verdict. */
	public static native void setAutoRendererGpuStrings(String vendor, String renderer, String version);
	/** The first instruction set extension this build was compiled for that the CPU lacks
	 *  ("the dot product instructions", ...), or null if it has them all. Callable before the core
	 *  is initialized; the app must not start the core when it is non-null. */
	public static native String missingCpuFeature();
	/** Whether there is a malisx2 release for this device's GPU (CustomDriver.hasMaliSX2Release).
	 *  Pushed once at startup. The core pairs it with the driver the open Vulkan device is on and
	 *  posts the "get malisx2" OSD notice at game start when that driver is not malisx2. */
	public static native void setMaliSX2Offered(boolean offered);
	/** How the app names the installed malisx2 pack (CustomDriver.maliSX2Label), or "" when none is
	 *  installed. Pushed with the per-game driver pick before each boot. The core's malisx2 notice
	 *  says "installed but not selected" instead of "get it" when this is not empty. */
	public static native void setMaliSX2InstalledPack(String name);

	public static native void renderPreloading(int value);

	/** Flip texture dumping on/off live, without storing it: it stays that way until the stored setting
	 *  changes or the game ends. Returns the new state; no-op (returns false) with no VM. */
	public static native boolean toggleTextureDumping();

	/** Create a memory card in the memcards folder. type: 1=File, 2=Folder.
	 *  fileType (File only): 1=8MB, 2=16MB, 3=32MB, 4=64MB. Returns success. */
	public static native boolean createMemoryCard(String name, int type, int fileType);
	public static native boolean isMemoryCard(String name);
	/** An 8 MB file memory card as a folder card at [folder] (not there yet); false when it can't be read or converted. */
	public static native boolean memcardFileToFolder(String file, String folder);
	/** A folder card as an 8 MB file memory card written to [file]. */
	public static native boolean memcardFolderToFile(String folder, String file);

	public static native void onNativeSurfaceCreated();
	public static native void onNativeSurfaceChanged(Surface surface, int w, int h);
	public static native void onNativeSurfaceDestroyed();
	public static native void setDisplayRefreshRate(float hz);

	public static native boolean runVMThread(String path);
	public static native void pause();
	public static native void resume();
	// Keep the audio device alive across a menu/overlay pause (no reclaim, no
	// resume rebuild). Set true right before pauseForOverlay's pause(); resume()
	// clears it. See native setOutputPauseSuppressed / SPU2::SetOutputPauseSuppressed.
	public static native void setOutputPauseSuppressed(boolean suppressed);
	// From the activity's onStop (true) and onStart (false). Out of sight, a paused game lets go of
	// the audio device even across an overlay pause, and the paused CPU thread stops polling.
	public static native void setAppBackgrounded(boolean backgrounded);
	public static native void shutdown();
	public static native boolean hasActiveVM();
	/** What the VM does: an ordinal of com.armsx2.runtime.CoreState. */
	public static native int getVMState();

	// ---- Remote play (com.armsx2.remoteplay; core side in cpp/remote_play.cpp) ----
	// The running game's frames and sound for the stream to a friend's device, pulled by the app's
	// streaming threads (RemotePlayFrames, RemotePlayHost) so nothing calls into Java from the GS or
	// SPU2 threads. Same calls and meanings as ARMSX3's.
	public static native boolean remotePlayStart(int maxWidth, int maxHeight);
	public static native void remotePlayStop();
	public static native int remotePlayPollVideo(java.nio.ByteBuffer buffer, int[] info, int timeoutMs);
	public static native int remotePlayPollAudio(java.nio.ByteBuffer buffer, int capFrames, int timeoutMs);
	public static native boolean remotePlayCounters(int[] out);
	public static native long remotePlayImportFrame(int slot, int texture);
	public static native void remotePlayDestroyImage(long image);
	public static native void remotePlayReleaseFrame(int slot, int seq);
	public static native void remotePlaySetHardware(boolean enabled);
	public static native boolean remotePlayPaused();
	// The host's router, asked to let the friend in for the session (UPnP): this device's address on
	// the router's network or null, then the router's public "address:port" for a local UDP port or null.
	public static native String remotePlayUpnpPrepare();
	public static native String remotePlayUpnpMap(int internalPort, int externalHint, int leaseSeconds);
	public static native void remotePlayUpnpUnmap(int externalPort);

	/** Persist the Vulkan pipeline cache to disk so cold restarts don't have
	 *  to recompile every TFX pipeline. No-op for OpenGL (its cache flushes
	 *  on its own). Called from MainActivityRuntime.onPause so backgrounding the app saves
	 *  the cache before Android can reap the process. Safe to call when no
	 *  Vulkan device is active (becomes a no-op). */
	/** Why LSFG frame generation can or cannot run, as the ordinal of the native
	 *  GSLsfg::Unavailable enum — see LsfgSection.kt's LsfgReason for the mapping.
	 *  A reason rather than a bool, because "needs an Adreno 7xx GPU" and "no
	 *  Lossless.dll picked yet" are the same greyed-out row otherwise and only one
	 *  of them is actionable. Pass the candidate DLL path; it is also what the query
	 *  evaluates against, so the settings screen can check a pick before saving it.
	 *  Safe to call with no game running. */
	public static native int lsfgAvailability(String dllPath);

	/** Tell the native side the file behind the current path was replaced, so the next
	 *  lsfgAvailability() re-reads it. The import always writes to the same path, so nothing
	 *  else can notice. */
	public static native void lsfgDllChanged();

	/** Whether the Lossless.dll at the path has LSFG 4 (Lossless Scaling 3.3 or later). Reads the
	 *  whole file: call it off the main thread, once per import. */
	public static native boolean lsfgDllHasLsfg4(String dllPath);

	/** Reads and translates every shader in the DLL, as the import check: the shader count in the
	 *  low 16 bits (0 = no usable shaders), bit 16 set when LSFG 4 is included. Slow: call it off
	 *  the main thread. */
	public static native int lsfgInspectDll(String dllPath);

	/** The user switched frame generation back on: forget that it made this GPU fail, so the
	 *  next device tries it again. Safe to call with no game running. */
	public static native void lsfgRetry();

	public static native void flushShaderCache();

	/** Deletes every renderer's compiled shaders and pipelines from the disk; the next start of a renderer makes them
	 *  again. Only with no game running. Returns how many files went. */
	public static native int clearShaderCache();

	/**
	 * Probe a file descriptor for PS2 BIOS metadata. Used by the setup
	 * wizard's directory-based BIOS selector to enumerate candidates and
	 * show region/version per file. The fd MUST be detached (ownership
	 * transferred to native) before the call — emucore wraps it in a FILE*
	 * and closes it on return either way.
	 *
	 * Returns null if the file isn't a valid BIOS image.
	 */
	public static native BiosInfo getBiosInfoFromFd(int fd);
	/** Whether the file is a PS1 BIOS. Takes ownership of fd, like getBiosInfoFromFd. */
	public static native boolean isPs1BiosFromFd(int fd);

	/**
	 * Read enough of a PS2 disc image to extract its serial (e.g.
	 * "SLUS-20312"). Walks the ISO9660 directory to find SYSTEM.CNF and
	 * parses the BOOT2 line. Handles flat ISO/raw-sector images, CHDs and
	 * gzip images; gzip has no random access, so reaching a SYSTEM.CNF far
	 * into the image inflates everything before it and can take seconds.
	 * CSO/ZSO still return null and the caller falls back to filename
	 * parsing. fd is consumed (closed by native).
	 */
	public static native String getGameSerialFromFd(int fd);

	/**
	 * PCSX2 game-database compatibility lookup. Returns the raw 0-6
	 * Compatibility enum value:
	 *   0 Unknown, 1 Nothing, 2 Intro, 3 Menu, 4 InGame, 5 Playable, 6 Perfect
	 * Caller maps to the 5-star display.
	 */
	public static native int getCompatibilityForSerial(String serial);

	/** GameDB region string for a serial ("NTSC-U", "PAL-E", "PAL-IN", "NTSC-C", "NTSC-K",
	 *  "NTSC-HK", ...), or "" if the serial isn't in the database. Lets the library show
	 *  the real region (India/China/Korea/HK) a serial prefix alone can't distinguish. */
	public static native String getRegionForSerial(String serial);

	/** GameDB titles for a serial as "&lt;name&gt;\n&lt;name-sort&gt;\n&lt;name-en&gt;", or "" if the serial
	 *  isn't in the database. name-sort / name-en may be empty; name is set for any entry.
	 *
	 *  One call, one lookup — the library asks for every game it scans. For a Japanese game
	 *  name is the original title, name-sort its kana reading (sort by this, not the kanji),
	 *  and name-en the romanised one. */
	public static native String getTitlesForSerial(String serial);

	public static native boolean saveStateToSlot(int slot);
	/** True while the emulated memory card is mid-write, when a state save is refused to protect
	 *  the card. The counter only ticks down while the VM runs, so it does NOT clear while paused. */
	public static native boolean isMemcardBusy();
	public static native boolean loadStateFromSlot(int slot);
	/** Why the core refused the last state load (loadStateFromSlot, loadStateFromFile, loadAutosaveState,
	 *  loadAutosaveStateAt), in the core's English; empty when the core did not refuse it. */
	public static native String getLastStateLoadError();
	/** 1 = loaded, 0 = transient refusal (retry), -1 = permanent failure. */
	public static native int loadStateFromFile(String path);
	public static native String getGamePathSlot(int slot);
	public static native byte[] getImageSlot(int slot);
	public static native byte[] getSaveStateImage(String path);

	// Hot-swap the CDVD disc on the running VM (keeps the session alive, cycles
	// the tray so the game detects the new disc). Returns false if there's no
	// valid VM or the new image failed to open (in which case the core has
	// already reverted to the previous disc). Used by the in-game Swap Disc
	// picker for CodeBreaker / multi-disc swaps. Call off the main thread — it
	// parks the CPU thread and blocks until the swap completes.
	public static native boolean changeDisc(String path);

	// Autosave-on-exit slot. Backed by a dedicated `.autosave.p2s` filename
	// in the savestate folder (see VMManager::SAVESTATE_SLOT_AUTOSAVE) so the
	// numbered slots 0-9 stay user-controlled. saveAutosaveState is called
	// from the in-game "Save State And Exit" menu; hasAutosaveState gates
	// the load picker's autosave tile. That file is the newest autosave: saving shifts the older
	// ones back a place, keeping `keep` (1-5) in all. The *At(n) calls reach the n-th newest
	// (1 = the newest) for the picker's tiles, null / false when there is none.
	/**
	 * False when nothing was saved: the memory card was busy (isMemcardBusy), or the save failed. When the game has not
	 * run since its last autosave, that one is left as it is. An `interim` one is for an app that goes out of sight: the
	 * next autosave takes its place if the player comes back, so the older ones stay (Autosave::Session).
	 */
	public static native boolean saveAutosaveState(int keep, boolean interim);
	/** Whether what is running is a GS dump and not a game. */
	public static native boolean isReplayingDump();
	public static native boolean loadAutosaveState();
	public static native boolean hasAutosaveState();
	public static native byte[] getAutosaveImage();
	public static native String getAutosaveGamePath();
	public static native String getAutosavePathAt(int n);
	public static native byte[] getAutosaveImageAt(int n);
	public static native boolean loadAutosaveStateAt(int n);
	/** Puts back the autosaves that a run which was cut short left under another name, for every game in `folder`. */
	public static native void recoverAutosaves(String folder);
	// Frames the GS has presented since it opened (host-side, not saved in the state). The
	// auto-load-on-boot path waits until this is advancing before restoring, so the load happens
	// once the renderer is actually presenting — otherwise the restored frame never reaches the
	// surface and the screen stays black.
	public static native int getPresentedFrameCount();

	// Discord lives in the :discord process now, not in emucore — see
	// com.armsx2.discord.DiscordNative. ARMSX2 is GPL-3.0+ and the Social SDK is proprietary, so
	// the two are kept as separate programs talking over IPC rather than one linked binary.
	// Re-declaring those natives here would not link: emucore does not contain them.

	/** Called from native (the CPU thread) when the disc in the drive starts its own program: at a boot,
	 *  or some time after Swap Disc. */
	public static void onDiscProgramStarted(String serial) {
		MainActivityRuntime.onDiscProgramStarted(serial);
	}

	/** Called from native (the CPU thread) when a state has been loaded. */
	public static void onStateLoaded() {
		MainActivityRuntime.onStateLoaded();
	}

	public static void vmSetPaused(boolean paused) {
		new Handler(Looper.getMainLooper()).post(() -> {
			// Pause/resume callbacks can arrive after the user has already
			// requested Close Game / Reset. Do not let a stale resume flip the
			// Compose state back to RUNNING while the native VM is unwinding.
			if (MainActivityRuntime.isVmStopInProgress())
				return;
			// Held for an autosave, or going on after it. If the game is still held then for another
			// reason, startAutosaveIntervalJob says so.
			if (MainActivityRuntime.isAutosaveHoldingGame())
				return;
			if (!paused && MainActivityRuntime.eState.getValue() == EmuState.STOPPED)
				return;
			if (paused) {
				MainActivityRuntime.eState.setValue(EmuState.PAUSED);
			} else {
				MainActivityRuntime.eState.setValue(EmuState.RUNNING);
				// One-shot auto-load of the autosave state, if the user enabled
				// "Auto-load last state on boot" (no-op otherwise).
				MainActivityRuntime.onVmRunning();
			}
		});
	}

	// Call jni
	public static String[] findSiblingChds(String uriString) {
		Context context = getContext();
		return context != null ? ContentChdFiles.findSiblings(context.getContentResolver(), Uri.parse(uriString)) : new String[0];
	}

	public static int openContentUri(String uriString) {
		Context _context = getContext();
		if(_context != null) {
			ContentResolver _contentResolver = _context.getContentResolver();
			try {
				ParcelFileDescriptor filePfd = _contentResolver.openFileDescriptor(Uri.parse(uriString), "r");
				if (filePfd != null) {
					return filePfd.detachFd();  // Take ownership of the fd.
				}
			} catch (SecurityException denied) {
				return -android.system.OsConstants.EACCES;
			} catch (java.io.FileNotFoundException unavailable) {
				return -android.system.OsConstants.ENOENT;
			} catch (Exception ignored) {}
		}
		return -android.system.OsConstants.EIO;
	}

	// Fallback directory creation for native FileSystem::CreateDirectoryPath.
	// On Android 11+ FUSE-emulated external storage a raw libc mkdir() can be
	// denied (EACCES/EPERM) for MANAGE_EXTERNAL_STORAGE apps even though the
	// Java File API succeeds — which is why FOLDER memory cards failed to
	// format ("Format failed!") on a custom data folder while file cards
	// worked. Returns true if the directory exists after the call.
	public static boolean createDirectoryPath(String path) {
		if (path == null || path.isEmpty()) return false;
		try {
			java.io.File dir = new java.io.File(path);
			if (dir.isDirectory()) return true;
			dir.mkdirs();
			return dir.isDirectory();
		} catch (Throwable t) {
			return false;
		}
	}

	// Fallback file creation for native FileSystem::OpenCFile. On Android 11+
	// FUSE-emulated external storage a raw libc fopen(O_CREAT) can be denied
	// (EACCES/EPERM) even though the Java File API succeeds — the same split that
	// forced createDirectoryPath above. Creating the empty file here lets the
	// native truncating write ("w"/"wb") that follows open the now-existing file,
	// which FUSE permits — which is what makes NEW folder-card saves work on a
	// custom data folder instead of crashing. Returns true if the file exists after.
	public static boolean createFilePath(String path) {
		if (path == null || path.isEmpty()) return false;
		try {
			java.io.File file = new java.io.File(path);
			if (file.isFile()) return true;
			java.io.File parent = file.getParentFile();
			if (parent != null && !parent.isDirectory()) parent.mkdirs();
			return file.createNewFile() || file.isFile();
		} catch (Throwable t) {
			return false;
		}
	}
}
