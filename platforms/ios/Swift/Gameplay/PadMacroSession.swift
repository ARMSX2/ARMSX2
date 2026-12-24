// PadMacroSession.swift — records or tries a macro in the running game, then puts the game back
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

@MainActor
@Observable
final class PadMacroSession {
    enum Job {
        case record
        case play(PadMacroEdits)
    }

    enum Phase: Equatable {
        case off, loading, countdown(Int), running, returning
        /// The game can't go back while it writes to a memory card, and that only ends while it runs.
        case waiting
        case stuck
    }

    private static let macroName = "studio"

    private(set) var phase = Phase.off {
        didSet {
            SaveStateAutoSave.shared.isPaused = isActive
            if phase != oldValue { onPhaseChange() }
        }
    }
    private(set) var job = Job.record
    private(set) var ms = 0.0
    /// What the Studio opens and says once the game is back.
    var result: PadMacroEdits?
    var message: String?
    /// The save state to start from, nil for the moment the game is at.
    var slot: Int?

    @ObservationIgnored var onPhaseChange: () -> Void = {}
    @ObservationIgnored var showStudio: (Bool) -> Void = { _ in }
    @ObservationIgnored private var run: Task<Void, Never>?
    @ObservationIgnored private var returnPath: String?
    @ObservationIgnored private var game: UUID?

    var isActive: Bool { phase != .off }
    var holdsGame: Bool { isActive && phase != .running && phase != .waiting }
    var isRecording: Bool { if case .record = job { true } else { false } }
    private var gameIsHere: Bool { ARMSX2Bridge.isVMRunning() && game == GameSession.shared.emulationSessionID }

    func start(_ job: Job) {
        guard !isActive else { return }
        self.job = job
        game = GameSession.shared.emulationSessionID
        (ms, result, message) = (0, nil, nil)
        phase = .loading
        showStudio(false)
        run = Task { await play() }
    }

    private func play() async {
        returnPath = await startingPoint()
        guard returnPath != nil else {
            if case .play(let edits) = job { result = edits }
            message = "This could not start. The game may be saving to a memory card. Play on for a few seconds and try again."
            return end()
        }
        for second in [3, 2, 1] {
            phase = .countdown(second)
            try? await Task.sleep(for: .seconds(1))
            guard !Task.isCancelled else { return }
        }
        switch job {
        case .record:
            ARMSX2Bridge.startPadRecording(limit: Double(PadMacro.maxMS), steps: UInt(PadMacro.maxSteps))
        case .play(let edits):
            _ = EmulatorBridge.shared.startMacro(Self.macroName, phases: edits.macro.phases(), repeats: 1)
        }
        phase = .running
        // After the last press the game gets a moment to show what it did.
        var ticksLeft = isRecording ? 1 : 15
        while ticksLeft > 0 {
            try? await Task.sleep(for: .milliseconds(100))
            guard !Task.isCancelled else { return }
            guard gameIsHere else { return leave() }
            let time = isRecording ? ARMSX2Bridge.padRecordingTime() : ARMSX2Bridge.padMacroTime(Self.macroName)
            if time >= 0 { ms = time } else { ticksLeft -= 1 }
        }
        finish()
    }

    /// Goes to the start and gives the file with the moment before it.
    private func startingPoint() async -> String? {
        await withCheckedContinuation { reply in
            if let slot {
                ARMSX2Bridge.loadState(fromSlot: slot, expectedModified: nil, keepingUndo: true) { _, path, _ in
                    if path != nil { ARMSX2Bridge.stepFrames() }
                    reply.resume(returning: path)
                }
            } else {
                ARMSX2Bridge.saveTemporaryState { reply.resume(returning: $0) }
            }
        }
    }

    func finish(keepingTake: Bool = true) {
        switch phase {
        case .countdown, .running: break
        default: return
        }
        run?.cancel()
        switch job {
        case .record:
            let phases = ARMSX2Bridge.stopPadRecording().withUnsafeBytes { Array($0.bindMemory(to: ARMSX2PadMacroPhase.self)) }
            let macro = PadMacro(name: "", recording: phase == .running ? phases : [])
            if keepingTake {
                if macro.isPlayable { result = PadMacroEdits(macro) } else { message = "Nothing was pressed, so there is no new macro." }
            }
        case .play(let edits):
            ARMSX2Bridge.stopPadMacro(Self.macroName)
            result = edits
        }
        goBack()
    }

    func goBack() {
        guard let returnPath else { return leave() }
        phase = .returning
        run = Task {
            for _ in 0..<5 {
                guard gameIsHere else { return leave() }
                let isBack = await withCheckedContinuation { reply in
                    ARMSX2Bridge.undoLoadState(fromPath: returnPath) { isBack, _ in reply.resume(returning: isBack) }
                }
                if isBack {
                    ARMSX2Bridge.stepFrames()
                    return end()
                }
                phase = .waiting
                try? await Task.sleep(for: .seconds(3))
                phase = .returning
            }
            phase = .stuck
        }
    }

    /// Plays on from here.
    func stay() {
        if let returnPath { ARMSX2Bridge.discardUndoLoadState(atPath: returnPath) }
        end()
    }

    /// The pause menu opens before the phase ends, so the game stays paused in between.
    private func end() {
        returnPath = nil
        showStudio(true)
        phase = .off
    }

    private func leave() {
        if isRecording { _ = ARMSX2Bridge.stopPadRecording() }
        if let returnPath { ARMSX2Bridge.discardUndoLoadState(atPath: returnPath) }
        returnPath = nil
        phase = .off
    }
}

struct PadMacroSessionPanel: View {
    let session: PadMacroSession
    private let settings = SettingsStore.shared

    var body: some View {
        HStack(spacing: 12) {
            switch session.phase {
            case .off:
                EmptyView()
            case .loading:
                progress("Getting ready…")
            case .countdown(let second):
                Text(verbatim: "\(second)").font(.title.bold().monospacedDigit()).contentTransition(.numericText())
                Text(settings.localized(session.isRecording ? "Recording starts…" : "The macro starts…"))
                button("Cancel") { session.finish(keepingTake: false) }
            case .running:
                Image(systemName: session.isRecording ? "record.circle" : "play.fill")
                    .foregroundStyle(session.isRecording ? .red : .white)
                    .accessibilityLabel(settings.localized(session.isRecording ? "Recording" : "Playing"))
                Text(verbatim: PadMacro.length(Int(session.ms))).monospacedDigit().frame(minWidth: 60, alignment: .leading)
                if session.isRecording { button("Cancel") { session.finish(keepingTake: false) } }
                button(session.isRecording ? "Done" : "Stop") { session.finish() }
            case .returning, .waiting:
                progress("Taking your game back…")
            case .stuck:
                Text(settings.localized("The game is still using the memory card.")).fixedSize(horizontal: false, vertical: true)
                button("Try Again", action: session.goBack)
                button("Stay Here", action: session.stay)
            }
        }
        .font(.callout.weight(.semibold))
        .foregroundStyle(.white)
        .padding(.horizontal, 16)
        .padding(.vertical, 8)
        .frame(minHeight: 48)
        .background(.black.opacity(0.7), in: .rect(cornerRadius: 24))
        .animation(.snappy, value: session.phase)
        .padding(8)
    }

    private func progress(_ text: String) -> some View {
        Group {
            ProgressView().tint(.white)
            Text(settings.localized(text))
        }
    }

    private func button(_ title: String, action: @escaping () -> Void) -> some View {
        Button(settings.localized(title), action: action)
            .buttonStyle(.bordered)
            .tint(.white)
    }
}
