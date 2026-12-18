// GSCapture.swift — graphics captures (GS dumps) and report save states
// SPDX-License-Identifier: GPL-3.0+

import Foundation
import UIKit

/// A finished capture's unpacked files and its summary.md lines.
struct GSCaptureFiles: Equatable, Sendable {
    enum Start: Equatable, Sendable {
        case forward
        /// Started from a report save state.
        case state(GSCaptureState.Timing)

        var text: String {
            switch self {
            case .forward: "where the game was"
            case .state(let timing): timing.rawValue
            }
        }
    }

    let folder: URL
    let baseName: String
    var frames = 1
    var vsyncsToOpen = 0
    var runSeconds = 0.0
    var start = Start.forward

    var dump: URL { folder.appendingPathComponent("\(baseName).gs.zst") }
    var picture: URL { folder.appendingPathComponent("\(baseName).png") }
    var driverReport: URL { folder.appendingPathComponent("\(baseName).driver.json") }
    var parts: [URL] { [dump, picture, driverReport].filter { FileManager.default.fileExists(atPath: $0.path) } }
    var bytes: Int64 {
        parts.reduce(0) { $0 + Int64((try? $1.resourceValues(forKeys: [.fileSizeKey]))?.fileSize ?? 0) }
    }

    /// English, like the rest of summary.md.
    func summaryLines() -> [String] {
        var lines = ["Graphics capture: gsdump/\(baseName).gs.zst",
                     "Capture frames: \(frames), opened \(vsyncsToOpen) vsync(s) after the request",
                     String(format: "Capture time: %.2f s of game running", runSeconds),
                     "Capture started from: \(start.text)",
                     "Capture size: \(ByteCountFormatter.string(fromByteCount: bytes, countStyle: .file))"]
        if let data = try? Data(contentsOf: driverReport),
           let report = try? JSONSerialization.jsonObject(with: data) as? [String: Any] {
            let renderer = report["renderer"] as? [String: Any]
            let settings = renderer?["settings"] as? [String: Any] ?? [:]
            func value(_ any: Any?) -> String { any.map { "\($0)" } ?? "?" }
            lines.append("Capture renderer: \(value(renderer?["configured"])), upscale \(value(renderer?["upscale_multiplier"]))")
            lines.append("Capture texture pack: \(value(settings["LoadTextureReplacements"])), shader: \(value(settings["ShaderChainPreset"]).isEmpty ? "none" : value(settings["ShaderChainPreset"]))")
            lines.append("App commit: \(ARMSX2Bridge.appCommit())")
        }
        return lines
    }
}

/// A report save state; `memoryCardMark` is the last memory card write frame when it was saved.
struct GSCaptureState: Equatable, Sendable {
    enum Timing: String, Sendable {
        case pausedMoment = "save state from the paused moment"
        case afterPause = "save state from after the pause (a memory card was busy)"
        case afterCapture = "save state from after a graphics capture ran the game"
    }

    let url: URL
    let timing: Timing
    let memoryCardMark: UInt32
}

enum GSCaptureFailure: Error, Equatable {
    case noGame, busy, tooSoon, noSpace, refused, noFrame, stopped, interrupted, packing

    /// The one plain line the sheet shows.
    var message: String {
        switch self {
        case .noFrame: "The game didn't draw a new frame, so no graphics capture was made."
        case .noSpace: "Not enough free space for a graphics capture."
        case .interrupted: "Stopped. Try again?"
        case .stopped: "The graphics capture was stopped."
        case .tooSoon: "Wait a few seconds before the next graphics capture."
        case .noGame, .busy, .refused, .packing: "The graphics capture could not be made."
        }
    }
}

/// Owns the running capture; while `runsGame` is true the pause menu lets the game run.
@MainActor
@Observable
final class GSCaptureController {
    static let budget: Duration = .seconds(20)
    static let minimumFreeBytes: Int64 = 300 << 20
    static let flickerFrames = 30
    static let flickerStopBytes: Int64 = 40 << 20  // with a save state, stays under Discord's 100 MB
    static let hardcoreGap: TimeInterval = 10

    private(set) var runsGame = false {
        didSet { if runsGame != oldValue { onRunsGameChange?() } }
    }
    /// What the sheet shows while it works.
    private(set) var live: GSCapturePhase?
    private(set) var busy = false
    @ObservationIgnored var onRunsGameChange: (() -> Void)?
    @ObservationIgnored private var abandon: GSCaptureFailure?
    /// A capture ran the game since the pause menu opened, so a new state isn't the paused moment.
    @ObservationIgnored var ranSincePause = false
    @ObservationIgnored private var lastHardcoreCapture: Date?
    @ObservationIgnored private var resignObserver: NSObjectProtocol?

    init() {
        resignObserver = NotificationCenter.default.addObserver(
            forName: UIApplication.willResignActiveNotification, object: nil, queue: .main
        ) { [weak self] _ in
            MainActor.assumeIsolated { self?.interrupt(.interrupted) }
        }
    }

    var hardcore: Bool { ARMSX2Bridge.isRetroAchievementsHardcoreActive() }

    /// Pauses the game now and drops the core's request or dump, so the next capture isn't refused.
    func interrupt(_ reason: GSCaptureFailure = .stopped) {
        guard busy else { return }
        abandon = reason
        runsGame = false
        ARMSX2Bridge.stopGSCapture(discarding: true)
    }

    /// Saves a state into `folder` off the main thread; a busy memory card gives `.busy`.
    func saveState(into folder: URL, timing: GSCaptureState.Timing) async -> Result<GSCaptureState, GSCaptureFailure> {
        let url = folder.appendingPathComponent("\(Self.fileBase()).p2s")
        try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        let path = url.path
        let result = await Task.detached { ARMSX2Bridge.saveReportState(toPath: path) }.value
        switch result {
        case 0: return .success(GSCaptureState(url: url, timing: timing, memoryCardMark: ARMSX2Bridge.memoryCardLastWriteFrame()))
        case 1: return .failure(.busy)
        default: return .failure(.refused)
        }
    }

    /// A state is a fair start for Capture again only while no card was written since it was taken.
    func canStart(from state: GSCaptureState?) -> Bool {
        guard let state, !hardcore else { return false }
        return state.memoryCardMark == ARMSX2Bridge.memoryCardLastWriteFrame()
            && FileManager.default.fileExists(atPath: state.url.path)
    }

    /// Records `frames` frames into a new folder, starting from `state` when it is still a fair start.
    func capture(frames: Int = 1, from state: GSCaptureState? = nil, stopAtBytes: Int64? = nil,
                 buttonsHeld: @escaping () -> Bool = { false }) async -> Result<GSCaptureFiles, GSCaptureFailure> {
        guard !busy else { return .failure(.busy) }
        guard ARMSX2Bridge.isVMRunning() else { return .failure(.noGame) }
        if hardcore, let last = lastHardcoreCapture, Date().timeIntervalSince(last) < Self.hardcoreGap {
            return .failure(.tooSoon)
        }
        let tmp = URL(fileURLWithPath: NSTemporaryDirectory(), isDirectory: true)
        let free = (try? tmp.resourceValues(forKeys: [.volumeAvailableCapacityForImportantUsageKey]))?
            .volumeAvailableCapacityForImportantUsage ?? .max
        guard free >= Self.minimumFreeBytes else { return .failure(.noSpace) }

        busy = true
        abandon = nil
        live = .queued
        defer { busy = false; live = nil }
        if hardcore { lastHardcoreCapture = Date() }

        let folder = tmp.appendingPathComponent("ARMSX2-capture-\(UUID().uuidString)", isDirectory: true)
        try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        var files = GSCaptureFiles(folder: folder, baseName: Self.fileBase(), frames: frames)
        let fail = { (reason: GSCaptureFailure) -> Result<GSCaptureFiles, GSCaptureFailure> in
            try? FileManager.default.removeItem(at: folder)
            return .failure(reason)
        }

        if let state, canStart(from: state), case let path = state.url.path,
           await Task.detached(operation: { ARMSX2Bridge.loadReportState(fromPath: path) }).value {
            files.start = .state(state.timing)
        }
        let base = folder.appendingPathComponent(files.baseName).path
        guard await Task.detached(operation: { ARMSX2Bridge.queueGSCapture(toBase: base, frames: frames) }).value else {
            return fail(.refused)
        }

        // The press that chose this must not reach the game; the neutral pad covers the rest.
        let waitUntil = Date().addingTimeInterval(1)
        while buttonsHeld(), Date() < waitUntil { try? await Task.sleep(for: .milliseconds(8)) }
        // Stopped before the game ran; stop again in case the first stop beat the request.
        if let reason = abandon {
            ARMSX2Bridge.stopGSCapture(discarding: true)
            return fail(reason)
        }

        let clock = ContinuousClock()
        let started = clock.now
        var ranFor: Duration = .zero
        var resumedAt: ContinuousClock.Instant?
        let dumpURL = files.dump
        let status = await GSCaptureRun.run(
            resume: {
                ARMSX2Bridge.setGSCaptureAudioMuted(true)
                ARMSX2Bridge.setGSCapturePadNeutral(true)
                FrameTimeDynamicResolutionController.shared.heldForCapture = true
                resumedAt = clock.now
                ranSincePause = true
                runsGame = true
            },
            pause: {
                runsGame = false
                if let resumedAt { ranFor = clock.now - resumedAt }
                ARMSX2Bridge.setGSCapturePadNeutral(false)
                ARMSX2Bridge.setGSCaptureAudioMuted(false)
                FrameTimeDynamicResolutionController.shared.heldForCapture = false
            },
            status: { [weak self] in
                let status = GSCaptureStatus(native: ARMSX2Bridge.gsCaptureStatus())
                if let phase = status?.phase { self?.live = phase }
                return status
            },
            stopEarly: {
                guard let stopAtBytes else { return false }
                let size = (try? dumpURL.resourceValues(forKeys: [.fileSizeKey]))?.fileSize ?? 0
                return Int64(size) >= stopAtBytes
            },
            stop: { ARMSX2Bridge.stopGSCapture(discarding: false) },
            discard: { ARMSX2Bridge.stopGSCapture(discarding: true) },
            abandoned: { [weak self] in self?.abandon != nil },
            budget: Self.budget,
            now: { clock.now - started },
            sleep: { try? await Task.sleep(for: $0) }
        )
        // Wait for the core to finish or drop the zip before the folder goes.
        let until = clock.now + .seconds(3)
        while GSCaptureStatus(native: ARMSX2Bridge.gsCaptureStatus())?.closed == false, clock.now < until {
            try? await Task.sleep(for: .milliseconds(20))
        }
        if let reason = abandon { return fail(reason) }
        guard status?.framesRecorded == true else { return fail(status?.vsyncsToOpen ?? 0 == 0 ? .noFrame : .packing) }
        files.runSeconds = Double(ranFor.components.seconds) + Double(ranFor.components.attoseconds) / 1e18
        files.vsyncsToOpen = status?.vsyncsToOpen ?? 0

        let zip = folder.appendingPathComponent("\(files.baseName).gs.zip")
        guard FileManager.default.fileExists(atPath: zip.path) else {
            return fail(status?.vsyncsToOpen ?? 0 == 0 ? .noFrame : .packing)
        }
        let zipPath = zip.path
        let folderPath = folder.path
        let unpacked = await Task.detached { ARMSX2Bridge.unpackGSCapture(zipPath, into: folderPath) }.value
        try? FileManager.default.removeItem(at: zip)
        guard unpacked != nil, FileManager.default.fileExists(atPath: files.dump.path) else { return fail(.packing) }
        return .success(files)
    }

    /// `<serial>-<yyyyMMdd-HHmmss>`, the shape every capture file name has.
    static func fileBase() -> String {
        let serial = ARMSX2Bridge.currentDiscIdentity().filter { $0.isLetter || $0.isNumber || $0 == "-" || $0 == "_" }
        return "\(serial.isEmpty ? "game" : serial)-\(SessionStore.format(Date()))"
    }
}
