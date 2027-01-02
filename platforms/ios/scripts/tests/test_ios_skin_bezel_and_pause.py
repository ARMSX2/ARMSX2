"""Checks for manifest v2 screen bezels, opaque skins, stick art, and pauseResume."""

import math
import unittest

from ios_source import RUNTIME_DIR, block, read, swift, without_comments


RUNTIME_LAYOUT = swift("SkinManifestRuntimeLayout.swift")
VALIDATOR = swift("SkinManifestValidator.swift")
OVERLAY = swift("SkinManifestControllerOverlay.swift")
VIRTUAL_CONTROLLER = swift("VirtualControllerView.swift")
GAME_SCREEN = swift("GameScreenView.swift")
EMU_ONLY = swift("EmulationOnlyGameView.swift")


def _mirror_transform(mapping_w, mapping_h, canvas_w, canvas_h, screen_frame, controls, fits_deck=False):
    if (
        not all(math.isfinite(v) and v > 0 for v in (mapping_w, mapping_h, canvas_w, canvas_h))
    ):
        return (0.0, 0.0, 0.0, 0.0)

    def make(scale):
        sx = mapping_w * scale
        sy = mapping_h * scale
        return ((canvas_w - sx) / 2.0, (canvas_h - sy) / 2.0, sx, sy)

    def rect_of(t, frame):
        ox, oy, sx, sy = t
        return (ox + frame[0] * sx, oy + frame[1] * sy, frame[2] * sx, frame[3] * sy)

    def clips(r):
        tol = 0.5
        return r[0] < -tol or r[1] < -tol or (r[0] + r[2]) > canvas_w + tol or (r[1] + r[3]) > canvas_h + tol

    fill_scale = max(canvas_w / mapping_w, canvas_h / mapping_h)
    fit_scale = min(canvas_w / mapping_w, canvas_h / mapping_h)
    if screen_frame is None:
        return make(fit_scale if fits_deck else fill_scale)

    fill_t = make(fill_scale)
    if clips(rect_of(fill_t, screen_frame)):
        return make(fit_scale)
    for is_inert, frame in controls:
        if not is_inert and clips(rect_of(fill_t, frame)):
            return make(fit_scale)
    return fill_t


def _mirror_screen_rect(mapping_w, mapping_h, canvas_w, canvas_h, screen_frame, controls, fits_deck=False):
    if screen_frame is None:
        return None
    t = _mirror_transform(mapping_w, mapping_h, canvas_w, canvas_h, screen_frame, controls, fits_deck)
    if t[2] <= 0 or t[3] <= 0:
        return None
    rx = t[0] + screen_frame[0] * t[2]
    ry = t[1] + screen_frame[1] * t[3]
    rw = screen_frame[2] * t[2]
    rh = screen_frame[3] * t[3]
    x0 = max(0.0, rx)
    y0 = max(0.0, ry)
    x1 = min(canvas_w, rx + rw)
    y1 = min(canvas_h, ry + rh)
    if x1 <= x0 or y1 <= y0:
        return None
    return (x0, y0, x1 - x0, y1 - y0)


class SkinBezelAndPauseTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.runtime = without_comments(read(RUNTIME_LAYOUT))
        cls.validator = without_comments(read(VALIDATOR))
        cls.overlay = without_comments(read(OVERLAY))
        cls.vctrl = without_comments(read(VIRTUAL_CONTROLLER))
        cls.game = without_comments(read(GAME_SCREEN))
        cls.emu_only = without_comments(read(EMU_ONLY))

    def test_runtime_defaults_and_finite_guards(self):
        self.assertIn("let screenFrame: NormalizedFrame?", self.runtime)
        self.assertIn("let translucent: Bool", self.runtime)
        self.assertIn("let translucent = representation.translucent ?? true", self.runtime)
        self.assertIn("mappingWidth.isFinite, mappingHeight.isFinite", self.runtime)
        self.assertIn("x.isFinite, y.isFinite, width.isFinite, height.isFinite", self.runtime)
        self.assertIn("width > 0, height > 0", self.runtime)

    def test_only_pause_resume_maps_to_action(self):
        self.assertIn("case action(SkinAction)", self.runtime)
        start = self.runtime.index("case .function:")
        end = self.runtime.index("case .unknown:", start)
        fn_branch = self.runtime[start:end]
        self.assertIn("SkinAction.pauseResume.rawValue", fn_branch)
        self.assertIn("placement = .action(.pauseResume)", fn_branch)
        self.assertIn("placement = .inert", fn_branch)
        has_pause = block(self.runtime, "func showsPauseButton(")
        self.assertIn(".action(.pauseResume)", has_pause)

    def test_cache_key_invalidates_on_file_changes(self):
        cache_key = block(self.runtime, "private struct CacheKey: Hashable")
        for field in ("descriptorID", "manifestModTime", "manifestFileSize", "isLandscape", "device", "screenClass"):
            with self.subTest(field=field):
                self.assertIn(field, cache_key)
        cached_fn = block(self.runtime, "@MainActor static func cached(")
        self.assertIn("attributesOfItem(atPath: manifestURL.path)", cached_fn)
        self.assertIn("var usesParentV2Layout: Bool = false", self.vctrl)
        self.assertIn("if usesParentV2Layout {", self.vctrl)
        self.assertIn("SkinManifestRuntimeLayout.cached(", self.vctrl)

    def test_validator_validates_screen_and_warns_outside_mapping_size(self):
        self.assertNotIn("parsed but ignored in manifest v2.0 (screen-frame", self.validator)
        validate_orientation = block(self.validator, "private static func validateOrientation(")
        self.assertIn('validateFrame(screen, location: screenLocation, requirePositiveSize: true, into: &result)', validate_orientation)
        self.assertIn("mappingWidth.isFinite, mappingHeight.isFinite", validate_orientation)
        self.assertIn("let tolerance = 0.5", validate_orientation)
        self.assertIn("extends outside mappingSize", validate_orientation)

    def test_overlay_opacity_stick_and_background_constraints(self):
        body = block(self.overlay, "var body: some View")
        self.assertIn("let effectivePadOpacity = layout.translucent ? padOpacity : 1.0", body)
        self.assertIn(".environment(\\.padOpacity, effectivePadOpacity)", body)
        self.assertIn(".frame(width: w, height: h)\n        .clipped()\n        .background(alignment: .bottom) { background(transform) }", body)
        background = block(self.overlay, "private func background(")
        self.assertIn("Color.clear\n                .frame(width: w, height: h + topInset)\n                .overlay(alignment: .bottom) {", background)
        # A skin's top picture also fills the space above a skin that is shorter than the screen.
        self.assertIn("if topInset > 0 || layout.topAssetPath != nil, topInset + transform.originY > 0 {", background)
        stick = block(self.overlay, "private func v2StickView(")
        self.assertIn("let hasCustomArt = normalPath != nil || knobPath != nil", stick)
        self.assertIn(".environment(\\.padUsesFullSkin, hasCustomArt)", stick)
        self.assertIn(".opacity(layout.translucent ? padOpacity : 1)", stick)

    def test_action_button_has_no_duplicate_haptic_and_handles_nil_tap(self):
        action_view = block(self.overlay, "private struct SkinManifestActionButtonView: View")
        self.assertIn('"pause.circle.fill"', action_view)
        self.assertIn('"Pause Menu"', action_view)
        self.assertIn(".accessibilityAddTraits(.isButton)", action_view)
        self.assertNotIn("GameEventHaptics", action_view)
        self.assertIn(".allowsHitTesting(false)", action_view)

    def test_game_screen_and_emulation_only_gate_screen_rect_on_pad(self):
        for name, text in (("GameScreenView", self.game), ("EmulationOnlyGameView", self.emu_only)):
            with self.subTest(file=name):
                gate = "framesGame(pad)" if name == "GameScreenView" else "pad != nil"
                self.assertGreaterEqual(text.count(gate + " ? activeV2?.resolvedScreenRect("), 2)
                self.assertIn("usesParentV2Layout: true", text)
                self.assertRegex(text, r"deckTop: gameHeight, topInset: geo(metry)?\.safeAreaInsets\.top\)")
                self.assertIn("Color.black", text)
                self.assertIn(".clipped()", text)

    def test_the_layout_editor_keeps_the_game_in_the_frame(self):
        self.assertIn("pad != nil || overlay.overlayRoute == .pausedPresenting(.padLayout)", block(self.game, "private func framesGame("))

    def test_pause_resume_hides_default_menu_button_but_keeps_nojit_label(self):
        self.assertIn("activeV2?.showsPauseButton(in: canvasSize, fitsDeck: false) == true", self.game)
        overlay_fn = block(self.game, "private func menuButtonOverlay(")
        self.assertIn("if hideMenuButton {", overlay_fn)
        self.assertIn("if noJITFallbackActive {", overlay_fn)
        self.assertIn("noJITLabel", overlay_fn)
        self.assertIn("} else if showsMenuButton {", overlay_fn)
        open_fn = block(self.game, "private func openPauseMenu()")
        self.assertIn("guard overlay.overlayRoute == .hidden, !shortcuts.operationActive, !overlay.macroSession.isActive else { return }", open_fn)
        self.assertIn("GameEventHaptics.shared.light.impactOccurred()", open_fn)
        self.assertIn("overlay.overlayRoute = .paused", open_fn)

    def test_transform_mirror_iphone_se_aspect_fit(self):
        # Pearl Frost iPhone portrait: 440x894, screen (16, 14, 408, 306), controls down to y=870
        mw, mh = 440.0, 894.0
        screen = (16.0 / mw, 14.0 / mh, 408.0 / mw, 306.0 / mh)
        controls = [
            (False, (24.0 / mw, 770.0 / mh, 64.0 / mw, 64.0 / mh)),
            (False, (352.0 / mw, 770.0 / mh, 64.0 / mw, 64.0 / mh)),
            (False, (180.0 / mw, 820.0 / mh, 80.0 / mw, 50.0 / mh)),
        ]
        canvas_w, canvas_h = 375.0, 647.0  # iPhone SE 375x667 minus 20pt status bar
        t = _mirror_transform(mw, mh, canvas_w, canvas_h, screen, controls)
        sr = _mirror_screen_rect(mw, mh, canvas_w, canvas_h, screen, controls)
        self.assertIsNotNone(sr)
        # Filling the width would cut off the bottom controls.
        expected_scale = canvas_h / mh
        self.assertAlmostEqual(t[2], mw * expected_scale, places=3)
        self.assertAlmostEqual(t[3], canvas_h, places=3)
        self.assertGreaterEqual(sr[0], 0.0)
        self.assertGreaterEqual(sr[1], 0.0)
        self.assertLessEqual(sr[0] + sr[2], canvas_w + 0.001)
        self.assertLessEqual(sr[1] + sr[3], canvas_h + 0.001)
        for _, f in controls:
            cx, cy = t[0] + f[0] * t[2], t[1] + f[1] * t[3]
            cw, ch = f[2] * t[2], f[3] * t[3]
            self.assertGreaterEqual(cx, -0.5)
            self.assertGreaterEqual(cy, -0.5)
            self.assertLessEqual(cx + cw, canvas_w + 0.5)
            self.assertLessEqual(cy + ch, canvas_h + 0.5)

    def test_a_paused_game_is_redrawn_when_its_view_changes_size(self):
        body = block(read(RUNTIME_DIR / "ARMSX2GameView.mm"), "Host::RunOnGSThread([w, h, s]() {")
        resize = body.index("GSResizeDisplayWindow(w, h, s);")
        self.assertIn("GSPresentCurrentFrame();", body[resize:])

    def test_transform_mirror_negative_and_legacy_cases(self):
        self.assertEqual(_mirror_transform(0, 440, 375, 647, (0.1, 0.1, 0.5, 0.5), []), (0.0, 0.0, 0.0, 0.0))
        self.assertIsNone(_mirror_screen_rect(440, 894, 0, 647, (0.1, 0.1, 0.5, 0.5), []))
        self.assertEqual(_mirror_transform(float("nan"), 894, 375, 647, None, []), (0.0, 0.0, 0.0, 0.0))
        # A skin without a cutout
        self.assertIsNone(_mirror_screen_rect(440, 894, 375, 647, None, []))
        t_fill = _mirror_transform(440, 894, 375, 647, None, [], fits_deck=False)
        t_fit = _mirror_transform(440, 894, 375, 647, None, [], fits_deck=True)
        self.assertAlmostEqual(t_fill[2], 375.0, places=3)
        self.assertAlmostEqual(t_fit[3], 647.0, places=3)
        # A control that does nothing may be cut off
        mw, mh = 440.0, 894.0
        screen = (200.0 / mw, 200.0 / mh, 100.0 / mw, 100.0 / mh)
        inert_only = [(True, (0.0, 0.99, 1.0, 0.05))]
        t_inert = _mirror_transform(mw, mh, 375.0, 647.0, screen, inert_only)
        self.assertAlmostEqual(t_inert[2], 375.0, places=3)


if __name__ == "__main__":
    unittest.main()
