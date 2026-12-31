// GameSession.swift — The running game: boot, stop, restart and the launch card
// SPDX-License-Identifier: GPL-3.0+

import GameController
import SwiftUI
import UIKit

enum GameplayLaunchCardStyle: Equatable {
    case list
    case grid
    case coverFlow
}

/// Lightweight content used to rebuild the selected library card in SwiftUI.
/// Only the already-decoded cover is retained; the menu hierarchy and full
/// window are never rasterized for the transition.
struct GameplayLaunchTransition: Identifiable {
    let id = UUID()
    let sourceFrame: CGRect
    let cornerRadius: CGFloat
    let style: GameplayLaunchCardStyle
    let gameName: String
    let title: String
    let detail: String
    let coverImage: UIImage?
    let coverSize: CGSize
    let isFavorite: Bool
    let showsGameName: Bool
    let showsGameInfo: Bool
    let showsFavoriteIndicator: Bool
    let usesSingleLineGameName: Bool
    let usesClearGlass: Bool
}

struct PendingJITGameBoot {
    let isoName: String
    let launchTransition: GameplayLaunchTransition?
    let requiresShutdown: Bool
    var automaticallyLoadLastState = true
    /// The state file the game starts from, instead of its last one.
    var saveState: String? = nil
    var continuesAtOnce = false
}

struct EmulationOnlyPresentation: Equatable {
    var showsVirtualControls = false
    var showsQuickMenu = false
    var padLayoutSnapshot: PadLayoutSnapshot?
    var padSkinDescriptor: VPadSkinDescriptor?
    /// The touch buttons are only there until a controller is back.
    var virtualControlsReplaceController = false

    static let minimal = EmulationOnlyPresentation()
}

private enum EmulationOnlyNativeReleaseFlag {
    // Keep these bit positions synchronized with VMManager.h.
    static let patches: UInt = 1 << 0
    static let discordPresence: UInt = 1 << 1
    static let pine: UInt = 1 << 2
    static let achievements: UInt = 1 << 3
    static let inputRecording: UInt = 1 << 4
    static let osd: UInt = 1 << 5
}

@MainActor
@Observable
final class GameSession {
    static let shared = GameSession()

    var runningGameName: String? = nil
    private(set) var vmShutdownPending = false
    /// The core has one disc reader. A game keeps it until its VM is gone, also while it closes.
    var holdsDiscReader: Bool { runningGameName != nil || vmShutdownPending }
    var bootDisclaimerMessage: String?
    private(set) var bootDisclaimerTitle = ""
    private(set) var bootDisclaimerOffersBIOS = false
    var pendingJITGameBoot: PendingJITGameBoot?
    var pendingRestartGame: String?
    private(set) var automaticGameStartupPending: Bool
    @ObservationIgnored private var automaticGameStartupStarted = false
    var gameplayLaunchTransition: GameplayLaunchTransition?
    var gameplayLaunchControlsVisible = true
    var gameplayLaunchBackgroundVisible = false
    /// Serial supplied by the library before the VM has published its CRC.
    /// This lets gameplay resolve a serial-scoped automatic pad assignment on
    /// its very first SwiftUI frame instead of briefly drawing Global Default.
    private(set) var gameplayPadSerial: String?
    /// Library-resolved identity available before the VM publishes its own
    /// settings identity. This prevents the first virtual-pad frame from
    /// falling back to the default layout.
    private(set) var gameplayPadIdentity: PadLayoutGameIdentity?
    /// Changes only when a new VM boot begins. The root gameplay overlay uses
    /// this identity to show startup guidance once per emulation session,
    /// rather than every time GameScreenView remounts after visiting the menu.
    private(set) var emulationSessionID: UUID? {
        didSet {
            userVirtualPadVisible = true
            runtimeShortcutSpeedPercent = nil
            SaveStateAutoSave.shared.restart()
            discs = []
            continueOfferPending = false
            continuesAtOnce = false
            // The library left the last game paused. A restart keeps the pause its menu may hold.
            if currentScreen == .menu { ARMSX2Bridge.setVMPaused(false) }
            deviceSlowdownNoted = false
        }
    }
    /// The game that just booted can offer to go on from its Auto-save, when that is its newest state.
    @ObservationIgnored var continueOfferPending = false
    /// The player chose Continue before the game started, so it goes on without asking.
    @ObservationIgnored var continuesAtOnce = false
    /// Boot names: the discs of the game that was started, then each one that was in the drive. Auto-saves carry the last one's serial.
    @ObservationIgnored var discs: [String] = []
    /// The later discs to start a playlist with, as its newest state was saved there.
    private var laterDiscs: [String] {
        get { UserDefaults.standard.stringArray(forKey: "ARMSX2iOSLaterDiscs") ?? [] }
        set { UserDefaults.standard.set(newValue, forKey: "ARMSX2iOSLaterDiscs") }
    }
    /// The pad toggle and the speed shortcut outlive GameScreenView, which the menu unmounts.
    var userVirtualPadVisible = true
    @ObservationIgnored private(set) var autoProgressiveScanTask: Task<Void, Never>?
    var runtimeShortcutSpeedPercent: Int?
    @ObservationIgnored var deviceSlowdownNoted = false
    var isEmulationOnlyMode: Bool = false
    var emulationOnlyPresentation = EmulationOnlyPresentation.minimal
    private(set) var emulationOnlyStartupReady: Bool = false
    private var emulationOnlyTransitionTask: Task<Void, Never>?
    private var emulationOnlyActivationInFlight = false
    private var pendingEmulationOnlyPresentation: EmulationOnlyPresentation?

    @ObservationIgnored private var pendingBootAction: (() -> Void)?
    @ObservationIgnored private var bootAfterScan: Task<Void, Never>?
    @ObservationIgnored private var leaveSave = 0
    @ObservationIgnored private var stopWatch: Task<Void, Never>?
    @ObservationIgnored private var stopIsStuck = false
    @ObservationIgnored private var shutdownObserver: NSObjectProtocol?

    @ObservationIgnored private var autoBootObserver: NSObjectProtocol?
    @ObservationIgnored private var emulationOnlyStartupReadyObserver: NSObjectProtocol?

    private var currentScreen: AppState.Screen {
        get { AppState.shared.currentScreen }
        set { AppState.shared.currentScreen = newValue }
    }

    private func restoreMenuSystemChrome() { AppState.shared.restoreMenuSystemChrome() }
    private var settings: SettingsStore { SettingsStore.shared }

    private init() {
        // Read only persisted boot policy here, never SettingsStore.shared:
        // singleton initialization can itself reach AppState.
        automaticGameStartupPending = SettingsStore._automaticLoadLastGameConfig.load()
        shutdownObserver = NotificationCenter.default.addObserver(
            forName: .ARMSX2iOSVMDidShutdown,
            object: nil, queue: .main
        ) { [weak self] note in
            let bootFailure = note.userInfo?["bootFailure"] as? String
            let detail = note.userInfo?["detail"] as? String ?? ""
            MainActor.assumeIsolated {
                let stopRequested = self?.vmShutdownPending == true
                self?.reset()
                if let action = self?.pendingBootAction {
                    // A restart is one continuous menu session. Keep the current
                    // running identity until bootGame/bootBIOS replaces it so the
                    // Now Running glass card never disappears between VMs.
                    self?.pendingBootAction = nil
                    action()
                } else {
                    // No pending reboot — return to menu (VM crash / normal shutdown)
                    self?.runningGameName = nil
                    self?.gameplayPadSerial = nil
                    self?.gameplayPadIdentity = nil
                    self?.restoreMenuSystemChrome()
                    self?.currentScreen = .menu
                    // Reads the discs that were added while the game had the disc reader.
                    GameLibraryModel.shared.scheduleLibraryReload(after: .milliseconds(80), autoDownloadExternalCovers: true)
                    if let bootFailure, !stopRequested {
                        self?.presentBootFailure(bootFailure, detail: detail)
                    }
                }
            }
        }

        // Synchronize SwiftUI state when the native auto-boot path starts a VM.
        autoBootObserver = NotificationCenter.default.addObserver(
            forName: .ARMSX2iOSAutoBootDidStart,
            object: nil, queue: .main
        ) { [weak self] _ in MainActor.assumeIsolated {
            self?.isEmulationOnlyMode = false
            self?.emulationOnlyPresentation = .minimal
            self?.emulationOnlyStartupReady = false
            self?.cancelGameplayLaunchTransition()
            self?.releaseMenuBackgroundResourcesForGameplay()
            self?.runningGameName = "AutoBoot"
            self?.emulationSessionID = UUID()
            self?.currentScreen = .playing
        } }

        emulationOnlyStartupReadyObserver = NotificationCenter.default.addObserver(
            forName: .ARMSX2iOSEmulationOnlyStartupReady,
            object: nil, queue: .main
        ) { [weak self] _ in MainActor.assumeIsolated {
            self?.emulationOnlyStartupReady = true
        } }

        for name in [Notification.Name.GCControllerDidConnect, .GCControllerDidDisconnect] {
            NotificationCenter.default.addObserver(forName: name, object: nil, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { self?.updateEmulationOnlyTouchControls() }
            }
        }
    }

    /// Clears what a VM shutdown ends, whether or not a restart is queued behind it.
    func reset() {
        // Also when the VM stopped by itself: an Undo must not reach the next game.
        SaveStateUndoModel.shared.finish()
        vmShutdownPending = false
        stopWatch?.cancel()
        if stopIsStuck {
            stopIsStuck = false
            bootDisclaimerMessage = nil
        }
        cancelGameplayLaunchTransition()
        isEmulationOnlyMode = false
        emulationOnlyPresentation = .minimal
        emulationOnlyStartupReady = false
    }

    /// A cold-launch URL or explicit test boot takes precedence over resume.
    func suppressAutomaticGameStartup() {
        automaticGameStartupStarted = true
        automaticGameStartupPending = false
    }

    /// Call immediately before a library boot. The value deliberately survives
    /// JIT and shutdown gates so the accepted skin is ready before GameScreenView
    /// mounts; the VM's canonical serial/CRC takes over once available.
    func prepareGameplayPadSelection(
        forSerial rawSerial: String?,
        crc rawCRC: String? = nil
    ) {
        let serial = PadLayoutGameIdentity.normalizedSerial(rawSerial)
        gameplayPadSerial = serial.isEmpty ? nil : serial
        gameplayPadIdentity = PadLayoutGameIdentity(
            serial: serial,
            crc: rawCRC
        )
    }

    @MainActor
    func startAutomaticGameIfNeeded() {
        guard automaticGameStartupPending, !automaticGameStartupStarted else { return }
        automaticGameStartupStarted = true
        guard currentScreen == .menu, runningGameName == nil else {
            automaticGameStartupPending = false
            return
        }
        // Older versions kept only BootISO; it stands in until a game boot records LastGame.
        let legacyGame = SettingsStore._bootISOConfig.load()
        let game = SettingsStore._lastGameConfig.load(default: legacyGame)
        guard !game.isEmpty, ARMSX2Bridge.canResolveISO(game) else {
            automaticGameStartupPending = false
            if !game.isEmpty {
                presentBootDisclaimer("Automatic Load Last Game",
                    ["The last game is no longer available. Reconnect its storage or choose another game."])
            }
            return
        }
        if !bootGame(isoName: game), pendingJITGameBoot == nil {
            automaticGameStartupPending = false
        }
    }

    // The App Store build has no JIT to ask for.
    private var needsJITWarning: Bool {
        !ARMSX2Bridge.isJITAvailable() && !ARMSX2Bridge.isAppStoreBuild()
    }

    @MainActor
    func resumeAutomaticGameAfterJITIfReady() {
        guard automaticGameStartupPending, pendingJITGameBoot != nil,
              ARMSX2Bridge.isJITAvailable() else { return }
        continuePendingJITGameBoot()
    }

    @discardableResult
    func bootGame(
        isoName: String,
        launchTransition: GameplayLaunchTransition? = nil,
        saveState: String? = nil,
        continuesAtOnce: Bool = false
    ) -> Bool {
        // Booting under a live VM rewrites its settings and breaks its disc reads.
        if runningGameName != nil {
            pendingRestartGame = isoName
            // The question about it is asked over the library only.
            if currentScreen == .playing { returnToMenu() }
            return false
        }
        guard requireBootableBIOS() else { return false }
        guard !needsJITWarning else {
            pendingJITGameBoot = PendingJITGameBoot(
                isoName: isoName,
                launchTransition: launchTransition,
                requiresShutdown: false,
                saveState: saveState,
                continuesAtOnce: continuesAtOnce
            )
            return false
        }

        return performBootGame(
            isoName: isoName,
            launchTransition: launchTransition,
            saveState: saveState,
            continuesAtOnce: continuesAtOnce
        )
    }

    @discardableResult
    private func performBootGame(
        isoName: String,
        launchTransition: GameplayLaunchTransition?,
        automaticallyLoadLastState: Bool = true,
        saveState: String? = nil,
        continuesAtOnce: Bool = false
    ) -> Bool {
        // The library may reappear before the CPU finishes closing its disc.
        // Queue the whole preparation (including shader metadata), not merely
        // the final native boot request. No timing delay is needed.
        let again = { [self] in
            _ = performBootGame(
                isoName: isoName,
                launchTransition: launchTransition,
                automaticallyLoadLastState: automaticallyLoadLastState,
                saveState: saveState,
                continuesAtOnce: continuesAtOnce
            )
        }
        if vmShutdownPending {
            guard !stopIsStuck else {
                presentStuckStop()
                return false
            }
            pendingBootAction = again
            return true
        }
        bootAfterScan?.cancel()
        bootAfterScan = nil
        if let scan = GameLibraryModel.shared.gameLibraryActivity.cancelLoad() {
            // Reading this game's disc now would freeze the app until the scan lets go of its image.
            bootAfterScan = Task {
                await scan.value
                if !Task.isCancelled { again() }
            }
            return true
        }
        let startsWithoutMenu = automaticGameStartupPending
        Task { @MainActor in
            if startsWithoutMenu {
                // Direct startup has no menu music to carry through a card zoom.
                MenuAudioPackManager.shared.playEvent(.launchGame)
            } else {
                MenuAudioPackManager.shared.beginGameLaunch(
                    hasVisualTransition: launchTransition != nil
                )
            }
        }
        pendingJITGameBoot = nil
        bootDisclaimerMessage = nil
        isEmulationOnlyMode = false
        emulationOnlyPresentation = .minimal
        emulationOnlyStartupReady = false
        gameplayLaunchTransition = launchTransition
        gameplayLaunchControlsVisible = launchTransition == nil
        gameplayLaunchBackgroundVisible = launchTransition != nil
        // Launches that know only the ISO name get the pad identity before GameScreenView mounts.
        let padSettings = ARMSX2Bridge.gameSettings(forISO: isoName)
        prepareGameplayPadSelection(
            forSerial: gameplayPadSerial ?? (padSettings[.serial] as? String),
            crc: (padSettings[.crc] as? String)
        )
        if launchTransition == nil {
            releaseMenuBackgroundResourcesForGameplay()
        }
#if !ARMSX2_APP_STORE
        Task { @MainActor in
            StikDebugLauncher.autoOpenIfNeeded(reason: "game boot")
        }
#endif
        // Before bootISO, which reads the per-game file and its absolute preset path.
        PerGameShaderSelection.repair(forISO: isoName)
        // Restart Game is a wish to begin again, unless states load by themselves.
        let restarts = runningGameName.map { $0 == isoName || discs.contains(isoName) } ?? false
        let goesOn = automaticallyLoadLastState && saveState == nil && (!restarts || settings.automaticLoadLastSaveState)
        // A later disc of a playlist only starts to load its state.
        let playlist = ARMSX2Bridge.discNames(forGame: isoName)
        let disc = (goesOn ? playlist.first(where: laterDiscs.contains) : nil) ?? playlist.first ?? isoName
        ARMSX2Bridge.bootISO(disc, ofGame: isoName)
        ARMSX2Bridge.prepareGameRenderViewForCurrentRenderer()
#if ARMSX2_PS2_MODE
        if let gameplayPadSerial { PS2History.record(serial: gameplayPadSerial) }
#endif
        runningGameName = isoName
        GameLibraryModel.shared.arrangement.recordStart(of: isoName)
        emulationSessionID = UUID()
        discs = playlist + [disc]
        continueOfferPending = goesOn
        self.continuesAtOnce = continuesAtOnce
        currentScreen = .playing
        automaticGameStartupPending = false
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.05) {
            ARMSX2Bridge.requestVMBoot(loadLastSaveState: automaticallyLoadLastState, saveStatePath: saveState)
        }
        if SettingsStore.shared.autoProgressiveScan {
            holdProgressiveScanButtons()
        }
        return true
    }

    /// Holds Triangle and Cross through the boot, the combo some games look for before they
    /// offer 480p. Pressed again every 0.2 s until the game's own program has run 3 s, so the
    /// pad starting up cannot drop it, then let go 30 s in and never held past a minute.
    private func holdProgressiveScanButtons() {
        autoProgressiveScanTask?.cancel()
        let session = emulationSessionID
        autoProgressiveScanTask = Task { @MainActor [weak self] in
            let step = Duration.milliseconds(200)
            var waited = Duration.zero
            while !ARMSX2Bridge.isVMRunning() {
                guard waited < .seconds(15), !Task.isCancelled else { return }
                try? await Task.sleep(for: step)
                waited += step
            }
            // A loaded save state is past the boot, and the held buttons would land in the game.
            guard !ARMSX2Bridge.saveStateLoadedSinceBoot() else { return }
            defer {
                ARMSX2Bridge.setPadButton(.triangle, pressed: false)
                ARMSX2Bridge.setPadButton(.cross, pressed: false)
            }
            var held = Duration.zero
            var sinceGameStart: Duration?
            while held < .seconds(60), !Task.isCancelled,
                  self?.emulationSessionID == session, ARMSX2Bridge.isVMRunning(),
                  !ARMSX2Bridge.saveStateLoadedSinceBoot() {
                if (sinceGameStart ?? .zero) < .seconds(3) {
                    ARMSX2Bridge.setPadButton(.triangle, pressed: true)
                    ARMSX2Bridge.setPadButton(.cross, pressed: true)
                }
                try? await Task.sleep(for: step)
                if ARMSX2Bridge.isVMPaused() { continue }
                held += step
                if ARMSX2Bridge.isGameExecutableRunning() {
                    sinceGameStart = sinceGameStart.map { $0 + step } ?? .zero
                    if let sinceGameStart, sinceGameStart >= .seconds(30) { break }
                }
            }
        }
    }

    @discardableResult
    func bootBIOSOnly() -> Bool {
        guard requireBootableBIOS() else { return false }
        if vmShutdownPending {
            guard !stopIsStuck else {
                presentStuckStop()
                return false
            }
            pendingBootAction = { [weak self] in self?.bootBIOSOnly() }
            return true
        }

        bootAfterScan?.cancel()
        bootAfterScan = nil
        GameLibraryModel.shared.gameLibraryActivity.cancelLoad()
        isEmulationOnlyMode = false
        gameplayPadSerial = nil
        gameplayPadIdentity = nil
        bootDisclaimerMessage = nil
        emulationOnlyPresentation = .minimal
        emulationOnlyStartupReady = false
        cancelGameplayLaunchTransition()
        releaseMenuBackgroundResourcesForGameplay()
#if !ARMSX2_APP_STORE
        Task { @MainActor in
            StikDebugLauncher.autoOpenIfNeeded(reason: "BIOS boot")
        }
#endif
        SettingsStore._bootISOConfig.write("")
        ARMSX2Bridge.prepareGameRenderViewForCurrentRenderer()
        runningGameName = "BIOS"
        emulationSessionID = UUID()
        currentScreen = .playing
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.05) {
            ARMSX2Bridge.requestVMBoot()
        }
        return true
    }

    /// Drops a queued reboot, so stopping mid Restart Game quits instead of booting the game again.
    func cancelPendingBoot() {
        pendingBootAction = nil
    }

    func returnToMenu() {
        ARMSX2Bridge.setVMPaused(true)
        cancelGameplayLaunchTransition()
        restoreMenuSystemChrome()
        currentScreen = .menu
        // Notify the UIKit host to restore the menu presentation.
        NotificationCenter.default.post(name: .ARMSX2iOSReturnToMenu, object: nil)
    }

    func returnToGame() {
        if runningGameName != nil {
            cancelGameplayLaunchTransition()
            releaseMenuBackgroundResourcesForGameplay()
            // Make the hosting surface transparent before revealing Metal output.
            NotificationCenter.default.post(name: .ARMSX2iOSEnterGameScreen, object: nil)
            currentScreen = .playing
            // The icon's shortcut comes before the app is active, while a game that finishes its card is still to be paused again.
            SaveStateAutoSave.shared.appReturns()
            ARMSX2Bridge.setVMPaused(false)
        }
    }

    func shutdownAndBoot(
        isoName: String,
        launchTransition: GameplayLaunchTransition? = nil,
        automaticallyLoadLastState: Bool = true,
        saveState: String? = nil
    ) {
        guard requireBootableBIOS() else { return }
        guard !needsJITWarning else {
            pendingJITGameBoot = PendingJITGameBoot(
                isoName: isoName,
                launchTransition: launchTransition,
                requiresShutdown: true,
                automaticallyLoadLastState: automaticallyLoadLastState,
                saveState: saveState
            )
            return
        }
        performShutdownAndBoot(
            isoName: isoName,
            launchTransition: launchTransition,
            automaticallyLoadLastState: automaticallyLoadLastState,
            saveState: saveState
        )
    }

    func continuePendingJITGameBoot() {
        guard let request = pendingJITGameBoot else { return }
        pendingJITGameBoot = nil
        guard requireBootableBIOS() else {
            automaticGameStartupPending = false
            return
        }

        if request.requiresShutdown {
            performShutdownAndBoot(
                isoName: request.isoName,
                launchTransition: request.launchTransition,
                automaticallyLoadLastState: request.automaticallyLoadLastState,
                saveState: request.saveState
            )
        } else {
            performBootGame(
                isoName: request.isoName,
                launchTransition: request.launchTransition,
                automaticallyLoadLastState: request.automaticallyLoadLastState,
                saveState: request.saveState,
                continuesAtOnce: request.continuesAtOnce
            )
        }
    }

    func cancelPendingJITGameBoot() {
        pendingJITGameBoot = nil
        automaticGameStartupPending = false
    }

    private func performShutdownAndBoot(
        isoName: String,
        launchTransition: GameplayLaunchTransition?,
        automaticallyLoadLastState: Bool = true,
        saveState: String? = nil
    ) {
        pendingBootAction = { [weak self] in
            self?.performBootGame(
                isoName: isoName,
                launchTransition: launchTransition,
                automaticallyLoadLastState: automaticallyLoadLastState,
                saveState: saveState
            )
        }
        requestShutdownIfNeeded()
    }

    func shutdownAndBootBIOS() {
        guard requireBootableBIOS() else { return }
        pendingBootAction = { [weak self] in
            self?.bootBIOSOnly()
        }
        requestShutdownIfNeeded()
    }

    func didAutoSave() {
        guard !vmShutdownPending, runningGameName != nil else { return }
        goOn(with: discs.last)
    }

    private func goOn(with disc: String?) {
        laterDiscs = laterDiscs.filter { !discs.contains($0) } + [disc == discs.first ? nil : disc].compactMap(\.self)
    }

    /// When the state of a playlist's later disc is not loaded after all.
    func startFirstDisc() {
        guard let runningGameName, !vmShutdownPending, discs.last != discs.first else { return }
        performShutdownAndBoot(isoName: runningGameName, launchTransition: nil, automaticallyLoadLastState: false)
        goOn(with: nil)
    }

    private func requestShutdownIfNeeded() {
        if let bootAfterScan {
            // The last game is gone and the next one waits for the scan, so no VM is left to answer a stop.
            bootAfterScan.cancel()
            self.bootAfterScan = nil
            NotificationCenter.default.post(name: .ARMSX2iOSVMDidShutdown, object: nil)
            return
        }
        guard !vmShutdownPending else { return }
        vmShutdownPending = true
        goOn(with: settings.automaticLoadLastSaveState || settings.autoSaveEnabled && settings.autoSaveOnLeave ? discs.last : nil)
        watchStop()
        Task { @MainActor in
            // Undo can't reach a closed game, so a deleted state goes for good now.
            SaveStateUndoModel.shared.finish()
            let settings = SettingsStore.shared
            guard settings.autoSaveEnabled, settings.autoSaveOnLeave else { return ARMSX2Bridge.requestVMStop() }
            leaveSave &+= 1
            let id = leaveSave
            SaveStateAutoSave.shared.save(leaving: true) { _ in self.stopAfterLeaveSave(id) }
            // Stop never waits long on a save stuck behind other work.
            try? await Task.sleep(for: .seconds(2))
            stopAfterLeaveSave(id)
        }
    }

    /// A core that hangs never answers the stop, and nothing can end its thread from outside.
    private func watchStop() {
        // A game that is still starting finishes that first.
        let limit = ARMSX2Bridge.isVMRunning() ? 10 : Int(EndingThresholds.stuckBootSeconds)
        stopWatch = Task { @MainActor in
            // Second by second, as time the app spends suspended would use up one long sleep.
            for _ in 0..<limit {
                try? await Task.sleep(for: .seconds(1))
                guard !Task.isCancelled else { return }
            }
            stopIsStuck = true
            runningGameName = nil
            if currentScreen == .playing {
                restoreMenuSystemChrome()
                currentScreen = .menu
            }
            presentStuckStop()
        }
    }

    private func stopAfterLeaveSave(_ id: Int) {
        guard leaveSave == id else { return }
        leaveSave &+= 1
        ARMSX2Bridge.requestVMStop()
    }

    /// Retire the menu identity immediately, but keep the native shutdown gate
    /// until VMDidShutdown. Reopening a card queues one boot behind that gate.
    func stopGame() {
        cancelPendingBoot()
        requestShutdownIfNeeded()
        runningGameName = nil
        gameplayPadSerial = nil
        gameplayPadIdentity = nil
    }

    func resetCurrentVM() {
        guard let runningGameName else { return }

        if runningGameName == "BIOS" {
            shutdownAndBootBIOS()
        } else {
            // Restart Game must remain a clean boot, not resume the old state.
            shutdownAndBoot(isoName: runningGameName, automaticallyLoadLastState: false)
        }
    }

    /// Records the reduced presentation for the active VM. The state deliberately
    /// survives a temporary return to the menu and is reset only by VM shutdown or
    /// the start of a new VM.
    func enterEmulationOnlyMode(presentation: EmulationOnlyPresentation) {
        guard emulationOnlyStartupReady else { return }
        emulationOnlyPresentation = presentation
        isEmulationOnlyMode = true
        updateEmulationOnlyTouchControls()
    }

    /// Without a controller the touch buttons are the only way to play, whatever the mode released.
    private func updateEmulationOnlyTouchControls() {
        guard isEmulationOnlyMode else { return }
        guard GCController.controllers().isEmpty else {
            if emulationOnlyPresentation.virtualControlsReplaceController {
                emulationOnlyPresentation.showsVirtualControls = false
            }
            return
        }
        guard !emulationOnlyPresentation.showsVirtualControls else { return }
        let layouts = PadLayoutPresetStore.shared
        emulationOnlyPresentation.padLayoutSnapshot = layouts.effectiveSnapshot(
            for: gameplayPadIdentity, fallbackSerial: gameplayPadSerial
        )
        emulationOnlyPresentation.padSkinDescriptor = layouts.effectiveSkinDescriptor(
            for: gameplayPadIdentity, fallbackSerial: gameplayPadSerial, using: .shared
        )
        emulationOnlyPresentation.virtualControlsReplaceController = true
        emulationOnlyPresentation.showsVirtualControls = true
    }

    @MainActor
    func enterEmulationOnlyModeIfReady(
        presentation makePresentation: @escaping @MainActor () -> EmulationOnlyPresentation
    ) {
        guard settings.emulationOnlyModeEnabled,
              emulationOnlyStartupReady,
              !isEmulationOnlyMode,
              ARMSX2Bridge.isVMRunning(),
              emulationOnlyTransitionTask == nil,
              !emulationOnlyActivationInFlight
        else {
            return
        }

        let delaySeconds = settings.emulationOnlyModeDelaySeconds
        guard delaySeconds > 0 else {
            activateEmulationOnlyModeIfReady(presentation: makePresentation)
            return
        }

        emulationOnlyTransitionTask = Task { @MainActor in
            do {
                try await Task.sleep(nanoseconds: UInt64(delaySeconds) * 1_000_000_000)
            } catch {
                return
            }

            guard !Task.isCancelled else { return }
            emulationOnlyTransitionTask = nil
            activateEmulationOnlyModeIfReady(presentation: makePresentation)
        }
    }

    @MainActor
    private func activateEmulationOnlyModeIfReady(
        presentation makePresentation: @MainActor () -> EmulationOnlyPresentation
    ) {
        guard settings.emulationOnlyModeEnabled,
              emulationOnlyStartupReady,
              !isEmulationOnlyMode,
              ARMSX2Bridge.isVMRunning(),
              !emulationOnlyActivationInFlight
        else {
            return
        }

        pendingEmulationOnlyPresentation = makePresentation()
        emulationOnlyActivationInFlight = true
        ARMSX2Bridge.releaseNonEmulationResources(emulationOnlyNativeReleaseFlags)
    }

    /// True when a native emulation-only VM needs its presentation back; the view then finishes it.
    @MainActor
    func restoreEmulationOnlyPresentation(
        _ makePresentation: () -> EmulationOnlyPresentation
    ) -> Bool {
        guard ARMSX2Bridge.isVMRunning(),
              ARMSX2Bridge.isEmulationOnlyModeActive(),
              !isEmulationOnlyMode
        else {
            return false
        }

        pendingEmulationOnlyPresentation = makePresentation()
        emulationOnlyActivationInFlight = true
        return true
    }

    /// Takes the activation the native release answered, or nil when it no longer applies.
    @MainActor
    func takeEmulationOnlyActivation() -> EmulationOnlyPresentation? {
        guard emulationOnlyActivationInFlight,
              let presentation = pendingEmulationOnlyPresentation
        else {
            return nil
        }

        emulationOnlyActivationInFlight = false
        pendingEmulationOnlyPresentation = nil
        guard ARMSX2Bridge.isVMRunning(),
              emulationOnlyStartupReady
        else {
            return nil
        }
        return presentation
    }

    @MainActor
    func finishEmulationOnlyActivation(_ presentation: EmulationOnlyPresentation) {
        if !presentation.showsVirtualControls {
            ARMSX2VirtualPadMaskImageCache.releaseForEmulationOnlyMode()
        }
        GameEventHaptics.shared.releaseForEmulationOnlyMode()
        PatchStore.shared.releasePresentationResources()
        if settings.emulationOnlyClearNetworkCache {
            URLCache.shared.removeAllCachedResponses()
        }
        if settings.emulationOnlyDisableFramePacing {
            FrameTimeDynamicResolutionController.shared.suspendForEmulationOnlyMode()
        }

        if UIApplication.shared.applicationState == .active { ARMSX2Bridge.setVMPaused(false) }
        enterEmulationOnlyMode(presentation: presentation)
    }

    @MainActor
    func cancelEmulationOnlyTransition() {
        emulationOnlyTransitionTask?.cancel()
        emulationOnlyTransitionTask = nil
    }

    /// The game screen leaving drops a pending activation too, as its own state did.
    func dropEmulationOnlyTransition() {
        cancelEmulationOnlyTransition()
        emulationOnlyActivationInFlight = false
        pendingEmulationOnlyPresentation = nil
    }

    private var emulationOnlyNativeReleaseFlags: UInt {
        var flags: UInt = 0
        if settings.emulationOnlyDisablePatches { flags |= EmulationOnlyNativeReleaseFlag.patches }
        if settings.emulationOnlyDisableDiscordPresence { flags |= EmulationOnlyNativeReleaseFlag.discordPresence }
        if settings.emulationOnlyDisablePINE { flags |= EmulationOnlyNativeReleaseFlag.pine }
        if settings.emulationOnlyDisableRetroAchievements { flags |= EmulationOnlyNativeReleaseFlag.achievements }
        if settings.emulationOnlyDisableInputRecording { flags |= EmulationOnlyNativeReleaseFlag.inputRecording }
        if settings.emulationOnlyDisableOSD { flags |= EmulationOnlyNativeReleaseFlag.osd }
        return flags
    }

    func revealGameplayLaunchControls() {
        gameplayLaunchControlsVisible = true
        gameplayLaunchBackgroundVisible = false
    }

    func completeGameplayLaunchTransition(id: UUID) {
        guard gameplayLaunchTransition?.id == id else { return }
        gameplayLaunchTransition = nil
        gameplayLaunchControlsVisible = true
        gameplayLaunchBackgroundVisible = false
        releaseMenuBackgroundResourcesForGameplay()
    }

    func cancelGameplayLaunchTransition() {
        gameplayLaunchTransition = nil
        gameplayLaunchControlsVisible = true
        gameplayLaunchBackgroundVisible = false
    }

    @discardableResult
    private func requireBootableBIOS() -> Bool {
        guard ARMSX2Bridge.hasBIOS() else {
            presentMissingBIOS()
            return false
        }
        return true
    }

    private func presentMissingBIOS() {
        presentBootDisclaimer("No BIOS Found",
            ["Import a PS2 BIOS dump to enable booting.", "BIN, ROM (dumped from your own PS2)"],
            offersBIOS: true)
    }

    private func presentStuckStop() {
        presentBootDisclaimer("The last game did not close", [Self.reopenAdvice])
    }

    private static let reopenAdvice = "Close ARMSX2 in the app switcher, then open it again."

    /// `reason` comes from the VM thread, `detail` is the core's own English sentence.
    private func presentBootFailure(_ reason: String, detail: String) {
        switch reason {
        case "biosMissing":
            presentMissingBIOS()
        case "biosUnusable":
            presentBootDisclaimer("Boot failed", ["The chosen BIOS is damaged or not from a PS2. Choose another one or import it again."],
                offersBIOS: true)
        case "gameMissing":
            presentBootDisclaimer("Game Not Found",
                ["This game file is no longer available. Refresh the library or import it again."])
        case "disc":
            presentBootDisclaimer("Boot failed",
                ["The game file is damaged or not a PS1 or PS2 disc. Copy it to your device again."])
        case "memory":
            presentBootDisclaimer("Boot failed", ["Likely out of memory", Self.reopenAdvice])
        default:
            presentBootDisclaimer("Boot failed", [detail, Self.reopenAdvice])
        }
    }

    private func presentBootDisclaimer(_ title: String, _ lines: [String], offersBIOS: Bool = false) {
        bootDisclaimerTitle = title
        bootDisclaimerOffersBIOS = offersBIOS
        bootDisclaimerMessage = lines.filter { !$0.isEmpty }.map { settings.localized($0) }.joined(separator: "\n\n")
    }

    private func releaseMenuBackgroundResourcesForGameplay() {
        NotificationCenter.default.post(
            name: AppState.releaseMenuBackgroundResourcesNotification,
            object: nil
        )
    }

    func currentRuntimeGameName(gameMenuAvailable: Bool) -> String? {
        currentRuntimeBootName(gameMenuAvailable: gameMenuAvailable).map { ($0 as NSString).lastPathComponent }
    }

    /// The name the library shows.
    func currentRuntimeGameTitle(gameMenuAvailable: Bool) -> String? {
        currentRuntimeBootName(gameMenuAvailable: gameMenuAvailable).map { GameDisplayNameStore.shared.displayName(for: $0) }
    }

    /// Asked before a start that closes what runs now. Without a name the BIOS starts.
    func replaceRunningQuestion(startsWith game: String?) -> String {
        String(
            format: SettingsStore.shared.localized("%@ is running. Close it and start %@? Unsaved progress will be lost."),
            currentRuntimeGameTitle(gameMenuAvailable: false) ?? "BIOS",
            game.map(GameDisplayNameStore.shared.displayName(for:)) ?? "BIOS"
        )
    }

    private func currentRuntimeBootName(gameMenuAvailable: Bool) -> String? {
        if let gameName = normalizedRuntimeGameName(runningGameName) {
            return gameName
        }

        // BIOS alone has no game name until a disc makes gameMenuAvailable true.
        if runningGameName == "BIOS" && !gameMenuAvailable {
            return nil
        }

        if let gameName = normalizedRuntimeGameName(ARMSX2Bridge.currentGameISOName()) {
            return gameName
        }

        if let gameName = normalizedRuntimeGameName(ARMSX2Bridge.currentISOPath()) {
            return gameName
        }

        return normalizedRuntimeGameName(SettingsStore._bootISOConfig.load())
    }

    private func normalizedRuntimeGameName(_ value: String?) -> String? {
        guard var value = value?.trimmingCharacters(in: .whitespacesAndNewlines),
              !value.isEmpty else {
            return nil
        }

        value = value.trimmingCharacters(in: CharacterSet(charactersIn: "\"'"))
        let fileName = (value as NSString).lastPathComponent
        guard !fileName.isEmpty,
              fileName != "BIOS",
              fileName != "AutoBoot" else {
            return nil
        }

        return value
    }

    /// Boot names, as in the library: a local disc's file name, an external disc's path.
    /// `own` are the discs of the running game's playlist, in its order.
    nonisolated static func readDiscSwapNames() -> (own: [String], others: Set<String>) {
        let current = ARMSX2Bridge.currentGameISOName() ?? ""
        var own: [String] = [], others: Set<String> = []
        for entry in ARMSX2Bridge.availableISOEntries() {
            guard let path = entry[.path] as? String, !path.lowercased().hasSuffix(".elf") else { continue }
            let discs = (entry[.discs] as? [String] ?? [path]).map(ARMSX2Bridge.libraryName(forPath:))
            if own.isEmpty, discs.count > 1, discs.contains(current) { own = discs } else { others.formUnion(discs) }
        }
        return (own, others.subtracting(own))
    }
}
