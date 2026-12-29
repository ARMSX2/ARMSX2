// PS2Mode.swift — the library replaced by the PS2's own menu
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation
import Observation
import SwiftUI

/// PS2 Mode: the PS2's own menu software rebuilt from the user's BIOS, in place of the library.
/// Entered from the library's top bar with the console's boot, and remembered: an app closed in
/// PS2 Mode starts in it again, and the PS2 boot then plays in place of the app's own intro.
@MainActor
@Observable
final class PS2Mode {
    static let shared = PS2Mode()
    private static let activeKey = "ps2.mode.active"

    private(set) var session: PS2Session?
    /// The black the shutdown draws over everything (0...1).
    private(set) var curtain = 0.0
    /// Its menu is up over a game, whose touch buttons are away then: that menu may be see-through.
    var isOverGame = false
    @ObservationIgnored private var isLeaving = false

    var isActive: Bool { session != nil }

    private init() {
        if UserDefaults.standard.bool(forKey: Self.activeKey) { open() }
    }

    func enter() {
        guard !isActive else { return }
        open()
        if isActive { MenuAudioPackManager.shared.silenceUntilIntro() }
    }

    /// The console going off: the picture fades to black with the music, and after a moment
    /// `showIntro` puts the app's intro under the black, which then lifts.
    func leave(showIntro: @escaping @MainActor () -> Void) {
        guard let session, !isLeaving else { return }
        isLeaving = true
        UserDefaults.standard.set(false, forKey: Self.activeKey)
        session.audio.stopMusic()
        withAnimation(.timingCurve(0.4, 0, 0.2, 1, duration: 1.3)) { curtain = 1 }
        Task {
            try? await Task.sleep(for: .seconds(2))
            // Both hold the view, which holds the session.
            (session.menus.present, session.menus.askForFile, session.scene.onExit) = ({ _ in }, { _ in }, {})
            self.session = nil
            showIntro()
            withAnimation(.timingCurve(0.4, 0, 0.2, 1, duration: 0.7)) { curtain = 0 }
            isLeaving = false
        }
    }

    /// The app's own menu events sound as the BIOS's effects here; false outside PS2 Mode.
    func play(_ event: MenuAudioPackManager.Event) -> Bool {
        guard let session else { return false }
        let effect: PS2Audio.Effect = switch event {
        case .navigation: .step
        case .select, .toggle, .launchGame, .contextMenu: .enter
        case .return, .stoppingGame: .back
        case .tabTransition: .sideways
        case .achievementToast, .uiToast, .noJIT: .open
        }
        session.audio.play(effect, for: "\(event)")
        return true
    }

    private func open() {
        let chosen = ARMSX2Bridge.defaultBIOSName()
        let name = chosen.isEmpty ? ARMSX2Bridge.availableBIOSInfos().first(where: \.valid)?.fileName : chosen
        let url = URL(fileURLWithPath: ARMSX2Bridge.biosDirectory()).appendingPathComponent(name ?? "")
        if name == nil || !FileManager.default.fileExists(atPath: url.path) {
            refuse("PS2 Mode needs a PS2 BIOS.")
        } else if let bios = PS2Bios(url: url), let session = PS2Session(bios) {
            self.session = session
            UserDefaults.standard.set(true, forKey: Self.activeKey)
        } else {
            refuse("PS2 Mode can't read the menus in this BIOS. Choose another BIOS to use PS2 Mode.")
        }
    }

    /// Said, and back to the library, never a black screen with no word of why.
    private func refuse(_ message: String) {
        ps2ModeLog("refused: \(message)")
        UserDefaults.standard.set(false, forKey: Self.activeKey)
        // Not while this object is still being made.
        Task {
            let settings = SettingsStore.shared
            ControllerPrompt.shared.ask(settings.localized("PS2 Mode"), message: settings.localized(message), actions: [.ok])
        }
    }
}
#endif
