// ReportSheet+Capture.swift — the report sheet's Graphics capture section
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

/// One report sheet's capture and save state; `GSCaptureController` runs the game.
@MainActor
@Observable
final class ReportCaptureModel {
    static let delay: Duration = .milliseconds(1500)
    static let discordLimit: Int64 = 100_000_000  // ARMSX2 Discord upload limit

    let controller: GSCaptureController
    private(set) var captureOn = true
    var flicker = false
    private(set) var stateOn = true
    private(set) var files: GSCaptureFiles?
    private(set) var picture: UIImage?
    private(set) var state: GSCaptureState?
    private(set) var stateFailed = false
    /// Why the last try failed.
    private(set) var message: String?
    /// Waiting out the delay after a chip change.
    private(set) var waiting = false
    private(set) var running = false
    /// Share Zip waits for the running capture.
    var pendingShare = false
    /// Captures tried in this sheet, failed ones included.
    private(set) var captures = 0
    /// Stopped before the capture step: the run skips it.
    @ObservationIgnored private var cancelled = false
    /// The sheet is gone; a running save removes its folder when done.
    @ObservationIgnored private var discarded = false
    @ObservationIgnored var beforeRun: () -> Void = {}
    @ObservationIgnored var afterRun: () -> Void = {}
    @ObservationIgnored var buttonsHeld: () -> Bool = { false }
    @ObservationIgnored private var delayTask: Task<Void, Never>?
    @ObservationIgnored private let stateFolder = URL(fileURLWithPath: NSTemporaryDirectory(), isDirectory: true)
        .appendingPathComponent("ARMSX2-report-state-\(UUID().uuidString)", isDirectory: true)

    init(controller: GSCaptureController, attached: GSCaptureFiles?) {
        self.controller = controller
        if let attached {
            setFiles(attached)
            captures = 1
        }
    }

    func showsCapture(_ kinds: [ReportKind]) -> Bool { kinds.contains(.graphics) || kinds.contains(.slow) }
    func showsState(_ kinds: [ReportKind]) -> Bool { showsCapture(kinds) || kinds.contains(.freeze) }
    /// Hardcore allows one capture per sheet.
    var limited: Bool { controller.hardcore && captures > 0 }

    func sizeText(_ bytes: Int64) -> String { ByteCountFormatter.string(fromByteCount: bytes, countStyle: .file) }

    /// The spoken and shown state of the capture, e.g. "Ready · 3.2 MB".
    var statusText: String {
        let settings = SettingsStore.shared
        if running, files == nil || controller.busy {
            return settings.localized(controller.live == .packing ? "Packing…" : "Capturing…")
        }
        if let files { return "\(settings.localized("Ready")) · \(sizeText(files.bytes))" }
        return message.map(settings.localized) ?? ""
    }

    func kindsChanged(_ kinds: [ReportKind]) {
        delayTask?.cancel()
        waiting = needsWork(kinds)
        guard waiting else { return }
        delayTask = Task { [weak self] in
            try? await Task.sleep(for: Self.delay)
            guard !Task.isCancelled else { return }
            self?.run(kinds)
        }
    }

    func needsWork(_ kinds: [ReportKind]) -> Bool {
        guard !running else { return false }
        // A failed try waits for Capture again instead of rerunning on Share.
        let capture = showsCapture(kinds) && captureOn && files == nil && message == nil && !limited
        let saveState = showsState(kinds) && stateOn && state == nil && !stateFailed
        return capture || saveState
    }

    /// Skips the delay, for Share Zip.
    func startNow(_ kinds: [ReportKind]) {
        delayTask?.cancel()
        if needsWork(kinds) { run(kinds) } else { waiting = false }
    }

    func captureAgain(_ kinds: [ReportKind]) {
        guard !running, !limited else { return }
        clearFiles()
        run(kinds, again: true)
    }

    func setCaptureOn(_ on: Bool, kinds: [ReportKind]) {
        captureOn = on
        if !on { clearFiles() } else { kindsChanged(kinds) }
    }

    func setStateOn(_ on: Bool, kinds: [ReportKind]) {
        stateOn = on
        if on { kindsChanged(kinds) }
    }

    /// Ends a running capture; `afterRun` still runs when it is over.
    func stop() {
        delayTask?.cancel()
        waiting = false
        pendingShare = false
        cancelled = true
        controller.interrupt(.stopped)
    }

    /// Removes the sheet's temporary files.
    func discard() {
        delayTask?.cancel()
        pendingShare = false
        cancelled = true
        discarded = true
        controller.interrupt(.stopped)
        clearFiles()
        try? FileManager.default.removeItem(at: stateFolder)
    }

    func clearFiles() {
        if let files { try? FileManager.default.removeItem(at: files.folder) }
        files = nil
        picture = nil
    }

    // State first, while the game is at the paused moment; a busy memory card retries after the capture.
    private func run(_ kinds: [ReportKind], again: Bool = false) {
        waiting = false
        guard !running else { return }
        running = true
        cancelled = false
        beforeRun()
        Task { [weak self] in
            guard let self else { return }
            defer {
                running = false
                if discarded { try? FileManager.default.removeItem(at: stateFolder) }
                afterRun()
            }
            var stateBusy = false
            if showsState(kinds), stateOn, state == nil, !stateFailed {
                let timing: GSCaptureState.Timing = controller.ranSincePause ? .afterCapture : .pausedMoment
                switch await controller.saveState(into: stateFolder, timing: timing) {
                case .success(let saved): state = saved
                case .failure(.busy): stateBusy = true
                case .failure: stateFailed = true
                }
            }
            if showsCapture(kinds), captureOn, files == nil, !limited, !cancelled {
                message = nil
                let result = await controller.capture(
                    frames: flicker && kinds.contains(.graphics) && !controller.hardcore ? GSCaptureController.flickerFrames : 1,
                    from: again ? state : nil,
                    stopAtBytes: flicker ? GSCaptureController.flickerStopBytes : nil,
                    buttonsHeld: buttonsHeld)
                switch result {
                case .success(let captured):
                    setFiles(captured)
                    captures += 1
                case .failure(let failure):
                    message = failure.message
                    // Never reached the core, so not a try.
                    if ![.tooSoon, .busy, .noSpace, .noGame].contains(failure) { captures += 1 }
                }
            }
            if stateBusy, !cancelled {
                switch await controller.saveState(into: stateFolder, timing: .afterPause) {
                case .success(let saved): state = saved
                case .failure: stateFailed = true
                }
            }
        }
    }

    private func setFiles(_ captured: GSCaptureFiles) {
        files = captured
        picture = (try? Data(contentsOf: captured.picture)).flatMap(ReportAttachments.thumbnail(of:))
    }

    /// summary.md lines for the capture and state, in English.
    func summaryBlock(capture: GSCaptureFiles?, state: GSCaptureState?) -> String {
        var lines: [String] = []
        if let capture { lines += capture.summaryLines() }
        if let state {
            lines.append("Save state: savestate/\(state.url.lastPathComponent), \(state.timing.rawValue)")
            lines.append("Save state BIOS: \(ARMSX2Bridge.defaultBIOSName()), disc: \(ARMSX2Bridge.currentDiscIdentity())")
        } else if stateFailed, stateOn {
            lines.append("Save state: could not be made")
        }
        guard !lines.isEmpty else { return "" }
        var heading = "## Graphics capture"
        if capture == nil { heading = "## Save state" }
        return (["", heading] + lines).joined(separator: "\n") + "\n"
    }
}

struct ReportCaptureSection: View {
    let model: ReportCaptureModel
    let kinds: [ReportKind]
    let pausedFrame: UIImage?
    let settings: SettingsStore
    @Environment(\.dynamicTypeSize) private var typeSize

    var body: some View {
        if model.showsState(kinds) {
            Section(settings.localized(model.showsCapture(kinds) ? "Graphics capture" : "Save state")) {
                if model.showsCapture(kinds) { captureRows }
                toggle("Include a save state", id: "report.capture.state", isOn: model.stateOn) {
                    model.setStateOn($0, kinds: kinds)
                }
                Text(settings.localized("Lets the team load the game at this exact point."))
                    .font(.caption)
                    .foregroundStyle(.secondary)
                if model.stateOn, model.state?.timing == .afterPause {
                    Text(settings.localized("Saved after the game ran on, because a memory card was busy."))
                        .font(.caption)
                } else if model.stateOn, model.stateFailed {
                    Text(settings.localized("The save state could not be made."))
                        .font(.caption)
                }
            }
            .onChange(of: model.statusText) { _, text in
                if !text.isEmpty { AccessibilityNotification.Announcement(text).post() }
            }
        }
    }

    @ViewBuilder private var captureRows: some View {
        toggle("Graphics capture", id: "report.capture", isOn: model.captureOn, value: model.statusText) {
            model.setCaptureOn($0, kinds: kinds)
        }
        Text(settings.localized("Replay data of the next moment of the game, so the team can see exactly what you saw. It is not a video."))
            .font(.caption)
            .foregroundStyle(.secondary)
        if model.captureOn {
            let layout = typeSize.isAccessibilitySize
                ? AnyLayout(VStackLayout(alignment: .leading, spacing: 8)) : AnyLayout(HStackLayout(spacing: 12))
            layout {
                if model.picture != nil || model.running {
                    HStack(spacing: 6) {
                        if let pausedFrame { thumb(pausedFrame) }
                        if let picture = model.picture { thumb(picture) }
                    }
                    .accessibilityHidden(true)
                }
                HStack(spacing: 8) {
                    if model.running && (model.files == nil || model.controller.busy) { ProgressView() }
                    Text(model.statusText)
                        .font(.subheadline)
                        .accessibilityHidden(true)
                }
            }
            if model.files != nil || model.message != nil, !model.limited, !model.running {
                Button(settings.localized("Capture again")) { model.captureAgain(kinds) }
                    .controllerAccessibilityTargetID("report.capture.again")
            }
            if kinds.contains(.graphics), !model.controller.hardcore {
                toggle("It flickers or only shows for a moment", id: "report.capture.flicker", isOn: model.flicker) {
                    model.flicker = $0
                }
            }
        }
    }

    private func thumb(_ image: UIImage) -> some View {
        Image(uiImage: image)
            .resizable()
            .scaledToFit()
            .frame(maxHeight: 90)
    }

    private func toggle(_ key: String, id: String, isOn: Bool, value: String? = nil,
                        set: @escaping (Bool) -> Void) -> some View {
        let binding = Binding(get: { isOn }, set: set)
        return Toggle(settings.localized(key), isOn: binding)
            .accessibilityValue([settings.localized(isOn ? "On" : "Off"), value ?? ""].filter { !$0.isEmpty }.joined(separator: ", "))
            .controllerAccessibilityToggleTarget(id: id, label: settings.localized(key), isOn: binding)
            .disabled(model.running)
    }
}
