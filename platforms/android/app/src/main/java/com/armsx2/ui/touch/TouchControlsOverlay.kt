package com.armsx2.ui.touch

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.gestures.detectTransformGestures
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.rotate
import androidx.compose.ui.draw.scale
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.BlendMode
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.painter.BitmapPainter
import androidx.compose.ui.graphics.painter.Painter
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.PointerInputChange
import androidx.compose.ui.input.pointer.PointerEvent
import androidx.compose.ui.input.pointer.PointerEventPass
import androidx.compose.ui.input.pointer.PointerId
import androidx.compose.ui.input.pointer.changedToDown
import androidx.compose.ui.input.pointer.changedToDownIgnoreConsumed
import androidx.compose.ui.node.ModifierNodeElement
import androidx.compose.ui.node.PointerInputModifierNode
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import android.content.res.Configuration
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.zIndex
import com.armsx2.ControllerSkinStore
import com.armsx2.EmuState
import com.armsx2.R
import com.armsx2.i18n.str
import com.armsx2.input.ControllerMappings
import com.armsx2.input.Lightgun
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.Colors
import com.armsx2.ui.InGameOverlay
import com.armsx2.ui.WindowImpl
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kr.co.iefriends.pcsx2.NativeApp
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.IntOffset
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.min
import kotlin.math.roundToInt

/** Root entry point. Place this in the same fillMaxSize() container as
 *  the AndroidView surface. Renders nothing when the VM isn't running
 *  or controls are hidden by the controller-mode latch (unless in edit
 *  mode, which forces the buttons visible). */
@Composable
fun TouchControlsOverlay() {
    TouchControls.ensureLoaded()
    // Auto-apply the per-game touch profile when a game boots (serial becomes
    // known). Placed before the early-returns below so it fires regardless of
    // overlay visibility; keyed on the serial so it only re-applies on a change.
    // Prefer the launch-time serial (MainActivityRuntime.currentGame is set in launchGame BEFORE
    // the VM starts) so the per-game profile applies from the first frame.
    // Re-key on eState so it re-applies on the STOPPED->RUNNING transition.
    val gameSerial = MainActivityRuntime.currentGame.value?.serial?.takeIf { it.isNotEmpty() }
        ?: InGameOverlay.currentSerial.value
    val skinCtx = LocalContext.current
    // Feed the orientation to TouchControls so it reads/writes the right layout. Set
    // BEFORE applyForSerial (below), and part of that effect's key list, so rotating the
    // device re-applies the orientation's own layout — landscape and portrait no longer
    // share one authoring.
    val isPortrait = LocalConfiguration.current.orientation == Configuration.ORIENTATION_PORTRAIT
    TouchControls.portrait.value = isPortrait
    LaunchedEffect(gameSerial, MainActivityRuntime.eState.value, isPortrait) {
        if (MainActivityRuntime.eState.value == EmuState.RUNNING || MainActivityRuntime.eState.value == EmuState.PAUSED) {
            TouchControls.applyForSerial(gameSerial)
            // The SKIN goes per-game on the same hook and for the same reason as the
            // layout: resolve it here and it's up from the first frame, rather than
            // whenever the Skins tab happens to be opened.
            ControllerSkinStore.applyForSerial(skinCtx, gameSerial)
        } else {
            // Out of game the layout is the global profile's, and nothing re-read it on rotate —
            // so the editor kept whichever orientation was loaded when it opened.
            TouchControls.applyActiveProfileForOrientation()
        }
    }
    // ---- Gyroscope / motion controls -------------------------------------
    // Drive a PS2 analog stick from the device's motion sensors while the game runs.
    // AIM (mode 1) -> RIGHT stick, STEERING (mode 2) -> LEFT stick. The reader emits a
    // normalized (x, y); we split each axis into its pair of native direction keycodes
    // (mirroring applyStickDiff below), so the gyro rides the same pad path as the
    // on-screen sticks. Kept ABOVE the visibility early-returns so it isn't torn down
    // when the pause/library overlay shows. Keyed on eState + the gyro tunables so it
    // re-registers when the game starts/stops or a setting changes, and unregisters
    // (with a 0,0 release) on pause/exit — sensors are battery-hungry and a stuck stick
    // would otherwise linger. setPadButton is mutex-guarded natively; callbacks arrive
    // on the main looper, so no extra sync here.
    val context = LocalContext.current
    val gyro = remember {
        com.armsx2.input.AndroidGyroscopeInput(context) { mode, x, y ->
            // Fold the gyro into the shared analog-merge layer as a SIGNED addend on
            // the physical stick that shares its axis (aim -> right or the user-chosen
            // left for RE4-style games; steer -> its own choice, left by default) instead of writing the stick
            // codes raw. That lets coarse stick aim and fine gyro adjustment run at
            // once — before, whichever moved last clobbered the other. The combine
            // (and the P1 physical-stick state it sums with) lives in the runtime.
            MainActivityRuntime.instance?.onGyroAnalog(mode, x, y)
        }
    }
    val gyroMode = ControllerMappings.gyroMode()
    // Runtime gyro enable (issue #337) — the GYRO_TOGGLE / GYRO_HOLD hotkeys flip this, so
    // the effect keys on it: turning it off unregisters the sensor, and stop()'s (0,0)
    // release clears the gyro addend so the physical stick is left driving on its own.
    val gyroOn = MainActivityRuntime.gyroActive.value
    // Split axes (#592): each axis its own sensitivity, and Steer mode reads Y as well.
    val gyroSplit = ControllerMappings.gyroSplitAxes()
    val gyroSensX = if (gyroSplit) ControllerMappings.gyroSensitivityX() else ControllerMappings.gyroSensitivity()
    val gyroSensY = if (gyroSplit) ControllerMappings.gyroSensitivityY() else ControllerMappings.gyroSensitivity()
    DisposableEffect(MainActivityRuntime.eState.value, gyroMode, gyroOn,
            gyroSensX, gyroSensY, gyroSplit,
            ControllerMappings.gyroSmoothing(),
            ControllerMappings.gyroInvertX(),
            ControllerMappings.gyroInvertY()) {
        if (MainActivityRuntime.eState.value == EmuState.RUNNING && gyroMode != 0 && gyroOn) {
            gyro.start(gyroMode,
                gyroSensX,
                gyroSensY,
                ControllerMappings.gyroSmoothing(),
                ControllerMappings.gyroInvertX(),
                ControllerMappings.gyroInvertY(),
                steerY = gyroSplit)
            // Hand the runtime a handle on recenter() — it owns hotkey dispatch but not the
            // sensor. Only published while a session is actually registered so GYRO_RECENTER
            // can report "not active" rather than appearing to work.
            MainActivityRuntime.gyroRecenterHook = { gyro.recenter() }
        } else {
            MainActivityRuntime.gyroRecenterHook = null
            gyro.stop()
        }
        onDispose {
            MainActivityRuntime.gyroRecenterHook = null
            gyro.stop()
        }
    }
    // Sensor off while the app is out of sight and back on when it returns, told by the lifecycle
    // itself: the keys above only change on recomposition, which stops with the activity.
    androidx.lifecycle.compose.LifecycleEventEffect(androidx.lifecycle.Lifecycle.Event.ON_STOP) { gyro.setInSight(false) }
    androidx.lifecycle.compose.LifecycleEventEffect(androidx.lifecycle.Lifecycle.Event.ON_START) { gyro.setInSight(true) }
    val edit = TouchControls.editMode.value
    val running = MainActivityRuntime.eState.value == EmuState.RUNNING ||
                  MainActivityRuntime.eState.value == EmuState.PAUSED
    // Edit mode renders even with no game running, so the touch-layout editor can be
    // opened from the main-menu Pad settings — not only in-game. (Lines below already
    // let the overlay paint over the library while editing.)
    if (!running && !edit) return
    // The embedded panel has its own menu button. Leave no invisible pause hotspot on its controls.
    if (!edit && com.armsx2.SecondScreen.mainScreenPanel.value != null) return
    // Hide while the pause overlay is up so the pause menu owns the screen.
    // In edit mode we ignore overlayVisible — the user enters edit mode
    // from the pause menu, and the overlay closes itself when toggling on.
    if (WindowImpl.overlayVisible.value && !edit) return
    // Same for the game library overlay (Load Game button while a game
    // is running) — it sits on top of the surface, the touch buttons
    // shouldn't paint over the library cards.
    if (WindowImpl.showLibrary.value && !edit) return

    BoxWithConstraints(Modifier.fillMaxSize()) {
        val w = maxWidth
        val h = maxHeight
        val density = LocalDensity.current
        val widthPx = with(density) { w.toPx() }
        val heightPx = with(density) { h.toPx() }
        // Dim the cluttered library/menu behind the editor when it's opened from the
        // main menu (no game running). In-game the paused frame is a fine backdrop, so
        // the scrim is library-mode only.
        if (edit && !running) {
            Box(Modifier.fillMaxSize().background(Color(0xF2101015)))
        }
        LaunchedEffect(widthPx, heightPx, density.density) {
            OverlayDims.last = OverlayDims.Dims(widthPx, heightPx, density.density)
        }
        val saved = TouchControls.activeLayout.value
        val directions = TouchControls.directions.intValue
        // The editor shows the layout itself, with both direction controls.
        val layout = if (edit) saved else remember(saved, directions) { TouchControls.withDirections(saved, directions) }
        val tight = tightShoulderFactors()
        // Buttons the single UnifiedTouchLayer currently holds down (face + shoulder +
        // menu digital buttons). The covered widgets read this to paint their pressed
        // visual — they're render-only when multi-touch is on (inputEnabled=false).
        // Generalizes the old per-region facePressed / lShoulderPressed / rShoulderPressed
        // trio into one published set.
        var unifiedPressed by remember { mutableStateOf<Set<TouchButtonId>>(emptySet()) }
        // The D-pad directions the same layer holds, for the D-pad widget to draw (#765).
        var unifiedDpad by remember { mutableStateOf(DpadState()) }

        // #357: the tap-to-reveal settings cog is GONE — the top-right pause button is the single
        // entry point into the menu now. It renders HERE, above the `showPad` early-return below,
        // for exactly the reason the cog lived here: with on-screen controls = Never (visMode 0,
        // the RP6 case) or once the auto-hide timer fires, the widget loop never runs, so a pause
        // button drawn only by that loop would vanish and lock a controller user out of the menu.
        // Edit mode is excluded so the loop below draws the draggable/resizable copy instead.
        if (!edit) {
            // Deliberately NOT filtered on cfg.enabled: a disabled pause is treated as
            // hidden-but-tappable (see PauseWidget), so turning it off can't strand you either.
            layout.buttons.firstOrNull { it.id == TouchButtonId.PAUSE }?.let { cfg ->
                val size = cfg.sizeDp.dp
                Box(
                    modifier = Modifier
                        .offset(x = w * cfg.xFrac - size / 2, y = h * cfg.yFrac - size / 2)
                        .size(size)
                        // Above the full-screen UnifiedTouchLayer (composed later), which would
                        // otherwise sit z-ON-TOP and swallow the tap. That layer also carves this
                        // rect out geometrically — the load-bearing half of the guard, since
                        // Compose hit-tests overlapping siblings exclusively.
                        .zIndex(1f),
                ) {
                    PauseWidget(cfg, edit = false)
                }
            }
        }

        // Auto-hide timer: in modes 1..10, hide the controls after that many
        // seconds with no touch interaction. Restarts whenever interactionTick
        // changes (screen tap / on-screen button press) and when they reappear.
        val visMode = TouchControls.visibilityMode.intValue
        val tick = TouchControls.interactionTick.intValue
        // Holding a control counts as using it. While anything is held this effect is not
        // composed at all, so the countdown cannot fire; releasing bumps the tick and starts a
        // fresh full-length timer from the release.
        val holding = TouchControls.activeHolds.intValue > 0
        if (visMode in 1..10 && TouchControls.visible.value && !edit && !holding) {
            LaunchedEffect(visMode, tick) {
                delay(visMode * 1000L)
                TouchControls.visible.value = false
            }
        }

        if (!edit && !TouchControls.padShown()) return@BoxWithConstraints

        if (edit) {
            // Dim backdrop. Two jobs:
            //   1. Consume every pointer change so long-press on empty
            //      space can't leak to the AndroidView and re-open the
            //      pause menu mid-edit.
            //   2. Clear the current widget selection if the user taps
            //      empty space (gesture is a tap when the pointer comes
            //      up without significant motion).
            Box(
                Modifier
                    .fillMaxSize()
                    .background(Color(0xFF000000).copy(alpha = 0.35f))
                    .pointerInput(Unit) {
                        awaitPointerEventScope {
                            while (true) {
                                val downEv = awaitPointerEvent()
                                val firstChange = downEv.changes.firstOrNull { it.pressed }
                                downEv.changes.forEach { it.consume() }
                                if (firstChange == null) continue
                                val downPos = firstChange.position
                                var moved = false
                                // Track until the pointer comes up.
                                while (true) {
                                    val ev = awaitPointerEvent()
                                    ev.changes.forEach { it.consume() }
                                    val c = ev.changes.firstOrNull { it.id == firstChange.id }
                                        ?: break
                                    val dx = c.position.x - downPos.x
                                    val dy = c.position.y - downPos.y
                                    if (dx * dx + dy * dy > 64f) moved = true
                                    if (!c.pressed) break
                                }
                                if (!moved) {
                                    TouchControls.selectedButton.value = null
                                }
                            }
                        }
                    },
            )
        }

        // Snap-grid overlay: faint square grid the widgets' centres snap to, so the user can see
        // the crosses they're aiming for. Composed after the dim backdrop and before the widget
        // loop, so it sits above the dim but below every draggable widget.
        if (edit && TouchControls.gridSnap.value) {
            val gpx = widthPx / GRID_COLS
            androidx.compose.foundation.Canvas(Modifier.fillMaxSize()) {
                val line = Color.White.copy(alpha = 0.13f)
                var gx = 0f
                while (gx <= size.width) {
                    drawLine(line, Offset(gx, 0f), Offset(gx, size.height), strokeWidth = 1f)
                    gx += gpx
                }
                var gy = 0f
                while (gy <= size.height) {
                    drawLine(line, Offset(0f, gy), Offset(size.width, gy), strokeWidth = 1f)
                    gy += gpx
                }
            }
        }

        val faceMulti = !edit && TouchControls.faceMultiTouch.value
        if (!faceMulti) {
            if (unifiedPressed.isNotEmpty()) unifiedPressed = emptySet()
            if (unifiedDpad.any()) unifiedDpad = DpadState()
        }
        // Buttons currently held via the unified multi-touch hit-test layer.
        val multiPressed = unifiedPressed
        // With a GunCon 2 attached, a touch on empty screen IS the shot, so the gun owns empty
        // screen outright: the gesture layer and the Half-Screen Sticks, which want the same fingers,
        // stand down while it is attached, and the regular stick widgets come back. An arcade game
        // whose controls are a light gun or a touch panel takes the touchscreen the same way.
        val gunAttached = Lightgun.active

        // ONE full-screen hit-test layer for every glide-eligible digital control
        // (FACE + SHOULDER + MENU, enabled && !tapToHold). Placed FIRST in
        // composition so it sits z-BELOW the visual widgets: the d-pad, sticks and
        // tap/long-press widgets (rendered by the loop below) are composed ABOVE it
        // and claim their own DOWN first, so a finger that starts on them never
        // becomes ours (see UnifiedTouchLayer's foreign-DOWN guard). Owning the
        // whole screen is what lets a finger glide ACROSS widget boundaries (e.g.
        // Cross -> empty space -> L1), which the old per-region layers couldn't do.
        if (faceMulti) {
            UnifiedTouchLayer(
                layout = layout,
                widthPx = widthPx,
                heightPx = heightPx,
                glideMode = TouchControls.glideMode.value,
                gunAttached = gunAttached,
                onPressedChange = { unifiedPressed = it },
                onDpadChange = { unifiedDpad = it },
            )
        }
        val halfSticks = TouchControls.fullHalfSticks.value && !gunAttached
        // Lightgun aiming. Below the widgets, so the gun buttons, pause, D-pad and sticks win a
        // finger that starts on them. The multi-touch buttons have no handler of their own, so their
        // areas are handed over and left alone; see LightgunInputNode.
        if (!edit && gunAttached) {
            val density = LocalDensity.current
            val radius = TouchControls.multiTouchRadius.floatValue
            val multi = if (!faceMulti) emptyList() else layout.buttons
                .filter { it.enabled && isUnifiedKind(it.id.kind) && !it.tapToHold }
            // The D-pad is the layer's as well while multi-touch is on; its square is its hit area.
            val pad = if (!faceMulti) null else layout.buttons
                .firstOrNull { it.enabled && it.id.kind == TouchButtonId.Kind.DPAD }
            val blockers = GunBlockers(
                rects = (multi + listOfNotNull(pad)).map { cfg ->
                    val s = with(density) { cfg.sizeDp.dp.toPx() }
                    val cx = widthPx * cfg.xFrac
                    val cy = heightPx * cfg.yFrac
                    val halfH = s * (tight[cfg.id] ?: 1f) / 2f
                    Rect(cx - s / 2f, cy - halfH, cx + s / 2f, cy + halfH)
                },
                circles = multi.filter { it.id !in tight }.map { cfg ->
                    val s = with(density) { cfg.sizeDp.dp.toPx() }
                    Offset(widthPx * cfg.xFrac, heightPx * cfg.yFrac) to s * radius
                },
            )
            LightgunLayer(widthPx = widthPx, heightPx = heightPx, blockers = blockers)
        }
        // Gesture layer (swipes / double-tap on empty area). Composed here — below every visual
        // widget — for the same reason as the layers around it: a finger that starts on a control
        // is claimed by that control and never reaches the gesture handler. It also never consumes,
        // so it cannot swallow a press even if this ordering changes later.
        if (!edit && !gunAttached) {
            GestureLayer(widthPx = widthPx, heightPx = heightPx)
        }
        // Full-half invisible analog sticks: an invisible layer owning each screen half, composed
        // z-BELOW the visual widgets so a finger starting on a button drives the button, not a stick.
        if (!edit && halfSticks) {
            FullHalfStickLayer(
                layout = layout, widthPx = widthPx, heightPx = heightPx, faceMulti = faceMulti, gunAttached = gunAttached,
            )
        }
        for (cfg in layout.buttons) {
            if (!cfg.enabled && !edit) continue
            // With full-half sticks on, the invisible half-screen layer owns the analogs — hide the
            // normal L/R stick widgets during play (edit mode still shows them so they stay editable).
            // Except the left one when the player chose to keep it: then only the right half is a
            // stick, and this widget is the left stick as usual.
            if (!edit && halfSticks && cfg.id.kind == TouchButtonId.Kind.STICK &&
                !(cfg.id == TouchButtonId.L_STICK && TouchControls.fullHalfKeepLeftStick.value)) continue
            // The gun's buttons exist only while a gun is attached and the extra analog button only
            // while its Pad-settings toggle is on, in play and in the editor alike ([extraShown]).
            if (!extraShown(cfg, gunAttached)) continue
            // Drawn above during play (outside the auto-hide / "Never" gate) so it can't be
            // hidden away; skip it here or it would render twice. Edit mode still gets it from
            // the loop, so it stays draggable/resizable like every other widget.
            if (cfg.id == TouchButtonId.PAUSE && !edit) continue
            val size = cfg.sizeDp.dp
            // Grid snap (editor only): render the centre anchor on the nearest cross so it visibly
            // clicks into place while dragging. The underlying cfg.xFrac keeps the raw free-drag
            // value (snapping only the displayed fraction avoids fighting the transform-gesture
            // delta accumulation, which would make the widget feel stuck); the committed layout is
            // snapped on finger-up in editGestures.
            val snapping = edit && TouchControls.gridSnap.value
            val gridPx = if (snapping) widthPx / GRID_COLS else 0f
            val xFrac = if (snapping) snapFracToGrid(cfg.xFrac, widthPx, gridPx) else cfg.xFrac
            val yFrac = if (snapping) snapFracToGrid(cfg.yFrac, heightPx, gridPx) else cfg.yFrac
            val cx = w * xFrac
            val cy = h * yFrac
            val boxH = size * (tight[cfg.id] ?: 1f)
            val left = cx - size / 2
            val top = cy - boxH / 2
            Box(
                modifier = Modifier
                    .offset(x = left, y = top)
                    .size(width = size, height = boxH)
                    .alpha(if (edit && !cfg.enabled) 0.4f else 1f),
            ) {
                when (cfg.id.kind) {
                    TouchButtonId.Kind.DPAD -> DpadWidget(
                        cfg, edit,
                        inputEnabled = !faceMulti,
                        forced = if (faceMulti) unifiedDpad else null,
                    )
                    TouchButtonId.Kind.STICK -> StickWidget(cfg, edit)
                    TouchButtonId.Kind.PAUSE -> PauseWidget(cfg, edit)
                    TouchButtonId.Kind.PRESSURE -> PressureButtonWidget(cfg, edit, inputEnabled = !(faceMulti && !cfg.tapToHold))
                    TouchButtonId.Kind.FASTFORWARD -> FastForwardWidget(cfg, edit)
                    TouchButtonId.Kind.MACRO -> MacroWidget(cfg, edit, inputEnabled = !(faceMulti && !cfg.tapToHold))
                    TouchButtonId.Kind.STATEACTION -> StateActionWidget(cfg, edit)
                    TouchButtonId.Kind.ANALOGEXTRA -> AnalogExtraWidget(cfg, edit)
                    TouchButtonId.Kind.GUN -> GunButtonWidget(cfg, edit)
	                    else -> ButtonWidget(
	                        cfg = cfg,
	                        edit = edit,
	                        // Latched (tap-to-hold) buttons stay on their own pressGestures
	                        // handler even with multi-touch on, so the latch logic runs
	                        // (the shared layer has no latch); the changedToDown fix keeps
	                        // them multi-touch-correct anyway.
	                        inputEnabled = !(faceMulti && isMultiTouchKind(cfg.id.kind) && !cfg.tapToHold),
	                        forcedPressed = faceMulti && cfg.id in multiPressed,
	                    )
                }
                if (edit && !cfg.enabled) DisabledMarker()
            }
        }

        if (edit) {
            // The editor panel is draggable + pinch-resizable (grip handle at its top) so it can be
            // moved off the buttons being edited. Offset is applied on the outer Box (real px); resize
            // scales LocalDensity for the panel subtree, which keeps layout AND touch targets correct
            // (a graphicsLayer / Modifier.scale would move the visuals but leave the hit-boxes behind).
            val outerDensity = LocalDensity.current
            val isLandscape = widthPx > heightPx
            val dxState = TouchControls.editorPanelDx(isLandscape)
            val dyState = TouchControls.editorPanelDy(isLandscape)
            val panelScale = TouchControls.editorPanelScale(isLandscape).floatValue

            // ★ The panel moves ITSELF off whatever is being edited.
            //
            // It used to be a floating window pinned to the top, which meant every button under
            // it had to be uncovered by hand before it could be touched -- "having to drag it
            // around everywhere". Dragging is still there for anything unusual, but it should
            // not be the price of editing a button in the top half of the screen.
            //
            // Halves rather than real overlap maths: the rule has to be predictable. A panel
            // that darts around as rectangles graze each other is worse than one that is simply
            // always on the opposite side from the thing you picked.
            val selectedY = TouchControls.selectedButton.value?.let { id ->
                layout.buttons.firstOrNull { it.id == id }?.yFrac
            }
            val dockBottom = selectedY != null && selectedY < 0.5f
            Box(
                Modifier
                    .align(if (dockBottom) Alignment.BottomCenter else Alignment.TopCenter)
                    .padding(top = if (dockBottom) 0.dp else 12.dp, bottom = if (dockBottom) 12.dp else 0.dp)
                    .offset {
                        // The stored offset means "away from the anchored edge", so it has to
                        // flip with the anchor -- otherwise a panel the user had nudged DOWN
                        // would be nudged straight off the bottom of the screen once it docked
                        // there.
                        IntOffset(
                            dxState.floatValue.roundToInt(),
                            (if (dockBottom) -dyState.floatValue else dyState.floatValue).roundToInt(),
                        )
                    },
            ) {
                CompositionLocalProvider(
                    LocalDensity provides Density(outerDensity.density * panelScale, outerDensity.fontScale),
                ) {
                    EditToolbar()
                }
            }
        }

        if (TouchControls.profileDialogOpen.value) {
            ProfilePicker(onDismiss = { TouchControls.profileDialogOpen.value = false })
        }
    }
}

/* -------------------------------------------------------------------- */
/*  Remote play: these controls on a friend's device, as player 2        */
/* -------------------------------------------------------------------- */

/** Where presses go while a remote play viewer is open (com.armsx2.remoteplay): to the stream's
 *  player 2 instead of this device's emulator. Set for the viewer's whole life rather than while the
 *  controls are composed, so the releases they send as they hide still reach player 2. */
@Volatile
private var remotePlayPadSink: ((keycode: Int, value: Int, pressed: Boolean) -> Unit)? = null

/** Remote play's viewer sets this when it opens; see [RemotePlayTouchControls]. */
fun setRemotePlayPadSink(sink: ((keycode: Int, value: Int, pressed: Boolean) -> Unit)?) {
    remotePlayPadSink = sink
}

/**
 * Clears the sink, but only while it is still [sink]: a second viewer screen that closes (refused,
 * say) must not cut off the one still playing.
 */
fun clearRemotePlayPadSink(sink: (keycode: Int, value: Int, pressed: Boolean) -> Unit) {
    if (remotePlayPadSink === sink) remotePlayPadSink = null
}

/** What a remote play viewer gets: the controller itself. Pause, fast forward, save states, the
 *  pressure modifier and the light gun act on a game running on this device, and there is none. */
private fun isRemotePlayKind(kind: TouchButtonId.Kind): Boolean = when (kind) {
    TouchButtonId.Kind.FACE, TouchButtonId.Kind.SHOULDER, TouchButtonId.Kind.MENU,
    TouchButtonId.Kind.DPAD, TouchButtonId.Kind.STICK, TouchButtonId.Kind.MACRO,
    TouchButtonId.Kind.ANALOGEXTRA -> true
    else -> false
}

/**
 * Remote play: the player's own touch controls (layout, skin, size, opacity, multi-touch and glide
 * settings) on a friend's stream, playing as player 2. Presses go to the sink set with
 * [setRemotePlayPadSink]. Built from the same widgets as [TouchControlsOverlay], minus everything
 * tied to a local game: the light gun, screen gestures, gyro and the buttons [isRemotePlayKind]
 * leaves out.
 */
@Composable
fun RemotePlayTouchControls() {
    TouchControls.ensureLoaded()
    val context = LocalContext.current
    val isPortrait = LocalConfiguration.current.orientation == Configuration.ORIENTATION_PORTRAIT
    TouchControls.portrait.value = isPortrait
    LaunchedEffect(isPortrait) {
        // The global profile and skin, as outside a game.
        TouchControls.applyActiveProfileForOrientation()
        TouchControls.loadDirections()
        ControllerSkinStore.applyForSerial(context, null)
    }

    BoxWithConstraints(Modifier.fillMaxSize()) {
        val w = maxWidth
        val h = maxHeight
        val density = LocalDensity.current
        val widthPx = with(density) { w.toPx() }
        val heightPx = with(density) { h.toPx() }
        LaunchedEffect(widthPx, heightPx, density.density) {
            OverlayDims.last = OverlayDims.Dims(widthPx, heightPx, density.density)
        }
        val saved = TouchControls.activeLayout.value
        val directions = TouchControls.directions.intValue
        val full = remember(saved, directions) { TouchControls.withDirections(saved, directions) }
        val layout = remember(full) { TouchLayout(full.buttons.filter { isRemotePlayKind(it.id.kind) }) }
        val tight = tightShoulderFactors()
        var unifiedPressed by remember { mutableStateOf<Set<TouchButtonId>>(emptySet()) }
        var unifiedDpad by remember { mutableStateOf(DpadState()) }
        val faceMulti = TouchControls.faceMultiTouch.value
        if (!faceMulti) {
            if (unifiedPressed.isNotEmpty()) unifiedPressed = emptySet()
            if (unifiedDpad.any()) unifiedDpad = DpadState()
        }

        // Layered as in TouchControlsOverlay: the full-screen layers under the widgets.
        if (faceMulti) {
            UnifiedTouchLayer(
                layout = layout,
                widthPx = widthPx,
                heightPx = heightPx,
                glideMode = TouchControls.glideMode.value,
                gunAttached = false,
                onPressedChange = { unifiedPressed = it },
                onDpadChange = { unifiedDpad = it },
            )
        }
        val halfSticks = TouchControls.fullHalfSticks.value
        if (halfSticks) {
            FullHalfStickLayer(layout = layout, widthPx = widthPx, heightPx = heightPx, faceMulti = faceMulti, gunAttached = false)
        }
        for (cfg in layout.buttons) {
            if (!cfg.enabled) continue
            if (halfSticks && cfg.id.kind == TouchButtonId.Kind.STICK &&
                !(cfg.id == TouchButtonId.L_STICK && TouchControls.fullHalfKeepLeftStick.value)) continue
            if (!extraShown(cfg, gunAttached = false)) continue
            val size = cfg.sizeDp.dp
            val boxH = size * (tight[cfg.id] ?: 1f)
            Box(
                modifier = Modifier
                    .offset(x = w * cfg.xFrac - size / 2, y = h * cfg.yFrac - boxH / 2)
                    .size(width = size, height = boxH),
            ) {
                when (cfg.id.kind) {
                    TouchButtonId.Kind.DPAD -> DpadWidget(
                        cfg, edit = false,
                        inputEnabled = !faceMulti,
                        forced = if (faceMulti) unifiedDpad else null,
                    )
                    TouchButtonId.Kind.STICK -> StickWidget(cfg, edit = false)
                    TouchButtonId.Kind.MACRO -> MacroWidget(cfg, edit = false, inputEnabled = !(faceMulti && !cfg.tapToHold))
                    TouchButtonId.Kind.ANALOGEXTRA -> AnalogExtraWidget(cfg, edit = false)
                    else -> ButtonWidget(
                        cfg = cfg,
                        edit = false,
                        inputEnabled = !(faceMulti && isMultiTouchKind(cfg.id.kind) && !cfg.tapToHold),
                        forcedPressed = faceMulti && cfg.id in unifiedPressed,
                    )
                }
            }
        }
    }
}

/* -------------------------------------------------------------------- */
/*  Digital button widget                                                */
/* -------------------------------------------------------------------- */

@Composable
private fun ButtonWidget(
    cfg: TouchButtonCfg,
    edit: Boolean,
    inputEnabled: Boolean = true,
    forcedPressed: Boolean = false,
) {
    var localPressed by remember(cfg.id) { mutableStateOf(false) }
    val pressed = forcedPressed || localPressed
    val opacity = TouchControls.opacity.floatValue
    val mod = Modifier
        .fillMaxSize()
        .let {
            if (edit) it.editGestures(cfg)
            else if (inputEnabled) it.pressGestures(cfg.id.keycode, cfg.tapToHold, cfg.turbo) { p -> localPressed = p }
            else it
        }
    // Pressed feedback: every button shrinks a hair AND darkens.
    // - Buttons with a pressed sprite (most) get the darken via the
    //   already-darker PNG swap.
    // - CIRCLE / SQUARE don't ship pressed sprites, so they get the
    //   darken via ColorFilter.tint + BlendMode.Modulate (multiplies
    //   each pixel by the mid-gray tint).
    // Both groups share the same scale-down so the shrink-on-press
    // feel is consistent.
    val darkenOnPress = pressed && !hasPressedSprite(cfg.id)
    Box(modifier = mod, contentAlignment = Alignment.Center) {
        Image(
            painter = skinPainter(skinKeyFor(cfg.id)) ?: painterResource(drawableFor(cfg.id, pressed)),
            contentDescription = cfg.id.label,
            contentScale = ContentScale.Fit,
            alpha = opacity,
            colorFilter = if (darkenOnPress)
                ColorFilter.tint(Color(0xFFB0B0B0), BlendMode.Modulate)
            else null,
            modifier = Modifier
                .fillMaxSize()
                // CIRCLE / SQUARE shrink more (0.85) because they lack
                // a pressed PNG — the rest get a smaller 0.92 nudge on
                // top of the pressed-sprite swap, which itself depicts
                // a slightly inset button.
                .scale(
                    when {
                        !pressed -> 1f
                        hasPressedSprite(cfg.id) -> 0.92f
                        else -> 0.85f
                    }
                ),
        )
        if (edit) EditAdornment(cfg.id)
    }
}

/** True if the asset ships a separate pressed variant. CIRCLE and
 *  SQUARE only have the resting sprite. */
internal fun hasPressedSprite(id: TouchButtonId): Boolean = when (id) {
    TouchButtonId.CIRCLE, TouchButtonId.SQUARE -> false
    else -> true
}

/** Map a button id + press state to the bundled PNG. CIRCLE / SQUARE
 *  ship without a separate pressed sprite, so they reuse their default
 *  for both states. */
/** Active custom-skin painter for a logical [key] (e.g. "cross", "up",
 *  "analog_base"), or null to fall back to the built-in drawable. Decode is cached
 *  in [ControllerSkinStore]; skins have no pressed variant so [pressed] is ignored
 *  for the override (the built-in fallback keeps its pressed art). */
@Composable
internal fun skinPainter(key: String?): Painter? {
    if (key == null) return null
    val active = ControllerSkinStore.activeSkinId.value ?: return null
    val ctx = LocalContext.current
    val bmp = remember(active, key) { ControllerSkinStore.bitmapForKey(ctx, key) } ?: return null
    return remember(bmp) { BitmapPainter(bmp) }
}

/** Height over width of a shoulder button's art on screen: the skin's image or the bundled sprite.
 *  At most 1: art taller than it is wide fills the square anyway. */
@Composable
private fun shoulderArtAspect(id: TouchButtonId): Float {
    val art = (skinPainter(skinKeyFor(id)) ?: painterResource(drawableFor(id, false))).intrinsicSize
    return if (art.width.isFinite() && art.height.isFinite() && art.width > 0f && art.height > 0f)
        (art.height / art.width).coerceIn(0.2f, 1f) else 1f
}

private val SHOULDER_IDS = listOf(TouchButtonId.L1, TouchButtonId.R1, TouchButtonId.L2, TouchButtonId.R2)

/**
 * Height factor of each shoulder button's box while Tight shoulder buttons is on, else empty.
 *
 * Every widget is a square of its size, and with multi-touch on a button also answers anywhere in a
 * circle 1.24 times as wide. L1/R1's sprite is only 0.58 of its width tall, so those reach far
 * above and below the button and get in the way. With the option on, a shoulder's widget box,
 * touch area and the regions other layers leave to it are all its artwork's box.
 */
@Composable
private fun tightShoulderFactors(): Map<TouchButtonId, Float> {
    val on = TouchControls.tightShoulders.value
    val factors = HashMap<TouchButtonId, Float>(SHOULDER_IDS.size)
    for (id in SHOULDER_IDS) {
        val aspect = shoulderArtAspect(id)
        if (on) factors[id] = aspect
    }
    return factors
}

/** Logical skin key for a button, or null for buttons with no skin slot. */
internal fun skinKeyFor(id: TouchButtonId): String? = when (id) {
    TouchButtonId.CROSS -> "cross"
    TouchButtonId.CIRCLE -> "circle"
    TouchButtonId.SQUARE -> "square"
    TouchButtonId.TRIANGLE -> "triangle"
    TouchButtonId.L1 -> "l1"
    TouchButtonId.L2 -> "l2"
    TouchButtonId.L3 -> "l3"
    TouchButtonId.R1 -> "r1"
    TouchButtonId.R2 -> "r2"
    TouchButtonId.R3 -> "r3"
    TouchButtonId.START -> "start"
    TouchButtonId.SELECT -> "select"
    // Macros are skinnable too: a pack that ships ic_controller_macro1_button.png (or m1) gets
    // its own artwork on them instead of the generic M1-M4 label.
    TouchButtonId.MACRO1 -> "macro1"
    TouchButtonId.MACRO2 -> "macro2"
    TouchButtonId.MACRO3 -> "macro3"
    TouchButtonId.MACRO4 -> "macro4"
    else -> null
}

internal fun drawableFor(id: TouchButtonId, pressed: Boolean): Int = when (id) {
    TouchButtonId.CROSS    -> if (pressed) R.drawable.pad_cross_pressed    else R.drawable.pad_cross
    TouchButtonId.CIRCLE   -> R.drawable.pad_circle
    TouchButtonId.SQUARE   -> R.drawable.pad_square
    TouchButtonId.TRIANGLE -> if (pressed) R.drawable.pad_triangle_pressed else R.drawable.pad_triangle
    TouchButtonId.L1       -> if (pressed) R.drawable.pad_l1_pressed       else R.drawable.pad_l1
    TouchButtonId.L2       -> if (pressed) R.drawable.pad_l2_pressed       else R.drawable.pad_l2
    TouchButtonId.R1       -> if (pressed) R.drawable.pad_r1_pressed       else R.drawable.pad_r1
    TouchButtonId.R2       -> if (pressed) R.drawable.pad_r2_pressed       else R.drawable.pad_r2
    TouchButtonId.START    -> if (pressed) R.drawable.pad_start_pressed    else R.drawable.pad_start
    TouchButtonId.SELECT   -> if (pressed) R.drawable.pad_select_pressed   else R.drawable.pad_select
    TouchButtonId.L3       -> if (pressed) R.drawable.pad_l3_pressed       else R.drawable.pad_l3
    TouchButtonId.R3       -> if (pressed) R.drawable.pad_r3_pressed       else R.drawable.pad_r3
    // DPad / sticks render their own composed sprites; PAUSE / FAST_FORWARD / macros render their own.
    TouchButtonId.DPAD, TouchButtonId.L_STICK, TouchButtonId.R_STICK,
    TouchButtonId.PAUSE, TouchButtonId.PRESSURE, TouchButtonId.FAST_FORWARD,
    TouchButtonId.MACRO1, TouchButtonId.MACRO2, TouchButtonId.MACRO3, TouchButtonId.MACRO4,
    TouchButtonId.SAVE_STATE, TouchButtonId.LOAD_STATE, TouchButtonId.SCREENSHOT,
    TouchButtonId.ANALOG_EXTRA,
    TouchButtonId.GUN_A, TouchButtonId.GUN_B, TouchButtonId.GUN_C,
    TouchButtonId.GUN_START, TouchButtonId.GUN_SELECT, TouchButtonId.GUN_CAL -> R.drawable.pad_cross
}

/** Pressure-sensitivity modifier button. Emits no PS2 keycode; while held it
 *  sets TouchControls.pressureModifierHeld so pressure-capable buttons report a
 *  soft (~50%) press. Tints blue while held. */
@Composable
private fun PressureButtonWidget(cfg: TouchButtonCfg, edit: Boolean, inputEnabled: Boolean = true) {
    val held = TouchControls.pressureModifierHeld.value
    val opacity = TouchControls.opacity.floatValue
    val mod = Modifier
        .fillMaxSize()
        .let { it ->
            if (edit) it.editGestures(cfg)
            // Multi-touch on: UnifiedTouchLayer presses P½, so a finger can glide on and off it.
            else if (!inputEnabled) it
            else it.pointerInput(cfg.id) {
                awaitPointerEventScope {
                    while (true) {
                        val ev = awaitPointerEvent()
                        val change = ev.changes.firstOrNull() ?: continue
                        if (!change.pressed) continue
                        TouchControls.outputs.modifier("touchHalf", true)
                        // Held = in use, for the auto-hide timer (see TouchControls.activeHolds).
                        TouchControls.beginTouchHold()
                        try {
                            while (true) {
                                val next = awaitPointerEvent()
                                val nc = next.changes.firstOrNull { it.id == change.id }
                                if (nc == null || !nc.pressed) break
                            }
                        } finally {
                            // Also when the widget goes away mid-press (the controls hiding, the
                            // pause menu): otherwise every press after it stayed soft until P was
                            // pressed again.
                            TouchControls.endTouchHold()
                            TouchControls.outputs.modifier("touchHalf", false)
                        }
                    }
                }
            }
        }
    Box(modifier = mod, contentAlignment = Alignment.Center) {
        Box(
            Modifier
                .fillMaxSize()
                .clip(CircleShape)
                .background(Color(if (held) 0xFF3A6EA5 else 0xFF1A1A1A).copy(alpha = opacity))
                .border(1.dp, Color.White.copy(alpha = 0.35f * opacity), CircleShape),
            contentAlignment = Alignment.Center,
        ) {
            Text(
                "P½",
                color = Color.White.copy(alpha = opacity),
                fontSize = 13.sp,
                fontWeight = FontWeight.Bold,
            )
        }
        if (edit) EditAdornment(cfg.id)
    }
}

/** How long the tap-to-reveal pause glyph stays up after a tap surfaces it — matches the
 *  timing the old settings cog used, so the two-step feels the same. */
private const val PauseRevealMs = 3000L

@Composable
private fun UnifiedTouchLayer(
    layout: TouchLayout,
    widthPx: Float,
    heightPx: Float,
    glideMode: TouchControls.GlideMode = TouchControls.GlideMode.FOLLOW,
    /** A GunCon 2 attached (or an arcade gun or panel game): its buttons are on screen ([extraShown]). */
    gunAttached: Boolean,
    onPressedChange: (Set<TouchButtonId>) -> Unit,
    onDpadChange: (DpadState) -> Unit = {},
) {
    if (widthPx <= 0f || heightPx <= 0f) return

    // Glide-eligible digital controls: FACE + SHOULDER + MENU, enabled and NOT
    // tap-to-hold (latched buttons keep their own pressGestures handler so the
    // latch logic runs — the shared layer has no latch). Same rect+circle hit math
    // as the old per-region FaceMultiTouchLayer: center + radius = sizePx * 0.62.
    // Macros and the P½ pressure modifier are the layer's too (#765), so a finger can press one,
    // slide onto one or slide off one, the way MGS2/3 players hold a weapon button and then need
    // P½ or a macro on the same thumb. Their widgets are render-only while this layer is on.
    val hitButtons = layout.buttons.filter {
        it.enabled && isUnifiedKind(it.id.kind) && !it.tapToHold
    }
    // Foreign regions: DPAD / STICK / tap+long-press kinds (PAUSE / FASTFORWARD /
    // MACRO / STATEACTION / PRESSURE) and any tap-to-hold digital button. Those
    // widgets are composed ABOVE this layer and consume their own DOWN, so a finger
    // that starts on them normally never reaches us — but we ALSO reject a fresh
    // DOWN whose position lands inside one of these rects (defensive, in case the
    // above-layer consume ever races), so a tap on the stick / Pause can't leak
    // into a face button.
    // Only widgets on screen: the square of a hidden extra analog or GunCon 2 button would be a
    // dead spot for everything this layer drives, the D-pad included.
    val foreignRects = layout.buttons.filter { cfg ->
        cfg.enabled && extraShown(cfg, gunAttached) && cfg.id.kind != TouchButtonId.Kind.DPAD &&
            (!isUnifiedKind(cfg.id.kind) || cfg.tapToHold)
    }

    val density = LocalDensity.current
    val tight = tightShoulderFactors()
    val buttonRects = hitButtons.map { cfg ->
        val sizePx = with(density) { cfg.sizeDp.dp.toPx() }
        val cx = widthPx * cfg.xFrac
        val cy = heightPx * cfg.yFrac
        val factor = tight[cfg.id]
        if (factor != null) {
            UnifiedHit(id = cfg.id, cx = cx, cy = cy, radius = 0f, halfW = sizePx / 2f, halfH = sizePx * factor / 2f)
        } else {
            UnifiedHit(id = cfg.id, cx = cx, cy = cy, radius = sizePx * TouchControls.multiTouchRadius.floatValue)
        }
    }
    val foreignBounds = foreignRects.map { cfg ->
        val sizePx = with(density) { cfg.sizeDp.dp.toPx() }
        val cx = widthPx * cfg.xFrac
        val cy = heightPx * cfg.yFrac
        val halfH = sizePx * (tight[cfg.id] ?: 1f) / 2f
        UnifiedRect(
            left = cx - sizePx / 2f,
            top = cy - halfH,
            right = cx + sizePx / 2f,
            bottom = cy + halfH,
        )
    } + listOfNotNull(
        // #357: the top-center cog carve-out went away with the cog. PAUSE inherits its job as the
        // only way into the menu, so its rect must make the glide layer stand down even when the
        // widget is DISABLED (disabled = hidden-but-tappable, so turning it off can't strand you).
        // An ENABLED pause is already covered by foreignRects above; this adds the disabled case.
        // Same load-bearing reason as before: Compose hit-tests overlapping siblings exclusively
        // (they don't share a pointer by default), so zIndex only reorders WHICH sibling wins —
        // this geometric carve-out is what makes the glide layer actually stand down.
        layout.buttons.firstOrNull { it.id == TouchButtonId.PAUSE && !it.enabled }?.let { cfg ->
            val sizePx = with(density) { cfg.sizeDp.dp.toPx() }
            val cx = widthPx * cfg.xFrac
            val cy = heightPx * cfg.yFrac
            UnifiedRect(
                left = cx - sizePx / 2f,
                top = cy - sizePx / 2f,
                right = cx + sizePx / 2f,
                bottom = cy + sizePx / 2f,
            )
        }
    )
    val dims = widthPx to heightPx
    // Each button's own Turbo (#619). This layer presses the buttons itself when Multi-Touch is
    // on, so without this the setting only reached the single-button widget and turbo stopped
    // the moment Multi-Touch went on (#754).
    val turboById = hitButtons.filter { it.turbo > 0 }.associate { it.id to it.turbo }
    // The D-pad is the layer's too (#765), so a thumb can glide off it onto a button and onto it
    // from one. Its square is its hit area, as for the widget. Inside it the directions come from
    // dpadStateAt, the widget's own math, and obey the glide mode like buttons: Follow tracks the
    // thumb, Hold first keeps the first direction, Hold all every direction crossed.
    // radius = half the square's side.
    val dpadHit = layout.buttons.firstOrNull { it.enabled && it.id.kind == TouchButtonId.Kind.DPAD }?.let { cfg ->
        val sizePx = with(density) { cfg.sizeDp.dp.toPx() }
        UnifiedHit(id = cfg.id, cx = widthPx * cfg.xFrac, cy = heightPx * cfg.yFrac, radius = sizePx / 2f)
    }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .pointerInput(buttonRects, foreignBounds, dims, glideMode, turboById, dpadHit) {
                var pressed = emptySet<TouchButtonId>()
                var pressedDir = DpadState()
                fun updatePressed(next: Set<TouchButtonId>, nextDir: DpadState) {
                    if (pressed == next && pressedDir == nextDir) return
                    // This surface -- every face button and d-pad direction -- never told
                    // TouchControls it was being used, so the auto-hide timer ran straight
                    // through active play. Holding is tracked as well as pressing: the timer
                    // must not fire while a finger is still down (see activeHolds).
                    val wasHolding = pressed.isNotEmpty() || pressedDir.any()
                    val nowHolding = next.isNotEmpty() || nextDir.any()
                    if (nowHolding && !wasHolding) TouchControls.beginTouchHold()
                    else if (!nowHolding && wasHolding) TouchControls.endTouchHold()
                    else TouchControls.noteTouchInteraction()
                    if (pressed != next) {
                        pressed = next
                        onPressedChange(next)
                    }
                    if (pressedDir != nextDir) {
                        pressedDir = nextDir
                        onDpadChange(nextDir)
                    }
                }
                // Full-screen: positions are already in global (layer) coordinates.
                fun hits(pos: Offset): Set<TouchButtonId> =
                    buttonRects
                        .filter { hit -> hit.contains(pos.x, pos.y) }
                        .map { it.id }
                        .toSet()
                fun inForeignRegion(pos: Offset): Boolean =
                    foreignBounds.any {
                        pos.x >= it.left && pos.x <= it.right &&
                        pos.y >= it.top && pos.y <= it.bottom
                    }
                // Presses one glide target: a button sends its keycode, a macro runs through
                // fireMacro (its own frequency and pressure, under a key of its own so a finger
                // tapping the same macro directly can't release this one), and P½ sets the
                // modifier as its widget does, softening buttons already held.
                fun glidePress(id: TouchButtonId, down: Boolean) {
                    when (id.kind) {
                        TouchButtonId.Kind.MACRO ->
                            TouchControls.fireMacro(id, "glide", down) { code, pressed, owner, range ->
                                sendDigital(code, pressed, owner, range)
                            }
                        TouchButtonId.Kind.PRESSURE -> {
                            TouchControls.outputs.modifier("touchHalf", down)
                        }
                        else -> {
                            val turbo = turboById[id] ?: 0
                            if (turbo > 0) TouchControls.fireTurboButton(id.keycode, "multitouch", down, turbo, ::sendDigital)
                            else sendDigital(id.keycode, down)
                        }
                    }
                }
                fun releaseAll() {
                    // P½ last, so letting it go can't re-send a button still down at full pressure.
                    pressed.filter { it.kind != TouchButtonId.Kind.PRESSURE }.forEach { glidePress(it, false) }
                    releaseDpad(pressedDir)
                    pressed.filter { it.kind == TouchButtonId.Kind.PRESSURE }.forEach { glidePress(it, false) }
                    updatePressed(emptySet(), DpadState())
                }
                awaitPointerEventScope {
                    // Per-finger state. All three are tracked whatever the mode, and the mode
                    // only chooses which to read -- see contribution() -- so each mode is a
                    // pure function of the same history rather than a separate code path.
                    //   current  -- the button(s) directly under this finger right now.
                    //   first    -- the first NON-EMPTY hit this finger landed on. A touch that
                    //               starts between buttons and slides onto one still gets a
                    //               first button, rather than being locked to nothing.
                    //   latched  -- every button this finger has crossed since DOWN.
                    //   foreign  -- fingers whose DOWN was consumed by a widget above
                    //               us or landed inside a d-pad/stick/tap-hold region;
                    //               never contribute to the aggregate.
                    val latched = mutableMapOf<androidx.compose.ui.input.pointer.PointerId, MutableSet<TouchButtonId>>()
                    val current = mutableMapOf<androidx.compose.ui.input.pointer.PointerId, Set<TouchButtonId>>()
                    val first = mutableMapOf<androidx.compose.ui.input.pointer.PointerId, Set<TouchButtonId>>()
                    val foreign = mutableSetOf<androidx.compose.ui.input.pointer.PointerId>()
                    // P½ is a modifier, not a button (#765). A finger that reaches it holds it until
                    // the finger lifts, whatever the glide mode, so it can go on gliding over other
                    // buttons and press them softly. Until it reaches another button it also keeps
                    // the buttons it arrived holding, so "hold Square, slide onto P½, lift" eases
                    // Square off instead of firing it, even in Follow.
                    val modifier = mutableMapOf<androidx.compose.ui.input.pointer.PointerId, Set<TouchButtonId>>()
                    val carried = mutableMapOf<androidx.compose.ui.input.pointer.PointerId, Set<TouchButtonId>>()
                    fun isPressure(b: TouchButtonId) = b.kind == TouchButtonId.Kind.PRESSURE
                    // D-pad fingers. A thumb that lands on the pad, or slides into it, drives it:
                    // past the pad's edge it keeps steering from the pad's centre, as the widget
                    // always did, until it reaches a control, which it then glides onto.
                    //   dpadOwned  -- fingers driving the D-pad now.
                    //   dir        -- the directions under this finger now.
                    //   dirFirst   -- its first direction, when a direction came before any button
                    //                 (Hold first keeps whichever the thumb touched first).
                    //   dirLatched -- every direction it has crossed (Hold all).
                    //   carriedDir -- the directions it held when it reached P½, kept like carried.
                    val dpadOwned = mutableSetOf<androidx.compose.ui.input.pointer.PointerId>()
                    val dir = mutableMapOf<androidx.compose.ui.input.pointer.PointerId, DpadState>()
                    val dirFirst = mutableMapOf<androidx.compose.ui.input.pointer.PointerId, DpadState>()
                    val dirLatched = mutableMapOf<androidx.compose.ui.input.pointer.PointerId, DpadState>()
                    val carriedDir = mutableMapOf<androidx.compose.ui.input.pointer.PointerId, DpadState>()
                    fun dirContribution(id: androidx.compose.ui.input.pointer.PointerId): DpadState {
                        val d = dir[id] ?: DpadState()
                        val base = when (glideMode) {
                            TouchControls.GlideMode.FOLLOW -> d
                            TouchControls.GlideMode.HOLD_FIRST -> (dirFirst[id] ?: DpadState()) or d
                            TouchControls.GlideMode.HOLD_ALL -> dirLatched[id] ?: DpadState()
                        }
                        if (modifier[id] == null) return base
                        val onButton = current[id].orEmpty().any { !isPressure(it) }
                        return if (onButton) base else base or (carriedDir[id] ?: DpadState())
                    }
                    // What one finger holds down. FOLLOW and HOLD_ALL read exactly what the old
                    // glide=false and glide=true read, so those two are unchanged.
                    fun contribution(id: androidx.compose.ui.input.pointer.PointerId): Set<TouchButtonId> {
                        val base = when (glideMode) {
                            TouchControls.GlideMode.FOLLOW -> current[id].orEmpty()
                            TouchControls.GlideMode.HOLD_FIRST -> first[id].orEmpty() + current[id].orEmpty()
                            TouchControls.GlideMode.HOLD_ALL -> latched[id].orEmpty()
                        }
                        val mod = modifier[id] ?: return base
                        val onButton = current[id].orEmpty().any { !isPressure(it) }
                        return base + mod + (if (onButton) emptySet() else carried[id].orEmpty())
                    }
                    try {
                        while (true) {
                            val ev = awaitPointerEvent()
                            for (ch in ev.changes) {
                                // A fresh DOWN decides ownership of this finger once. IgnoreConsumed,
                                // because changedToDown() is false for a DOWN that is already
                                // consumed, so the isConsumed test below never saw the very fingers
                                // it is for: one the Half-Screen Sticks layer had claimed was tracked
                                // as ours and pressed whatever it slid across.
                                if (ch.changedToDownIgnoreConsumed()) {
                                    if (ch.isConsumed || inForeignRegion(ch.position)) {
                                        foreign.add(ch.id)
                                    } else {
                                        foreign.remove(ch.id)
                                    }
                                }
                                if (!ch.pressed) {
                                    // Lift / cancel: drop this finger's state entirely.
                                    latched.remove(ch.id)
                                    current.remove(ch.id)
                                    first.remove(ch.id)
                                    foreign.remove(ch.id)
                                    modifier.remove(ch.id)
                                    carried.remove(ch.id)
                                    dpadOwned.remove(ch.id)
                                    dir.remove(ch.id)
                                    dirFirst.remove(ch.id)
                                    dirLatched.remove(ch.id)
                                    carriedDir.remove(ch.id)
                                    continue
                                }
                                if (ch.id in foreign) continue
                                val pos = ch.position
                                val pad = dpadHit
                                val inPad = pad != null &&
                                    abs(pos.x - pad.cx) <= pad.radius && abs(pos.y - pad.cy) <= pad.radius
                                if (inPad) dpadOwned.add(ch.id)
                                // Inside the pad only the pad answers, as when its widget owned it.
                                val h = if (inPad) emptySet() else hits(pos)
                                if (!inPad && h.isNotEmpty()) dpadOwned.remove(ch.id)
                                val d = if (pad != null && ch.id in dpadOwned)
                                    dpadStateAt(pos.x - pad.cx, pos.y - pad.cy, pad.radius) else DpadState()
                                val reached = h.filter(::isPressure)
                                if (reached.isNotEmpty()) {
                                    if (ch.id !in modifier) {
                                        carried[ch.id] = contribution(ch.id).filterNot(::isPressure).toSet()
                                        carriedDir[ch.id] = dirContribution(ch.id)
                                    }
                                    modifier[ch.id] = modifier[ch.id].orEmpty() + reached
                                }
                                dir[ch.id] = d
                                dirLatched[ch.id] = (dirLatched[ch.id] ?: DpadState()) or d
                                current[ch.id] = h
                                latched.getOrPut(ch.id) { mutableSetOf() }.addAll(h)
                                // The first thing this finger touched, button or direction, for Hold first.
                                if (ch.id !in first && ch.id !in dirFirst) {
                                    if (h.isNotEmpty()) first[ch.id] = h
                                    else if (d.any()) dirFirst[ch.id] = d
                                }
                            }
                            val agg = current.keys.flatMap { contribution(it) }.toSet()
                            val aggDir = current.keys.fold(DpadState()) { acc, f -> acc or dirContribution(f) }
                            // P½ re-sends every held pressure button at its new strength as it goes
                            // down or up, so what lets go goes first, then P½, then what presses.
                            // In any other order, lifting "hold Square, slide onto P½" in Follow lets
                            // P½ go first and puts Square back at full pressure for an instant, and a
                            // button pressed along with P½ starts at full.
                            val released = pressed - agg
                            val added = agg - pressed
                            released.filterNot(::isPressure).forEach { glidePress(it, false) }
                            applyDpadDiff(pressedDir, pressedDir and aggDir)
                            (released + added).filter(::isPressure).forEach { glidePress(it, it in added) }
                            added.filterNot(::isPressure).forEach { glidePress(it, true) }
                            applyDpadDiff(pressedDir and aggDir, aggDir)
                            // Per-finger consume: only claim changes for fingers WE own
                            // (mapped to >=1 control). Never blanket-consume the whole
                            // event — that would starve co-occurring gestures like the
                            // Pause long-press on a finger we don't own.
                            for (ch in ev.changes) {
                                if (ch.id in foreign) continue
                                if (contribution(ch.id).isNotEmpty() || ch.id in dpadOwned || dirContribution(ch.id).any())
                                    ch.consume()
                            }
                            updatePressed(agg, aggDir)
                        }
                    } finally {
                        releaseAll()
                    }
                }
            },
    )
}

private data class UnifiedHit(
    val id: TouchButtonId,
    val cx: Float,
    val cy: Float,
    val radius: Float,
    /** Half extents of a box hit, for a tight shoulder button; 0 = the circle of [radius]. */
    val halfW: Float = 0f,
    val halfH: Float = 0f,
) {
    fun contains(x: Float, y: Float): Boolean {
        val dx = x - cx
        val dy = y - cy
        return if (halfW > 0f) dx >= -halfW && dx <= halfW && dy >= -halfH && dy <= halfH
        else dx * dx + dy * dy <= radius * radius
    }
}

private data class UnifiedRect(
    val left: Float,
    val top: Float,
    val right: Float,
    val bottom: Float,
)

/* -------------------------------------------------------------------- */
/*  Pause hotspot — invisible long-press zone that opens the overlay    */
/* -------------------------------------------------------------------- */

/** Invisible in play mode; long-press opens the in-game pause overlay.
 *  Replaced the old long-press-anywhere surface gesture (see MainActivityRuntime.kt),
 *  which paused on accidental presses in empty screen space. The default
 *  spot sits between the DPad and the face-button diamond; in edit mode
 *  it renders an outlined "PAUSE" box so it can be dragged/resized like
 *  any other widget. */
@Composable
private fun PauseWidget(cfg: TouchButtonCfg, edit: Boolean) {
    if (edit) {
        Box(
            modifier = Modifier.fillMaxSize().editGestures(cfg),
            contentAlignment = Alignment.Center,
        ) {
            EditAdornment(cfg.id)
            Text(
                str("touch.pause.editLabel"),
                color = Color.White.copy(alpha = 0.75f),
                fontSize = 12.sp,
                fontWeight = FontWeight.SemiBold,
            )
        }
    } else {
        val opacity = TouchControls.opacity.floatValue
        // Drawn unless the user picked tap-to-reveal, or disabled the widget outright — a disabled
        // pause is treated as hidden-but-tappable rather than gone, so it can't strand you. Also
        // not drawn while a gamepad is attached: its Back button opens the menu, and the glyph is
        // only in the way. The corner still answers a tap or long-press either way.
        val alwaysVisible = cfg.enabled && !TouchControls.pauseTapToReveal.value &&
            !TouchControls.gamepadConnected.value
        var revealed by remember { mutableStateOf(false) }
        LaunchedEffect(revealed) {
            if (revealed) {
                delay(PauseRevealMs)
                revealed = false
            }
        }
        val shown = alwaysVisible || revealed
        // detectTapGestures captures its lambdas once (keyed on Unit so the recogniser isn't torn
        // down mid-gesture), so read `shown` through a live handle — a captured copy would go
        // stale the moment a reveal flips it and the second tap would never open the menu.
        val shownNow = rememberUpdatedState(shown)
        Box(
            modifier = Modifier
                .fillMaxSize()
                .pointerInput(Unit) {
                    detectTapGestures(
                        // Single TAP opens the pause menu (long-press kept, so the old muscle
                        // memory still works). In tap-to-reveal mode the first tap only surfaces
                        // the glyph — the same two-step the old cog used — and long-press stays a
                        // direct shortcut either way.
                        onTap = { if (shownNow.value) InGameOverlay.open() else revealed = true },
                        onLongPress = { InGameOverlay.open() },
                    )
                },
            contentAlignment = Alignment.Center,
        ) {
            if (shown) PauseGlyph(sizeDp = cfg.sizeDp, opacity = opacity)
        }
    }
}

/** [opacity] with a legibility [floor] applied — except that an opacity heading for 0 still reaches
 *  0. At or above [floor] this is exactly `opacity.coerceIn(floor, 1f)`, so every tuned appearance
 *  is unchanged; below it the result fades linearly so a deliberate 0% means invisible instead of
 *  bottoming out at the floor (#428). Only the drawn alpha is affected — touch targets are sized
 *  and hit-tested independently, so invisible controls still respond. */
private fun legibleAlpha(opacity: Float, floor: Float): Float =
    opacity.coerceIn(floor, 1f) * (opacity / floor).coerceIn(0f, 1f)

/** Nether-style ⏸: two rounded bars on a soft dark disc. Everything scales off the widget's own
 *  size so resizing it in the editor keeps the proportions. Deliberately low-alpha — it shares the
 *  top-right corner with the performance OSD and shouldn't compete with it. */
@Composable
private fun PauseGlyph(sizeDp: Float, opacity: Float) {
    val a = opacity.coerceIn(0.20f, 1f)
    // Scales the floors below to 0 as opacity approaches 0 so a deliberate 0% hides the glyph
    // entirely (#428). At >= 0.20 this is 1f, leaving the tuned appearance untouched.
    val fade = (opacity / 0.20f).coerceIn(0f, 1f)
    val disc = (sizeDp * 0.66f).dp
    val barW = (sizeDp * 0.095f).dp
    val barH = (sizeDp * 0.34f).dp
    // Floors on both alphas: this is a system affordance, not a gameplay button, so it must stay
    // legible at the low pad opacities people run (0.55 default previously left it ~0.50/0.15 —
    // "barely noticeable"). It still tracks opacity above the floor for anyone who turns it up.
    Box(
        modifier = Modifier
            .size(disc)
            .clip(CircleShape)
            .background(Color.Black.copy(alpha = (0.55f * a).coerceIn(0.32f, 0.60f) * fade)),
        contentAlignment = Alignment.Center,
    ) {
        Row(horizontalArrangement = Arrangement.spacedBy(barW)) {
            repeat(2) {
                Box(
                    Modifier
                        .size(barW, barH)
                        .background(
                            Color.White.copy(alpha = (0.95f * a).coerceIn(0.72f, 1.0f) * fade),
                            RoundedCornerShape(barW / 2),
                        )
                )
            }
        }
    }
}

/** On-screen fast-forward (Turbo) toggle. Edit mode renders an outlined "▶▶" box
 *  so it can be dragged/resized like any widget; in play mode a tap calls
 *  MainActivityRuntime.toggleFastForward() — the same action as the FAST_FORWARD_TOGGLE hotkey.
 *  Opt-in (disabled in the default layout). */
@Composable
private fun FastForwardWidget(cfg: TouchButtonCfg, edit: Boolean) {
    if (edit) {
        Box(
            modifier = Modifier.fillMaxSize().editGestures(cfg),
            contentAlignment = Alignment.Center,
        ) {
            EditAdornment(cfg.id)
            Text("▶▶", color = Color.White.copy(alpha = 0.75f), fontSize = 18.sp, fontWeight = FontWeight.Bold)
        }
    } else {
        val opacity = TouchControls.opacity.floatValue
        Box(
            modifier = Modifier
                .fillMaxSize()
                .clip(CircleShape)
                .background(Color.Black.copy(alpha = 0.30f * opacity))
                .pointerInput(cfg.id) {
                    detectTapGestures(
                        onPress = { TouchControls.noteTouchInteraction() },
                        onTap = { MainActivityRuntime.instance?.toggleFastForward() },
                    )
                },
            contentAlignment = Alignment.Center,
        ) {
            Text(
                "▶▶",
                color = Color.White.copy(alpha = legibleAlpha(opacity, 0.35f)),
                fontSize = 18.sp,
                fontWeight = FontWeight.Bold,
            )
        }
    }
}

/** Press gesture that fires a SET of pad keycodes at once (down on press, up on
 *  release) — the macro/combo dispatch. Mirrors pressGestures but multi-keycode. */
private fun Modifier.macroPressGestures(macroId: TouchButtonId) =
    pointerInput(macroId) {
        awaitPointerEventScope {
            while (true) {
                val ev = awaitPointerEvent()
                val change = ev.changes.firstOrNull() ?: continue
                if (!change.pressed) continue
                // Through fireMacro rather than pressing the buttons here, so the
                // on-screen macro honours its Frequency (turbo) exactly like a physical
                // trigger does — one implementation, two call sites.
                TouchControls.fireMacro(macroId, "touch", true) { code, pressed, owner, range ->
                    sendDigital(code, pressed, owner, range)
                }
                // Held = in use, for the auto-hide timer (see TouchControls.activeHolds).
                TouchControls.beginTouchHold()
                try {
                    while (true) {
                        val next = awaitPointerEvent()
                        val nc = next.changes.firstOrNull { it.id == change.id }
                        if (nc == null || !nc.pressed) break
                    }
                } finally {
                    // Also when the widget goes away mid-press, or the macro's buttons stay held.
                    TouchControls.endTouchHold()
                    TouchControls.fireMacro(macroId, "touch", false) { code, pressed, owner, range ->
                        sendDigital(code, pressed, owner, range)
                    }
                }
            }
        }
    }

/** Macro / combo button. Edit mode renders an outlined "M#" box; in play mode a
 *  press fires every pad button configured for this macro (TouchControls.macroButtons)
 *  and releases them on lift. Opt-in (disabled in the default layout); configure the
 *  button set in Pad settings → Touch Macros. An unconfigured macro is a no-op. */
@Composable
private fun MacroWidget(cfg: TouchButtonCfg, edit: Boolean, inputEnabled: Boolean = true) {
    if (edit) {
        Box(
            modifier = Modifier.fillMaxSize().editGestures(cfg),
            contentAlignment = Alignment.Center,
        ) {
            EditAdornment(cfg.id)
            Text(cfg.id.label, color = Color.White.copy(alpha = 0.75f), fontSize = 16.sp, fontWeight = FontWeight.Bold)
        }
    } else {
        val opacity = TouchControls.opacity.floatValue
        // A skin can replace the M1-M4 label with its own artwork. Adding the skin KEY and the
        // skinKeyFor mapping was not enough on its own: this widget drew a Text and never consulted
        // skinPainter at all, so a pack shipping ic_controller_macro1_button.png was parsed,
        // stored, and then silently never drawn. Reported by Duda, who had analog_base working and
        // reasonably assumed the macro name was wrong.
        val skin = skinPainter(skinKeyFor(cfg.id))
        // Lit while the macro fires, the blue P½ uses, so a press shows (#765): a macro gave no
        // sign at all, even though its buttons were going down.
        val pressed = TouchControls.macroPressed.containsValue(cfg.id)
        Box(
            modifier = Modifier
                .fillMaxSize()
                // No dark circle behind custom art — the pack draws its own shape, and the backing
                // would show as a disc behind a square button.
                .then(
                    if (skin == null) Modifier.clip(CircleShape).background(
                        if (pressed) Color(0xFF3A6EA5).copy(alpha = opacity) else Color.Black.copy(alpha = 0.30f * opacity)
                    ) else Modifier
                )
                // Multi-touch on: UnifiedTouchLayer fires the macro, so a finger can glide on and off.
                .then(if (inputEnabled) Modifier.macroPressGestures(cfg.id) else Modifier),
            contentAlignment = Alignment.Center,
        ) {
            if (skin != null) {
                Image(
                    painter = skin,
                    contentDescription = cfg.id.label,
                    contentScale = ContentScale.Fit,
                    alpha = opacity,
                    modifier = Modifier.fillMaxSize(),
                )
                // Custom art keeps its own look, with the same blue laid over it while pressed.
                if (pressed) Box(
                    Modifier.fillMaxSize().clip(CircleShape).background(Color(0xFF3A6EA5).copy(alpha = 0.45f * opacity))
                )
            } else {
                Text(
                    cfg.id.label,
                    color = Color.White.copy(alpha = legibleAlpha(opacity, 0.35f)),
                    fontSize = 16.sp,
                    fontWeight = FontWeight.Bold,
                )
            }
        }
    }
}

/** On-screen Save-State / Load-State button. Edit mode renders an outlined "SAVE"/"LOAD" box;
 *  in play mode a quick TAP saves/loads the current slot directly (no menu — native shows an OSD
 *  confirmation), and a LONG-PRESS opens the slot picker to choose a slot. Opt-in (disabled in the
 *  default layout). */
@Composable
private fun StateActionWidget(cfg: TouchButtonCfg, edit: Boolean) {
    val label = when (cfg.id) {
        TouchButtonId.SAVE_STATE -> str("touch.stateAction.save")
        TouchButtonId.LOAD_STATE -> str("touch.stateAction.load")
        else -> str("touch.stateAction.screenshot")
    }
    if (edit) {
        Box(
            modifier = Modifier.fillMaxSize().editGestures(cfg),
            contentAlignment = Alignment.Center,
        ) {
            EditAdornment(cfg.id)
            Text(label, color = Color.White.copy(alpha = 0.75f), fontSize = 12.sp, fontWeight = FontWeight.Bold)
        }
    } else {
        val opacity = TouchControls.opacity.floatValue
        Box(
            modifier = Modifier
                .fillMaxSize()
                .clip(CircleShape)
                .background(Color.Black.copy(alpha = 0.30f * opacity))
                .pointerInput(cfg.id) {
                    detectTapGestures(
                        onPress = { TouchControls.noteTouchInteraction() },
                        // Quick TAP = save/load the current slot directly (native shows an OSD
                        // confirmation). LONG-PRESS = open the slot picker to choose a slot.
                        onTap = {
                            when (cfg.id) {
                                TouchButtonId.SAVE_STATE -> MainActivityRuntime.instance?.saveState()
                                TouchButtonId.LOAD_STATE -> MainActivityRuntime.instance?.loadState()
                                else -> MainActivityRuntime.instance?.applicationContext?.let {
                                    com.armsx2.Screenshots.capture(it)
                                }
                            }
                        },
                        onLongPress = {
                            // Screenshot has no slots, so nothing to pick.
                            when (cfg.id) {
                                TouchButtonId.SAVE_STATE -> InGameOverlay.openSaveStatePicker()
                                TouchButtonId.LOAD_STATE -> InGameOverlay.openLoadStatePicker()
                                else -> Unit
                            }
                        },
                    )
                },
            contentAlignment = Alignment.Center,
        ) {
            Text(
                label,
                color = Color.White.copy(alpha = legibleAlpha(opacity, 0.35f)),
                fontSize = 12.sp,
                fontWeight = FontWeight.Bold,
            )
        }
    }
}

/**
 * One of the GunCon 2's own buttons (A, B, C, Start, Select, Recalibrate). A layout widget like any
 * other, so the editor moves, resizes and hides it. Above the aim layer, so pressing one is a button
 * press rather than a shot at that part of the screen. Held for as long as the finger stays down,
 * even after it slides off, and let go if the controls disappear mid-press.
 *
 * Cal is the exception: it presses nothing itself. The calibration shot has to land on the game's
 * target, and a finger on this button is not there, so a tap ARMS it (lit up) and the next touch on
 * the screen fires it (Lightgun.calibrationShot). A second tap stands it down.
 */
@Composable
private fun GunButtonWidget(cfg: TouchButtonCfg, edit: Boolean) {
    val label = cfg.id.label.removePrefix("Gun ")
    if (edit) {
        Box(
            modifier = Modifier.fillMaxSize().editGestures(cfg),
            contentAlignment = Alignment.Center,
        ) {
            EditAdornment(cfg.id)
            Text(label, color = Color.White.copy(alpha = 0.75f), fontSize = 12.sp, fontWeight = FontWeight.Bold)
        }
        return
    }
    val opacity = TouchControls.opacity.floatValue
    val bind = gunBind(cfg.id)
    val isCal = cfg.id == TouchButtonId.GUN_CAL
    val armed = isCal && Lightgun.calibrateNext.value
    // Lit strongly enough to read at a low controls opacity: an armed Cal changes what the next
    // touch does, so it must not be missed.
    val armedAlpha = maxOf(opacity, 0.6f)
    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(
                if (armed) Color.White.copy(alpha = 0.40f * armedAlpha) else Color.Black.copy(alpha = 0.30f * opacity),
                CircleShape,
            )
            .border(
                if (armed) 2.dp else 1.dp,
                Color.White.copy(alpha = if (armed) 0.95f * armedAlpha else 0.45f * opacity),
                CircleShape,
            )
            .pointerInput(cfg.id) {
                awaitEachGesture {
                    val down = awaitFirstDown(requireUnconsumed = false)
                    down.consume()
                    if (isCal) {
                        Lightgun.calibrateNext.value = !Lightgun.calibrateNext.value
                        TouchControls.noteTouchInteraction()
                        // Keep the rest of this finger off everything else.
                        while (true) {
                            val ch = awaitPointerEvent().changes.firstOrNull { it.id == down.id }
                            ch?.consume()
                            if (ch == null || !ch.pressed) break
                        }
                        return@awaitEachGesture
                    }
                    Lightgun.button(bind, true)
                    TouchControls.beginTouchHold()
                    TouchControls.noteTouchInteraction()
                    try {
                        while (true) {
                            val ch = awaitPointerEvent().changes.firstOrNull { it.id == down.id }
                            ch?.consume()
                            if (ch == null || !ch.pressed) break
                        }
                    } finally {
                        Lightgun.button(bind, false)
                        TouchControls.endTouchHold()
                    }
                }
            },
        contentAlignment = Alignment.Center,
    ) {
        Text(
            label,
            color = if (armed) Color.Black.copy(alpha = 0.85f) else Color.White.copy(alpha = legibleAlpha(opacity, 0.35f)),
            fontSize = if (label.length > 3) 11.sp else 15.sp,
            fontWeight = FontWeight.Bold,
        )
    }
}

/* -------------------------------------------------------------------- */
/*  DPad widget — single 4-way pad emitting up/down/left/right          */
/* -------------------------------------------------------------------- */

@Composable
private fun DpadWidget(
    cfg: TouchButtonCfg,
    edit: Boolean,
    inputEnabled: Boolean = true,
    forced: DpadState? = null,
) {
    val active = remember(cfg.id) { mutableStateOf(DpadState()) }
    // What the arms draw: the multi-touch layer's directions when it drives the pad, else ours.
    val shown = forced ?: active.value
    val opacity = TouchControls.opacity.floatValue

    val pressMod: Modifier = if (edit) {
        Modifier.editGestures(cfg)
    } else if (!inputEnabled) {
        // Multi-touch on: UnifiedTouchLayer drives the D-pad, so a thumb can glide on and off it.
        Modifier
    } else {
        Modifier.pointerInput(cfg.id) {
            awaitPointerEventScope {
                // A thumb on the D-pad is the controls in use, for as long as it stays down: the
                // D-pad never told the auto-hide timer anything, so moving with it for longer than
                // the timeout hid the controls under the thumb (see TouchControls.activeHolds).
                var holding = false
                try {
                    while (true) {
                        val ev = awaitPointerEvent()
                        val change = ev.changes.firstOrNull() ?: continue
                        if (!change.pressed) {
                            if (active.value.any()) {
                                releaseDpad(active.value)
                                active.value = DpadState()
                            }
                            if (holding) {
                                holding = false
                                TouchControls.endTouchHold()
                            }
                            continue
                        }
                        if (!holding) {
                            holding = true
                            TouchControls.beginTouchHold()
                        }
                        val pos = change.position
                        val cx = size.width / 2f
                        val cy = size.height / 2f
                        val target = dpadStateAt(pos.x - cx, pos.y - cy, min(cx, cy))
                        if (target != active.value) {
                            applyDpadDiff(active.value, target)
                            active.value = target
                        }
                    }
                } finally {
                    if (holding) TouchControls.endTouchHold()
                    // Removed mid-press (the controls hiding, the pause menu): let go of the
                    // direction too, or the game kept it held.
                    if (active.value.any()) {
                        releaseDpad(active.value)
                        active.value = DpadState()
                    }
                }
            }
        }
    }

    // Up / Left / Right ship as bundled sprites — each is the arm of
    // the DPad pointing inward to the center. Down reuses the up sprite
    // rotated 180° (so the asset author only had to ship 3 arms).
    // Each arm fills ~half the DPad's width or height and aligns to its
    // edge so the four arms compose into a + shape.
    // Aspect ratios from the tight-cropped sprite dimensions (see
    // crop_labels.py). All sprites are now tight-cropped so the
    // arm-to-canvas ratio is consistent across U/D/L/R — without this
    // the un-labelled up sprite rendered ~half size next to its
    // label-stripped L/R siblings.
    val upRatio    = 45f / 52f
    val lrRatio    = 53f / 44f
    // D-pad key spacing (NetherSX2-style): each arm normally fills half the pad and meets
    // at center; subtracting the gap pulls it back toward its edge, opening a middle gap so
    // the four directions read as spaced-apart keys. Clamped so an arm never vanishes.
    val dpadGap = TouchControls.dpadSpacing.floatValue.coerceIn(0f, 0.35f)
    val armFill = 0.5f - dpadGap
    Box(
        modifier = Modifier.fillMaxSize().then(pressMod),
    ) {
        // Custom-skin arm overrides (null = built-in). Computed once and reused for
        // the painter and to drop the built-in down-arm 180° rotation — a skin's
        // "down" image is already oriented correctly.
        val skUp = skinPainter("up")
        val skDown = skinPainter("down")
        val skLeft = skinPainter("left")
        val skRight = skinPainter("right")
        // Only the UP arm needs a nudge — the tight crop trimmed some
        // AA off the outer flat edge so without this it reads "pushed
        // inwards" toward the center. The down arm uses the same
        // sprite rotated 180° and sat correctly already.
        Image(
            painter = skUp ?: painterResource(
                if (shown.up) R.drawable.pad_dpad_up_pressed else R.drawable.pad_dpad_up
            ),
            contentDescription = str("touch.dpad.up.description"),
            contentScale = ContentScale.Fit,
            alpha = opacity,
            modifier = Modifier
                .align(Alignment.TopCenter)
                .offset(y = (-4).dp)
                .fillMaxHeight(armFill)
                .aspectRatio(upRatio),
        )
        Image(
            painter = skDown ?: painterResource(
                if (shown.down) R.drawable.pad_dpad_up_pressed else R.drawable.pad_dpad_up
            ),
            contentDescription = str("touch.dpad.down.description"),
            contentScale = ContentScale.Fit,
            alpha = opacity,
            modifier = Modifier
                .align(Alignment.BottomCenter)
                .fillMaxHeight(armFill)
                .aspectRatio(upRatio)
                .rotate(if (skDown != null) 0f else 180f),
        )
        Image(
            painter = skLeft ?: painterResource(
                if (shown.left) R.drawable.pad_dpad_left_pressed else R.drawable.pad_dpad_left
            ),
            contentDescription = str("touch.dpad.left.description"),
            contentScale = ContentScale.Fit,
            alpha = opacity,
            modifier = Modifier
                .align(Alignment.CenterStart)
                .fillMaxWidth(armFill)
                .aspectRatio(lrRatio),
        )
        Image(
            painter = skRight ?: painterResource(
                if (shown.right) R.drawable.pad_dpad_right_pressed else R.drawable.pad_dpad_right
            ),
            contentDescription = str("touch.dpad.right.description"),
            contentScale = ContentScale.Fit,
            alpha = opacity,
            modifier = Modifier
                .align(Alignment.CenterEnd)
                .fillMaxWidth(armFill)
                .aspectRatio(lrRatio),
        )
        if (edit) EditAdornment(cfg.id)
    }
}

private data class DpadState(
    val up: Boolean = false,
    val down: Boolean = false,
    val left: Boolean = false,
    val right: Boolean = false,
) {
    fun any() = up || down || left || right
    infix fun or(o: DpadState) = DpadState(up || o.up, down || o.down, left || o.left, right || o.right)
    infix fun and(o: DpadState) = DpadState(up && o.up, down && o.down, left && o.left, right && o.right)
}

/**
 * The directions a touch at ([dx], [dy]) from the D-pad's centre presses, for a pad whose half
 * side is [half]. One copy, for DpadWidget and for the multi-touch layer when it drives the pad.
 *
 * Dead-center grows with the key spacing so the empty middle gap between the spread-apart arms
 * registers nothing (a small base gap is always present to avoid center-jitter at spacing 0).
 * 8-way with cardinal-biased sectors: the minor axis only fires when its magnitude is at least
 * `diagBias` of the major axis. With diagBias=0.55 that's an angle within ~29° of 45° — a ~58°
 * wedge around each diagonal; everything outside snaps to the dominant cardinal so a
 * slightly-angled press doesn't fire two axes by accident.
 */
private fun dpadStateAt(dx: Float, dy: Float, half: Float): DpadState {
    val deadR = half * (0.08f + TouchControls.dpadSpacing.floatValue)
    if (hypot(dx, dy) < deadR) return DpadState()
    val absDx = abs(dx)
    val absDy = abs(dy)
    val diagBias = 0.55f
    val keepX = absDx >= absDy * diagBias
    val keepY = absDy >= absDx * diagBias
    return DpadState(
        up    = keepY && dy < 0f,
        down  = keepY && dy > 0f,
        left  = keepX && dx < 0f,
        right = keepX && dx > 0f,
    )
}

private fun applyDpadDiff(prev: DpadState, next: DpadState) {
    if (prev.up    != next.up)    sendDigital(19, next.up)
    if (prev.down  != next.down)  sendDigital(20, next.down)
    if (prev.left  != next.left)  sendDigital(21, next.left)
    if (prev.right != next.right) sendDigital(22, next.right)
}

private fun releaseDpad(state: DpadState) {
    if (state.up)    sendDigital(19, false)
    if (state.down)  sendDigital(20, false)
    if (state.left)  sendDigital(21, false)
    if (state.right) sendDigital(22, false)
}

/* -------------------------------------------------------------------- */
/*  Analog stick widget                                                  */
/* -------------------------------------------------------------------- */

@Composable
private fun StickWidget(cfg: TouchButtonCfg, edit: Boolean) {
    val thumb = remember(cfg.id) { mutableStateOf(Offset.Zero) }
    // Floating-stick state: captured touch-down origin (null = released) and the
    // visual shift of the ring + thumb from the widget center to that origin.
    val origin = remember(cfg.id) { mutableStateOf<Offset?>(null) }
    val baseShift = remember(cfg.id) { mutableStateOf(Offset.Zero) }
    val lastEmit = remember(cfg.id) { mutableStateOf(StickEmit()) }
    // Extra stick button (left stick): currently held? Drives both the emit and its visual.
    val extraHeld = remember(cfg.id) { mutableStateOf(false) }
    val opacity = TouchControls.opacity.floatValue
    val density = LocalDensity.current
    // Holds a tap's stick click down for STICK_TAP_HOLD_MS after the finger has already lifted.
    val clickScope = rememberCoroutineScope()

    // See MainActivityRuntime.dispatchGenericMotionEvent for the L / R axis mappings —
    // posCode / negCode per axis.
    val codes = when (cfg.id) {
        TouchButtonId.L_STICK -> StickCodes(xPos = 111, xNeg = 113, yPos = 112, yNeg = 110)
        else -> StickCodes(xPos = 121, xNeg = 123, yPos = 122, yNeg = 120)
    }

    val pressMod: Modifier = if (edit) {
        Modifier.editGestures(cfg)
    } else {
        Modifier.pointerInput(cfg.id) {
            val radiusPx = with(density) { (cfg.sizeDp / 2f).dp.toPx() }
            // Visual thumb caps inside the ring; force is normalized against the
            // same cap. Hoisted so the floating-origin clamp can reuse it.
            val capPx = radiusPx * 0.66f
            // How far a tap may wander from where it landed and still be a tap (TouchControls
            // .stickTapClick): 15% of the stick's reach, and never under the usual touch slop.
            val tapSlopPx = maxOf(with(density) { 8.dp.toPx() }, capPx * 0.15f)
            awaitPointerEventScope {
                // Lock the gesture onto the pointer that started it. Tracking
                // ev.changes.firstOrNull() instead would let a SECOND finger
                // landing in/lifting from the stick trigger a spurious recenter
                // or release mid-gesture (worse with the floating origin, which
                // would then re-capture at the surviving finger's position).
                var activeId: androidx.compose.ui.input.pointer.PointerId? = null
                // When the gesture began, where it landed, and the furthest it has been from there:
                // a short one that never left that spot is a tap (TouchControls.stickTapClick).
                // Measured from the landing point rather than the stick's centre, so a tap anywhere
                // on a fixed stick counts, not only one within a few pixels of its middle.
                var downAtMs = 0L
                var downAt = Offset.Zero
                var maxDrift = 0f
                // End the gesture: recentre, let go of the stick and the extra button, and stop
                // counting as a touch for the auto-hide timer.
                fun letGo() {
                    thumb.value = Offset.Zero
                    origin.value = null
                    baseShift.value = Offset.Zero
                    activeId = null
                    if (lastEmit.value.any()) {
                        releaseStick(codes, lastEmit.value)
                        lastEmit.value = StickEmit()
                    }
                    // Lifting off always drops this gesture's hold on the extra button.
                    if (extraHeld.value) {
                        extraHeld.value = false
                        if (TouchControls.noteAnalogExtraHold(false)) {
                            sendDigital(TouchControls.analogExtraKeycode.intValue, false, "stickExtra", null)
                        }
                    }
                    TouchControls.endTouchHold()
                }
                try {
                    while (true) {
                        val ev = awaitPointerEvent()
                        val tracked = if (activeId == null)
                            ev.changes.firstOrNull { it.pressed }
                        else
                            ev.changes.firstOrNull { it.id == activeId }
                        // Release: our tracked pointer lifted or is gone.
                        if (tracked == null || !tracked.pressed) {
                            if (activeId != null) {
                                val tapped = TouchControls.stickTapClick.value && maxDrift <= tapSlopPx &&
                                    android.os.SystemClock.uptimeMillis() - downAtMs <= STICK_TAP_MS
                                letGo()
                                if (tapped) clickStick(clickScope, cfg.id == TouchButtonId.L_STICK)
                            }
                            continue
                        }
                        // Start of gesture: lock onto this pointer's id. A thumb on the stick is the
                        // controls in use for as long as it stays down; the stick never told the
                        // auto-hide timer anything, so steering with it for longer than the timeout
                        // hid the controls mid-move (see TouchControls.activeHolds).
                        if (activeId == null) {
                            activeId = tracked.id
                            TouchControls.beginTouchHold()
                            downAtMs = android.os.SystemClock.uptimeMillis()
                            downAt = tracked.position
                            maxDrift = 0f
                        }
                        val drift = (tracked.position - downAt).getDistance()
                        if (drift > maxDrift) maxDrift = drift
                        val cxLocal = size.width / 2f
                        val cyLocal = size.height / 2f
                        // Floating stick: the FIRST touch-down point of a gesture becomes
                        // the origin (ring re-centers under the finger); fixed center when
                        // off. Snap-back on release is unchanged either way.
                        if (origin.value == null) {
                            if (TouchControls.floatingStick.value) {
                                // Clamp the captured origin so the cap circle (and the
                                // visible ring) stays fully within the widget, keeping
                                // full deflection reachable in every direction.
                                val hiX = (size.width - capPx).coerceAtLeast(capPx)
                                val hiY = (size.height - capPx).coerceAtLeast(capPx)
                                val ox = tracked.position.x.coerceIn(capPx, hiX)
                                val oy = tracked.position.y.coerceIn(capPx, hiY)
                                origin.value = Offset(ox, oy)
                                baseShift.value = Offset(ox - cxLocal, oy - cyLocal)
                            } else {
                                origin.value = Offset(cxLocal, cyLocal)
                                baseShift.value = Offset.Zero
                            }
                        }
                        val o = origin.value!!
                        val dx = tracked.position.x - o.x
                        val dy = tracked.position.y - o.y
                        // Full tilt at the chosen travel (TouchControls.stickTravelPercent of the
                        // cap); the thumb art is scaled to that, so it meets the ring's edge exactly
                        // at full tilt whatever the travel.
                        val travelPx = capPx * TouchControls.stickTravelPercent.intValue / 100f
                        val r = hypot(dx, dy)
                        val scale = if (r > travelPx) travelPx / r else 1f
                        var nx = (dx * scale / travelPx).coerceIn(-1f, 1f)
                        var ny = (dy * scale / travelPx).coerceIn(-1f, 1f)
                        thumb.value = Offset(nx * capPx, ny * capPx)
                        // Honor the per-stick axis correction (swap first, then inverts)
                        // exactly like the physical-pad path (MainActivityRuntime.dispatchStick) — the
                        // tester's "Right Stick Invert Y works on a gamepad but the touch
                        // stick is still upside-down".
                        val leftStick = cfg.id == TouchButtonId.L_STICK
                        if (ControllerMappings.stickSwapXY(leftStick)) { val t = nx; nx = ny; ny = t }
                        if (ControllerMappings.stickInvertX(leftStick)) nx = -nx
                        if (ControllerMappings.stickInvertY(leftStick)) ny = -ny
                        val emit = computeStickEmit(nx, ny, leftStick)
                        if (emit != lastEmit.value) {
                            applyStickDiff(codes, lastEmit.value, emit)
                            lastEmit.value = emit
                        }
                        // Extra stick button (left stick only): a circular zone directly ABOVE the
                        // stick. Hit-tested HERE, inside the stick's own gesture, which is the whole
                        // point — the pointer is locked to this handler, so a finger that glides up
                        // out of the stick still reports here and can latch the button. Deflection
                        // keeps being emitted above, so "run forward + sprint" is one thumb motion.
                        if (leftStick) {
                            // ★ The zone is the extra button widget's OWN circle, wherever the user
                            // dragged it — one position, one source of truth, so what you see is what
                            // you can glide onto. tracked.position is in the STICK's local space and
                            // the button is a sibling widget, so lift it to overlay coordinates first.
                            val circle = extraButtonCircle()
                            val dims = OverlayDims.last
                            val inZone = circle != null && dims != null && run {
                                val (c, r) = circle
                                // This widget's own top-left in overlay space: the layout anchors on
                                // the widget CENTRE (see the placement loop), hence the half-size.
                                val absX = dims.widthPx * cfg.xFrac - size.width / 2f + tracked.position.x
                                val absY = dims.heightPx * cfg.yFrac - size.height / 2f + tracked.position.y
                                val zdx = absX - c.x
                                val zdy = absY - c.y
                                (zdx * zdx + zdy * zdy) <= r * r
                            }
                            if (inZone != extraHeld.value) {
                                extraHeld.value = inZone
                                if (TouchControls.noteAnalogExtraHold(inZone)) {
                                    sendDigital(TouchControls.analogExtraKeycode.intValue, inZone, "stickExtra", null)
                                }
                            }
                        }
                    }
                } finally {
                    // Removed mid-move (the controls hiding, the pause menu): without this the
                    // stick stayed deflected in the game and the character kept walking.
                    if (activeId != null) letGo()
                }
            }
        }
    }

    // Textured base + thumb. The base PNG paints the static ring; the
    // thumb is `pad_thumb` — a textured circle moved by the user's
    // finger. The L3 / R3 stick-CLICK action is a separate button id
    // (see TouchButtonId.L3 / R3), not the stick widget itself, so the
    // thumb sprite has no pressed variant.
    // Outer Box is NOT clipped, so when the finger is past the cap the
    // thumb can render OVER the ring.
    Box(
        modifier = Modifier.fillMaxSize().then(pressMod),
    ) {
        // Which stick this is, so a skin can draw the two differently (an "L"/"R" marking
        // is the usual reason). Fallback chain per image: this side's art -> the pack's
        // single shared art -> the built-in drawable. That keeps older one-image packs
        // rendering exactly as before while packs that ship both sides stop showing the
        // same art under both sticks.
        val stickSide = if (cfg.id == TouchButtonId.L_STICK) "left" else "right"
        Image(
            painter = skinPainter("analog_base_$stickSide") ?: skinPainter("analog_base")
                ?: painterResource(R.drawable.pad_stick_base),
            contentDescription = cfg.id.label + " base",
            contentScale = ContentScale.Fit,
            alpha = opacity,
            modifier = Modifier
                .fillMaxSize()
                .stickShift { baseShift.value },
        )
        val thumbSizeDp = cfg.sizeDp * 0.62f
        Image(
            painter = skinPainter("analog_stick_$stickSide") ?: skinPainter("analog_stick")
                ?: painterResource(R.drawable.pad_thumb),
            contentDescription = cfg.id.label + " thumb",
            contentScale = ContentScale.Fit,
            alpha = opacity,
            modifier = Modifier
                .align(Alignment.Center)
                .stickShift { baseShift.value + thumb.value }
                .size(thumbSizeDp.dp),
        )
        // The extra analog button is no longer drawn here — it is its own widget (AnalogExtraWidget)
        // placed by the layout, so it can be dragged in the editor. This gesture handler still
        // hit-tests it above, which is the part that has to live here: a finger locked onto the
        // stick keeps reporting to THIS handler after it glides off the stick, so no other
        // handler ever sees it.
        if (edit) EditAdornment(cfg.id)
    }
}

/** Moves this element by [px], in whole pixels as a layout offset would. [px] is read in the layer
 *  block and a translation is a property of the element's own render node, so a stick drag moves
 *  it without recomposing the widget or re-recording the window's display list on every event. */
private fun Modifier.stickShift(px: () -> Offset): Modifier = graphicsLayer {
    val shift = px()
    translationX = shift.x.roundToInt().toFloat()
    translationY = shift.y.roundToInt().toFloat()
}

/* -------------------------------------------------------------------- */
/*  Extra analog button (sprint / jump)                                  */
/* -------------------------------------------------------------------- */

/** The extra button that rides with the left stick. An ORDINARY widget: it is placed by the
 *  layout, so it drags and resizes in the touch editor exactly like the D-pad or a face button.
 *
 *  It used to be a satellite of the stick, positioned only by distance/angle sliders buried in Pad
 *  settings and invisible to the editor — the editor is where everyone goes to move a control, so
 *  in practice it could not be moved at all.
 *
 *  Two gestures can hold it: a direct press (here) and a thumb that glides up off the stick (in
 *  StickWidget, which hit-tests THIS widget's circle). Both go through
 *  TouchControls.noteAnalogExtraHold so a lift by one never releases the other's hold. */
@Composable
private fun AnalogExtraWidget(cfg: TouchButtonCfg, edit: Boolean) {
    val held = TouchControls.analogExtraHeld.value
    val opacity = TouchControls.opacity.floatValue
    val label = TouchControls.macroTargetFor(TouchControls.analogExtraKeycode.intValue)?.label ?: "?"
    val mod = Modifier
        .fillMaxSize()
        .let { m ->
            if (edit) m.editGestures(cfg)
            else m.pointerInput(cfg.id) {
                awaitPointerEventScope {
                    while (true) {
                        val ev = awaitPointerEvent()
                        val change = ev.changes.firstOrNull { it.pressed } ?: continue
                        if (TouchControls.noteAnalogExtraHold(true)) {
                            sendDigital(TouchControls.analogExtraKeycode.intValue, true, "stickExtra", null)
                        }
                        // Held = in use, for the auto-hide timer (see TouchControls.activeHolds).
                        TouchControls.beginTouchHold()
                        try {
                            while (true) {
                                val next = awaitPointerEvent()
                                val nc = next.changes.firstOrNull { it.id == change.id }
                                if (nc == null || !nc.pressed) break
                            }
                        } finally {
                            // Also when the widget goes away mid-press, or the button stays held.
                            TouchControls.endTouchHold()
                            if (TouchControls.noteAnalogExtraHold(false)) {
                                sendDigital(TouchControls.analogExtraKeycode.intValue, false, "stickExtra", null)
                            }
                        }
                    }
                }
            }
        }
    Box(modifier = mod, contentAlignment = Alignment.Center) {
        Box(
            Modifier
                .fillMaxSize()
                .clip(CircleShape)
                .background(Color.Black.copy(alpha = (if (held) 0.55f else 0.30f) * opacity))
                .border(
                    1.dp,
                    Color.White.copy(alpha = (if (held) 0.85f else 0.35f) * opacity),
                    CircleShape,
                ),
            contentAlignment = Alignment.Center,
        ) {
            Text(
                label,
                color = Color.White.copy(alpha = legibleAlpha(opacity, 0.35f)),
                fontSize = 13.sp,
                fontWeight = FontWeight.Bold,
            )
        }
        if (edit) EditAdornment(cfg.id)
    }
}

/** The extra button's circle in SCREEN pixels, or null when it is off / the overlay has not been
 *  measured yet. The stick's glide hit test needs it in absolute coordinates because the finger it
 *  is tracking is reported in the STICK's local space — the two widgets are siblings, so the only
 *  common frame is the overlay. Anchor is the widget centre (see the placement loop). */
private fun extraButtonCircle(): Pair<Offset, Float>? {
    if (!TouchControls.analogExtraEnabled.value) return null
    val dims = OverlayDims.last ?: return null
    val cfg = TouchControls.activeLayout.value.buttons
        .firstOrNull { it.id == TouchButtonId.ANALOG_EXTRA } ?: return null
    return Offset(dims.widthPx * cfg.xFrac, dims.heightPx * cfg.yFrac) to
        (cfg.sizeDp / 2f * dims.density)
}

private data class StickCodes(val xPos: Int, val xNeg: Int, val yPos: Int, val yNeg: Int)

/** Longest press on a stick that can still be a tap (TouchControls.stickTapClick). */
private const val STICK_TAP_MS = 250L

/** How long a tap holds the stick click: several of a game's pad polls at 30 or 60 Hz. */
private const val STICK_TAP_HOLD_MS = 90L

/** Click the stick a tap landed on, L3 or R3, and let go of it again [STICK_TAP_HOLD_MS] later. */
private fun clickStick(scope: kotlinx.coroutines.CoroutineScope, left: Boolean) {
    val code = if (left) android.view.KeyEvent.KEYCODE_BUTTON_THUMBL else android.view.KeyEvent.KEYCODE_BUTTON_THUMBR
    scope.launch {
        val owner = "stickTap:${System.identityHashCode(this)}"
        try {
            sendDigital(code, true, owner, null)
            delay(STICK_TAP_HOLD_MS)
        } finally {
            sendDigital(code, false, owner, null)
        }
    }
}

private data class StickEmit(
    val xPos: Int = 0,
    val xNeg: Int = 0,
    val yPos: Int = 0,
    val yNeg: Int = 0,
) {
    fun any() = xPos != 0 || xNeg != 0 || yPos != 0 || yNeg != 0
}

/** Apply the user-configurable PER-STICK analog deadzone and re-normalize past it
 *  so the on-screen stick responds from low values without a jump — matching the
 *  physical-stick path (MainActivityRuntime.shapeStickMag). */
private fun shapeTouchAxis(m: Float, left: Boolean): Float {
    val dz = ControllerMappings.stickDeadzone(left)
    if (m <= dz) return 0f
    return (if (dz < 1f) (m - dz) / (1f - dz) else 0f).coerceIn(0f, 1f)
}

private fun computeStickEmit(nx: Float, ny: Float, left: Boolean): StickEmit {
    val scaleX = (shapeTouchAxis(abs(nx), left) * 32767f).toInt()
    val scaleY = (shapeTouchAxis(abs(ny), left) * 32767f).toInt()
    return StickEmit(
        xPos = if (nx > 0) scaleX else 0,
        xNeg = if (nx < 0) scaleX else 0,
        yPos = if (ny > 0) scaleY else 0,
        yNeg = if (ny < 0) scaleY else 0,
    )
}

private fun applyStickDiff(codes: StickCodes, prev: StickEmit, next: StickEmit) {
    if (prev.xPos != next.xPos) sendStickAxis(codes.xPos, next.xPos)
    if (prev.xNeg != next.xNeg) sendStickAxis(codes.xNeg, next.xNeg)
    if (prev.yPos != next.yPos) sendStickAxis(codes.yPos, next.yPos)
    if (prev.yNeg != next.yNeg) sendStickAxis(codes.yNeg, next.yNeg)
}

private fun releaseStick(codes: StickCodes, last: StickEmit) {
    if (last.xPos != 0) sendStickAxis(codes.xPos, 0)
    if (last.xNeg != 0) sendStickAxis(codes.xNeg, 0)
    if (last.yPos != 0) sendStickAxis(codes.yPos, 0)
    if (last.yNeg != 0) sendStickAxis(codes.yNeg, 0)
}

/** One stick half-axis (0..32767) to the player the touch controls play as (Player 1 unless set to
 *  2; see sendDigital), or to a friend's game as player 2 during remote play. */
private fun sendStickAxis(code: Int, value: Int) {
    val sink = remotePlayPadSink
    if (sink != null) sink(code, value, value > 0)
    else TouchControls.outputs.set("touchStick", TouchControls.playerPort, code, value > 0, value)
}

/* -------------------------------------------------------------------- */
/*  Full-half invisible analog sticks (RPCSX-style)                      */
/* -------------------------------------------------------------------- */

/** Per-finger state for [FullHalfStickLayer]: which half it owns, its floating origin, last emit. */
private class HalfStickTrack(val leftHalf: Boolean, val origin: Offset) {
    var last: StickEmit = StickEmit()
}

private val HalfStickLeftCodes = StickCodes(xPos = 111, xNeg = 113, yPos = 112, yNeg = 110)
private val HalfStickRightCodes = StickCodes(xPos = 121, xNeg = 123, yPos = 122, yNeg = 120)
private fun halfStickCodes(leftHalf: Boolean) = if (leftHalf) HalfStickLeftCodes else HalfStickRightCodes

/** Everything [HalfStickInputNode] decides with. A data class, so the node only starts over (and
 *  lets go of held sticks) when one of these really changes, the way a pointerInput key did. */
private data class HalfStickParams(
    val widthPx: Float,
    /** Every enabled non-stick widget's square. */
    val foreignRects: List<UnifiedRect>,
    /** The multi-touch buttons' hit circles, which reach past their squares. */
    val foreignCircles: List<UnifiedHit>,
    val keepLeft: Boolean,
    /** Deflection radius from the floating origin. */
    val capPx: Float,
) {
    fun inForeign(pos: Offset): Boolean =
        foreignRects.any { pos.x >= it.left && pos.x <= it.right && pos.y >= it.top && pos.y <= it.bottom } ||
            foreignCircles.any { it.contains(pos.x, pos.y) }
}

/** Invisible full-screen layer: the LEFT half drives the left analog, the RIGHT half the right one.
 *  Each finger is tracked independently (both halves work simultaneously) and drives its stick from
 *  its touch-down point (floating origin). A finger that lands on a button is left to the button,
 *  so every on-screen button keeps working (see [HalfStickInputNode] for how). Composed z-below
 *  the widgets and renders nothing. */
@Composable
private fun FullHalfStickLayer(
    layout: TouchLayout,
    widthPx: Float,
    heightPx: Float,
    faceMulti: Boolean,
    gunAttached: Boolean,
) {
    if (widthPx <= 0f || heightPx <= 0f) return
    val density = LocalDensity.current
    val tight = tightShoulderFactors()
    // Foreign regions: every enabled non-stick widget on screen (D-pad, face, shoulders, menu, L3/R3,
    // Pause, FF, macro, state, pressure; [extraShown]). A finger starting on one of these drives the
    // button, not a stick.
    val foreignRects = layout.buttons
        .filter { it.enabled && extraShown(it, gunAttached) && it.id.kind != TouchButtonId.Kind.STICK }
        .map { cfg ->
            val sizePx = with(density) { cfg.sizeDp.dp.toPx() }
            val cx = widthPx * cfg.xFrac
            val cy = heightPx * cfg.yFrac
            val halfH = sizePx * (tight[cfg.id] ?: 1f) / 2f
            UnifiedRect(cx - sizePx / 2f, cy - halfH, cx + sizePx / 2f, cy + halfH)
        }
    // With multi-touch on, a face/shoulder/menu button answers anywhere in its hit circle
    // (UnifiedTouchLayer), and the circle reaches past the square. Leave those to the button too,
    // or a thumb on the rim of Cross would move the right stick instead.
    val radius = TouchControls.multiTouchRadius.floatValue
    val foreignCircles = if (!faceMulti) emptyList() else layout.buttons
        .filter { it.enabled && isUnifiedKind(it.id.kind) && !it.tapToHold && it.id !in tight }
        .map { cfg ->
            val sizePx = with(density) { cfg.sizeDp.dp.toPx() }
            UnifiedHit(id = cfg.id, cx = widthPx * cfg.xFrac, cy = heightPx * cfg.yFrac, radius = sizePx * radius)
        }
    val params = HalfStickParams(
        widthPx = widthPx,
        foreignRects = foreignRects,
        foreignCircles = foreignCircles,
        // The on-screen left stick is kept, so the left half is not a stick: leave it alone.
        keepLeft = TouchControls.fullHalfKeepLeftStick.value,
        // A comfortable thumb reach gives full tilt.
        capPx = with(density) { 100.dp.toPx() },
    )
    Box(Modifier.fillMaxSize().then(HalfStickInputElement(params)))
}

/**
 * Touch handling for [FullHalfStickLayer]: a node rather than a `pointerInput`, so it can share.
 *
 * This layer and [UnifiedTouchLayer] (every face, shoulder and Start/Select button while
 * multi-touch is on) both cover the whole screen, and Compose gives a touch to only ONE of two
 * overlapping siblings unless the upper one says otherwise. This one is the upper one, so with
 * Half-Screen Sticks on it took every touch and those buttons never saw a press. The D-pad and a
 * kept left stick still worked only because they have their own handlers above both layers.
 *
 * So it shares ([sharePointerInputWithSiblings]) and decides who owns a finger first, in the
 * Initial pass, before any layer under it has looked. A finger it claims for a stick is consumed,
 * which the button layer reads at DOWN as someone else's. A finger on a button is neither claimed
 * nor consumed, and reaches the buttons as if this layer were not there.
 */
private class HalfStickInputElement(val params: HalfStickParams) : ModifierNodeElement<HalfStickInputNode>() {
    override fun create() = HalfStickInputNode(params)
    override fun update(node: HalfStickInputNode) = node.update(params)
    override fun equals(other: Any?) = other is HalfStickInputElement && other.params == params
    override fun hashCode() = params.hashCode()
}

private class HalfStickInputNode(private var params: HalfStickParams) : Modifier.Node(), PointerInputModifierNode {
    private val tracks = HashMap<PointerId, HalfStickTrack>()

    fun update(next: HalfStickParams) {
        if (next == params) return
        // What a pointerInput key change did: let go of whatever is held and start over.
        releaseAll()
        params = next
    }

    override fun sharePointerInputWithSiblings() = true

    override fun onPointerEvent(pointerEvent: PointerEvent, pass: PointerEventPass, bounds: IntSize) {
        if (pass != PointerEventPass.Initial) return
        val p = params
        for (ch in pointerEvent.changes) {
            if (ch.changedToDownIgnoreConsumed()) {
                // Claim this finger for a stick unless something already took the DOWN or it
                // landed on a button. Which screen half decides which stick.
                val leftHalf = ch.position.x < p.widthPx / 2f
                if (!ch.isConsumed && !p.inForeign(ch.position) && !(p.keepLeft && leftHalf)) {
                    tracks[ch.id] = HalfStickTrack(leftHalf, ch.position)
                    // A thumb on a stick is the controls in use, for as long as it stays down.
                    // Without it a timed auto-hide hid the controls mid-move, and this layer went
                    // with them (see TouchControls.activeHolds).
                    TouchControls.beginTouchHold()
                }
            }
            val t = tracks[ch.id] ?: continue
            // Ours, so nothing under this layer may act on it: a stick thumb sliding across Cross
            // must not press it.
            ch.consume()
            if (!ch.pressed) {
                tracks.remove(ch.id)
                if (t.last.any()) releaseStick(halfStickCodes(t.leftHalf), t.last)
                TouchControls.endTouchHold()
                continue
            }
            val leftStick = t.leftHalf
            val dx = ch.position.x - t.origin.x
            val dy = ch.position.y - t.origin.y
            // Full tilt at the chosen travel, as on the on-screen sticks.
            val travelPx = p.capPx * TouchControls.stickTravelPercent.intValue / 100f
            val r = hypot(dx, dy)
            val scale = if (r > travelPx) travelPx / r else 1f
            var nx = ((dx * scale) / travelPx).coerceIn(-1f, 1f)
            var ny = ((dy * scale) / travelPx).coerceIn(-1f, 1f)
            if (ControllerMappings.stickSwapXY(leftStick)) { val tmp = nx; nx = ny; ny = tmp }
            if (ControllerMappings.stickInvertX(leftStick)) nx = -nx
            if (ControllerMappings.stickInvertY(leftStick)) ny = -ny
            val emit = computeStickEmit(nx, ny, leftStick)
            if (emit != t.last) {
                applyStickDiff(halfStickCodes(leftStick), t.last, emit)
                t.last = emit
            }
        }
    }

    // Zero every held axis on cancel/dispose so nothing sticks on.
    override fun onCancelPointerInput() = releaseAll()

    override fun onDetach() = releaseAll()

    private fun releaseAll() {
        tracks.values.forEach { t ->
            if (t.last.any()) releaseStick(halfStickCodes(t.leftHalf), t.last)
            TouchControls.endTouchHold()
        }
        tracks.clear()
    }
}

/* -------------------------------------------------------------------- */
/*  Gesture helpers                                                      */
/* -------------------------------------------------------------------- */

private fun sendDigital(keycode: Int, pressed: Boolean) = sendDigital(keycode, pressed, "touch", null)

private fun sendDigital(keycode: Int, pressed: Boolean, owner: String, range: Int?) {
    remotePlayPadSink?.let { sink ->
        // Remote play: a full press to player 2 (the stream carries no pressure), and none of the
        // local pressure bookkeeping, which belongs to a game on this device.
        sink(keycode, if (pressed) 255 else 0, pressed)
        if (pressed && TouchControls.touchHaptics.value) NativeApp.touchHaptic()
        return
    }
    TouchControls.outputs.set(owner, TouchControls.playerPort, keycode, pressed, range)
    // Touch haptics (#247): a short vibration tick when a button goes DOWN. Press-only
    // (release stays silent); gated by the Touch Haptics setting (default on).
    if (pressed && TouchControls.touchHaptics.value) NativeApp.touchHaptic()
}

/** Buttons covered by the unified multi-touch hit-test layer: face diamond +
 *  shoulders + menu digital buttons (Start / Select / L3 / R3). These are the
 *  glide-eligible digital kinds the single UnifiedTouchLayer owns; when it's on,
 *  the visual widgets for these go render-only and read their pressed state from
 *  the layer's published unifiedPressed set. */
private fun isMultiTouchKind(kind: TouchButtonId.Kind): Boolean =
    kind == TouchButtonId.Kind.FACE ||
    kind == TouchButtonId.Kind.SHOULDER ||
    kind == TouchButtonId.Kind.MENU

/** Macros and P½ (#765). With multi-touch on they are the layer's as well, so a finger can start
 *  on one and glide off it, not only glide onto it: their widgets go render-only like the buttons'. */
private fun isGlideTargetKind(kind: TouchButtonId.Kind): Boolean =
    kind == TouchButtonId.Kind.MACRO || kind == TouchButtonId.Kind.PRESSURE

/** Everything [UnifiedTouchLayer] owns while multi-touch is on. */
private fun isUnifiedKind(kind: TouchButtonId.Kind): Boolean =
    isMultiTouchKind(kind) || isGlideTargetKind(kind)

/**
 * Whether a widget that every layout carries is on screen: the GunCon 2's buttons only while a gun
 * is attached, the extra analog button only while its Pad-settings toggle is on (the layout entry
 * only says where it sits and how big it is, so the editor shows it whenever the toggle is on). Any
 * other widget: true, its own enabled flag decides. The widget loop and the touch layers all ask
 * this, so no layer keeps out of the square of a widget that is not on screen; that square would
 * be a dead spot under whatever the player put there.
 */
private fun extraShown(cfg: TouchButtonCfg, gunAttached: Boolean): Boolean = when {
    cfg.id.kind == TouchButtonId.Kind.GUN -> gunAttached
    cfg.id == TouchButtonId.ANALOG_EXTRA -> TouchControls.analogExtraEnabled.value
    else -> true
}

/** Press/release pointerInput for a single digital button. Emits the
 *  keycode on down, releases on up or pointer cancel.
 *
 *  Claims ONLY a finger that just went down on THIS button (changedToDown),
 *  never a pointer already held elsewhere — grabbing the analog stick's pointer
 *  via a blind firstOrNull() was the stick+button multi-touch bug (#244). Then
 *  follows that pointer by id until it lifts.
 *
 *  [tapToHold]: latch mode — a tap toggles the button held (stays pressed +
 *  visually down) until the next tap, instead of momentary press. Released on
 *  dispose so a latched button can't get stuck down in the emulator. */
private fun Modifier.pressGestures(
    keycode: Int,
    tapToHold: Boolean = false,
    turbo: Int = 0,
    onPressedChange: (Boolean) -> Unit,
) =
    pointerInput(keycode, tapToHold, turbo) {
        var latched = false
        // One place decides hold-vs-rapid-fire, so latch and momentary get turbo for free and
        // the two compose: with both on, a tap starts the autofire and the next tap stops it.
        fun emitPress(on: Boolean) {
            if (turbo > 0) TouchControls.fireTurboButton(keycode, "touch", on, turbo, ::sendDigital)
            else sendDigital(keycode, on)
        }
        try {
            awaitPointerEventScope {
                while (true) {
                    val ev = awaitPointerEvent()
                    val down: PointerInputChange =
                        ev.changes.firstOrNull { it.changedToDown() } ?: continue
                    val id = down.id
                    // Keep the controls awake while the user is actively tapping -- and for
                    // the whole hold, not just the press. Balanced in the finally below so a
                    // cancelled gesture cannot strand the count.
                    TouchControls.beginTouchHold()
                    try {
                    if (tapToHold) {
                        // Toggle the latch on this tap-down.
                        latched = !latched
                        onPressedChange(latched)
                        emitPress(latched)
                        // Consume this finger's lifetime so the same press can't
                        // re-toggle; ignore other pointers.
                        while (true) {
                            val next = awaitPointerEvent()
                            val nc = next.changes.firstOrNull { it.id == id }
                            if (nc == null || !nc.pressed) break
                        }
                    } else {
                        onPressedChange(true)
                        emitPress(true)
                        while (true) {
                            val next = awaitPointerEvent()
                            val nc = next.changes.firstOrNull { it.id == id }
                            if (nc == null || !nc.pressed) break
                        }
                        onPressedChange(false)
                        emitPress(false)
                    }
                    } finally {
                        TouchControls.endTouchHold()
                    }
                }
            }
        } finally {
            // Disposed/reconfigured mid-press → don't leave the key stuck down, and don't
            // leave a turbo toggling a button whose widget no longer exists. emitPress(false)
            // cancels the timer AND emits the up, so it is right for both cases.
            if (turbo > 0) emitPress(false)
            if (latched) {
                sendDigital(keycode, false)
                onPressedChange(false)
            }
        }
    }

/** Edit-mode gestures — tap selects the widget (so the toolbar can
 *  expose a size slider for it), pan moves, pinch resizes.
 *
 *  Two pointerInputs because Compose dispatches the same touch events
 *  to both: the onPress fires on initial pointer-down (used for
 *  selection), and detectTransformGestures fires on movement past
 *  touch-slop (used for pan/pinch). They cooperate cleanly — onPress
 *  doesn't consume, so the transform handler still sees the same
 *  events.
 *
 *  Note: the `pointerInput(cfg.id)` key never changes, so the captured
 *  `cfg` here is frozen at first composition and stays stale across
 *  drags. Always read live state from TouchControls inside the
 *  transform lambda. */
private fun Modifier.editGestures(cfg: TouchButtonCfg): Modifier =
    pointerInput(cfg.id, "press") {
        detectTapGestures(
            onPress = {
                TouchControls.selectedButton.value = cfg.id
                // Snap-to-grid commits on release: the transform handler below free-drags the raw
                // fraction (smooth), then on finger-up the centre anchor is rounded to the nearest
                // grid cross and persisted so the saved layout stays aligned. Read id, not the
                // stale captured cfg (see the note above about the frozen pointerInput key).
                val released = tryAwaitRelease()
                val overlay = OverlayDims.last
                if (released && TouchControls.gridSnap.value && overlay != null) {
                    val gridPx = overlay.widthPx / GRID_COLS
                    TouchControls.updateButton(cfg.id) { c ->
                        c.copy(
                            xFrac = snapFracToGrid(c.xFrac, overlay.widthPx, gridPx),
                            yFrac = snapFracToGrid(c.yFrac, overlay.heightPx, gridPx),
                        )
                    }
                }
            },
        )
    }.pointerInput(cfg.id) {
        detectTransformGestures(panZoomLock = false) { _, pan, zoom, _ ->
            val overlay = OverlayDims.last ?: return@detectTransformGestures
            TouchControls.updateButton(cfg.id) { current ->
                val newX = (current.xFrac + pan.x / overlay.widthPx).coerceIn(0.02f, 0.98f)
                val newY = (current.yFrac + pan.y / overlay.heightPx).coerceIn(0.02f, 0.98f)
                val newSize = (current.sizeDp * zoom).coerceIn(28f, 220f)
                current.copy(xFrac = newX, yFrac = newY, sizeDp = newSize)
            }
        }
    }

/** Round every widget's centre onto the grid, matching exactly what the editor was drawing.
 *
 *  A no-op when the grid is off or the overlay has never been measured -- in both cases the raw
 *  fractions ARE what was displayed, so there is nothing to reconcile. */
private fun snapLayoutToGrid() {
    if (!TouchControls.gridSnap.value) return
    val overlay = OverlayDims.last ?: return
    val gridPx = overlay.widthPx / GRID_COLS
    if (gridPx <= 0f) return
    // One pass over the layout rather than updateButton per id: updateButton rebuilds the whole
    // button list each call, so doing it ~25 times would be 25 list copies for one save.
    val current = TouchControls.activeLayout.value
    TouchControls.activeLayout.value = current.copy(
        buttons = current.buttons.map { c ->
            c.copy(
                xFrac = snapFracToGrid(c.xFrac, overlay.widthPx, gridPx),
                yFrac = snapFracToGrid(c.yFrac, overlay.heightPx, gridPx),
            )
        },
    )
}

private object OverlayDims {
    @Volatile var last: Dims? = null
    // density is carried alongside so non-composable code (the stick's glide hit test) can turn a
    // widget's sizeDp into pixels without reaching for a Context it does not have.
    data class Dims(val widthPx: Float, val heightPx: Float, val density: Float = 1f)
}

/** Editor snap-to-grid: the overlay width is divided into this many columns; rows use the same
 *  pixel pitch so cells are square and a widget's centre anchor lands on a grid cross. */
private const val GRID_COLS = 24f

/** Round a centre-anchor fraction to the nearest grid line. Works in pixel space so both axes
 *  share one square pitch, then converts back to a fraction (clamped to the same 0.02..0.98 the
 *  drag handler uses so a snapped widget can never leave the screen). */
private fun snapFracToGrid(frac: Float, dimPx: Float, gridPx: Float): Float {
    if (gridPx <= 0f || dimPx <= 0f) return frac
    val snappedPx = (frac * dimPx / gridPx).roundToInt() * gridPx
    return (snappedPx / dimPx).coerceIn(0.02f, 0.98f)
}

/* -------------------------------------------------------------------- */
/*  Edit-mode adornments + toolbar                                       */
/* -------------------------------------------------------------------- */

/** Outline drawn over every widget while in edit mode. Brighter +
 *  thicker for the currently-selected widget so the user can confirm
 *  which one the toolbar size slider operates on. */
@Composable
private fun DisabledMarker() {
    androidx.compose.foundation.Canvas(Modifier.fillMaxSize()) {
        val c = Color(0xFFFF5555)
        val sw = size.minDimension * 0.06f
        drawLine(c, Offset(size.width * 0.2f, size.height * 0.2f),
            Offset(size.width * 0.8f, size.height * 0.8f), strokeWidth = sw)
        drawLine(c, Offset(size.width * 0.8f, size.height * 0.2f),
            Offset(size.width * 0.2f, size.height * 0.8f), strokeWidth = sw)
    }
}

/** Edit-mode marker for a hidden (disabled) button — a red X so it can be found and
 *  re-enabled; in play mode the button isn't drawn at all (render-skip at the loop). */
@Composable
private fun EditAdornment(id: TouchButtonId? = null) {
    val isSelected = id != null && TouchControls.selectedButton.value == id
    val color = if (isSelected) Color(0xFFFFD33A) else Colors.pasx2_blue
    val width = if (isSelected) 3.dp else 2.dp
    Box(
        Modifier
            .fillMaxSize()
            .border(width, color, RoundedCornerShape(8.dp)),
    )
}

@Composable
private fun EditToolbar(modifier: Modifier = Modifier) {
    val resetRequested = remember { mutableStateOf(false) }
    if (resetRequested.value) {
        val running = MainActivityRuntime.eState.value == EmuState.RUNNING || MainActivityRuntime.eState.value == EmuState.PAUSED
        val scope = str(if (running) "touch.editor.scopeGame" else "touch.editor.scopeGlobal")
        com.armsx2.ui.common.ConfirmOverlay(
            title = str("action.reset"),
            message = str("controls.resetTouchConfirm").format(scope),
            onConfirm = { resetRequested.value = false; TouchControls.resetActiveToDefault() },
            onDismiss = { resetRequested.value = false },
            destructive = true,
            idPrefix = "touch-layout-reset",
        )
    }
    Column(
        modifier = modifier
            // The grip row fills the width, so without a cap the panel was always as wide as the
            // screen. Capped, the chips below wrap onto another line instead.
            .widthIn(max = 600.dp)
            .clip(RoundedCornerShape(12.dp))
            .background(Color(0xCC000000))
            .padding(horizontal = 12.dp, vertical = 8.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        // Grip row: drag the centre grip to MOVE the panel off the buttons, tap −/＋ to RESIZE it,
        // double-tap the grip to snap back to default. Pinch-on-grip also resizes, but the strip is
        // thin so a two-finger pinch rarely lands on it -- the −/＋ buttons are the reliable path.
        // Pan is raw px (matches the outer Box offset); scale drives the panel's LocalDensity.
        Row(
            Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(12.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            // Collapse/expand. First control in the row so it is in the same place whether the
            // panel is open or shut.
            PanelSizeButton(if (TouchControls.editorCollapsed.value) "▼" else "▲") {
                TouchControls.editorCollapsed.value = !TouchControls.editorCollapsed.value
            }
            PanelSizeButton("－") {
                val ls = OverlayDims.last?.let { it.widthPx > it.heightPx } ?: true
                TouchControls.editorPanelScale(ls).floatValue =
                    (TouchControls.editorPanelScale(ls).floatValue - 0.1f).coerceIn(0.6f, 1.35f)
            }
            Box(
                Modifier
                    .weight(1f)
                    .height(26.dp)
                    .pointerInput(Unit) {
                        detectTransformGestures { _, pan, zoom, _ ->
                            val dims = OverlayDims.last
                            val ls = (dims?.widthPx ?: 1f) > (dims?.heightPx ?: 0f)
                            val maxX = (dims?.widthPx ?: 2400f) * 0.42f
                            val maxY = (dims?.heightPx ?: 1080f) * 0.78f
                            TouchControls.editorPanelDx(ls).floatValue =
                                (TouchControls.editorPanelDx(ls).floatValue + pan.x).coerceIn(-maxX, maxX)
                            TouchControls.editorPanelDy(ls).floatValue =
                                (TouchControls.editorPanelDy(ls).floatValue + pan.y).coerceIn(0f, maxY)
                            TouchControls.editorPanelScale(ls).floatValue =
                                (TouchControls.editorPanelScale(ls).floatValue * zoom).coerceIn(0.6f, 1.35f)
                        }
                    }
                    .pointerInput(Unit) {
                        detectTapGestures(onDoubleTap = {
                            val ls = OverlayDims.last?.let { it.widthPx > it.heightPx } ?: true
                            TouchControls.resetEditorPanel(ls)
                        })
                    },
                contentAlignment = Alignment.Center,
            ) {
                Box(
                    Modifier
                        .width(44.dp)
                        .height(5.dp)
                        .clip(RoundedCornerShape(3.dp))
                        .background(Color(0x99FFFFFF)),
                )
            }
            PanelSizeButton("＋") {
                val ls = OverlayDims.last?.let { it.widthPx > it.heightPx } ?: true
                TouchControls.editorPanelScale(ls).floatValue =
                    (TouchControls.editorPanelScale(ls).floatValue + 0.1f).coerceIn(0.6f, 1.35f)
            }
        }
        // Collapsed = grip row only, so everything under the panel is reachable. Column is an
        // inline composable, so an early return here really does skip the rest of the content.
        if (TouchControls.editorCollapsed.value) return@Column
        // Scope hint: with no game running the editor edits the GLOBAL Default
        // layout (per-game layouts need a running disc).
        Text(
            if (MainActivityRuntime.eState.value == EmuState.RUNNING || MainActivityRuntime.eState.value == EmuState.PAUSED)
                str("touch.editor.scopeGame")
            else str("touch.editor.scopeGlobal"),
            color = Color(0xFFFFD33A), fontSize = 11.sp, fontWeight = FontWeight.SemiBold,
        )
        // Action chips up top — save commits the live layout into the
        // active profile, discard reverts to the saved version, reset
        // restores the default, profiles opens the picker.
        //
        // A FlowRow, so the chips wrap. In a Row, each chip got only the width left over, and one
        // that got none wrapped its label a letter per line: the panel grew tall enough to push the
        // sliders under it off the screen. Half-Screen Sticks adds a chip, which tipped it over.
        FlowRow(
            horizontalArrangement = Arrangement.spacedBy(8.dp, Alignment.CenterHorizontally),
            verticalArrangement = Arrangement.spacedBy(6.dp),
            itemVerticalAlignment = Alignment.CenterVertically,
        ) {
            ToolbarChip(str("action.save")) {
                // Commit the snap HERE, not only on finger-up.
                //
                // The editor draws every widget snapped to the grid, but the underlying fraction
                // stays raw while dragging (snapping it live fights the transform gesture's delta
                // accumulation and makes the widget feel stuck). The commit was supposed to happen
                // in editGestures' tryAwaitRelease -- except that lives in detectTapGestures, and a
                // real DRAG is consumed by the neighbouring detectTransformGestures, which cancels
                // the tap detector so tryAwaitRelease returns false and the snap never ran. So the
                // layout looked aligned while editing and reverted to the raw positions on save.
                //
                // Snapping at save time makes the saved layout equal what was on screen, whatever
                // route the widget took to get there.
                snapLayoutToGrid()
                TouchControls.saveLiveLayoutToActive()
                TouchControls.exitEditMode()
            }
            ToolbarChip(str("touch.editor.discard")) {
                TouchControls.discardEdits()
                TouchControls.exitEditMode()
            }
            ToolbarChip(str("action.reset")) { resetRequested.value = true }
            ToolbarChip(str("touch.editor.profiles")) { TouchControls.profileDialogOpen.value = true }
            ToolbarChip(if (TouchControls.faceMultiTouch.value) str("touch.editor.multiTouchOn") else str("touch.editor.multiTouchOff")) {
                TouchControls.setFaceMultiTouch(!TouchControls.faceMultiTouch.value)
            }
            // Glide: what a finger sliding across buttons presses. Cycles Follow -> Hold first
            // -> Hold all. Only means anything with multi-touch on -- without it each button
            // owns its own touch and nothing can be glided across -- so the chip is disabled
            // there instead of silently doing nothing, which is what the old toggle did.
            val multi = TouchControls.faceMultiTouch.value
            ToolbarChip(
                if (!multi) str("touch.editor.glideNeedsMulti")
                else when (TouchControls.glideMode.value) {
                    TouchControls.GlideMode.FOLLOW -> str("touch.editor.glideFollow")
                    TouchControls.GlideMode.HOLD_FIRST -> str("touch.editor.glideHoldFirst")
                    TouchControls.GlideMode.HOLD_ALL -> str("touch.editor.glideHoldAll")
                },
                enabled = multi,
            ) {
                val modes = TouchControls.GlideMode.entries
                TouchControls.setGlideMode(modes[(TouchControls.glideMode.value.ordinal + 1) % modes.size])
            }
            ToolbarChip(if (TouchControls.floatingStick.value) str("touch.editor.floatingStickOn") else str("touch.editor.floatingStickOff")) {
                TouchControls.setFloatingStick(!TouchControls.floatingStick.value)
            }
            // A tap on a stick clicks it (L3 / R3); next to the other stick behaviours.
            ToolbarChip(if (TouchControls.stickTapClick.value) str("touch.editor.stickTapOn") else str("touch.editor.stickTapOff")) {
                TouchControls.setStickTapClick(!TouchControls.stickTapClick.value)
            }
            val halfMode = when {
                !TouchControls.fullHalfSticks.value -> 0
                TouchControls.fullHalfKeepLeftStick.value -> 1
                else -> 2
            }
            val halfLabel = when (halfMode) {
                0 -> str("controls.halfSticksOff")
                1 -> str("controls.halfSticksRight")
                else -> str("controls.halfSticksBoth")
            }
            ToolbarChip(halfLabel) {
                when (halfMode) {
                    0 -> { TouchControls.setFullHalfKeepLeftStick(true); TouchControls.setFullHalfSticks(true) }
                    1 -> TouchControls.setFullHalfKeepLeftStick(false)
                    else -> TouchControls.setFullHalfSticks(false)
                }
            }
            // Snap-to-grid: aligns dragged widgets to a square grid so buttons line up cleanly.
            ToolbarChip(if (TouchControls.gridSnap.value) str("touch.editor.gridOn") else str("touch.editor.gridOff")) {
                TouchControls.setGridSnap(!TouchControls.gridSnap.value)
            }
        }
        // Opacity slider — controls the live HUD alpha so the user sees
        // the change immediately while editing. Range 0.00..1.00 mirrors
        // TouchControls.setOpacity's clamp; 0 = invisible but still touchable (#428).
        Row(
            // Wrap-content width + Column's CenterHorizontally alignment
            // centers the alpha bar horizontally inside the toolbar
            // regardless of how wide the action-chip row above ends up.
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Text("α", color = Color(0xFFAAAAAA), fontSize = 12.sp)
            androidx.compose.material3.Slider(
                value = TouchControls.opacity.floatValue,
                onValueChange = { TouchControls.setOpacity(it) },
                valueRange = 0.0f..1.0f,
                modifier = Modifier
                    .width(280.dp)
                    .height(28.dp),
                colors = androidx.compose.material3.SliderDefaults.colors(
                    thumbColor = Colors.pasx2_blue,
                    activeTrackColor = Colors.pasx2_blue,
                    inactiveTrackColor = Color(0xFF333344),
                ),
            )
            Text(
                "${(TouchControls.opacity.floatValue * 100).toInt()}%",
                color = Color(0xFFAAAAAA),
                fontSize = 11.sp,
                modifier = Modifier.width(40.dp),
            )
        }
        // Size slider — only present when a widget is selected. Lets
        // the user resize tiny buttons (L3/R3, Start/Select) that are
        // awkward to pinch-zoom directly. Selection is cleared by
        // tapping the dim backdrop.
        val selected = TouchControls.selectedButton.value
        val selectedCfg = if (selected != null)
            TouchControls.activeLayout.value.buttons.firstOrNull { it.id == selected }
        else null
        if (selectedCfg != null) {
            // Wraps for the same reason as the chips above: the size slider plus Hide, Turbo and
            // Tap-hold is wider than the panel.
            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(8.dp, Alignment.CenterHorizontally),
                verticalArrangement = Arrangement.spacedBy(6.dp),
                itemVerticalAlignment = Alignment.CenterVertically,
            ) {
                Text(
                    selectedCfg.id.label + " size",
                    color = Color(0xFFFFD33A),
                    fontSize = 12.sp,
                    fontWeight = FontWeight.SemiBold,
                )
                androidx.compose.material3.Slider(
                    value = selectedCfg.sizeDp,
                    onValueChange = { newSize ->
                        TouchControls.updateButton(selectedCfg.id) {
                            it.copy(sizeDp = newSize.coerceIn(28f, 220f))
                        }
                    },
                    valueRange = 28f..220f,
                    modifier = Modifier
                        .width(240.dp)
                        .height(28.dp),
                    colors = androidx.compose.material3.SliderDefaults.colors(
                        thumbColor = Color(0xFFFFD33A),
                        activeTrackColor = Color(0xFFFFD33A),
                        inactiveTrackColor = Color(0xFF444433),
                    ),
                )
                Text(
                    "${selectedCfg.sizeDp.toInt()}dp",
                    color = Color(0xFFAAAAAA),
                    fontSize = 11.sp,
                    modifier = Modifier.width(48.dp),
                )
                ToolbarChip(if (selectedCfg.enabled) str("touch.editor.hide") else str("touch.editor.show")) {
                    TouchControls.updateButton(selectedCfg.id) { it.copy(enabled = !it.enabled) }
                }
                // Tap-to-hold (latch) only applies to the digital action buttons that
                // run through pressGestures (face diamond + shoulders) — e.g. hold R1
                // for crouch without keeping a thumb down.
                if (selectedCfg.id.kind == TouchButtonId.Kind.FACE ||
                    selectedCfg.id.kind == TouchButtonId.Kind.SHOULDER
                ) {
                    // Rapid-fire (#619). Cycles rather than opening a slider: the toolbar is
                    // the one surface that has to stay usable one-thumbed over the game, and
                    // three speeds cover what mashing is actually for. Frames between toggles,
                    // matching a macro's Frequency; 2 is about as fast as the VM can sample.
                    ToolbarChip(
                        when (selectedCfg.turbo) {
                            0 -> str("touch.editor.turboOff")
                            in 1..2 -> str("touch.editor.turboFast")
                            in 3..5 -> str("touch.editor.turboMed")
                            else -> str("touch.editor.turboSlow")
                        },
                    ) {
                        TouchControls.updateButton(selectedCfg.id) {
                            it.copy(turbo = when (it.turbo) { 0 -> 2; 2 -> 4; 4 -> 8; else -> 0 })
                        }
                    }
                    ToolbarChip(if (selectedCfg.tapToHold) str("touch.editor.tapHoldOn") else str("touch.editor.tapHoldOff")) {
                        TouchControls.updateButton(selectedCfg.id) { it.copy(tapToHold = !it.tapToHold) }
                    }
                }
            }
            // How hard the pressure (P) button presses. The same amount as Settings > Controls >
            // On-Screen Controls > Pressure modifier amount, surfaced here because this is where the
            // button is set up and nothing here said what it did (Cotcho).
            if (selectedCfg.id == TouchButtonId.PRESSURE) {
                EditorPercentSlider(
                    label = str("touch.editor.pressureAmount"),
                    value = TouchControls.pressurePercent.intValue,
                    range = 5..95,
                    onChange = { TouchControls.setPressurePercent(it) },
                )
            }
            // A macro's own pressure, for the same reason; also in Settings > Controls under the macro.
            if (selectedCfg.id.kind == TouchButtonId.Kind.MACRO) {
                @Suppress("UNUSED_EXPRESSION") TouchControls.macroBindTick.intValue
                EditorPercentSlider(
                    label = str("touch.editor.macroPressure"),
                    value = TouchControls.macroPressure(selectedCfg.id),
                    range = TouchControls.MACRO_PRESSURE_MIN..100,
                    onChange = { TouchControls.setMacroPressure(selectedCfg.id, it) },
                )
            }
            // D-Pad key spacing — only when the D-Pad is selected. Spreads the four
            // directions apart (opens a center gap), NetherSX2-style, with live preview.
            if (selectedCfg.id == TouchButtonId.DPAD) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    Text(
                        "D-Pad spacing",
                        color = Color(0xFFFFD33A),
                        fontSize = 12.sp,
                        fontWeight = FontWeight.SemiBold,
                    )
                    androidx.compose.material3.Slider(
                        value = TouchControls.dpadSpacing.floatValue,
                        onValueChange = { TouchControls.setDpadSpacing(it) },
                        valueRange = 0f..0.35f,
                        modifier = Modifier
                            .width(240.dp)
                            .height(28.dp),
                        colors = androidx.compose.material3.SliderDefaults.colors(
                            thumbColor = Color(0xFFFFD33A),
                            activeTrackColor = Color(0xFFFFD33A),
                            inactiveTrackColor = Color(0xFF444433),
                        ),
                    )
                    Text(
                        "${(TouchControls.dpadSpacing.floatValue * 100).toInt()}%",
                        color = Color(0xFFAAAAAA),
                        fontSize = 11.sp,
                        modifier = Modifier.width(48.dp),
                    )
                }
            }
        }
    }
}

/** A labelled percentage slider for the editor's selected-widget panel, styled like the D-Pad
 *  spacing row next to it. */
@Composable
private fun EditorPercentSlider(label: String, value: Int, range: IntRange, onChange: (Int) -> Unit) {
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Text(label, color = Color(0xFFFFD33A), fontSize = 12.sp, fontWeight = FontWeight.SemiBold)
        androidx.compose.material3.Slider(
            value = value.toFloat(),
            onValueChange = { onChange(it.roundToInt().coerceIn(range.first, range.last)) },
            valueRange = range.first.toFloat()..range.last.toFloat(),
            modifier = Modifier
                .width(240.dp)
                .height(28.dp),
            colors = androidx.compose.material3.SliderDefaults.colors(
                thumbColor = Color(0xFFFFD33A),
                activeTrackColor = Color(0xFFFFD33A),
                inactiveTrackColor = Color(0xFF444433),
            ),
        )
        Text("$value%", color = Color(0xFFAAAAAA), fontSize = 11.sp, modifier = Modifier.width(48.dp))
    }
}

@Composable
private fun ToolbarChip(label: String, enabled: Boolean = true, onClick: () -> Unit) {
    Box(
        Modifier
            .clip(RoundedCornerShape(8.dp))
            .background(Color(0xFF1F1F2C))
            .clickable(enabled = enabled, onClick = onClick)
            .padding(horizontal = 10.dp, vertical = 6.dp),
    ) {
        Text(
            label,
            color = if (enabled) Color.White else Color.White.copy(alpha = 0.4f),
            fontSize = 12.sp,
            fontWeight = FontWeight.SemiBold,
        )
    }
}

/** Compact −/＋ button that resizes the editor panel (steps editorPanelScale). */
@Composable
private fun PanelSizeButton(label: String, onClick: () -> Unit) {
    Box(
        Modifier
            .clip(RoundedCornerShape(8.dp))
            .background(Color(0xFF1F1F2C))
            .clickable(onClick = onClick)
            .padding(horizontal = 14.dp, vertical = 2.dp),
        contentAlignment = Alignment.Center,
    ) {
        Text(label, color = Color.White, fontSize = 20.sp, fontWeight = FontWeight.Bold)
    }
}

/* -------------------------------------------------------------------- */
/*  Profile picker                                                       */
/* -------------------------------------------------------------------- */

@Composable
private fun ProfilePicker(onDismiss: () -> Unit) {
    // Shows a file put into the folder while the app runs.
    LaunchedEffect(Unit) { TouchControls.takeInFolder() }
    val deleteRequested = remember { mutableStateOf<String?>(null) }
    deleteRequested.value?.let { name ->
        com.armsx2.ui.common.ConfirmOverlay(
            title = str("action.delete"),
            message = str("controls.deleteProfileConfirm").format(name),
            onConfirm = { deleteRequested.value = null; TouchControls.deleteProfile(name) },
            onDismiss = { deleteRequested.value = null },
            destructive = true,
            idPrefix = "touch-profile-delete",
        )
    }
    var newName by remember { mutableStateOf("") }
    val replaceRequested = remember { mutableStateOf<String?>(null) }
    fun save(name: String) {
        TouchControls.saveAsNewProfile(name)
        newName = ""
    }
    replaceRequested.value?.let { name ->
        com.armsx2.ui.common.ReplaceProfileOverlay(
            name, "touch-profile-replace",
            onConfirm = { replaceRequested.value = null; save(name) },
            onDismiss = { replaceRequested.value = null },
        )
    }
    Box(
        Modifier
            .fillMaxSize()
            .background(Color(0xCC000000))
            .clickable(onClick = onDismiss)
            // Inset so the card can't sit flush against the screen edges once the list
            // below is long enough to fill it.
            .padding(vertical = 16.dp),
        contentAlignment = Alignment.Center,
    ) {
        Column(
            modifier = Modifier
                .width(360.dp)
                // Scrollable, which also BOUNDS it: a scrolling Column wraps its content
                // while it fits and stops at the parent's max height once it doesn't.
                // Unbounded, this ran off the bottom of the screen — a 5th profile saved
                // fine but was clipped out of view, which reads as "profiles are capped at
                // 4". Nothing was ever capped; the dialog just couldn't show it.
                .clip(RoundedCornerShape(8.dp))
                .background(Color(0xFF1A1A24))
                // Eat taps inside the dialog so onDismiss only fires on
                // the backdrop. clickable with no onClick — Compose
                // requires an onClick lambda — so use an empty lambda.
                .clickable(enabled = true, onClick = {})
                .verticalScroll(rememberScrollState())
                .padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Text(
                str("touch.profiles.title"),
                color = Color.White,
                fontSize = 16.sp,
                fontWeight = FontWeight.Bold,
            )
            Text(
                if (InGameOverlay.currentSerial.value != null)
                    str("touch.profiles.infoGame")
                else
                    str("touch.profiles.infoGlobal"),
                color = Color(0xFFB0B0B0),
                fontSize = 11.sp,
            )
            Spacer(Modifier.height(4.dp))
            for (p in TouchControls.profiles) {
                val active = p.name == TouchControls.activeProfileName.value
                Row(
                    Modifier
                        .fillMaxWidth()
                        .clip(RoundedCornerShape(6.dp))
                        .background(if (active) Colors.pasx2_blue.copy(alpha = 0.35f) else Color(0xFF202030))
                        .clickable { TouchControls.switchProfile(p.name) }
                        .padding(horizontal = 10.dp, vertical = 8.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        if (active) "● ${p.name}" else "  ${p.name}",
                        color = Color.White,
                        fontSize = 13.sp,
                        modifier = Modifier.weight(1f),
                    )
                    if (TouchControls.profiles.size > 1) {
                        Text(
                            str("action.delete"),
                            color = Color(0xFFFF6B6B),
                            fontSize = 11.sp,
                            modifier = Modifier
                                .clickable { deleteRequested.value = p.name }
                                .padding(horizontal = 6.dp),
                        )
                    }
                }
            }
            Spacer(Modifier.height(8.dp))
            Text(str("touch.profiles.saveNewLabel"), color = Color(0xFFAAAAAA), fontSize = 12.sp)
            Row(
                Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                androidx.compose.material3.OutlinedTextField(
                    value = newName,
                    onValueChange = { newName = it },
                    singleLine = true,
                    placeholder = { Text(str("touch.profiles.namePlaceholder"), color = Color(0xFF888888)) },
                    colors = androidx.compose.material3.OutlinedTextFieldDefaults.colors(
                        focusedTextColor = Color.White,
                        unfocusedTextColor = Color.White,
                        focusedBorderColor = Colors.pasx2_blue,
                        unfocusedBorderColor = Color(0xFF444455),
                    ),
                    modifier = Modifier.weight(1f),
                )
                Box(
                    Modifier
                        .clip(RoundedCornerShape(6.dp))
                        .background(Colors.pasx2_blue)
                        .clickable(enabled = newName.isNotBlank()) {
                            if (TouchControls.isProfileNameTaken(newName)) replaceRequested.value = newName.trim()
                            else save(newName)
                        }
                        .padding(horizontal = 12.dp, vertical = 10.dp),
                ) {
                    Text(str("touch.profiles.saveAs"), color = Color.White, fontSize = 12.sp, fontWeight = FontWeight.SemiBold)
                }
            }
            Spacer(Modifier.height(6.dp))
            Box(
                Modifier
                    .align(Alignment.End)
                    .clip(RoundedCornerShape(6.dp))
                    .background(Color(0xFF333344))
                    .clickable(onClick = onDismiss)
                    .padding(horizontal = 16.dp, vertical = 8.dp),
            ) {
                Text(str("action.close"), color = Color.White, fontSize = 12.sp)
            }
        }
    }
}
