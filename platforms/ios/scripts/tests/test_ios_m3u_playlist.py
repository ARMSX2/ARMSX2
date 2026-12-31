import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from ios_source import block, read, swift

DRIVER = """
for path in CommandLine.arguments.dropFirst() {
    print(M3uPlaylist.discs(atPath: path).joined(separator: "|"))
}
"""

SESSION_DRIVER = """
import Foundation

@MainActor final class UserDefaults {
    static let standard = UserDefaults()
    var kept: [String: [String]] = [:]
    func stringArray(forKey key: String) -> [String]? { kept[key] }
    func set(_ value: [String], forKey key: String) { kept[key] = value }
}
struct GameplayLaunchTransition {}
enum Screen { case menu, playing }
@MainActor final class SettingsStore {
    static let shared = SettingsStore()
    var automaticLoadLastSaveState = false, autoSaveEnabled = true, autoSaveOnLeave = false, autoProgressiveScan = false
}
@MainActor final class SaveStateAutoSave {
    static let shared = SaveStateAutoSave()
    func restart() {}
    func save(leaving: Bool, completion: (Bool) -> Void) {}
}
@MainActor final class SaveStateUndoModel { static let shared = SaveStateUndoModel(); func finish() {} }
@MainActor final class MenuAudioPackManager {
    enum Event { case launchGame }
    static let shared = MenuAudioPackManager()
    func playEvent(_ event: Event) {}
    func beginGameLaunch(hasVisualTransition: Bool) {}
}
@MainActor final class GameLibraryModel {
    static let shared = GameLibraryModel()
    var gameLibraryActivity: GameLibraryModel { self }
    func cancelLoad() -> Task<Void, Never>? { nil }
    var arrangement: GameLibraryModel { self }
    func recordStart(of: String) {}
}
@MainActor enum PerGameShaderSelection { static func repair(forISO: String) {} }
enum StikDebugLauncher { static func autoOpenIfNeeded(reason: String) {} }
enum PadKey { case serial, crc }
@MainActor enum ARMSX2Bridge {
    static var disc = "", game = ""
    static func discNames(forGame game: String) -> [String] { game == "X.m3u" ? ["d1", "d2"] : [game] }
    static func bootISO(_ disc: String, ofGame game: String) { (self.disc, self.game) = (disc, game) }
    static func gameSettings(forISO: String) -> [PadKey: Any] { [:] }
    static func setVMPaused(_: Bool) {}
    static func prepareGameRenderViewForCurrentRenderer() {}
    static func requestVMBoot(loadLastSaveState: Bool, saveStatePath: String?) {}
    static func requestVMStop() {}
}
extension Notification.Name { static let ARMSX2iOSVMDidShutdown = Notification.Name("") }

@MainActor final class GameSession {
    var runningGameName: String?, vmShutdownPending = false, continueOfferPending = false, continuesAtOnce = false, discs: [String] = []
    var settings: SettingsStore { .shared }
    var currentScreen = Screen.menu, userVirtualPadVisible = true, runtimeShortcutSpeedPercent: Int?, deviceSlowdownNoted = false
    var pendingBootAction: (() -> Void)?, bootAfterScan: Task<Void, Never>?, leaveSave = 0, stopIsStuck = false
    var automaticGameStartupPending = false, pendingJITGameBoot: Int?, bootDisclaimerMessage: String?, isEmulationOnlyMode = false
    enum Presentation { case minimal }
    var emulationOnlyPresentation = Presentation.minimal, emulationOnlyStartupReady = false
    var gameplayLaunchTransition: GameplayLaunchTransition?, gameplayLaunchControlsVisible = true, gameplayLaunchBackgroundVisible = false
    var gameplayPadSerial: String?, gameplayPadIdentity: String?
    func prepareGameplayPadSelection(forSerial: String?, crc: String?) {}
    func releaseMenuBackgroundResourcesForGameplay() {}
    func holdProgressiveScanButtons() {}
    func presentStuckStop() {}
    func watchStop() {}
    func stopAfterLeaveSave(_ id: Int) {}
    func cancelPendingBoot() { pendingBootAction = nil }

    /// The VM is gone: a boot that waits for it runs.
    func didShutDown() {
        vmShutdownPending = false
        let next = pendingBootAction
        pendingBootAction = nil
        next?()
    }
    func start(_ game: String = "X.m3u", from state: String? = nil) { performBootGame(isoName: game, launchTransition: nil, saveState: state) }
    func startFromIcon() { performBootGame(isoName: "X.m3u", launchTransition: nil, continuesAtOnce: true) }
    func change(to disc: String) { discs.append(disc) }
    func stop() { stopGame(); didShutDown() }
    func restart(_ game: String) { performShutdownAndBoot(isoName: game, launchTransition: nil); didShutDown() }

PARTS
}

MainActor.assumeIsolated {
    @MainActor func expect(_ session: GameSession, _ disc: String, asks: Bool, _ what: String) {
        if ARMSX2Bridge.disc != disc || session.continueOfferPending != asks || ARMSX2Bridge.game != session.runningGameName {
            print(what, ARMSX2Bridge.disc, session.continueOfferPending, ARMSX2Bridge.game)
        }
    }
    var session = GameSession()
    /// iOS closed the app, so only what is in UserDefaults is left.
    @MainActor func reopen(_ game: String = "X.m3u") { session = GameSession(); session.start(game) }

    session.start()
    expect(session, "d1", asks: true, "first start")
    session.didAutoSave()
    session.change(to: "d2")
    session.didAutoSave()
    for i in 1...2 {
        reopen()
        expect(session, "d2", asks: true, "cut off on disc 2, \\(i)")
        session.didAutoSave()
    }
    reopen("d2")
    expect(session, "d2", asks: true, "disc 2 without its playlist")

    reopen()
    session.startFirstDisc()
    session.didShutDown()
    expect(session, "d1", asks: false, "from the beginning")
    session.startFirstDisc()
    if session.vmShutdownPending { print("disc 1 is started twice") }
    session.didAutoSave()
    reopen()
    expect(session, "d1", asks: true, "cut off on disc 1")

    session.change(to: "d2")
    session.didAutoSave()
    session.stop()
    session.start()
    expect(session, "d1", asks: true, "stopped on disc 2 without a save")

    SettingsStore.shared.autoSaveOnLeave = true
    session.change(to: "d2")
    session.stop()
    session.start()
    expect(session, "d2", asks: true, "stopped on disc 2, which saves")
    session.restart("X.m3u")
    expect(session, "d1", asks: false, "restarted")
    session.change(to: "d2")
    session.restart("Y.iso")
    expect(session, "Y.iso", asks: true, "another game in its place")
    session.stop()
    session.start()
    expect(session, "d2", asks: true, "back to the playlist")
    session.startFirstDisc()
    session.didShutDown()
    session.stop()
    session.start()
    expect(session, "d1", asks: true, "chose the beginning last time")

    session.vmShutdownPending = true
    session.startFromIcon()
    session.didShutDown()
    if !session.continuesAtOnce { print("the icon asks") }
    session.stop()
    session.start()
    if session.continuesAtOnce { print("the start after the icon does not ask") }

    SettingsStore.shared.automaticLoadLastSaveState = true
    session.change(to: "d2")
    session.stop()
    session.start()
    expect(session, "d2", asks: true, "stopped on disc 2 with automatic loading")
    session.startFirstDisc()
    session.didShutDown()
    expect(session, "d1", asks: false, "disc 2 without a state")
    session.stop()
    session.start()
    expect(session, "d1", asks: true, "stopped on disc 1 with automatic loading")
    session.stop()
    session.start("d2", from: "a.p2s")
    expect(session, "d2", asks: false, "a state the player picked")
}
"""


class M3uPlaylists(unittest.TestCase):
    def test_the_disc_a_playlist_starts_with(self):
        text = read(swift("GameSession.swift"))
        parts = [block(text, needle) for needle in (
            "private(set) var emulationSessionID: UUID? {", "private var laterDiscs: [String] {", "private func performBootGame(",
            "private func performShutdownAndBoot(", "private func requestShutdownIfNeeded()", "func stopGame()",
            "func didAutoSave()", "private func goOn(", "func startFirstDisc()")]
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "main.swift").write_text(SESSION_DRIVER.replace("PARTS", "\n".join(parts)), encoding="utf-8")
            for flags in [], ["-D", "ARMSX2_APP_STORE"]:
                subprocess.run(["xcrun", "swiftc", *flags, tmp + "/main.swift", "-o", tmp + "/driver"], check=True)
                out = subprocess.run([tmp + "/driver"], check=True, capture_output=True, text=True)
                self.assertEqual(out.stdout, "", flags)
        self.assertIn("bootGame(isoName: game, continuesAtOnce: true)", read(swift("ARMSX2DeepLinkHandler.swift")))

    def test_the_discs_a_playlist_lists(self):
        types = re.search(r"gameExtensionList = (\[.*\])", read(swift("FileImportHandler.swift")))[1]
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            games = root / "games"
            (games / "Sub").mkdir(parents=True)
            (games / "folder.iso").mkdir()
            for name in ("Game (Disc 1).iso", "Game (Disc 2).chd", "Sub/Game (Disc 3).ISO", "game.elf", "song.mp3", "../outside.iso"):
                (games / name).write_text("")
            playlists = {
                # A list made on Windows: byte order mark, CRLF, backslashes and other case.
                "\ufeffgame (disc 1).ISO\r\n\r\n# Game (Disc 3).iso\r\nGame (Disc 2).chd  \r\nsub\\.\\game (disc 3).iso\r\nGame (Disc 1).iso\r\n":
                    ["Game (Disc 1).iso", "Game (Disc 2).chd", "Sub/Game (Disc 3).ISO"],
                "Game (Disc 2).chd\nGone.iso\nfolder.iso\nGame (Disc 1).iso": ["Game (Disc 2).chd", "Game (Disc 1).iso"],
                "Gone.iso\nGame (Disc 2).chd": [],
                "Sub/../../outside.iso": ["../outside.iso"],
                f"{games}/Game (Disc 1).iso\nself.m3u\ngame.elf\nsong.mp3\n../../../../../../../../nowhere.iso": [],
                "": [],
            }
            paths = []
            for i, text in enumerate(playlists):
                paths.append(games / f"{i}.m3u")
                paths[-1].write_bytes(text.encode())
            (root / "main.swift").write_text(
                "\n".join([read(swift("M3uPlaylist.swift")).replace("@objc ", ""),
                           f"enum FileImportHandler {{ static let gameExtensions = Set({types}) }}", DRIVER]), encoding="utf-8")
            subprocess.run(["xcrun", "swiftc", str(root / "main.swift"), "-o", str(root / "driver")], check=True)
            out = subprocess.run([str(root / "driver"), *map(str, paths)], check=True, capture_output=True, text=True)
        expected = ["|".join(str((games / disc).resolve()) for disc in discs) for discs in playlists.values()]
        self.assertEqual(out.stdout.split("\n")[:-1], expected)


if __name__ == "__main__":
    unittest.main()
