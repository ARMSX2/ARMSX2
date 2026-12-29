// ReportSheet.swift — the Report a Problem sheet
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import PhotosUI

struct ReportSheetRequest: Identifiable, Equatable {
    let id = UUID()
    let sessionID: String
    var pausedFramePNG: Data? = nil
    /// A pause menu capture to attach (Report It).
    var capture: GSCaptureFiles? = nil
}

struct ReportSheet: View {
    static let contact = URL(string: "https://armsx2.net/contact")!

    let request: ReportSheetRequest
    var onClose: (() -> Void)? = nil
    /// Nil from the library: only a sheet over a running game can capture.
    @State var capture: ReportCaptureModel?
    // Owned here so the presenting closure never reads it.
    @State var settings = SettingsStore.shared
    @State private var form = ReportForm()
    @State var working = false
    @State private var copied = false
    @State private var lastReportSize: Int?
    @State private var lastReportHadState = false
    @State private var captureDropped: String?
    @State private var sharing: ShareSheetItem?
    // A controller can't type into the fields, so it types on OrbitKeys.
    @State private var keyboardField: ReportTextField?
    @State var photoJPEG: Data?
    @State var photoThumb: UIImage?
    @State var frameThumb: UIImage?
    @State var crashCopies = CrashCopies()
    @State var hasCrashPayload: Bool?
    @State var attachmentLoading = false
    @State var pickMode: FilePickMode?
    @State var showImporter = false
    @State var photoChoice = false
    @State var showPhotoPicker = false
    @State var photoItem: PhotosPickerItem?
    @Environment(\.dismiss) private var dismiss
    @Environment(\.openURL) private var openURL
    @Environment(\.menuControllerInputRouter) private var controllerInput

    @State private var closeAfterStop = false

    init(request: ReportSheetRequest, capture controller: GSCaptureController? = nil, onClose: (() -> Void)? = nil) {
        self.request = request
        self.onClose = onClose
        _capture = State(initialValue: controller.map { ReportCaptureModel(controller: $0, attached: request.capture) })
        if request.capture != nil { _form = State(initialValue: ReportForm(kinds: [.graphics])) }
    }

    private enum ReportAction { case share, copy }

    enum ReportTextField: String, Identifiable {
        case what, scene
        var id: String { rawValue }
    }

    private var controllerTargetOrder: [String] {
        ["report.done"] + (frameThumb == nil ? [] : ["report.frame-remove"]) + ReportKind.allCases.indices.map { "report.chip.kind.\($0)" } + ["report.field.what"]
            + captureTargets
            + ReportPlace.allCases.indices.map { "report.chip.place.\($0)" }
            + ["report.field.scene", "report.photo"] + (photoThumb == nil ? [] : ["report.photo.remove"])
            + (hasCrashPayload == false ? ["report.attach-crash"] : []) + ["report.share-zip"]
            + (capture?.pendingShare == true ? ["report.share-without"] : []) + ["report.copy-summary", "report.contact"]
    }

    private var captureTargets: [String] {
        guard let capture, capture.showsState(form.kinds) else { return [] }
        var ids: [String] = []
        if capture.showsCapture(form.kinds) {
            ids.append("report.capture")
            if capture.captureOn, capture.files != nil || capture.message != nil, !capture.limited, !capture.running {
                ids.append("report.capture.again")
            }
            if capture.captureOn, form.kinds.contains(.graphics), !capture.controller.hardcore { ids.append("report.capture.flicker") }
        }
        return ids + ["report.capture.state"]
    }

    private var capturing: Bool { capture?.running == true }

    var body: some View {
        NavigationStack {
            Form {
                frameSection
                Section(settings.localized("What happened")) {
                    ReportChips(
                        options: ReportKind.allCases.map { .init(raw: $0.rawValue, label: settings.localized($0.rawValue)) },
                        selected: Set(form.kinds.map(\.rawValue)),
                        idPrefix: "report.chip.kind",
                        onTap: toggleKind
                    )
                    textRow("Describe it in your own words", text: $form.whatHappened, field: .what, id: "report.field.what")
                }

                if let capture {
                    ReportCaptureSection(model: capture, kinds: form.kinds, pausedFrame: frameThumb, settings: settings)
                }

                Section(settings.localized("Where")) {
                    ReportChips(
                        options: ReportPlace.allCases.map { .init(raw: $0.rawValue, label: settings.localized($0.rawValue)) },
                        selected: Set([form.place?.rawValue].compactMap { $0 }),
                        idPrefix: "report.chip.place",
                        onTap: togglePlace
                    )
                    textRow("Level or scene (optional)", text: $form.scene, field: .scene, id: "report.field.scene")
                }

                photoSection
                crashSection

                Section {
                    Button { start(.share) } label: {
                        if capture?.pendingShare == true {
                            Label(settings.localized("Waiting for the graphics capture…"), systemImage: "hourglass")
                        } else {
                            Label(settings.localized("Share Zip"), systemImage: "square.and.arrow.up")
                        }
                    }
                    .controllerAccessibilityTargetID("report.share-zip")
                    .disabled(attachmentBusy || capture?.pendingShare == true)

                    if capture?.pendingShare == true {
                        Button(settings.localized("Share without it")) { shareWithoutCapture() }
                            .controllerAccessibilityTargetID("report.share-without")
                    }

                    Button { start(.copy) } label: {
                        Label(settings.localized("Copy Summary"), systemImage: "doc.on.doc")
                    }
                    .controllerAccessibilityTargetID("report.copy-summary")
                    .disabled(attachmentBusy)

                    if working { ProgressView() }
                    if let lastReportSize {
                        let size = ByteCountFormatter.string(fromByteCount: Int64(lastReportSize), countStyle: .file)
                        Text("\(settings.localized("Report size:")) \(size)")
                        if Int64(lastReportSize) > ReportCaptureModel.discordLimit {
                            Text(settings.localized("Too big for the ARMSX2 Discord's 100 MB limit. Use AirDrop or Save to Files instead."))
                                .font(.caption)
                            if lastReportHadState {
                                Text(settings.localized("Switching off the save state makes it smaller."))
                                    .font(.caption)
                            }
                        }
                        Text(settings.localized("Saved in Files > ARMSX2 > Reports."))
                            .font(.caption)
                            .foregroundStyle(.secondary)
                    }
                    if copied { Text(settings.localized("Summary copied.")) }
                    if let captureDropped { Text(settings.localized(captureDropped)).font(.caption) }
                } footer: {
                    VStack(alignment: .leading, spacing: 4) {
                        Text(settings.localized("Nothing is sent until you share it. Folder paths are removed and the pairing file is never included."))
                        Text(settings.localized("The RetroAchievements account name and token are removed."))
                        Link(settings.localized("Send the report to the team at armsx2.net/contact ↗"), destination: Self.contact)
                            .controllerAccessibilityActionTarget(
                                id: "report.contact", label: settings.localized("Send the report to the team at armsx2.net/contact ↗")
                            ) {
                                openURL(Self.contact)
                            }
                    }
                }
            }
            .attachmentPickers(of: self)
            .navigationTitle(settings.localized("Report a Problem"))
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    let title = settings.localized(capturing ? "Stop capture" : "Done")
                    Button(title) { doneTapped() }
                        .disabled(working || closeAfterStop)
                        .controllerAccessibilityActionTarget(
                            id: "report.done",
                            label: title,
                            activationFeedback: .back
                        ) {
                            guard !working else { return }
                            doneTapped()
                        }
                }
            }
        }
        .interactiveDismissDisabled(working || capturing)
        .task {
            if form.whatHappened.isEmpty, form.scene.isEmpty, let draft = ReportDraft.restore(session: request.sessionID) {
                // A capture brings Graphics glitch along.
                form = ReportForm(kinds: draft.kinds + form.kinds.filter { !draft.kinds.contains($0) }, place: draft.place,
                                  whatHappened: draft.whatHappened, scene: draft.scene)
                capture?.kindsChanged(form.kinds)
            }
            guard let capture else { return }
            capture.beforeRun = { ReportDraft.save(form, session: request.sessionID) }
            capture.buttonsHeld = { [controllerInput] in controllerInput?.anyButtonPressed == true }
            capture.afterRun = captureEnded
            if request.capture == nil { capture.kindsChanged(form.kinds) }
        }
        .onDisappear {
            ReportDraft.clear(session: request.sessionID)
            if lastReportSize == nil { ReportDraft.save(form, session: request.sessionID) }
            capture?.discard()
        }
        .presentationDetents([.medium, .large])
        .sheet(item: $sharing) { ActivityShareSheet(activityItems: [$0.url]) }
        .fullScreenCover(item: $keyboardField) { field in
            OrbitKeysKeyboardView(
                title: settings.localized(field == .what ? "Describe it in your own words" : "Level or scene (optional)"),
                initialText: field == .what ? form.whatHappened : form.scene,
                startsInNormalKeyboard: true,
                isMultiline: field == .what,
                onCommit: { text in
                    if field == .what { form.whatHappened = text } else { form.scene = text }
                    keyboardField = nil
                },
                onCancel: { keyboardField = nil }
            )
            .presentationBackground(.clear)
            .appStatusBarHidden()
        }
        .controllerAccessibilityTargetOrder(controllerTargetOrder)
        .controllerAccessibilityNavigation(
            controllerInput: controllerInput,
            isActive: keyboardField == nil && !working,
            scopeKey: "report.sheet",
            priority: 345,
            orbStyle: .plain,
            onBack: {
                guard !working else { return true }
                doneTapped()
                return true
            },
            confinesHorizontalFocusMovement: true,
            usesExplicitTargetGeometryOnly: true,
            focusScrollBehavior: .maintainWithinViewport,
            preferredInitialFocusLabel: "report.share-zip",
            declaredTargetOrder: controllerTargetOrder
        )
        .contextMenuPanelTextAppearance(text: .white)
    }

    private func textRow(_ key: String, text: Binding<String>, field: ReportTextField, id: String) -> some View {
        TextField(settings.localized(key), text: text, axis: .vertical)
            .lineLimit(field == .what ? 3...8 : 1...3)
            .controllerAccessibilityActionTarget(id: id, label: settings.localized(key)) { keyboardField = field }
    }

    private func toggleKind(_ raw: String) {
        guard let kind = ReportKind(rawValue: raw) else { return }
        if let index = form.kinds.firstIndex(of: kind) { form.kinds.remove(at: index) } else { form.kinds.append(kind) }
        capture?.kindsChanged(form.kinds)
    }

    // Done stops a running capture and closes once it ends.
    private func doneTapped() {
        guard capturing, let capture else { return close() }
        closeAfterStop = true
        capture.stop()
    }

    private func captureEnded() {
        if closeAfterStop {
            closeAfterStop = false
            close()
        } else if capture?.pendingShare == true {
            capture?.pendingShare = false
            start(.share)
        }
    }

    private func shareWithoutCapture() {
        capture?.stop()
        start(.share, withCapture: false)
    }

    private func togglePlace(_ raw: String) {
        let place = ReportPlace(rawValue: raw)
        form.place = form.place == place ? nil : place
    }

    private func close() {
        if let onClose { onClose() } else { dismiss() }
    }

    // `working` is set before the task starts, so a second tap cannot begin another run.
    private func start(_ action: ReportAction, withCapture: Bool = true) {
        guard !working else { return }
        // Share Zip waits for a capture that is due or running.
        if action == .share, withCapture, let capture, capture.showsState(form.kinds) {
            if capture.running || capture.needsWork(form.kinds) {
                capture.pendingShare = true
                capture.startNow(form.kinds)
                if capture.running { return }
                capture.pendingShare = false
            }
        }
        working = true
        copied = false
        lastReportSize = nil
        let sessionID = request.sessionID
        let displayMaxFPS = UIScreen.main.maximumFramesPerSecond
        let form = form
        var extras = ReportExtras(form: form, photoJPEG: photoJPEG, pausedFramePNG: frameThumb == nil ? nil : request.pausedFramePNG,
                                  crashFiles: crashCopies.urls)
        if withCapture, let capture {
            extras.capture = capture.showsCapture(form.kinds) && capture.captureOn ? capture.files : nil
            extras.saveState = capture.showsState(form.kinds) && capture.stateOn ? capture.state : nil
            extras.captureSummary = capture.summaryBlock(capture: extras.capture, state: extras.saveState)
        }
        captureDropped = nil
        lastReportHadState = extras.saveState != nil
        var plain = extras
        (plain.capture, plain.saveState, plain.captureSummary) = (nil, nil, "")
        let withoutCapture = plain, full = extras
        Task {
            defer { working = false }
            do {
                switch action {
                case .share:
                    let url: URL
                    do {
                        url = try await Task.detached {
                            try await ReportBuilder.build(sessionID: sessionID, displayMaxFPS: displayMaxFPS, extras: full)
                        }.value
                    } catch where full.capture != nil || full.saveState != nil {
                        // If adding the capture fails, share the report without it.
                        url = try await Task.detached {
                            try await ReportBuilder.build(sessionID: sessionID, displayMaxFPS: displayMaxFPS, extras: withoutCapture)
                        }.value
                        captureDropped = "The graphics capture couldn't be added, so the report was made without it."
                        lastReportHadState = false
                    }
                    lastReportSize = (try? url.resourceValues(forKeys: [.fileSizeKey]))?.fileSize
                    ReportDraft.clear(session: request.sessionID)
                    sharing = ShareSheetItem(url: url)
                case .copy:
                    UIPasteboard.general.string = try await Task.detached {
                        try await ReportBuilder.summaryText(sessionID: sessionID, displayMaxFPS: displayMaxFPS, form: form)
                    }.value
                    copied = true
                }
            } catch {
                ControllerPrompt.shared.ask(settings.localized("Report a Problem"), message: "\(error)", actions: [.ok])
            }
        }
    }
}
