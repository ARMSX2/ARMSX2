// PadMacroEditor.swift — build or change a macro, step by step
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

/// The macro on screen and the ones before it. Changes in a row with the same name are undone together.
struct PadMacroEdits: Identifiable {
    private(set) var macro: PadMacro
    private var past: [PadMacro] = []
    private var future: [PadMacro] = []
    private var lastChange: String?

    var id: UUID { macro.id }
    var canUndo: Bool { !past.isEmpty }
    var canRedo: Bool { !future.isEmpty }

    init(_ macro: PadMacro) { self.macro = macro }

    mutating func change(_ name: String? = nil, _ change: (inout PadMacro) -> Void) {
        var next = macro
        change(&next)
        guard next != macro else { return }
        if name == nil || name != lastChange { past.append(macro) }
        lastChange = name
        future = []
        macro = next
    }

    mutating func undo() {
        guard let last = past.popLast() else { return }
        future.append(macro)
        (macro, lastChange) = (last, nil)
    }

    mutating func redo() {
        guard let next = future.popLast() else { return }
        past.append(macro)
        (macro, lastChange) = (next, nil)
    }
}

struct PadMacroEditor: View {
    @State var edits: PadMacroEdits
    /// Plays it in the running game.
    var onTry: ((PadMacroEdits) -> Void)?

    @State private var selection: UUID?
    @State private var isPreviewing = false
    /// Milliseconds since the preview began.
    @State private var time: Double?
    @State private var isExporting = false
    @State private var isDeleting = false
    @State private var isLeaving = false
    @State private var settings = SettingsStore.shared
    @Environment(\.dismiss) private var dismiss
    @Environment(\.menuControllerInputRouter) private var controllerInput

    private var macro: PadMacro { edits.macro }
    private var isSaved: Bool { PadMacroLibrary.shared[macro.id] != nil }
    private var index: Int? { macro.steps.firstIndex { $0.id == selection } }
    /// A new recording is not saved either.
    private var hasChanges: Bool { edits.canUndo || !isSaved && !macro.steps.isEmpty }

    private var order: [String] {
        ["macro.cancel", "macro.undo", "macro.redo", "macro.save"] + macro.steps.map { "macro.step.\($0.id)" }
            + ["macro.preview"] + (isPreviewing ? [] : index == nil ? ["macro.pause"] : ["macro.duplicate", "macro.delete-step"])
            + (index == nil ? [] : ["macro.length"]) + PadInputPicker.order
            + (onTry == nil ? [] : ["macro.try"]) + (isSaved ? ["macro.export", "macro.delete"] : [])
    }

    var body: some View {
        NavigationStack {
            SettingsForm(order: order) {
                SettingsGroup {
                    TextField(settings.localized("Name"), text: Binding(
                        get: { macro.name },
                        set: { name in edits.change("name") { $0.name = String(name.prefix(PadMacro.nameLength)) } }
                    ))
                    .submitLabel(.done)
                }
                timeline
                controller
                if let onTry {
                    SettingsGroup {
                        SettingsButton("Try It in the Game", id: "macro.try", icon: "gamecontroller.fill",
                                       info: "Plays the macro in your game, then brings you and the game back to where you were.") {
                            onTry(edits)
                        }
                        .disabled(!macro.isPlayable)
                    }
                }
                if isSaved {
                    SettingsGroup {
                        SettingsButton("Export Macro", id: "macro.export", icon: "square.and.arrow.up") { isExporting = true }
                        SettingsButton("Delete Macro", id: "macro.delete", icon: "trash", role: .destructive) { isDeleting = true }
                    }
                }
            }
            .navigationBarTitleDisplayMode(.inline)
            .toolbar { toolbar }
        }
        .interactiveDismissDisabled(hasChanges)
        .task(id: isPreviewing) { await preview() }
        .onChange(of: macro.steps) { isPreviewing = false }
        .fileExporter(isPresented: $isExporting, document: PadMacroFile([macro]), contentType: .json, defaultFilename: macro.name) { _ in }
        .controllerPrompt(settings.localized("Delete This Macro?"), isPresented: $isDeleting,
                          message: settings.localized("Buttons that play it stay, but do nothing. This can't be undone."),
                          actions: [.cancel, .init(title: settings.localized("Delete"), isDestructive: true) {
                              PadMacroLibrary.shared.delete(macro)
                              dismiss()
                          }])
        .controllerPrompt(settings.localized("Discard your changes?"), isPresented: $isLeaving,
                          actions: [.init(title: settings.localized("Discard Changes"), isDestructive: true, run: { dismiss() }),
                                    .init(title: settings.localized("Keep Editing"), isCancel: true)])
        .controllerAccessibilityNavigation(
            controllerInput: controllerInput, scopeKey: "macro-studio.editor", priority: 830,
            onBack: {
                cancel()
                return true
            },
            onContextMenu: SettingsNavigator.shared.showFocusedInfo,
            declaredTargetOrder: order
        )
        .contextMenuPanelTextAppearance(text: .white)
    }

    @ToolbarContentBuilder private var toolbar: some ToolbarContent {
        ToolbarItem(placement: .cancellationAction) {
            Button(settings.localized("Cancel"), action: cancel)
                .controllerAccessibilityActionTarget(id: "macro.cancel", label: settings.localized("Cancel"), action: cancel)
        }
        ToolbarItemGroup(placement: .primaryAction) {
            action("Undo", "arrow.uturn.backward", id: "macro.undo") { edits.undo() }.disabled(!edits.canUndo)
            action("Redo", "arrow.uturn.forward", id: "macro.redo") { edits.redo() }.disabled(!edits.canRedo)
        }
        ToolbarItem(placement: .confirmationAction) {
            Button(settings.localized("Save"), action: save)
                .disabled(!macro.isPlayable)
                .opacity(macro.isPlayable ? 1 : 0.4)
                .controllerAccessibilityActionTarget(id: "macro.save", label: settings.localized("Save"), action: save)
        }
    }

    private func action(_ title: String, _ symbol: String, id: String, run: @escaping () -> Void) -> some View {
        Button(settings.localized(title), systemImage: symbol, action: run)
            .controllerAccessibilityActionTarget(id: id, label: settings.localized(title), action: run)
    }

    private func preview() async {
        let start = Date.now
        while isPreviewing, !Task.isCancelled {
            let now = Date.now.timeIntervalSince(start) * 1000
            if now >= Double(macro.ms) { isPreviewing = false }
            time = now
            try? await Task.sleep(for: .milliseconds(16))
        }
        time = nil
    }

    private var timeline: some View {
        SettingsGroup("Timeline", note: "Tap a step to change it. Hold and drag to move it.") {
            PadMacroTimeline(steps: macro.steps, selection: selection, time: time) { id in
                selection = selection == id ? nil : id
            } move: { dragged, target in
                edits.change { macro in
                    guard let from = macro.steps.firstIndex(where: { $0.id == dragged }),
                          let to = macro.steps.firstIndex(where: { $0.id == target }) else { return }
                    macro.steps.insert(macro.steps.remove(at: from), at: to)
                }
            }
            HStack {
                action(isPreviewing ? "Stop" : "Preview", isPreviewing ? "stop.fill" : "play.fill", id: "macro.preview") {
                    isPreviewing.toggle()
                }
                .disabled(macro.steps.isEmpty)
                Spacer()
                Text(verbatim: PadMacro.length(macro.ms)).monospacedDigit().foregroundStyle(.secondary)
                Spacer()
                if isPreviewing {
                    EmptyView()
                } else if let index {
                    Group {
                        action("Duplicate Step", "plus.square.on.square", id: "macro.duplicate") { duplicate(index) }
                            .disabled(macro.isFull)
                        action("Delete Step", "trash", id: "macro.delete-step") {
                            edits.change { $0.steps.remove(at: index) }
                            selection = nil
                        }
                        .tint(.red)
                    }
                    .labelStyle(.iconOnly)
                } else {
                    action("Add Pause", "plus", id: "macro.pause") { add(PadMacro.Step(ms: 250)) }
                        .disabled(macro.isFull)
                }
            }
            .buttonStyle(.bordered)
            .lineLimit(1)
            .minimumScaleFactor(0.7)
            if let index {
                // By id: a typed length is saved when the row goes away, and by then the step can be gone too.
                let id = macro.steps[index].id
                NumberRow(.macroStepLength, value: Binding(
                    get: { macro.steps.first { $0.id == id }?.ms ?? 100 },
                    set: { ms in
                        edits.change("length \(id)") { macro in
                            guard let index = macro.steps.firstIndex(where: { $0.id == id }) else { return }
                            macro.steps[index].ms = ms
                        }
                    }
                ), settings: settings)
                    .id(id)
                    .settingsRow("macro.length",
                                 info: "A game looks at the buttons once per frame, so anything shorter than 17 ms lasts one frame.")
            }
        }
    }

    private var controller: some View {
        let shown = time.flatMap { macro.step(at: $0) } ?? index.map { macro.steps[$0] }
        return SettingsGroup("Controller", note: index == nil
            ? "Tap a button or drag a stick to add it to the end."
            : "Tap buttons or drag a stick to change this step. Tap the step again to go back to adding.") {
            PadInputPicker(selected: Set(shown?.buttons ?? [])) { id in
                guard let index else { return add(PadMacro.Step(buttons: [id])) }
                edits.change {
                    let had = $0.steps[index].buttons.contains(id)
                    $0.steps[index].buttons = PadInput.buttonIDs.filter { $0 == id ? !had : macro.steps[index].buttons.contains($0) }
                }
            }
            .disabled(index == nil && macro.isFull)
            HStack {
                stick(0, "Left Stick", shown)
                Spacer()
                stick(1, "Right Stick", shown)
            }
            .frame(maxWidth: 280)
            .frame(maxWidth: .infinity)
            .environment(\.layoutDirection, .leftToRight)
            .disabled(index == nil && macro.isFull)
        }
    }

    private func stick(_ stick: Int, _ title: String, _ shown: PadMacro.Step?) -> some View {
        VStack(spacing: 4) {
            PadStickPicker(value: (shown ?? PadMacro.Step()).stick(stick), label: settings.localized(title)) { value in
                if let index {
                    edits.change { $0.steps[index].setStick(stick, value) }
                } else {
                    var step = PadMacro.Step(ms: 500)
                    step.setStick(stick, value)
                    if !step.isPause { add(step) }
                }
            }
            Text(settings.localized(title)).font(.caption).foregroundStyle(.secondary)
        }
    }

    private func duplicate(_ index: Int) {
        var copy = macro.steps[index]
        copy.id = UUID()
        edits.change { $0.steps.insert(contentsOf: copy.isPause ? [copy] : [Self.release, copy], at: index + 1) }
        selection = copy.id
    }

    /// Between two presses in a row, or the game sees one.
    private static var release: PadMacro.Step { PadMacro.Step(ms: 66) }

    private func add(_ step: PadMacro.Step) {
        edits.change {
            if !step.isPause, $0.steps.last?.isPause == false { $0.steps.append(Self.release) }
            $0.steps.append(step)
        }
    }

    private func cancel() {
        if hasChanges { isLeaving = true } else { dismiss() }
    }

    private func save() {
        guard macro.isPlayable else { return }
        edits.change {
            $0.name = $0.name.trimmingCharacters(in: .whitespacesAndNewlines)
            if $0.name.isEmpty { $0.name = PadMacroLibrary.shared.freeName }
        }
        PadMacroLibrary.shared.save(macro)
        dismiss()
    }
}
