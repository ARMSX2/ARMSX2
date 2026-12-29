// PadCustomButtonEditor.swift — the name, the icon and the work of a button the player made
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct PadCustomButtonEditor: View {
    let editor: PadEditor
    @State var button: PadCustomButton

    @State private var settings = SettingsStore.shared
    @Environment(\.dismiss) private var dismiss
    @Environment(\.menuControllerInputRouter) private var controllerInput

    private var isNew: Bool { !editor.draft.customButtons.contains { $0.id == button.id } }

    private var isComplete: Bool {
        switch button.action {
        case .rapidFire(let fire): !fire.buttons.isEmpty
        case .macros(let trigger): !trigger.macros.isEmpty
        }
    }

    private var order: [String] {
        let rows = switch button.action {
        case .rapidFire(let fire): PadRapidFireRows.order(fire)
        case .macros(let trigger): PadMacroTriggerRows.order(trigger)
        }
        return ["custom-button.cancel", "custom-button.save"] + rows + (isNew ? [] : ["custom-button.delete"])
    }

    var body: some View {
        NavigationStack {
            SettingsForm(order: order) {
                SettingsGroup {
                    TextField(settings.localized("Name"), text: $button.name)
                        .submitLabel(.done)
                    SwatchGrid(values: PadCustomButton.symbols, isSelected: { $0 == button.symbol }) {
                        button.symbol = $0
                    } label: { symbol in
                        SwatchIcon(symbol: symbol)
                    }
                }
                switch button.action {
                case .rapidFire(let fire):
                    PadRapidFireRows(fire: Binding(get: { fire }, set: { button.action = .rapidFire($0) }))
                case .macros(let trigger):
                    PadMacroTriggerRows(trigger: Binding(get: { trigger }, set: { button.action = .macros($0) }))
                }
                if !isNew {
                    SettingsGroup {
                        SettingsButton("Delete Button", id: "custom-button.delete", icon: "trash", role: .destructive) {
                            editor.delete(button)
                            dismiss()
                        }
                    }
                }
            }
            .navigationTitle(settings.localized(title))
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button(settings.localized("Cancel")) { dismiss() }
                        .controllerAccessibilityActionTarget(id: "custom-button.cancel", label: settings.localized("Cancel")) { dismiss() }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button(settings.localized("Save"), action: save)
                        .disabled(!isComplete)
                        .opacity(isComplete ? 1 : 0.4)
                        .controllerAccessibilityActionTarget(id: "custom-button.save", label: settings.localized("Save"), action: save)
                }
            }
        }
        .controllerAccessibilityNavigation(
            controllerInput: controllerInput, scopeKey: "pad.editor.custom-button", priority: 820,
            onBack: {
                dismiss()
                return true
            },
            onContextMenu: SettingsNavigator.shared.showFocusedInfo,
            declaredTargetOrder: order
        )
        .contextMenuPanelTextAppearance(text: .white)
    }

    private var title: String {
        if case .rapidFire = button.action { "Rapid Fire" } else { "Macro Button" }
    }

    private func save() {
        guard isComplete else { return }
        button.name = button.name.trimmingCharacters(in: .whitespacesAndNewlines)
        if button.name.isEmpty { button.name = settings.localized(title) }
        editor.save(button)
        dismiss()
    }
}

extension PadRapidFire.Mode {
    var title: String {
        switch self {
        case .hold: "While Held"
        case .toggle: "Tap On, Tap Off"
        case .count: "Fixed Number"
        }
    }

    var line: String {
        switch self {
        case .hold: "Fires while your finger is on it."
        case .toggle: "Fires until you tap it again or pause the game."
        case .count: "One tap fires this many times."
        }
    }
}

private struct PadRapidFireRows: View {
    @Binding var fire: PadRapidFire
    private let settings = SettingsStore.shared

    static func order(_ fire: PadRapidFire) -> [String] {
        PadInputPicker.order + ["rapid.mode"] + (fire.mode == .count ? ["rapid.count"] : [])
            + ["rapid.press", "rapid.random", "rapid.gap"] + (fire.longestGapMS != nil ? ["rapid.longest-gap"] : [])
    }

    var body: some View {
        let isRandom = fire.longestGapMS != nil
        SettingsGroup("Buttons to Press", note: "Pick more than one to press them together.") {
            PadInputPicker(selected: Set(fire.buttons)) { id in
                if let index = fire.buttons.firstIndex(of: id) { fire.buttons.remove(at: index) } else { fire.buttons.append(id) }
            }
        }
        SettingsGroup("Firing", note: "Rapid fire is off in Hardcore mode.") {
            SettingsPicker("When to Fire", id: "rapid.mode", selection: $fire.mode,
                           options: PadRapidFire.Mode.allCases.map { ($0, $0.title) }, line: fire.mode.line)
            if fire.mode == .count {
                NumberRow(.rapidFireCount, value: $fire.count, settings: settings).settingsRow("rapid.count")
            }
            NumberRow(.rapidFirePress, value: $fire.pressMS, settings: settings)
                .settingsRow("rapid.press",
                             info: "A game looks at the buttons once per frame, so anything shorter than 17 ms lasts one frame.")
            SettingsToggle("Random Pause", id: "rapid.random", isOn: Binding(
                get: { isRandom },
                set: { fire.longestGapMS = $0 ? min(fire.gapMS * 2, PadRapidFire.timeRange.upperBound) : nil }
            ), info: "Every pause gets its own length, somewhere between the shortest and the longest.")
            NumberRow(isRandom ? .rapidFireShortestGap : .rapidFireGap, value: Binding(
                get: { fire.gapMS },
                set: {
                    fire.gapMS = $0
                    if let longest = fire.longestGapMS { fire.longestGapMS = max(longest, fire.gapMS) }
                }
            ), settings: settings).settingsRow("rapid.gap")
            if let longest = fire.longestGapMS {
                NumberRow(.rapidFireLongestGap, value: Binding(
                    get: { longest },
                    set: {
                        fire.longestGapMS = $0
                        fire.gapMS = min(fire.gapMS, $0)
                    }
                ), settings: settings).settingsRow("rapid.longest-gap")
            }
        }
    }
}

private struct PadMacroTriggerRows: View {
    @Binding var trigger: PadMacroTrigger
    private let library = PadMacroLibrary.shared

    static func order(_ trigger: PadMacroTrigger) -> [String] {
        ["macro-button.tap", "macro-button.hold", "macro-button.double-tap", "macro-button.double-hold"]
            + (trigger.hold != nil || trigger.doubleHold != nil ? ["macro-button.repeat"] : [])
    }

    var body: some View {
        let macros: [(id: UUID?, title: String)] = [(nil, "None")] + library.macros.map { ($0.id, $0.name) }
        SettingsGroup("Macros", note: library.macros.isEmpty
            ? "You have no macros yet. Make one in Macro Studio, in Settings or the pause menu."
            : "Tap a long macro again to stop it. Macros are off in Hardcore mode.") {
            SettingsPicker("Tap", id: "macro-button.tap", selection: macro(\.tap), options: macros)
            SettingsPicker("Hold", id: "macro-button.hold", selection: macro(\.hold), options: macros)
            SettingsPicker("Double Tap", id: "macro-button.double-tap", selection: macro(\.doubleTap), options: macros,
                           info: "With this set, a single tap waits a moment to see if a second one follows.")
            SettingsPicker("Tap, Then Hold", id: "macro-button.double-hold", selection: macro(\.doubleHold), options: macros)
            if trigger.hold != nil || trigger.doubleHold != nil {
                SettingsToggle("Repeat While Held", id: "macro-button.repeat", isOn: $trigger.repeatsWhileHeld,
                               info: "Plays the macro again and again until you let go. Off plays it once.")
            }
        }
    }

    /// A deleted macro reads as none.
    private func macro(_ touch: WritableKeyPath<PadMacroTrigger, UUID?>) -> Binding<UUID?> {
        Binding(get: { library[trigger[keyPath: touch]]?.id }, set: { trigger[keyPath: touch] = $0 })
    }
}
