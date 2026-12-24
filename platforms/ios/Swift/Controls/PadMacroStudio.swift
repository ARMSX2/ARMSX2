// PadMacroStudio.swift — record, build and keep macros
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct PadMacroStudio: View {
    /// Set while a game runs under it.
    var session: PadMacroSession?

    @State private var library = PadMacroLibrary.shared
    @State private var settings = SettingsStore.shared
    @State private var editing: PadMacroEdits?
    @State private var saves: [SaveStateSlot] = []
    @State private var isImporting = false
    @State private var isExporting = false
    @State private var isDeleting = false
    @State private var message: String?

    private var isHardcore: Bool { ARMSX2Bridge.isRetroAchievementsHardcoreActive() }

    private var order: [String] {
        (session == nil || isHardcore ? [] : ["macro-studio.start", "macro-studio.record"])
            + library.macros.map { "macro-studio.\($0.id)" } + ["macro-studio.new", "macro-studio.import"]
            + (library.macros.isEmpty ? [] : ["macro-studio.export", "macro-studio.delete-all"])
    }

    var body: some View {
        SettingsForm(order: order) {
            if let session { record(session) }
            SettingsGroup("Macros", note: note) {
                ForEach(library.macros) { macro in
                    Button { editing = PadMacroEdits(macro) } label: {
                        VStack(alignment: .leading, spacing: 6) {
                            HStack {
                                Text(macro.name)
                                Spacer()
                                Text(verbatim: PadMacro.length(macro.ms)).monospacedDigit().foregroundStyle(.secondary)
                            }
                            PadMacroTimeline(steps: macro.steps)
                                .allowsHitTesting(false)
                                .accessibilityHidden(true)
                        }
                        .contentShape(.rect)
                    }
                    .buttonStyle(.plain)
                    .controllerAccessibilityActionTarget(label: macro.name) { editing = PadMacroEdits(macro) }
                    .settingsRow("macro-studio.\(macro.id)")
                }
                SettingsButton("New Macro", id: "macro-studio.new", icon: "plus") { editing = PadMacroEdits(PadMacro()) }
                    .disabled(library.isFull)
            }
            SettingsGroup {
                SettingsButton("Import Macros", id: "macro-studio.import", icon: "square.and.arrow.down") { isImporting = true }
                if !library.macros.isEmpty {
                    SettingsButton("Export All Macros", id: "macro-studio.export", icon: "square.and.arrow.up") { isExporting = true }
                    SettingsButton("Delete All Macros", id: "macro-studio.delete-all", icon: "trash", role: .destructive) { isDeleting = true }
                }
            }
        }
        .navigationTitle(settings.localized("Macro Studio"))
        .navigationBarTitleDisplayMode(.inline)
        .task {
            guard let session else { return }
            (editing, message) = (session.result, session.message)
            (session.result, session.message) = (nil, nil)
            saves = SaveStateSlot.rows(from: await SaveStateFile.current(), metadata: SaveStateMetadataStore.shared.metadata)
                .filter(\.occupied)
        }
        .sheet(item: $editing) { edits in
            PadMacroEditor(edits: edits, onTry: session == nil || isHardcore ? nil : { session?.start(.play($0)) })
        }
        .sheet(isPresented: $isImporting) {
            ImportDocumentPicker(allowedContentTypes: [.json], allowsMultipleSelection: false) { result in
                isImporting = false
                guard let url = try? result.get().first else { return }
                let macros = (try? PadMacroFile(Data(contentsOf: url)))?.macros ?? []
                if !library.add(macros) { message = "There are no new macros in this file." }
            }
        }
        .fileExporter(isPresented: $isExporting, document: PadMacroFile(library.macros), contentType: .json,
                      defaultFilename: "ARMSX2 Macros") { _ in }
        .controllerPrompt(settings.localized("Delete All Macros?"), isPresented: $isDeleting,
                          message: settings.localized("Buttons that play them stay, but do nothing. This can't be undone."),
                          actions: [.cancel, .init(title: settings.localized("Delete All"), isDestructive: true, run: library.deleteAll)])
        .controllerPrompt(settings.localized("Macro Studio"),
                          isPresented: Binding(get: { message != nil }, set: { if !$0 { message = nil } }),
                          message: settings.localized(message ?? ""), actions: [.ok])
    }

    private var note: String {
        session == nil
            ? "To record while you play, open Macro Studio from the pause menu. A macro button is added in Edit Layout."
            : "A macro button is added in Edit Virtual Pad Layout."
    }

    @ViewBuilder
    private func record(_ session: PadMacroSession) -> some View {
        if isHardcore {
            SettingsGroup("Record") { SettingsNote("Macros are off in Hardcore mode.") }
        } else {
            SettingsGroup("Record", note: "Afterwards your game goes back to where it is now. Only what the game saves to a memory card in between stays.") {
                SettingsPicker("Start From", id: "macro-studio.start", selection: Bindable(session).slot,
                               options: [(nil as Int?, "This Moment")] + saves.map { (Optional($0.slot), $0.title(settings)) },
                               info: "Where the game starts when you record or try a macro.")
                SettingsButton("Record a Macro", id: "macro-studio.record", icon: "record.circle",
                               info: "Counts down from three, then records every button and stick for up to two minutes, on the screen or on a controller.") {
                    session.start(.record)
                }
                .disabled(library.isFull)
            }
        }
    }
}

/// The Studio over the paused game.
struct PadMacroStudioPanel: View {
    let session: PadMacroSession
    var onClose: (() -> Void)?
    @Environment(\.dismiss) private var dismiss
    @Environment(\.menuControllerInputRouter) private var controllerInput

    var body: some View {
        NavigationStack {
            PadMacroStudio(session: session)
                .toolbar {
                    ToolbarItem(placement: .confirmationAction) {
                        Button(SettingsStore.shared.localized("Done"), action: close)
                    }
                }
        }
        .controllerAccessibilityNavigation(
            controllerInput: controllerInput, scopeKey: "runtime.macro-studio", priority: 345,
            onBack: {
                close()
                return true
            },
            onContextMenu: SettingsNavigator.shared.showFocusedInfo
        )
    }

    private func close() {
        if let onClose { onClose() } else { dismiss() }
    }
}
