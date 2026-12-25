package com.armsx2.ui.touch

import android.view.KeyEvent
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import com.armsx2.EmuState
import com.armsx2.input.ProfileCopies
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.InGameOverlay
import kr.co.iefriends.pcsx2.NativeApp
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import androidx.core.content.edit

/**
 * On-screen touch controls — state, persistence, and the runtime
 * input-mode latch.
 *
 * Three storage tiers in MainActivityRuntime.prefs (single "ARMSX2" SharedPreferences):
 *   - `touch.profiles`            JSON array of {name, layout}
 *   - `touch.active`              Currently-selected profile name
 *
 * The "active layout" is always a copy of the active profile's layout —
 * edits live there until the user explicitly saves them back into a
 * profile (Save / Save As New).
 */
object TouchControls {
    private const val KEY_PROFILES = "touch.profiles"
    private const val KEY_ACTIVE = "touch.active"
    private const val KEY_OPACITY = "touch.opacity"
    private const val KEY_PRESSURE_PERCENT = "touch.pressurePercent"
    private const val KEY_STICK_TRAVEL = "touch.stickTravelPercent"
    // #357: pause button is now a visible top-right single-tap button; this toggles its glyph
    // (off = invisible but still tappable). The migration key one-shot relocates the old
    // invisible center pause hotspot to the new top-right spot for existing layouts.
    /** Legacy show/hide pref — only read now, to seed [KEY_PAUSE_TAP_REVEAL] once. */
    private const val KEY_SHOW_PAUSE = "touch.showPauseButton"
    private const val KEY_PAUSE_TAP_REVEAL = "touch.pauseTapToReveal"
    /** Pass 1 missed per-game layouts, pass 2 swept them, pass 3 moves the button inboard of the
     *  R1/R2 column — the corner spot pass 2 used sat on top of R2. */
    private const val KEY_PAUSE_TOPRIGHT_MIGRATED_3 = "touch.migrated.pauseTopRight3"

    /** Default on-screen pause position. Inboard of the R1/R2 column rather than in the true
     *  corner: ARMSX2 parks its shoulders far higher than NetherSX2 does (R2 at y=0.10 vs ~0.39),
     *  so the corner belongs to R2 — at 56dp it reaches ~789dp of an ~827dp-wide screen, leaving
     *  less room than the button needs. x=0.83 still reads as top-right, clears R2 by ~23dp, and
     *  overlaps only the OSD text, which is what Nether's button does too. */
    const val PAUSE_DEFAULT_X = 0.83f
    const val PAUSE_DEFAULT_Y = 0.055f

    /** On-screen size of the visible ⏸ glyph, dp. 48 = Android's minimum touch target and a
     *  close match for the small top-right button NetherSX2 draws. */
    const val PAUSE_DEFAULT_DP = 48f
    private const val KEY_FACE_MULTI = "touch.faceMulti"
    // Legacy boolean. Still READ once to migrate a user who has never seen the three-way
    // setting, and still WRITTEN (as mode == HOLD_ALL) so a downgrade lands on the closest
    // behaviour the older build has.
    private const val KEY_TOUCH_GLIDING = "touch.gliding"
    private const val KEY_GLIDE_MODE = "touch.glideMode"
    private const val KEY_TOUCH_HAPTICS = "touch.haptics"
    private const val KEY_GESTURE_ON = "touch.gesture.enabled"
    private const val KEY_GESTURE_UP = "touch.gesture.up"
    private const val KEY_GESTURE_DOWN = "touch.gesture.down"
    private const val KEY_GESTURE_LEFT = "touch.gesture.left"
    private const val KEY_GESTURE_RIGHT = "touch.gesture.right"
    private const val KEY_GESTURE_SENS = "touch.gesture.sensitivity"
    private const val KEY_GESTURE_DTAP = "touch.gesture.doubleTap"
    private const val KEY_GESTURE_DTAP_HOLD = "touch.gesture.doubleTapHold"
    private const val KEY_MULTI_RADIUS = "touch.multiRadius"
    private const val KEY_TIGHT_SHOULDERS = "touch.tightShoulders"
    private const val KEY_DPAD_SPACING = "touch.dpadSpacing"
    private const val KEY_FLOATING_STICK = "touch.floatingStick"
    private const val KEY_STICK_TAP_CLICK = "touch.stickTapClick"
    private const val KEY_FULL_HALF_STICKS = "touch.fullHalfSticks"
    private const val KEY_FULL_HALF_KEEP_LEFT = "touch.fullHalfKeepLeftStick"
    private const val KEY_ANALOG_EXTRA = "touch.analogExtra"
    private const val KEY_ANALOG_EXTRA_CODE = "touch.analogExtraCode"
    private const val KEY_ANALOG_EXTRA_DIST = "touch.analogExtraDist"
    private const val KEY_ANALOG_EXTRA_ANGLE = "touch.analogExtraAngle"
    private const val KEY_GRID_SNAP = "touch.gridSnap"
    private const val KEY_VIS_MODE = "touch.visibilityMode"
    private const val KEY_DIRECTIONS = "touch.directions"
    private const val KEY_AUTO_HIDE_SECONDS = "touch.autoHideSeconds"
    private const val KEY_TOUCH_PLAYER = "touch.player"
    // One-shot 2.4.7 defaults migration for EXISTING users (saved prefs/layouts
    // predate the default changes, so the new defaults wouldn't otherwise apply).
    private const val KEY_DEFAULTS_MIGRATED_247 = "touch.defaults.migrated.247"
    // Per-game active-profile override: touch.active.game.<serial> -> profile name.
    private const val KEY_ACTIVE_GAME_PREFIX = "touch.active.game."
    // Per-game CUSTOM layout: touch.layout.game.<serial> -> layout JSON. This is
    // an independent per-serial layout (NOT a shared profile object), so editing
    // one game's layout never mutates what another game loads.
    private const val KEY_LAYOUT_GAME_PREFIX = "touch.layout.game."
    // Portable on-disk mirror of profiles, under <DataRoot>/inputprofiles/.
    private val copies = ProfileCopies(".touch.json", ::readCopy) { name, profile ->
        profile.copy(name = name).toJson().toString()
    }

    /** Visible to the user. False when a controller is being used (latched
     *  off in onControllerInputDetected); flipped back on by any screen
     *  touch via onSurfaceTouched. Default true so first-run users see
     *  the controls. */
    val visible = mutableStateOf(true)

    /** Edit mode — buttons are draggable + resizable, JNI pad writes are
     *  suppressed. Toggled from InGameOverlay's "Edit Touch Controls"
     *  row. */
    val editMode = mutableStateOf(false)

    /** A Reset that is not saved yet: the layouts of [target] (see [editTarget]) for both orientations are to be the
     *  defaults, or, once Save As has put them into a profile, those of [savedAs]. */
    private class Reset(val target: String?, val savedAs: TouchProfile? = null) {
        fun layoutFor(portrait: Boolean) = savedAs?.layoutFor(portrait) ?: TouchLayout.defaultFor(portrait)
    }

    private var reset: Reset? = null

    /** The [reset] of what is edited now. One of anything else is over: that game has ended, or another has started. */
    private fun currentReset(): Reset? {
        if (reset?.target != editTarget()) reset = null
        return reset
    }

    /** Leave layout-edit mode and resume the game. Edit mode is entered from
     *  the (paused) pause overlay and runs with the VM paused for a stable
     *  editing screen, so on exit we must resume — otherwise the game stays
     *  frozen with no overlay shown until the user re-opens the menu and hits
     *  Resume (the "emulator froze after saving a controller profile" report).
     *  No-op if the VM isn't paused. */
    fun exitEditMode() {
        editMode.value = false
        reset = null
        // Next time the editor opens it should have its controls, not the collapsed grip the
        // user happened to leave behind.
        editorCollapsed.value = false
        if (MainActivityRuntime.eState.value == EmuState.PAUSED) MainActivityRuntime.resume()
    }

    /** Currently-selected widget in edit mode. When non-null, the edit
     *  toolbar exposes a size slider for the selected widget — useful
     *  for resizing tiny buttons (L3/R3, Start/Select) that are
     *  awkward to pinch-zoom. Tap a widget to select; tap the dim
     *  backdrop to deselect. */
    val selectedButton = mutableStateOf<TouchButtonId?>(null)

    /**
     * Editor panel collapsed to just its grip.
     *
     * The panel covers a real part of the screen, and to select a widget under it you have to
     * touch that widget first -- which the panel is in the way of. Moving it out of the way
     * REACTIVELY cannot help with that, because the obstruction happens before there is anything
     * to react to. This is the way out that does not involve dragging: one tap uncovers
     * everything, one tap brings the controls back.
     *
     * Not persisted. It is a momentary "let me see under this", and a session that opened the
     * editor to a panel with no controls on it would look broken.
     */
    val editorCollapsed = mutableStateOf(false)

    /** Profile picker / save-as dialog shown over the editor. */
    val profileDialogOpen = mutableStateOf(false)

    /** All saved profiles. Mutated via mutators below so observers
     *  recompose. */
    val profiles = mutableStateListOf<TouchProfile>()

    /** Name of the currently-active profile. Persisted. */
    val activeProfileName = mutableStateOf("Default")

    /** Live layout being rendered + edited. Diverges from the saved
     *  profile while editing; "Save" commits it back, "Discard" reloads. */
    val activeLayout = mutableStateOf(TouchLayout.default())

    // ---- Per-orientation layouts --------------------------------------------
    // Landscape and portrait keep SEPARATE layouts. Button positions are fractions of
    // the screen, so one set of fractions authored in landscape produces a squished mess
    // in portrait (and editing either corrupted the other, since they shared a key). The
    // overlay feeds [portrait] from its live size; every layout key is then suffixed by
    // orientation. Landscape keeps the UN-suffixed key, so existing saved layouts stay put
    // and only portrait gets a new key — no migration needed.
    val portrait = mutableStateOf(false)

    /** [baseKey] for an orientation, the current one unless told. Landscape is the bare key
     *  (back-compat); portrait appends ".portrait". */
    private fun orient(baseKey: String, portrait: Boolean = this.portrait.value) =
        if (portrait) "$baseKey.portrait" else baseKey

    /** Read a game layout for the current orientation: the orientation-specific key first,
     *  then the landscape key as a SEED — so a game with only a landscape layout still
     *  shows something in portrait, and the next Save writes the portrait key, leaving
     *  landscape untouched. */
    private fun readGameLayoutJson(baseKey: String): String? =
        MainActivityRuntime.prefs.getString(orient(baseKey), null)
            ?: MainActivityRuntime.prefs.getString(baseKey, null)

    /** Master opacity 0.00..1.00. Persisted. 0 = fully invisible controls, which stay touchable —
     *  requested by players who know the layout by feel (#428), and matches PPSSPP/Dolphin/Citra.
     *  The floor used to be 0.20; the per-widget legibility floors in TouchControlsOverlay now fade
     *  out below that instead of bottoming out, so 0 really means invisible. */
    val opacity = mutableFloatStateOf(0.55f)

    /** #357: "tap to reveal" mode for the on-screen pause button. Off (default) = the ⏸ glyph
     *  is always drawn top-right. On = it stays invisible until you tap its zone, which surfaces
     *  it for a few seconds (the two-step the old settings cog used) — so hiding the button can
     *  never lock you out of the pause menu, which a plain show/hide toggle did. Persisted. */
    val pauseTapToReveal = mutableStateOf(false)

    /** When enabled, the face-button diamond has a shared hit layer so a
     *  single thumb can slide/press between Cross/Square/Circle/Triangle and
     *  emit overlapping button presses. */
    // Multi-touch hit-test layer for face + shoulder buttons (lets you press
    // several at once / roll between them, and press them while the stick is
    // held). Persisted under KEY_FACE_MULTI. Default ON.
    val faceMultiTouch = mutableStateOf(true)

    /**
     * What a finger sliding across the face/shoulder buttons presses. Requires the
     * multi-touch layer (faceMultiTouch); without it each button handles its own touch
     * and nothing can be glided across at all.
     *
     * Three modes because players genuinely want different things, and no single one is
     * right for every game:
     *
     *   FOLLOW      only the button(s) under the finger right now, released as it leaves.
     *               PPSSPP's behaviour -- sliding still works, it just never accumulates.
     *               Fighters and rhythm games, where a slide is a sequence of inputs.
     *   HOLD_FIRST  the first button the finger lands on stays held until lift, plus
     *               whatever it is over now. Hold Cross, slide to Square -> both; slide off
     *               Square -> Cross still held. For two-input movement (Sly, Jak).
     *   HOLD_ALL    every button crossed stays held until lift. NetherSX2's behaviour.
     *
     * FOLLOW and HOLD_ALL are exactly the old "Gliding Off" / "Gliding On", so nobody's
     * controls change on update. Stored by NAME, never ordinal, so reordering is safe.
     */
    enum class GlideMode { FOLLOW, HOLD_FIRST, HOLD_ALL }

    val glideMode = mutableStateOf(GlideMode.FOLLOW)

    // Touch Haptics (issue #247, PPSSPP/Azahar-style): a short vibration tick on every
    // on-screen button press (via NativeApp.touchHaptic). Independent of game rumble.
    // Default ON. Under KEY_TOUCH_HAPTICS.
    val touchHaptics = mutableStateOf(true)

    // Multi-touch hit radius as a fraction of a button's size (GGPO-style). Higher =
    // buttons register a press from further out, so multitouch/rolling works with more
    // space between them. Persisted under KEY_MULTI_RADIUS. Default 0.62.
    val multiTouchRadius = mutableFloatStateOf(0.62f)

    // L1/L2/R1/R2 answer only on their artwork, not the square of their size and the multi-touch
    // circle around it, which reach well above and below the wide shoulder sprites. Persisted
    // under KEY_TIGHT_SHOULDERS. Default off.
    val tightShoulders = mutableStateOf(false)

    // ---- Gesture control (PPSSPP-style, #SNAKEATER) --------------------------
    // Swipes and a double-tap on EMPTY screen area (never on a button — the gesture layer
    // ignores any finger whose DOWN was claimed by a control) fire PS2 buttons. Lets a
    // touch-only player reach buttons that don't fit on screen.
    // All under KEY_GESTURE_*; default OFF so nothing changes for existing users.
    val gestureEnabled = mutableStateOf(false)
    /** PS2 keycode per swipe direction, or 0 for unassigned. Same codes as TouchButtonId.keycode. */
    val gestureSwipeUp = mutableIntStateOf(0)
    val gestureSwipeDown = mutableIntStateOf(0)
    val gestureSwipeLeft = mutableIntStateOf(0)
    val gestureSwipeRight = mutableIntStateOf(0)
    /** Fraction of the shorter screen edge a finger must travel to count as a swipe. */
    val gestureSwipeSensitivity = mutableFloatStateOf(0.17f)
    /** PS2 keycode fired by a double-tap, or 0 for unassigned. */
    val gestureDoubleTap = mutableIntStateOf(0)
    /**
     * Double-tap behaviour. false = TAP: a momentary pulse (NFS nitro — tap it and it's done).
     * true = HOLD: the button LATCHES down and a second double-tap releases it (ARPG camera lock).
     * Requested by SNAKEATER, who wanted both shapes from the one gesture.
     */
    val gestureDoubleTapHold = mutableStateOf(false)

    // On-screen D-pad key spacing, as a fraction of the pad's half-size. 0 = the four
    // directions meet at the center (a tight +). Higher pushes each direction OUT toward
    // its edge, opening a visible gap in the middle (NetherSX2-style) and growing the
    // center dead-zone to match. Edited in the Touch Layout editor (select the D-Pad).
    // Persisted under KEY_DPAD_SPACING. Default 0 (normal tight D-pad).
    val dpadSpacing = mutableFloatStateOf(0.0f)

    // Floating on-screen stick: the first touch-down inside a stick's zone becomes
    // its origin (the ring re-centers under your finger) instead of a fixed center —
    // easier to grab without looking. Snaps back to rest on release. Global; persisted
    // under KEY_FLOATING_STICK.
    val floatingStick = mutableStateOf(false)

    // A quick tap on an on-screen stick, lifted before it was dragged anywhere, clicks the stick
    // (L3 / R3) as pressing a real thumbstick in does; a drag still moves it. Suggested by
    // KitsunetsukiOP on Discord, so the stick clicks need no buttons of their own. Off by default:
    // games that read a stick being touched lightly would otherwise get clicks they never had.
    // Global; persisted under KEY_STICK_TAP_CLICK.
    val stickTapClick = mutableStateOf(false)

    // Full-half invisible analog sticks (RPCSX-style): the entire LEFT half of the screen acts as
    // the left stick and the RIGHT half as the right stick, with nothing drawn — each finger drives
    // its stick from wherever it touches down (floating origin). The normal L/R stick widgets are
    // hidden while this is on. Global; persisted under KEY_FULL_HALF_STICKS.
    val fullHalfSticks = mutableStateOf(false)

    // With [fullHalfSticks] on: keep the normal on-screen LEFT stick instead of turning the left
    // half of the screen into one, so only the right half is an invisible stick. For players who
    // want a stick they can see under the thumb that moves them and a free-look half for the
    // camera (Ladi Altera: "don't remove Left Analog Stick when Half-Screen On"). Global.
    val fullHalfKeepLeftStick = mutableStateOf(false)

    // Editor-only: while ON, dragging a widget in edit mode snaps its centre anchor to the
    // nearest cross of a square grid (see GRID_COLS in TouchControlsOverlay). Lets the user
    // align buttons precisely instead of eyeballing them "slightly off from one another".
    // Global; persisted under KEY_GRID_SNAP.
    val gridSnap = mutableStateOf(false)

    // ---- Extra button attached to the LEFT stick (SNAKEATER) ---------------------------------
    // A sprint/jump button sitting just ABOVE the left analog. The point of it is the GESTURE:
    // you steer with the stick and then GLIDE the same thumb up onto the button — sprint in
    // GTA / Silent Hill, jump in God of War / Kingdom Hearts — without lifting off and losing
    // your direction.
    //
    // ★ It is deliberately owned by the STICK, not drawn as an independent widget. A separate
    // widget could never do this: the stick locks the gesture onto the pointer that started on
    // it (see StickWidget), so a finger sliding off it never reaches another widget's handler.
    // The stick therefore hit-tests this zone itself and keeps emitting deflection at the same
    // time — and because the zone sits ABOVE the stick, reaching it naturally means full
    // forward, which is exactly the "run forward" the request describes.
    val analogExtraEnabled = mutableStateOf(false)

    /** PS2 button the extra stick button fires. Defaults to Cross — sprint in GTA, jump in
     *  God of War / Kingdom Hearts, the case the request names. */
    val analogExtraKeycode = mutableIntStateOf(96)

    /** Gap between the stick's edge and the button, as a fraction of the stick's radius.
     *  "Near" (0.35) sits within an easy thumb roll; "Far" (0.9) needs a deliberate reach. */
    val analogExtraDistance = mutableFloatStateOf(0.35f)

    fun setAnalogExtraEnabled(v: Boolean) {
        analogExtraEnabled.value = v
        runCatching { MainActivityRuntime.prefs.edit().putBoolean(KEY_ANALOG_EXTRA, v).apply() }
    }

    fun setAnalogExtraKeycode(code: Int) {
        analogExtraKeycode.intValue = code
        runCatching { MainActivityRuntime.prefs.edit().putInt(KEY_ANALOG_EXTRA_CODE, code).apply() }
    }

    fun setAnalogExtraDistance(frac: Float) {
        val c = frac.coerceIn(0.1f, 1.5f)
        analogExtraDistance.floatValue = c
        runCatching { MainActivityRuntime.prefs.edit().putFloat(KEY_ANALOG_EXTRA_DIST, c).apply() }
    }

    /* ---- Extra analog button: shared held state -------------------------------------------
     * TWO independent gestures can hold this button — a finger that presses the widget
     * directly, and a finger that glides up off the left stick into it — and both may be down
     * at once. A plain boolean would let whichever lifted FIRST release the button under the
     * other, so the holders are counted and the key is emitted only on 0 <-> 1 transitions.
     */

    /** True while any gesture holds the extra button; drives its pressed visual. */
    val analogExtraHeld = mutableStateOf(false)

    private var analogExtraHolders = 0

    /** Report one holder's transition. Returns true when the AGGREGATE state flipped, i.e.
     *  when the caller should actually emit the key down/up. */
    @Synchronized
    fun noteAnalogExtraHold(down: Boolean): Boolean {
        val before = analogExtraHolders
        analogExtraHolders = (if (down) before + 1 else before - 1).coerceAtLeast(0)
        val nowHeld = analogExtraHolders > 0
        if (nowHeld == (before > 0)) return false
        analogExtraHeld.value = nowHeld
        return true
    }

    // Editor panel (EditToolbar) placement — SESSION ONLY, and PER-ORIENTATION. Portrait and
    // landscape keep SEPARATE placements (like the touch layout itself): the panel lives at very
    // different screen coordinates in each, so a portrait offset applied in landscape would shove it
    // off-screen. Lets the user drag the settings panel out of the way and resize it so it stops
    // covering the buttons. Not persisted: raw-px offsets don't survive a resolution change.
    // Opens a notch under full size: at 1.0 it covered too much of a handheld's screen.
    private const val EDITOR_PANEL_DEFAULT_SCALE = 0.9f
    private val editorPanelDxP = mutableFloatStateOf(0f)
    private val editorPanelDyP = mutableFloatStateOf(0f)
    private val editorPanelScaleP = mutableFloatStateOf(EDITOR_PANEL_DEFAULT_SCALE)
    private val editorPanelDxL = mutableFloatStateOf(0f)
    private val editorPanelDyL = mutableFloatStateOf(0f)
    private val editorPanelScaleL = mutableFloatStateOf(EDITOR_PANEL_DEFAULT_SCALE)

    fun editorPanelDx(landscape: Boolean) = if (landscape) editorPanelDxL else editorPanelDxP
    fun editorPanelDy(landscape: Boolean) = if (landscape) editorPanelDyL else editorPanelDyP
    fun editorPanelScale(landscape: Boolean) = if (landscape) editorPanelScaleL else editorPanelScaleP

    fun resetEditorPanel(landscape: Boolean) {
        editorPanelDx(landscape).floatValue = 0f
        editorPanelDy(landscape).floatValue = 0f
        editorPanelScale(landscape).floatValue = EDITOR_PANEL_DEFAULT_SCALE
    }

    /** Held-state for the DS2 pressure-sensitivity modifier. While true, the
     *  pressure-capable buttons report ~50% pressure (PCSX2's
     *  DEFAULT_PRESSURE_MODIFIER) for soft presses (MGS, GTA). Driven by the
     *  on-screen PRESSURE button and the bound physical button. */
    val pressureModifierHeld = mutableStateOf(false)

    /** Full native press range. setPadButton maps 0..PRESSURE_FULL_RANGE onto state 0..1, and
     *  treats a range of exactly 0 as "no modifier — full press". */
    const val PRESSURE_FULL_RANGE = 32767

    /** How hard the modifier presses, as a percentage of a full press. 50 reproduces the value
     *  that used to be hardcoded (PCSX2's DEFAULT_PRESSURE_MODIFIER), which is why the on-screen
     *  PRESSURE button was stuck at exactly half. Clamped away from BOTH ends deliberately: 0
     *  would collide with the "full press" sentinel above, and 100 is indistinguishable from not
     *  holding the modifier at all — neither is a usable setting. Persisted. */
    val pressurePercent = mutableIntStateOf(50)

    fun setPressurePercent(v: Int) {
        val c = v.coerceIn(5, 95)
        pressurePercent.intValue = c
        // Persisted immediately rather than waiting for the layout save() — this is driven from a
        // settings slider, not from the layout editor, so save() may never be called.
        runCatching { MainActivityRuntime.prefs.edit().putInt(KEY_PRESSURE_PERCENT, c).apply() }
    }

    /** How far a thumb moves from a touch stick's centre for full tilt, as a percentage of the
     *  default reach (the thumb cap's travel, two thirds of the stick's radius). One value for
     *  every touch stick: the on-screen ones and the invisible half-screen ones. A longer reach
     *  leaves more of the drag for walking and slow aiming; the thumb art stays inside the ring
     *  and reaches its edge exactly at full tilt either way. Persisted. */
    val stickTravelPercent = mutableIntStateOf(100)

    fun setStickTravelPercent(v: Int) {
        val c = v.coerceIn(STICK_TRAVEL_MIN, STICK_TRAVEL_MAX)
        stickTravelPercent.intValue = c
        runCatching { MainActivityRuntime.prefs.edit().putInt(KEY_STICK_TRAVEL, c).apply() }
    }

    const val STICK_TRAVEL_MIN = 50
    const val STICK_TRAVEL_MAX = 250

    // PS2 DualShock2 pressure-sensitive inputs (keycodes match native-lib.cpp's
    // setPadButton map): d-pad, face buttons, L1/L2/R1/R2. Start/Select/L3/R3 are
    // digital-only, so the modifier never touches them.
    private val PRESSURE_KEYCODES = setOf(
        19, 20, 21, 22,        // d-pad up/down/left/right
        96, 97, 99, 100,       // cross/circle/square/triangle
        102, 103, 104, 105,    // L1/R1/L2/R2
    )

    /** Range to send for [keycode] given the current modifier state: a reduced
     *  (soft) range while the modifier is held on a pressure-capable button,
     *  else 0 (full press). */
    fun pressureRangeFor(keycode: Int): Int {
        if (keycode !in PRESSURE_KEYCODES) return 0
        return if (pressureModifierHeld.value)
            (PRESSURE_FULL_RANGE * pressurePercent.intValue / 100).coerceAtLeast(1)
        else 0
    }

    /** Whether [keycode] is one of the DualShock2's pressure-sensitive inputs. */
    fun isPressureCapable(keycode: Int): Boolean = keycode in PRESSURE_KEYCODES

    internal val outputs = com.armsx2.input.PadOutputs(::pressureRangeFor, { pressureModifierHeld.value = it }) { port, code, range, pressed ->
        kr.co.iefriends.pcsx2.NativeApp.setPadButtonForPort(port, code, range, pressed)
    }

    fun reapplyPressureToHeldButtons() = outputs.refresh()

    fun resetPadOutputs() {
        macroRunnables.values.forEach { macroHandler.removeCallbacks(it) }
        macroRunnables.clear()
        macroPressed.clear()
        outputs.clear()
    }

    fun releaseDevice(deviceId: Int) {
        val prefix = "pad$deviceId:"
        for (key in macroPressed.keys.filter { it.substringAfter(':').startsWith(prefix) }) {
            macroRunnables.remove(key)?.let { macroHandler.removeCallbacks(it) }
            macroPressed.remove(key)
        }
        outputs.release(prefix)
    }

    /** On-screen touch controls visibility. 0 = Off, never shown (for physical-controls devices
     *  like the RP6); 1..10 = auto-hide after that many seconds of no touch; 11 = Auto, shown
     *  unless a gamepad is connected (the default): on a handheld ([autoFollowsGamepad]) they stay
     *  hidden with one connected and a touch does not bring them back, so its screen is not covered
     *  by buttons it has in hardware; elsewhere a pad's first press hides them and a touch brings
     *  them back; 12 = Always, shown even with a gamepad connected. Persisted.
     *
     *  Always exists for people who play with a controller AND touch buttons at once. Whether the
     *  pad is drawn right now is [padShown], not this value alone. */
    val visibilityMode = mutableIntStateOf(VISIBILITY_AUTO)
    const val VISIBILITY_OFF = 0
    const val VISIBILITY_AUTO = 11
    const val VISIBILITY_ALWAYS = 12

    /** Whether Auto follows an attached gamepad at all. Only on a handheld, where the pad is built
     *  in and the buttons would cover controls the device already has. On a phone a pad is
     *  something paired, and an accessory can pass for one: a Bluetooth headset kept the buttons
     *  hidden with no controller in sight. There Auto keeps the older rule, set out at
     *  [onControllerInputDetected]: a pad's first press hides them, a touch brings them back. */
    val autoFollowsGamepad by lazy { com.armsx2.input.ControllerMappings.handheldWithBuiltInPad() }

    /** True while a real gamepad is attached ([com.armsx2.input.PadRouter.hasPhysicalGamepad]) on a
     *  device where [autoFollowsGamepad]; always false elsewhere. Decides whether Auto shows the
     *  touch controls, and hides the on-screen pause button, since the pad's Back button opens the
     *  menu. Kept current by MainActivityRuntime's input-device listener through
     *  [refreshGamepadConnected]. */
    val gamepadConnected = mutableStateOf(false)

    private fun padAttached() =
        autoFollowsGamepad && com.armsx2.input.PadRouter.hasPhysicalGamepad()

    private val padHandler by lazy { android.os.Handler(android.os.Looper.getMainLooper()) }
    private val padGoneCheck = Runnable {
        gamepadConnected.value = padAttached()
    }

    /** Re-read whether a gamepad is attached. Appearing is acted on at once; disappearing only
     *  after [GAMEPAD_GONE_DEBOUNCE_MS], because some handhelds drop and re-add their built-in pad
     *  around sleep/wake and the touch controls would flash on every time. */
    fun refreshGamepadConnected() {
        padHandler.removeCallbacks(padGoneCheck)
        if (padAttached()) gamepadConnected.value = true
        else if (gamepadConnected.value) padHandler.postDelayed(padGoneCheck, GAMEPAD_GONE_DEBOUNCE_MS)
    }

    private const val GAMEPAD_GONE_DEBOUNCE_MS = 2000L

    /** Side-by-side VR is on (Settings' output.vrSideBySide): the phone sits in a headset, so the
     *  on-screen pad is not drawn; a controller, Back or a long press still open the menu. Main
     *  thread only: Settings posts it here. */
    val sideBySideVR = mutableStateOf(false)

    fun noteSideBySideVR(enabled: Boolean) {
        sideBySideVR.value = enabled
    }

    /** Whether the on-screen pad is drawn and answers touches (the layout editor aside). The one
     *  rule behind the overlay, so the setting, the quick-menu row and the screen cannot disagree.
     *  Auto ignores [visible] while a gamepad is attached: a stray touch must not bring the buttons
     *  back. Reads Compose state, so a composable that calls it recomposes when any input changes. */
    fun padShown(): Boolean = when {
        sideBySideVR.value -> false
        else -> padShownForMode()
    }

    private fun padShownForMode(): Boolean = when (visibilityMode.intValue) {
        VISIBILITY_OFF -> false
        VISIBILITY_AUTO -> visible.value && !gamepadConnected.value
        else -> visible.value
    }

    /** The four named choices the settings screen and the pause menu both offer: Auto, Always, Off
     *  and Auto-hide, which stands for any of the timed modes 1..10. [visibilityChoice] maps the
     *  stored mode onto one of them and [chooseVisibility] maps one back, so the two screens show
     *  and set the same thing. */
    const val CHOICE_AUTO_HIDE = 1
    val visibilityChoices = intArrayOf(VISIBILITY_AUTO, VISIBILITY_ALWAYS, VISIBILITY_OFF, CHOICE_AUTO_HIDE)

    fun visibilityChoice(): Int = visibilityMode.intValue.let { if (it in 1..10) CHOICE_AUTO_HIDE else it }

    /** Pick one of [visibilityChoices]. Auto-hide keeps the seconds already chosen, else starts at 5. */
    fun chooseVisibility(choice: Int) {
        val seconds = MainActivityRuntime.prefs.getInt(KEY_AUTO_HIDE_SECONDS, visibilityMode.intValue.takeIf { it in 1..10 } ?: 5).coerceIn(1, 10)
        setVisibilityMode(if (choice == CHOICE_AUTO_HIDE) seconds else choice)
    }

    /** Which player the on-screen controls play as: 0 = Player 1, 1 = Player 2. Player 2 is for
     *  two people on one device, one on a controller and one on the touch screen. Persisted; the
     *  running game uses [playerPort], fixed when it boots. */
    val touchPlayer = mutableIntStateOf(0)

    /** The PS2 port the on-screen controls drive in the running game, fixed at boot from
     *  [touchPlayer] (MainActivityRuntime.applyRendererPrefs). Player 2's port can only be plugged
     *  in at boot, so a mid-game switch would have sent every touch to an empty port. */
    @Volatile @JvmField var playerPort = 0

    fun setTouchPlayer(player: Int) {
        touchPlayer.intValue = player.coerceIn(0, 1)
        persist()
    }

    /** Bumped on every touch interaction (screen tap or on-screen button press)
     *  so the auto-hide timer restarts. Not persisted. */
    val interactionTick = mutableIntStateOf(0)

    // ---- On-screen macro / combo buttons (Macro1-4) ----------------------------
    // Each macro fires a user-chosen SET of pad buttons at once (e.g. R1+R2+R3).
    // Stored per macro under touch.macro.<id> = comma-separated TouchButtonId names.
    private const val KEY_MACRO_PREFIX = "touch.macro."

    /** Bumped when any macro's button set changes so the config UI + overlay recompose. */
    val macroBindTick = mutableIntStateOf(0)

    /** One input a macro can fire.
     *
     *  Keyed by the native [code] the pad path takes, NOT by [TouchButtonId]: the
     *  directional inputs a macro wants have no TouchButtonId at all. The on-screen
     *  D-pad is ONE widget (`DPAD`) and each stick is one widget (`L_STICK`/`R_STICK`),
     *  because that's what you draw — but a macro needs "L-Stick Up" specifically, and
     *  there is no id for it. The codes exist regardless (the analog dispatcher already
     *  emits 110-113 / 120-123), so the macro speaks codes and sidesteps the widget
     *  vocabulary entirely. */
    data class MacroTarget(val code: Int, val label: String)

    /** Sentinel for the pressure MODIFIER, which is not a button — it's a flag that makes
     *  the buttons around it send a soft (~50%) press (see [pressureRangeFor]). Negative
     *  so it can never collide with a real keycode. */
    const val MACRO_CODE_PRESSURE = -2

    /** Everything a macro may fire, in display order. Mirrors the set other builds offer:
     *  face / shoulders / clicks / menu, plus the D-pad, the analog toggle, the pressure
     *  modifier and both sticks' directions. */
    val macroAssignableTargets: List<MacroTarget> = listOf(
        MacroTarget(KeyEvent.KEYCODE_BUTTON_Y, "Triangle"),
        MacroTarget(KeyEvent.KEYCODE_BUTTON_B, "Circle"),
        MacroTarget(KeyEvent.KEYCODE_BUTTON_A, "Cross"),
        MacroTarget(KeyEvent.KEYCODE_BUTTON_X, "Square"),
        MacroTarget(KeyEvent.KEYCODE_BUTTON_L1, "L1"),
        MacroTarget(KeyEvent.KEYCODE_BUTTON_R1, "R1"),
        MacroTarget(KeyEvent.KEYCODE_BUTTON_L2, "L2"),
        MacroTarget(KeyEvent.KEYCODE_BUTTON_R2, "R2"),
        MacroTarget(KeyEvent.KEYCODE_BUTTON_THUMBL, "L3"),
        MacroTarget(KeyEvent.KEYCODE_BUTTON_THUMBR, "R3"),
        MacroTarget(KeyEvent.KEYCODE_BUTTON_START, "Start"),
        MacroTarget(KeyEvent.KEYCODE_BUTTON_SELECT, "Select"),
        MacroTarget(KeyEvent.KEYCODE_DPAD_UP, "Up"),
        MacroTarget(KeyEvent.KEYCODE_DPAD_RIGHT, "Right"),
        MacroTarget(KeyEvent.KEYCODE_DPAD_DOWN, "Down"),
        MacroTarget(KeyEvent.KEYCODE_DPAD_LEFT, "Left"),
        // 200 = PAD_ANALOG in native-lib.cpp's setPadButton (the DualShock2 mode button).
        MacroTarget(200, "Analog"),
        MacroTarget(MACRO_CODE_PRESSURE, "Pressure"),
        // Stick directions, as the analog dispatcher numbers them:
        // 110 up / 111 right / 112 down / 113 left, and 120-123 for the right stick.
        MacroTarget(110, "L-Stick Up"),
        MacroTarget(111, "L-Stick Right"),
        MacroTarget(112, "L-Stick Down"),
        MacroTarget(113, "L-Stick Left"),
        MacroTarget(120, "R-Stick Up"),
        MacroTarget(121, "R-Stick Right"),
        MacroTarget(122, "R-Stick Down"),
        MacroTarget(123, "R-Stick Left"),
    )

    fun macroTargetFor(code: Int): MacroTarget? = macroAssignableTargets.firstOrNull { it.code == code }

    /** Codes macro [id] fires, in the order they were picked (empty if unconfigured).
     *  Macros saved before #746 were stored in display order, so they read back unchanged.
     *
     *  Reads BOTH forms: this used to store TouchButtonId names, so an existing macro's
     *  "CROSS,R1" still resolves — each token is mapped to its keycode. New writes are
     *  codes, so the migration happens the next time a macro is edited and nothing has to
     *  be rewritten up front. */
    fun macroCodes(id: TouchButtonId): List<Int> {
        val raw = MainActivityRuntime.prefs.getString(KEY_MACRO_PREFIX + id.name, "").orEmpty()
        if (raw.isEmpty()) return emptyList()
        val codes = raw.split(",").mapNotNull { token ->
            token.toIntOrNull()
                ?: runCatching { TouchButtonId.valueOf(token).keycode }.getOrNull()
        }.distinct()
        // Stored order, and anything unrecognised drops out.
        val known = macroAssignableTargets.mapTo(HashSet()) { it.code }
        return codes.filter { it in known }
    }

    fun setMacroCodes(id: TouchButtonId, codes: List<Int>) {
        // In the order given, which is the order they were picked: Press in order reads it (#746).
        val known = macroAssignableTargets.mapTo(HashSet()) { it.code }
        val csv = codes.distinct().filter { it in known }.joinToString(",")
        MainActivityRuntime.prefs.edit { putString(KEY_MACRO_PREFIX + id.name, csv) }
        invalidateRuntimeMacroCache()
        macroBindTick.intValue++
    }

    // Optional PHYSICAL-controller trigger per macro: bind a physical button to fire
    // the macro's button set (the same set the on-screen M1-M4 buttons use). Stored
    // separately so a macro can be touch-only, physical-only, or both. KEYCODE_UNKNOWN
    // (0) = no physical trigger.
    private const val KEY_MACRO_PHYS_PREFIX = "touch.macro.phys."

    fun macroPhysicalCode(id: TouchButtonId): Int =
        MainActivityRuntime.prefs.getInt(KEY_MACRO_PHYS_PREFIX + id.name, KeyEvent.KEYCODE_UNKNOWN)

    fun setMacroPhysicalCode(id: TouchButtonId, keycode: Int) {
        MainActivityRuntime.prefs.edit { putInt(KEY_MACRO_PHYS_PREFIX + id.name, keycode)}
        invalidateRuntimeMacroCache()
        macroBindTick.intValue++
    }

    fun clearMacroPhysicalCode(id: TouchButtonId) = setMacroPhysicalCode(id, KeyEvent.KEYCODE_UNKNOWN)

    // ---- Macro frequency (turbo) ----------------------------------------------
    // Holding a macro can TOGGLE its button set instead of just holding it down —
    // NetherSX2 calls this Frequency, and it's what stops mash-heavy games (and
    // fighting-game inputs) from costing you a thumb.

    private const val KEY_MACRO_FREQ_PREFIX = "touch.macro.freq."

    /** Upper bound on the interval. A second between toggles is already past useful, and
     *  it keeps the slider walkable on a D-pad. */
    const val MACRO_FREQ_MAX = 60

    /** Frames between toggles while a macro is held. 0 = hold the buttons down, which is
     *  the original behaviour and stays the default. */
    fun macroFrequency(id: TouchButtonId): Int =
        MainActivityRuntime.prefs.getInt(KEY_MACRO_FREQ_PREFIX + id.name, 0).coerceIn(0, MACRO_FREQ_MAX)

    fun setMacroFrequency(id: TouchButtonId, frames: Int) {
        MainActivityRuntime.prefs.edit {
            putInt(KEY_MACRO_FREQ_PREFIX + id.name, frames.coerceIn(0, MACRO_FREQ_MAX))
        }
        macroBindTick.intValue++
    }

    // ---- Macro pressure ----------------------------------------------------------
    // How hard a macro presses its pressure-sensitive buttons. NetherSX2 players kept duplicate
    // macros of one button at different pressures -- two map zoom levels on Square -- and the only
    // pressure here was the one global modifier amount (Cotcho). Per macro now; 100 = a full
    // press, which is what every macro did before and stays the default.

    private const val KEY_MACRO_PRESSURE_PREFIX = "touch.macro.pressure."

    /** Lowest pressure a macro may press with; below this the game reads no press at all. */
    const val MACRO_PRESSURE_MIN = 5

    fun macroPressure(id: TouchButtonId): Int =
        MainActivityRuntime.prefs.getInt(KEY_MACRO_PRESSURE_PREFIX + id.name, 100).coerceIn(MACRO_PRESSURE_MIN, 100)

    fun setMacroPressure(id: TouchButtonId, percent: Int) {
        MainActivityRuntime.prefs.edit {
            putInt(KEY_MACRO_PRESSURE_PREFIX + id.name, percent.coerceIn(MACRO_PRESSURE_MIN, 100))
        }
        macroBindTick.intValue++
    }

    // ---- Press in order (#746) -------------------------------------------------------
    // A macro presses all its buttons in one instant, so the game gets them as a single state.
    // Some inputs need one held before the next arrives (L2, then L-Stick Up, then Triangle), and
    // the order the buttons were picked in could not say so. Opt-in per macro; off keeps every
    // existing macro exactly as it was.

    private const val KEY_MACRO_ORDER_PREFIX = "touch.macro.inorder."

    fun macroInOrder(id: TouchButtonId): Boolean =
        MainActivityRuntime.prefs.getBoolean(KEY_MACRO_ORDER_PREFIX + id.name, false)

    fun setMacroInOrder(id: TouchButtonId, on: Boolean) {
        MainActivityRuntime.prefs.edit { putBoolean(KEY_MACRO_ORDER_PREFIX + id.name, on) }
        macroBindTick.intValue++
    }

    /** A frame in ms. The emulated console is the thing being counted, so 60Hz — an NTSC
     *  frame. This is the one approximation here: a PAL title's frames are 20ms, so its
     *  toggle runs ~17% fast. Not worth chasing the live refresh rate for a turbo. */
    private const val MACRO_FRAME_MS = 1000.0 / 60.0

    /** Shortest time a macro may hold a pad state. The emulated pad is sampled on the VM's own
     *  schedule (~1 frame), so anything briefer can fall between samples and vanish — see the
     *  same ~24ms floor used for synthesized keyboard/pad input elsewhere. */
    private const val MACRO_MIN_STATE_MS = 24L

    private val macroHandler = android.os.Handler(android.os.Looper.getMainLooper())
    private val macroRunnables = HashMap<String, Runnable>()

    /** Macros firing right now, by the key of whoever fires them (a touch, a glide, a pad
     *  trigger), so the on-screen button can light up while held the way P½ does. */
    val macroPressed = androidx.compose.runtime.mutableStateMapOf<String, TouchButtonId>()

    /**
     * Press ([down]) or release a macro, honouring its [macroFrequency].
     *
     * [send] sends ONE button, so each call site keeps its own routing — the on-screen
     * buttons go through setPadButton, a physical trigger through sendKeyAction with a
     * player port. [key] separates those concurrent uses of the same macro (touch and a
     * pad, or two ports) so one release can't cancel another's turbo.
     *
     * Release ALWAYS emits an up for every button, even mid-toggle: a macro let go on the
     * "on" half of its cycle would otherwise leave the buttons stuck down.
     */
    fun fireMacro(id: TouchButtonId, key: String, down: Boolean, send: (Int, Boolean, String, Int?) -> Unit) {
        val codes = macroCodes(id)
        if (codes.isEmpty()) return
        // Pressure is a modifier, not a button: it makes the OTHER buttons send a soft
        // press. So it's held for the whole macro rather than emitted — and it is
        // deliberately NOT toggled by the turbo below, since a modifier that flickers
        // would just alternate the press strength.
        val wantsPressure = MACRO_CODE_PRESSURE in codes
        val buttons = codes.filter { it != MACRO_CODE_PRESSURE }
        val runKey = "${id.name}:$key"
        // This macro's own pressure, for its pressure-sensitive buttons. 100 = full press = none.
        val pressure = macroPressure(id)
        val owner = "$key:macro:${id.name}"
        fun emit(code: Int, pressed: Boolean) {
            val range = if (pressure < 100 && code in PRESSURE_KEYCODES) PRESSURE_FULL_RANGE * pressure / 100 else null
            send(code, pressed, owner, range)
        }
        if (!down) {
            macroRunnables.remove(runKey)?.let { macroHandler.removeCallbacks(it) }
            buttons.forEach { emit(it, false) }
            outputs.modifier(owner, false)
            macroPressed.remove(runKey)
            return
        }
        macroPressed[runKey] = id
        // Set BEFORE the buttons go down — pressureRangeFor is read at emit time, so the
        // order is what decides whether the press is soft.
        if (wantsPressure) outputs.modifier(owner, true)
        if (buttons.isEmpty()) return
        val frames = macroFrequency(id)
        if (frames <= 0 && buttons.size > 1 && macroInOrder(id)) {
            // Press in order (#746): one button per sampled state, in the order they were picked,
            // each staying down; the release above lets them all go together. Kept in
            // macroRunnables until then, so a release mid-sequence cancels the rest and key
            // auto-repeat can't start it over.
            if (macroRunnables.containsKey(runKey)) return
            var next = 0
            val runnable = object : Runnable {
                override fun run() {
                    emit(buttons[next], true)
                    next++
                    if (next < buttons.size) macroHandler.postDelayed(this, MACRO_MIN_STATE_MS)
                }
            }
            macroRunnables[runKey] = runnable
            runnable.run()
            return
        }
        if (frames <= 0) {
            buttons.forEach { emit(it, true) }
            return
        }
        // Key auto-repeat re-delivers DOWN while held; the first one owns the toggle.
        if (macroRunnables.containsKey(runKey)) return
        // ★ The floor is a SAMPLING limit, not a rounding nicety. The VM samples the pad on its
        // own schedule, so a state held shorter than ~24ms can land entirely between two samples
        // and never register — the turbo then looks dead rather than fast (reported against
        // NetherSX2, whose fast frequencies do fire). 16ms was below that threshold, so the
        // quickest settings emitted presses the emulated pad never saw.
        val periodMs = (frames * MACRO_FRAME_MS).toLong().coerceAtLeast(MACRO_MIN_STATE_MS)
        var pressed = false
        val runnable = object : Runnable {
            override fun run() {
                pressed = !pressed
                buttons.forEach { emit(it, pressed) }
                macroHandler.postDelayed(this, periodMs)
            }
        }
        macroRunnables[runKey] = runnable
        macroHandler.post(runnable)
    }

    /**
     * Rapid-fire for ONE button (#619), on the same timer and the same sampling floor as a
     * macro's Frequency.
     *
     * Separate from [fireMacro] rather than folded into it because a macro is a SET of codes
     * plus a pressure modifier, and collapsing a single button into that shape would mean
     * building a list to throw it away. What matters is that both share [macroRunnables], so a
     * release always finds and cancels the toggle it started, and [MACRO_MIN_STATE_MS], so the
     * fastest settings still produce presses the VM actually samples.
     *
     * [key] namespaces concurrent users of the same button the way it does for macros.
     */
    fun fireTurboButton(keycode: Int, key: String, down: Boolean, frames: Int, emit: (Int, Boolean) -> Unit) {
        val runKey = "btn$keycode:$key"
        if (!down) {
            macroRunnables.remove(runKey)?.let { macroHandler.removeCallbacks(it) }
            // Always emit the up, even mid-cycle: let go on the "on" half and the button would
            // otherwise stay down in the emulator.
            emit(keycode, false)
            return
        }
        if (frames <= 0) {
            emit(keycode, true)
            return
        }
        if (macroRunnables.containsKey(runKey)) return // already firing
        val periodMs = (frames * MACRO_FRAME_MS).toLong().coerceAtLeast(MACRO_MIN_STATE_MS)
        var pressed = false
        val runnable = object : Runnable {
            override fun run() {
                pressed = !pressed
                emit(keycode, pressed)
                macroHandler.postDelayed(this, periodMs)
            }
        }
        macroRunnables[runKey] = runnable
        macroHandler.post(runnable)
    }

    /** The macro a physical [keycode] triggers — only if it's bound AND has buttons
     *  configured. Checked in the gameplay key path (Main) before normal pad routing. */
    @Volatile private var runtimeMacroMap: Map<Int, TouchButtonId>? = null

    fun invalidateRuntimeMacroCache() {
        runtimeMacroMap = null
    }

    private fun runtimeMacroMap(): Map<Int, TouchButtonId> =
        runtimeMacroMap ?: synchronized(this) {
            runtimeMacroMap ?: buildMap {
                listOf(TouchButtonId.MACRO1, TouchButtonId.MACRO2, TouchButtonId.MACRO3, TouchButtonId.MACRO4)
                    .forEach { id ->
                        val physical = macroPhysicalCode(id)
                        if (physical != KeyEvent.KEYCODE_UNKNOWN &&
                            macroCodes(id).isNotEmpty() &&
                            !containsKey(physical)
                        ) {
                            put(physical, id)
                        }
                    }
            }.also { runtimeMacroMap = it }
        }

    fun warmRuntimeMacroCache() {
        runtimeMacroMap()
    }

    fun macroForPhysicalCode(keycode: Int): TouchButtonId? {
        if (keycode == KeyEvent.KEYCODE_UNKNOWN) return null
        return runtimeMacroMap()[keycode]
    }

    /** Set true once load() has run — used to avoid clobbering disk state
     *  on first composition. */
    private var loaded = false

    fun ensureLoaded() {
        if (loaded) return
        loaded = true
        load()
    }

    /** The orientation [activeLayout] was put on screen for. */
    private var shownPortrait = false

    private fun show(layout: TouchLayout) {
        activeLayout.value = layout
        shownPortrait = portrait.value
    }

    /** Put [profile]'s layout for the orientation on screen on the controls. */
    private fun showLayoutOf(profile: TouchProfile) = show(profile.layoutFor(portrait.value).copy())

    /** Key of the running game's own layouts (see [gameLayoutKey]), which come before the profile in use.
     *  Null for no such game, and once the player has picked a profile over them. */
    private var ownLayoutsKey: String? = null

    /** Make [profile] the one in use and show it. This ends a reset, which was for the layout shown before, unless it
     *  is saved as this profile. */
    private fun useProfile(profile: TouchProfile) {
        activeProfileName.value = profile.name
        showLayoutOf(profile)
        if (reset?.savedAs != profile) reset = null
        ownLayoutsKey = null
    }

    private fun load() {
        val raw = MainActivityRuntime.prefs.getString(KEY_PROFILES, null)
        profiles.clear()
        if (raw != null) {
            runCatching {
                val arr = JSONArray(raw)
                for (i in 0 until arr.length()) {
                    val obj = arr.getJSONObject(i)
                    profiles.add(TouchProfile.fromJson(obj))
                }
            }
        }
        // Merge in portable profiles from <DataRoot>/inputprofiles/ that aren't
        // already in prefs — lets profiles survive a data-folder move (the user's
        // pain point) and be shared/hand-dropped. Prefs stays the live source.
        takeInFolder()
        if (profiles.isEmpty()) {
            profiles.add(TouchProfile("Default", TouchLayout.default()))
        }

        val active = MainActivityRuntime.prefs.getString(KEY_ACTIVE, null) ?: profiles.first().name
        activeProfileName.value = active
        val match = profiles.firstOrNull { it.name == active } ?: profiles.first()
        showLayoutOf(match)
        opacity.floatValue = MainActivityRuntime.prefs.getFloat(KEY_OPACITY, 0.55f).coerceIn(0.0f, 1.0f)
        pressurePercent.intValue = MainActivityRuntime.prefs.getInt(KEY_PRESSURE_PERCENT, 50).coerceIn(5, 95)
        stickTravelPercent.intValue = MainActivityRuntime.prefs.getInt(KEY_STICK_TRAVEL, 100)
            .coerceIn(STICK_TRAVEL_MIN, STICK_TRAVEL_MAX)
        faceMultiTouch.value = MainActivityRuntime.prefs.getBoolean(KEY_FACE_MULTI, true)
        gestureEnabled.value = MainActivityRuntime.prefs.getBoolean(KEY_GESTURE_ON, false)
        gestureSwipeUp.intValue = MainActivityRuntime.prefs.getInt(KEY_GESTURE_UP, 0)
        gestureSwipeDown.intValue = MainActivityRuntime.prefs.getInt(KEY_GESTURE_DOWN, 0)
        gestureSwipeLeft.intValue = MainActivityRuntime.prefs.getInt(KEY_GESTURE_LEFT, 0)
        gestureSwipeRight.intValue = MainActivityRuntime.prefs.getInt(KEY_GESTURE_RIGHT, 0)
        gestureSwipeSensitivity.floatValue =
            MainActivityRuntime.prefs.getFloat(KEY_GESTURE_SENS, 0.17f).coerceIn(0.05f, 0.60f)
        gestureDoubleTap.intValue = MainActivityRuntime.prefs.getInt(KEY_GESTURE_DTAP, 0)
        gestureDoubleTapHold.value = MainActivityRuntime.prefs.getBoolean(KEY_GESTURE_DTAP_HOLD, false)
        glideMode.value = MainActivityRuntime.prefs.getString(KEY_GLIDE_MODE, null)
            ?.let { name -> GlideMode.entries.firstOrNull { it.name == name } }
            // Never set: carry over the old on/off exactly, so the update changes nothing.
            ?: if (MainActivityRuntime.prefs.getBoolean(KEY_TOUCH_GLIDING, false)) GlideMode.HOLD_ALL
               else GlideMode.FOLLOW
        touchHaptics.value = MainActivityRuntime.prefs.getBoolean(KEY_TOUCH_HAPTICS, true)
        multiTouchRadius.floatValue = MainActivityRuntime.prefs.getFloat(KEY_MULTI_RADIUS, 0.62f).coerceIn(0.50f, 0.95f)
        tightShoulders.value = MainActivityRuntime.prefs.getBoolean(KEY_TIGHT_SHOULDERS, false)
        dpadSpacing.floatValue = MainActivityRuntime.prefs.getFloat(KEY_DPAD_SPACING, 0.0f).coerceIn(0.0f, 0.35f)
        floatingStick.value = MainActivityRuntime.prefs.getBoolean(KEY_FLOATING_STICK, false)
        stickTapClick.value = MainActivityRuntime.prefs.getBoolean(KEY_STICK_TAP_CLICK, false)
        fullHalfSticks.value = MainActivityRuntime.prefs.getBoolean(KEY_FULL_HALF_STICKS, false)
        fullHalfKeepLeftStick.value = MainActivityRuntime.prefs.getBoolean(KEY_FULL_HALF_KEEP_LEFT, false)
        analogExtraEnabled.value = MainActivityRuntime.prefs.getBoolean(KEY_ANALOG_EXTRA, false)
        analogExtraKeycode.intValue = MainActivityRuntime.prefs.getInt(KEY_ANALOG_EXTRA_CODE, 96)
        analogExtraDistance.floatValue =
            MainActivityRuntime.prefs.getFloat(KEY_ANALOG_EXTRA_DIST, 0.35f).coerceIn(0.1f, 1.5f)
        gridSnap.value = MainActivityRuntime.prefs.getBoolean(KEY_GRID_SNAP, false)
        visibilityMode.intValue = MainActivityRuntime.prefs.getInt(KEY_VIS_MODE, 11).coerceIn(0, VISIBILITY_ALWAYS)
        touchPlayer.intValue = MainActivityRuntime.prefs.getInt(KEY_TOUCH_PLAYER, 0).coerceIn(0, 1)
        if (visibilityMode.intValue == 0) visible.value = false
        refreshGamepadConnected()
        // #357: show/hide became tap-to-reveal (inverted). Seed the new pref from the old one so
        // anyone who had the button hidden keeps it hidden — now as tap-to-reveal, which still
        // opens the menu. Defaults chain to false (glyph visible) for everyone else.
        pauseTapToReveal.value = MainActivityRuntime.prefs.getBoolean(
            KEY_PAUSE_TAP_REVEAL, !MainActivityRuntime.prefs.getBoolean(KEY_SHOW_PAUSE, true))

        // One-shot 2.4.7 defaults migration: existing users have saved prefs/layouts
        // that predate the new defaults (multi-touch was off, the Pressure button was
        // visible), so the default flips above don't reach them. Apply once; after this
        // the user's own choices stick.
        if (!MainActivityRuntime.prefs.getBoolean(KEY_DEFAULTS_MIGRATED_247, false)) {
            faceMultiTouch.value = true
            fun hidePressure(layout: TouchLayout): TouchLayout = layout.copy(
                buttons = layout.buttons.map {
                    if (it.id.kind == TouchButtonId.Kind.PRESSURE) it.copy(enabled = false) else it
                }
            )
            activeLayout.value = hidePressure(activeLayout.value)
            MainActivityRuntime.prefs.edit { putBoolean(KEY_DEFAULTS_MIGRATED_247, true) }
            persist { for (i in profiles.indices) profiles[i] = profiles[i].copy(layout = hidePressure(profiles[i].layout)) }
        }

        // #357 one-shot (pass 2): the pause hotspot moved from an invisible dead-centre long-press
        // zone to a visible top-right single-tap button. Pass 1 only rewrote the GLOBAL profiles,
        // so every per-game / per-CRC / per-orientation layout (touch.layout.game.*, loaded lazily
        // when a game boots) kept the old centred hotspot — and now that it draws a real glyph it
        // landed a big ⏸ in the middle of the screen. This pass sweeps every stored layout. A
        // widget the user deliberately moved keeps its spot; new/reset layouts get default().
        if (!MainActivityRuntime.prefs.getBoolean(KEY_PAUSE_TOPRIGHT_MIGRATED_3, false)) {
            activeLayout.value = relocatePause(activeLayout.value)

            val storedLayouts = MainActivityRuntime.prefs.all
                .filterKeys { it.startsWith(KEY_LAYOUT_GAME_PREFIX) }
            if (storedLayouts.isNotEmpty()) {
                MainActivityRuntime.prefs.edit {
                    for ((key, value) in storedLayouts) {
                        val raw = value as? String ?: continue
                        val fixed = runCatching {
                            relocatePause(TouchLayout.fromJson(JSONObject(raw))).toJson().toString()
                        }.getOrNull() ?: continue
                        putString(key, fixed)
                    }
                }
            }
            MainActivityRuntime.prefs.edit { putBoolean(KEY_PAUSE_TOPRIGHT_MIGRATED_3, true) }
            persist { for (i in profiles.indices) profiles[i] = profiles[i].copy(layout = relocatePause(profiles[i].layout)) }
        }
    }

    /** Move a legacy pause widget off a spot we shipped and out of the old hotspot size. Shared
     *  by the one-shot migration across global profiles and every per-game layout blob. */
    private fun relocatePause(layout: TouchLayout): TouchLayout = layout.copy(
        buttons = layout.buttons.map {
            if (it.id != TouchButtonId.PAUSE) return@map it
            // Two positions we shipped and then moved off: the original invisible-hotspot spot
            // (dead centre, terrible once it draws a real glyph), and the first top-right attempt,
            // which landed on top of R2. Anywhere else is the user's own placement — left alone.
            val legacyCentre = kotlin.math.abs(it.xFrac - 0.48f) < 0.10f &&
                               kotlin.math.abs(it.yFrac - 0.50f) < 0.10f
            val overlappedR2Corner = kotlin.math.abs(it.xFrac - 0.955f) < 0.04f &&
                                     kotlin.math.abs(it.yFrac - 0.055f) < 0.04f
            when {
                legacyCentre || overlappedR2Corner ->
                    it.copy(xFrac = PAUSE_DEFAULT_X, yFrac = PAUSE_DEFAULT_Y, sizeDp = PAUSE_DEFAULT_DP)
                // Sized as an invisible touch target rather than an icon — shrink it to the
                // visible default wherever the user has since dragged it to.
                it.sizeDp > 72f -> it.copy(sizeDp = PAUSE_DEFAULT_DP)
                else -> it
            }
        }
    )

    /** Store the settings and the profiles, in prefs and in the portable folder, once [change] has changed the profiles.
     *  They are changed nowhere else: a file in the folder that differs from its profile before the change is one the
     *  player put there, and becomes another profile. */
    private fun persist(change: () -> Unit = {}) = copies.update(profilesDir(), profilesByName()) { others ->
        addProfiles(others)
        change()
        val arr = JSONArray()
        for (p in profiles) arr.put(p.toJson())
        MainActivityRuntime.prefs.edit {
            putString(KEY_PROFILES, arr.toString())
                .putString(KEY_ACTIVE, activeProfileName.value)
                .putFloat(KEY_OPACITY, opacity.floatValue)
                .putBoolean(KEY_FACE_MULTI, faceMultiTouch.value)
                .putBoolean(KEY_GESTURE_ON, gestureEnabled.value)
                .putInt(KEY_GESTURE_UP, gestureSwipeUp.intValue)
                .putInt(KEY_GESTURE_DOWN, gestureSwipeDown.intValue)
                .putInt(KEY_GESTURE_LEFT, gestureSwipeLeft.intValue)
                .putInt(KEY_GESTURE_RIGHT, gestureSwipeRight.intValue)
                .putFloat(KEY_GESTURE_SENS, gestureSwipeSensitivity.floatValue)
                .putInt(KEY_GESTURE_DTAP, gestureDoubleTap.intValue)
                .putBoolean(KEY_GESTURE_DTAP_HOLD, gestureDoubleTapHold.value)
                .putString(KEY_GLIDE_MODE, glideMode.value.name)
                .putBoolean(KEY_TOUCH_GLIDING, glideMode.value == GlideMode.HOLD_ALL)
                .putBoolean(KEY_TOUCH_HAPTICS, touchHaptics.value)
                .putFloat(KEY_MULTI_RADIUS, multiTouchRadius.floatValue)
                .putBoolean(KEY_TIGHT_SHOULDERS, tightShoulders.value)
                .putFloat(KEY_DPAD_SPACING, dpadSpacing.floatValue)
                .putBoolean(KEY_FLOATING_STICK, floatingStick.value)
                .putBoolean(KEY_STICK_TAP_CLICK, stickTapClick.value)
                .putBoolean(KEY_FULL_HALF_STICKS, fullHalfSticks.value)
                .putBoolean(KEY_FULL_HALF_KEEP_LEFT, fullHalfKeepLeftStick.value)
                .putBoolean(KEY_GRID_SNAP, gridSnap.value)
                .putInt(KEY_VIS_MODE, visibilityMode.intValue)
                .putInt(KEY_TOUCH_PLAYER, touchPlayer.intValue)
                .putBoolean(KEY_PAUSE_TAP_REVEAL, pauseTapToReveal.value)
        }
        profilesByName()
    }

    /** Which direction controls the running game shows: [DIRECTIONS_LAYOUT], as the layout has them, or the D-pad or the
     *  left stick alone, whatever the layout says of the two. A game follows the choice for all games until it has one of
     *  its own (#1232). */
    val directions = mutableIntStateOf(DIRECTIONS_LAYOUT)
    const val DIRECTIONS_LAYOUT = 0
    const val DIRECTIONS_DPAD = 1
    const val DIRECTIONS_STICK = 2

    private fun directionsKey(game: String?) = if (game == null) KEY_DIRECTIONS else "$KEY_DIRECTIONS.game.$game"

    /** What a game's own choice is stored by: its serial, or the CRC of a disc without one, as its layouts are. */
    private fun directionsGame(serial: String?): String? = gameLayoutKey(serial)?.removePrefix(KEY_LAYOUT_GAME_PREFIX)

    /** The choice that counts for [game], or the one for all games when null. */
    fun directionsFor(game: String?): Int {
        val prefs = MainActivityRuntime.prefs
        val all = prefs.getInt(KEY_DIRECTIONS, DIRECTIONS_LAYOUT)
        return (if (game == null) all else prefs.getInt(directionsKey(game), all)).coerceIn(DIRECTIONS_LAYOUT, DIRECTIONS_STICK)
    }

    /** Store the choice for [game], or for all games when null, and show what now counts for the running one. */
    fun setDirectionsFor(game: String?, value: Int) {
        MainActivityRuntime.prefs.edit { putInt(directionsKey(game), value) }
        loadDirections()
        interactionTick.intValue++
    }

    /** [setDirectionsFor] the running game. One that cannot be told from others keeps [value] until it ends. */
    fun setDirections(value: Int) {
        val game = directionsGame(runningSerial())
        if (game != null) setDirectionsFor(game, value) else directions.intValue = value
    }

    /** Read [directions] again for the running game, or with none for all games. */
    fun loadDirections() = loadDirections(if (gameIsRunning()) directionsGame(runningSerial()) else null)

    private fun loadDirections(game: String?) { directions.intValue = directionsFor(game) }

    /** [layout] as it plays, with [directions] taken into account. */
    fun withDirections(layout: TouchLayout, directions: Int): TouchLayout =
        if (directions == DIRECTIONS_LAYOUT) layout
        else TouchLayout(layout.buttons.map {
            when (it.id) {
                TouchButtonId.DPAD -> it.copy(enabled = directions == DIRECTIONS_DPAD)
                TouchButtonId.L_STICK -> it.copy(enabled = directions == DIRECTIONS_STICK)
                else -> it
            }
        })

    /** Set the on-screen controls visibility mode (see [visibilityMode]). */
    fun setVisibilityMode(mode: Int) {
        val previous = visibilityMode.intValue
        visibilityMode.intValue = mode.coerceIn(0, VISIBILITY_ALWAYS)
        val seconds = if (mode in 1..10) mode else previous
        if (seconds in 1..10) MainActivityRuntime.prefs.edit { putInt(KEY_AUTO_HIDE_SECONDS, seconds) }
        // Reflect immediately: Never hides; any other mode shows.
        visible.value = visibilityMode.intValue != 0
        interactionTick.intValue++
        persist()
    }

    /** Note a touch interaction (screen tap or on-screen button press): show
     *  the controls (unless disabled) and restart the auto-hide timer. */
    fun noteTouchInteraction() {
        if (visibilityMode.intValue == 0) return
        if (!visible.value) visible.value = true
        interactionTick.intValue++
    }

    /**
     * How many on-screen controls are held right now. The auto-hide timer must not fire while
     * this is non-zero.
     *
     * Every handler bumped [interactionTick] on press-DOWN and then sat in a hold loop that never
     * ticked again, so holding a button for longer than the timeout hid the controls with the
     * user's finger still on them — mid-fight, mid-corner. "Auto-hide after N seconds" is
     * supposed to mean N seconds without a touch, and a held button IS a touch.
     *
     * Balanced with try/finally at every call site so a cancelled gesture cannot strand a count
     * and pin the controls on for the rest of the session.
     */
    val activeHolds = mutableIntStateOf(0)

    fun beginTouchHold() {
        if (visibilityMode.intValue == 0) return
        activeHolds.intValue++
        noteTouchInteraction()
    }

    fun endTouchHold() {
        if (activeHolds.intValue > 0) activeHolds.intValue--
        // Restart the countdown from the moment of RELEASE, not from the press: the user was
        // still using the pad for the whole hold.
        noteTouchInteraction()
    }

    /** Re-read the active PROFILE, or what a [reset] makes of it, for the current orientation.
     *
     *  The in-game path re-applies on rotate via applyForSerial, but that only runs while a VM is
     *  up — so a global-scope edit kept whichever orientation's layout happened to be loaded when
     *  the screen opened, and rotating showed the wrong one. */
    fun applyActiveProfileForOrientation() {
        val layout = currentReset()?.layoutFor(portrait.value)
            ?: profiles.firstOrNull { it.name == activeProfileName.value }?.layoutFor(portrait.value) ?: return
        show(layout.copy())
        selectedButton.value = null
    }

    /** [profile] with the live layout as its layout for the orientation on screen, and [other], unless null, as
     *  the one for the other orientation. */
    private fun withLiveLayout(profile: TouchProfile, other: TouchLayout?): TouchProfile {
        val edited = profile.withLayoutFor(portrait.value, activeLayout.value.copy())
        return if (other != null) edited.withLayoutFor(!portrait.value, other) else edited
    }

    /** What an edit now is saved to: the key of the running game's own layouts (see [gameLayoutKey]), null for a game
     *  that has none, and [KEY_PROFILES], for the profile in use, when no game runs. Whether one runs is asked first:
     *  after Close Game, [runningSerial] can still name the last one. */
    private fun editTarget(): String? = if (gameIsRunning()) gameLayoutKey(runningSerial()) else KEY_PROFILES

    /** Commit the live edit. When a game is running, store the edited layout as
     *  that game's OWN per-serial layout (touch.layout.game.<serial>) so it is
     *  isolated from every other game and from the shared profiles — this is what
     *  stops one game's edit from bleeding into the next. When no game is running
     *  (library/global edit), fall back to overwriting the active profile so the
     *  global Default still reflects the edit. After a [reset] the layout for the
     *  other orientation is stored with it. */
    fun saveLiveLayoutToActive() {
        val target = editTarget()
        val other = !portrait.value
        val otherAfterReset = currentReset()?.layoutFor(other)
        when (target) {
            KEY_PROFILES -> {
                val idx = profiles.indexOfFirst { it.name == activeProfileName.value }
                if (idx >= 0) persist { profiles[idx] = withLiveLayout(profiles[idx], otherAfterReset) }
            }
            // No-op with a warning rather than corrupting Default.
            null -> println(
                "@@ARMSX2_TOUCH@@ refusing to save in-game layout to global " +
                    "Default: no serial/CRC resolved for running game"
            )
            // Isolated per-game layout. Never touches any shared profile.
            else -> MainActivityRuntime.prefs.edit {
                if (otherAfterReset != null) putString(orient(target, other), otherAfterReset.toJson().toString())
                putString(orient(target), activeLayout.value.toJson().toString())
            }
        }
        reset = null
        selectedButton.value = null
    }

    /** What the player has now as a profile called [name]: the one in use, with the running game's own layout
     *  for the orientation not on screen when it has one. */
    private fun layoutsInUse(name: String): TouchProfile {
        val profile = profiles.firstOrNull { it.name == activeProfileName.value }?.copy(name = name)
            ?: TouchProfile(name, TouchLayout.default())
        val other = !portrait.value
        val own = ownLayoutsKey?.takeIf { gameIsRunning() }
            ?.let { MainActivityRuntime.prefs.getString(orient(it, other), null) }
            ?.let { runCatching { TouchLayout.fromJson(JSONObject(it)) }.getOrNull() }
        return if (own != null) profile.withLayoutFor(other, own) else profile
    }

    /** Whether [saveAsNewProfile] under [name] would replace a profile saved before. */
    fun isProfileNameTaken(name: String): Boolean {
        takeInFolder()
        return profiles.any { it.name == name.trim() }
    }

    /** Persist the live edit state under a new profile name. If the name
     *  collides, the existing profile's layout for the orientation on screen is
     *  overwritten: ask first when [isProfileNameTaken]. A new profile takes the
     *  other orientation's from [layoutsInUse], or from the profile a reset in
     *  this game is saved as already. Switches to the new profile. */
    fun saveAsNewProfile(name: String) {
        val trimmed = name.trim().ifEmpty { return }
        takeInFolder()
        val existing = profiles.indexOfFirst { it.name == trimmed }
        val pending = currentReset()
        val base = profiles.getOrNull(existing) ?: pending?.savedAs?.copy(name = trimmed) ?: layoutsInUse(trimmed)
        val newProf = withLiveLayout(base, pending?.takeIf { it.savedAs == null }?.layoutFor(!portrait.value))
        useProfile(newProf)
        // The game's own layouts are still the old ones, and come before a profile.
        if (pending != null && gameIsRunning()) reset = Reset(pending.target, newProf)
        // Bind the new profile to the game currently running so it only applies
        // to THAT game (otherwise it becomes the globally-active profile and
        // bleeds into every other game's boot). No game running -> global only.
        // Gate on gameIsRunning() so a stale MainActivityRuntime.currentGame (after Close Game)
        // can't bind this profile to the last-played game from the library.
        val serial = if (gameIsRunning()) runningSerial() else null
        if (serial != null)
            MainActivityRuntime.prefs.edit { putString(KEY_ACTIVE_GAME_PREFIX + serial, trimmed) }
        persist { if (existing >= 0) profiles[existing] = newProf else profiles.add(newProf) }
    }

    fun switchProfile(name: String) {
        useProfile(profiles.firstOrNull { it.name == name } ?: return)
        // When a game is running, remember this profile FOR that game so it
        // auto-applies on the next boot (per-game tier). With no game (library),
        // it's just the global default, persisted via KEY_ACTIVE in persist().
        // Gate on gameIsRunning() so a stale MainActivityRuntime.currentGame (after Close Game)
        // can't bind this from the library to the last-played game.
        val serial = if (gameIsRunning()) runningSerial() else null
        if (serial != null)
            MainActivityRuntime.prefs.edit { putString(KEY_ACTIVE_GAME_PREFIX + serial, name) }
        persist()
    }

    fun deleteProfile(name: String) {
        if (profiles.size <= 1) return  // never delete the last profile
        val idx = profiles.indexOfFirst { it.name == name }
        if (idx < 0) return
        // Drop any per-game overrides that pointed at the deleted profile.
        clearGameOverridesFor(name)
        persist {
            profiles.removeAt(idx)
            if (activeProfileName.value == name) useProfile(profiles.first())
        }
    }

    fun resetActiveToDefault() {
        reset = Reset(editTarget())
        // Per-orientation: resetting in portrait must not hand back the landscape arrangement,
        // whose fractions put the sticks and face buttons over the picture.
        show(TouchLayout.defaultFor(portrait.value))
    }

    /** True when a VM is up (RUNNING or PAUSED) — i.e. an in-game edit, where we
     *  must NEVER fall back to overwriting the shared Default profile. */
    private fun gameIsRunning(): Boolean =
        MainActivityRuntime.eState.value == EmuState.RUNNING || MainActivityRuntime.eState.value == EmuState.PAUSED

    /** Authoritative serial of the booted disc straight from the core. Returns a
     *  clean "AAAA-NNNNN" with no CRC/paren formatting, regardless of how the
     *  game was launched (library card, raw path, file picker, external). Empty
     *  string from native = no disc loaded. */
    private fun coreSerial(): String? =
        runCatching { NativeApp.getGameSerial() }.getOrNull()?.takeIf { it.isNotEmpty() }

    /** Serial of the game currently running. Source order:
     *   1. launch-time GameInfo.serial (set before the VM starts) — lets per-game
     *      binding work from the first edit;
     *   2. the AUTHORITATIVE core disc serial (VMManager::GetDiscSerial via JNI),
     *      which knows the serial even when the filename had no serial token and
     *      the overlay never populated InGameOverlay.currentSerial;
     *   3. InGameOverlay.currentSerial as a last resort (may be a formatted
     *      "SERIAL (CRC)" string — only use if the cleaner sources are empty). */
    private fun runningSerial(): String? =
        MainActivityRuntime.currentGame.value?.serial?.takeIf { it.isNotEmpty() }
            ?: coreSerial()
            ?: InGameOverlay.currentSerial.value?.takeIf { it.isNotEmpty() }

    /** The preferences key of a game's own layouts: by its [serial], or by the CRC of a disc that has none. The core
     *  gives the BIOS its build date for a serial, so the BIOS has layouts of its own too. Null when neither is known. */
    private fun gameLayoutKey(serial: String?): String? {
        if (serial != null) return KEY_LAYOUT_GAME_PREFIX + serial
        val crc = runCatching { NativeApp.getGameCRC() }.getOrNull()
            ?.trim()?.uppercase()?.takeIf { it.isNotEmpty() && it != "00000000" }
        return crc?.let { KEY_LAYOUT_GAME_PREFIX + "crc." + it }
    }

    // ---- Per-game tier + portable inputprofiles/ folder ----

    /** Apply this game's touch layout on boot, and when the screen turns. A [reset] of it that is not saved yet
     *  comes first. Precedence of the rest:
     *   1. A CUSTOM layout saved by the drag-and-Save editor (see [gameLayoutKey]) —
     *      fully isolated per game.
     *   2. A legacy per-game profile-NAME binding (touch.active.game.<serial>),
     *      written by the Profiles dialog — load that profile's layout.
     *   3. No binding at all -> reset to the "Default" profile so an un-customized
     *      game shows the default layout, NOT whatever named profile is globally
     *      active (otherwise a "GT4" profile bleeds into every other game).
     *  A disc without a serial and without a layout under its CRC keeps the profile in use.
     *  Does NOT persist (auto-apply must not overwrite the global selection). */
    fun applyForSerial(serial: String?) {
        // Fall back to the authoritative core serial when the caller's serial is
        // null/empty (filename had no serial token) so a per-serial layout still
        // re-applies regardless of launch path.
        val effSerial = serial?.takeIf { it.isNotEmpty() } ?: coreSerial()
        ownLayoutsKey = gameLayoutKey(effSerial)
        loadDirections(directionsGame(effSerial))
        currentReset()?.let {
            show(it.layoutFor(portrait.value).copy())
            return
        }
        // (1) The game's custom layout.
        val rawLayout = ownLayoutsKey?.let(::readGameLayoutJson)
        if (rawLayout != null) {
            runCatching { TouchLayout.fromJson(JSONObject(rawLayout)) }.getOrNull()?.let {
                activeProfileName.value = "Default"
                show(it)
                return
            }
        }
        if (effSerial == null) {
            // No layout of its own and no serial to look for a profile by. What is on screen stays: an edit
            // that has no CRC to be saved under lasts that long. Only when the screen has turned is the
            // profile in use read again, for its layout that way round.
            if (shownPortrait != portrait.value) applyActiveProfileForOrientation()
            return
        }
        // (2) Legacy per-game profile-name binding (Profiles dialog).
        val name = MainActivityRuntime.prefs.getString(KEY_ACTIVE_GAME_PREFIX + effSerial, null)
        if (name != null) {
            val match = profiles.firstOrNull { it.name == name }
            if (match != null) {
                activeProfileName.value = name
                showLayoutOf(match)
                return
            }
        }
        // (3) No per-game record: reset to the "Default" profile (NOT the globally
        //     active profile) so an un-customized game never inherits another
        //     game's named layout.
        val def = profiles.firstOrNull { it.name == "Default" } ?: profiles.firstOrNull()
        if (def != null) {
            activeProfileName.value = def.name
            showLayoutOf(def)
        } else {
            activeProfileName.value = "Default"
            show(TouchLayout.defaultFor(portrait.value))
        }
    }

    private fun clearGameOverridesFor(profileName: String) {
        MainActivityRuntime.prefs.edit {
            for ((k, v) in MainActivityRuntime.prefs.all) {
                if (k.startsWith(KEY_ACTIVE_GAME_PREFIX) && v == profileName) remove(k)
            }
        }
    }

    /** `<DataRoot>/inputprofiles/` (native creates it on init). Null when no
     *  system dir is configured yet. Shared with the controller-mapping profiles,
     *  which mirror into the same folder under a different suffix. */
    private fun profilesDir(): File? = MainActivityRuntime.inputProfilesDir()

    /** The profile in the text of a copy with its name, or null when it holds none. */
    private fun readCopy(text: String): Pair<String, TouchProfile>? {
        val o = JSONObject(text)
        if (o.optString("name").isEmpty() || o.optJSONObject("layout")?.optJSONArray("buttons") == null) return null
        return TouchProfile.fromJson(o).let { it.name to it }
    }

    private fun profilesByName(): Map<String, TouchProfile> = profiles.associateBy { it.name }

    private fun addProfiles(byName: Map<String, TouchProfile>) {
        byName.forEach { (name, profile) -> profiles.add(profile.copy(name = name)) }
    }

    /** Add the profiles only the portable folder has: from a data folder that was moved, or a file the player put there. */
    fun takeInFolder() {
        profilesDir()?.let { addProfiles(copies.others(it, profilesByName())) }
    }

    /** Reload the live layout from the saved active profile, discarding
     *  any unsaved edits. */
    fun discardEdits() {
        reset = null
        if (gameIsRunning()) applyForSerial(runningSerial())
        else applyActiveProfileForOrientation()
        selectedButton.value = null
    }

    fun setOpacity(o: Float) {
        opacity.floatValue = o.coerceIn(0.0f, 1.0f)
        persist()
    }

    fun setPauseTapToReveal(reveal: Boolean) {
        pauseTapToReveal.value = reveal
        persist()
    }

    fun setFaceMultiTouch(enabled: Boolean) {
        faceMultiTouch.value = enabled
        persist()
    }

    // ---- Gesture control setters ---------------------------------------------
    fun setGestureEnabled(enabled: Boolean) {
        gestureEnabled.value = enabled
        persist()
    }

    /** dir: 0=up 1=down 2=left 3=right. code 0 clears the assignment. */
    fun setGestureSwipe(dir: Int, code: Int) {
        when (dir) {
            0 -> gestureSwipeUp.intValue = code
            1 -> gestureSwipeDown.intValue = code
            2 -> gestureSwipeLeft.intValue = code
            3 -> gestureSwipeRight.intValue = code
        }
        persist()
    }

    fun setGestureSensitivity(v: Float) {
        gestureSwipeSensitivity.floatValue = v.coerceIn(0.05f, 0.60f)
        persist()
    }

    fun setGestureDoubleTap(code: Int) {
        gestureDoubleTap.intValue = code
        persist()
    }

    fun setGestureDoubleTapHold(hold: Boolean) {
        gestureDoubleTapHold.value = hold
        persist()
    }

    /**
     * Buttons a gesture may fire, as (keycode, label).
     *
     * Digital only — FACE, SHOULDER and START/SELECT. A swipe cannot meaningfully drive a stick or
     * a d-pad direction (those want a held magnitude, not a pulse), and the menu/state widgets are
     * app actions rather than PS2 buttons.
     */
    fun gestureAssignableButtons(): List<Pair<Int, String>> =
        TouchButtonId.values()
            .filter { it.kind == TouchButtonId.Kind.FACE || it.kind == TouchButtonId.Kind.SHOULDER }
            .map { it.keycode to it.label }

    fun setGlideMode(mode: GlideMode) {
        glideMode.value = mode
        persist()
    }

    fun setTouchHaptics(enabled: Boolean) {
        touchHaptics.value = enabled
        persist()
    }

    fun setMultiTouchRadius(v: Float) {
        multiTouchRadius.floatValue = v.coerceIn(0.50f, 0.95f)
        persist()
    }

    fun setTightShoulders(enabled: Boolean) {
        tightShoulders.value = enabled
        persist()
    }

    fun setDpadSpacing(v: Float) {
        dpadSpacing.floatValue = v.coerceIn(0.0f, 0.35f)
        persist()
    }

    fun setFloatingStick(enabled: Boolean) {
        floatingStick.value = enabled
        persist()
    }

    fun setStickTapClick(enabled: Boolean) {
        stickTapClick.value = enabled
        persist()
    }

    fun setFullHalfSticks(enabled: Boolean) {
        fullHalfSticks.value = enabled
        persist()
    }

    fun setFullHalfKeepLeftStick(enabled: Boolean) {
        fullHalfKeepLeftStick.value = enabled
        persist()
    }

    fun setGridSnap(enabled: Boolean) {
        gridSnap.value = enabled
        persist()
    }

    /** Update a single button in the live layout. */
    fun updateButton(id: TouchButtonId, transform: (TouchButtonCfg) -> TouchButtonCfg) {
        val current = activeLayout.value
        val newButtons = current.buttons.map { if (it.id == id) transform(it) else it }
        activeLayout.value = current.copy(buttons = newButtons)
    }

    /** Latched off the touch controls when a controller key/axis fires.
     *  Only in "Auto" mode (11) — when an auto-hide timeout is set (1..10) the
     *  timer owns hiding, and "Never" (0) is already hidden. Idempotent. Off a handheld this is the
     *  whole rule for a pad; on one it is the fallback for a pad [gamepadConnected] could not see,
     *  since a pad it does see already keeps Auto hidden.
     *
     *  Only for a controller playing the SAME player as the touch controls ([port]): with the
     *  touch controls on Player 2, Player 1's controller is somebody else, and hiding the touch
     *  buttons on every press of theirs would leave Player 2 with nothing to play with. */
    fun onControllerInputDetected(port: Int = 0) {
        if (port != playerPort) return
        if (visibilityMode.intValue == 11 && visible.value) visible.value = false
    }

    /** Latched on by any pointer-down on the surface so a controller user
     *  who touches the screen sees the controls again (and restarts the
     *  auto-hide timer). No-op when controls are disabled. */
    fun onSurfaceTouched() {
        noteTouchInteraction()
    }
}

/** Stable id for a touch widget. The keycode is the canonical primary
 *  keycode the widget emits (digital buttons emit one code; the DPad +
 *  sticks emit four codes derived from the four cardinal directions —
 *  the keycode here is the "up" / first code for serialization id
 *  purposes only, the rendering layer maps internally). */
enum class TouchButtonId(val label: String, val keycode: Int, val kind: Kind) {
    CROSS("✕", KeyEvent.KEYCODE_BUTTON_A, Kind.FACE),
    CIRCLE("○", KeyEvent.KEYCODE_BUTTON_B, Kind.FACE),
    SQUARE("□", KeyEvent.KEYCODE_BUTTON_X, Kind.FACE),
    TRIANGLE("△", KeyEvent.KEYCODE_BUTTON_Y, Kind.FACE),
    L1("L1", KeyEvent.KEYCODE_BUTTON_L1, Kind.SHOULDER),
    R1("R1", KeyEvent.KEYCODE_BUTTON_R1, Kind.SHOULDER),
    L2("L2", KeyEvent.KEYCODE_BUTTON_L2, Kind.SHOULDER),
    R2("R2", KeyEvent.KEYCODE_BUTTON_R2, Kind.SHOULDER),
    START("Start", KeyEvent.KEYCODE_BUTTON_START, Kind.MENU),
    SELECT("Select", KeyEvent.KEYCODE_BUTTON_SELECT, Kind.MENU),
    // L3 / R3 — separate stick-CLICK buttons (the press-the-thumbstick
    // action). The L_STICK / R_STICK widgets only emit axis movement;
    // these emit the THUMBL / THUMBR keycodes.
    L3("L3", KeyEvent.KEYCODE_BUTTON_THUMBL, Kind.MENU),
    R3("R3", KeyEvent.KEYCODE_BUTTON_THUMBR, Kind.MENU),
    DPAD("D-Pad", KeyEvent.KEYCODE_DPAD_UP, Kind.DPAD),
    L_STICK("L-Stick", 110, Kind.STICK),
    R_STICK("R-Stick", 120, Kind.STICK),
    // Invisible long-press hotspot that opens the in-game pause overlay.
    // Replaced the old long-press-anywhere-on-the-surface gesture, which
    // fired on accidental presses in empty space mid-game. Emits no pad
    // keycode (0 = unused); renders nothing in play mode, shows an
    // outlined "PAUSE" box in edit mode so it can be moved/resized.
    PAUSE("Pause", 0, Kind.PAUSE),

    // On-screen fast-forward (Turbo) toggle. Emits no PS2 keycode; tapping it
    // toggles locked fast-forward via MainActivityRuntime.toggleFastForward() — the same action
    // as the FAST_FORWARD_TOGGLE hotkey. Opt-in: disabled in the default layout.
    // Rendered by FastForwardWidget.
    FAST_FORWARD("▶▶", 0, Kind.FASTFORWARD),

    // On-screen quick save-state / load-state buttons (to the active slot). Emit no
    // PS2 keycode; tapping calls MainActivityRuntime.saveState() / MainActivityRuntime.loadState() — the same actions
    // as the SAVE_STATE/LOAD_STATE hotkeys. Opt-in (disabled in the default layout).
    SAVE_STATE("SAVE", 0, Kind.STATEACTION),
    LOAD_STATE("LOAD", 0, Kind.STATEACTION),
    // Screenshot, same shape as the save/load buttons. Lives here rather than in the pause menu:
    // the core writes the PNG and confirms on the OSD, which is hidden while the menu is up, so a
    // menu entry left you staring at nothing until you backed out and wondered if it had worked.
    // On the overlay the confirmation appears immediately, where you are already looking.
    SCREENSHOT("SHOT", 0, Kind.STATEACTION),

    // Macro / combo buttons: each fires a user-chosen SET of pad buttons at once
    // (e.g. R1+R2+R3). Emits no keycode of its own; the set is configured per macro
    // (TouchControls.macroButtons) and dispatched by MacroWidget. Opt-in (disabled in
    // the default layout).
    MACRO1("M1", 0, Kind.MACRO),
    MACRO2("M2", 0, Kind.MACRO),
    MACRO3("M3", 0, Kind.MACRO),
    MACRO4("M4", 0, Kind.MACRO),

    // Pressure-sensitivity modifier. Emits no PS2 keycode; while held it sets
    // TouchControls.pressureModifierHeld so pressure-capable buttons report a
    // soft (~50%) press. Rendered by PressureButtonWidget.
    PRESSURE("P½", 0, Kind.PRESSURE),

    // Extra button that rides with the left analog stick (sprint / jump / glide).
    // It is a FULL layout widget — dragged and resized in the touch editor like any
    // other control — rather than a satellite positioned by angle/distance sliders,
    // which is what it used to be and which nobody could find or adjust. The stick
    // additionally hit-tests this widget's own circle so a thumb that glides up off
    // the stick latches it without lifting; see StickWidget. Its keycode is chosen in
    // Pad settings (analogExtraKeycode), so the enum entry carries none.
    ANALOG_EXTRA("Extra", 0, Kind.ANALOGEXTRA),

    // The GunCon 2's own buttons, while a gun is attached to a USB port (Pad settings, USB
    // devices). Full layout widgets, so they can be moved, resized and hidden like any other
    // control; they used to be a fixed column down the right edge, on top of the face buttons. The
    // trigger is the touch itself, so it has none. The label is the editor's name for the widget;
    // the button shows it without the "Gun " prefix.
    GUN_A("Gun A", 0, Kind.GUN),
    GUN_B("Gun B", 0, Kind.GUN),
    GUN_C("Gun C", 0, Kind.GUN),
    GUN_START("Gun Start", 0, Kind.GUN),
    GUN_SELECT("Gun Sel", 0, Kind.GUN),
    GUN_CAL("Gun Cal", 0, Kind.GUN);

    enum class Kind { FACE, SHOULDER, MENU, DPAD, STICK, PAUSE, PRESSURE, FASTFORWARD, MACRO, STATEACTION, ANALOGEXTRA, GUN }
}

/** Position + size for a single widget. xFrac / yFrac are anchor-point
 *  fractions of screen width/height (0..1, 0,0 = top-left). sizeDp is
 *  the widget's outer diameter / largest side. */
data class TouchButtonCfg(
    val id: TouchButtonId,
    val xFrac: Float,
    val yFrac: Float,
    val sizeDp: Float,
    val enabled: Boolean = true,
    /** Tap-to-hold / latch: a tap toggles the button held (stays pressed until
     *  tapped again) instead of momentary press. Per-button, opt-in. */
    val tapToHold: Boolean = false,
    /** Rapid-fire while held (#619), in frames between toggles; 0 = off, which stays the
     *  default. Same unit and machinery as a macro's Frequency, because it is the same idea
     *  applied to one button: physical buttons already had turbo and the on-screen ones did
     *  not, which is exactly the asymmetry the request was about. Composes with [tapToHold] —
     *  set both and a tap starts the autofire and the next tap stops it. */
    val turbo: Int = 0,
) {
    fun toJson(): JSONObject = JSONObject().apply {
        put("id", id.name)
        put("x", xFrac.toDouble())
        put("y", yFrac.toDouble())
        put("size", sizeDp.toDouble())
        put("on", enabled)
        put("hold", tapToHold)
        put("turbo", turbo)
    }

    companion object {
        fun fromJson(json: JSONObject): TouchButtonCfg? {
            val idName = json.optString("id", "") ?: ""
            val id = runCatching { TouchButtonId.valueOf(idName) }.getOrNull() ?: return null
            return TouchButtonCfg(
                id = id,
                xFrac = json.optDouble("x", 0.5).toFloat().coerceIn(0f, 1f),
                yFrac = json.optDouble("y", 0.5).toFloat().coerceIn(0f, 1f),
                sizeDp = json.optDouble("size", 64.0).toFloat().coerceIn(28f, 220f),
                enabled = json.optBoolean("on", true),
                tapToHold = json.optBoolean("hold", false),
                turbo = json.optInt("turbo", 0).coerceIn(0, TouchControls.MACRO_FREQ_MAX),
            )
        }
    }
}

data class TouchLayout(val buttons: List<TouchButtonCfg>) {
    fun toJson(): JSONObject = JSONObject().apply {
        val arr = JSONArray()
        for (b in buttons) arr.put(b.toJson())
        put("buttons", arr)
    }

    companion object {
        fun fromJson(json: JSONObject): TouchLayout {
            val arr = json.optJSONArray("buttons") ?: return default()
            val list = mutableListOf<TouchButtonCfg>()
            for (i in 0 until arr.length()) {
                val obj = arr.optJSONObject(i) ?: continue
                TouchButtonCfg.fromJson(obj)?.let { list.add(it) }
            }
            // If the persisted layout is missing any new buttons added
            // since it was saved, splice in their defaults so the user
            // gets the new widget without having to reset. Matches
            // Settings.kt's optKey + fallback pattern.
            val have = list.map { it.id }.toSet()
            val merged = list + default().buttons.filter { it.id !in have }
            return TouchLayout(merged)
        }

        /** The default for [portrait], or the landscape one otherwise. Positions are screen
         *  fractions, so the landscape layout does not merely look cramped in portrait — it lands
         *  in the wrong half of a much taller window, on top of the game. */
        fun defaultFor(portrait: Boolean): TouchLayout =
            if (portrait) defaultPortrait() else default()

        /**
         * Portrait default: controls in the lower ~60% with the game above them.
         *
         * Laid out to a proposal from Isshin — shoulders paired at the top of the control area,
         * left stick and the face diamond in the middle band, D-pad and right stick along the
         * bottom, Select/Start centred between them and L3/R3 in the outer corners. Reproducing a
         * real pad's geography rather than compressing the landscape arrangement, which put the
         * sticks and face buttons over the picture.
         *
         * Everything sits at y >= 0.35 so nothing overlaps a top-aligned portrait render, and
         * nothing goes past y 0.95, which is where the system gesture bar lives.
         */
        fun defaultPortrait(): TouchLayout = TouchLayout(
            buttons = listOf(
                // Shoulders: paired top-left and top-right of the control area, L2/R2 above L1/R1.
                TouchButtonCfg(TouchButtonId.L2,       0.13f, 0.37f, 56f),
                TouchButtonCfg(TouchButtonId.L1,       0.13f, 0.46f, 56f),
                TouchButtonCfg(TouchButtonId.R2,       0.87f, 0.37f, 56f),
                TouchButtonCfg(TouchButtonId.R1,       0.87f, 0.46f, 56f),
                // Left stick mid-left; face diamond mid-right.
                TouchButtonCfg(TouchButtonId.L_STICK,  0.19f, 0.62f, 150f),
                TouchButtonCfg(TouchButtonId.TRIANGLE, 0.75f, 0.55f, 58f),
                TouchButtonCfg(TouchButtonId.SQUARE,   0.61f, 0.62f, 58f),
                TouchButtonCfg(TouchButtonId.CIRCLE,   0.89f, 0.62f, 58f),
                TouchButtonCfg(TouchButtonId.CROSS,    0.75f, 0.69f, 58f),
                // D-pad bottom-left, right stick bottom-right — the reverse of the band above, so
                // neither thumb has to cross the other.
                TouchButtonCfg(TouchButtonId.DPAD,     0.21f, 0.81f, 150f),
                TouchButtonCfg(TouchButtonId.R_STICK,  0.72f, 0.81f, 150f),
                // Select / Start centred at the bottom, L3 / R3 tucked into the outer corners.
                TouchButtonCfg(TouchButtonId.SELECT,   0.41f, 0.94f, 48f),
                TouchButtonCfg(TouchButtonId.START,    0.57f, 0.94f, 48f),
                TouchButtonCfg(TouchButtonId.L3,       0.10f, 0.94f, 44f),
                TouchButtonCfg(TouchButtonId.R3,       0.90f, 0.94f, 44f),
                // Opt-in extras keep the landscape default's disabled state and park in the gap
                // between the render and the shoulders, where they are grabbable in the editor.
                TouchButtonCfg(TouchButtonId.FAST_FORWARD, 0.30f, 0.36f, 44f, enabled = false),
                TouchButtonCfg(TouchButtonId.MACRO1, 0.40f, 0.36f, 42f, enabled = false),
                TouchButtonCfg(TouchButtonId.MACRO2, 0.48f, 0.36f, 42f, enabled = false),
                TouchButtonCfg(TouchButtonId.MACRO3, 0.56f, 0.36f, 42f, enabled = false),
                TouchButtonCfg(TouchButtonId.MACRO4, 0.64f, 0.36f, 42f, enabled = false),
                // Extra analog button. Portrait cannot copy the landscape placement: here the stick
                // sits directly ABOVE the D-pad and the shoulders above that, so the whole left
                // column is taken and "above the D-pad" would land inside the stick. Park it just
                // clear of the D-pad's right edge (which reaches x 0.40) instead, still an easy left
                // thumb reach and in open space. Drag it wherever you like — it is a normal widget.
                TouchButtonCfg(TouchButtonId.ANALOG_EXTRA, 0.44f, 0.72f, 48f),
                // GunCon 2 buttons: two rows of three between the shoulder pairs, above the face
                // diamond and the left stick. Only on screen while a gun is attached.
                TouchButtonCfg(TouchButtonId.GUN_A,      0.36f, 0.415f, 46f),
                TouchButtonCfg(TouchButtonId.GUN_B,      0.50f, 0.415f, 46f),
                TouchButtonCfg(TouchButtonId.GUN_C,      0.64f, 0.415f, 46f),
                TouchButtonCfg(TouchButtonId.GUN_START,  0.36f, 0.485f, 46f),
                TouchButtonCfg(TouchButtonId.GUN_SELECT, 0.50f, 0.485f, 46f),
                TouchButtonCfg(TouchButtonId.GUN_CAL,    0.64f, 0.485f, 46f),
            ).let { placed ->
                // Splice in anything the landscape default has that this list does not (pause,
                // pressure, save/load-state buttons...) so a new widget never goes missing in
                // portrait just because this table was written before it existed.
                val have = placed.map { it.id }.toSet()
                placed + default().buttons.filter { it.id !in have }
            },
        )

        /** Landscape-tuned default. Coordinates assume a 16:9-ish layout
         *  and are clamped to safe areas on edges. The user can drag in
         *  edit mode to fit their device — this is just the starting
         *  point. */
        fun default(): TouchLayout = TouchLayout(
            buttons = listOf(
                // DPad cluster — lower left of screen, above L-stick room
                TouchButtonCfg(TouchButtonId.DPAD,     0.10f, 0.55f, 150f),
                // Face button diamond — lower right
                TouchButtonCfg(TouchButtonId.TRIANGLE, 0.86f, 0.45f, 58f),
                TouchButtonCfg(TouchButtonId.SQUARE,   0.80f, 0.55f, 58f),
                TouchButtonCfg(TouchButtonId.CIRCLE,   0.92f, 0.55f, 58f),
                TouchButtonCfg(TouchButtonId.CROSS,    0.86f, 0.65f, 58f),
                // Shoulders stacked vertically on each side: L2 / R2 on
                // top (further trigger), L1 / R1 directly below them.
                // Gap is ~16% of screen height — on a 390dp landscape
                // height that's 62dp center-to-center, ~6dp visible gap
                // between the 56dp buttons. Tight enough to read as a
                // pair without overlapping.
                TouchButtonCfg(TouchButtonId.L2,       0.08f, 0.10f, 56f),
                TouchButtonCfg(TouchButtonId.L1,       0.08f, 0.23f, 56f),
                TouchButtonCfg(TouchButtonId.R2,       0.92f, 0.10f, 56f),
                TouchButtonCfg(TouchButtonId.R1,       0.92f, 0.23f, 56f),
                // Start / Select centered at the bottom
                TouchButtonCfg(TouchButtonId.SELECT,   0.45f, 0.92f, 48f),
                TouchButtonCfg(TouchButtonId.START,    0.55f, 0.92f, 48f),
                // Fast-forward + macro buttons — OPT-IN (disabled by default, so they
                // splice into existing layouts without changing them). Parked in a row
                // across the upper-middle (y 0.40) — clear of the edit-mode toolbar at
                // the top (so they're reachable to grab/enable) and above the main
                // controls. Users enable + reposition them in the editor; configure each
                // macro's button set in Pad settings → Touch Macros.
                TouchButtonCfg(TouchButtonId.FAST_FORWARD, 0.30f, 0.40f, 44f, enabled = false),
                TouchButtonCfg(TouchButtonId.MACRO1, 0.40f, 0.40f, 42f, enabled = false),
                TouchButtonCfg(TouchButtonId.MACRO2, 0.48f, 0.40f, 42f, enabled = false),
                TouchButtonCfg(TouchButtonId.MACRO3, 0.56f, 0.40f, 42f, enabled = false),
                TouchButtonCfg(TouchButtonId.MACRO4, 0.64f, 0.40f, 42f, enabled = false),
                // Quick save/load-state buttons — also OPT-IN (disabled). Second row.
                TouchButtonCfg(TouchButtonId.SAVE_STATE, 0.30f, 0.54f, 44f, enabled = false),
                TouchButtonCfg(TouchButtonId.LOAD_STATE, 0.38f, 0.54f, 44f, enabled = false),
                TouchButtonCfg(TouchButtonId.SCREENSHOT, 0.46f, 0.54f, 44f, enabled = false),
                // Extra analog button, parked directly above the D-PAD (0.10, 0.55) — not above the
                // left stick, which is where it first went. The button is for sprint/jump held while
                // you keep moving, so it belongs above whichever control the thumb is already on,
                // and it sits in the gap between the shoulder column and the D-pad rather than out
                // in the middle of the screen. Visibility is owned by the Pad-settings toggle, not
                // this flag, so it is `enabled` here — see the ANALOG_EXTRA gate in the overlay's
                // widget loop.
                TouchButtonCfg(TouchButtonId.ANALOG_EXTRA, 0.10f, 0.34f, 48f),
                // GunCon 2 buttons: a row across the top, between the shoulders and clear of the
                // pause button, and above the picture on a wide screen, since the picture is what
                // you aim at. Only on screen while a gun is attached (the GUN gate in the overlay's
                // widget loop), so they are `enabled` here like the extra analog button.
                TouchButtonCfg(TouchButtonId.GUN_A,      0.30f, 0.08f, 46f),
                TouchButtonCfg(TouchButtonId.GUN_B,      0.38f, 0.08f, 46f),
                TouchButtonCfg(TouchButtonId.GUN_C,      0.46f, 0.08f, 46f),
                TouchButtonCfg(TouchButtonId.GUN_START,  0.54f, 0.08f, 46f),
                TouchButtonCfg(TouchButtonId.GUN_SELECT, 0.62f, 0.08f, 46f),
                TouchButtonCfg(TouchButtonId.GUN_CAL,    0.70f, 0.08f, 46f),
                // Analog sticks — bottom inside, between DPad/face cluster
                // and the center, so thumb travel is short.
                TouchButtonCfg(TouchButtonId.L_STICK,  0.28f, 0.80f, 130f),
                TouchButtonCfg(TouchButtonId.R_STICK,  0.72f, 0.80f, 130f),
                // L3 / R3 stick-click buttons, anchored at the lower
                // outside corner of each thumbstick (away from the
                // screen center so the user's hand resting on the stick
                // doesn't accidentally press them).
                TouchButtonCfg(TouchButtonId.L3,       0.18f, 0.93f, 42f),
                TouchButtonCfg(TouchButtonId.R3,       0.82f, 0.93f, 42f),
                // Pause button (#357): visible single-tap ⏸ in the TOP-RIGHT corner, Nether-style.
                // Small and cornered (clear of every gameplay control) so a stray tap can't hit it
                // mid-game, and drawn transparent so it rides over the OSD without obscuring it.
                // "Show pause button" can hide the glyph — the tap zone stays live either way.
                TouchButtonCfg(TouchButtonId.PAUSE,    TouchControls.PAUSE_DEFAULT_X, TouchControls.PAUSE_DEFAULT_Y, TouchControls.PAUSE_DEFAULT_DP),
                // Pressure-modifier button — tucked under the D-pad (left side),
                // clear of the action. Hold it, then press a face/shoulder/d-pad
                // button for a ~50% (soft) press. Movable in overlay edit mode.
                TouchButtonCfg(TouchButtonId.PRESSURE, 0.10f, 0.78f, 44f, enabled = false),
            ),
        )
    }
}

/** [layout] is the LANDSCAPE authoring; [portraitLayout] is portrait's own, null until the user
 *  saves one. Per-game layouts got this via the ".portrait" key suffix (see orient()), but global
 *  profiles held a single layout — so editing in one orientation overwrote the other, which is
 *  exactly the "they are connected when they should be independent" report from Piixel and Isshin,
 *  and why it worked per-game and not globally.
 *
 *  Null portraitLayout falls back to landscape when read, matching readGameLayoutJson's seeding: a
 *  profile authored before this still shows something sensible in portrait, and the first portrait
 *  Save splits them for good. Absent from the JSON when null, so old profiles load unchanged. */
data class TouchProfile(
    val name: String,
    val layout: TouchLayout,
    val portraitLayout: TouchLayout? = null,
) {
    /** The authoring for [portrait], falling back to landscape when portrait has none yet. */
    fun layoutFor(portrait: Boolean): TouchLayout =
        if (portrait) (portraitLayout ?: layout) else layout

    /** Replace only the orientation being edited, leaving the other one alone. */
    fun withLayoutFor(portrait: Boolean, updated: TouchLayout): TouchProfile =
        if (portrait) copy(portraitLayout = updated) else copy(layout = updated)

    fun toJson(): JSONObject = JSONObject().apply {
        put("name", name)
        put("layout", layout.toJson())
        portraitLayout?.let { put("portraitLayout", it.toJson()) }
    }

    companion object {
        fun fromJson(json: JSONObject): TouchProfile {
            return TouchProfile(
                name = json.optString("name", "Profile"),
                layout = json.optJSONObject("layout")?.let { TouchLayout.fromJson(it) }
                    ?: TouchLayout.default(),
                portraitLayout = json.optJSONObject("portraitLayout")?.let { TouchLayout.fromJson(it) },
            )
        }
    }
}
