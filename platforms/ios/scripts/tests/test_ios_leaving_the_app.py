"""Leaving the app pauses first and saves once, and never freezes a half-written memory card save."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import read, swift


DRIVER = """
import Foundation

var events: [String] = []
var saved: (@Sendable (Bool) -> Void)?

typealias UIBackgroundTaskIdentifier = Int
extension Int { static let invalid = 0 }
@MainActor final class UIApplication {
    enum State { case active, inactive, background }
    static let shared = UIApplication()
    var applicationState = State.active
    var held: Set<Int> = [], last = 0
    func beginBackgroundTask(withName: String?, expirationHandler: (@MainActor @Sendable () -> Void)?) -> Int {
        last += 1
        held.insert(last)
        return last
    }
    func endBackgroundTask(_ id: Int) { held.remove(id) }
}
@MainActor final class UIDevice {
    enum Battery { case unplugged, full }
    static let current = UIDevice()
    let batteryState = Battery.full, batteryLevel: Float = 1
}
@MainActor final class SettingsStore {
    static let shared = SettingsStore()
    var autoSaveEnabled = true, autoSaveOnLeave = true, autoSaveOnLowBattery = true, autoSaveIntervalMinutes = 10
}
@MainActor final class SaveStateUndoModel { static let shared = SaveStateUndoModel(); let item: Int? = nil }
@MainActor final class SaveStateMetadataStore {
    static let shared = SaveStateMetadataStore()
    func recordSave(of: SaveStateFile, playedSeconds: Double, fresh: Bool) {}
}
@MainActor final class GameSession { static let shared = GameSession(); func didAutoSave() { events.append("unfinished") } }
struct SaveStateFile { let slot: Int; static func current() async -> [SaveStateFile] { [] } }
enum SaveStateSlot { static let autoSlot = -2 }
@MainActor enum ARMSX2Bridge {
    static var writing = false
    static func isVMRunning() -> Bool { true }
    static func isWritingMemoryCard() -> Bool { writing }
    static var paused = false
    static func isVMPaused() -> Bool { paused }
    static func setVMPaused(_ value: Bool) {
        paused = value
        events.append(value ? "paused again" : "resumed")
    }
    static func currentGamePlayedSeconds() -> Double { 0 }
    static func logAutoSaveSkipped(_ reason: String) { events.append("skipped") }
    static func autoSave(leavingGame: Bool, completion: @escaping @Sendable (Bool) -> Void) {
        events.append("save")
        saved = completion
    }
}

@MainActor func expect(_ want: [String], _ what: String) {
    if events != want { print(what, events) }
    events = []
}
@MainActor func settle() async { try? await Task.sleep(for: .milliseconds(250)) }

let auto = SaveStateAutoSave.shared
@MainActor func leave() { auto.appLeaves { events.append("pause") } }

leave()
expect(["pause"], "just started")
auto.tick(130)
leave()
expect(["pause", "save"], "after some play")
if UIApplication.shared.held.isEmpty { print("nothing keeps the save alive") }
saved?(true)
await settle()
expect(["unfinished"], "saved")
auto.tick(30)
leave()
expect(["pause"], "again within a minute")
auto.tick(30)
SettingsStore.shared.autoSaveOnLeave = false
leave()
expect(["pause"], "switched off")

ARMSX2Bridge.writing = true
leave()
expect([], "writing a memory card")
auto.appReturns()
await settle()
expect([], "back before the card was done")
leave()
ARMSX2Bridge.writing = false
await settle()
expect(["pause"], "card done")

(ARMSX2Bridge.writing, ARMSX2Bridge.paused) = (true, true)
leave()
await settle()
expect(["resumed"], "paused with a half-written card")
ARMSX2Bridge.writing = false
await settle()
expect(["pause", "paused again"], "card done under the pause menu")
ARMSX2Bridge.writing = true
leave()
await settle()
auto.appReturns()
await settle()
expect(["resumed", "paused again"], "back at the pause menu before the card was done")
auto.appReturns()
expect([], "back once more")

SettingsStore.shared.autoSaveOnLeave = true
UIApplication.shared.applicationState = .background
leave()
ARMSX2Bridge.writing = false
await settle()
expect(["pause"], "card done in the background, where a state can't be made")
ARMSX2Bridge.writing = true
UIApplication.shared.applicationState = .inactive
leave()
ARMSX2Bridge.writing = false
await settle()
expect(["pause", "save"], "card done in the app switcher")
saved?(true)
await settle()
expect(["unfinished"], "saved from the app switcher")
if !UIApplication.shared.held.isEmpty { print("a background task was never ended") }
"""


class LeavingTheApp(unittest.TestCase):
    def test_pause_and_save(self):
        text = read(swift("SaveStateSlots.swift"))
        with tempfile.TemporaryDirectory() as tmp:
            build = Path(tmp)
            (build / "auto.swift").write_text(
                "import Foundation\n" + text[text.index("@MainActor\nfinal class SaveStateAutoSave {"):], encoding="utf-8")
            (build / "main.swift").write_text(DRIVER, encoding="utf-8")
            exe = build / "driver"
            subprocess.run(["xcrun", "swiftc", "-swift-version", "6", str(build / "auto.swift"),
                            str(build / "main.swift"), "-o", str(exe)], check=True)
            out = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
            self.assertEqual(out.stdout, "")

    def test_the_pause_menu_holds_the_game_before_the_return_lets_go(self):
        game = read(swift("GameScreenView.swift"))
        back = game[game.index("UIApplication.didBecomeActiveNotification"):]
        self.assertLess(back.index("overlay.overlayRoute = .paused"), back.index("overlay.appIsAway = false"))

    def test_macro_studio_does_not_keep_the_game_running(self):
        """Only the end of a memory card save does, because Macro Studio can't go back before it."""
        self.assertIn("(appIsAway && macroSession.phase != .waiting)", read(swift("GameplayOverlayModel.swift")))

    def test_the_clock_runs_without_an_undo_message(self):
        game = read(swift("GameScreenView.swift"))
        overlay = game[game.index("var saveStateUndoOverlay"):game.index("SaveStateAutoSave.shared.runClock")]
        self.assertIn("\n        ZStack {\n", overlay)


if __name__ == "__main__":
    unittest.main()
